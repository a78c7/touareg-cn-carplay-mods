/* SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0 */
/*
 * vw_homekit.c - 途锐 CR7 (QNX 6.6 ARMv7) 原生 Apple HomeKit (HAP-IP R2) 全车桥接守护进程 v2.0
 *
 * 架构：
 *   iPhone Siri / 家庭 App <--(无线/有线 CarPlay 局域网 mDNS + 加密 HAP-IP TCP:7100)--> vw_homekit
 *   vw_homekit <--(本机 127.0.0.1:6001 HTTP /caps /ac /ext)--> VWVoiceClimate.jar <--(QNX DSI)--> 途锐全车 ECU
 *
 * v2.1 升级特性：
 *   - 动态扩容 dynbuf：彻底根治配件增多时的 JSON 响应截断/溢出风险
 *   - 真正 HAP R2 EVENT/1.0 200 OK 事件推送：支持 ev=true/false 订阅，跨连接写回与后台 2s 轮询变更主动推送
 *   - 配件架构版本自动自增（SCHEMA_CONFIG_MIN=8 / HAP_SCHEMA_REV=8）：保留老配对记录自动 c#++，已有 iPhone 无需删重配自动拉取新配件/新属性
 *   - 全车 28 配件覆盖（保留原 aid 1~14 空调/座椅/除雾/风速/净化不变，严格避开锁类需解锁服务）：
 *       15: 氛围灯 (Lightbulb On/Brightness/Hue/Saturation)
 *       16~17: 主/副驾座椅按摩 (Switch)
 *       18~20: 运动模式 / 越野模式 / 空气悬挂 (Switch)
 *       21: 自动启停 (Switch，正向极性：开=启停开启，关=启停关闭)
 *       22~23: 抬头显示 / 抬头显示雪地 (Switch)
 *       24~26: 车内温度 / 车外温度 / 机油温度 (TemperatureSensor)
 *       27: 剩余油量 (HumiditySensor 0~100%)
 *       28: 驻车状态 (OccupancySensor，P挡且车速=0触发)
 */
#include "car_bridge.h"
#include "hap_mdns.h"
#include "hap_tlv.h"
#include "srp3072.h"
#include "third_party/monocypher.h"
#include "third_party/monocypher-ed25519.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define MAX_CONNS         8
#define MAX_PAIRINGS      16
#define MAX_EV_SUBS       128
#define MAX_ACC_ID        64
#define CONN_BUF_CAP      32768
#define HAP_FRAME_MAX     1024
#define SEND_TIMEOUT_MS   1500
#define SCHEMA_CONFIG_MIN 8 /* c#=8: 座椅/方向盘加热与空调风速 RotationSpeed minStep 改为 1（修复 Siri 档位被 iOS 归零），老配对免重配自动刷新 */
#define HAP_SCHEMA_REV    8 /* 持久化 schema 版本号：旧版 state.dat (v1/v2/v3 或更低 rev) 迁移时强制 c#++（哪怕原 c# 已 >= SCHEMA_CONFIG_MIN） */
/* aid 24~28 为依赖 /tmp/dash.state 的遥测传感器（未连 CarPlay / 切原车地图 / 冷车机油未到50度时可能暂缺值） */
#define SENSOR_AID_MASK   ((1ULL << 24) | (1ULL << 25) | (1ULL << 26) | (1ULL << 27) | (1ULL << 28))
/* aid 15~23 及 aid 29~34 为依赖 extViewOptsReady 的扩展控车配件 */
#define EXT_AID_MASK      (0x00FF8000ULL | (1ULL << 29) | (1ULL << 30) | (1ULL << 31) | (1ULL << 32) | (1ULL << 33) | (1ULL << 34))
#define SHRINK_DEBOUNCE_HITS 6 /* 非传感器配件缩容需连续 6 次独立轮询确认，杜绝瞬态抖动误删配件 */
#define PAIR_FAIL_LOCKOUT_THRESHOLD 5   /* /pair-setup 连续 M3 认证失败 5 次进入短暂冷却（对正常车主完全无感） */
#define PAIR_FAIL_MAX_TOTAL         100 /* HAP R2 规范：累计 100 次认证失败返回 HAP_ERR_MAX_TRIES */
#define PAIR_LOCKOUT_DEFAULT_SEC    60  /* 默认冷却窗口 60 秒（支持 --pair-lockout-sec N 供测试） */

static int64_t mono_sec(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        return (int64_t)ts.tv_sec;
    }
    return (int64_t)time(NULL);
}

static int64_t mono_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000L);
    }
    return (int64_t)time(NULL) * 1000LL;
}

/* ======================== 动态扩容缓冲区 (dynbuf) ======================== */

typedef struct {
    char *data;
    size_t len;
    size_t cap;
    int oom;
} dynbuf_t;

static int db_init(dynbuf_t *db, size_t init_cap) {
    db->len = 0;
    db->cap = (init_cap < 256) ? 256 : init_cap;
    db->oom = 0;
    db->data = (char *)malloc(db->cap);
    if (!db->data) {
        db->cap = 0;
        db->oom = 1;
        return -1;
    }
    db->data[0] = '\0';
    return 0;
}

static void db_free(dynbuf_t *db) {
    if (db->data) {
        free(db->data);
        db->data = NULL;
    }
    db->len = 0;
    db->cap = 0;
}

static int db_reserve(dynbuf_t *db, size_t extra) {
    if (db->oom) return -1;
    size_t need = db->len + extra + 1;
    if (need <= db->cap) return 0;
    size_t ncap = db->cap ? db->cap : 256;
    while (ncap < need) {
        if (ncap > (size_t)16 * 1024 * 1024) {
            db->oom = 1;
            return -1;
        }
        ncap *= 2;
    }
    char *p = (char *)realloc(db->data, ncap);
    if (!p) {
        db->oom = 1;
        return -1;
    }
    db->data = p;
    db->cap = ncap;
    return 0;
}

static int db_printf(dynbuf_t *db, const char *fmt, ...) {
    if (db->oom) return -1;
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    size_t avail = (db->cap > db->len) ? (db->cap - db->len) : 0;
    int need = vsnprintf(db->data + db->len, avail, fmt, ap);
    va_end(ap);
    if (need < 0) {
        va_end(ap2);
        db->oom = 1;
        return -1;
    }
    if ((size_t)need >= avail) {
        if (db_reserve(db, (size_t)need) != 0) {
            va_end(ap2);
            return -1;
        }
        vsnprintf(db->data + db->len, db->cap - db->len, fmt, ap2);
    }
    va_end(ap2);
    db->len += (size_t)need;
    return 0;
}

/* ======================== 数据结构 ======================== */

typedef struct {
    char id[64];
    uint8_t ltpk[32];
    uint8_t perm; /* 1 = admin, 0 = regular */
} pairing_entry_t;

typedef struct {
    int aid;
    int iid;
} ev_sub_t;

typedef struct {
    int fd;
    char peer_ip[64];
    int64_t last_active;

    uint8_t raw_buf[CONN_BUF_CAP];
    size_t raw_len;

    uint8_t dec_buf[CONN_BUF_CAP];
    size_t dec_len;

    int pv_in_progress;
    uint8_t pv_ios_pk[32];
    uint8_t pv_acc_pk[32];
    uint8_t pv_shared[32];
    uint8_t pv_enc_key[32];

    int encrypted;
    int is_admin;
    char controller_id[64];     /* pair-verify 通过的 iPhone 标识，移除配对时据此断开旧会话 */
    int close_after_response;
    int write_failed;
    uint8_t rx_key[32];
    uint8_t tx_key[32];
    uint64_t rx_count;
    uint64_t tx_count;

    ev_sub_t ev_subs[MAX_EV_SUBS];
    int ev_sub_count;
} hap_conn_t;

typedef enum {
    ACC_BRIDGE      = 0,
    ACC_SEAT3       = 1, /* 1/2/3 档，默认开 3 档最大 */
    ACC_THERMO      = 2, /* 独立温区恒温器 */
    ACC_SWITCH      = 3, /* 开关 */
    ACC_ACFAN       = 4, /* 1..fanMaxSteps 空调风速 */
    ACC_LIGHTBULB   = 5, /* 30 色氛围灯 (On/Brightness/Hue/Saturation) */
    ACC_TEMPSENSOR  = 6, /* 温度传感器 (车内温/车外温/机油温) */
    ACC_HUMIDSENSOR = 7, /* 百分比传感器 (剩余油量 0~100%) */
    ACC_OCCUPANCY   = 8  /* 驻车状态传感器 (P挡且车速=0) */
} acc_kind_t;

typedef struct {
    int aid;
    acc_kind_t kind;
    const char *model;
    const char *name;
    const char *serial;
} acc_def_t;

static const acc_def_t k_acc_defs[] = {
    /* 原有 aid 1~14 完整保持不变 */
    {  1, ACC_BRIDGE,      "CR7-MH2p",      "途锐控车",     "TR7-BRIDGE-01" },
    {  2, ACC_SEAT3,       "SeatHeatDrv",   "主驾座椅加热", "TR7-SEAT-DRV"  },
    {  3, ACC_THERMO,      "ClimateDrv",    "主驾空调",     "TR7-AC-DRV"    },
    {  4, ACC_SWITCH,      "FrontDefrost",  "前挡除雾",     "TR7-DEFROST-F" },
    {  5, ACC_THERMO,      "ClimatePsg",    "副驾空调",     "TR7-AC-PSG"    },
    {  6, ACC_SEAT3,       "SeatHeatPsg",   "副驾座椅加热", "TR7-SEAT-PSG"  },
    {  7, ACC_SEAT3,       "SeatVentDrv",   "主驾座椅通风", "TR7-VENT-DRV"  },
    {  8, ACC_SEAT3,       "SeatVentPsg",   "副驾座椅通风", "TR7-VENT-PSG"  },
    {  9, ACC_SWITCH,      "RearDefrost",   "后挡除雾",     "TR7-DEFROST-R" },
    { 10, ACC_SWITCH,      "Recirculation", "内循环",       "TR7-RECIRC"    },
    { 11, ACC_SWITCH,      "AirCare",       "空气净化",     "TR7-AIRCARE"   },
    { 12, ACC_ACFAN,       "ClimateFan",    "空调风速",     "TR7-AC-FAN"    },
    { 13, ACC_SEAT3,       "SteeringHeat",  "方向盘加热",   "TR7-SWH"       },
    { 14, ACC_THERMO,      "ClimateRear",   "后排空调",     "TR7-AC-REAR"   },
    /* v2.0 新增全车配件 aid 15~28（无锁类需解锁服务） */
    { 15, ACC_LIGHTBULB,   "AmbientLight",  "氛围灯",       "TR7-AMBIENT"   },
    { 16, ACC_SWITCH,      "MassageDrv",    "主驾座椅按摩", "TR7-MSG-DRV"   },
    { 17, ACC_SWITCH,      "MassagePsg",    "副驾座椅按摩", "TR7-MSG-PSG"   },
    { 18, ACC_SWITCH,      "ModeSport",     "运动驾驶",     "TR7-MODE-SPT"  },
    { 19, ACC_SWITCH,      "ModeOffroad",   "越野驾驶",     "TR7-MODE-OFR"  },
    { 20, ACC_SWITCH,      "AirSuspLift",   "空气悬挂最高", "TR7-SUSP-LIFT" },
    { 21, ACC_SWITCH,      "StartStop",     "启停开关",     "TR7-SS-SW"     },
    { 22, ACC_SWITCH,      "HudPower",      "抬头显示",     "TR7-HUD-ON"    },
    { 23, ACC_SWITCH,      "HudSnowMode",   "抬头显示雪地", "TR7-HUD-SNOW"  },
    { 24, ACC_TEMPSENSOR,  "CabinTemp",     "车内温度",     "TR7-TEMP-CAB"  },
    { 25, ACC_TEMPSENSOR,  "OutsideTemp",   "车外温度",     "TR7-TEMP-OUT"  },
    { 26, ACC_TEMPSENSOR,  "OilTemp",       "机油温度",     "TR7-TEMP-OIL"  },
    { 27, ACC_HUMIDSENSOR, "FuelLevel",     "剩余油量",     "TR7-FUEL-PCT"  },
    { 28, ACC_OCCUPANCY,   "ParkedState",   "驻车状态",     "TR7-PARKED"    },
    { 29, ACC_SWITCH,      "AirSuspLoad",   "空气悬挂最低", "TR7-SUSP-LOAD" },
    { 30, ACC_SWITCH,      "ModeEco",       "经济驾驶",     "TR7-MODE-ECO"  },
    { 31, ACC_SWITCH,      "ModeComfort",   "舒适驾驶",     "TR7-MODE-CMF"  },
    { 32, ACC_SWITCH,      "ModeNormal",    "标准驾驶",     "TR7-MODE-NRM"  },
    { 33, ACC_SWITCH,      "ModeSnow",      "雪地驾驶",     "TR7-MODE-SNW"  },
    { 34, ACC_SWITCH,      "ModeIndividual","个性驾驶",     "TR7-MODE-IND"  },
    { 35, ACC_SWITCH,      "ClimateAC",     "空调制冷",     "TR7-AC-COMP"   }
};
#define NUM_ACC_DEFS ((int)(sizeof(k_acc_defs) / sizeof(k_acc_defs[0])))

/* 全局状态 */
static volatile sig_atomic_t g_stop = 0;
static char g_device_id[24] = "14:72:A1:C0:71:00";
static char g_setup_code[16] = "202-61-129";
static char g_setup_id[8] = "TR7K";
static char g_state_path[256] = "/mnt/persist_new/vw_homekit/state.dat";
static int g_allow_all_ips = 0;

static uint8_t g_acc_ltsk[64];
static uint8_t g_acc_ltpk[32];
static uint32_t g_config_num = SCHEMA_CONFIG_MIN;
static uint32_t g_schema_rev = HAP_SCHEMA_REV;
static uint64_t g_saved_cap_mask = 0;
static uint64_t g_pending_shrink_mask = 0;
static int g_pending_shrink_hits = 0;
static int64_t g_start_mono = 0;
static pairing_entry_t g_pairings[MAX_PAIRINGS];
static int g_num_pairings = 0;

static srp_server_ctx_t g_srp;
static int g_srp_active = 0;
static int g_pair_lockout_sec = PAIR_LOCKOUT_DEFAULT_SEC;
static int g_pair_consec_fails = 0;
static int g_pair_total_fails = 0;
static int64_t g_pair_lockout_until_ms = 0;

static hap_mdns_t g_mdns;
static car_state_t g_car;
static hap_conn_t g_conns[MAX_CONNS];
static void conn_close_reason(hap_conn_t *c, const char *reason);

static void on_sig(int sig) { (void)sig; g_stop = 1; }

/* ======================== 加密与随机辅助 ======================== */

static void random_bytes(uint8_t *out, size_t len) {
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0) {
        size_t got = 0;
        while (got < len) {
            ssize_t r = read(fd, out + got, len - got);
            if (r <= 0) break;
            got += (size_t)r;
        }
        close(fd);
        if (got == len) return;
    }
    uint8_t seed[64];
    struct timespec ts;
    memset(&ts, 0, sizeof(ts));
    clock_gettime(CLOCK_REALTIME, &ts);
    uint64_t mix[4] = { (uint64_t)ts.tv_sec, (uint64_t)ts.tv_nsec, (uint64_t)getpid(), (uint64_t)(uintptr_t)out };
    crypto_sha512(seed, (const uint8_t *)mix, sizeof(mix));
    for (size_t i = 0; i < len; i++) {
        if (i % 64 == 0 && i > 0) crypto_sha512(seed, seed, 64);
        out[i] = seed[i % 64];
    }
}

static void hap_hkdf_sha512(
    uint8_t out[32],
    const uint8_t *ikm, size_t ikm_len,
    const char *salt_str,
    const char *info_str
) {
    crypto_sha512_hkdf(
        out, 32,
        ikm, ikm_len,
        (const uint8_t *)salt_str, strlen(salt_str),
        (const uint8_t *)info_str, strlen(info_str)
    );
}

static void make_ascii_nonce(uint8_t nonce[12], const char *tag8) {
    memset(nonce, 0, 12);
    memcpy(nonce + 4, tag8, 8);
}

static void make_counter_nonce(uint8_t nonce[12], uint64_t cnt) {
    memset(nonce, 0, 4);
    for (int i = 0; i < 8; i++) {
        nonce[4 + i] = (uint8_t)((cnt >> (8 * i)) & 0xFF);
    }
}

static void hap_aead_encrypt(
    uint8_t *ct, uint8_t mac[16],
    const uint8_t key[32], const uint8_t nonce[12],
    const uint8_t *aad, size_t aad_len,
    const uint8_t *pt, size_t pt_len
) {
    crypto_aead_ctx ctx;
    crypto_aead_init_ietf(&ctx, key, nonce);
    crypto_aead_write(&ctx, ct, mac, aad, aad_len, pt, pt_len);
    crypto_wipe(&ctx, sizeof(ctx));
}

static int hap_aead_decrypt(
    uint8_t *pt,
    const uint8_t key[32], const uint8_t nonce[12],
    const uint8_t *aad, size_t aad_len,
    const uint8_t *ct, size_t ct_len,
    const uint8_t mac[16]
) {
    crypto_aead_ctx ctx;
    crypto_aead_init_ietf(&ctx, key, nonce);
    int rc = crypto_aead_read(&ctx, pt, mac, aad, aad_len, ct, ct_len);
    crypto_wipe(&ctx, sizeof(ctx));
    return rc;
}

/* ======================== 配对密钥持久化与 Schema 版本自动自增 ======================== */

