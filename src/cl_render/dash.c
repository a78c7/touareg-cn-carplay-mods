/*
 * dash.c - cluster info box for cl_render (VW Touareg MH2p, v21 inline sport-gauge & large-font edition).
 *
 * Translucent dark cards on the left/right of the CarPlay map on the instrument cluster, aligned flush with
 * the cluster's lower gear/speed trapezoid corners (left x=5..300, right x=1620..1915, both 295px wide).
 * Features:
 *   - Bold pre-rendered Noto Sans CJK SC glyphs (up to 46px value digits) across all 52 telemetry items;
 *   - Inline sport gauges beneath dynamic rows (bars=1 default, bars=0 to disable):
 *       1) Segmented slanted sport blocks (with redline tail blocks) for RPM, power, torque, pedal, brake;
 *       2) Center-zero bipolar slider bar (with center white tick) for G-force, steering angle, pitch & roll;
 *       3) Thermal / range bar (with cold/optimal/hot color transitions & target ticks) for oil, gearbox,
 *          coolant, tire pressures & fuel level;
 *       4) Crisp subtle row dividers across all rows.
 *   - Independent font sizing per box (left and right boxes never force each other into a smaller font).
 *
 * SPDX-License-Identifier: CC-BY-NC-SA-4.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Derived from fifthBro/mh2p-cluster; licensed under CC BY-NC-SA 4.0
 * (see docs/licenses/CC-BY-NC-SA-4.0.md and docs/licenses/THIRD_PARTY_NOTICES.md)
 * FREE & OPEN SOURCE — STRICTLY PROHIBITED FOR COMMERCIAL SALE.
 */
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "dash_font.h"
#include "touareg_state_shm.h"
#include "nav_math.h"

#define DASH_NAN(x) ((x) != (x))
static inline float dash_nanf(void) { union { uint32_t u; float f; } v = { 0x7fc00000u }; return v.f; }
static int dash_round(double d) { return d < 0 ? -(int)(-d + 0.5) : (int)(d + 0.5); }

#define DASH_MAX_ROWS 10
#define DASH_TIREMAP_MAX_ROWS 2  /* AGENTS.md:23 — 1 visual protagonist + at most 1 auxiliary readout */
#define DASH_MAX_W    600
#define DASH_MAX_H    640
#define DASH_PAD_X    13
#define DASH_GAP      10
#define DASH_RADIUS   12
#define DASH_STATE    "/tmp/dash.state"

typedef struct {
    int enabled;   /* info=0 / show=0 hides the box */
    int x, y;      /* top-left in cluster window pixels */
    int alpha;     /* background opacity 0..255 */
    int tank_l;    /* tank capacity in litres for the fuel row; 0 = show percent */
    int stale_ms;  /* hide the box when the Java side stopped writing for this long */
    int lat_flip;  /* 1 = invert the lateral g sign */
    int max_h;     /* space available below y before the cluster's gear box */
    int compact;   /* font size: -1 auto (by row count), 0 normal, 1 compact, 2 small */
    int right;     /* x of the box's right edge (0 = width from the content) */
    int bars;      /* 1 = inline sport gauge bars beneath dynamic rows (default), 0 = text only */
    int smooth;    /* v22.0: 1 = exponential damping interpolation on gauge bars (default), 0 = raw step */
    double trip_base; /* odometer reading (km) where the cluster's Trip was last reset; Trip = odometer - this */
    int acc_r, acc_g, acc_b; /* v23.5: theme accent color (ambient-light match, default #22d3ee) */
    char accent[12];
} dash_conf_t;

/* 默认 y=200、max_h=308（y=200..508），永久预留原车顶栏在百度/苹果下发车道指引时撑高至 y≈190 的空间，
 * 上下均与原车边界（y=190 车道底线 / y=518 挡位梯形）保持 10px 对称呼吸缝。 */
static dash_conf_t g_dash_conf = { 1, 5, 200, 200, 90, 5000, 0, 308, -1, 300, 1, 1, 0, 34, 211, 238, "#22d3ee" };

/* ---- the item catalogue: config key, label (also accepted in items=), unit, sample for column width ---- */
enum { IT_POWER, IT_TORQUE, IT_G, IT_GLONG, IT_GLAT, IT_RPM, IT_SPEED, IT_PEDAL, IT_BRAKE, IT_STEER, IT_GEAR,
       IT_GEARBOX, IT_OIL, IT_COOLANT, IT_OUTSIDE, IT_CONS, IT_FUEL, IT_RANGE,
       IT_S_AVG, IT_S_DIST, IT_S_SPD, IT_S_TIME,      /* board computer memory 自启动起 (since start) */
       IT_R_AVG, IT_R_DIST, IT_R_SPD, IT_R_TIME,      /* 自上次加油起 (since refuelling) */
       IT_L_AVG, IT_L_DIST, IT_L_SPD, IT_L_TIME,      /* 累计 (long term) */
       IT_T100, IT_PMAX, IT_TQMAX, IT_GMAX,           /* v18: 0-100 km/h, maxima since the head unit started */
       IT_TRIPKM,                                     /* v19.2: Trip = odometer - trip_base (dash.conf) */
       IT_TIRES, IT_TPFL, IT_TPFR, IT_TPRL, IT_TPRR,  /* v21: 4-wheel & individual tire pressures (bar) */
       IT_PITCH, IT_ROLL, IT_ALT,                     /* v21: offroad pitch/roll angles, GNSS altitude */
       IT_REALSPEED, IT_YAW, IT_CABIN,                /* v23.5: unscaled speed, yaw rate, cabin temp */
       IT_WFL, IT_WFR, IT_WRL, IT_WRR, IT_COND,       /* v23.5: 4-wheel speeds & chassis status/warnings */
       IT_HEADING,                                    /* v25.0: offroad compass true heading (0..359°) */
       IT_TIREMAP,                                    /* one selectable graphic: full-height standalone or elastic mixed band */
       IT_N };
typedef struct { const char *key; const char *label; const char *unit; const char *sample; } dash_item;

static const dash_item g_items[IT_N] = {
    { "power",        "功率",           "kW",      "888" },
    { "torque",       "扭矩",           "Nm",      "888" },
    { "g",            "G 值",           "g",       "+8.88" },
    { "glong",        "纵向 G",         "g",       "+8.88" },
    { "glat",         "横向 G",         "g",       "+8.88" },
    { "rpm",          "转速",           "rpm",     "8888" },
    { "speed",        "车速",           "km/h",    "888" },
    { "pedal",        "油门",           "%",       "888" },
    { "brake",        "制动压力",       "bar",     "88.8" },
    { "steer",        "转向角",         "°",       "-888" },
    { "gear",         "挡位",           NULL,      "M8" },
    { "gearbox",      "变速箱油温",     "°C",      "188" },
    { "oil",          "机油温度",       "°C",      "188" },
    { "coolant",      "冷却液温度",     "°C",      "188" },
    { "outside",      "车外温度",       "°C",      "-88" },
    { "cons",         "当前消耗",       "L/100km", "88.8" },
    { "fuel",         "燃油存量",       "L",       "188" },
    { "range",        "续驶里程",       "km",      "1888" },
    { "trip",         "本次油耗",       "L/100km", "88.8" },
    { "tripdist",     "本次里程",       "km",      "8888" },
    { "tripspeed",    "本次均速",       "km/h",    "188" },
    { "triptime",     "本次时长",       "h",       "88:88" },
    { "refuel",       "加油后油耗",     "L/100km", "88.8" },
    { "refueldist",   "加油后里程",     "km",      "8888" },
    { "refuelspeed",  "加油后均速",     "km/h",    "188" },
    { "refueltime",   "加油后时长",     "h",       "88:88" },
    { "total",        "累计油耗",       "L/100km", "88.8" },
    { "totaldist",    "累计里程",       "km",      "8888" },
    { "totalspeed",   "累计均速",       "km/h",    "188" },
    { "totaltime",    "累计时长",       "h",       "88:88" },
    { "t100",         "0–100",          "s",       "88.8" },
    { "pmax",         "最大功率",       "kW",      "888" },
    { "tqmax",        "最大扭矩",       "Nm",      "8888" },
    { "gmax",         "最大 G 值",      "g",       "8.88" },
    { "tripkm",       "Trip",           "km",      "8888.8" },
    { "tires",        "四轮胎压",       "bar",     "8.8·8.8" },
    { "tpfl",         "左前胎压",       "bar",     "8.8" },
    { "tpfr",         "右前胎压",       "bar",     "8.8" },
    { "tprl",         "左后胎压",       "bar",     "8.8" },
    { "tprr",         "右后胎压",       "bar",     "8.8" },
    { "pitch",        "俯仰角",         "°",       "-88.8" },
    { "roll",         "侧倾角",         "°",       "-88.8" },
    { "alt",          "海拔",           "m",       "8888" },
    { "realspeed",    "真实车速",       "km/h",    "888" },
    { "yaw",          "横摆角速",       "°/s",     "+88.8" },
    { "cabin",        "车内温度",       "°C",      "88.8" },
    { "wfl",          "左前轮速",       "km/h",    "888.8" },
    { "wfr",          "右前轮速",       "km/h",    "888.8" },
    { "wrl",          "左后轮速",       "km/h",    "888.8" },
    { "wrr",          "右后轮速",       "km/h",    "888.8" },
    { "cond",         "底盘工况",       NULL,      "HOT!" },
    { "heading",      "航向",           "°",       "359" },
    { "tiremap",      "四轮胎压图",     NULL,      "8.8" },
};
static int g_rows[DASH_MAX_ROWS] = { IT_POWER, IT_TORQUE, IT_G, IT_RPM, IT_OIL, IT_GEARBOX };
static int g_nrows = 6;

/* parsed values; NAN / -999 = not available. Board computer memories: [0] 自启动起, [1] 自上次加油起, [2] 累计 */
typedef struct {
    long  n;
    float p, gx, gy, cv, spd, brk;
    float avg[3], dist[3], bspd[3];
    float t1, t1r, pmx, gmx;
    double odo;
    int   tqx;
    int   tq, gm, gc, gbt, oil, cool, cu, tank, rpm, ped, str, out, rng, acc;
    int   avgu[3], btime[3];
    int   tpst, alt;
    float tpfl, tpfr, tprl, tprr, pitch, roll, hdg;
    float rspd, yaw, cab, wfl, wfr, wrl, wrr;
    int   cf, pok, tqok, incok, ssok, p360ok;
    int   dmode, offr, sok, slvl, stgt, smov, sh[4], rsw, rhw, dng;
} dash_vals_t;

/* ---- layout (computed once in dash_layout) ---- */
static const dash_glyph *L_val, *L_lab, *L_unit;
static int L_nval, L_nlab, L_nunit, L_row_h, L_base_off, L_pad_y, L_fidx;
static int g_dash_w = 295, g_dash_h = 100, L_lab_x, L_val_r, L_unit_x;

static char      g_dash_line[2048];
static int       g_dash_have;
static uint64_t  g_dash_last_new_ms;
static long      g_dash_last_n = -1;
static uint32_t  g_dash_pxbuf[2][DASH_MAX_W * DASH_MAX_H];
static uint32_t *g_dash_px = g_dash_pxbuf[0];

/* Seqlock 共享内存只读映射与跨线程/跨模块共享的最新一拍遥测快照（持 g_dash_latest_mx 防 Data Race，
 * 配合单调版本号 g_dash_latest_gen 彻底解耦“刷新”与“消费”，杜绝 read_acc_flag/v23_update_telemetry 偷吃） */
