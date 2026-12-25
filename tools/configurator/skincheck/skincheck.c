// SPDX-License-Identifier: CC-BY-NC-SA-4.0
// 皮肤体检：把车机同一份沙盒（src/cl_render/v23_sandbox.h + quickjs）编译成 WASM，
// 由「改装设置」在保存前用模拟行车数据真正跑一遍皮肤。车机源码只引用、不修改。
//
// 结果写进 g_out：第一行 "OK" 或错误码，其后是 key=value 行，由 skincheck.go 翻译成大白话。
#include <math.h>
#include <stdarg.h>
#include "quickjs/quickjs.h"

// 车机对 undefined / NaN 坐标会静默改用默认值，车上只看到“画错位置”。这里在转换处截住。
static void note_bad_number(JSContext *ctx);
static int check_to_float64(JSContext *ctx, double *out, JSValueConst v) {
    int rc = JS_ToFloat64(ctx, out, v);
    if (rc == 0 && !isfinite(*out)) note_bad_number(ctx);
    return rc;
}
static const char *check_to_cstring(JSContext *ctx, JSValueConst v) { return JS_ToCString(ctx, v); }
#define JS_ToFloat64(c, p, v) check_to_float64((c), (p), (v))
#include "v23_sandbox.h"
#undef JS_ToFloat64

#define FRAMES_PER_SCENE 90
#define N_SCENES 9
#define HOLD_FRAMES 15          /* 遮挡 / 空白持续约 0.5 秒才算，放过滑入动画 */
#define MAX_LOOPS 32            /* 每圈 27 秒，约 15 分钟行程 */
#define MIN_FONT 24.0f
#define V23_COND_ALL_MASK 0x1ff /* bits 0..8: kickdown..gearboxWarn (v23_sandbox.h) */

static char g_out[4096];
static size_t g_out_pos;
static void out_printf(const char *fmt, ...) {
    if (g_out_pos >= sizeof(g_out) - 1) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(g_out + g_out_pos, sizeof(g_out) - g_out_pos, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n >= sizeof(g_out) - g_out_pos) {
        g_out_pos = sizeof(g_out) - 1;
    } else {
        g_out_pos += (size_t)n;
    }
}
static char g_code[24], g_detail[512], g_where[256];
static JSContext *g_ctx;
static int g_visible, g_hidden, g_hidden_streak, g_blank_streak;
static char g_hidden_what[256], g_hidden_where[256];
static const v23_bus_t *g_bus;
static int g_has_shader;

static int failed(void) { return g_code[0] != 0; }

/* 不影响运行的问题只记警告，继续往下跑，免得盖住后面的真错误 */
#define MAX_WARN 5
static struct { char code[24], line[32], detail[300], theme[96]; int scene; } g_warn[MAX_WARN];
static int g_nwarn, g_scene = -1;
static char g_theme_name[96];
static void warn_at(const char *code, const char *detail, const char *line) {
    for (int i = 0; i < g_nwarn; i++)
        if (!strcmp(g_warn[i].code, code) && !strcmp(g_warn[i].line, line)) return;
    if (g_nwarn >= MAX_WARN) return;
    snprintf(g_warn[g_nwarn].code, sizeof(g_warn[0].code), "%s", code);
    snprintf(g_warn[g_nwarn].line, sizeof(g_warn[0].line), "%s", line);
    snprintf(g_warn[g_nwarn].detail, sizeof(g_warn[0].detail), "%s", detail);
    snprintf(g_warn[g_nwarn].theme, sizeof(g_warn[0].theme), "%s", g_theme_name);
    g_warn[g_nwarn++].scene = g_scene;
}

/* 借 QuickJS 的调用栈取当前皮肤代码行号 */
static void js_where(char *out, size_t cap) {
    out[0] = 0;
    if (!g_ctx) return;
    JSValue glob = JS_GetGlobalObject(g_ctx);
    JSValue ctor = JS_GetPropertyStr(g_ctx, glob, "Error");
    JSValue err = JS_CallConstructor(g_ctx, ctor, 0, NULL);
    JSValue st = JS_GetPropertyStr(g_ctx, err, "stack");
    const char *s = check_to_cstring(g_ctx, st);
    if (s) {
        const char *p = strstr(s, "my_theme.js:");
        if (p) snprintf(out, cap, "%d", atoi(p + 12));
        JS_FreeCString(g_ctx, s);
    }
    JS_FreeValue(g_ctx, st); JS_FreeValue(g_ctx, err);
    JS_FreeValue(g_ctx, ctor); JS_FreeValue(g_ctx, glob);
}