#define STATE_MAGIC 0x5657484Bu /* "VWHK" */

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t config_num;
    uint32_t num_pairings;
    uint8_t acc_ltsk[64];
    uint8_t acc_ltpk[32];
    pairing_entry_t pairings[MAX_PAIRINGS];
} state_file_v1_t;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t config_num;
    uint32_t num_pairings;
    uint8_t acc_ltsk[64];
    uint8_t acc_ltpk[32];
    pairing_entry_t pairings[MAX_PAIRINGS];
    uint32_t cap_mask;
} state_file_v2_t;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t config_num;
    uint32_t num_pairings;
    uint8_t acc_ltsk[64];
    uint8_t acc_ltpk[32];
    pairing_entry_t pairings[MAX_PAIRINGS];
    uint32_t cap_mask_lo; /* bits 0..31，与 v2 同偏移 */
    uint32_t cap_mask_hi; /* bits 32..63，支持 aid 32..63 */
} state_file_v3_t;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t config_num;
    uint32_t num_pairings;
    uint8_t acc_ltsk[64];
    uint8_t acc_ltpk[32];
    pairing_entry_t pairings[MAX_PAIRINGS];
    uint32_t cap_mask_lo; /* bits 0..31，与 v2/v3 同偏移 */
    uint32_t cap_mask_hi; /* bits 32..63，支持 aid 32..63 */
    uint32_t schema_rev;  /* 配件属性 schema 版本（用于触发老配对免重配刷新 /accessories） */
} state_file_t;

static void state_save(void) {
    if (g_stop) return;
    state_file_t sf;
    memset(&sf, 0, sizeof(sf));
    sf.magic = STATE_MAGIC;
    sf.version = 4;
    sf.config_num = g_config_num;
    sf.num_pairings = (uint32_t)g_num_pairings;
    memcpy(sf.acc_ltsk, g_acc_ltsk, 64);
    memcpy(sf.acc_ltpk, g_acc_ltpk, 32);
    memcpy(sf.pairings, g_pairings, sizeof(g_pairings));
    sf.cap_mask_lo = (uint32_t)(g_saved_cap_mask & 0xFFFFFFFFu);
    sf.cap_mask_hi = (uint32_t)(g_saved_cap_mask >> 32);
    sf.schema_rev = g_schema_rev;

    char tmp_path[280];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", g_state_path);
    FILE *fp = fopen(tmp_path, "wb");
    if (!fp && errno == ENOENT) {
        char parent[256];
        snprintf(parent, sizeof(parent), "%s", g_state_path);
        char *slash = strrchr(parent, '/');
        if (slash && slash > parent) {
            *slash = '\0';
            if (mkdir(parent, 0777) == 0 || errno == EEXIST) {
                chmod(parent, 0777);
                fp = fopen(tmp_path, "wb");
            }
        }
    }
    if (!fp) {
        printf("[STATE] fopen(%s) failed: %s\n", tmp_path, strerror(errno));
        return;
    }
    int saved = 0;
    if (fwrite(&sf, sizeof(sf), 1, fp) == 1 && fflush(fp) == 0) {
        int fd = fileno(fp);
        if (fd >= 0) (void)fsync(fd);
        if (fclose(fp) == 0) {
            saved = 1;
        }
    } else {
        fclose(fp);
    }
    crypto_wipe(&sf, sizeof(sf));
    if (saved) {
        if (rename(tmp_path, g_state_path) != 0) {
            printf("[STATE] rename(%s -> %s) failed: %s\n", tmp_path, g_state_path, strerror(errno));
            unlink(tmp_path);
        }
    } else {
        unlink(tmp_path);
    }
}

/* HAP 规范：最后一个管理员移除后，其余成员配对必须一并清空，否则 /pair-setup 永远回 Unavailable，
 * 而成员又无权移除自己，只能 SSH 删 state.dat 才能重新添加。返回清掉的成员数。 */
static int pairings_clear_if_no_admin(void) {
    int left = g_num_pairings;
    for (int i = 0; i < g_num_pairings; i++) {
        if (g_pairings[i].perm & 0x01) return 0;
    }
    g_num_pairings = 0;
    memset(g_pairings, 0, sizeof(g_pairings));
    return left;
}

static void state_load_or_init(void) {
    FILE *fp = fopen(g_state_path, "rb");
    if (fp) {
        state_file_t sf;
        memset(&sf, 0, sizeof(sf));
        size_t nread = fread(&sf, 1, sizeof(sf), fp);
        fclose(fp);
        int ok_v4 = (nread == sizeof(state_file_t) && sf.magic == STATE_MAGIC && sf.version == 4 && sf.num_pairings <= MAX_PAIRINGS);
        int ok_v3 = (nread >= sizeof(state_file_v3_t) && sf.magic == STATE_MAGIC && sf.version == 3 && sf.num_pairings <= MAX_PAIRINGS);
        int ok_v2 = (nread >= sizeof(state_file_v2_t) && sf.magic == STATE_MAGIC && sf.version == 2 && sf.num_pairings <= MAX_PAIRINGS);
        int ok_v1 = (nread >= sizeof(state_file_v1_t) && sf.magic == STATE_MAGIC && sf.version == 1 && sf.num_pairings <= MAX_PAIRINGS);
        if (ok_v4 || ok_v3 || ok_v2 || ok_v1) {
            uint32_t sf_ver = sf.version;
            uint32_t loaded_schema_rev = ok_v4 ? sf.schema_rev : 0u;
            g_config_num = sf.config_num ? sf.config_num : 1u;
            g_num_pairings = (int)sf.num_pairings;
            memcpy(g_acc_ltsk, sf.acc_ltsk, 64);
            memcpy(g_acc_ltpk, sf.acc_ltpk, 32);
            memcpy(g_pairings, sf.pairings, sizeof(g_pairings));
            if (ok_v4 || ok_v3) {
                g_saved_cap_mask = ((uint64_t)sf.cap_mask_hi << 32) | (uint64_t)sf.cap_mask_lo;
            } else if (ok_v2) {
                g_saved_cap_mask = (uint64_t)sf.cap_mask_lo;
            } else {
                g_saved_cap_mask = 0;
            }
            crypto_wipe(&sf, sizeof(sf));
            /* 配件列表或属性 schema（如 RotationSpeed minStep）升级时自动递增 c#，
             * 已配对 iPhone 无需删除重配即可自动重新拉取 /accessories。 */
            if (loaded_schema_rev < HAP_SCHEMA_REV) {
                uint32_t old_cn = g_config_num;
                if (g_config_num < SCHEMA_CONFIG_MIN) {
                    g_config_num = SCHEMA_CONFIG_MIN;
                } else {
                    g_config_num++;
                    if (g_config_num > 65535u || g_config_num == 0u) g_config_num = 1u;
                }
                g_schema_rev = HAP_SCHEMA_REV;
                state_save();
                printf("[STATE] Upgraded v%u->v4 schema_rev %u->%u: c#=%u -> c#=%u (kept %d pairings)\n",
                       (unsigned)sf_ver, (unsigned)loaded_schema_rev, (unsigned)g_schema_rev,
                       (unsigned)old_cn, (unsigned)g_config_num, g_num_pairings);
            } else {
                g_schema_rev = loaded_schema_rev;
                printf("[STATE] Loaded %s (v%u rev=%u): pairings=%d c#=%u cap_mask=0x%016llx\n",
                       g_state_path, (unsigned)sf_ver, (unsigned)g_schema_rev, g_num_pairings,
                       (unsigned)g_config_num, (unsigned long long)g_saved_cap_mask);
            }
            /* 自愈旧版本留下的「只剩成员、没有管理员」死锁状态 */
            int stale = pairings_clear_if_no_admin();
            if (stale > 0) {
                state_save();
                printf("[STATE] No admin pairing left; cleared %d stale member pairing(s), ready to pair again\n", stale);
            }
            return;
        }
        crypto_wipe(&sf, sizeof(sf));
    }

    uint8_t seed[32];
    random_bytes(seed, 32);
    crypto_ed25519_key_pair(g_acc_ltsk, g_acc_ltpk, seed);
    crypto_wipe(seed, sizeof(seed));
    g_config_num = SCHEMA_CONFIG_MIN;
    g_schema_rev = HAP_SCHEMA_REV;
    g_saved_cap_mask = 0;
    g_num_pairings = 0;
    memset(g_pairings, 0, sizeof(g_pairings));
    state_save();
    printf("[STATE] Initialized new accessory identity at %s (c#=%u)\n",
           g_state_path, (unsigned)g_config_num);
}

static int pairing_find(const char *id) {
    for (int i = 0; i < g_num_pairings; i++) {
        if (strcmp(g_pairings[i].id, id) == 0) return i;
    }
    return -1;
}

static int pairing_upsert(const char *id, const uint8_t ltpk[32], uint8_t perm) {
    int idx = pairing_find(id);
    if (idx >= 0) {
        if (memcmp(g_pairings[idx].ltpk, ltpk, 32) != 0) return -1;
        g_pairings[idx].perm = perm;
        int cleared = pairings_clear_if_no_admin();
        if (cleared > 0) {
            printf("[PAIRINGS] Last admin demoted; cleared %d pairing(s)\n", cleared);
        }
        state_save();
        return 0;
    }
    if (g_num_pairings >= MAX_PAIRINGS) return -2;
    snprintf(g_pairings[g_num_pairings].id, sizeof(g_pairings[0].id), "%s", id);
    memcpy(g_pairings[g_num_pairings].ltpk, ltpk, 32);
    g_pairings[g_num_pairings].perm = perm;
    g_num_pairings++;
    state_save();
    return 0;
}

static void pairing_remove(const char *id) {
    int idx = pairing_find(id);
    if (idx < 0) return;
    for (int i = idx; i + 1 < g_num_pairings; i++) {
        g_pairings[i] = g_pairings[i + 1];
    }
    g_num_pairings--;
    memset(&g_pairings[g_num_pairings], 0, sizeof(g_pairings[0]));
    int members = pairings_clear_if_no_admin();
    if (members > 0) {
        printf("[PAIRINGS] Last admin removed; cleared %d member pairing(s)\n", members);
    }
    state_save();
}

/* ======================== Socket 传输（明文 / HAP 加密帧 / EVENT 推送） ======================== */

static int send_all(int fd, const uint8_t *buf, size_t len) {
    if (fd < 0) return -1;
    int64_t deadline = mono_ms() + SEND_TIMEOUT_MS;
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, buf + sent, len - sent, 0);
        if (n > 0) {
            sent += (size_t)n;
            continue;
        }
        if (n == 0) return -1;
        if (errno == EINTR) {
            if (mono_ms() >= deadline) return -1;
            continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            int64_t rem = deadline - mono_ms();
            if (rem <= 0) return -1;
            struct pollfd pfd;
            pfd.fd = fd;
            pfd.events = POLLOUT;
            pfd.revents = 0;
            int pr = poll(&pfd, 1, (int)rem);
            if (pr <= 0) {
                if (pr < 0 && errno == EINTR) {
                    if (mono_ms() >= deadline) return -1;
                    continue;
                }
                return -1;
            }
            if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) return -1;
            continue;
        }
        return -1;
    }
    return 0;
}

static int conn_send_bytes(hap_conn_t *c, const uint8_t *data, size_t len) {
    if (!c || c->fd < 0 || c->write_failed) return -1;
    if (!c->encrypted) {
        if (send_all(c->fd, data, len) != 0) {
            c->write_failed = 1;
            return -1;
        }
        return 0;
    }
    size_t off = 0;
    uint8_t frame[2 + HAP_FRAME_MAX + 16];
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > HAP_FRAME_MAX) chunk = HAP_FRAME_MAX;
        frame[0] = (uint8_t)(chunk & 0xFF);
        frame[1] = (uint8_t)((chunk >> 8) & 0xFF);

        uint8_t nonce[12];
        make_counter_nonce(nonce, c->tx_count++);
        hap_aead_encrypt(
            frame + 2, frame + 2 + chunk,
            c->tx_key, nonce,
            frame, 2,
            data + off, chunk
        );
        if (send_all(c->fd, frame, 2 + chunk + 16) != 0) {
            c->write_failed = 1;
            return -1;
        }
        off += chunk;
    }
    return 0;
}

static int conn_send_http(
    hap_conn_t *c,
    const char *status,
    const char *content_type,
    const uint8_t *body,
    size_t body_len
) {
    char hdr[512];
    int hlen;
    if (body && body_len > 0) {
        hlen = snprintf(hdr, sizeof(hdr),
                        "HTTP/1.1 %s\r\n"
                        "Content-Type: %s\r\n"
                        "Content-Length: %u\r\n"
                        "Connection: keep-alive\r\n\r\n",
                        status, content_type, (unsigned)body_len);
    } else if (strcmp(status, "204 No Content") == 0) {
        hlen = snprintf(hdr, sizeof(hdr),
                        "HTTP/1.1 204 No Content\r\n"
                        "Connection: keep-alive\r\n\r\n");
    } else {
        hlen = snprintf(hdr, sizeof(hdr),
                        "HTTP/1.1 %s\r\n"
                        "Content-Length: 0\r\n"
                        "Connection: keep-alive\r\n\r\n",
                        status);
    }
    if (hlen <= 0) return -1;

    size_t total = (size_t)hlen + (body ? body_len : 0);
    uint8_t *msg = (uint8_t *)malloc(total);
    if (!msg) return -1;
    memcpy(msg, hdr, (size_t)hlen);
    if (body && body_len > 0) memcpy(msg + hlen, body, body_len);
    int rc = conn_send_bytes(c, msg, total);
    free(msg);
    return rc;
}

static int conn_send_hap_event(hap_conn_t *c, const uint8_t *body, size_t body_len) {
    if (!c->encrypted || c->fd < 0 || !body || body_len == 0) return -1;
    char hdr[256];
    int hlen = snprintf(hdr, sizeof(hdr),
                        "EVENT/1.0 200 OK\r\n"
                        "Content-Type: application/hap+json\r\n"
                        "Content-Length: %u\r\n\r\n",
                        (unsigned)body_len);
    if (hlen <= 0) return -1;
    size_t total = (size_t)hlen + body_len;
    uint8_t *msg = (uint8_t *)malloc(total);
    if (!msg) return -1;
    memcpy(msg, hdr, (size_t)hlen);
    memcpy(msg + hlen, body, body_len);
    int rc = conn_send_bytes(c, msg, total);
    free(msg);
    return rc;
}

static void conn_ev_set(hap_conn_t *c, int aid, int iid, int enable) {
    for (int i = 0; i < c->ev_sub_count; i++) {
        if (c->ev_subs[i].aid == aid && c->ev_subs[i].iid == iid) {
            if (!enable) {
                for (int j = i; j + 1 < c->ev_sub_count; j++) {
                    c->ev_subs[j] = c->ev_subs[j + 1];
                }
                c->ev_sub_count--;
            }
            return;
        }
    }
    if (enable && c->ev_sub_count < MAX_EV_SUBS) {
        c->ev_subs[c->ev_sub_count].aid = aid;
        c->ev_subs[c->ev_sub_count].iid = iid;
        c->ev_sub_count++;
    }
}

static int conn_ev_has(const hap_conn_t *c, int aid, int iid) {
    for (int i = 0; i < c->ev_sub_count; i++) {
        if (c->ev_subs[i].aid == aid && c->ev_subs[i].iid == iid) return 1;
    }
    return 0;
}

static void send_tlv_error(hap_conn_t *c, uint8_t state, uint8_t err) {
    uint8_t out[16];
    tlv_writer_t w;
    tlv_writer_init(&w, out, sizeof(out));
    tlv_write_u8(&w, TLV_STATE, state);
    tlv_write_u8(&w, TLV_ERROR, err);
    conn_send_http(c, "200 OK", "application/pairing+tlv8", out, w.len);
}

/* ======================== /pair-setup (M1 ~ M6) ======================== */