static pthread_mutex_t            g_dash_latest_mx = PTHREAD_MUTEX_INITIALIZER;
static const touareg_state_shm_t *g_dash_shm = NULL;
static uint64_t                   g_dash_shm_try_ms = 0;
static dash_vals_t                g_dash_latest;
static int                        g_dash_latest_valid = 0;
static uint64_t                   g_dash_latest_poll_ms = 0;
static uint64_t                   g_dash_latest_gen = 0;
static uint64_t                   g_dash_poll_gen = 0;

typedef struct {
    dash_conf_t conf; int rows[DASH_MAX_ROWS], nrows;
    const dash_glyph *val, *lab, *unit; int nval, nlab, nunit, row_h, base_off, pad_y, fidx, w, h, lab_x, val_r, unit_x;
} dash_box_t;
static dash_box_t g_box[2];
static int g_box_cur, g_box_init;

static void dash_save(dash_box_t *b) {
    b->conf = g_dash_conf; memcpy(b->rows, g_rows, sizeof g_rows); b->nrows = g_nrows;
    b->val = L_val; b->lab = L_lab; b->unit = L_unit; b->nval = L_nval; b->nlab = L_nlab; b->nunit = L_nunit;
    b->row_h = L_row_h; b->base_off = L_base_off; b->pad_y = L_pad_y; b->fidx = L_fidx; b->w = g_dash_w; b->h = g_dash_h;
    b->lab_x = L_lab_x; b->val_r = L_val_r; b->unit_x = L_unit_x;
}
static void dash_load(const dash_box_t *b) {
    g_dash_conf = b->conf; memcpy(g_rows, b->rows, sizeof g_rows); g_nrows = b->nrows;
    L_val = b->val; L_lab = b->lab; L_unit = b->unit; L_nval = b->nval; L_nlab = b->nlab; L_nunit = b->nunit;
    L_row_h = b->row_h; L_base_off = b->base_off; L_pad_y = b->pad_y; L_fidx = b->fidx; g_dash_w = b->w; g_dash_h = b->h;
    L_lab_x = b->lab_x; L_val_r = b->val_r; L_unit_x = b->unit_x;
}
static void dash_use(int i) {
    if (!g_box_init) {
        g_box_init = 1;
        dash_save(&g_box[0]); g_box[1] = g_box[0];
        g_box[1].conf.enabled = 0; g_box[1].conf.x = 1620; g_box[1].conf.right = 1915; g_box[1].nrows = 0;
    }
    if (i == g_box_cur) return;
    dash_save(&g_box[g_box_cur]);
    dash_load(&g_box[i]);
    g_dash_px = g_dash_pxbuf[i];
    g_box_cur = i;
}

/* Keep IT_TIREMAP unique and paired with at most one auxiliary readout (AGENTS.md:23). */
static void dash_clamp_tiremap_rows(void) {
    int has_map = 0;
    for (int i = 0; i < g_nrows; i++) if (g_rows[i] == IT_TIREMAP) { has_map = 1; break; }
    if (!has_map) return;
    int out = 0, seen_map = 0, aux = 0;
    for (int i = 0; i < g_nrows; i++) {
        if (g_rows[i] == IT_TIREMAP) {
            if (seen_map) continue;
            seen_map = 1;
            g_rows[out++] = IT_TIREMAP;
        } else if (aux < DASH_TIREMAP_MAX_ROWS - 1) {
            aux++;
            g_rows[out++] = g_rows[i];
        }
    }
    g_nrows = out;
}

static void dash_parse_items(const char *v) {
    int n = 0, has_map = 0;
    char buf[512];
    strncpy(buf, v, sizeof buf - 1); buf[sizeof buf - 1] = 0;
    char *s = buf;
    while (*s && n < DASH_MAX_ROWS) {
        char *e = s;
        while (*e && *e != ',' && *e != '\n' && *e != '\r' && *e != '#') e++;
        char term = *e; *e = 0;
        char tok[64]; int tl = 0;
        for (char *p = s; *p && tl < 63; p++) if (*p != ' ' && *p != '\t') tok[tl++] = *p;
        tok[tl] = 0;
        if (tl) {
            if (!strcmp(tok, "0-100")) { g_rows[n++] = IT_T100; tl = 0; }
            for (int i = 0; tl && i < IT_N; i++) {
                char lab[64]; int ll = 0;
                for (const char *p = g_items[i].label; *p && ll < 63; p++) if (*p != ' ' && *p != '|') lab[ll++] = *p;
                lab[ll] = 0;
                if (!strcmp(tok, g_items[i].key) || !strcmp(tok, lab)) {
                    if (i == IT_TIREMAP && has_map) break;
                    if (i == IT_TIREMAP) has_map = 1;
                    g_rows[n++] = i;
                    break;
                }
                if (i >= IT_S_AVG && i <= IT_L_TIME) {
                    static const char *mem[] = { "自启动起", "自上次加油起", "累计" }, *val[] = { "平均消耗", "行驶里程", "平均车速", "行驶时间" };
                    char old[64]; snprintf(old, sizeof old, "%s%s", mem[(i - IT_S_AVG) / 4], val[(i - IT_S_AVG) % 4]);
                    if (!strcmp(tok, old)) { g_rows[n++] = i; break; }
                }
            }
        }
        if (!term || term == '\n' || term == '\r' || term == '#') break;
        s = e + 1;
    }
    if (n > 0) {
        g_nrows = n;
        dash_clamp_tiremap_rows();
    }
}

static int dash_hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int dash_parse_accent(const char *s, int *r, int *g, int *b, char out[12]) {
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '#') s++;
    int h[6];
    for (int i = 0; i < 6; i++) {
        h[i] = dash_hex_nibble(s[i]);
        if (h[i] < 0) return 0;
    }
    *r = (h[0] << 4) | h[1];
    *g = (h[2] << 4) | h[3];
    *b = (h[4] << 4) | h[5];
    snprintf(out, 12, "#%02x%02x%02x", *r, *g, *b);
    return 1;
}

static void dash_read_conf_line1(const char *l) {
    int v;
    while (*l == ' ' || *l == '\t') l++;
    if (*l == '#') return;
    if (!strncmp(l, "items", 5)) { const char *eq = strchr(l, '='); if (eq) dash_parse_items(eq + 1); return; }
    if (!strncmp(l, "accent", 6)) {
        const char *eq = strchr(l, '=');
        if (eq) {
            int ar, ag, ab; char hex[12];
            if (dash_parse_accent(eq + 1, &ar, &ag, &ab, hex)) {
                g_dash_conf.acc_r = ar; g_dash_conf.acc_g = ag; g_dash_conf.acc_b = ab;
                snprintf(g_dash_conf.accent, sizeof(g_dash_conf.accent), "%s", hex);
            }
        }
        return;
    }
    if (sscanf(l, "info = %d", &v) == 1 || sscanf(l, "show = %d", &v) == 1) g_dash_conf.enabled = v;
    else if (sscanf(l, "info_x = %d", &v) == 1 || sscanf(l, "x = %d", &v) == 1) g_dash_conf.x = v;
    else if (sscanf(l, "info_y = %d", &v) == 1 || sscanf(l, "y = %d", &v) == 1) {
        /* 自动迁移旧版默认 y=164/172 至 y=200，避免老车 OTA 保留旧 dash.conf 后仍被百度车道指引顶栏压线 */
        if (v == 164 || v == 172) v = 200;
        g_dash_conf.y = v;
    }
    else if (sscanf(l, "info_alpha = %d", &v) == 1 || sscanf(l, "alpha = %d", &v) == 1) g_dash_conf.alpha = v < 0 ? 0 : v > 255 ? 255 : v;
    else if (sscanf(l, "tank_l = %d", &v) == 1) g_dash_conf.tank_l = v;
    else if (sscanf(l, "trip_base = %lf", &g_dash_conf.trip_base) == 1) ;
    else if (sscanf(l, "lat_flip = %d", &v) == 1) g_dash_conf.lat_flip = v;
    else if (sscanf(l, "max_h = %d", &v) == 1) g_dash_conf.max_h = v;
    else if (sscanf(l, "compact = %d", &v) == 1) g_dash_conf.compact = v;
    else if (sscanf(l, "right = %d", &v) == 1) g_dash_conf.right = v;
    else if (sscanf(l, "bars = %d", &v) == 1) g_dash_conf.bars = v ? 1 : 0;
    else if (sscanf(l, "smooth = %d", &v) == 1) g_dash_conf.smooth = v ? 1 : 0;
}

static void dash_read_conf_line(const char *l) {
    while (*l == ' ' || *l == '\t') l++;
    if (!strncmp(l, "r_", 2)) {
        int prev = g_box_cur; dash_use(1); dash_read_conf_line1(l + 2); dash_use(prev);
        return;
    }
    int v, cur = g_box_cur;
    dash_read_conf_line1(l);
    double dv;
    if (sscanf(l, "tank_l = %d", &v) == 1 || sscanf(l, "lat_flip = %d", &v) == 1 || sscanf(l, "trip_base = %lf", &dv) == 1 ||
        sscanf(l, "alpha = %d", &v) == 1 || sscanf(l, "info_alpha = %d", &v) == 1 ||
        sscanf(l, "bars = %d", &v) == 1 || sscanf(l, "smooth = %d", &v) == 1 || !strncmp(l, "accent", 6)) {
        dash_use(1 - cur); dash_read_conf_line1(l); dash_use(cur);
    }
}

static const dash_glyph *dash_find(const dash_glyph *set, int n, const char *key) {
    for (int i = 0; i < n; i++) if (!strcmp(set[i].key, key)) return &set[i];
    return NULL;
}