static void fail_at(const char *code, const char *detail, const char *where) {
    if (failed()) return;
    snprintf(g_code, sizeof(g_code), "%s", code);
    snprintf(g_detail, sizeof(g_detail), "%s", detail ? detail : "");
    snprintf(g_where, sizeof(g_where), "%s", where ? where : "");
}
static void fail_here(const char *code, const char *detail) {
    if (failed()) return;
    char w[32];
    js_where(w, sizeof(w));
    fail_at(code, detail, w);
}
static void warn_here(const char *code, const char *detail) {
    char w[32];
    if (g_nwarn >= MAX_WARN) return;
    js_where(w, sizeof(w));
    warn_at(code, detail, w);
}
static void note_bad_number(JSContext *ctx) { (void)ctx; warn_here("BAD_NUMBER", ""); }

/* ---- 原车遮挡区，与 docs/reference/CLUSTER_LAYOUT_SPEC.md 一致 ---- */
static int covered(float x, float y) {
    if (x < 0 || x > 1920 || y < 154 || y > 639) return 1;               /* 画布外、顶部黑栏与导航栏 */
    if (y >= 518) {
        float t = (y - 518) / 121.0f;
        if (x <= 314 + 154 * t) return 1;                                /* 左下挡位 */
        if (x >= 1612 - 154 * t) return 1;                               /* 右下车速 */
    }
    if (y >= 580) {
        float t = (y - 580) / 59.0f;
        if (x >= 890 - 95 * t && x <= 1035 + 95 * t) return 1;           /* 底部常驻小路 */
    }
    if (g_bus && g_bus->sys_acc && x >= 760 && x <= 1160 && y >= 495) return 1;
    return 0;
}
static float cover_frac(float x, float y, float w, float h) {
    int hit = 0;
    for (int i = 0; i < 10; i++)
        for (int j = 0; j < 6; j++)
            hit += covered(x + w * (i + 0.5f) / 10.0f, y + h * (j + 0.5f) / 6.0f);
    return (float)hit / 60.0f;
}
static void content(const char *what, float x, float y, float w, float h, int must_show) {
    if (w < 0) { x += w; w = -w; }
    if (h < 0) { y += h; h = -h; }
    float f = cover_frac(x, y, w, h);
    if (f < 0.98f) g_visible++;
    if (must_show && f >= 0.5f && !g_hidden) {
        g_hidden = 1;
        if (g_hidden_streak == 0) {
            snprintf(g_hidden_what, sizeof(g_hidden_what), "%s（x=%d y=%d）", what, (int)x, (int)y);
            js_where(g_hidden_where, sizeof(g_hidden_where));
        }
    }
}