static void handle_pair_setup(hap_conn_t *c, const uint8_t *body, size_t body_len) {
    uint8_t state = 0;
    if (tlv_find_u8(body, body_len, TLV_STATE, &state) != 0) {
        send_tlv_error(c, 0x02, HAP_ERR_UNKNOWN);
        return;
    }

    uint8_t err_state = (state == 0x01) ? 0x02
                      : (state == 0x03) ? 0x04
                      : (state == 0x05) ? 0x06
                      : (uint8_t)(state + 1);

    if (state == 0x01 && g_num_pairings > 0) {
        printf("[PAIR-SETUP] Rejected M1: already paired\n");
        send_tlv_error(c, 0x02, HAP_ERR_UNAVAILABLE);
        return;
    }

    /* 防暴力试错冷却保护（不改 state.dat 与固定配对码，对正常车主完全无感） */
    if (state == 0x01 || state == 0x03 || state == 0x05) {
        if (g_pair_total_fails >= PAIR_FAIL_MAX_TOTAL) {
            printf("[PAIR-SETUP] Rejected M%u: max auth failures reached (%d)\n",
                   (unsigned)state, g_pair_total_fails);
            send_tlv_error(c, err_state, HAP_ERR_MAX_TRIES);
            return;
        }
        if (g_pair_lockout_until_ms > 0) {
            int64_t now_ms = mono_ms();
            if (now_ms < g_pair_lockout_until_ms) {
                int64_t rem_s = (g_pair_lockout_until_ms - now_ms + 999LL) / 1000LL;
                printf("[PAIR-SETUP] Rejected M%u: cooldown active (%lld s left)\n",
                       (unsigned)state, (long long)rem_s);
                send_tlv_error(c, err_state, HAP_ERR_BUSY);
                return;
            }
            /* 冷却期满：解除本轮冷却并复位连续失败计数，允许重新尝试配对 */
            g_pair_lockout_until_ms = 0;
            g_pair_consec_fails = 0;
        }
    }

    if (state == 0x01) {
        uint8_t salt[SRP_SALT_BYTES], rand_b[SRP_PRIV_BYTES];
        random_bytes(salt, sizeof(salt));
        random_bytes(rand_b, sizeof(rand_b));
        srp3072_start(&g_srp, "Pair-Setup", g_setup_code, salt, rand_b);
        g_srp_active = 1;
        printf("[PAIR-SETUP] M1->M2 SRP started for %s\n", c->peer_ip);

        uint8_t out[600];
        tlv_writer_t w;
        tlv_writer_init(&w, out, sizeof(out));
        tlv_write_u8(&w, TLV_STATE, 0x02);
        tlv_write_bytes(&w, TLV_PUBLIC_KEY, g_srp.pub_B, SRP_PRIME_BYTES);
        tlv_write_bytes(&w, TLV_SALT, g_srp.salt, SRP_SALT_BYTES);
        conn_send_http(c, "200 OK", "application/pairing+tlv8", out, w.len);
        return;
    }

    if (state == 0x03) {
        if (!g_srp_active) {
            send_tlv_error(c, 0x04, HAP_ERR_UNKNOWN);
            return;
        }
        uint8_t client_A[SRP_PRIME_BYTES];
        uint8_t client_M1[SRP_HASH_BYTES];
        int a_len = tlv_find(body, body_len, TLV_PUBLIC_KEY, client_A, sizeof(client_A));
        int m1_len = tlv_find(body, body_len, TLV_PROOF, client_M1, sizeof(client_M1));
        uint8_t out_M2[SRP_HASH_BYTES];
        if (a_len <= 0 || m1_len != SRP_HASH_BYTES
            || srp3072_verify_m3(&g_srp, "Pair-Setup", client_A, (size_t)a_len, client_M1, out_M2) != 0) {
            g_srp_active = 0;
            crypto_wipe(&g_srp, sizeof(g_srp));
            g_pair_consec_fails++;
            g_pair_total_fails++;
            if (g_pair_total_fails >= PAIR_FAIL_MAX_TOTAL) {
                printf("[PAIR-SETUP] M3 SRP proof FAILED (total=%d >= %d -> MAX_TRIES)\n",
                       g_pair_total_fails, PAIR_FAIL_MAX_TOTAL);
                send_tlv_error(c, 0x04, HAP_ERR_MAX_TRIES);
                return;
            }
            if (g_pair_lockout_sec > 0 && g_pair_consec_fails >= PAIR_FAIL_LOCKOUT_THRESHOLD) {
                g_pair_lockout_until_ms = mono_ms() + (int64_t)g_pair_lockout_sec * 1000LL;
                printf("[PAIR-SETUP] M3 SRP proof FAILED (%d consecutive, %d total): cooldown %ds\n",
                       g_pair_consec_fails, g_pair_total_fails, g_pair_lockout_sec);
            } else {
                printf("[PAIR-SETUP] M3 SRP proof FAILED (%d/%d)\n",
                       g_pair_consec_fails, PAIR_FAIL_LOCKOUT_THRESHOLD);
            }
            send_tlv_error(c, 0x04, HAP_ERR_AUTHENTICATION);
            return;
        }
        /* M3 验证通过：立即清零连续与累计失败计数及冷却状态 */
        g_pair_consec_fails = 0;
        g_pair_total_fails = 0;
        g_pair_lockout_until_ms = 0;
        printf("[PAIR-SETUP] M3->M4 SRP verified OK!\n");
        uint8_t out[128];
        tlv_writer_t w;
        tlv_writer_init(&w, out, sizeof(out));
        tlv_write_u8(&w, TLV_STATE, 0x04);
        tlv_write_bytes(&w, TLV_PROOF, out_M2, SRP_HASH_BYTES);
        conn_send_http(c, "200 OK", "application/pairing+tlv8", out, w.len);
        return;
    }

    if (state == 0x05) {
        if (!g_srp_active || !g_srp.has_session_key) {
            send_tlv_error(c, 0x06, HAP_ERR_UNKNOWN);
            return;
        }
        uint8_t enc[1024];
        int enc_len = tlv_find(body, body_len, TLV_ENCRYPTED_DATA, enc, sizeof(enc));
        if (enc_len <= 16) {
            send_tlv_error(c, 0x06, HAP_ERR_AUTHENTICATION);
            return;
        }
        uint8_t sess_key[32], nonce[12];
        hap_hkdf_sha512(sess_key, g_srp.session_key, SRP_HASH_BYTES,
                        "Pair-Setup-Encrypt-Salt", "Pair-Setup-Encrypt-Info");
        make_ascii_nonce(nonce, "PS-Msg05");

        uint8_t plain[1024];
        size_t pt_len = (size_t)(enc_len - 16);
        if (hap_aead_decrypt(plain, sess_key, nonce, NULL, 0, enc, pt_len, enc + pt_len) != 0) {
            send_tlv_error(c, 0x06, HAP_ERR_AUTHENTICATION);
            return;
        }

        uint8_t ios_id[64], ios_ltpk[32], ios_sig[64];
        int id_len = tlv_find(plain, pt_len, TLV_IDENTIFIER, ios_id, sizeof(ios_id) - 1);
        int pk_len = tlv_find(plain, pt_len, TLV_PUBLIC_KEY, ios_ltpk, sizeof(ios_ltpk));
        int sg_len = tlv_find(plain, pt_len, TLV_SIGNATURE, ios_sig, sizeof(ios_sig));
        if (id_len <= 0 || pk_len != 32 || sg_len != 64) {
            send_tlv_error(c, 0x06, HAP_ERR_AUTHENTICATION);
            return;
        }
        ios_id[id_len] = '\0';

        uint8_t ios_x[32];
        hap_hkdf_sha512(ios_x, g_srp.session_key, SRP_HASH_BYTES,
                        "Pair-Setup-Controller-Sign-Salt", "Pair-Setup-Controller-Sign-Info");
        uint8_t ios_info[32 + 64 + 32];
        memcpy(ios_info, ios_x, 32);
        memcpy(ios_info + 32, ios_id, (size_t)id_len);
        memcpy(ios_info + 32 + id_len, ios_ltpk, 32);
        if (crypto_ed25519_check(ios_sig, ios_ltpk, ios_info, (size_t)(32 + id_len + 32)) != 0) {
            send_tlv_error(c, 0x06, HAP_ERR_AUTHENTICATION);
            return;
        }

        if (pairing_upsert((const char *)ios_id, ios_ltpk, 0x01) != 0) {
            send_tlv_error(c, 0x06, HAP_ERR_MAX_PEERS);
            return;
        }

        uint8_t acc_x[32];
        hap_hkdf_sha512(acc_x, g_srp.session_key, SRP_HASH_BYTES,
                        "Pair-Setup-Accessory-Sign-Salt", "Pair-Setup-Accessory-Sign-Info");
        size_t dev_id_len = strlen(g_device_id);
        uint8_t acc_info[32 + 32 + 32];
        memcpy(acc_info, acc_x, 32);
        memcpy(acc_info + 32, g_device_id, dev_id_len);
        memcpy(acc_info + 32 + dev_id_len, g_acc_ltpk, 32);
        uint8_t acc_sig[64];
        crypto_ed25519_sign(acc_sig, g_acc_ltsk, acc_info, 32 + dev_id_len + 32);

        uint8_t sub_tlv[256];
        tlv_writer_t sw;
        tlv_writer_init(&sw, sub_tlv, sizeof(sub_tlv));
        tlv_write_bytes(&sw, TLV_IDENTIFIER, (const uint8_t *)g_device_id, dev_id_len);
        tlv_write_bytes(&sw, TLV_PUBLIC_KEY, g_acc_ltpk, 32);
        tlv_write_bytes(&sw, TLV_SIGNATURE, acc_sig, 64);

        uint8_t ct_out[256 + 16];
        make_ascii_nonce(nonce, "PS-Msg06");
        hap_aead_encrypt(ct_out, ct_out + sw.len, sess_key, nonce, NULL, 0, sub_tlv, sw.len);

        uint8_t resp[400];
        tlv_writer_t rw;
        tlv_writer_init(&rw, resp, sizeof(resp));
        tlv_write_u8(&rw, TLV_STATE, 0x06);
        tlv_write_bytes(&rw, TLV_ENCRYPTED_DATA, ct_out, sw.len + 16);

        g_srp_active = 0;
        crypto_wipe(&g_srp, sizeof(g_srp));
        crypto_wipe(sess_key, sizeof(sess_key));

        conn_send_http(c, "200 OK", "application/pairing+tlv8", resp, rw.len);
        printf("[PAIR-SETUP] M5->M6 SUCCESS! Paired admin: %s\n", (const char *)ios_id);
        hap_mdns_update_state(&g_mdns, 1, g_config_num);
        return;
    }

    send_tlv_error(c, (uint8_t)(state + 1), HAP_ERR_UNKNOWN);
}

/* ======================== /pair-verify (M1 ~ M4) ======================== */

static void handle_pair_verify(hap_conn_t *c, const uint8_t *body, size_t body_len) {
    uint8_t state = 0;
    if (tlv_find_u8(body, body_len, TLV_STATE, &state) != 0) {
        send_tlv_error(c, 0x02, HAP_ERR_UNKNOWN);
        return;
    }

    if (state == 0x01) {
        if (tlv_find(body, body_len, TLV_PUBLIC_KEY, c->pv_ios_pk, 32) != 32) {
            send_tlv_error(c, 0x02, HAP_ERR_UNKNOWN);
            return;
        }
        uint8_t acc_sk[32];
        random_bytes(acc_sk, 32);
        crypto_x25519_public_key(c->pv_acc_pk, acc_sk);
        crypto_x25519(c->pv_shared, acc_sk, c->pv_ios_pk);
        crypto_wipe(acc_sk, sizeof(acc_sk));

        hap_hkdf_sha512(c->pv_enc_key, c->pv_shared, 32,
                        "Pair-Verify-Encrypt-Salt", "Pair-Verify-Encrypt-Info");

        size_t dev_id_len = strlen(g_device_id);
        uint8_t acc_info[32 + 32 + 32];
        memcpy(acc_info, c->pv_acc_pk, 32);
        memcpy(acc_info + 32, g_device_id, dev_id_len);
        memcpy(acc_info + 32 + dev_id_len, c->pv_ios_pk, 32);

        uint8_t acc_sig[64];
        crypto_ed25519_sign(acc_sig, g_acc_ltsk, acc_info, 32 + dev_id_len + 32);

        uint8_t sub_tlv[200];
        tlv_writer_t sw;
        tlv_writer_init(&sw, sub_tlv, sizeof(sub_tlv));
        tlv_write_bytes(&sw, TLV_IDENTIFIER, (const uint8_t *)g_device_id, dev_id_len);
        tlv_write_bytes(&sw, TLV_SIGNATURE, acc_sig, 64);

        uint8_t ct_out[200 + 16], nonce[12];
        make_ascii_nonce(nonce, "PV-Msg02");
        hap_aead_encrypt(ct_out, ct_out + sw.len, c->pv_enc_key, nonce, NULL, 0, sub_tlv, sw.len);

        uint8_t resp[400];
        tlv_writer_t rw;
        tlv_writer_init(&rw, resp, sizeof(resp));
        tlv_write_u8(&rw, TLV_STATE, 0x02);
        tlv_write_bytes(&rw, TLV_PUBLIC_KEY, c->pv_acc_pk, 32);
        tlv_write_bytes(&rw, TLV_ENCRYPTED_DATA, ct_out, sw.len + 16);

        c->pv_in_progress = 1;
        conn_send_http(c, "200 OK", "application/pairing+tlv8", resp, rw.len);
        return;
    }

    if (state == 0x03) {
        if (!c->pv_in_progress) {
            send_tlv_error(c, 0x04, HAP_ERR_AUTHENTICATION);
            return;
        }
        uint8_t enc[512];
        int enc_len = tlv_find(body, body_len, TLV_ENCRYPTED_DATA, enc, sizeof(enc));
        if (enc_len <= 16) {
            send_tlv_error(c, 0x04, HAP_ERR_AUTHENTICATION);
            return;
        }
        uint8_t plain[512], nonce[12];
        size_t pt_len = (size_t)(enc_len - 16);
        make_ascii_nonce(nonce, "PV-Msg03");
        if (hap_aead_decrypt(plain, c->pv_enc_key, nonce, NULL, 0, enc, pt_len, enc + pt_len) != 0) {
            send_tlv_error(c, 0x04, HAP_ERR_AUTHENTICATION);
            return;
        }

        uint8_t ios_id[64], ios_sig[64];
        int id_len = tlv_find(plain, pt_len, TLV_IDENTIFIER, ios_id, sizeof(ios_id) - 1);
        int sg_len = tlv_find(plain, pt_len, TLV_SIGNATURE, ios_sig, sizeof(ios_sig));
        if (id_len <= 0 || sg_len != 64) {
            send_tlv_error(c, 0x04, HAP_ERR_AUTHENTICATION);
            return;
        }
        ios_id[id_len] = '\0';

        int pidx = pairing_find((const char *)ios_id);
        if (pidx < 0) {
            printf("[PAIR-VERIFY] M3 unknown controller: %s\n", (const char *)ios_id);
            send_tlv_error(c, 0x04, HAP_ERR_AUTHENTICATION);
            return;
        }

        uint8_t ios_info[32 + 64 + 32];
        memcpy(ios_info, c->pv_ios_pk, 32);
        memcpy(ios_info + 32, ios_id, (size_t)id_len);
        memcpy(ios_info + 32 + id_len, c->pv_acc_pk, 32);
        if (crypto_ed25519_check(ios_sig, g_pairings[pidx].ltpk, ios_info, (size_t)(32 + id_len + 32)) != 0) {
            send_tlv_error(c, 0x04, HAP_ERR_AUTHENTICATION);
            return;
        }

        uint8_t resp[16];
        tlv_writer_t rw;
        tlv_writer_init(&rw, resp, sizeof(resp));
        tlv_write_u8(&rw, TLV_STATE, 0x04);
        if (conn_send_http(c, "200 OK", "application/pairing+tlv8", resp, rw.len) != 0) {
            return;
        }

        hap_hkdf_sha512(c->tx_key, c->pv_shared, 32, "Control-Salt", "Control-Read-Encryption-Key");
        hap_hkdf_sha512(c->rx_key, c->pv_shared, 32, "Control-Salt", "Control-Write-Encryption-Key");
        c->rx_count = 0;
        c->tx_count = 0;
        c->encrypted = 1;
        c->is_admin = ((g_pairings[pidx].perm & 0x01) != 0);
        snprintf(c->controller_id, sizeof(c->controller_id), "%s", (const char *)ios_id);
        c->pv_in_progress = 0;
        c->dec_len = 0;
        crypto_wipe(c->pv_shared, sizeof(c->pv_shared));
        crypto_wipe(c->pv_enc_key, sizeof(c->pv_enc_key));

        printf("[PAIR-VERIFY] Session UPGRADED for %s (%s)\n", (const char *)ios_id, c->peer_ip);
        return;
    }

    send_tlv_error(c, (uint8_t)(state + 1), HAP_ERR_UNKNOWN);
}

/* ======================== /pairings ======================== */

static void sync_sessions_after_pairing_change(hap_conn_t *cur) {
    /* 配对已不存在的会话立即断开（当前请求方等本次响应发完再断）；仍保留的会话实时刷新 is_admin 权限位 */
    for (int i = 0; i < MAX_CONNS; i++) {
        hap_conn_t *oc = &g_conns[i];
        if (oc->fd < 0 || !oc->encrypted) continue;
        int pidx = pairing_find(oc->controller_id);
        if (pidx < 0) {
            if (oc == cur) cur->close_after_response = 1;
            else conn_close_reason(oc, "pairing_removed");
        } else {
            oc->is_admin = ((g_pairings[pidx].perm & 0x01) != 0);
        }
    }
    if (g_num_pairings == 0) {
        hap_mdns_update_state(&g_mdns, 0, g_config_num);
    }
}