static const char *dash_next_char(const char *p, char out[5]) {
    unsigned char c = (unsigned char)*p;
    int len = 1;
    if ((c & 0xE0) == 0xC0 && p[1]) len = 2;
    else if ((c & 0xF0) == 0xE0 && p[1] && p[2]) len = 3;
    else if ((c & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) len = 4;
    for (int i = 0; i < len; i++) out[i] = p[i];
    out[len] = 0;
    return p + len;
}

static int dash_str_w(const char *s) {
    int w = 0;
    char k[5];
    for (const char *p = s; *p; ) {
        p = dash_next_char(p, k);
        const dash_glyph *gl = dash_find(L_val, L_nval, k);
        if (gl) w += gl->adv;
    }
    return w;
}

static void dash_fonts(int sz) {   /* 0 xlarge 46px, 1 large 41px, 2 medium 35px, 3 compact 29px */
    L_fidx = sz < 0 ? 0 : (sz > 3 ? 3 : sz);
    if (L_fidx == 1) {
        L_val = dash_m_val; L_nval = DASH_M_VAL_N; L_lab = dash_m_lab; L_nlab = DASH_M_LAB_N;
        L_unit = dash_m_unit; L_nunit = DASH_M_UNIT_N;
    } else if (L_fidx == 0) {
        L_val = dash_n_val; L_nval = DASH_N_VAL_N; L_lab = dash_n_lab; L_nlab = DASH_N_LAB_N;
        L_unit = dash_n_unit; L_nunit = DASH_N_UNIT_N;
    } else if (L_fidx == 2) {
        L_val = dash_c_val; L_nval = DASH_C_VAL_N; L_lab = dash_c_lab; L_nlab = DASH_C_LAB_N;
        L_unit = dash_c_unit; L_nunit = DASH_C_UNIT_N;
    } else {
        L_val = dash_s_val; L_nval = DASH_S_VAL_N; L_lab = dash_s_lab; L_nlab = DASH_S_LAB_N;
        L_unit = dash_s_unit; L_nunit = DASH_S_UNIT_N;
    }
}

static int dash_has_tiremap(void) {
    for (int i = 0; i < g_nrows; i++) if (g_rows[i] == IT_TIREMAP) return 1;
    return 0;
}

static int dash_row_need(int r, int gap, int ugap) {
    const dash_item *it = &g_items[g_rows[r]];
    const dash_glyph *gl = dash_find(L_lab, L_nlab, it->label);
    int lw = gl ? gl->adv : 0;
    int vw = dash_str_w(it->sample);
    int uw = 0;
    if (it->unit) {
        gl = dash_find(L_unit, L_nunit, it->unit);
        uw = gl ? gl->adv : 0;
    }
    int rneed = lw + gap + vw + (uw > 0 ? ugap + uw : 0);
    /* A value on either side of the car and both tires. */
    if (g_rows[r] == IT_TIREMAP) rneed = 2 * vw + 90;
    return rneed;
}

static int dash_max_row_need(int gap, int ugap) {
    int max_need = 0;
    for (int r = 0; r < g_nrows; r++) {
        int rneed = dash_row_need(r, gap, ugap);
        if (rneed > max_need) max_need = rneed;
    }
    return max_need;
}

static int dash_item_has_bar(int it) {
    if (!g_dash_conf.bars) return 0;
    switch (it) {
    case IT_RPM: case IT_POWER: case IT_TORQUE: case IT_PEDAL: case IT_BRAKE:
    case IT_G: case IT_GLONG: case IT_GLAT: case IT_STEER: case IT_PITCH: case IT_ROLL: case IT_YAW:
    case IT_OIL: case IT_GEARBOX: case IT_COOLANT: case IT_CABIN: case IT_FUEL:
    case IT_TIRES: case IT_TPFL: case IT_TPFR: case IT_TPRL: case IT_TPRR:
        return 1;
    default:
        return 0;
    }
}

/* A standalone diagram uses the original full card when it fits. Keep
 * recognizing saved four-wheel presets independently of the new item. */
static int dash_tire_card(void) {
    if (g_dash_conf.max_h < 272) return 0;
    if (g_dash_conf.right > g_dash_conf.x && g_dash_conf.right - g_dash_conf.x < 260) return 0;
    if (g_nrows == 1) return g_rows[0] == IT_TIREMAP;
    if (g_nrows != 4) return 0;
    unsigned wheels = 0;
    for (int r = 0; r < 4; r++) {
        if (g_rows[r] < IT_TPFL || g_rows[r] > IT_TPRR) return 0;
        wheels |= 1u << (g_rows[r] - IT_TPFL);
    }
    return wheels == 15;
}

static void dash_layout(void) {
    dash_clamp_tiremap_rows();
    /* Row heights tuned for max_h=308 (y=200..508, permanent clearance for OEM lane-guidance top bar y<=190):
     *   1-4 rows : stretched up to 73px/row (4 rows = 304px)
     *   5 rows   : 59px/row -> 307px (full 46px XL bold digits + 8px inline sport bar)
     *   6 rows   : 49px/row -> 308px (full 41px L bold digits + 7px inline sport bar)
     *   7 rows   : 42px/row -> 308px (35px M bold digits)
     *   8-10 rows: 30px/row -> up to 308px (29px S bold digits) */
    static const int ROW_H[4] = { 59, 49, 42, 30 }, PAD_Y[4] = { 6, 7, 7, 4 }, BASE[4] = { 16, 14, 12, 10 };
    int target = g_dash_conf.right > g_dash_conf.x ? g_dash_conf.right - g_dash_conf.x : 0;
    if (dash_tire_card()) {
        g_dash_w = !target ? 295 : target > DASH_MAX_W ? DASH_MAX_W : target;
        g_dash_h = g_dash_conf.max_h < 308 ? g_dash_conf.max_h : 308;
        dash_fonts(g_dash_w >= 288 ? 0 : g_dash_w >= 272 ? 1 : 2);
        L_base_off = BASE[L_fidx];
        return;
    }
    if (dash_has_tiremap()) {
        /* Elastic card layout (AGENTS.md:22-23): fill up to 308 px so mixed mode
         * keeps the full 86 x 202 body (>= 65% of card height) alongside 1 large aux row. */
        int aux_r = -1;
        for (int r = 0; r < g_nrows; r++) if (g_rows[r] != IT_TIREMAP) { aux_r = r; break; }
        g_dash_w = !target ? 295 : (target > DASH_MAX_W ? DASH_MAX_W : target);
        int min_h = aux_r >= 0 ? 98 : 68;
        g_dash_h = g_dash_conf.max_h < 308 ? g_dash_conf.max_h : 308;
        if (g_dash_h < min_h) g_dash_h = min_h;
        if (g_dash_h > DASH_MAX_H) g_dash_h = DASH_MAX_H;
        int szh = g_dash_h >= 286 ? 0 : g_dash_h >= 272 ? 1 : g_dash_h >= 190 ? 2 : 3;
        L_pad_y = (szh == 0) ? 6 : 4;
        L_row_h = (aux_r >= 0) ? ROW_H[szh] : 0;
        int sz = g_dash_conf.compact, autosz = sz < 0 || sz > 2;
        int min_sz = (autosz || sz == 0) ? 0 : sz + 1;
        sz = szh > min_sz ? szh : min_sz;
        int pad = DASH_PAD_X, gap = DASH_GAP, ugap = 5;
        if (aux_r >= 0) {
            /* Size the auxiliary readout independently so wide labels never shrink tire digits. */
            for (;;) {
                dash_fonts(sz);
                pad = DASH_PAD_X; gap = DASH_GAP; ugap = 5;
                int need = pad + dash_row_need(aux_r, gap, ugap) + pad;
                if (need <= g_dash_w) break;
                pad = 10; gap = 6; ugap = 4;
                need = pad + dash_row_need(aux_r, gap, ugap) + pad;
                if (need <= g_dash_w || sz == 3) break;
                sz++;
            }
        } else {
            dash_fonts(g_dash_w >= 288 ? 0 : g_dash_w >= 272 ? 1 : g_dash_w >= 260 ? 2 : 3);
            sz = L_fidx;
        }
        L_base_off = BASE[sz];
        L_lab_x = pad;
        L_unit_x = ugap;
        L_val_r = g_dash_w - pad;
        return;
    }
    int sz = g_dash_conf.compact, autosz = sz < 0 || sz > 2;
    if (!autosz) sz = sz == 0 ? 0 : sz + 1;
    else {
        for (sz = 0; sz < 3; sz++) if (PAD_Y[sz] * 2 + g_nrows * ROW_H[sz] <= g_dash_conf.max_h) break;
    }
    int szh = sz;
    int rneed = 0, pad = DASH_PAD_X, gap = DASH_GAP, ugap = 5;
    for (;;) {
        dash_fonts(sz);
        pad = DASH_PAD_X; gap = DASH_GAP; ugap = 5;
        rneed = dash_max_row_need(gap, ugap);
        int need = pad + rneed + pad;
        if (!target || need <= target) break;
        pad = 10; gap = 6; ugap = 4;
        rneed = dash_max_row_need(gap, ugap);
        need = pad + rneed + pad;
        if (need <= target || !autosz || sz == 3) break;
        sz++;
    }
    L_row_h = ROW_H[szh]; L_pad_y = PAD_Y[szh]; L_base_off = BASE[sz];
    /* When <= 4 rows, stretch row height up to 73px so bars and huge digits breathe naturally inside 308px */
    if (szh == 0 && g_nrows > 0 && g_nrows <= 4) {
        int rh = (g_dash_conf.max_h - L_pad_y * 2) / g_nrows;
        if (rh > 73) rh = 73;
        if (rh > L_row_h) L_row_h = rh;
    }
    L_lab_x = pad;
    L_unit_x = ugap; /* stores ugap between value and unit */
    g_dash_w = target ? target : (pad + rneed + pad);
    L_val_r = g_dash_w - pad;
    g_dash_h = L_pad_y * 2 + g_nrows * L_row_h;
    if (g_dash_w > DASH_MAX_W) g_dash_w = DASH_MAX_W;
    if (g_dash_h > DASH_MAX_H) g_dash_h = DASH_MAX_H;
}

static void dash_parse(const char *line, dash_vals_t *o) {
    float nanv = dash_nanf();
    o->n = -1;
    o->p = o->gx = o->gy = o->cv = o->spd = o->brk = nanv;
    o->tq = o->gm = o->gc = o->gbt = o->oil = o->cool = o->cu = o->tank = o->rpm = o->ped = o->str = o->out = o->rng = o->acc = -999;
    for (int m = 0; m < 3; m++) { o->avg[m] = o->dist[m] = o->bspd[m] = nanv; o->avgu[m] = o->btime[m] = -999; }
    o->t1 = o->t1r = o->pmx = o->gmx = nanv; o->tqx = -999; o->odo = nanv;
    o->alt = -999; o->tpst = 0;
    o->tpfl = o->tpfr = o->tprl = o->tprr = o->pitch = o->roll = o->hdg = nanv;
    o->rspd = o->yaw = o->cab = o->wfl = o->wfr = o->wrl = o->wrr = nanv;
    o->cf = -999; o->pok = -1; o->tqok = -1; o->incok = -1; o->ssok = -1; o->p360ok = -1;
    o->dmode = -1; o->offr = 0; o->sok = -1; o->slvl = 0; o->stgt = 0; o->smov = 0;
    o->sh[0] = o->sh[1] = o->sh[2] = o->sh[3] = -1;
    o->rsw = 20; o->rhw = 35; o->dng = -1;
    static const char *BK[3][5] = { { "ca", "au", "td", "ts", "tt" }, { "cr", "cru", "rd", "rs", "rt" },
                                    { "cl", "clu", "ld", "ls", "lt" } };
    const char *s = line;
    while (*s) {
        while (*s == ' ' || *s == '\n' || *s == '\r') s++;
        if (!*s) break;
        const char *eq = strchr(s, '=');
        if (!eq) break;
        char key[8]; int kl = (int)(eq - s); if (kl > 7) kl = 7;
        memcpy(key, s, kl); key[kl] = 0;
        if (!strcmp(key, "sh")) {
            int f0 = -1, f1 = -1, r0 = -1, r1 = -1;
            if (sscanf(eq + 1, "%d,%d,%d,%d", &f0, &f1, &r0, &r1) == 4 &&
                f0 >= 0 && f0 <= 100 && f1 >= 0 && f1 <= 100 &&
                r0 >= 0 && r0 <= 100 && r1 >= 0 && r1 <= 100) {
                o->sh[0] = f0; o->sh[1] = f1; o->sh[2] = r0; o->sh[3] = r1;
            }
            while (*s && *s != ' ' && *s != '\n' && *s != '\r') s++;
            continue;
        }
        const char *valp = eq + 1;
        if (*valp == '\0' || *valp == ' ' || *valp == '\t' || *valp == '\n' || *valp == '\r') {
            while (*s && *s != ' ' && *s != '\n' && *s != '\r') s++;
            continue;
        }
        char *endp = NULL;
        double d = strtod(valp, &endp);
        if (endp == valp || !nav_isfinite_d(d) || d > 2000000000.0 || d < -2000000000.0 ||
            (*endp != '\0' && *endp != ' ' && *endp != '\n' && *endp != '\r' && *endp != '\t')) {
            while (*s && *s != ' ' && *s != '\n' && *s != '\r') s++;
            continue;
        }
        int di = dash_round(d);
        if      (!strcmp(key, "n"))     o->n = (long)d;
        else if (!strcmp(key, "p"))     o->p = (float)d;
        else if (!strcmp(key, "gx"))    o->gx = (float)d;
        else if (!strcmp(key, "gy"))    o->gy = (float)d;
        else if (!strcmp(key, "cv"))    o->cv = (float)d;
        else if (!strcmp(key, "spd"))   o->spd = (float)d;
        else if (!strcmp(key, "brk"))   o->brk = (float)d;
        else if (!strcmp(key, "tq"))    o->tq = di;
        else if (!strcmp(key, "gm"))    o->gm = di;
        else if (!strcmp(key, "gc"))    o->gc = di;
        else if (!strcmp(key, "gbt"))   o->gbt = di;
        else if (!strcmp(key, "oil"))   o->oil = di;
        else if (!strcmp(key, "cool"))  o->cool = di;
        else if (!strcmp(key, "cu"))    o->cu = di;
        else if (!strcmp(key, "tank"))  o->tank = di;
        else if (!strcmp(key, "rpm"))   o->rpm = di;
        else if (!strcmp(key, "ped"))   o->ped = di;
        else if (!strcmp(key, "str"))   o->str = di;
        else if (!strcmp(key, "out"))   o->out = di;
        else if (!strcmp(key, "rng"))   o->rng = di;
        else if (!strcmp(key, "acc"))   o->acc = di;
        else if (!strcmp(key, "t1"))    o->t1 = (float)d;
        else if (!strcmp(key, "t1r"))   o->t1r = (float)d;
        else if (!strcmp(key, "pmx"))   o->pmx = (float)d;
        else if (!strcmp(key, "tqx"))   o->tqx = di;
        else if (!strcmp(key, "gmx"))   o->gmx = (float)d;
        else if (!strcmp(key, "odo"))   o->odo = d;
        else if (!strcmp(key, "tpfl"))  o->tpfl = (float)d;
        else if (!strcmp(key, "tpfr"))  o->tpfr = (float)d;
        else if (!strcmp(key, "tprl"))  o->tprl = (float)d;
        else if (!strcmp(key, "tprr"))  o->tprr = (float)d;
        else if (!strcmp(key, "tpst"))  o->tpst = di;
        else if (!strcmp(key, "pitch")) o->pitch = (float)d;
        else if (!strcmp(key, "roll"))  o->roll = (float)d;
        else if (!strcmp(key, "hdg"))   o->hdg = (float)d;
        else if (!strcmp(key, "alt")) {
            const char *first = eq + 1;
            if (*first == '-') ++first;
            const char *end = first;
            while (*end >= '0' && *end <= '9') ++end;
            o->alt = (end > first && end - first <= 4 &&
                      (*end == 0 || *end == ' ' || *end == '\n' || *end == '\r') &&
                      di > -500 && di < 9000) ? di : -999;
        }
        else if (!strcmp(key, "rspd"))  o->rspd = (float)d;
        else if (!strcmp(key, "yaw"))   o->yaw = (float)d;
        else if (!strcmp(key, "cab"))   o->cab = (float)d;
        else if (!strcmp(key, "wfl"))   o->wfl = (float)d;
        else if (!strcmp(key, "wfr"))   o->wfr = (float)d;
        else if (!strcmp(key, "wrl"))   o->wrl = (float)d;
        else if (!strcmp(key, "wrr"))   o->wrr = (float)d;
        else if (!strcmp(key, "cf"))    o->cf = di;
        else if (!strcmp(key, "pok"))   o->pok = di;
        else if (!strcmp(key, "tqok"))  o->tqok = di;
        else if (!strcmp(key, "incok")) o->incok = di;
        else if (!strcmp(key, "ssok"))  o->ssok = di;
        else if (!strcmp(key, "p360ok")) o->p360ok = di;
        else if (!strcmp(key, "dmode")) o->dmode = di;
        else if (!strcmp(key, "offr"))  o->offr = (di != 0) ? 1 : 0;
        else if (!strcmp(key, "sok"))   o->sok = di;
        else if (!strcmp(key, "slvl"))  o->slvl = (di >= 0 && di <= 5) ? di : 0;
        else if (!strcmp(key, "stgt"))  o->stgt = (di >= 0 && di <= 5) ? di : 0;
        else if (!strcmp(key, "smov"))  o->smov = (di >= 0 && di <= 3) ? di : 0;
        else if (!strcmp(key, "rsw"))   { if (di >= 5 && di <= 40) o->rsw = di; }
        else if (!strcmp(key, "rhw"))   { if (di >= 15 && di <= 55) o->rhw = di; }
        else if (!strcmp(key, "dng"))   o->dng = (di == 0 || di == 1) ? di : -1;
        else {
            for (int m = 0; m < 3; m++) {
                if      (!strcmp(key, BK[m][0])) o->avg[m] = (float)d;
                else if (!strcmp(key, BK[m][1])) o->avgu[m] = di;
                else if (!strcmp(key, BK[m][2])) o->dist[m] = (float)d;
                else if (!strcmp(key, BK[m][3])) o->bspd[m] = (float)d;
                else if (!strcmp(key, BK[m][4])) o->btime[m] = di;
            }
        }
        while (*s && *s != ' ' && *s != '\n' && *s != '\r') s++;
    }
}

/* ---- drawing primitives ---- */
static inline uint32_t dash_px(int r, int g, int b, int a) {
    return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static inline void dash_blend_rgb(int px, int py, int r, int g, int b, int cov) {
    if (cov <= 0 || px < 0 || px >= g_dash_w || py < 0 || py >= g_dash_h) return;
    if (cov > 255) cov = 255;
    uint32_t d = g_dash_px[py * g_dash_w + px];
    int da = (int)(d >> 24), dr = (int)((d >> 16) & 255), dg = (int)((d >> 8) & 255), db = (int)(d & 255);
    int inv = 255 - cov;
    g_dash_px[py * g_dash_w + px] = dash_px((dr * inv + r * cov + 127) / 255,
                                            (dg * inv + g * cov + 127) / 255,
                                            (db * inv + b * cov + 127) / 255,
                                            da + ((255 - da) * cov + 127) / 255);
}

static void dash_fill_rect(int x0, int y0, int w, int h, int r, int g, int b, int a) {
    for (int dy = 0; dy < h; dy++) {
        for (int dx = 0; dx < w; dx++) dash_blend_rgb(x0 + dx, y0 + dy, r, g, b, a);
    }
}

static void dash_fill_bg(void) {
    const int R = DASH_RADIUS, W = g_dash_w, H = g_dash_h;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            float cov = 1.0f;
            int cx = x < R ? R : (x >= W - R ? W - R - 1 : x);
            int cy = y < R ? R : (y >= H - R ? H - R - 1 : y);
            if (cx != x || cy != y) {
                float dx = (float)(x - cx), dy = (float)(y - cy);
                cov = (float)R + 0.5f - nav_sqrtf(dx * dx + dy * dy);
                if (cov < 0) cov = 0;
                if (cov > 1) cov = 1;
            }
            int a = (int)(g_dash_conf.alpha * cov + 0.5f);
            g_dash_px[y * W + x] = (a > 0) ? dash_px(14, 18, 24, a) : 0u;
        }
    }
    /* Crisp subtle top edge border tinted with user accent color (default #22d3ee) */
    for (int x = R; x < W - R; x++) dash_blend_rgb(x, 0, g_dash_conf.acc_r, g_dash_conf.acc_g, g_dash_conf.acc_b, 84);
}

