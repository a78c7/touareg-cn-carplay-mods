/*
 * cl_wired.c — CarPlay route guidance hook for WIRED CarPlay on MH2p (Cinemo NME iAP2).
 *
 * Clean-room implementation using cl_wired_rg.c (no mixed GPL/CC third-party linkage).
 * Hooks:
 *   - NmeIAP2Message::Encode: advertises Route Guidance in 0x1D01, adds flags in 0x5200
 *   - NmeIAP2Message::Decode: handles 0x1D02/0x1D03 and publishes 0x5201/0x5202/0x5204
 *   - CinemoCreateIAP: remembers ICinemoIAP* and triggers StartRouteGuidanceUpdates
 *
 * Safety:
 *   - Disabled if /mnt/app/eso/bin/apps/cluster/wired_off, safe_mode, or /tmp/vw_dio_safe_mode exists.
 *   - If iPhone rejects patched Identify (0x1D03), writes /tmp/cl_wired_rejected and stops patching until reboot.
 *
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 * FREE & OPEN SOURCE — STRICTLY PROHIBITED FOR COMMERCIAL SALE.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "cl_wired_rg.h"

#define EXPORT __attribute__((visibility("default")))
#define OFF_FILE        "/mnt/app/eso/bin/apps/cluster/wired_off"
#define SAFE_MODE_FILE  "/mnt/app/eso/bin/apps/cluster/safe_mode"
#define DIO_SAFE_TMP    "/tmp/vw_dio_safe_mode"
#define REJECT_FLAG     "/tmp/cl_wired_rejected"
#define WIRED_SESS_PATH "/tmp/cl_wired_session"

typedef struct { uint8_t *data; int count; int capacity; int grow; } nme_array_t;

static int  g_disabled = -1;
static volatile int g_patch_ok = 1;
static int g_patched = 0;
static uint16_t g_rg_comp_id = 0x0010;
static void *g_iap = NULL;
static int g_session_active = 0;
static int g_accept_gen = 0;
static int g_started_gen = 0;
static int g_saw_fffb = 0;
static int g_active_threads = 0;
static volatile int g_wired_shutting_down = 0;
static pthread_mutex_t g_thr_mtx = PTHREAD_MUTEX_INITIALIZER;
/* 保护跨线程共享的有线 iAP2 会话状态（g_iap / g_session_active / g_accept_gen / g_saw_fffb / g_rg_comp_id 等） */
static pthread_mutex_t g_state_mtx = PTHREAD_MUTEX_INITIALIZER;
static uint32_t g_wired_sess_seq = 0;

typedef uint32_t (*fn_iap_addref_t)(void *iap);
typedef uint32_t (*fn_iap_release_t)(void *iap);
typedef int (*fn_iap_close_t)(void *iap);
static fn_iap_addref_t real_iap_addref = NULL;
static fn_iap_release_t real_iap_release = NULL;
static fn_iap_close_t real_iap_close = NULL;

static fn_iap_addref_t resolve_iap_addref(void) {
    if (!real_iap_addref)
        real_iap_addref = (fn_iap_addref_t)dlsym(RTLD_DEFAULT, "ICinemoIAP_AddRef");
    return real_iap_addref;
}
static fn_iap_release_t resolve_iap_release(void) {
    if (!real_iap_release)
        real_iap_release = (fn_iap_release_t)dlsym(RTLD_NEXT, "ICinemoIAP_Release");
    return real_iap_release;
}
static fn_iap_close_t resolve_iap_close(void) {
    if (!real_iap_close)
        real_iap_close = (fn_iap_close_t)dlsym(RTLD_NEXT, "ICinemoIAP_Close");
    return real_iap_close;
}

/* 有线 CarPlay / 单屏 HiCar 盒子握手成功（IdentificationAccepted）时原地覆写递增会话令牌，
 * 供 MediaBridge 立即感知单屏有线设备接入、清零 15s 宽限倒计时并刷新媒体订阅（Issue #32）。
 * QNX /tmp 位于 /dev/shmem，原地 O_TRUNC 写入并 chmod 0666，绝不调用 rename()。 */