static void handle_pairings(hap_conn_t *c, const uint8_t *body, size_t body_len) {
    if (!c->encrypted || !c->is_admin) {
        send_tlv_error(c, 0x02, HAP_ERR_AUTHENTICATION);
        return;
    }
    uint8_t method = 0, state = 0;
    if (tlv_find_u8(body, body_len, TLV_METHOD, &method) != 0
        || tlv_find_u8(body, body_len, TLV_STATE, &state) != 0
        || state != 0x01) {
        send_tlv_error(c, 0x02, HAP_ERR_UNKNOWN);
        return;
    }

    uint8_t resp[2048];
    tlv_writer_t rw;
    tlv_writer_init(&rw, resp, sizeof(resp));
    tlv_write_u8(&rw, TLV_STATE, 0x02);

    if (method == HAP_METHOD_ADD_PAIRING) {
        uint8_t id[64], pk[32], perm = 0;
        int id_len = tlv_find(body, body_len, TLV_IDENTIFIER, id, sizeof(id) - 1);
        int pk_len = tlv_find(body, body_len, TLV_PUBLIC_KEY, pk, sizeof(pk));
        if (id_len <= 0 || pk_len != 32 || tlv_find_u8(body, body_len, TLV_PERMISSIONS, &perm) != 0) {
            send_tlv_error(c, 0x02, HAP_ERR_UNKNOWN);
            return;
        }
        id[id_len] = '\0';
        int rc = pairing_upsert((const char *)id, pk, perm);
        if (rc == -1) { send_tlv_error(c, 0x02, HAP_ERR_UNKNOWN); return; }
        if (rc == -2) { send_tlv_error(c, 0x02, HAP_ERR_MAX_PEERS); return; }
        printf("[PAIRINGS] Added controller: %s perm=%u (total=%d)\n", (const char *)id, perm, g_num_pairings);
        conn_send_http(c, "200 OK", "application/pairing+tlv8", resp, rw.len);
        sync_sessions_after_pairing_change(c);
        return;
    }

    if (method == HAP_METHOD_REMOVE_PAIRING) {
        uint8_t id[64];
        int id_len = tlv_find(body, body_len, TLV_IDENTIFIER, id, sizeof(id) - 1);
        if (id_len <= 0) {
            send_tlv_error(c, 0x02, HAP_ERR_UNKNOWN);
            return;
        }
        id[id_len] = '\0';
        pairing_remove((const char *)id);
        printf("[PAIRINGS] Removed controller: %s (remaining=%d)\n", (const char *)id, g_num_pairings);
        conn_send_http(c, "200 OK", "application/pairing+tlv8", resp, rw.len);
        sync_sessions_after_pairing_change(c);
        return;
    }

    if (method == HAP_METHOD_LIST_PAIRINGS) {
        for (int i = 0; i < g_num_pairings; i++) {
            if (i > 0) tlv_write_separator(&rw);
            tlv_write_str(&rw, TLV_IDENTIFIER, g_pairings[i].id);
            tlv_write_bytes(&rw, TLV_PUBLIC_KEY, g_pairings[i].ltpk, 32);
            tlv_write_u8(&rw, TLV_PERMISSIONS, g_pairings[i].perm);
        }
        conn_send_http(c, "200 OK", "application/pairing+tlv8", resp, rw.len);
        return;
    }

    send_tlv_error(c, 0x02, HAP_ERR_UNKNOWN);
}

/* ======================== 配件能力过滤与状态映射 ======================== */

static int acc_is_enabled_live(int aid) {
    switch (aid) {
        case 1: case 3: case 4: case 5: case 9: case 10: case 12: case 35:
            return 1;
        case 2:  return g_car.has_drv_seat_heat;
        case 6:  return g_car.has_psg_seat_heat;
        case 7:  return g_car.has_drv_seat_vent;
        case 8:  return g_car.has_psg_seat_vent;
        case 11: return g_car.has_aircare;
        case 13: return g_car.has_swh;
        case 14: return g_car.has_row2;
        /* v2.1 全部扩展配件严格按原厂 ViewOptions 与有效传感器动态过滤，彻底消灭低配车僵尸开关 */
        case 15: return g_car.has_ambient;
        case 16: return g_car.has_drv_massage;
        case 17: return g_car.has_psg_massage;
        case 18: return g_car.has_drive_mode && g_car.has_sport_mode;
        case 19: return g_car.has_drive_mode && g_car.has_offroad_mode;
        case 20: return g_car.has_air_suspension;
        case 21: return g_car.has_start_stop;
        case 22: return g_car.has_hud;
        case 23: return g_car.has_hud && g_car.has_hud_snow;
        case 24: return g_car.has_cabin_sensor;
        case 25: return g_car.has_outside_sensor;
        case 26: return g_car.has_oil_sensor;
        case 27: return g_car.has_fuel_sensor;
        case 28: return g_car.has_parked_sensor;
        case 29: return g_car.has_air_suspension;
        case 30: return g_car.has_drive_mode && g_car.has_eco_mode;
        case 31: return g_car.has_drive_mode && g_car.has_comfort_mode;
        case 32: return g_car.has_drive_mode && g_car.has_normal_mode;
        case 33: return g_car.has_drive_mode && g_car.has_snow_mode;
        case 34: return g_car.has_drive_mode && g_car.has_individual_mode;
        default: return 0;
    }
}

static int acc_is_enabled(int aid) {
    /* 实车模式一旦落盘有效 g_saved_cap_mask，对外 /accessories 与 /characteristics 严格与已提交掩码一致，
       确保目录与 c# 永不撕裂；新增/缩容统一由 sync_caps_and_maybe_bump_config() 防抖提交并递增 c#。 */
    if (!g_car.mock_mode && g_saved_cap_mask != 0 && aid >= 1 && aid <= 63) {
        return (g_saved_cap_mask & (1ULL << (unsigned)aid)) != 0;
    }
    return acc_is_enabled_live(aid);
}

static uint64_t compute_live_cap_mask(void) {
    uint64_t mask = 0;
    for (int i = 0; i < NUM_ACC_DEFS; i++) {
        int aid = k_acc_defs[i].aid;
        if (aid >= 1 && aid <= 63 && acc_is_enabled_live(aid)) {
            mask |= (1ULL << (unsigned)aid);
        }
    }
    return mask;
}

static int count_enabled_accessories(void) {
    int n = 0;
    for (int i = 0; i < NUM_ACC_DEFS; i++) {
        if (acc_is_enabled(k_acc_defs[i].aid)) n++;
    }
    return n;
}

static void sync_caps_and_maybe_bump_config(int allow_mdns_update) {
    /* 硬门控：非 mock 模式下未拿到后端 ready + view_opts_ready 前严禁改写 state.dat 掩码或递增 c# */
    if (!g_car.mock_mode) {
        if (!g_car.ready || !g_car.view_opts_ready) return;
        if (g_saved_cap_mask != 0 && !g_car.ext_view_opts_ready
            && g_start_mono > 0 && (mono_sec() - g_start_mono) < 30) {
            return;
        }
    }
    uint64_t cur_mask = compute_live_cap_mask();
    if (g_saved_cap_mask == 0) {
        g_saved_cap_mask = cur_mask;
        g_pending_shrink_mask = 0;
        g_pending_shrink_hits = 0;
        state_save();
        return;
    }
    /* 遥测传感器位(aid 24~28)一旦在 state.dat 中启用，只增不减，彻底根治冷热车油温/无dash.state 导致的 19<->23<->24 跳动 */
    cur_mask |= (g_saved_cap_mask & SENSOR_AID_MASK);
    /* 后端 extViewOptsReady 尚未就绪时，保留历史扩展配件位(aid 15~23, 29~34)不误删 */
    if (!g_car.mock_mode && !g_car.ext_view_opts_ready) {
        cur_mask |= (g_saved_cap_mask & EXT_AID_MASK);
    }

    if (cur_mask == g_saved_cap_mask) {
        g_pending_shrink_mask = 0;
        g_pending_shrink_hits = 0;
        return;
    }

    uint64_t added = cur_mask & ~g_saved_cap_mask;
    uint64_t removed = g_saved_cap_mask & ~cur_mask;
    uint64_t next_mask = g_saved_cap_mask | added;

    if (removed != 0) {
        if (removed == g_pending_shrink_mask) {
            g_pending_shrink_hits++;
        } else {
            g_pending_shrink_mask = removed;
            g_pending_shrink_hits = 1;
        }
        if (g_pending_shrink_hits >= SHRINK_DEBOUNCE_HITS) {
            next_mask &= ~removed;
            g_pending_shrink_mask = 0;
            g_pending_shrink_hits = 0;
        } else {
            /* 尚未达到缩容防抖确认次数：暂保留旧位；若有新增位则先合入新增位 */
            if (added == 0) return;
        }
    } else {
        g_pending_shrink_mask = 0;
        g_pending_shrink_hits = 0;
    }

    if (next_mask != g_saved_cap_mask) {
        uint64_t old_mask = g_saved_cap_mask;
        g_saved_cap_mask = next_mask;
        g_config_num++;
        /* 按 HAP R2 规范：c# 合法范围为 1..65535，溢出时回绕至 1 */
        if (g_config_num > 65535u || g_config_num == 0u) g_config_num = 1u;
        state_save();
        printf("[CAPS] Accessory mask changed 0x%016llx -> 0x%016llx (%d accs), bumped c#=%u\n",
               (unsigned long long)old_mask, (unsigned long long)next_mask,
               count_enabled_accessories(), (unsigned)g_config_num);
        if (allow_mdns_update && g_mdns.enabled) {
            hap_mdns_update_state(&g_mdns, g_num_pairings > 0, g_config_num);
        }
    }
}

static const acc_def_t *find_acc_def(int aid) {
    for (int i = 0; i < NUM_ACC_DEFS; i++) {
        if (k_acc_defs[i].aid == aid) return &k_acc_defs[i];
    }
    return NULL;
}

static int seat3_level_to_pct(int lvl) {
    if (lvl <= 0) return 0;
    if (lvl == 1) return 33;
    if (lvl == 2) return 66;
    return 100;
}

/* 结合当前档位 cur (0..3) 将 HomeKit 百分比映射为 3 档设备档位：
 * 1) minStep=1 下 Siri 识别“1档/2档/3档”直接下发 1/2/3 时精准映射为对应档位；
 * 2) 解决 Siri 在 3 档说“调低一点”下发 85%~90% 或在 1 档说“调高一点”下发 40%~45% 时档位纹丝不动的问题。 */
static int pct_to_seat3_level(double pct, int cur) {
    if (pct <= 0.5) return 0;
    if (pct >= 1.5 && pct <= 2.5) return 2;
    if (pct > 2.5 && pct <= 3.5) return 3;
    if (pct >= 96.0) return 3;
    if (cur == 3 && pct >= 67.0 && pct <= 95.0) return 2;
    if (cur == 1 && pct >= 35.0 && pct <= 50.0) return 2;
    if (cur == 2 && pct <= 48.0) return 1;
    if (pct <= 35.0) return 1;
    if (pct <= 75.0) return 2;
    return 3;
}

static int get_seat3_level(int aid) {
    switch (aid) {
        case 2:  return g_car.drv_seat_heat;
        case 6:  return g_car.psg_seat_heat;
        case 7:  return g_car.drv_seat_vent;
        case 8:  return g_car.psg_seat_vent;
        case 13: return g_car.swh_level;
        default: return 0;
    }
}

static const char *get_seat3_key(int aid) {
    switch (aid) {
        case 2:  return "drv_seat_heat";
        case 6:  return "psg_seat_heat";
        case 7:  return "drv_seat_vent";
        case 8:  return "psg_seat_vent";
        case 13: return "swh";
        default: return NULL;
    }
}

static int acfan_min_step(void) {
    int maxs = g_car.fan_max_steps > 0 ? g_car.fan_max_steps : 7;
    int step = 100 / maxs;
    return step > 0 ? step : 14;
}

static int acfan_level_to_pct(void) {
    if (!g_car.hvac_on || g_car.fan_level <= 0) return 0;
    int maxs = g_car.fan_max_steps > 0 ? g_car.fan_max_steps : 7;
    if (g_car.fan_level >= maxs) return 100;
    return g_car.fan_level * acfan_min_step();
}

static int pct_to_acfan_level(double pct) {
    if (pct <= 0.5) return 0;
    int maxs = g_car.fan_max_steps > 0 ? g_car.fan_max_steps : 7;
    int lvl = (int)((pct * (double)maxs / 100.0) + 0.5);
    if (lvl < 1) lvl = 1;
    if (lvl > maxs) lvl = maxs;
    return lvl;
}

static double get_thermo_temp(int aid) {
    if (aid == 5) return g_car.psg_temp_c;
    if (aid == 14) return g_car.rear_temp_c;
    return g_car.drv_temp_c;
}

static int get_thermo_on(int aid) {
    if (aid == 14) return g_car.row2_on;
    return g_car.hvac_on;
}

static int get_thermo_curr_mode(int aid) {
    if (!get_thermo_on(aid)) return 0;
    return (get_thermo_temp(aid) >= 23.0) ? 1 : 2;
}

static int get_switch_on(int aid) {
    switch (aid) {
        case 4:  return g_car.defrost_on;
        case 9:  return g_car.rear_defrost_on;
        case 10: return g_car.recirc_on;
        case 11: return g_car.aircare_on;
        case 16: return g_car.drv_massage_on;
        case 17: return g_car.psg_massage_on;
        case 18: return strcmp(g_car.drive_mode, "sport") == 0;
        case 19: return strcmp(g_car.drive_mode, "offroad") == 0;
        case 20: return g_car.suspension_lift_on;
        case 21: return !g_car.start_stop_off; /* 正向极性：true=自动启停开，false=自动启停关 */
        case 22: return g_car.hud_on;
        case 23: return g_car.hud_snow_mode;
        case 29: return g_car.suspension_loading_on;
        case 30: return strcmp(g_car.drive_mode, "eco") == 0;
        case 31: return strcmp(g_car.drive_mode, "comfort") == 0;
        case 32: return strcmp(g_car.drive_mode, "normal") == 0;
        case 33: return strcmp(g_car.drive_mode, "snow") == 0;
        case 34: return strcmp(g_car.drive_mode, "individual") == 0;
        case 35: return g_car.ac_on;
        default: return 0;
    }
}

static double get_temp_sensor_val(int aid) {
    if (aid == 24) return g_car.cabin_temp_c;
    if (aid == 25) return g_car.outside_temp_c;
    if (aid == 26) return g_car.oil_temp_c;
    return 20.0;
}

/* ======================== /accessories & /characteristics (dynbuf) ======================== */

static void db_append_acc_info(dynbuf_t *db, const acc_def_t *d) {
    db_printf(db,
        "{\"aid\":%d,\"services\":["
          "{\"iid\":1,\"type\":\"3E\",\"characteristics\":["
            "{\"iid\":2,\"type\":\"14\",\"perms\":[\"pw\"],\"format\":\"bool\"},"
            "{\"iid\":3,\"type\":\"20\",\"perms\":[\"pr\"],\"format\":\"string\",\"value\":\"VW Touareg\"},"
            "{\"iid\":4,\"type\":\"21\",\"perms\":[\"pr\"],\"format\":\"string\",\"value\":\"%s\"},"
            "{\"iid\":5,\"type\":\"23\",\"perms\":[\"pr\"],\"format\":\"string\",\"value\":\"%s\"},"
            "{\"iid\":6,\"type\":\"30\",\"perms\":[\"pr\"],\"format\":\"string\",\"value\":\"%s\"},"
            "{\"iid\":7,\"type\":\"52\",\"perms\":[\"pr\"],\"format\":\"string\",\"value\":\"2.0.0\"}"
          "]},",
        d->aid, d->model, d->name, d->serial);
}

/* 目录保留离线传感器，值只能来自本次有效采样。 */
static const char *sensor_value(int aid, char *buf, size_t cap) {
    if (!acc_is_enabled_live(aid)) return "null";
    if (aid == 27) snprintf(buf, cap, "%d", g_car.fuel_pct);
    else if (aid == 28) snprintf(buf, cap, "%d", g_car.parked ? 1 : 0);
    else snprintf(buf, cap, "%.1f", get_temp_sensor_val(aid));
    return buf;
}