/* Smooth 4-stop dynamic heat color for segmented sport bars:
 *   <= 22% : base cool cyan/teal (idle / light cruise)
 *      34% : bright yellow  (~2200 rpm / ~153 Nm / ~85 kW)
 *      56% : vivid orange   (~3640 rpm / ~252 Nm / ~140 kW)
 *   >= 80% : crimson red    (~5200 rpm / ~360 Nm / ~200 kW) */
static void dash_seg_heat_color(float frac, int ar, int ag, int ab, int *or_, int *og, int *ob) {
    if (frac <= 0.22f) {
        *or_ = ar; *og = ag; *ob = ab;
        return;
    }
    int r0, g0, b0, r1, g1, b1;
    float t;
    if (frac < 0.34f) {
        t = (frac - 0.22f) / 0.12f;
        r0 = ar;  g0 = ag;  b0 = ab;
        r1 = 250; g1 = 218; b1 = 42;
    } else if (frac < 0.56f) {
        t = (frac - 0.34f) / 0.22f;
        r0 = 250; g0 = 218; b0 = 42;
        r1 = 255; g1 = 134; b1 = 28;
    } else if (frac < 0.80f) {
        t = (frac - 0.56f) / 0.24f;
        r0 = 255; g0 = 134; b0 = 28;
        r1 = 255; g1 = 48;  b1 = 66;
    } else {
        *or_ = 255; *og = 48; *ob = 66;
        return;
    }
    *or_ = (int)((float)r0 + (float)(r1 - r0) * t + 0.5f);
    *og  = (int)((float)g0 + (float)(g1 - g0) * t + 0.5f);
    *ob  = (int)((float)b0 + (float)(b1 - b0) * t + 0.5f);
}

/* 1) Anti-aliased segmented slanted sport blocks (whole-bar smooth 4-stop heat color: cyan -> yellow -> orange -> red) */
static void dash_draw_seg_bar(int x0, int y0, int w, int h, float frac, int nseg, int red_segs, int ar, int ag, int ab) {
    if (w < 40 || h < 4) return;
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    float slant = (float)h * 0.42f;
    float gap = 3.0f;
    float seg_w = ((float)w - slant - gap * (float)(nseg - 1)) / (float)nseg;
    if (seg_w < 3.0f) seg_w = 3.0f;
    float lit_pos = frac * (float)nseg;

    /* All lit segments share a single smooth dynamic heat color based on current load */
    int lr, lg, lb;
    dash_seg_heat_color(frac, ar, ag, ab, &lr, &lg, &lb);

    for (int s = 0; s < nseg; s++) {
        int is_red = (s >= nseg - red_segs);
        float fill = lit_pos - (float)s;
        if (fill < 0.0f) fill = 0.0f;
        if (fill > 1.0f) fill = 1.0f;

        /* Unlit background block color (redline tail stays visible in dim crimson even at idle) */
        int br = is_red ? 138 : 42;
        int bg = is_red ? 32  : 56;
        int bb = is_red ? 48  : 70;
        int ba = is_red ? 205 : 155;

        int cr = (int)(br + (lr - br) * fill + 0.5f);
        int cg = (int)(bg + (lg - bg) * fill + 0.5f);
        int cb = (int)(bb + (lb - bb) * fill + 0.5f);
        int ca = (int)(ba + (250 - ba) * fill + 0.5f);

        float sx_base = (float)x0 + (float)s * (seg_w + gap);
        for (int dy = 0; dy < h; dy++) {
            float shift = ((float)(h - 1 - dy) / (float)(h > 1 ? h - 1 : 1)) * slant;
            float L = sx_base + shift;
            float R = L + seg_w;
            int ix0 = (int)L - 1, ix1 = (int)R + 2;
            for (int px = ix0; px <= ix1; px++) {
                float cL = (float)px + 0.5f - L;
                float cR = R - ((float)px - 0.5f);
                float cov = cL < cR ? cL : cR;
                if (cov <= 0.0f) continue;
                if (cov > 1.0f) cov = 1.0f;
                dash_blend_rgb(px, y0 + dy, cr, cg, cb, (int)(ca * cov + 0.5f));
            }
        }
    }
}

/* 2) Center-zero bipolar slider bar (for G-force, steering angle, pitch & roll) */
static void dash_draw_bipolar_bar(int x0, int y0, int w, int h, float norm_signed, int has_val) {
    if (w < 40 || h < 4) return;
    int track_h = h >= 8 ? 6 : 5;
    int ty = y0 + (h - track_h) / 2;
    dash_fill_rect(x0, ty, w, track_h, 42, 56, 70, 165);

    int mid_x = x0 + w / 2;
    if (has_val) {
        if (norm_signed < -1.0f) norm_signed = -1.0f;
        if (norm_signed > 1.0f) norm_signed = 1.0f;
        int cur_x = mid_x + (int)(norm_signed * (float)(w / 2 - 4) + (norm_signed >= 0 ? 0.5f : -0.5f));
        int lx = cur_x < mid_x ? cur_x : mid_x;
        int rx = cur_x > mid_x ? cur_x : mid_x;
        if (rx > lx) {
            dash_fill_rect(lx, ty, rx - lx, track_h, g_dash_conf.acc_r, g_dash_conf.acc_g, g_dash_conf.acc_b, 225);
        }
        /* Bright white/cyan thumb marker */
        dash_fill_rect(cur_x - 2, y0, 5, h, 235, 248, 255, 250);
    }
    /* Center zero reference tick */
    dash_fill_rect(mid_x - 1, y0 - 1, 2, h + 2, 220, 232, 245, 220);
}