static void write_wired_session_token(void) {
    uint32_t seq = ++g_wired_sess_seq;
    char buf[48];
    int n = snprintf(buf, sizeof(buf), "%u %ld\n", (unsigned)seq, (long)time(NULL));
    if (n <= 0 || n >= (int)sizeof(buf)) return;
    int fd = open(WIRED_SESS_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) {
        (void)write(fd, buf, (size_t)n);
        close(fd);
        (void)chmod(WIRED_SESS_PATH, 0666);
    }
    w_rg_log("wired session token written: seq=%u", (unsigned)seq);
}

static int disabled(void) {
    if (access(SAFE_MODE_FILE, F_OK) == 0 || access(DIO_SAFE_TMP, F_OK) == 0)
        return 1;
    if (g_disabled < 0) {
        g_disabled = (access(OFF_FILE, F_OK) == 0) ? 1 : 0;
        if (access(REJECT_FLAG, F_OK) == 0) g_patch_ok = 0;
    }
    return g_disabled;
}

static uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }

static uint16_t pick_component_id(const uint8_t *m, size_t len) {
    uint8_t used[256];
    memset(used, 0, sizeof(used));
    size_t io = 6;
    while (io + 4 <= len) {
        uint16_t tl = be16(m + io), tg = be16(m + io + 2);
        if (tl < 4 || io + tl > len) break;
        if (tg >= 0x000E && tl >= 10 && be16(m + io + 4) == 6 && be16(m + io + 6) == 0) {
            uint16_t id = be16(m + io + 8);
            if (id < 256) used[id] = 1;
        }
        io += tl;
    }
    if (!used[0x10]) return 0x10;
    for (uint16_t c = 0x20; c < 0xFF; c++) if (!used[c]) return c;
    return 0x10;
}

static int arr_replace(nme_array_t *a, const uint8_t *buf, size_t n) {
    if ((int)n > a->capacity) {
        uint8_t *p = (uint8_t *)realloc(a->data, n);
        if (!p) return -1;
        a->data = p;
        a->capacity = (int)n;
    }
    memcpy(a->data, buf, n);
    a->count = (int)n;
    return 0;
}

typedef struct {
    void *iap;
    int gen;
    uint16_t comp_id;
    int has_ref;
} start_req_t;

static void *start_thread(void *arg) {
    start_req_t *req = (start_req_t *)arg;
    int ok = 0;
    int saw_fffb = 0;

    for (int i = 0; i < 60 && !g_wired_shutting_down; i++) {
        pthread_mutex_lock(&g_state_mtx);
        int valid = g_session_active && (g_accept_gen == req->gen) && (g_iap == req->iap);
        saw_fffb = g_saw_fffb;
        pthread_mutex_unlock(&g_state_mtx);
        if (!valid) break;
        if (saw_fffb && i >= 10) { ok = 1; break; }
        usleep(100000);
    }
    if (!ok && !g_wired_shutting_down) {
        pthread_mutex_lock(&g_state_mtx);
        ok = g_session_active && (g_accept_gen == req->gen) && (g_iap == req->iap);
        saw_fffb = g_saw_fffb;
        pthread_mutex_unlock(&g_state_mtx);
    }

    if (ok && !g_wired_shutting_down && !disabled()) {
        pthread_mutex_lock(&g_state_mtx);
        int still_valid = g_session_active && (g_accept_gen == req->gen) &&
                          (g_iap == req->iap) && (g_started_gen != req->gen);
        uint16_t id = req->comp_id;
        saw_fffb = g_saw_fffb;
        pthread_mutex_unlock(&g_state_mtx);

        if (still_valid) {
            typedef int (*fn_start_t)(void *, int, const uint16_t *);
            fn_start_t fn = (fn_start_t)dlsym(RTLD_DEFAULT, "ICinemoIAP_StartRouteGuidanceUpdates");
            if (fn && !g_wired_shutting_down) {
                pthread_mutex_lock(&g_state_mtx);
                still_valid = g_session_active && (g_accept_gen == req->gen) && (g_iap == req->iap);
                pthread_mutex_unlock(&g_state_mtx);
                if (still_valid) {
                    int rc = fn(req->iap, 1, &id);
                    w_rg_log("StartRouteGuidanceUpdates(iap=%p, comp=0x%04x) rc=%d (fffb=%d)",
                             req->iap, id, rc, saw_fffb);
                    if (rc == 0) {
                        pthread_mutex_lock(&g_state_mtx);
                        if (g_accept_gen == req->gen) g_started_gen = req->gen;
                        pthread_mutex_unlock(&g_state_mtx);
                    }
                }
            } else if (!fn) {
                w_rg_log("ICinemoIAP_StartRouteGuidanceUpdates not found");
            }
        }
    }

    if (req->has_ref && !g_wired_shutting_down) {
        fn_iap_release_t rel = resolve_iap_release();
        if (rel) {
            uint32_t rc = rel(req->iap);
            if (rc == 0) {
                pthread_mutex_lock(&g_state_mtx);
                if (g_iap == req->iap) {
                    g_iap = NULL;
                    g_session_active = 0;
                    g_accept_gen++;
                }
                pthread_mutex_unlock(&g_state_mtx);
            }
        }
    }
    free(req);

    pthread_mutex_lock(&g_thr_mtx);
    if (g_active_threads > 0) g_active_threads--;
    pthread_mutex_unlock(&g_thr_mtx);
    return NULL;
}