static void handle_get_accessories(hap_conn_t *c) {
    if (!c->encrypted) {
        conn_send_http(c, "401 Unauthorized", "application/hap+json", NULL, 0);
        return;
    }
    car_bridge_refresh(&g_car);

    dynbuf_t db;
    if (db_init(&db, 32768) != 0) {
        conn_send_http(c, "500 Internal Server Error", "application/hap+json", NULL, 0);
        return;
    }
    db_printf(&db, "{\"accessories\":[");
    int first = 1;

    for (int i = 0; i < NUM_ACC_DEFS; i++) {
        const acc_def_t *d = &k_acc_defs[i];
        if (!acc_is_enabled(d->aid)) continue;

        if (!first) db_printf(&db, ",");
        first = 0;

        db_append_acc_info(&db, d);
        char reading[48];

        if (d->kind == ACC_BRIDGE) {
            db_printf(&db,
                "{\"iid\":8,\"type\":\"A2\",\"characteristics\":["
                  "{\"iid\":9,\"type\":\"37\",\"perms\":[\"pr\"],\"format\":\"string\",\"value\":\"1.1.0\"}"
                "]}");
        } else if (d->kind == ACC_SEAT3) {
            int lvl = get_seat3_level(d->aid);
            int pct = seat3_level_to_pct(lvl);
            db_printf(&db,
                "{\"iid\":8,\"type\":\"40\",\"primary\":true,\"characteristics\":["
                  "{\"iid\":9,\"type\":\"23\",\"perms\":[\"pr\"],\"format\":\"string\",\"value\":\"%s\"},"
                  "{\"iid\":10,\"type\":\"25\",\"perms\":[\"pr\",\"pw\",\"ev\"],\"format\":\"bool\",\"value\":%s},"
                  "{\"iid\":11,\"type\":\"29\",\"perms\":[\"pr\",\"pw\",\"ev\"],\"format\":\"float\",\"unit\":\"percentage\",\"minValue\":0,\"maxValue\":100,\"minStep\":1,\"value\":%d}"
                "]}",
                d->name, lvl > 0 ? "true" : "false", pct);
        } else if (d->kind == ACC_ACFAN) {
            int pct = acfan_level_to_pct();
            db_printf(&db,
                "{\"iid\":8,\"type\":\"40\",\"primary\":true,\"characteristics\":["
                  "{\"iid\":9,\"type\":\"23\",\"perms\":[\"pr\"],\"format\":\"string\",\"value\":\"%s\"},"
                  "{\"iid\":10,\"type\":\"25\",\"perms\":[\"pr\",\"pw\",\"ev\"],\"format\":\"bool\",\"value\":%s},"
                  "{\"iid\":11,\"type\":\"29\",\"perms\":[\"pr\",\"pw\",\"ev\"],\"format\":\"float\",\"unit\":\"percentage\",\"minValue\":0,\"maxValue\":100,\"minStep\":1,\"value\":%d}"
                "]}",
                d->name, (g_car.hvac_on && g_car.fan_level > 0) ? "true" : "false", pct);
        } else if (d->kind == ACC_THERMO) {
            double tc = get_thermo_temp(d->aid);
            int on = get_thermo_on(d->aid);
            db_printf(&db,
                "{\"iid\":8,\"type\":\"4A\",\"primary\":true,\"characteristics\":["
                  "{\"iid\":9,\"type\":\"23\",\"perms\":[\"pr\"],\"format\":\"string\",\"value\":\"%s\"},"
                  "{\"iid\":10,\"type\":\"F\",\"perms\":[\"pr\",\"ev\"],\"format\":\"uint8\",\"minValue\":0,\"maxValue\":2,\"minStep\":1,\"value\":%d},"
                  "{\"iid\":11,\"type\":\"33\",\"perms\":[\"pr\",\"pw\",\"ev\"],\"format\":\"uint8\",\"minValue\":0,\"maxValue\":3,\"minStep\":1,\"value\":%d},"
                  "{\"iid\":12,\"type\":\"11\",\"perms\":[\"pr\",\"ev\"],\"format\":\"float\",\"unit\":\"celsius\",\"minValue\":0,\"maxValue\":50,\"minStep\":0.5,\"value\":%.1f},"
                  "{\"iid\":13,\"type\":\"35\",\"perms\":[\"pr\",\"pw\",\"ev\"],\"format\":\"float\",\"unit\":\"celsius\",\"minValue\":16,\"maxValue\":29.5,\"minStep\":0.5,\"value\":%.1f},"
                  "{\"iid\":14,\"type\":\"36\",\"perms\":[\"pr\",\"pw\",\"ev\"],\"format\":\"uint8\",\"minValue\":0,\"maxValue\":1,\"minStep\":1,\"value\":0}"
                "]}",
                d->name, get_thermo_curr_mode(d->aid), on ? 3 : 0, tc, tc);
        } else if (d->kind == ACC_SWITCH) {
            db_printf(&db,
                "{\"iid\":8,\"type\":\"49\",\"primary\":true,\"characteristics\":["
                  "{\"iid\":9,\"type\":\"23\",\"perms\":[\"pr\"],\"format\":\"string\",\"value\":\"%s\"},"
                  "{\"iid\":10,\"type\":\"25\",\"perms\":[\"pr\",\"pw\",\"ev\"],\"format\":\"bool\",\"value\":%s}"
                "]}",
                d->name, get_switch_on(d->aid) ? "true" : "false");
        } else if (d->kind == ACC_LIGHTBULB) {
            db_printf(&db,
                "{\"iid\":8,\"type\":\"43\",\"primary\":true,\"characteristics\":["
                  "{\"iid\":9,\"type\":\"23\",\"perms\":[\"pr\"],\"format\":\"string\",\"value\":\"%s\"},"
                  "{\"iid\":10,\"type\":\"25\",\"perms\":[\"pr\",\"pw\",\"ev\"],\"format\":\"bool\",\"value\":%s},"
                  "{\"iid\":11,\"type\":\"8\",\"perms\":[\"pr\",\"pw\",\"ev\"],\"format\":\"int\",\"unit\":\"percentage\",\"minValue\":0,\"maxValue\":100,\"minStep\":1,\"value\":%d},"
                  "{\"iid\":12,\"type\":\"13\",\"perms\":[\"pr\",\"pw\",\"ev\"],\"format\":\"float\",\"unit\":\"arcdegrees\",\"minValue\":0,\"maxValue\":360,\"minStep\":1,\"value\":%.1f},"
                  "{\"iid\":13,\"type\":\"2F\",\"perms\":[\"pr\",\"pw\",\"ev\"],\"format\":\"float\",\"unit\":\"percentage\",\"minValue\":0,\"maxValue\":100,\"minStep\":1,\"value\":%.1f}"
                "]}",
                d->name, g_car.ambient_on ? "true" : "false", g_car.ambient_brightness,
                g_car.ambient_hue, g_car.ambient_sat);
        } else if (d->kind == ACC_TEMPSENSOR) {
            double maxv = (d->aid == 26) ? 200.0 : 100.0;
            db_printf(&db,
                "{\"iid\":8,\"type\":\"8A\",\"primary\":true,\"characteristics\":["
                  "{\"iid\":9,\"type\":\"23\",\"perms\":[\"pr\"],\"format\":\"string\",\"value\":\"%s\"},"
                  "{\"iid\":10,\"type\":\"11\",\"perms\":[\"pr\",\"ev\"],\"format\":\"float\",\"unit\":\"celsius\",\"minValue\":-40,\"maxValue\":%.0f,\"minStep\":0.1,\"value\":%s}"
                "]}",
                d->name, maxv, sensor_value(d->aid, reading, sizeof(reading)));
        } else if (d->kind == ACC_HUMIDSENSOR) {
            db_printf(&db,
                "{\"iid\":8,\"type\":\"82\",\"primary\":true,\"characteristics\":["
                  "{\"iid\":9,\"type\":\"23\",\"perms\":[\"pr\"],\"format\":\"string\",\"value\":\"%s\"},"
                  "{\"iid\":10,\"type\":\"10\",\"perms\":[\"pr\",\"ev\"],\"format\":\"float\",\"unit\":\"percentage\",\"minValue\":0,\"maxValue\":100,\"minStep\":1,\"value\":%s}"
                "]}",
                d->name, sensor_value(d->aid, reading, sizeof(reading)));
        } else if (d->kind == ACC_OCCUPANCY) {
            db_printf(&db,
                "{\"iid\":8,\"type\":\"86\",\"primary\":true,\"characteristics\":["
                  "{\"iid\":9,\"type\":\"23\",\"perms\":[\"pr\"],\"format\":\"string\",\"value\":\"%s\"},"
                  "{\"iid\":10,\"type\":\"71\",\"perms\":[\"pr\",\"ev\"],\"format\":\"uint8\",\"minValue\":0,\"maxValue\":1,\"minStep\":1,\"value\":%s}"
                "]}",
                d->name, sensor_value(d->aid, reading, sizeof(reading)));
        }

        db_printf(&db, "]}");
    }

    db_printf(&db, "]}");
    if (db.oom) {
        conn_send_http(c, "500 Internal Server Error", "application/hap+json", NULL, 0);
    } else {
        conn_send_http(c, "200 OK", "application/hap+json", (const uint8_t *)db.data, db.len);
    }
    db_free(&db);
}

static int format_char_value(int aid, int iid, char *out, size_t cap) {
    const acc_def_t *d = find_acc_def(aid);
    if (!d || !acc_is_enabled(aid)) return -1;

    if (iid == 3) { snprintf(out, cap, "\"VW Touareg\""); return 0; }
    if (iid == 4) { snprintf(out, cap, "\"%s\"", d->model); return 0; }
    if (iid == 5) { snprintf(out, cap, "\"%s\"", d->name); return 0; }
    if (iid == 6) { snprintf(out, cap, "\"%s\"", d->serial); return 0; }
    if (iid == 7) { snprintf(out, cap, "\"2.0.0\""); return 0; }
    if (iid == 9) {
        if (d->kind == ACC_BRIDGE) snprintf(out, cap, "\"1.1.0\"");
        else snprintf(out, cap, "\"%s\"", d->name);
        return 0;
    }

    if (d->kind == ACC_SEAT3) {
        int lvl = get_seat3_level(aid);
        if (iid == 10) { snprintf(out, cap, "%s", lvl > 0 ? "true" : "false"); return 0; }
        if (iid == 11) { snprintf(out, cap, "%d", seat3_level_to_pct(lvl)); return 0; }
        return -1;
    }
    if (d->kind == ACC_ACFAN) {
        if (iid == 10) { snprintf(out, cap, "%s", (g_car.hvac_on && g_car.fan_level > 0) ? "true" : "false"); return 0; }
        if (iid == 11) { snprintf(out, cap, "%d", acfan_level_to_pct()); return 0; }
        return -1;
    }
    if (d->kind == ACC_THERMO) {
        if (iid == 10) { snprintf(out, cap, "%d", get_thermo_curr_mode(aid)); return 0; }
        if (iid == 11) { snprintf(out, cap, "%d", get_thermo_on(aid) ? 3 : 0); return 0; }
        if (iid == 12) { snprintf(out, cap, "%.1f", get_thermo_temp(aid)); return 0; }
        if (iid == 13) { snprintf(out, cap, "%.1f", get_thermo_temp(aid)); return 0; }
        if (iid == 14) { snprintf(out, cap, "0"); return 0; }
        return -1;
    }
    if (d->kind == ACC_SWITCH) {
        if (iid == 10) { snprintf(out, cap, "%s", get_switch_on(aid) ? "true" : "false"); return 0; }
        return -1;
    }
    if (d->kind == ACC_LIGHTBULB) {
        if (iid == 10) { snprintf(out, cap, "%s", g_car.ambient_on ? "true" : "false"); return 0; }
        if (iid == 11) { snprintf(out, cap, "%d", g_car.ambient_brightness); return 0; }
        if (iid == 12) { snprintf(out, cap, "%.1f", g_car.ambient_hue); return 0; }
        if (iid == 13) { snprintf(out, cap, "%.1f", g_car.ambient_sat); return 0; }
        return -1;
    }
    if (d->kind == ACC_TEMPSENSOR || d->kind == ACC_HUMIDSENSOR || d->kind == ACC_OCCUPANCY) {
        if (iid != 10) return -1;
        if (sensor_value(aid, out, cap) != out) return -2;
        return 0;
    }
    return -1;
}

/* ======================== EVENT/1.0 200 OK 广播推送 ======================== */

static void hap_broadcast_events(
    const hap_conn_t *exclude,
    const ev_sub_t *changed,
    int n_changed
) {
    if (n_changed <= 0) return;
    for (int ci = 0; ci < MAX_CONNS; ci++) {
        hap_conn_t *tc = &g_conns[ci];
        if (tc->fd < 0 || !tc->encrypted || tc == exclude || tc->ev_sub_count <= 0) continue;

        dynbuf_t db;
        if (db_init(&db, 512) != 0) continue;
        db_printf(&db, "{\"characteristics\":[");
        int matched = 0;
        for (int k = 0; k < n_changed; k++) {
            int aid = changed[k].aid;
            int iid = changed[k].iid;
            if (!conn_ev_has(tc, aid, iid)) continue;
            char valbuf[96];
            if (format_char_value(aid, iid, valbuf, sizeof(valbuf)) == 0) {
                if (matched > 0) db_printf(&db, ",");
                db_printf(&db, "{\"aid\":%d,\"iid\":%d,\"value\":%s}", aid, iid, valbuf);
                matched++;
            }
        }
        db_printf(&db, "]}");
        if (matched > 0 && !db.oom) {
            printf("[HAP_EVENT] Push %d chars to %s\n", matched, tc->peer_ip);
            if (conn_send_hap_event(tc, (const uint8_t *)db.data, db.len) != 0 || tc->write_failed) {
                printf("[HAP_EVENT] Write timeout/error to %s, closing slow client\n", tc->peer_ip);
                conn_close_reason(tc, "event_write_err");
            }
        }
        db_free(&db);
    }
}

static void add_changed(ev_sub_t *list, int *n, int maxn, int aid, int iid) {
    if (*n >= maxn) return;
    for (int i = 0; i < *n; i++) {
        if (list[i].aid == aid && list[i].iid == iid) return;
    }
    list[*n].aid = aid;
    list[*n].iid = iid;
    (*n)++;
}

static double abs_d(double x) { return x < 0.0 ? -x : x; }

static void emit_state_diff_events(const hap_conn_t *exclude, const car_state_t *a, const car_state_t *b) {
    ev_sub_t chg[96];
    const int cap = (int)(sizeof(chg) / sizeof(chg[0]));
    int n = 0;
    memset(chg, 0, sizeof(chg));

    if (a->drv_seat_heat != b->drv_seat_heat) { add_changed(chg, &n, cap, 2, 10); add_changed(chg, &n, cap, 2, 11); }
    if (a->hvac_on != b->hvac_on) { add_changed(chg, &n, cap, 3, 10); add_changed(chg, &n, cap, 3, 11); add_changed(chg, &n, cap, 5, 10); add_changed(chg, &n, cap, 5, 11); add_changed(chg, &n, cap, 12, 10); }
    if (abs_d(a->drv_temp_c - b->drv_temp_c) >= 0.05) { add_changed(chg, &n, cap, 3, 12); add_changed(chg, &n, cap, 3, 13); }
    if (a->defrost_on != b->defrost_on) add_changed(chg, &n, cap, 4, 10);
    if (abs_d(a->psg_temp_c - b->psg_temp_c) >= 0.05) { add_changed(chg, &n, cap, 5, 12); add_changed(chg, &n, cap, 5, 13); }
    if (a->psg_seat_heat != b->psg_seat_heat) { add_changed(chg, &n, cap, 6, 10); add_changed(chg, &n, cap, 6, 11); }
    if (a->drv_seat_vent != b->drv_seat_vent) { add_changed(chg, &n, cap, 7, 10); add_changed(chg, &n, cap, 7, 11); }
    if (a->psg_seat_vent != b->psg_seat_vent) { add_changed(chg, &n, cap, 8, 10); add_changed(chg, &n, cap, 8, 11); }
    if (a->rear_defrost_on != b->rear_defrost_on) add_changed(chg, &n, cap, 9, 10);
    if (a->recirc_on != b->recirc_on) add_changed(chg, &n, cap, 10, 10);
    if (a->aircare_on != b->aircare_on) add_changed(chg, &n, cap, 11, 10);
    if (a->ac_on != b->ac_on) add_changed(chg, &n, cap, 35, 10);
    if (a->fan_level != b->fan_level) { add_changed(chg, &n, cap, 12, 10); add_changed(chg, &n, cap, 12, 11); }
    if (a->swh_level != b->swh_level) { add_changed(chg, &n, cap, 13, 10); add_changed(chg, &n, cap, 13, 11); }
    if (a->row2_on != b->row2_on || abs_d(a->rear_temp_c - b->rear_temp_c) >= 0.05) { add_changed(chg, &n, cap, 14, 11); add_changed(chg, &n, cap, 14, 13); }

    /* v2.0 扩展与传感器 */
    if (a->ambient_on != b->ambient_on) add_changed(chg, &n, cap, 15, 10);
    if (a->ambient_brightness != b->ambient_brightness) add_changed(chg, &n, cap, 15, 11);
    if (abs_d(a->ambient_hue - b->ambient_hue) >= 0.5) add_changed(chg, &n, cap, 15, 12);
    if (abs_d(a->ambient_sat - b->ambient_sat) >= 0.5) add_changed(chg, &n, cap, 15, 13);
    if (a->drv_massage_on != b->drv_massage_on) add_changed(chg, &n, cap, 16, 10);
    if (a->psg_massage_on != b->psg_massage_on) add_changed(chg, &n, cap, 17, 10);
    if (strcmp(a->drive_mode, b->drive_mode) != 0) {
        add_changed(chg, &n, cap, 18, 10);
        add_changed(chg, &n, cap, 19, 10);
        add_changed(chg, &n, cap, 30, 10);
        add_changed(chg, &n, cap, 31, 10);
        add_changed(chg, &n, cap, 32, 10);
        add_changed(chg, &n, cap, 33, 10);
        add_changed(chg, &n, cap, 34, 10);
    }
    if (a->suspension_lift_on != b->suspension_lift_on) add_changed(chg, &n, cap, 20, 10);
    if (a->suspension_loading_on != b->suspension_loading_on) add_changed(chg, &n, cap, 29, 10);
    if (a->start_stop_off != b->start_stop_off) add_changed(chg, &n, cap, 21, 10);
    if (a->hud_on != b->hud_on) add_changed(chg, &n, cap, 22, 10);
    if (a->hud_snow_mode != b->hud_snow_mode) add_changed(chg, &n, cap, 23, 10);
    if (a->has_cabin_sensor != b->has_cabin_sensor || abs_d(a->cabin_temp_c - b->cabin_temp_c) >= 0.1) add_changed(chg, &n, cap, 24, 10);
    if (a->has_outside_sensor != b->has_outside_sensor || abs_d(a->outside_temp_c - b->outside_temp_c) >= 0.1) add_changed(chg, &n, cap, 25, 10);
    if (a->has_oil_sensor != b->has_oil_sensor || abs_d(a->oil_temp_c - b->oil_temp_c) >= 0.5) add_changed(chg, &n, cap, 26, 10);
    if (a->has_fuel_sensor != b->has_fuel_sensor || a->fuel_pct != b->fuel_pct) add_changed(chg, &n, cap, 27, 10);
    if (a->has_parked_sensor != b->has_parked_sensor || a->parked != b->parked) add_changed(chg, &n, cap, 28, 10);

    if (n > 0) {
        hap_broadcast_events(exclude, chg, n);
    }
}