/* 3) Continuous thermal / pressure range bar with optimal-zone tick marks */
static void dash_draw_range_bar(int x0, int y0, int w, int h, float frac, int has_val,
                                float tick_lo, float tick_hi, int r, int g, int b) {
    if (w < 40 || h < 4) return;
    int track_h = h >= 8 ? 6 : 5;
    int ty = y0 + (h - track_h) / 2;
    dash_fill_rect(x0, ty, w, track_h, 42, 56, 70, 165);

    if (has_val) {
        if (frac < 0.0f) frac = 0.0f;
        if (frac > 1.0f) frac = 1.0f;
        int fw = (int)(frac * (float)w + 0.5f);
        if (fw < 4 && frac > 0.01f) fw = 4;
        if (fw > 0) dash_fill_rect(x0, ty, fw, track_h, r, g, b, 240);
    }
    if (tick_lo > 0.0f && tick_lo < 1.0f) {
        int tx = x0 + (int)(tick_lo * (float)w + 0.5f);
        dash_fill_rect(tx, y0, 2, h, 195, 210, 225, 180);
    }
    if (tick_hi > 0.0f && tick_hi < 1.0f) {
        int tx = x0 + (int)(tick_hi * (float)w + 0.5f);
        dash_fill_rect(tx, y0, 2, h, 255, 110, 110, 185);
    }
}

/* 统一转向角极性（实车左正右负：左打 str>0 进度条向左滑，右打 str<0 向右滑） */
static inline float dash_steer_bar_norm(int str) {
    return (str == -999) ? 0.0f : (-(float)str / 450.0f);
}

/* 四轮胎压异常判定：任一有效单轮 <1.95 bar 或网关报胎压告警位即判异常并输出最低胎压 */
static inline int dash_tires_is_low(const dash_vals_t *v, float *min_out) {
    float tps[4] = { v->tpfl, v->tpfr, v->tprl, v->tprr };
    float mn = dash_nanf();
    int any = 0;
    for (int i = 0; i < 4; i++) {
        if (!DASH_NAN(tps[i])) {
            if (!any || tps[i] < mn) { mn = tps[i]; any = 1; }
        }
    }
    if (min_out) *min_out = mn;
    return (v->tpst != 0) || (any && mn < 1.95f);
}

static void dash_draw_row_bar(int it, const dash_vals_t *v, int x0, int y0, int w, int h) {
    int ar = g_dash_conf.acc_r, ag = g_dash_conf.acc_g, ab = g_dash_conf.acc_b;
    switch (it) {
    case IT_RPM: {
        float f = (v->rpm > 0) ? ((float)v->rpm / 6500.0f) : 0.0f;
        dash_draw_seg_bar(x0, y0, w, h, f, 18, 4, ar, ag, ab);
        break;
    }
    case IT_POWER: {
        float f = (!DASH_NAN(v->p) && v->p > 0.0f) ? (v->p / 250.0f) : 0.0f;
        dash_draw_seg_bar(x0, y0, w, h, f, 18, 3, ar, ag, ab);
        break;
    }
    case IT_TORQUE: {
        float f = (v->tq > 0) ? ((float)v->tq / 450.0f) : 0.0f;
        dash_draw_seg_bar(x0, y0, w, h, f, 18, 3, ar, ag, ab);
        break;
    }
    case IT_PEDAL: {
        /* 城市轻油门非线性观感曲线（x^0.75 = sqrt(x)*sqrt(sqrt(x))），数字仍显示真实油门百分比 */
        float rf = (v->ped > 0) ? ((float)v->ped / 100.0f) : 0.0f;
        if (rf > 1.0f) rf = 1.0f;
        float f = (rf > 0.0f) ? (nav_sqrtf(rf) * nav_sqrtf(nav_sqrtf(rf))) : 0.0f;
        dash_draw_seg_bar(x0, y0, w, h, f, 18, 2, ar, ag, ab);
        break;
    }
    case IT_BRAKE: {
        float f = (!DASH_NAN(v->brk) && v->brk > 0.0f) ? (v->brk / 60.0f) : 0.0f;
        dash_draw_seg_bar(x0, y0, w, h, f, 18, 4, ar, ag, ab);
        break;
    }
    case IT_G: {
        int ok = !DASH_NAN(v->gx) && !DASH_NAN(v->gy);
        float gt = ok ? nav_sqrtf(v->gx * v->gx + v->gy * v->gy) : 0.0f;
        float sg = (ok && v->gx < -0.02f) ? -gt : gt;
        dash_draw_bipolar_bar(x0, y0, w, h, sg / 0.85f, ok);
        break;
    }
    case IT_GLONG:
        dash_draw_bipolar_bar(x0, y0, w, h, DASH_NAN(v->gx) ? 0.0f : (v->gx / 0.85f), !DASH_NAN(v->gx));
        break;
    case IT_GLAT: {
        float gy = DASH_NAN(v->gy) ? 0.0f : (g_dash_conf.lat_flip ? -v->gy : v->gy);
        dash_draw_bipolar_bar(x0, y0, w, h, gy / 0.85f, !DASH_NAN(v->gy));
        break;
    }
    case IT_STEER:
        dash_draw_bipolar_bar(x0, y0, w, h, dash_steer_bar_norm(v->str), v->str != -999);
        break;
    case IT_PITCH:
        dash_draw_bipolar_bar(x0, y0, w, h, DASH_NAN(v->pitch) ? 0.0f : (v->pitch / 25.0f), !DASH_NAN(v->pitch));
        break;
    case IT_ROLL:
        dash_draw_bipolar_bar(x0, y0, w, h, DASH_NAN(v->roll) ? 0.0f : (v->roll / 25.0f), !DASH_NAN(v->roll));
        break;
    case IT_YAW:
        dash_draw_bipolar_bar(x0, y0, w, h, DASH_NAN(v->yaw) ? 0.0f : (v->yaw / 30.0f), !DASH_NAN(v->yaw));
        break;
    case IT_CABIN: {
        int ok = !DASH_NAN(v->cab);
        int r = 68, g = 228, b = 152;
        if (ok && v->cab < 18.0f)      { r = 72;  g = 192; b = 255; }
        else if (ok && v->cab >= 28.0f) { r = 255; g = 140; b = 64;  }
        dash_draw_range_bar(x0, y0, w, h, ok ? ((v->cab - 10.0f) / 25.0f) : 0.0f, ok,
                            (18.0f - 10.0f) / 25.0f, (26.0f - 10.0f) / 25.0f, r, g, b);
        break;
    }
    case IT_OIL: {
        int ok = (v->oil != -999);
        int r = 68, g = 228, b = 152;
        if (ok && v->oil < 76)      { r = 72;  g = 192; b = 255; }
        else if (ok && v->oil >= 115) { r = 255; g = 68;  b = 72;  }
        dash_draw_range_bar(x0, y0, w, h, ok ? ((float)(v->oil - 50) / 80.0f) : 0.0f, ok,
                            (80.0f - 50.0f) / 80.0f, (115.0f - 50.0f) / 80.0f, r, g, b);
        break;
    }
    case IT_GEARBOX: {
        int ok = (v->gbt != -999 && v->gbt >= -40);
        int r = 68, g = 228, b = 152;
        if (ok && v->gbt < 60)       { r = 72;  g = 192; b = 255; }
        else if (ok && v->gbt >= 106) { r = 255; g = 68;  b = 72;  }
        dash_draw_range_bar(x0, y0, w, h, ok ? ((float)(v->gbt - 40) / 80.0f) : 0.0f, ok,
                            (65.0f - 40.0f) / 80.0f, (106.0f - 40.0f) / 80.0f, r, g, b);
        break;
    }
    case IT_COOLANT: {
        int ok = (v->cool != -999);
        int r = 68, g = 228, b = 152;
        if (ok && v->cool < 80)       { r = 72;  g = 192; b = 255; }
        else if (ok && v->cool >= 106) { r = 255; g = 68;  b = 72;  }
        dash_draw_range_bar(x0, y0, w, h, ok ? ((float)(v->cool - 50) / 70.0f) : 0.0f, ok,
                            (85.0f - 50.0f) / 70.0f, (106.0f - 50.0f) / 70.0f, r, g, b);
        break;
    }
    case IT_FUEL: {
        int ok = (v->tank != -999);
        int pct = ok ? (v->tank < 0 ? 0 : (v->tank > 100 ? 100 : v->tank)) : 0;
        int r = (ok && pct <= 15) ? 255 : 64;
        int g = (ok && pct <= 15) ? 128 : 208;
        int b = (ok && pct <= 15) ? 56  : 255;
        dash_draw_range_bar(x0, y0, w, h, ok ? ((float)pct / 100.0f) : 0.0f, ok, 0.15f, 0.0f, r, g, b);
        break;
    }
    case IT_TIRES: case IT_TPFL: case IT_TPFR: case IT_TPRL: case IT_TPRR: {
        float p = dash_nanf();
        int low = 0;
        if (it == IT_TPFL)      { p = v->tpfl; low = ((v->tpst & 1) != 0) || (!DASH_NAN(p) && p < 1.95f); }
        else if (it == IT_TPFR) { p = v->tpfr; low = ((v->tpst & 2) != 0) || (!DASH_NAN(p) && p < 1.95f); }
        else if (it == IT_TPRL) { p = v->tprl; low = ((v->tpst & 4) != 0) || (!DASH_NAN(p) && p < 1.95f); }
        else if (it == IT_TPRR) { p = v->tprr; low = ((v->tpst & 8) != 0) || (!DASH_NAN(p) && p < 1.95f); }
        else {
            float mn = dash_nanf();
            low = dash_tires_is_low(v, &mn);
            /* 四轮取有效前后轴均值，按四轮最低胎压判红；任一轮低压时进度条按最低胎压落入红区告警 */
            float f = (!DASH_NAN(v->tpfl) && !DASH_NAN(v->tpfr)) ? 0.5f * (v->tpfl + v->tpfr)
                      : (!DASH_NAN(v->tpfl) ? v->tpfl : v->tpfr);
            float r = (!DASH_NAN(v->tprl) && !DASH_NAN(v->tprr)) ? 0.5f * (v->tprl + v->tprr)
                      : (!DASH_NAN(v->tprl) ? v->tprl : v->tprr);
            if (!DASH_NAN(f) && !DASH_NAN(r)) p = 0.5f * (f + r);
            else if (!DASH_NAN(f)) p = f;
            else p = r;
            if (low && !DASH_NAN(mn)) p = mn;
        }
        int ok = !DASH_NAN(p);
        /* 1.5..3.4 bar 视区：低红警 <1.95 bar，高红刻度放宽至 3.1 bar 避免满载冷胎压 2.8~3.0 bar 及热胎误显红区 */
        dash_draw_range_bar(x0, y0, w, h, ok ? ((p - 1.5f) / 1.9f) : 0.0f, ok,
                            (2.1f - 1.5f) / 1.9f, (3.1f - 1.5f) / 1.9f,
                            low ? 255 : 68, low ? 72 : 228, low ? 72 : 152);
        break;
    }
    default:
        break;
    }
}