static void kick_start(void *iap, int gen, uint16_t comp_id) {
    if (g_wired_shutting_down || !iap) return;
    start_req_t *req = (start_req_t *)malloc(sizeof(*req));
    if (!req) return;
    req->iap = iap;
    req->gen = gen;
    req->comp_id = comp_id;
    req->has_ref = 0;

    /* 在 iAP2 回调线程同步持有一份 COM 引用，防止 1~6s 拔线时对象被释放产生悬垂指针 UAF */
    fn_iap_addref_t addref = resolve_iap_addref();
    fn_iap_release_t rel = resolve_iap_release();
    if (addref && rel) {
        (void)addref(iap);
        req->has_ref = 1;
    }

    pthread_mutex_lock(&g_thr_mtx);
    int spawned = 0;
    if (!g_wired_shutting_down && g_active_threads < 4) {
        pthread_t t;
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&t, &at, start_thread, req) == 0) {
            g_active_threads++;
            spawned = 1;
        }
        pthread_attr_destroy(&at);
    }
    pthread_mutex_unlock(&g_thr_mtx);

    if (!spawned) {
        if (req->has_ref && rel) (void)rel(iap);
        free(req);
    }
}

/* 供同 .so 内 cl_probe.c 在全量 AirPlay TearDown 时立即终止待发 StartRouteGuidanceUpdates，
 * 仅使当前会话代次失效，不清空 g_iap（兼容复用于多次拔插的单一 ICinemoIAP 实例）。 */
__attribute__((visibility("hidden"))) void cl_wired_on_teardown(void) {
    pthread_mutex_lock(&g_state_mtx);
    if (g_session_active) {
        g_session_active = 0;
        g_accept_gen++;
    }
    pthread_mutex_unlock(&g_state_mtx);
}

#include "altitude.h"

/* ---------------- NmeIAP2Message::Encode (outgoing) ---------------- */
typedef int (*fn_encode_t)(const void *self, nme_array_t *arr);
static fn_encode_t real_encode = NULL;