static void handle_get_characteristics(hap_conn_t *c, const char *query) {
    if (!c->encrypted) {
        conn_send_http(c, "401 Unauthorized", "application/hap+json", NULL, 0);
        return;
    }
    car_bridge_refresh(&g_car);

    const char *idp = strstr(query, "id=");
    if (!idp) {
        conn_send_http(c, "400 Bad Request", "application/hap+json", NULL, 0);
        return;
    }
    idp += 3;

    dynbuf_t db;
    if (db_init(&db, 4096) != 0) {
        conn_send_http(c, "500 Internal Server Error", "application/hap+json", NULL, 0);
        return;
    }
    db_printf(&db, "{\"characteristics\":[");
    int count = 0;
    int any_err = 0;

    while (*idp && *idp != '&') {
        int aid = atoi(idp);
        const char *dot = strchr(idp, '.');
        if (!dot) break;
        int iid = atoi(dot + 1);

        char valbuf[96];
        int rc = format_char_value(aid, iid, valbuf, sizeof(valbuf));
        int ok = (rc == 0);
        if (!ok) any_err = 1;

        if (count > 0) db_printf(&db, ",");
        if (ok) {
            db_printf(&db, "{\"aid\":%d,\"iid\":%d,\"value\":%s}", aid, iid, valbuf);
        } else {
            db_printf(&db, "{\"aid\":%d,\"iid\":%d,\"status\":%d}", aid, iid, rc == -2 ? -70402 : -70409);
        }
        count++;

        while (*idp && *idp != ',' && *idp != '&' && *idp != '%') idp++;
        if (*idp == ',') idp++;
        else if (idp[0] == '%' && (idp[1] == '2') && (idp[2] == 'C' || idp[2] == 'c')) idp += 3;
        else break;
    }
    db_printf(&db, "]}");

    if (db.oom) {
        conn_send_http(c, "500 Internal Server Error", "application/hap+json", NULL, 0);
    } else {
        conn_send_http(c, any_err ? "207 Multi-Status" : "200 OK",
                       "application/hap+json", (const uint8_t *)db.data, db.len);
    }
    db_free(&db);
}

typedef struct {
    int aid;
    int iid;
    int has_val;
    int has_ev;
    int ev_val;
    int want_resp;
    char val[32];
} put_item_t;

static int parse_bool_val(const char *s) {
    return (strncmp(s, "true", 4) == 0 || atoi(s) != 0) ? 1 : 0;
}

static int apply_single_nonfan_write(int aid, int iid, const char *val_str) {
    const acc_def_t *d = find_acc_def(aid);
    if (!d || !acc_is_enabled(aid)) return -70404;
    if (iid == 2) return 0; /* Identify */

    printf("[HAP_SET] aid=%d (%s) iid=%d value=%s\n", aid, d->name, iid, val_str);

    if (d->kind == ACC_SWITCH && iid == 10) {
        int bval = parse_bool_val(val_str);
        const char *on = bval ? "1" : "0";
        int rc = -1;
        if (aid == 4)       rc = car_bridge_set(&g_car, "defrost", on);
        else if (aid == 9)  rc = car_bridge_set(&g_car, "rear_defrost", on);
        else if (aid == 10) rc = car_bridge_set(&g_car, "recirc", on);
        else if (aid == 11) rc = car_bridge_set(&g_car, "aircare", on);
        else if (aid == 16) rc = car_bridge_set_ext(&g_car, "drv_massage", bval ? "1,2" : "0");
        else if (aid == 17) rc = car_bridge_set_ext(&g_car, "psg_massage", bval ? "1,2" : "0");
        else if (aid == 18) rc = car_bridge_set_ext(&g_car, "drive_mode", bval ? "sport" : "normal");
        else if (aid == 19) rc = car_bridge_set_ext(&g_car, "drive_mode", bval ? "offroad" : "normal");
        else if (aid == 20) rc = car_bridge_set_ext(&g_car, "suspension_lift", on);
        else if (aid == 21) rc = car_bridge_set_ext(&g_car, "start_stop_off", bval ? "0" : "1");
        else if (aid == 22) rc = car_bridge_set_ext(&g_car, "hud_on", on);
        else if (aid == 23) rc = car_bridge_set_ext(&g_car, "hud_snow", on);
        else if (aid == 29) rc = car_bridge_set_ext(&g_car, "suspension_loading", on);
        else if (aid == 30) rc = car_bridge_set_ext(&g_car, "drive_mode", bval ? "eco" : "normal");
        else if (aid == 31) rc = car_bridge_set_ext(&g_car, "drive_mode", bval ? "comfort" : "normal");
        else if (aid == 32) rc = car_bridge_set_ext(&g_car, "drive_mode", "normal");
        else if (aid == 33) rc = car_bridge_set_ext(&g_car, "drive_mode", bval ? "snow" : "normal");
        else if (aid == 34) rc = car_bridge_set_ext(&g_car, "drive_mode", bval ? "individual" : "normal");
        else if (aid == 35) rc = car_bridge_set(&g_car, "ac", on);
        else return -70404;
        return (rc == 0) ? 0 : -70402;
    }

    if (d->kind == ACC_THERMO) {
        if (iid == 11) {
            int mode = atoi(val_str);
            int rc = 0;
            if (aid == 14) {
                rc = car_bridge_set(&g_car, "row2_on", mode == 0 ? "0" : "1");
            } else if (mode == 0) {
                rc = car_bridge_set(&g_car, "hvac_on", "0");
            } else {
                rc = car_bridge_set(&g_car, "hvac_on", "1");
                if (rc == 0 && mode == 3) rc = car_bridge_set(&g_car, "auto_climate", "1");
            }
            return (rc == 0) ? 0 : -70402;
        }
        if (iid == 13) {
            double t = strtod(val_str, NULL);
            if (t < 16.0) t = 16.0;
            if (t > 29.5) t = 29.5;
            double snapped = ((int)(t * 2.0 + 0.5)) / 2.0;
            char tbuf[16];
            snprintf(tbuf, sizeof(tbuf), "%.1f", snapped);
            const char *k = (aid == 5) ? "psg_temp_c" : (aid == 14 ? "rear_temp_c" : "drv_temp_c");
            return (car_bridge_set(&g_car, k, tbuf) == 0) ? 0 : -70402;
        }
        if (iid == 14) return 0; /* DisplayUnits 固定摄氏度 */
    }
    return -70404;
}

static const char *find_json_key_val(const char *obj, const char *quoted_key) {
    size_t klen = strlen(quoted_key);
    const char *p = obj;
    while ((p = strstr(p, quoted_key)) != NULL) {
        const char *q = p + klen;
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q == ':') {
            q++;
            while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
            return q;
        }
        p += klen;
    }
    return NULL;
}

static int json_val_is_true(const char *v) {
    if (!v) return 0;
    if (strncmp(v, "true", 4) == 0) {
        char nx = v[4];
        return (nx == '\0' || nx == ',' || nx == '}' || nx == ']'
                || nx == ' ' || nx == '\t' || nx == '\r' || nx == '\n');
    }
    if (v[0] == '1') {
        char nx = v[1];
        return (nx == '\0' || nx == ',' || nx == '}' || nx == ']'
                || nx == ' ' || nx == '\t' || nx == '\r' || nx == '\n');
    }
    return 0;
}

static void handle_put_characteristics(hap_conn_t *c, const uint8_t *body, size_t body_len) {
    if (!c->encrypted) {
        conn_send_http(c, "401 Unauthorized", "application/hap+json", NULL, 0);
        return;
    }
    if (body_len > CONN_BUF_CAP) {
        conn_send_http(c, "413 Payload Too Large", "application/hap+json", NULL, 0);
        return;
    }
    char *s = (char *)malloc(body_len + 1);
    if (!s) {
        conn_send_http(c, "500 Internal Server Error", "application/hap+json", NULL, 0);
        return;
    }
    memcpy(s, body, body_len);
    s[body_len] = '\0';

    put_item_t items[64];
    int n_items = 0;
    int any_want_resp = 0;

    const char *arr = strstr(s, "\"characteristics\"");
    const char *p = arr ? strchr(arr, '[') : s;
    while (p && (p = strchr(p, '{')) != NULL && n_items < 64) {
        const char *end = strchr(p, '}');
        if (!end) break;

        size_t obj_len = (size_t)(end - p + 1);
        char obj[256];
        if (obj_len >= sizeof(obj)) obj_len = sizeof(obj) - 1;
        memcpy(obj, p, obj_len);
        obj[obj_len] = '\0';

        const char *pa = strstr(obj, "\"aid\"");
        const char *pi = strstr(obj, "\"iid\"");
        if (pa && pi) {
            const char *ca = strchr(pa, ':');
            const char *ci = strchr(pi, ':');
            if (ca && ci) {
                put_item_t *it = &items[n_items];
                memset(it, 0, sizeof(*it));
                it->aid = atoi(ca + 1);
                it->iid = atoi(ci + 1);

                const char *vr = find_json_key_val(obj, "\"r\"");
                if (vr && json_val_is_true(vr)) {
                    it->want_resp = 1;
                    any_want_resp = 1;
                }

                const char *vev = find_json_key_val(obj, "\"ev\"");
                if (vev) {
                    it->has_ev = 1;
                    it->ev_val = json_val_is_true(vev);
                }

                const char *pv = strstr(obj, "\"value\"");
                if (pv) {
                    const char *cv = strchr(pv, ':');
                    if (cv) {
                        cv++;
                        while (*cv == ' ' || *cv == '\t') cv++;
                        size_t vi = 0;
                        while (*cv && *cv != ',' && *cv != '}' && *cv != ' ' && vi + 1 < sizeof(it->val)) {
                            it->val[vi++] = *cv++;
                        }
                        it->val[vi] = '\0';
                        it->has_val = 1;
                    }
                }
                n_items++;
            }
        }
        p = end + 1;
    }
    free(s);

    car_state_t prev_car = g_car;
    int group_handled[MAX_ACC_ID];
    memset(group_handled, 0, sizeof(group_handled));
    int item_status[64];
    memset(item_status, 0, sizeof(item_status));
    int any_err = 0;

    for (int i = 0; i < n_items; i++) {
        int aid = items[i].aid;
        int iid = items[i].iid;
        if (items[i].has_ev) {
            conn_ev_set(c, aid, iid, items[i].ev_val);
            printf("[HAP_EV_SUB] %s aid=%d iid=%d ev=%d (subs=%d)\n",
                   c->peer_ip, aid, iid, items[i].ev_val, c->ev_sub_count);
        }
        if (!items[i].has_val) continue;
        if (iid == 2) continue; /* Identify */

        const acc_def_t *d = find_acc_def(aid);
        if (!d || !acc_is_enabled(aid)) {
            printf("[HAP_SET_SKIP] aid=%d iid=%d val=%s (def=%d enabled=%d)\n",
                   aid, iid, items[i].val, d != NULL, d ? acc_is_enabled(aid) : 0);
            item_status[i] = -70404;
            any_err = 1;
            continue;
        }

        if (d->kind == ACC_SEAT3 || d->kind == ACC_ACFAN) {
            if (aid >= 0 && aid < MAX_ACC_ID && group_handled[aid]) continue;
            if (aid >= 0 && aid < MAX_ACC_ID) group_handled[aid] = 1;

            int has_on = 0, on_val = 0;
            int has_spd = 0; double spd_val = 0.0;
            for (int j = 0; j < n_items; j++) {
                if (!items[j].has_val || items[j].aid != aid) continue;
                if (items[j].iid == 2) continue;
                if (items[j].iid == 10) { has_on = 1; on_val = parse_bool_val(items[j].val); }
                else if (items[j].iid == 11) { has_spd = 1; spd_val = strtod(items[j].val, NULL); }
                else { item_status[j] = -70404; any_err = 1; }
            }

            int wrc = 0;
            if (has_on || has_spd) {
                if (d->kind == ACC_SEAT3) {
                    const char *k = get_seat3_key(aid);
                    int cur = get_seat3_level(aid);
                    int target = cur;
                    if (has_on && !on_val) {
                        target = 0;
                    } else if (has_spd && spd_val <= 0.5 && has_on && on_val) {
                        /* Siri 同包下发 On=1 + RotationSpeed=0.0 时绝不能误关掉：0 档开默认 3 档，已开启保持当前档位 */
                        target = (cur == 0) ? 3 : cur;
                        printf("[HAP_SET] aid=%d (%s) contradiction on=1 + spd=%.1f (cur=%d) -> keep/default %s=%d\n",
                               aid, d->name, spd_val, cur, k, target);
                    } else if (has_spd) {
                        target = pct_to_seat3_level(spd_val, cur);
                    } else if (has_on && on_val) {
                        target = (cur == 0) ? 3 : cur;
                    }
                    char vbuf[16];
                    snprintf(vbuf, sizeof(vbuf), "%d", target);
                    printf("[HAP_SET] aid=%d (%s) on=%d/%d spd=%d/%.1f -> %s=%s\n",
                           aid, d->name, has_on, on_val, has_spd, spd_val, k, vbuf);
                    wrc = car_bridge_set(&g_car, k, vbuf);
                } else { /* ACC_ACFAN */
                    if (has_on && !on_val) {
                        printf("[HAP_SET] aid=%d (%s) on=%d/%d spd=%d/%.1f -> hvac_on=0\n",
                               aid, d->name, has_on, on_val, has_spd, spd_val);
                        wrc = car_bridge_set(&g_car, "hvac_on", "0");
                    } else if (has_spd && spd_val <= 0.5 && has_on && on_val) {
                        /* Siri 同包下发 On=1 + RotationSpeed=0.0 时绝不能关掉空调或把风速归零 */
                        printf("[HAP_SET] aid=%d (%s) contradiction on=1 + spd=%.1f (hvac_on=%d fan=%d) -> hvac_on=1\n",
                               aid, d->name, spd_val, g_car.hvac_on, g_car.fan_level);
                        wrc = car_bridge_set(&g_car, "hvac_on", "1");
                    } else if (has_spd) {
                        int lvl = pct_to_acfan_level(spd_val);
                        char vbuf[16];
                        snprintf(vbuf, sizeof(vbuf), "%d", lvl);
                        printf("[HAP_SET] aid=%d (%s) on=%d/%d spd=%d/%.1f -> fan_level=%s\n",
                               aid, d->name, has_on, on_val, has_spd, spd_val, vbuf);
                        wrc = car_bridge_set(&g_car, "fan_level", vbuf);
                    } else if (has_on && on_val) {
                        printf("[HAP_SET] aid=%d (%s) on=%d/%d spd=%d/%.1f -> hvac_on=1\n",
                               aid, d->name, has_on, on_val, has_spd, spd_val);
                        wrc = car_bridge_set(&g_car, "hvac_on", "1");
                    }
                }
            }
            if (wrc != 0) {
                any_err = 1;
                for (int j = 0; j < n_items; j++) {
                    if (items[j].has_val && items[j].aid == aid && item_status[j] == 0
                        && (items[j].iid == 10 || items[j].iid == 11)) {
                        item_status[j] = -70402;
                    }
                }
            }
        } else if (d->kind == ACC_LIGHTBULB) {
            /* 氛围灯合并 On(10) + Brightness(11) + Hue(12) + Saturation(13) */
            if (aid >= 0 && aid < MAX_ACC_ID && group_handled[aid]) continue;
            if (aid >= 0 && aid < MAX_ACC_ID) group_handled[aid] = 1;

            int has_on = 0, on_val = 0, has_br = 0, br_val = 70;
            int has_h = 0, has_s = 0;
            double h_val = g_car.ambient_hue, s_val = g_car.ambient_sat;
            for (int j = 0; j < n_items; j++) {
                if (!items[j].has_val || items[j].aid != aid) continue;
                if (items[j].iid == 2) continue;
                if (items[j].iid == 10) { has_on = 1; on_val = parse_bool_val(items[j].val); }
                else if (items[j].iid == 11) { has_br = 1; br_val = atoi(items[j].val); }
                else if (items[j].iid == 12) { has_h = 1; h_val = strtod(items[j].val, NULL); }
                else if (items[j].iid == 13) { has_s = 1; s_val = strtod(items[j].val, NULL); }
                else { item_status[j] = -70404; any_err = 1; }
            }
            int wrc = 0;
            if (has_on || has_br || has_h || has_s) {
                printf("[HAP_SET] aid=%d (%s) on=%d/%d br=%d/%d h=%d/%.1f s=%d/%.1f\n",
                       aid, d->name, has_on, on_val, has_br, br_val, has_h, h_val, has_s, s_val);
                if (has_on && !on_val) {
                    wrc = car_bridge_set_ext(&g_car, "ambient_on", "0");
                } else {
                    if (has_h || has_s) {
                        char hsbuf[32];
                        snprintf(hsbuf, sizeof(hsbuf), "%.1f,%.1f", h_val, s_val);
                        if (car_bridge_set_ext(&g_car, "ambient_hs", hsbuf) != 0) wrc = -1;
                    }
                    if (has_br && br_val <= 0 && has_on && on_val) {
                        /* Siri 同包下发 On=1 + Brightness=0 时绝不能被 0% 误关氛围灯 */
                        printf("[HAP_SET] aid=%d (%s) contradiction on=1 + br=%d (cur_on=%d cur_br=%d) -> keep/on ambient\n",
                               aid, d->name, br_val, g_car.ambient_on, g_car.ambient_brightness);
                        if ((!has_h && !has_s) || g_car.ambient_brightness <= 0) {
                            if (car_bridge_set_ext(&g_car, "ambient_on", "1") != 0) wrc = -1;
                        }
                    } else if (has_br) {
                        char bbuf[16];
                        snprintf(bbuf, sizeof(bbuf), "%d", br_val);
                        if (car_bridge_set_ext(&g_car, "ambient_brightness", bbuf) != 0) wrc = -1;
                    } else if (has_on && on_val && !has_h && !has_s) {
                        if (car_bridge_set_ext(&g_car, "ambient_on", "1") != 0) wrc = -1;
                    }
                }
            }
            if (wrc != 0) {
                any_err = 1;
                for (int j = 0; j < n_items; j++) {
                    if (items[j].has_val && items[j].aid == aid && item_status[j] == 0
                        && items[j].iid >= 10 && items[j].iid <= 13) {
                        item_status[j] = -70402;
                    }
                }
            }
        } else {
            int wrc = apply_single_nonfan_write(aid, iid, items[i].val);
            if (wrc != 0) {
                item_status[i] = wrc;
                any_err = 1;
            }
        }
    }

    if (any_err) {
        dynbuf_t db;
        if (db_init(&db, 512) == 0) {
            db_printf(&db, "{\"characteristics\":[");
            for (int i = 0; i < n_items; i++) {
                if (i > 0) db_printf(&db, ",");
                db_printf(&db, "{\"aid\":%d,\"iid\":%d,\"status\":%d}",
                          items[i].aid, items[i].iid, item_status[i]);
            }
            db_printf(&db, "]}");
            conn_send_http(c, "207 Multi-Status", "application/hap+json", (const uint8_t *)db.data, db.len);
            db_free(&db);
        } else {
            conn_send_http(c, "500 Internal Server Error", "application/hap+json", NULL, 0);
        }
    } else if (any_want_resp) {
        dynbuf_t db;
        if (db_init(&db, 1024) == 0) {
            db_printf(&db, "{\"characteristics\":[");
            int rc = 0;
            for (int i = 0; i < n_items; i++) {
                if (!items[i].want_resp) continue;
                char vbuf[64];
                if (format_char_value(items[i].aid, items[i].iid, vbuf, sizeof(vbuf)) == 0) {
                    if (rc > 0) db_printf(&db, ",");
                    db_printf(&db, "{\"aid\":%d,\"iid\":%d,\"status\":0,\"value\":%s}",
                              items[i].aid, items[i].iid, vbuf);
                    rc++;
                }
            }
            db_printf(&db, "]}");
            conn_send_http(c, "200 OK", "application/hap+json", (const uint8_t *)db.data, db.len);
            db_free(&db);
        } else {
            conn_send_http(c, "500 Internal Server Error", "application/hap+json", NULL, 0);
        }
    } else {
        conn_send_http(c, "204 No Content", "application/hap+json", NULL, 0);
    }

    /* HAP R2 规范：向除本次写连接之外的所有已订阅连接立即推送 EVENT/1.0 200 OK */
    emit_state_diff_events(c, &prev_car, &g_car);
}