static void dash_blit_mask(const dash_glyph *gl, int x, int top, int c) {
    const int W = g_dash_w, H = g_dash_h;
    for (int y = 0; y < gl->h; y++) {
        int py = top + y; if (py < 0 || py >= H) continue;
        for (int i = 0; i < gl->w; i++) {
            int px = x + i; if (px < 0 || px >= W) continue;
            int cov = gl->bm[y * gl->w + i];
            if (!cov) continue;
            uint32_t d = g_dash_px[py * W + px];
            int da = d >> 24, dr = (d >> 16) & 255, dg = (d >> 8) & 255, db = d & 255;
            g_dash_px[py * W + px] = dash_px((dr * (255 - cov) + c * cov) / 255, (dg * (255 - cov) + c * cov) / 255,
                                             (db * (255 - cov) + c * cov) / 255, da + (255 - da) * cov / 255);
        }
    }
}

static void dash_draw_value(const char *s, int x_right, int base_y, int c) {
    int x = x_right - dash_str_w(s);
    char k[5];
    for (const char *p = s; *p; ) {
        p = dash_next_char(p, k);
        const dash_glyph *gl = dash_find(L_val, L_nval, k);
        if (!gl) continue;
        dash_blit_mask(gl, x, base_y - gl->base, c);
        x += gl->adv;
    }
}

static const char *dash_gear(int gm, int gc, char *buf) {
    char m = 0;
    switch (gm) {
    case 1: return "P";
    case 2: return "R";
    case 3: return "N";
    case 4: case 13: m = 'D'; break;
    case 5: case 11: m = 'S'; break;
    case 6: case 7: case 10: case 12: m = 'M'; break;
    case 8: m = 'E'; break;
    case 9: m = 'B'; break;
    default: return "-";
    }
    if (gc >= 1 && gc <= 10) snprintf(buf, 8, "%c%d", m, gc);
    else snprintf(buf, 8, "%c", m);
    return buf;
}

static const char *dash_cons_unit(int u) { return u == 0 ? "L/100km" : u == 1 ? "km/L" : u == 2 ? "L/h" : NULL; }

static void dash_fmt_g(char *o, float g, int signed_long, float gx) {
    if (g < 0.005f && g > -0.005f) { snprintf(o, 16, "0.00"); return; }
    if (signed_long) {
        if (gx > -0.03f && gx < 0.03f) snprintf(o, 16, "%.2f", g);
        else snprintf(o, 16, "%c%.2f", gx < 0 ? '-' : '+', g);
    } else snprintf(o, 16, "%+.2f", g);
}

static void dash_item_value(int it, const dash_vals_t *v, char *o, const char **unit) {
    char gb[24];
    *unit = g_items[it].unit;
    #define I(cond, ...) do { if (cond) snprintf(o, 32, "-"); else snprintf(o, 32, __VA_ARGS__); } while (0)
    switch (it) {
    case IT_POWER:   I(DASH_NAN(v->p), "%d", dash_round(v->p)); break;
    case IT_TORQUE:  I(v->tq == -999, "%d", v->tq); break;
    case IT_G:
        if (DASH_NAN(v->gx) || DASH_NAN(v->gy)) snprintf(o, 32, "-");
        else dash_fmt_g(o, nav_sqrtf(v->gx * v->gx + v->gy * v->gy), 1, v->gx);
        break;
    case IT_GLONG:   if (DASH_NAN(v->gx)) snprintf(o, 32, "-"); else dash_fmt_g(o, v->gx, 0, 0); break;
    case IT_GLAT:    if (DASH_NAN(v->gy)) snprintf(o, 32, "-"); else dash_fmt_g(o, g_dash_conf.lat_flip ? -v->gy : v->gy, 0, 0); break;
    case IT_RPM:     I(v->rpm == -999, "%d", v->rpm); break;
    case IT_SPEED:   I(DASH_NAN(v->spd), "%d", dash_round(v->spd)); break;
    case IT_PEDAL:   I(v->ped == -999, "%d", v->ped); break;
    case IT_BRAKE:   I(DASH_NAN(v->brk), "%.1f", v->brk); break;
    case IT_STEER:   I(v->str == -999, "%d", v->str); break;
    case IT_GEAR:    snprintf(o, 32, "%s", v->gm == -999 ? "-" : dash_gear(v->gm, v->gc, gb)); break;
    case IT_GEARBOX: I(v->gbt == -999 || v->gbt < -40, "%d", v->gbt); break;
    case IT_OIL:     I(v->oil == -999, "%d", v->oil); break;
    case IT_COOLANT: I(v->cool == -999, "%d", v->cool); break;
    case IT_OUTSIDE: I(v->out == -999, "%d", v->out); break;
    case IT_CONS:    I(DASH_NAN(v->cv) || v->cv < 0.0f || v->cv >= 1000.0f, "%.1f", v->cv); *unit = dash_cons_unit(v->cu); break;
    case IT_FUEL:
        if (v->tank == -999) snprintf(o, 32, "-");
        else {
            int pct = v->tank < 0 ? 0 : (v->tank > 100 ? 100 : v->tank);
            if (g_dash_conf.tank_l > 0) snprintf(o, 32, "%d", (pct * g_dash_conf.tank_l + 50) / 100);
            else { snprintf(o, 32, "%d", pct); *unit = "%"; }
        }
        break;
    case IT_RANGE:   I(v->rng == -999, "%d", v->rng); break;
    case IT_T100:
        if (!DASH_NAN(v->t1r)) snprintf(o, 32, "%.1f", v->t1r);
        else I(DASH_NAN(v->t1), "%.1f", v->t1);
        break;
    case IT_PMAX:    I(DASH_NAN(v->pmx), "%d", dash_round(v->pmx)); break;
    case IT_TQMAX:   I(v->tqx == -999, "%d", v->tqx); break;
    case IT_GMAX:    I(DASH_NAN(v->gmx), "%.2f", v->gmx); break;
    case IT_TRIPKM: {
        double t = v->odo - g_dash_conf.trip_base;
        I(v->odo != v->odo || g_dash_conf.trip_base <= 0 || t < 0 || t >= 100000, t < 10000 ? "%.1f" : "%.0f", t);
        break;
    }
    case IT_TIRES:
        if (DASH_NAN(v->tpfl) && DASH_NAN(v->tpfr) && DASH_NAN(v->tprl) && DASH_NAN(v->tprr)) snprintf(o, 32, "-");
        else {
            int warn = dash_tires_is_low(v, NULL);
            float f = (!DASH_NAN(v->tpfl) && !DASH_NAN(v->tpfr)) ? 0.5f * (v->tpfl + v->tpfr) : (!DASH_NAN(v->tpfl) ? v->tpfl : v->tpfr);
            float r = (!DASH_NAN(v->tprl) && !DASH_NAN(v->tprr)) ? 0.5f * (v->tprl + v->tprr) : (!DASH_NAN(v->tprl) ? v->tprl : v->tprr);
            if (DASH_NAN(f) || DASH_NAN(r)) snprintf(o, 32, "%.1f%s", DASH_NAN(f) ? r : f, warn ? "!" : "");
            else snprintf(o, 32, "%.1f·%.1f%s", f, r, warn ? "!" : "");
        }
        break;
    case IT_TPFL:    I(DASH_NAN(v->tpfl), "%.1f%s", v->tpfl, ((v->tpst & 1) || v->tpfl < 1.95f) ? "!" : ""); break;
    case IT_TPFR:    I(DASH_NAN(v->tpfr), "%.1f%s", v->tpfr, ((v->tpst & 2) || v->tpfr < 1.95f) ? "!" : ""); break;
    case IT_TPRL:    I(DASH_NAN(v->tprl), "%.1f%s", v->tprl, ((v->tpst & 4) || v->tprl < 1.95f) ? "!" : ""); break;
    case IT_TPRR:    I(DASH_NAN(v->tprr), "%.1f%s", v->tprr, ((v->tpst & 8) || v->tprr < 1.95f) ? "!" : ""); break;
    case IT_PITCH:     I(DASH_NAN(v->pitch), "%+.1f", v->pitch); break;
    case IT_ROLL:      I(DASH_NAN(v->roll), "%+.1f", v->roll); break;
    case IT_ALT:       I(v->alt == -999, "%d", v->alt); break;
    case IT_HEADING:
        if (DASH_NAN(v->hdg)) snprintf(o, 32, "-");
        else {
            int h = dash_round(v->hdg) % 360;
            if (h < 0) h += 360;
            snprintf(o, 32, "%d", h);
        }
        break;
    case IT_REALSPEED: I(DASH_NAN(v->rspd), "%d", dash_round(v->rspd)); break;
    case IT_YAW:       I(DASH_NAN(v->yaw), "%+.1f", v->yaw); break;
    case IT_CABIN:     I(DASH_NAN(v->cab), "%.1f", v->cab); break;
    case IT_WFL:       I(DASH_NAN(v->wfl), "%.1f", v->wfl); break;
    case IT_WFR:       I(DASH_NAN(v->wfr), "%.1f", v->wfr); break;
    case IT_WRL:       I(DASH_NAN(v->wrl), "%.1f", v->wrl); break;
    case IT_WRR:       I(DASH_NAN(v->wrr), "%.1f", v->wrr); break;
    case IT_COND:
        if (v->cf == -999) snprintf(o, 32, "-");
        else if (v->cf & ((1 << 6) | (1 << 7) | (1 << 8))) snprintf(o, 32, "HOT!");
        else if (v->cf & (1 << 3)) snprintf(o, 32, "ESP");
        else if (v->cf & (1 << 4)) snprintf(o, 32, "EDS");
        else if (v->cf & (1 << 5)) snprintf(o, 32, "HDC");
        else if (v->cf & (1 << 0)) snprintf(o, 32, "KD");
        else if (v->cf & (1 << 1)) snprintf(o, 32, "CST");
        else if (v->cf & (1 << 2)) snprintf(o, 32, "BRK");
        else snprintf(o, 32, "OK");
        break;
    default:
        if (it >= IT_S_AVG && it <= IT_L_TIME) {
            int m = (it - IT_S_AVG) / 4, k = (it - IT_S_AVG) % 4;
            if (k == 0) { I(DASH_NAN(v->avg[m]) || v->avg[m] < 0 || v->avg[m] > 999, "%.1f", v->avg[m]); *unit = dash_cons_unit(v->avgu[m]); }
            else if (k == 1) I(DASH_NAN(v->dist[m]) || v->dist[m] < 0, "%d", dash_round(v->dist[m]));
            else if (k == 2) I(DASH_NAN(v->bspd[m]) || v->bspd[m] < 0, "%d", dash_round(v->bspd[m]));
            else I(v->btime[m] == -999 || v->btime[m] < 0, "%d:%02d", v->btime[m] / 60, v->btime[m] % 60);
        } else snprintf(o, 32, "-");
    }
    #undef I
}

/* 优雅降级：
 *   1. 当本车网关不下发功率/扭矩（pok=0 / tqok=0）时，原地替补尚未显示的实用项，避免死 0 格子；
 *   2. 当无空悬/倾角传感器不可用（incok=0）时，自动将俯仰角/侧倾角原地替补为航向/海拔/转向角等越野实用项。 */