/* ---- 文字检查 ---- */
static int readable(const char *s) {   /* 含字母、数字或汉字才算文字；●▲· 等符号不受字号限制 */
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (isalnum(*p)) return 1;
        if (*p >= 0xE3 && *p <= 0xE9) return 1;
    }
    return 0;
}
static int has_word(const char *s, const char *w) {
    size_t n = strlen(w);
    for (const char *p = s; (p = strstr(p, w)) != NULL; p += n) {
        int l = (p > s) && isalpha((unsigned char)p[-1]);
        int r = isalpha((unsigned char)p[n]);
        if (!l && !r) return 1;
    }
    return 0;
}
static int is_ascii_unit_tail(const char *p) {
    static const char *const UNITS[] = {
        "km/h", "km", "rpm", "kW", "Nm", "bar", "L/100km", "L", "ms", "min", "m", "s", "g", "G", "C", "F"
    };
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) return 1;
    if ((unsigned char)*p >= 0x80 || *p == '%' || *p == '/') return 1;
    for (size_t i = 0; i < sizeof(UNITS) / sizeof(UNITS[0]); i++) {
        size_t ul = strlen(UNITS[i]);
        if (strncmp(p, UNITS[i], ul) == 0 && !isalnum((unsigned char)p[ul])) {
            const char *q = p + ul;
            while (*q == ' ' || *q == '\t') q++;
            if (!*q) return 1;
        }
    }
    return 0;
}
/* 避免误拦品牌/标签文案里的 "Infinity"（如 "Infinity Audio"），仅拦截独立/带符号/带遥测单位的字面值 */
static int is_bad_literal(const char *s, const char *w, int allow_sign) {
    const char *p = s;
    while (*p == ' ' || *p == '\t') p++;
    if (allow_sign && (*p == '-' || *p == '+')) p++;
    size_t n = strlen(w);
    if (strncmp(p, w, n) == 0 && !isalpha((unsigned char)p[n]) && is_ascii_unit_tail(p + n))
        return 1;
    if (allow_sign) {
        for (const char *q = s; (q = strstr(q, w)) != NULL; q += n) {
            if (q > s && q[-1] == '-' && !isalpha((unsigned char)q[n])) return 1;
        }
    }
    return 0;
}
static float text_width(const char *s, float size) {
    float w = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if ((*p & 0xC0) == 0x80) continue;
        w += (*p >= 0xE3) ? 1.0f : (*p == ' ' || *p == '.' || *p == ':') ? 0.3f : 0.56f;
    }
    return w * size;
}
static void check_text(const char *s, float x, float y, float size, float maxw, int align, int base, float alpha) {
    if (!s[0] || alpha < 0.05f) return;
    if (has_word(s, "undefined") || has_word(s, "NaN") || is_bad_literal(s, "null", 0) ||
        is_bad_literal(s, "Infinity", 1) || strstr(s, "[object ")) {
        fail_here("BAD_TEXT", s);
        return;
    }
    int words = readable(s);
    if (words && size < MIN_FONT) {
        char d[300];
        snprintf(d, sizeof(d), "%.4g|%.200s", (double)size, s);
        warn_here("SMALL_TEXT", d);
    }
    float w = text_width(s, size);
    if (maxw > 0 && w > maxw) w = maxw;
    if (align == 1) x -= w * 0.5f; else if (align == 2) x -= w;
    float top = (base == 1) ? y - 0.4f * size : (base == 2) ? y + 0.05f * size : y - 0.75f * size;
    char d[220];
    snprintf(d, sizeof(d), "文字「%.120s」", s);
    content(d, x, top, w, size * 0.8f, words);
}