/* ======================== HTTP 请求分发 ======================== */

/*
 * 严格解析 HTTP Content-Length 头：
 *   返回值：0 = 无 Content-Length 头；1 = 合法且 <= CONN_BUF_CAP；-1 = 负数/非数字/溢出/超上限/冲突重复。
 */
static int strcasestr_cl(const char *hdr, size_t hdr_len, size_t *out_cl) {
    *out_cl = 0;
    int found = 0;
    for (size_t i = 0; i + 15 <= hdr_len; i++) {
        if (i > 0 && hdr[i - 1] != '\n') continue;
        if ((hdr[i] == 'C' || hdr[i] == 'c')
            && strncasecmp(hdr + i, "Content-Length:", 15) == 0) {
            const char *p = hdr + i + 15;
            const char *end = hdr + hdr_len;
            while (p < end && (*p == ' ' || *p == '\t')) p++;
            if (p >= end || *p < '0' || *p > '9') return -1;
            size_t val = 0;
            while (p < end && *p >= '0' && *p <= '9') {
                size_t d = (size_t)(*p - '0');
                if (val > (CONN_BUF_CAP - d) / 10) return -1;
                val = val * 10 + d;
                p++;
            }
            while (p < end && (*p == ' ' || *p == '\t')) p++;
            if (p < end && *p != '\r' && *p != '\n') return -1;
            if (found && val != *out_cl) return -1;
            *out_cl = val;
            found = 1;
        }
    }
    return found ? 1 : 0;
}

static void dispatch_http_request(
    hap_conn_t *c,
    const char *method,
    const char *target,
    const uint8_t *body,
    size_t body_len
) {
    char path[128];
    const char *query = "";
    const char *qm = strchr(target, '?');
    if (qm) {
        size_t plen = (size_t)(qm - target);
        if (plen >= sizeof(path)) plen = sizeof(path) - 1;
        memcpy(path, target, plen);
        path[plen] = '\0';
        query = qm + 1;
    } else {
        snprintf(path, sizeof(path), "%s", target);
    }

    printf("[HTTP] %s %s (enc=%d body=%u from %s)\n",
           method, target, c->encrypted, (unsigned)body_len, c->peer_ip);

    if (strcmp(method, "POST") == 0 && strcmp(path, "/pair-setup") == 0) {
        handle_pair_setup(c, body, body_len);
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/pair-verify") == 0) {
        handle_pair_verify(c, body, body_len);
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/pairings") == 0) {
        handle_pairings(c, body, body_len);
    } else if (strcmp(method, "GET") == 0 && strcmp(path, "/accessories") == 0) {
        handle_get_accessories(c);
    } else if (strcmp(method, "GET") == 0 && strcmp(path, "/characteristics") == 0) {
        handle_get_characteristics(c, query);
    } else if (strcmp(method, "PUT") == 0 && strcmp(path, "/characteristics") == 0) {
        handle_put_characteristics(c, body, body_len);
    } else if (strcmp(method, "PUT") == 0 && strcmp(path, "/prepare") == 0) {
        if (!c->encrypted) {
            conn_send_http(c, "401 Unauthorized", "application/hap+json", NULL, 0);
        } else {
            const char *ok = "{\"status\":0}";
            conn_send_http(c, "200 OK", "application/hap+json", (const uint8_t *)ok, strlen(ok));
        }
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/identify") == 0) {
        printf("[IDENTIFY] Triggered!\n");
        conn_send_http(c, "204 No Content", "application/hap+json", NULL, 0);
    } else {
        conn_send_http(c, "404 Not Found", "application/hap+json", NULL, 0);
    }
}

static int process_http_buffer(hap_conn_t *c, uint8_t *buf, size_t *len_ptr) {
    while (*len_ptr > 0) {
        uint8_t *sep = NULL;
        for (size_t i = 0; i + 3 < *len_ptr; i++) {
            if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' && buf[i + 3] == '\n') {
                sep = buf + i;
                break;
            }
        }
        if (!sep) return 0;

        size_t hdr_len = (size_t)(sep - buf);
        size_t cl = 0;
        int cl_rc = strcasestr_cl((const char *)buf, hdr_len, &cl);
        if (cl_rc < 0 || cl > CONN_BUF_CAP || hdr_len > CONN_BUF_CAP - 4 || cl > CONN_BUF_CAP - 4 - hdr_len) {
            conn_send_http(c, "400 Bad Request", "application/hap+json", NULL, 0);
            return -1;
        }
        size_t total_req = hdr_len + 4 + cl;
        if (*len_ptr < total_req) return 0;

        char method[16], target[256];
        method[0] = '\0';
        target[0] = '\0';
        size_t line_end = 0;
        while (line_end < hdr_len && buf[line_end] != '\r' && buf[line_end] != '\n') line_end++;
        char line[300];
        size_t lcopy = line_end < sizeof(line) - 1 ? line_end : sizeof(line) - 1;
        memcpy(line, buf, lcopy);
        line[lcopy] = '\0';
        if (sscanf(line, "%15s %255s", method, target) != 2) return -1;

        int was_encrypted = c->encrypted;
        dispatch_http_request(c, method, target, buf + hdr_len + 4, cl);
        if (c->write_failed || c->close_after_response) return -1;

        size_t rem = *len_ptr - total_req;
        if (rem > 0) memmove(buf, buf + total_req, rem);
        *len_ptr = rem;

        if (!was_encrypted && c->encrypted) return 1;
    }
    return 0;
}

static int process_encrypted_frames(hap_conn_t *c) {
    while (c->raw_len >= 2) {
        uint16_t flen = (uint16_t)c->raw_buf[0] | ((uint16_t)c->raw_buf[1] << 8);
        if (flen == 0 || flen > HAP_FRAME_MAX) return -1;
        size_t need = 2 + (size_t)flen + 16;
        if (c->raw_len < need) break;

        if (c->dec_len + flen >= CONN_BUF_CAP) return -1;
        uint8_t nonce[12];
        make_counter_nonce(nonce, c->rx_count++);
        if (hap_aead_decrypt(
                c->dec_buf + c->dec_len,
                c->rx_key, nonce,
                c->raw_buf, 2,
                c->raw_buf + 2, flen,
                c->raw_buf + 2 + flen) != 0) {
            printf("[HAP_ENC] Frame AEAD decrypt failed (cnt=%llu)\n", (unsigned long long)(c->rx_count - 1));
            return -1;
        }
        c->dec_len += flen;

        size_t rem = c->raw_len - need;
        if (rem > 0) memmove(c->raw_buf, c->raw_buf + need, rem);
        c->raw_len = rem;
    }

    if (c->dec_len > 0) {
        if (process_http_buffer(c, c->dec_buf, &c->dec_len) < 0) return -1;
    }
    return 0;
}

static void conn_close_reason(hap_conn_t *c, const char *reason) {
    if (c->fd >= 0) {
        printf("[HAP] Closed %s (enc=%d ev=%d reason=%s)\n",
               c->peer_ip[0] ? c->peer_ip : "-", c->encrypted, c->ev_sub_count,
               reason ? reason : "close");
        close(c->fd);
        c->fd = -1;
    }
    crypto_wipe(c->rx_key, sizeof(c->rx_key));
    crypto_wipe(c->tx_key, sizeof(c->tx_key));
    crypto_wipe(c->pv_shared, sizeof(c->pv_shared));
    crypto_wipe(c->pv_enc_key, sizeof(c->pv_enc_key));
    c->encrypted = 0;
    c->is_admin = 0;
    c->controller_id[0] = '\0';
    c->close_after_response = 0;
    c->write_failed = 0;
    c->raw_len = 0;
    c->dec_len = 0;
    c->ev_sub_count = 0;
}

static int peer_ip_allowed(uint32_t peer_ip_be, const char *ip) {
    if (g_allow_all_ips) return 1;
    if (strcmp(ip, "127.0.0.1") == 0) return 1;
    if (hap_mdns_peer_allowed(&g_mdns, peer_ip_be)) return 1;
    if (strncmp(ip, "10.174.189.", 11) == 0) return 1;
    if (strncmp(ip, "169.254.", 8) == 0) return 1;
    return 0;
}

static int peer_ip_allowed_v6(const struct sockaddr_in6 *peer) {
    if (g_allow_all_ips) return 1;
    return hap_mdns_peer_allowed_v6(&g_mdns, peer);
}

/*
 * QNX 6.6 IBM J9 Foundation 1.1 的 java.net.ServerSocket 底层仅支持 IPv4（bind [::]:6001 报 EADDRNOTAVAIL）；
 * 在 C 语言单进程 poll() 中补充轻量级 IPv6 -> 127.0.0.1:6001 透明代理，复用同一 CarPlay IPv6 接口白名单，
 * 使有线 CarPlay 纯 IPv6 (fe80::) 客户端可直接访问 http://touareg.local:6001/（零线程、零阻塞、非 CarPlay 返回 403）。
 */
#define MAX_V6_PROXIES   4
#define V6P_C2B_CAP      2048
#define V6P_B2C_CAP      4096
#define V6P_IDLE_SEC     30
typedef struct {
    int cfd;
    int bfd;
    int64_t last_active;
    size_t c2b_len;
    size_t b2c_len;
    uint8_t c2b[V6P_C2B_CAP];
    uint8_t b2c[V6P_B2C_CAP];
} v6proxy_t;
static v6proxy_t g_v6p[MAX_V6_PROXIES];

static void v6p_close(v6proxy_t *p) {
    if (p->cfd >= 0) { close(p->cfd); p->cfd = -1; }
    if (p->bfd >= 0) { close(p->bfd); p->bfd = -1; }
    p->c2b_len = 0;
    p->b2c_len = 0;
    p->last_active = 0;
}

static void v6p_set_nonblock(int fd) {
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

static void v6p_accept(int lfd_v6p, uint16_t backend_port, int64_t now) {
    struct sockaddr_in6 peer6;
    socklen_t plen6 = sizeof(peer6);
    int cfd = accept(lfd_v6p, (struct sockaddr *)&peer6, &plen6);
    if (cfd < 0) return;
    char ipbuf[64];
    inet_ntop(AF_INET6, &peer6.sin6_addr, ipbuf, sizeof(ipbuf));
    if (!peer_ip_allowed_v6(&peer6)) {
        printf("[VOICE6] Denied non-CarPlay peer %s (scope=%u)\n", ipbuf, (unsigned)peer6.sin6_scope_id);
        static const char forbid[] =
            "HTTP/1.1 403 Forbidden\r\nContent-Type: text/plain; charset=utf-8\r\nConnection: close\r\n\r\n"
            "仅允许 CarPlay 车载直连访问，请优先使用无线 CarPlay 地址 http://10.174.189.1:6001/\n";
        (void)send(cfd, forbid, sizeof(forbid) - 1, 0);
        close(cfd);
        return;
    }
    int bfd = socket(AF_INET, SOCK_STREAM, 0);
    if (bfd < 0) { close(cfd); return; }
    v6p_set_nonblock(cfd);
    v6p_set_nonblock(bfd);
    struct sockaddr_in bsa;
    memset(&bsa, 0, sizeof(bsa));
    bsa.sin_family = AF_INET;
    bsa.sin_port = htons(backend_port);
    bsa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int cr = connect(bfd, (struct sockaddr *)&bsa, sizeof(bsa));
    if (cr < 0 && errno != EINPROGRESS) {
        printf("[VOICE6] Connect 127.0.0.1:%u failed (%s) for %s\n",
               (unsigned)backend_port, strerror(errno), ipbuf);
        close(bfd);
        close(cfd);
        return;
    }
    int slot = -1;
    for (int i = 0; i < MAX_V6_PROXIES; i++) {
        if (g_v6p[i].cfd < 0) { slot = i; break; }
    }
    if (slot < 0) {
        slot = 0;
        for (int i = 1; i < MAX_V6_PROXIES; i++) {
            if (g_v6p[i].last_active < g_v6p[slot].last_active) slot = i;
        }
        v6p_close(&g_v6p[slot]);
    }
    g_v6p[slot].cfd = cfd;
    g_v6p[slot].bfd = bfd;
    g_v6p[slot].c2b_len = 0;
    g_v6p[slot].b2c_len = 0;
    g_v6p[slot].last_active = now;
    printf("[VOICE6] Bridged %s (scope=%u) -> 127.0.0.1:%u (slot=%d)\n",
           ipbuf, (unsigned)peer6.sin6_scope_id, (unsigned)backend_port, slot);
}

static void v6p_step_io(v6proxy_t *p, int is_client, short revents, int64_t now) {
    if (p->cfd < 0) return;
    if (revents & (POLLERR | POLLNVAL)) { v6p_close(p); return; }
    if (is_client) {
        if ((revents & POLLOUT) && p->b2c_len > 0) {
            ssize_t w = send(p->cfd, p->b2c, p->b2c_len, 0);
            if (w > 0) {
                size_t uw = (size_t)w;
                if (uw < p->b2c_len) memmove(p->b2c, p->b2c + uw, p->b2c_len - uw);
                p->b2c_len -= uw;
                p->last_active = now;
            } else if (w < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
                v6p_close(p); return;
            }
        }
        if ((revents & (POLLIN | POLLHUP)) && p->bfd >= 0 && p->c2b_len < V6P_C2B_CAP) {
            ssize_t r = recv(p->cfd, p->c2b + p->c2b_len, V6P_C2B_CAP - p->c2b_len, 0);
            if (r > 0) {
                p->c2b_len += (size_t)r;
                p->last_active = now;
            } else if (r == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
                v6p_close(p); return;
            }
        }
    } else if (p->bfd >= 0) {
        if ((revents & POLLOUT) && p->c2b_len > 0) {
            ssize_t w = send(p->bfd, p->c2b, p->c2b_len, 0);
            if (w > 0) {
                size_t uw = (size_t)w;
                if (uw < p->c2b_len) memmove(p->c2b, p->c2b + uw, p->c2b_len - uw);
                p->c2b_len -= uw;
                p->last_active = now;
            } else if (w < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
                v6p_close(p); return;
            }
        }
        if ((revents & (POLLIN | POLLHUP)) && p->b2c_len < V6P_B2C_CAP) {
            ssize_t r = recv(p->bfd, p->b2c + p->b2c_len, V6P_B2C_CAP - p->b2c_len, 0);
            if (r > 0) {
                p->b2c_len += (size_t)r;
                p->last_active = now;
            } else if (r == 0) {
                if (p->b2c_len == 0) { v6p_close(p); return; }
                close(p->bfd);
                p->bfd = -1;
                return;
            } else if (errno != EAGAIN && errno != EWOULDBLOCK) {
                v6p_close(p); return;
            }
        }
    }
    if (p->bfd < 0 && p->b2c_len == 0) {
        v6p_close(p);
    }
}

static void accept_into_slot(int cfd, const char *ipbuf, int64_t now, const char *proto_tag) {
    int nodelay = 1;
    setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
    struct timeval snd_tv;
    snd_tv.tv_sec = SEND_TIMEOUT_MS / 1000;
    snd_tv.tv_usec = (SEND_TIMEOUT_MS % 1000) * 1000;
    setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &snd_tv, sizeof(snd_tv));
    v6p_set_nonblock(cfd);
    int slot = -1;
    for (int s = 0; s < MAX_CONNS; s++) {
        if (g_conns[s].fd < 0) { slot = s; break; }
    }
    if (slot < 0) {
        int oldest = 0;
        for (int s = 1; s < MAX_CONNS; s++) {
            if (g_conns[s].last_active < g_conns[oldest].last_active) oldest = s;
        }
        conn_close_reason(&g_conns[oldest], "evict_oldest");
        slot = oldest;
    }
    memset(&g_conns[slot], 0, sizeof(g_conns[slot]));
    g_conns[slot].fd = cfd;
    snprintf(g_conns[slot].peer_ip, sizeof(g_conns[slot].peer_ip), "%s", ipbuf);
    g_conns[slot].last_active = now;
    printf("[%s] Accepted %s (slot=%d)\n", proto_tag, ipbuf, slot);
}