static void dash_resolve_rows(const dash_vals_t *v, int out_rows[DASH_MAX_ROWS]) {
    static const int FB_POW[] = {
        IT_REALSPEED, IT_PEDAL, IT_CABIN, IT_G, IT_RPM, IT_OIL, IT_COOLANT, IT_SPEED, IT_OUTSIDE, IT_FUEL
    };
    static const int FB_INC[] = {
        IT_HEADING, IT_ALT, IT_STEER, IT_YAW, IT_REALSPEED, IT_G, IT_OIL, IT_COOLANT
    };
    int used[IT_N];
    memset(used, 0, sizeof(used));
    for (int r = 0; r < g_nrows; r++) {
        out_rows[r] = g_rows[r];
        if (g_rows[r] >= 0 && g_rows[r] < IT_N) used[g_rows[r]] = 1;
    }
    for (int r = 0; r < g_nrows; r++) {
        int it = out_rows[r];
        int dead_pow = ((it == IT_POWER || it == IT_PMAX) && v->pok == 0) ||
                       ((it == IT_TORQUE || it == IT_TQMAX) && v->tqok == 0);
        int dead_inc = ((it == IT_PITCH || it == IT_ROLL) && v->incok == 0);
        if (!dead_pow && !dead_inc) continue;
        const int *fb = dead_inc ? FB_INC : FB_POW;
        size_t fb_n = dead_inc ? (sizeof(FB_INC) / sizeof(FB_INC[0])) : (sizeof(FB_POW) / sizeof(FB_POW[0]));
        for (size_t k = 0; k < fb_n; k++) {
            int cand = fb[k];
            if (!used[cand]) {
                out_rows[r] = cand;
                used[cand] = 1;
                break;
            }
        }
    }
}

/* Flat silhouette, front up. Each scan line is mirrored about the centre. */
typedef struct { int y, inner, outer; } dash_car_edge;
static void dash_car_panel(int cx, int top, int half_w, int height, const dash_car_edge *p, int n, unsigned rgb) {
    int r = rgb >> 16, g = (rgb >> 8) & 255, b = rgb & 255;
    float scale_x = half_w / 40.0f;
    for (int i = 1; i < n; i++) {
        dash_car_edge a = p[i - 1], z = p[i];
        int y0 = (a.y * height + 101) / 202, y1 = (z.y * height + 101) / 202;
        for (int y = y0; y < y1; y++) {
            float f = (y + 0.5f - y0) / (y1 - y0);
            float lo = (a.inner + f * (z.inner - a.inner)) * scale_x;
            float hi = (a.outer + f * (z.outer - a.outer)) * scale_x;
            for (int x = (int)lo; x < hi; x++) {
                float left = x < lo ? lo : x, right = x + 1 > hi ? hi : x + 1;
                int cov = (int)((right - left) * 255 + 0.5f);
                dash_blend_rgb(cx + x, top + y, r, g, b, cov);
                dash_blend_rgb(cx - 1 - x, top + y, r, g, b, cov);
            }
        }
    }
}

/* 86 x 202 px excluding mirrors at full size (65.6% of 308 px card height, 2.35 aspect ratio). */
static void dash_draw_suv(int cx, int top, int half_w, int height) {
    static const dash_car_edge body[] = {
        {0,0,10},{1,0,20},{3,0,27},{6,0,32},{10,0,36},{16,0,39},{27,0,40},
        {55,0,40},{81,0,39},{131,0,39},{152,0,40},{176,0,40},{187,0,39},
        {193,0,36},{197,0,32},{200,0,24},{202,0,10}
    };
    static const dash_car_edge inset[] = {
        {3,0,10},{4,0,19},{6,0,26},{9,0,31},{14,0,35},{25,0,37},
        {55,0,37},{81,0,36},{131,0,36},{152,0,37},{176,0,37},{186,0,36},
        {192,0,33},{196,0,27},{198,0,19},{199,0,10}
    };
    static const dash_car_edge front[] = {
        {44,0,4},{46,0,19},{49,0,29},{53,0,32},{76,0,25},{78,18,24},{79,23,23}
    };
    static const dash_car_edge rear[] = {
        {154,23,24},{156,0,25},{173,0,30},{176,0,28},{178,0,12},{179,0,0}
    };
    static const dash_car_edge side[] = {{66,33,33},{84,27,33},{111,27,33}};
    static const dash_car_edge quarter[] = {{116,27,33},{147,27,33},{165,33,33}};
    static const dash_car_edge mirror[] = {{70,37,37},{73,37,46},{76,37,49},{78,37,49},{80,48,49}};
    static const dash_car_edge headlamp[] = {{10,14,14},{13,16,28},{15,18,31},{22,33,33}};
#define PANEL(shape, color) dash_car_panel(cx, top, half_w, height, shape, sizeof(shape) / sizeof(shape[0]), color)
    PANEL(body, 0x566372);
    PANEL(inset, 0x151d26);
    PANEL(front, 0x3e4b59);
    PANEL(rear, 0x3e4b59);
    PANEL(side, 0x3e4b59);
    PANEL(quarter, 0x3e4b59);
    PANEL(mirror, 0x566372);
    PANEL(headlamp, 0x566372);
#undef PANEL
}

/* Only the full card stretches the digit masks vertically by 11/10 (46 px -> ~51 px). */
static void dash_tire_value(const char *s, int cx, int cy, unsigned rgb, int full) {
    int num = full ? 11 : 10, den = 10;
    int left = cx - dash_str_w(s) / 2;
    int baseline = cy + (L_base_off * num + den / 2) / den;
    for (; *s; s++) {
        char key[] = {*s, 0};  /* only digits, decimal point and '-' */
        const dash_glyph *gl = dash_find(L_val, L_nval, key);
        if (!gl) continue;
        int top = baseline - (gl->base * num + den / 2) / den;
        for (int y = 0; y * den < (gl->h - 1) * num; y++) {
            int src = y * den / num, frac = y * den % num;
            const unsigned char *row = gl->bm + src * gl->w;
            for (int x = 0; x < gl->w; x++) {
                int cov = row[x];
                if (frac) cov = (cov * (num - frac) + row[gl->w + x] * frac + num / 2) / num;
                if (cov) dash_blend_rgb(left + x, top + y, rgb >> 16, (rgb >> 8) & 255, rgb & 255, cov);
            }
        }
        left += gl->adv;
    }
}

/* Draw the 4-wheel tire diagram centred inside [band_top, band_top + band_h).
 * Whenever band_h >= 215 (both full card and 272..308 mixed card) and width allows,
 * keep the exact 86 x 202 body (>= 65% of 308 px), 120 px axle gap and 16 x 41 tires. */
static void dash_draw_tire_card(const dash_vals_t *v, int band_top, int band_h) {
    static const int BASE[4] = { 16, 14, 12, 10 };
    const int w = g_dash_w, cx = w / 2, cy = band_top + band_h / 2;
    const int saved_fidx = L_fidx, saved_base = L_base_off;
    int fidx = w >= 288 ? 0 : w >= 272 ? 1 : w >= 260 ? 2 : 3;
    int car_h = band_h >= 215 ? 202 : band_h - 13;
    if (car_h > 202) car_h = 202;
    if (car_h < 40) car_h = 40;
    int car_half, half_h, half_w, offset, axle_gap;
    for (;;) {
        dash_fonts(fidx);
        L_base_off = BASE[fidx];
        int dw = dash_str_w("8.8");
        if (car_h == 202) {
            car_half = 43; half_h = 20; half_w = 8; offset = 57; axle_gap = 120;
        } else {
            car_half = (car_h * 43 + 101) / 202;
            half_h = (car_h * 20 + 101) / 202; if (half_h < 5) half_h = 5;
            half_w = (car_h * 8 + 101) / 202;  if (half_w < 3) half_w = 3;
            offset = car_half + (car_h >= 160 ? 6 : 4) + half_w;
            axle_gap = (car_h * 120 + 101) / 202;
        }
        /* Reserve >= 4 px outer margin and >= 4 px gap between tire and digits. */
        if (cx - (offset + half_w) >= dw + 8) break;
        if (fidx < 3) { fidx++; continue; }
        /* Hand-narrowed extreme box: shrink car proportionally so digits never collide. */
        int max_edge = cx - dw - 8;
        if (max_edge < 20) max_edge = 20;
        int fit_h = ((max_edge - 4) * 202) / 59;
        if (fit_h < 40) fit_h = 40;
        if (fit_h < car_h) {
            car_h = fit_h;
            car_half = (car_h * 43 + 101) / 202;
            half_h = (car_h * 20 + 101) / 202; if (half_h < 5) half_h = 5;
            half_w = (car_h * 8 + 101) / 202;  if (half_w < 3) half_w = 3;
            offset = car_half + (car_h >= 160 ? 6 : 4) + half_w;
            axle_gap = (car_h * 120 + 101) / 202;
        }
        break;
    }
    const int stretch = (car_h == 202 && fidx <= 2);
    dash_draw_suv(cx, cy - car_h / 2, car_half, car_h);
    /* RDK warning bits and vehicle coordinates are FL, FR, RL, RR, even in
     * the right box. A missing reading must never suppress a warning. */
    const float pressure[] = {v->tpfl, v->tpfr, v->tprl, v->tprr};
    for (int i = 0; i < 4; i++) {
        float p = pressure[i];
        int valid = p >= 0.5f && p <= 5.5f;  /* ExtraDSI.toBar */
        int warn = (v->tpst >= 0 && (v->tpst & (1 << i))) || (valid && p < 1.95f);
        int side = (i & 1) ? 1 : -1;
        int y = cy + axle_gap / 2 - (i < 2 ? axle_gap : 0);
        int wheel = cx + side * offset;
        unsigned rgb = warn ? 0xff443f : valid ? 0x32db8a : 0x697888;
        for (int dy = -half_h; dy <= half_h; dy++) {
            int edge = half_h - abs(dy);
            int half = half_w - (edge == 0 ? (half_w + 1) / 3 : edge == 1 ? 1 : 0);
            dash_fill_rect(wheel - half, y + dy, half * 2, 1, rgb >> 16, (rgb >> 8) & 255, rgb & 255, 255);
        }
        if (warn) {
            int stroke = half_w >= 6 ? 4 : 2;
            dash_fill_rect(wheel - stroke / 2, y - 3 * half_h / 5, stroke, 4 * half_h / 5, 255, 255, 255, 255);
            dash_fill_rect(wheel - stroke / 2, y + 2 * half_h / 5, stroke, (half_h + 3) / 4, 255, 255, 255, 255);
        }
        char value[8] = "--";
        if (valid) snprintf(value, sizeof value, "%.1f", p);
        int x = cx + side * ((cx + offset + half_w) / 2);
        dash_tire_value(value, x, y, warn ? 0xff534d : valid ? 0xf8fafc : 0x93a2b4, stretch);
    }
    dash_fonts(saved_fidx);
    L_base_off = saved_base;
}

static void dash_render(const dash_vals_t *v) {
    const int C_LAB = 224, C_VAL = 255, C_UNIT = 190;
    int eff_rows[DASH_MAX_ROWS];
    dash_fill_bg();
    if (dash_tire_card()) {
        dash_draw_tire_card(v, 0, g_dash_h);
        return;
    }
    dash_resolve_rows(v, eff_rows);
    int has_map = dash_has_tiremap();
    int top = L_pad_y;
    if (!has_map) {
        int content_h = g_nrows * L_row_h;
        if (g_dash_h > content_h + L_pad_y * 2) top = (g_dash_h - content_h) / 2;
    }
    int map_h = has_map ? (g_dash_h - L_pad_y * 2 - (g_nrows > 1 ? L_row_h : 0)) : 0;
    if (has_map && map_h < 53) map_h = 53;
    for (int r = 0; r < g_nrows; r++) {
        int it = eff_rows[r];
        if (r) dash_fill_rect(L_lab_x, top - 1, g_dash_w - L_lab_x * 2, 1, 185, 205, 225, 34);
        if (it == IT_TIREMAP) {
            dash_draw_tire_card(v, top, map_h);
            top += map_h;
            continue;
        }
        char val[32]; const char *unit;
        dash_item_value(it, v, val, &unit);
        int has_bar = dash_item_has_bar(it) && (L_row_h >= 46);
        int bar_h = L_row_h >= 64 ? 9 : (L_row_h >= 52 ? 8 : (L_row_h >= 49 ? 7 : 6));
        int bar_pad = L_row_h >= 52 ? 6 : 5;
        int txt_h = has_bar ? (L_row_h - bar_h - bar_pad) : L_row_h;
        int base = top + txt_h / 2 + L_base_off;

        const dash_glyph *lg = dash_find(L_lab, L_nlab, g_items[it].label);
        if (lg && lg->base < 0) dash_blit_mask(lg, L_lab_x, top + (txt_h - lg->h) / 2, C_LAB);
        else if (lg) dash_blit_mask(lg, L_lab_x, base - 2 - lg->base, C_LAB);

        /* Right-align [value] [unit] flush to the card's right inner margin (matching OEM / sport reference card) */
        int right_edge = g_dash_w - L_lab_x;
        int val_r = right_edge;
        if (unit) {
            const dash_glyph *ug = dash_find(L_unit, L_nunit, unit);
            if (ug) {
                int ux = right_edge - ug->adv;
                dash_blit_mask(ug, ux, base - 1 - ug->base, C_UNIT);
                val_r = ux - L_unit_x;
            }
        }
        dash_draw_value(val, val_r, base, C_VAL);

        if (has_bar) {
            int bar_y = top + L_row_h - bar_h - (L_row_h >= 52 ? 4 : 3);
            dash_draw_row_bar(it, v, L_lab_x, bar_y, g_dash_w - L_lab_x * 2, bar_h);
        }
        top += L_row_h;
    }
}