/* ---- 绘制回调 ---- */
#define PAINT(c) ((c).valid && (c).a > 0.03f)
static void o_clear(void *u, float r, float g, float b, float a) { (void)u;(void)r;(void)g;(void)b;(void)a; }
static void o_map(void *u, float x, float y, float w, float h, const v23_map_opts_t *o) { (void)u; if (g_bus->sys_map_live && o->alpha > 0.03f) content("地图", x, y, w, h, 0); }
static void o_shader(void *u, const v23_shader_opts_t *o) { (void)u;(void)o; if (g_has_shader) g_visible++; }
static void o_rect(void *u, float x, float y, float w, float h, const v23_rect_opts_t *o) {
    (void)u;
    if (!PAINT(o->fill) && !PAINT(o->fill2) && !PAINT(o->stroke)) return;
    if (fabsf(w) * fabsf(h) >= 0.6f * 1920 * 639) return;                /* 铺满的底板不算内容 */
    content("矩形", x, y, w, h, 0);
}
static void o_circle(void *u, float cx, float cy, float r, const v23_circle_opts_t *o) { (void)u; if (PAINT(o->fill) || PAINT(o->stroke)) content("圆", cx - r, cy - r, 2 * r, 2 * r, 0); }
static void o_line(void *u, float x1, float y1, float x2, float y2, const v23_line_opts_t *o) { (void)u; if (PAINT(o->color)) content("线", x1, y1, x2 - x1, y2 - y1, 0); }
static void o_poly(void *u, const float *p, int n, const v23_circle_opts_t *o) {
    (void)u;
    if (!PAINT(o->fill) && !PAINT(o->stroke)) return;
    float a = p[0], b = p[1], c = a, d = b;
    for (int i = 1; i < n; i++) { a = fminf(a, p[2*i]); c = fmaxf(c, p[2*i]); b = fminf(b, p[2*i+1]); d = fmaxf(d, p[2*i+1]); }
    content("多边形", a, b, c - a, d - b, 0);
}
static void o_arc(void *u, float cx, float cy, float r, float s, float e, const v23_arc_opts_t *o) { (void)u;(void)s;(void)e; if (PAINT(o->color)) content("圆弧", cx - r, cy - r, 2 * r, 2 * r, 0); }
static void o_ticks(void *u, float cx, float cy, float ri, float r, float s, float e, int n, const v23_ticks_opts_t *o) { (void)u;(void)ri;(void)s;(void)e;(void)n;(void)o; content("刻度", cx - r, cy - r, 2 * r, 2 * r, 0); }
static void o_needle(void *u, float cx, float cy, float l, float t, float d, const v23_needle_opts_t *o) { (void)u;(void)t;(void)d;(void)o; content("指针", cx - l, cy - l, 2 * l, 2 * l, 0); }
static void o_seg(void *u, float x, float y, float w, float h, float f, const v23_segbar_opts_t *o) { (void)u;(void)f;(void)o; content("进度条", x, y, w, h, 1); }
static void o_bi(void *u, float x, float y, float w, float h, float f, const v23_bibar_opts_t *o) { (void)u;(void)f;(void)o; content("进度条", x, y, w, h, 1); }
static void o_range(void *u, float x, float y, float w, float h, float f, const v23_rangebar_opts_t *o) { (void)u;(void)f;(void)o; content("进度条", x, y, w, h, 1); }
static void o_text(void *u, const char *s, float x, float y, const v23_text_opts_t *o) { (void)u; check_text(s, x, y, o->size, o->max_width, o->align, o->baseline, o->color.a); }
static void o_dash(void *u, float x, float y, float w, int side) { (void)u;(void)side; content("信息框", x, y, w, 308, 1); }
static void o_nav(void *u, float x, float y, float w, float h, int a) { (void)u;(void)a; content("导航卡", x, y, w, h, 1); }
static void o_arrow(void *u, float x, float y, float sz, const char *t, v23_rgba_t c) { (void)u;(void)t;(void)c; content("转向箭头", x - sz / 2, y - sz / 2, sz, sz, 1); }
static void o_blur(void *u, const v23_cover_blur_opts_t *o) { (void)u;(void)o; }
static void o_cover(void *u, float x, float y, float w, float h, const v23_cover_opts_t *o) { (void)u; if (g_bus && g_bus->media_has_cover && o->alpha > 0.03f) content("专辑封面", x, y, w, h, w < 1200); }
static void o_media(void *u, int slot, const char *s, float x, float y, const v23_media_text_opts_t *o) { (void)u;(void)slot; check_text(s, x, y, o->size, o->max_width, o->align, o->baseline, o->color.a); }

static const v23_draw_ops_t OPS = {
    NULL, o_clear, o_map, o_shader, o_rect, o_circle, o_line, o_poly, o_arc, o_ticks, o_needle,
    o_seg, o_bi, o_range, o_text, o_dash, o_nav, o_arrow, o_blur, o_cover, o_media
};