static const char *conn_fail_reason(const hap_conn_t *c, const char *def) {
    if (c->close_after_response) return "pairing_removed";
    return c->write_failed ? "send_timeout" : def;
}

static void handle_conn_read(hap_conn_t *c) {
    if (!c || c->fd < 0) return;
    if (c->raw_len >= CONN_BUF_CAP - 1) {
        conn_close_reason(c, "buf_full");
        return;
    }
    ssize_t n = recv(c->fd, c->raw_buf + c->raw_len, CONN_BUF_CAP - 1 - c->raw_len, 0);
    if (n <= 0) {
        if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) return;
        conn_close_reason(c, n == 0 ? "peer_eof" : "recv_err");
        return;
    }
    c->raw_len += (size_t)n;
    c->last_active = mono_sec();

    if (!c->encrypted) {
        int rc = process_http_buffer(c, c->raw_buf, &c->raw_len);
        if (rc < 0) { conn_close_reason(c, conn_fail_reason(c, "http_err")); return; }
        if (rc == 1 && c->raw_len > 0) {
            if (process_encrypted_frames(c) < 0) { conn_close_reason(c, conn_fail_reason(c, "decrypt_err")); return; }
        }
    } else {
        if (process_encrypted_frames(c) < 0) { conn_close_reason(c, conn_fail_reason(c, "decrypt_err")); return; }
    }
}

static int has_any_event_subscriber(void) {
    for (int i = 0; i < MAX_CONNS; i++) {
        if (g_conns[i].fd >= 0 && g_conns[i].encrypted && g_conns[i].ev_sub_count > 0) return 1;
    }
    return 0;
}

/* ======================== 主函数 ======================== */

int main(int argc, char **argv) {
    const char *iface = "auto";
    const char *bind_ip = "0.0.0.0";
    const char *mdns_ip = "auto";
    const char *log_path = NULL;
    uint16_t hap_port = 7100;
    uint16_t mdns_port = 5353;
    uint16_t backend_port = 6001;
    int mock_mode = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--iface") == 0 && i + 1 < argc) iface = argv[++i];
        else if (strcmp(argv[i], "--ip") == 0 && i + 1 < argc) mdns_ip = argv[++i];
        else if (strcmp(argv[i], "--bind") == 0 && i + 1 < argc) bind_ip = argv[++i];
        else if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) hap_port = (uint16_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--mdns-port") == 0 && i + 1 < argc) mdns_port = (uint16_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--backend-port") == 0 && i + 1 < argc) backend_port = (uint16_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--state") == 0 && i + 1 < argc) snprintf(g_state_path, sizeof(g_state_path), "%s", argv[++i]);
        else if (strcmp(argv[i], "--pin") == 0 && i + 1 < argc) snprintf(g_setup_code, sizeof(g_setup_code), "%s", argv[++i]);
        else if (strcmp(argv[i], "--pair-lockout-sec") == 0 && i + 1 < argc) {
            int v = atoi(argv[++i]);
            if (v >= 0 && v <= 3600) g_pair_lockout_sec = v;
        }
        else if (strcmp(argv[i], "--log") == 0 && i + 1 < argc) log_path = argv[++i];
        else if (strcmp(argv[i], "--mock") == 0) { mock_mode = 1; g_allow_all_ips = 1; }
    }

    if (log_path && log_path[0]) {
        if (freopen(log_path, "a", stdout) == NULL) {
            if (freopen("/tmp/vw_homekit_u.log", "a", stdout) == NULL) {
                if (freopen("/dev/null", "w", stdout) == NULL) { /* ignore */ }
            }
        }
        if (freopen(log_path, "a", stderr) == NULL) {
            if (freopen("/tmp/vw_homekit_u.log", "a", stderr) == NULL) {
                if (freopen("/dev/null", "w", stderr) == NULL) { /* ignore */ }
            }
        }
    }

    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, NULL, _IOLBF, 0);

    srp3072_global_init();
    g_start_mono = mono_sec();
    state_load_or_init();
    car_bridge_init(&g_car, mock_mode, backend_port);

    if (!mock_mode) {
        for (int tries = 0; tries < 20 && !g_stop; tries++) {
            if (car_bridge_refresh(&g_car) == 0 && g_car.view_opts_ready) {
                if (g_car.ext_view_opts_ready || tries >= 12) break;
            }
            if (g_stop) break;
            usleep(500000);
        }
        if (g_stop) {
            printf("[VW_HOMEKIT] Interrupted during startup; clean exit.\n");
            return 0;
        }
        sync_caps_and_maybe_bump_config(0);
        printf("[CAR] Caps synced: ready=%d viewOpts=%d extViewOpts=%d accs=%d row2=%d swh=%d airCare=%d "
               "amb=%d msg=%d/%d drvMode=%d airSusp=%d ss=%d hud=%d/%d sensors=%d/%d/%d/%d/%d\n",
               g_car.ready, g_car.view_opts_ready, g_car.ext_view_opts_ready, count_enabled_accessories(),
               g_car.has_row2, g_car.has_swh, g_car.has_aircare,
               g_car.has_ambient, g_car.has_drv_massage, g_car.has_psg_massage,
               g_car.has_drive_mode, g_car.has_air_suspension, g_car.has_start_stop,
               g_car.has_hud, g_car.has_hud_snow,
               g_car.has_cabin_sensor, g_car.has_outside_sensor, g_car.has_oil_sensor,
               g_car.has_fuel_sensor, g_car.has_parked_sensor);
    }

    for (int i = 0; i < MAX_CONNS; i++) g_conns[i].fd = -1;
    for (int i = 0; i < MAX_V6_PROXIES; i++) {
        g_v6p[i].cfd = -1;
        g_v6p[i].bfd = -1;
    }

    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) { perror("tcp socket"); return 1; }
    int yes = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in lsa;
    memset(&lsa, 0, sizeof(lsa));
    lsa.sin_family = AF_INET;
    lsa.sin_port = htons(hap_port);
    inet_aton(bind_ip, &lsa.sin_addr);
    if (bind(lfd, (struct sockaddr *)&lsa, sizeof(lsa)) < 0) {
        perror("tcp bind (already running?)");
        close(lfd);
        return 1;
    }
    if (listen(lfd, 8) < 0) {
        perror("tcp listen");
        close(lfd);
        return 1;
    }

    /* 通配监听时尽力补充独立 IPv6 监听套接字（[::]:hap_port, IPV6_V6ONLY=1），支持有线 CarPlay 纯 IPv6 直连 */
    int lfd6 = -1;
    int lfd_v6p = -1;
    if (strcmp(bind_ip, "0.0.0.0") == 0) {
        int fd6 = socket(AF_INET6, SOCK_STREAM, 0);
        if (fd6 >= 0) {
            setsockopt(fd6, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
            int v6only = 1;
            setsockopt(fd6, IPPROTO_IPV6, IPV6_V6ONLY, &v6only, sizeof(v6only));
            struct sockaddr_in6 lsa6;
            memset(&lsa6, 0, sizeof(lsa6));
            lsa6.sin6_family = AF_INET6;
            lsa6.sin6_port = htons(hap_port);
            if (bind(fd6, (struct sockaddr *)&lsa6, sizeof(lsa6)) == 0 && listen(fd6, 8) == 0) {
                lfd6 = fd6;
            } else {
                printf("[VW_HOMEKIT] IPv6 tcp listen [::]:%u skipped (%s), IPv4 unaffected\n",
                       (unsigned)hap_port, strerror(errno));
                close(fd6);
            }
        }
        /* 生产车机（非 mock）同步在 [::]:backend_port (6001) 开启 IPv6 -> 127.0.0.1:6001 透明代理，
         * 弥补 QNX IBM J9 ServerSocket 仅支持 IPv4 的限制 */
        if (!mock_mode && backend_port > 0 && backend_port != hap_port) {
            int fdp = socket(AF_INET6, SOCK_STREAM, 0);
            if (fdp >= 0) {
                setsockopt(fdp, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
                int v6only = 1;
                setsockopt(fdp, IPPROTO_IPV6, IPV6_V6ONLY, &v6only, sizeof(v6only));
                struct sockaddr_in6 lsa_p;
                memset(&lsa_p, 0, sizeof(lsa_p));
                lsa_p.sin6_family = AF_INET6;
                lsa_p.sin6_port = htons(backend_port);
                if (bind(fdp, (struct sockaddr *)&lsa_p, sizeof(lsa_p)) == 0 && listen(fdp, 8) == 0) {
                    lfd_v6p = fdp;
                    printf("[VOICE6] IPv6 proxy listening on [::]:%u -> 127.0.0.1:%u\n",
                           (unsigned)backend_port, (unsigned)backend_port);
                } else {
                    printf("[VOICE6] IPv6 proxy [::]:%u skipped (%s)\n",
                           (unsigned)backend_port, strerror(errno));
                    close(fdp);
                }
            }
        }
    }

    int want_mdns = (iface && strcmp(iface, "none") != 0);
    int fast_ann_left = 0;
    if (want_mdns) {
        if (hap_mdns_init(&g_mdns, iface, mdns_ip, hap_port, mdns_port,
                          "TouaregAC", g_device_id, g_setup_id,
                          2 /* Bridge */, g_config_num, g_num_pairings > 0) == 0) {
            hap_mdns_announce(&g_mdns);
            fast_ann_left = 2;
        } else {
            printf("[MDNS] %s not ready yet, will retry every 3s (CLOCK_MONOTONIC)...\n", iface);
        }
    }

    printf("[VW_HOMEKIT] v2.2 Listening on %s:%u (iface=%s ip=%s mdns_port=%u pin=%s id=%s c#=%u pairings=%d mock=%d accs=%d/%d)\n",
           bind_ip, hap_port, iface, mdns_ip, (unsigned)mdns_port, g_setup_code, g_device_id,
           (unsigned)g_config_num, g_num_pairings, mock_mode, count_enabled_accessories(), NUM_ACC_DEFS);

    int64_t last_ann = mono_sec();
    int64_t last_mdns_retry = mono_sec();
    int64_t last_mdns_refresh = mono_sec();
    int64_t last_ev_poll = mono_sec();
    int64_t last_cap_poll = mono_sec();

    while (!g_stop) {
        struct pollfd pfds[5 + MAX_CONNS + MAX_V6_PROXIES * 2];
        int pmap[5 + MAX_CONNS + MAX_V6_PROXIES * 2];
        int nfds = 0;

        pfds[nfds].fd = lfd; pfds[nfds].events = POLLIN; pmap[nfds] = -1; nfds++;
        if (lfd6 >= 0) {
            pfds[nfds].fd = lfd6; pfds[nfds].events = POLLIN; pmap[nfds] = -4; nfds++;
        }
        if (lfd_v6p >= 0) {
            pfds[nfds].fd = lfd_v6p; pfds[nfds].events = POLLIN; pmap[nfds] = -5; nfds++;
        }
        if (g_mdns.enabled && g_mdns.u4_fd >= 0) {
            pfds[nfds].fd = g_mdns.u4_fd; pfds[nfds].events = POLLIN; pmap[nfds] = -2; nfds++;
        }
        if (g_mdns.enabled && g_mdns.u6_fd >= 0) {
            pfds[nfds].fd = g_mdns.u6_fd; pfds[nfds].events = POLLIN; pmap[nfds] = -3; nfds++;
        }
        for (int i = 0; i < MAX_CONNS; i++) {
            if (g_conns[i].fd >= 0) {
                pfds[nfds].fd = g_conns[i].fd;
                pfds[nfds].events = POLLIN;
                pmap[nfds] = i;
                nfds++;
            }
        }
        for (int i = 0; i < MAX_V6_PROXIES; i++) {
            if (g_v6p[i].cfd >= 0) {
                short cev = 0;
                if (g_v6p[i].bfd >= 0 && g_v6p[i].c2b_len < V6P_C2B_CAP) cev |= POLLIN;
                if (g_v6p[i].b2c_len > 0) cev |= POLLOUT;
                if (cev) {
                    pfds[nfds].fd = g_v6p[i].cfd;
                    pfds[nfds].events = cev;
                    pmap[nfds] = 100 + i * 2;
                    nfds++;
                }
            }
            if (g_v6p[i].bfd >= 0) {
                short bev = 0;
                if (g_v6p[i].b2c_len < V6P_B2C_CAP) bev |= POLLIN;
                if (g_v6p[i].c2b_len > 0) bev |= POLLOUT;
                if (bev) {
                    pfds[nfds].fd = g_v6p[i].bfd;
                    pfds[nfds].events = bev;
                    pmap[nfds] = 100 + i * 2 + 1;
                    nfds++;
                }
            }
        }

        int r = poll(pfds, (nfds_t)nfds, 1000);
        if (g_stop) break;
        int64_t now = mono_sec();

        for (int i = 0; i < MAX_V6_PROXIES; i++) {
            if (g_v6p[i].cfd >= 0 && (now - g_v6p[i].last_active) >= V6P_IDLE_SEC) {
                v6p_close(&g_v6p[i]);
            }
        }

        /* 后台轮询：有订阅者时每 2 秒推送 EVENT/1.0，无订阅者时每 5 秒检查硬件能力表变更并自动递增 c# */
        if (!mock_mode) {
            int sub = has_any_event_subscriber();
            if ((sub && (now - last_ev_poll) >= 2) || (!sub && (now - last_cap_poll) >= 5)) {
                last_ev_poll = now;
                last_cap_poll = now;
                car_state_t prev = g_car;
                if (car_bridge_refresh(&g_car) == 0) {
                    sync_caps_and_maybe_bump_config(1);
                    if (sub) emit_state_diff_events(NULL, &prev, &g_car);
                }
            }
        }

        if (want_mdns) {
            if (!g_mdns.enabled && (now - last_mdns_retry) >= 3) {
                last_mdns_retry = now;
                last_mdns_refresh = now;
                if (hap_mdns_refresh(&g_mdns) > 0) {
                    hap_mdns_announce(&g_mdns);
                    last_ann = now;
                    fast_ann_left = 2;
                }
            } else if (g_mdns.enabled && (g_mdns.needs_refresh || (now - last_mdns_refresh) >= 5)) {
                last_mdns_refresh = now;
                if (hap_mdns_refresh(&g_mdns) > 0) {
                    hap_mdns_announce(&g_mdns);
                    last_ann = now;
                    fast_ann_left = 2;
                }
            }

            if (g_mdns.enabled) {
                int ann_interval = (fast_ann_left > 0) ? 2 : 10;
                if ((now - last_ann) >= ann_interval) {
                    hap_mdns_announce(&g_mdns);
                    last_ann = now;
                    if (fast_ann_left > 0) fast_ann_left--;
                }
            }
        }

        if (r <= 0) continue;

        for (int i = 0; i < nfds; i++) {
            if (!(pfds[i].revents & (POLLIN | POLLOUT | POLLHUP | POLLERR | POLLNVAL))) continue;
            int tag = pmap[i];
            if (tag == -1) {
                struct sockaddr_in peer;
                socklen_t plen = sizeof(peer);
                int cfd = accept(lfd, (struct sockaddr *)&peer, &plen);
                if (cfd >= 0) {
                    char ipbuf[32];
                    inet_ntop(AF_INET, &peer.sin_addr, ipbuf, sizeof(ipbuf));
                    if (!peer_ip_allowed(peer.sin_addr.s_addr, ipbuf)) {
                        printf("[TCP] Denied non-CarPlay peer %s\n", ipbuf);
                        close(cfd);
                        continue;
                    }
                    accept_into_slot(cfd, ipbuf, now, "TCP");
                }
            } else if (tag == -4) {
                struct sockaddr_in6 peer6;
                socklen_t plen6 = sizeof(peer6);
                int cfd = accept(lfd6, (struct sockaddr *)&peer6, &plen6);
                if (cfd >= 0) {
                    char ipbuf[64];
                    inet_ntop(AF_INET6, &peer6.sin6_addr, ipbuf, sizeof(ipbuf));
                    if (!peer_ip_allowed_v6(&peer6)) {
                        printf("[TCP6] Denied non-CarPlay peer %s (scope=%u)\n",
                               ipbuf, (unsigned)peer6.sin6_scope_id);
                        close(cfd);
                        continue;
                    }
                    accept_into_slot(cfd, ipbuf, now, "TCP6");
                }
            } else if (tag == -5) {
                v6p_accept(lfd_v6p, backend_port, now);
            } else if (tag == -2) {
                hap_mdns_handle_v4(&g_mdns);
            } else if (tag == -3) {
                hap_mdns_handle_v6(&g_mdns);
            } else if (tag >= 100) {
                int idx = (tag - 100) / 2;
                int is_cli = ((tag - 100) % 2) == 0;
                if (idx >= 0 && idx < MAX_V6_PROXIES) {
                    v6p_step_io(&g_v6p[idx], is_cli, pfds[i].revents, now);
                }
            } else if (tag >= 0 && tag < MAX_CONNS) {
                handle_conn_read(&g_conns[tag]);
            }
        }
    }

    for (int i = 0; i < MAX_V6_PROXIES; i++) v6p_close(&g_v6p[i]);
    for (int i = 0; i < MAX_CONNS; i++) conn_close_reason(&g_conns[i], "shutdown");
    hap_mdns_close(&g_mdns);
    if (lfd_v6p >= 0) close(lfd_v6p);
    if (lfd6 >= 0) close(lfd6);
    close(lfd);
    printf("[VW_HOMEKIT] Clean shutdown.\n");
    return 0;
}