/* Lay out each box independently so a 6-row box on one side never shrinks a 5-row box on the other side */
static void dash_layout_all(void) {
    int cur = g_box_cur;
    for (int i = 0; i < 2; i++) {
        dash_use(i);
        if (g_dash_conf.enabled && g_nrows > 0) dash_layout();
    }
    int h = 0, both = 1;
    for (int i = 0; i < 2; i++) {
        dash_use(i);
        if (g_dash_conf.enabled && g_nrows > 0) { if (g_dash_h > h) h = g_dash_h; }
        else both = 0;
    }
    if (both && h > 0) {
        for (int i = 0; i < 2; i++) {
            dash_use(i);
            g_dash_h = (g_dash_conf.max_h > 0 && h > g_dash_conf.max_h) ? g_dash_conf.max_h : h;
        }
    }
    dash_use(cur);
}

static void dash_render_all(const dash_vals_t *v) {
    int cur = g_box_cur;
    for (int i = 0; i < 2; i++) {
        dash_use(i);
        if (g_dash_conf.enabled && g_nrows > 0) dash_render(v);
    }
    dash_use(cur);
}

static dash_vals_t g_dash_tgt, g_dash_sm;
static int         g_dash_sm_inited;
static int         g_dash_animating;
static uint64_t    g_dash_sm_ms;

static int dash_step_f(float *cur, float tgt, float alpha, float eps) {
    if (DASH_NAN(tgt)) { *cur = tgt; return 0; }
    if (DASH_NAN(*cur)) { *cur = tgt; return 1; }
    float d = tgt - *cur;
    if (d > -eps && d < eps) { *cur = tgt; return 0; }
    *cur += d * alpha;
    return 1;
}

static int dash_step_i(int *cur, int tgt, float alpha, int eps) {
    if (tgt == -999) { *cur = tgt; return 0; }
    if (*cur == -999) { *cur = tgt; return 1; }
    int d = tgt - *cur;
    if (d >= -eps && d <= eps) { *cur = tgt; return 0; }
    int step = dash_round((double)d * (double)alpha);
    if (step == 0) step = d > 0 ? 1 : -1;
    *cur += step;
    return 1;
}

/* 防无符号 64 位时间倒流下溢的统一单调时钟与差值工具（彻底消除跨线程时间戳差导致的左框瞬时隐身） */
static uint64_t dash_mono_ms(uint64_t fallback_ms) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
    }
    return fallback_ms;
}

static inline uint64_t dash_elapsed_ms(uint64_t now_ms, uint64_t prev_ms) {
    return (now_ms >= prev_ms) ? (now_ms - prev_ms) : 0ULL;
}

#ifndef DASH_TEST_CORE_ONLY
/* 优先无锁 Seqlock 读取 /touareg_dash_shm，未挂载或未就绪时回退读 /tmp/dash.state */
static int dash_read_raw_line(uint64_t now_ms, char *out, size_t cap) {
    if (!g_dash_shm && (g_dash_shm_try_ms == 0ULL || dash_elapsed_ms(now_ms, g_dash_shm_try_ms) >= 2000ULL)) {
        g_dash_shm_try_ms = now_ms;
        int fd = shm_open(TOUAREG_STATE_SHM_NAME, O_RDONLY, 0);
        if (fd >= 0) {
            struct stat st;
            memset(&st, 0, sizeof(st));
            if (fstat(fd, &st) == 0 && st.st_size >= (off_t)sizeof(touareg_state_shm_t)) {
                void *p = mmap(NULL, sizeof(touareg_state_shm_t), PROT_READ, MAP_SHARED, fd, 0);
                if (p != MAP_FAILED) g_dash_shm = (const touareg_state_shm_t *)p;
            }
            close(fd);
        }
    }
    if (g_dash_shm && touareg_shm_read_dash(g_dash_shm, out, cap, NULL, NULL)) {
        return 1;
    }
    FILE *f = fopen(DASH_STATE, "r");
    if (!f) f = fopen(DASH_STATE ".new", "r");
    if (!f) return 0;
    int ok = (fgets(out, (int)cap, f) != NULL && strchr(out, '\n') != NULL);
    fclose(f);
    return ok;
}

/* 单次读盘/读 SHM 刷新 g_dash_latest（全程持 g_dash_latest_mx，支持解码线程与 GL 线程并发安全调用）。
 * 内部自取 CLOCK_MONOTONIC，每次解析到新遥测行时递增单调版本号 g_dash_latest_gen，彻底解耦刷新与消费。 */
static int dash_refresh_latest(uint64_t caller_ms) {
    int updated = 0;
    pthread_mutex_lock(&g_dash_latest_mx);
    uint64_t now_ms = dash_mono_ms(caller_ms);
    if (g_dash_latest_poll_ms == 0ULL || dash_elapsed_ms(now_ms, g_dash_latest_poll_ms) >= 16ULL) {
        g_dash_latest_poll_ms = now_ms;
        char l[2048];
        if (dash_read_raw_line(now_ms, l, sizeof(l))) {
            if (!g_dash_latest_valid || strcmp(l, g_dash_line) != 0) {
                dash_vals_t v;
                dash_parse(l, &v);
                if (v.n != g_dash_last_n) {
                    g_dash_last_n = v.n;
                    if (now_ms >= g_dash_last_new_ms) g_dash_last_new_ms = now_ms;
                }
                strncpy(g_dash_line, l, sizeof(g_dash_line) - 1);
                g_dash_line[sizeof(g_dash_line) - 1] = 0;
                g_dash_latest = v;
                g_dash_latest_valid = 1;
                g_dash_latest_gen++;
                updated = 1;
            }
        }
    }
    pthread_mutex_unlock(&g_dash_latest_mx);
    return updated;
}

/* 线程安全读取最新遥测快照与单调版本号/过期时间戳（供 dash_poll、read_acc_flag、v23_update_telemetry 共享） */
static int dash_get_latest_snapshot(uint64_t caller_ms, dash_vals_t *out,
                                    uint64_t *out_gen, uint64_t *out_last_new_ms, long *out_last_n) {
    (void)dash_refresh_latest(caller_ms);
    pthread_mutex_lock(&g_dash_latest_mx);
    int valid = g_dash_latest_valid;
    if (valid && out) *out = g_dash_latest;
    if (out_gen) *out_gen = g_dash_latest_gen;
    if (out_last_new_ms) *out_last_new_ms = g_dash_last_new_ms;
    if (out_last_n) *out_last_n = g_dash_last_n;
    pthread_mutex_unlock(&g_dash_latest_mx);
    return valid;
}

static int dash_poll(uint64_t caller_ms) {
    int want = 0, changed = 0, got_new = 0;
    uint64_t now_ms = dash_mono_ms(caller_ms);
    if (!g_box[0].conf.enabled && !g_box[1].conf.enabled && !g_dash_conf.enabled) {
        want = 0;
        g_dash_animating = 0;
    } else {
        dash_vals_t snap;
        uint64_t gen = 0, last_new_ms = 0;
        long last_n = -1;
        if (dash_get_latest_snapshot(now_ms, &snap, &gen, &last_new_ms, &last_n) && gen != g_dash_poll_gen) {
            g_dash_poll_gen = gen;
            g_dash_tgt = snap;
            if (!g_dash_sm_inited || !g_dash_conf.smooth) {
                g_dash_sm = snap;
                g_dash_sm_inited = 1;
            }
            got_new = 1;
        }
        now_ms = dash_mono_ms(now_ms);
        want = last_n >= 0 && dash_elapsed_ms(now_ms, last_new_ms) < (uint64_t)g_dash_conf.stale_ms;
        if (g_dash_tgt.alt != -999 && dash_elapsed_ms(now_ms, last_new_ms) >= 3000) {
            g_dash_tgt.alt = g_dash_sm.alt = -999;
            got_new = 1;
        }
        if (want && g_dash_sm_inited) {
            if (!g_dash_conf.smooth) {
                g_dash_animating = 0;
                if (got_new) { dash_render_all(&g_dash_tgt); changed = 1; }
            } else {
                float dt = (!g_dash_animating || !g_dash_sm_ms) ? 0.033f : (float)dash_elapsed_ms(now_ms, g_dash_sm_ms) * 0.001f;
                if (dt < 0.01f) dt = 0.01f;
                if (dt > 0.10f) dt = 0.10f;
                g_dash_sm_ms = now_ms;
                float alpha = 1.0f - expf(-14.0f * dt);
                /* Keep discrete/text values exact, smoothly interpolate dynamic bars & fast gauges */
                dash_vals_t prev = g_dash_sm;
                g_dash_sm = g_dash_tgt;
                g_dash_sm.rpm = prev.rpm; g_dash_sm.tq = prev.tq; g_dash_sm.ped = prev.ped; g_dash_sm.str = prev.str;
                g_dash_sm.p = prev.p; g_dash_sm.brk = prev.brk; g_dash_sm.gx = prev.gx; g_dash_sm.gy = prev.gy;
                g_dash_sm.rspd = prev.rspd; g_dash_sm.yaw = prev.yaw;
                int mv = 0;
                mv |= dash_step_i(&g_dash_sm.rpm, g_dash_tgt.rpm, alpha, 25);
                mv |= dash_step_i(&g_dash_sm.tq,  g_dash_tgt.tq,  alpha, 4);
                mv |= dash_step_i(&g_dash_sm.ped, g_dash_tgt.ped, alpha, 1);
                mv |= dash_step_i(&g_dash_sm.str, g_dash_tgt.str, alpha, 2);
                mv |= dash_step_f(&g_dash_sm.p,   g_dash_tgt.p,   alpha, 2.0f);
                mv |= dash_step_f(&g_dash_sm.brk, g_dash_tgt.brk, alpha, 0.4f);
                mv |= dash_step_f(&g_dash_sm.gx,  g_dash_tgt.gx,  alpha, 0.02f);
                mv |= dash_step_f(&g_dash_sm.gy,  g_dash_tgt.gy,  alpha, 0.02f);
                mv |= dash_step_f(&g_dash_sm.rspd, g_dash_tgt.rspd, alpha, 0.3f);
                mv |= dash_step_f(&g_dash_sm.yaw,  g_dash_tgt.yaw,  alpha, 0.2f);
                g_dash_animating = mv;
                if (got_new || mv) { dash_render_all(&g_dash_sm); changed = 1; }
            }
        }
    }
    if (want != g_dash_have) { g_dash_have = want; changed = 1; }
    return changed;
}
#endif /* !DASH_TEST_CORE_ONLY */