/* ---- 模拟行车：依次经历车主真会遇到的状态，途中连续切换，暴露“跑到一半才报错” ---- */
static const char *const SCENES[N_SCENES] = {
    "刚通电、数据还没来", "连着 CarPlay 正常行驶", "开着 ACC 夜间听歌", "断开 CarPlay 地图但在放歌",
    "停车 P 挡、什么都没连", "本车没有功率和倾角数据", "全油门高速", "倒车和掉头", "急刹车和胎压偏低"
};
static void fill_bus(v23_bus_t *b, int scene, int frame, double t) {
    static const char *const TURNS[7] = { "right", "left", "slight_left", "slight_right", "uturn", "roundabout", "straight" };
    double k = (double)frame / FRAMES_PER_SCENE, s = sin(k * 6.283);
    memset(b, 0, sizeof(*b));
    b->sys_time = t; b->sys_dt = 1.0 / 30; b->sys_fps = 30; b->sys_map_fps = 20;
    b->conf_show = b->conf_r_show = b->conf_bars = 1; b->conf_alpha = 200; b->conf_nav_box = 1; b->conf_tank_l = 90;
    strcpy(b->conf_nav_side, "right"); strcpy(b->conf_accent, "#22d3ee");
    strcpy(b->gear, "-"); strcpy(b->tires, "--·--");
    strcpy(b->triptime, "--"); strcpy(b->refueltime, "--"); strcpy(b->totaltime, "--");
    strcpy(b->nav_eta, "--:--"); strcpy(b->nav_turn_type, "straight");
    b->sys_map_live = 1;
    if (scene == 0) return;

    b->speed = 62 + 20 * s; b->rpm = 1900 + 700 * s; b->rpm_peak = 2700;
    b->power = 48 + 30 * s; b->torque = 210 + 90 * s; b->pedal = 28 + 20 * s; b->steer = 40 * s; b->yaw = 4 * s;
    b->glong = 0.12 * s; b->glat = -0.2 * s; b->g = 0.23 * s;
    b->oil = 96; b->gearbox = 84; b->coolant = 90; b->outside = 21.5; b->cabin = 23; b->cons = 9.6; b->fuel = 58; b->range = 520;
    b->pitch = 3 * s; b->roll = -2 * s; b->alt = 88; b->heading = fmod(350 + 30 * k, 360);
    b->tpfl = b->tpfr = 2.4; b->tprl = b->tprr = 2.3; strcpy(b->tires, "2.4·2.3");
    b->t100 = 5.95; b->pmax = 248; b->tqmax = 450; b->gmax = 0.64;
    b->trip = 9.1; b->tripdist = 42.6; b->tripspeed = 51; b->refuel = 9.8; b->refueldist = 311; b->refuelspeed = 47;
    b->total = 10.2; b->totaldist = 8123; b->totalspeed = 44; b->tripkm = 1520;
    strcpy(b->triptime, "0:48"); strcpy(b->refueltime, "6:32"); strcpy(b->totaltime, "99:10");
    strcpy(b->gear, "D4"); b->gear_num = 4;
    b->ready_power = b->ready_torque = b->ready_oil = b->ready_gearbox = b->ready_tires = b->ready_alt = 1;
    b->ready_t100 = b->ready_cabin = b->ready_wheels = b->ready_heading = b->ready_incline = 1;
    b->nav_live = 1; b->nav_dist_m = (int)(900 * (1 - k)); b->nav_rem_min = 24; b->nav_rem_dist_km = 12.4;
    strcpy(b->nav_eta, "14:25"); strcpy(b->nav_road, "滨江大道"); strcpy(b->nav_next_road, "中山路"); strcpy(b->nav_action, "前方右转");
    strcpy(b->nav_turn_type, TURNS[(frame / 13) % 7]);

    int music = 0;
    switch (scene) {
    case 2: b->sys_acc = 1; b->sys_night = 1; music = 1; b->media_has_cover = 1; break;
    case 3: b->sys_map_live = 0; b->nav_live = 0; music = 1; b->media_has_cover = frame > FRAMES_PER_SCENE / 2; break;
    case 4: b->sys_map_live = 0; b->nav_live = 0; b->speed = 0; b->rpm = 0; b->power = b->torque = b->pedal = b->cons = 0;
            strcpy(b->gear, "P"); b->gear_num = 0; break;
    case 5: b->ready_power = b->ready_torque = b->ready_incline = b->ready_t100 = 0; b->power = b->torque = b->pitch = b->roll = b->t100 = 0;
            b->conf_show = b->conf_r_show = 0; strcpy(b->conf_nav_side, "left"); b->conf_tank_l = 0; music = 2; break;
    case 6: b->speed = 130 + 110 * k; b->rpm = 3000 + 3800 * k; b->rpm_peak = 6800; b->power = 265; b->torque = 450; b->pedal = 100;
            b->glong = 0.7; b->g = 0.7; b->t100_running = 1; b->t100 = 6 * k; b->cond_flags = V23_COND_ALL_MASK; b->oil = 128; b->coolant = 112; b->gearbox = 124;
            strcpy(b->gear, "S5"); b->gear_num = 5; break;
    case 7: b->speed = 6; b->rpm = 900; strcpy(b->gear, "R"); b->gear_num = 0; b->steer = -420 * s; b->nav_live = 0; b->conf_nav_box = 2; break;
    case 8: b->speed = 90 * (1 - k); b->brake = 80 * k; b->glong = -0.9; b->g = -0.9; b->pedal = 0; b->power = -20;
            b->tpfl = 1.6; strcpy(b->tires, "2.0!·2.3"); b->fuel = 3; b->range = 28; break;
    }
    b->speed_raw = b->speed; b->real_speed = b->real_speed_raw = b->speed * 0.97; b->rpm_raw = b->rpm;
    b->wfl = b->wfr = b->wrl = b->wrr = b->real_speed;
    if (music) {
        b->media_active = 1; b->media_playing = (frame / 40) % 3 != 2;
        b->media_cover_seq = 1 + scene * 2 + frame / 45;
        b->media_dur_ms = music == 2 ? 0 : 214000; b->media_pos_ms = 30000 + frame * 33.3;
        strcpy(b->media_source, music == 2 ? "carlife" : "carplay"); strcpy(b->media_app, "音乐");
        strcpy(b->media_title, music == 2 ? "很长很长的歌名用来检查排版会不会超出边界 (Live at Shanghai 2026)" : (frame / 30) % 2 ? "第二句歌词" : "第一句歌词");
        if (music == 1) { strcpy(b->media_artist, "歌名 · 歌手"); strcpy(b->media_album, "专辑"); }
    }
}