EXPORT int _ZNK14NmeIAP2Message6EncodeER8NmeArrayIhE(const void *self, nme_array_t *arr) {
    if (!real_encode) real_encode = (fn_encode_t)dlsym(RTLD_NEXT, "_ZNK14NmeIAP2Message6EncodeER8NmeArrayIhE");
    if (!real_encode) return 12;
    int rc = real_encode(self, arr);
    if (rc != 0 || disabled() || !arr || !arr->data || arr->count < 6) return rc;
    const uint8_t *m = arr->data;
    if (m[0] != 0x40 || m[1] != 0x40) return rc;
    uint16_t id = be16(m + 4);
    size_t len = (size_t)arr->count;

    if (id == W_IAP2_IDENT_INFO) {
        w_rg_log_hex("IDENTIFY(cinemo) orig", m, len);
        pthread_mutex_lock(&g_state_mtx);
        g_patched = 0;
        int patch_ok = g_patch_ok;
        pthread_mutex_unlock(&g_state_mtx);
        if (!patch_ok) { w_rg_log("IDENTIFY: skipped (previously rejected)"); return rc; }
        uint16_t comp_id = pick_component_id(m, len);
        pthread_mutex_lock(&g_state_mtx);
        g_rg_comp_id = comp_id;
        pthread_mutex_unlock(&g_state_mtx);
        size_t cap = len + 512;
        uint8_t *out = (uint8_t *)malloc(cap);
        if (!out) return rc;
        size_t nl = w_rg_patch_identify(m, len, comp_id, out, cap);
        if (nl && arr_replace(arr, out, nl) == 0) {
            pthread_mutex_lock(&g_state_mtx);
            g_patched = 1;
            pthread_mutex_unlock(&g_state_mtx);
            w_rg_log("IDENTIFY(cinemo) patched %zu -> %zu bytes (comp=0x%04x)", len, nl, comp_id);
        }
        free(out);
    } else if (id == W_IAP2_RG_START) {
        uint8_t buf[512];
        size_t nl = w_rg_patch_start(m, len, buf, sizeof(buf));
        if (nl && nl != len) (void)arr_replace(arr, buf, nl);
        w_rg_log_hex("0x5200 out", arr->data, (size_t)arr->count);
    } else if (id == W_IAP2_RG_STOP) {
        /* 主动停止导航指引更新时清空缓存的路线/路口/车道，防止下次导航串显旧数据 */
        w_rg_reset();
        w_rg_log("0x5203 StopRouteGuidanceUpdates out -> w_rg_reset()");
    } else if (id == W_IAP2_LOC_INFO) {
        pthread_mutex_lock(&g_state_mtx);
        int was_fffb = g_saw_fffb;
        g_saw_fffb = 1;
        pthread_mutex_unlock(&g_state_mtx);
        if (arr->capacity >= arr->count) observe_alt(m, len);
        if (!was_fffb) w_rg_log("first LocationInformation (0xFFFB) sent");
    }
    return rc;
}

/* ---------------- NmeIAP2Message::Decode (incoming) ---------------- */
typedef int (*fn_decode_t)(void *self, const uint8_t *buf, int len);
static fn_decode_t real_decode = NULL;
static uint32_t g_rx_count = 0;