static int64_t mem_used(v23_sandbox_t *sb) {
    JSMemoryUsage mu;
    JS_RunGC(sb->rt);
    JS_ComputeMemoryUsage(sb->rt, &mu);
    return mu.malloc_size;
}

static void js_failure(v23_sandbox_t *sb, int loading) {
    if (sb->guard.timed_out) { fail_at("TIMEOUT", loading ? "load" : "frame", ""); return; }
    const char *e = sb->last_err;
    if (strcmp(e, "null") == 0 || strstr(e, "out of memory")) { fail_at("MEMORY", "", ""); return; }
    if (strstr(e, "stack overflow")) { fail_at("RECURSION", "", ""); return; }
    char where[16] = "";
    const char *p = strstr(e, "my_theme.js:");
    if (p) snprintf(where, sizeof(where), "%d", atoi(p + 12));
    char d[512];
    snprintf(d, sizeof(d), "%s", e);
    char *cut = strstr(d, " [ ");
    if (cut) *cut = 0;
    fail_at(loading ? "LOAD" : "RUNTIME", d, where);
}

/* 跑一整圈场景；返回最后停在哪个场景 */
static int run_loop(v23_sandbox_t *sb, double *t) {
    v23_bus_t bus;
    int streak = 0, scene = 0;
    int visible_scenes = 0, first_blank_scene = -1;
    for (scene = 0; scene < N_SCENES; scene++) {
        int scene_blank = 0;
        g_blank_streak = g_hidden_streak = 0;
        g_scene = scene;
        for (int f = 0; f < FRAMES_PER_SCENE; f++) {
            fill_bus(&bus, scene, f, *t);
            *t += 1.0 / 30;
            g_bus = &bus; g_visible = 0; g_hidden = 0;
            int rc = v23_sandbox_render_frame(sb, &bus, NULL, NULL);
            if (failed()) return scene;
            if (rc != 0) {
                if (sb->guard.timed_out && ++streak < 3) continue;       /* 与车机一致：连续 3 帧才算 */
                js_failure(sb, 0);
                return scene;
            }
            streak = 0;
            g_hidden_streak = g_hidden ? g_hidden_streak + 1 : 0;
            g_blank_streak = g_visible ? 0 : g_blank_streak + 1;
            if (g_hidden_streak >= HOLD_FRAMES) warn_at("HIDDEN", g_hidden_what, g_hidden_where);
            if (g_blank_streak >= HOLD_FRAMES) scene_blank = 1;
        }
        if (!scene_blank) visible_scenes++;
        else if (first_blank_scene < 0) first_blank_scene = scene;
    }
    /* 全场景都画不出可见内容才硬拦；仅在无地图/无音乐等部分场景空白时降级为软警告，不误拦 CarPlay 专属或纯音乐皮肤 */
    if (visible_scenes == 0) {
        fail_at("BLANK", "", "");
        return first_blank_scene >= 0 ? first_blank_scene : 0;
    }
    if (first_blank_scene >= 0) {
        g_scene = first_blank_scene;
        warn_at("BLANK", "partial", "");
    }
    return 0;
}

__attribute__((export_name("skin_alloc"))) void *skin_alloc(uint32_t n) { return malloc(n ? n : 1); }

__attribute__((export_name("skin_check"))) const char *skin_check(const char *code, uint32_t len) {
    static v23_sandbox_t sb;
    int scene = -1, theme = -1, count = 0;
    double t = 0;
    g_code[0] = g_detail[0] = g_where[0] = 0;
    g_nwarn = 0; g_scene = -1;
    if (v23_sandbox_init(&sb, &OPS) != 0) { fail_at("INTERNAL", "init", ""); goto done; }
    if (v23_sandbox_load_code(&sb, "my_theme.js", code, len) != 0) { js_failure(&sb, 1); goto done; }
    g_ctx = sb.ctx;
    count = sb.entry_count;
    for (theme = 0; theme < count; theme++) {
        snprintf(g_theme_name, sizeof(g_theme_name), "%s", sb.metas[theme].name);
        JSValue ent = JS_GetPropertyUint32(sb.ctx, sb.entries, (uint32_t)theme);
        JSValue sh = JS_GetPropertyStr(sb.ctx, ent, "shader");
        size_t sl = 0;
        const char *ss = JS_ToCStringLen(sb.ctx, &sl, sh);
        if (ss) JS_FreeCString(sb.ctx, ss);
        JS_FreeValue(sb.ctx, sh); JS_FreeValue(sb.ctx, ent);
        if (sl > V23_MAX_SHADER_BYTES) { g_scene = -1; warn_at("SHADER_BIG", "", ""); }
        g_has_shader = sb.metas[theme].has_shader;
        sb.active_idx = theme;
        /* 内存只涨不降：短程看不出，长途会撞上 4 MB 上限。数组是成倍扩容的，所以每次把里程翻倍再比，
           任何一次不再上涨就放过（有长度上限的历史曲线属于正常）。 */
        int64_t before = 0, after = 0;
        int loops = 0, target = 1;
        for (; target <= MAX_LOOPS; target *= 2) {
            for (; loops < target; loops++) {
                scene = run_loop(&sb, &t);
                if (failed()) goto done;
            }
            before = after;
            after = mem_used(&sb);
            if (target > 1 && after - before < 2048) break;
        }
        if (target > MAX_LOOPS) {
            double per_loop = (double)(after - before) / (loops / 2);
            double mins = (loops + (double)(V23_JS_MEM_LIMIT_BYTES - after) / per_loop) * (N_SCENES * FRAMES_PER_SCENE / 30.0 / 60.0);
            if (mins > 480) continue;                                    /* 连开 8 小时以上才到上限，不管 */
            char d[64];
            snprintf(d, sizeof(d), "%d", (int)(mins + 0.5));
            scene = -1;
            fail_at("LEAK", d, "");
            goto done;
        }
    }
done:
    {
        g_out_pos = 0;
        g_out[0] = 0;
        out_printf("%s\ncount=%d\n", failed() ? g_code : "OK", count);
        if (failed()) {
            for (char *p = g_detail; *p; p++) if (*p == '\n' || *p == '\r') *p = ' ';
            out_printf("detail=%s\nline=%s\n", g_detail, g_where);
            if (theme >= 0 && theme < count) out_printf("theme=%s\n", sb.metas[theme].name);
            if (scene >= 0) out_printf("scene=%s\n", SCENES[scene]);
        } else for (int i = 0; i < g_nwarn; i++) {
            for (char *p = g_warn[i].detail; *p; p++) if (*p == '\n' || *p == '\r' || *p == '\t') *p = ' ';
            for (char *p = g_warn[i].theme; *p; p++) if (*p == '\n' || *p == '\r' || *p == '\t') *p = ' ';
            out_printf("warn=%s\t%s\t%s\t%s\t%s\n", g_warn[i].code, g_warn[i].line,
                       g_warn[i].theme, g_warn[i].scene >= 0 ? SCENES[g_warn[i].scene] : "", g_warn[i].detail);
        }
    }
    return g_out;   /* 每次体检用全新的 WASM 实例，无需逐项释放 */
}