EXPORT int _ZN14NmeIAP2Message6DecodeEPKhi(void *self, const uint8_t *buf, int len) {
    if (!real_decode) real_decode = (fn_decode_t)dlsym(RTLD_NEXT, "_ZN14NmeIAP2Message6DecodeEPKhi");
    if (!disabled() && buf && len >= 6 && buf[0] == 0x40 && buf[1] == 0x40) {
        uint16_t id = be16(buf + 4);
        uint32_t n = ++g_rx_count;
        if (n <= 30 || (id & 0xFF00) == 0x5200 || (id & 0xFF00) == 0x1D00)
            w_rg_log("rx[%u] msgid=0x%04x len=%d", n, id, len);
        if (id == W_IAP2_IDENT_ACCEPTED) {
            /* 新有线会话握手成功：先清空上一会话残留的路线/路口/车道缓存 */
            w_rg_reset();
            pthread_mutex_lock(&g_state_mtx);
            int patched = g_patched;
            void *iap = g_iap;
            uint16_t comp_id = g_rg_comp_id;
            int gen = 0;
            if (patched) {
                gen = ++g_accept_gen;
                g_session_active = 1;
                g_saw_fffb = 0;
            }
            pthread_mutex_unlock(&g_state_mtx);
            w_rg_log("IdentificationAccepted (patched=%d) -> w_rg_reset()", patched);
            write_wired_session_token();
            if (patched && iap) kick_start(iap, gen, comp_id);
        } else if (id == W_IAP2_IDENT_REJECTED) {
            w_rg_log_hex("IdentificationRejected", buf, (size_t)len);
            pthread_mutex_lock(&g_state_mtx);
            int patched = g_patched;
            g_session_active = 0;
            g_accept_gen++;
            if (patched) g_patch_ok = 0;
            pthread_mutex_unlock(&g_state_mtx);
            if (patched) {
                int fd = open(REJECT_FLAG, O_WRONLY | O_CREAT, 0666);
                if (fd >= 0) close(fd);
                w_rg_log("rejected after our patch -> disabled until reboot");
            }
        } else if (id == W_IAP2_RG_STOP) {
            w_rg_reset();
            w_rg_log("0x5203 StopRouteGuidanceUpdates rx -> w_rg_reset()");
        } else if (id == W_IAP2_RG_UPDATE || id == W_IAP2_RG_MANEUVER || id == W_IAP2_RG_LANE) {
            w_rg_handle_rx(id, buf, (size_t)len);
        }
    }
    return real_decode ? real_decode(self, buf, len) : 12;
}

/* ---------------- CinemoCreateIAP ---------------- */
typedef int (*fn_create_iap_t)(void **out);
static fn_create_iap_t real_create_iap = NULL;

EXPORT int CinemoCreateIAP(void **out) {
    if (!real_create_iap) real_create_iap = (fn_create_iap_t)dlsym(RTLD_NEXT, "CinemoCreateIAP");
    if (!real_create_iap) return 12;
    int rc = real_create_iap(out);
    if (rc == 0 && out && *out) {
        pthread_mutex_lock(&g_state_mtx);
        g_iap = *out;
        g_session_active = 0;
        g_accept_gen++;
        pthread_mutex_unlock(&g_state_mtx);
        if (!disabled()) w_rg_log("CinemoCreateIAP -> %p", *out);
    }
    return rc;
}

EXPORT int ICinemoIAP_Close(void *iap) {
    fn_iap_close_t fn = resolve_iap_close();
    if (iap) {
        pthread_mutex_lock(&g_state_mtx);
        if (g_iap == iap) {
            g_session_active = 0;
            g_accept_gen++;
        }
        pthread_mutex_unlock(&g_state_mtx);
    }
    return fn ? fn(iap) : 0;
}

EXPORT uint32_t ICinemoIAP_Release(void *iap) {
    fn_iap_release_t fn = resolve_iap_release();
    if (!fn) return 0;
    uint32_t ref = fn(iap);
    if (iap && ref == 0) {
        pthread_mutex_lock(&g_state_mtx);
        if (g_iap == iap) {
            g_iap = NULL;
            g_session_active = 0;
            g_accept_gen++;
        }
        pthread_mutex_unlock(&g_state_mtx);
    }
    return ref;
}

__attribute__((constructor)) static void cl_wired_init(void) {
    w_rg_log_init();
}

/* 进程正常退出/dlclose 析构保护：立即止停 start_thread 并清空 g_iap，
 * 防止熄火/重启间隙 6s 延迟线程拿悬空 ICinemoIAP* 触发 SIGSEGV 产 dio_manager core */
__attribute__((destructor)) static void cl_wired_dtor(void) {
    g_wired_shutting_down = 1;
    pthread_mutex_lock(&g_state_mtx);
    g_session_active = 0;
    g_accept_gen++;
    g_iap = NULL;
    pthread_mutex_unlock(&g_state_mtx);
    for (int i = 0; i < 30; i++) {
        pthread_mutex_lock(&g_thr_mtx);
        int running = g_active_threads;
        pthread_mutex_unlock(&g_thr_mtx);
        if (!running) break;
        usleep(10000);
    }
}
