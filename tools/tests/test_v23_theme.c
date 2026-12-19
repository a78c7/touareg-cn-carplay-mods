/*
 * test_v23_theme.c — Host C unit tests for v23 QuickJS 30fps theme sandbox (ASan + UBSan).
 *
 * Tests:
 *   1. All 17 ctx.* draw op bindings + CSS color parsing (#rgb/#rrggbb/#rrggbbaa/rgba())
 *   2. Built-in V23_DEFAULT_CLASSIC_JS (CarPlay live + idle mode)
 *   3. Multi-skin THEMES[] single-file parsing & switching + 72KB payload + 140KB oversize reject
 *   4. Cold-start NaN/-999 sanitization + bus.ready.* flags (.toFixed() never throws)
 *   5. 6 safety fuses: syntax error, ReferenceError, 80ms infinite loop kill,
 *      4MB memory bomb OOM kill, 256KB stack overflow kill, blocked eval()/Function()
 *   6. Same-frame zero-black-screen fallback recovery
 *   7. CarPlay RGBX luminance auto day/night hysteresis
 *   8. VW OEM gear decoding (incl. Eco E / Hybrid B / unready "-"), iAP2 maneuver mapping & arrow ops,
 *      fuel litres conversion, 13 board-computer fields, ETA/remMin rounding, per-wheel tire summary
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "v23_sandbox.h"

typedef struct {
    int clear_n, map_n, shader_n, rect_n, circle_n, line_n, poly_n, arc_n;
    int ticks_n, needle_n, seg_n, bi_n, range_n, text_n, dash_n, nav_n, arrow_n;
    int cover_blur_n, cover_n, media_text_n;
    int dash_left_n, dash_right_n, nav_left_n, nav_right_n;
    int sleep_ms_on_clear;
    float last_r, last_g, last_b, last_a;
    float last_blur_darken, last_blur_vignette, last_cover_alpha;
    float min_font_size;
    float min_arc_top, max_arc_bot;
    int   has_arc_bounds;
    float cover_rots[16];
    int   cover_rot_n;
    char last_text[128];
    char last_arrow[32];
    char last_media_text[2][128];
} mock_rec_t;

static void m_clear(void *u, float r, float g, float b, float a) {
    mock_rec_t *m = (mock_rec_t *)u;
    m->clear_n++; m->last_r = r; m->last_g = g; m->last_b = b; m->last_a = a;
    if (m->sleep_ms_on_clear > 0) {
        struct timespec ts;
        ts.tv_sec = m->sleep_ms_on_clear / 1000;
        ts.tv_nsec = (long)(m->sleep_ms_on_clear % 1000) * 1000000L;
        nanosleep(&ts, NULL);
    }
}
static void m_map(void *u, float x, float y, float w, float h, const v23_map_opts_t *o) { (void)x;(void)y;(void)w;(void)h;(void)o; ((mock_rec_t *)u)->map_n++; }
static void m_shader(void *u, const v23_shader_opts_t *o) { (void)o; ((mock_rec_t *)u)->shader_n++; }
static void m_rect(void *u, float x, float y, float w, float h, const v23_rect_opts_t *o) { (void)x;(void)y;(void)w;(void)h;(void)o; ((mock_rec_t *)u)->rect_n++; }
static void m_circle(void *u, float cx, float cy, float r, const v23_circle_opts_t *o) { (void)cx;(void)cy;(void)r;(void)o; ((mock_rec_t *)u)->circle_n++; }
static void m_line(void *u, float x1, float y1, float x2, float y2, const v23_line_opts_t *o) { (void)x1;(void)y1;(void)x2;(void)y2;(void)o; ((mock_rec_t *)u)->line_n++; }
static void m_poly(void *u, const float *xy, int n, const v23_circle_opts_t *o) { (void)xy;(void)n;(void)o; ((mock_rec_t *)u)->poly_n++; }
static void m_arc(void *u, float cx, float cy, float r, float s, float e, const v23_arc_opts_t *o) {
    (void)cx; (void)s; (void)e;
    mock_rec_t *m = (mock_rec_t *)u;
    m->arc_n++;
    float lw = (o && o->line_width > 0.0f) ? o->line_width : 0.0f;
    float gl = (o && o->glow > 0.0f) ? o->glow : 0.0f;
    float top = cy - r - lw * 0.5f - gl;
    float bot = cy + r + lw * 0.5f + gl;
    if (!m->has_arc_bounds || top < m->min_arc_top) m->min_arc_top = top;
    if (!m->has_arc_bounds || bot > m->max_arc_bot) m->max_arc_bot = bot;
    m->has_arc_bounds = 1;
}
static void m_ticks(void *u, float cx, float cy, float ri, float ro, float s, float e, int n, const v23_ticks_opts_t *o) { (void)cx;(void)cy;(void)ri;(void)ro;(void)s;(void)e;(void)n;(void)o; ((mock_rec_t *)u)->ticks_n++; }
static void m_needle(void *u, float cx, float cy, float l, float t, float d, const v23_needle_opts_t *o) { (void)cx;(void)cy;(void)l;(void)t;(void)d;(void)o; ((mock_rec_t *)u)->needle_n++; }
static void m_seg(void *u, float x, float y, float w, float h, float f, const v23_segbar_opts_t *o) { (void)x;(void)y;(void)w;(void)h;(void)f;(void)o; ((mock_rec_t *)u)->seg_n++; }
static void m_bi(void *u, float x, float y, float w, float h, float f, const v23_bibar_opts_t *o) { (void)x;(void)y;(void)w;(void)h;(void)f;(void)o; ((mock_rec_t *)u)->bi_n++; }
static void m_rng(void *u, float x, float y, float w, float h, float f, const v23_rangebar_opts_t *o) { (void)x;(void)y;(void)w;(void)h;(void)f;(void)o; ((mock_rec_t *)u)->range_n++; }
static void m_text(void *u, const char *s, float x, float y, const v23_text_opts_t *o) {
    (void)x; (void)y;
    mock_rec_t *m = (mock_rec_t *)u;
    m->text_n++;
    if (o && o->size > 0.0f && (m->min_font_size <= 0.0f || o->size < m->min_font_size)) m->min_font_size = o->size;
    snprintf(m->last_text, sizeof(m->last_text), "%s", s);
}
static void m_dash(void *u, float x, float y, float w, int side) {
    (void)x; (void)y; (void)w;
    mock_rec_t *m = (mock_rec_t *)u;
    m->dash_n++;
    if (side == 0) m->dash_left_n++; else m->dash_right_n++;
}
static void m_nav(void *u, float x, float y, float w, float h, int a) {
    (void)y; (void)w; (void)h; (void)a;
    mock_rec_t *m = (mock_rec_t *)u;
    m->nav_n++;
    if (x < 500.0f) m->nav_left_n++; else m->nav_right_n++;
}
static void m_arrow(void *u, float x, float y, float sz, const char *tp, v23_rgba_t c) { (void)x;(void)y;(void)sz;(void)c; mock_rec_t *m = (mock_rec_t *)u; m->arrow_n++; snprintf(m->last_arrow, sizeof(m->last_arrow), "%s", tp ? tp : ""); }
static void m_cover_blur(void *u, const v23_cover_blur_opts_t *o) {
    mock_rec_t *m = (mock_rec_t *)u;
    m->cover_blur_n++;
    if (o) { m->last_blur_darken = o->darken; m->last_blur_vignette = o->vignette; }
}
static void m_cover(void *u, float x, float y, float w, float h, const v23_cover_opts_t *o) {
    (void)x; (void)y; (void)w; (void)h;
    mock_rec_t *m = (mock_rec_t *)u;
    m->cover_n++;
    if (o) {
        m->last_cover_alpha = o->alpha;
        if (m->cover_rot_n < 16) m->cover_rots[m->cover_rot_n++] = o->rotation_deg;
    }
}
static void m_media_text(void *u, int slot, const char *s, float x, float y, const v23_media_text_opts_t *o) {
    (void)x; (void)y;
    mock_rec_t *m = (mock_rec_t *)u;
    m->media_text_n++;
    if (slot >= 0 && slot < 2) snprintf(m->last_media_text[slot], sizeof(m->last_media_text[slot]), "%s", s ? s : "");
    if (o && o->size > 0.0f && (m->min_font_size <= 0.0f || o->size < m->min_font_size)) m->min_font_size = o->size;
}

static v23_draw_ops_t make_ops(mock_rec_t *m) {
    v23_draw_ops_t ops = {
        m, m_clear, m_map, m_shader, m_rect, m_circle, m_line, m_poly,
        m_arc, m_ticks, m_needle, m_seg, m_bi, m_rng, m_text, m_dash, m_nav, m_arrow,
        m_cover_blur, m_cover, m_media_text
    };
    return ops;
}

static v23_bus_t make_bus(int map_live, int cold_start) {
    v23_bus_t b;
    memset(&b, 0, sizeof(b));
    b.rpm = 3200; b.rpm_raw = 3200; b.rpm_peak = 3600;
    b.speed = 88; b.speed_raw = 88;
    b.power = 120; b.torque = 380; b.pedal = 45;
    snprintf(b.gear, sizeof(b.gear), "D5"); b.gear_num = 5;
    b.oil = v23_sanitize_num(cold_start ? NAN : 95.0, &b.ready_oil);
    b.gearbox = v23_sanitize_num(cold_start ? -999.0 : 80.0, &b.ready_gearbox);
    b.tpfl = v23_sanitize_num(cold_start ? NAN : 2.4, &b.ready_tires);
    b.alt = v23_sanitize_num(cold_start ? -999.0 : 120.0, &b.ready_alt);
    b.t100 = v23_sanitize_num(cold_start ? NAN : 6.2, &b.ready_t100);
    b.nav_live = 1; b.nav_dist_m = 200; b.nav_rem_dist_km = 5.4; b.nav_rem_min = 9;
    snprintf(b.nav_eta, sizeof(b.nav_eta), "12:15");
    snprintf(b.nav_road, sizeof(b.nav_road), "滨江大道");
    snprintf(b.nav_action, sizeof(b.nav_action), "前方右转");
    snprintf(b.nav_turn_type, sizeof(b.nav_turn_type), "right");
    b.sys_map_live = map_live; b.sys_night = 1; b.sys_acc = 1; b.sys_fps = 60; b.sys_map_fps = 20; b.sys_dt = 1.0 / 60.0;
    b.conf_show = 1; b.conf_r_show = 1; b.conf_bars = 1; b.conf_alpha = 205; b.conf_nav_box = 1; b.conf_tank_l = 90;
    snprintf(b.conf_nav_side, sizeof(b.conf_nav_side), "right");
    return b;
}

static int assert_fault(const char *name, const char *code, int expect_load_fail) {
    mock_rec_t rec; memset(&rec, 0, sizeof(rec));
    v23_draw_ops_t ops = make_ops(&rec);
    v23_sandbox_t sb;
    if (v23_sandbox_init(&sb, &ops) != 0) return 1;
    int lrc = v23_sandbox_load_code(&sb, "bad.js", code, strlen(code));
    if (expect_load_fail) {
        if (lrc == 0) { fprintf(stderr, "FAIL %s: expected compile reject\n", name); v23_sandbox_destroy(&sb); return 1; }
        v23_sandbox_destroy(&sb);
        return 0;
    }
    if (lrc != 0) { fprintf(stderr, "FAIL %s: unexpected load fail: %s\n", name, sb.last_err); v23_sandbox_destroy(&sb); return 1; }
    v23_bus_t bus = make_bus(1, 0);
    int rrc = v23_sandbox_render_frame(&sb, &bus, NULL, NULL);
    if (rrc == 0) { fprintf(stderr, "FAIL %s: expected runtime fuse\n", name); v23_sandbox_destroy(&sb); return 1; }
    v23_sandbox_destroy(&sb);
    return 0;
}

int main(void) {
    int fails = 0;

    /* 1. Color parser tests */
    {
        v23_rgba_t none = { 0, 0, 0, 0, 0 };
        v23_rgba_t c1 = v23_parse_color("#22d3ee", none);
        v23_rgba_t c2 = v23_parse_color("#f08", none);
        v23_rgba_t c3 = v23_parse_color("rgba(10, 20, 30, 0.5)", none);
        if (!c1.valid || fabsf(c1.r - 34.0f/255.0f) > 0.01f || !c2.valid || fabsf(c3.a - 0.5f) > 0.01f) {
            fprintf(stderr, "FAIL color parser\n"); fails++;
        }
    }

    /* 2. All 17 ctx.* APIs + built-in default classic */
    {
        mock_rec_t rec; memset(&rec, 0, sizeof(rec));
        v23_draw_ops_t ops = make_ops(&rec);
        v23_sandbox_t sb;
        v23_sandbox_init(&sb, &ops);
        const char *all17 =
            "const THEME={id:'all17',name:'全接口验证',shader:'precision mediump float; void main(){gl_FragColor=vec4(1.0);}'};\n"
            "function render(ctx, bus) {\n"
            "  ctx.clear(10,20,30,1);\n"
            "  ctx.drawMap(0,0,1920,639,{radius:12,vignette:0.3});\n"
            "  ctx.drawShader({alpha:0.8,blend:'add'});\n"
            "  ctx.rect(10,160,200,100,{fill:'#112233',fill2:'#223344',radius:10,stroke:'#fff'});\n"
            "  ctx.circle(960,320,120,{fill:'rgba(0,0,0,0.5)',stroke:'#22d3ee'});\n"
            "  ctx.line(100,200,300,200,{color:'#fff',lineWidth:3});\n"
            "  ctx.poly([[100,100],[150,120],[120,180]],{fill:'#f00',stroke:'#fff'});\n"
            "  ctx.arc(960,320,100,135,360,{color:'#22d3ee',lineWidth:12,cap:'round'});\n"
            "  ctx.ticks(960,320,80,95,135,405,30,{redFromFrac:0.8});\n"
            "  ctx.needle(960,320,90,20,220,{hubRadius:14});\n"
            "  ctx.segBar(400,520,300,14,0.7,{segs:16,redSegs:4,pulse:true});\n"
            "  ctx.biBar(400,540,300,10,-0.4,{});\n"
            "  ctx.rangeBar(400,560,300,10,0.6,{tickLo:0.3,tickHi:0.8});\n"
            "  ctx.text('途锐 ' + bus.speed.toFixed(0), 960, 340, {size:48,bold:true,align:'center'});\n"
            "  ctx.drawDashBox(5,200,295,'left');\n"
            "  ctx.drawNavCard(1620,200,295,308,{alpha:200});\n"
            "  ctx.drawTurnArrow(900,200,48,bus.nav.turnType,{color:'#fff'});\n"
            "}\n";
        v23_bus_t bus = make_bus(1, 0);
        uint32_t calls = 0;
        if (v23_sandbox_load_code(&sb, "all17.js", all17, strlen(all17)) != 0 ||
            v23_sandbox_render_frame(&sb, &bus, NULL, &calls) != 0 ||
            calls != 17 || !sb.metas[0].has_shader ||
            rec.clear_n != 1 || rec.map_n != 1 || rec.shader_n != 1 || rec.rect_n != 1 ||
            rec.circle_n != 1 || rec.line_n != 1 || rec.poly_n != 1 || rec.arc_n != 1 ||
            rec.ticks_n != 1 || rec.needle_n != 1 || rec.seg_n != 1 || rec.bi_n != 1 ||
            rec.range_n != 1 || rec.text_n != 1 || rec.dash_n != 1 || rec.nav_n != 1 || rec.arrow_n != 1) {
            fprintf(stderr, "FAIL all17 ops check (calls=%u err=%s)\n", calls, sb.last_err);
            fails++;
        }
        v23_sandbox_destroy(&sb);
    }

    /* 3. Built-in default classic (CarPlay live + idle + left nav anti-ghosting + nav_box==2 standby) */
    {
        mock_rec_t rec; memset(&rec, 0, sizeof(rec));
        v23_draw_ops_t ops = make_ops(&rec);
        v23_sandbox_t sb;
        v23_sandbox_init(&sb, &ops);
        v23_bus_t b_live = make_bus(1, 0);
        v23_bus_t b_idle = make_bus(0, 0);
        if (v23_sandbox_load_code(&sb, "default_classic.js", V23_DEFAULT_CLASSIC_JS, strlen(V23_DEFAULT_CLASSIC_JS)) != 0 ||
            strcmp(sb.metas[0].name, "内置默认经典版") != 0 ||
            v23_sandbox_render_frame(&sb, &b_live, NULL, NULL) != 0 ||
            v23_sandbox_render_frame(&sb, &b_idle, NULL, NULL) != 0 ||
            rec.map_n != 1 || rec.arc_n != 2 || rec.dash_n != 2 || rec.nav_n != 2 ||
            rec.dash_left_n != 2 || rec.dash_right_n != 0 || rec.nav_left_n != 0 || rec.nav_right_n != 2 ||
            !rec.has_arc_bounds || rec.min_arc_top < 200.0f || rec.max_arc_bot > 508.0f) {
            fprintf(stderr, "FAIL default_classic check: name=%s top=%.1f bot=%.1f err=%s\n",
                    sb.metas[0].name, rec.min_arc_top, rec.max_arc_bot, sb.last_err);
            fails++;
        }

        /* 3b. 左导航卡互斥防重影：nav_box=1 + nav_live=1 + nav_side='left' 时左栏只画导航卡、绝不叠画左框，右栏正常画右框 */
        memset(&rec, 0, sizeof(rec));
        v23_bus_t b_left_nav = make_bus(1, 0);
        b_left_nav.conf_show = 1; b_left_nav.conf_r_show = 1;
        b_left_nav.conf_nav_box = 1; b_left_nav.nav_live = 1;
        snprintf(b_left_nav.conf_nav_side, sizeof(b_left_nav.conf_nav_side), "left");
        if (v23_sandbox_render_frame(&sb, &b_left_nav, NULL, NULL) != 0 ||
            rec.nav_left_n != 1 || rec.nav_right_n != 0 ||
            rec.dash_left_n != 0 || rec.dash_right_n != 1) {
            fprintf(stderr, "FAIL default_classic left nav anti-ghosting: navL=%d navR=%d dashL=%d dashR=%d\n",
                    rec.nav_left_n, rec.nav_right_n, rec.dash_left_n, rec.dash_right_n);
            fails++;
        }

        /* 3c. nav_box==2 常驻待机卡（右侧）：未导航 (nav_live=0) 仍画右导航待机卡且不叠画右框 */
        memset(&rec, 0, sizeof(rec));
        v23_bus_t b_standby_r = make_bus(1, 0);
        b_standby_r.conf_show = 1; b_standby_r.conf_r_show = 1;
        b_standby_r.conf_nav_box = 2; b_standby_r.nav_live = 0;
        snprintf(b_standby_r.conf_nav_side, sizeof(b_standby_r.conf_nav_side), "right");
        if (v23_sandbox_render_frame(&sb, &b_standby_r, NULL, NULL) != 0 ||
            rec.nav_left_n != 0 || rec.nav_right_n != 1 ||
            rec.dash_left_n != 1 || rec.dash_right_n != 0) {
            fprintf(stderr, "FAIL default_classic nav_box==2 right standby: navL=%d navR=%d dashL=%d dashR=%d\n",
                    rec.nav_left_n, rec.nav_right_n, rec.dash_left_n, rec.dash_right_n);
            fails++;
        }

        /* 3d. nav_box==2 常驻待机卡（左侧）：未导航 (nav_live=0) 画左导航待机卡且不叠画左框，右栏画右框 */
        memset(&rec, 0, sizeof(rec));
        v23_bus_t b_standby_l = make_bus(1, 0);
        b_standby_l.conf_show = 1; b_standby_l.conf_r_show = 1;
        b_standby_l.conf_nav_box = 2; b_standby_l.nav_live = 0;
        snprintf(b_standby_l.conf_nav_side, sizeof(b_standby_l.conf_nav_side), "left");
        if (v23_sandbox_render_frame(&sb, &b_standby_l, NULL, NULL) != 0 ||
            rec.nav_left_n != 1 || rec.nav_right_n != 0 ||
            rec.dash_left_n != 0 || rec.dash_right_n != 1) {
            fprintf(stderr, "FAIL default_classic nav_box==2 left standby: navL=%d navR=%d dashL=%d dashR=%d\n",
                    rec.nav_left_n, rec.nav_right_n, rec.dash_left_n, rec.dash_right_n);
            fails++;
        }

        /* 3e. nav_box==1 未导航 (nav_live=0) 与 nav_box==0 导航中：均不画导航卡，双侧按 show/r_show 正常画框 */
        memset(&rec, 0, sizeof(rec));
        v23_bus_t b_nonav = make_bus(1, 0);
        b_nonav.conf_show = 1; b_nonav.conf_r_show = 1;
        b_nonav.conf_nav_box = 1; b_nonav.nav_live = 0;
        snprintf(b_nonav.conf_nav_side, sizeof(b_nonav.conf_nav_side), "left");
        if (v23_sandbox_render_frame(&sb, &b_nonav, NULL, NULL) != 0 ||
            rec.nav_n != 0 || rec.dash_left_n != 1 || rec.dash_right_n != 1) {
            fprintf(stderr, "FAIL default_classic nav_box==1 idle: nav=%d dashL=%d dashR=%d\n",
                    rec.nav_n, rec.dash_left_n, rec.dash_right_n);
            fails++;
        }
        memset(&rec, 0, sizeof(rec));
        v23_bus_t b_navoff = make_bus(1, 0);
        b_navoff.conf_show = 1; b_navoff.conf_r_show = 1;
        b_navoff.conf_nav_box = 0; b_navoff.nav_live = 1;
        if (v23_sandbox_render_frame(&sb, &b_navoff, NULL, NULL) != 0 ||
            rec.nav_n != 0 || rec.dash_left_n != 1 || rec.dash_right_n != 1) {
            fprintf(stderr, "FAIL default_classic nav_box==0 off: nav=%d dashL=%d dashR=%d\n",
                    rec.nav_n, rec.dash_left_n, rec.dash_right_n);
            fails++;
        }
        v23_sandbox_destroy(&sb);
    }

    /* 4. Cold-start NaN/-999 safety + bus.ready */
    {
        mock_rec_t rec; memset(&rec, 0, sizeof(rec));
        v23_draw_ops_t ops = make_ops(&rec);
        v23_sandbox_t sb;
        v23_sandbox_init(&sb, &ops);
        const char *cold =
            "const THEME={id:'cold'};\n"
            "function render(ctx,bus){\n"
            "  var s = bus.oil.toFixed(1) + ',' + bus.gearbox.toFixed(0) + ',' + bus.tpfl.toFixed(1);\n"
            "  if (bus.ready.oil || bus.ready.gearbox || bus.ready.tires || !bus.sys.acc) throw new Error('cold/acc flag mismatch');\n"
            "  ctx.text(s, 960, 320);\n"
            "}\n";
        v23_bus_t bus = make_bus(1, 1);
        if (v23_sandbox_load_code(&sb, "cold.js", cold, strlen(cold)) != 0 ||
            v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0 ||
            strcmp(rec.last_text, "0.0,0,0.0") != 0) {
            fprintf(stderr, "FAIL cold start safety: %s (got=%s)\n", sb.last_err, rec.last_text);
            fails++;
        }
        v23_sandbox_destroy(&sb);
    }

    /* 5. Multi-skin 72KB payload + 140KB oversize reject */
    {
        mock_rec_t rec; memset(&rec, 0, sizeof(rec));
        v23_draw_ops_t ops = make_ops(&rec);
        v23_sandbox_t sb;
        v23_sandbox_init(&sb, &ops);
        size_t cap = 96 * 1024;
        char *big = (char *)malloc(cap);
        size_t p = (size_t)snprintf(big, cap, "const THEMES=[\n");
        for (int i = 0; i < 6; i++) {
            p += (size_t)snprintf(big + p, cap - p,
                "  {id:'m%d',name:'S%d',render(ctx,bus){ctx.clear(0,0,0,1);ctx.text('S%d',10,20);}}%s\n",
                i, i, i, i < 5 ? "," : "");
        }
        p += (size_t)snprintf(big + p, cap - p, "];\n");
        while (p < 72 * 1024) p += (size_t)snprintf(big + p, cap - p, "// padding line 0123456789abcdef\n");
        v23_bus_t bus = make_bus(1, 0);
        if (v23_sandbox_load_code(&sb, "big.js", big, p) != 0 || sb.entry_count != 6) {
            fprintf(stderr, "FAIL 72KB multi-skin: %s\n", sb.last_err); fails++;
        } else {
            for (int i = 0; i < 6; i++) {
                sb.active_idx = i;
                if (v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0) { fails++; break; }
            }
        }
        free(big);

        char *over = (char *)malloc(140 * 1024);
        memset(over, ' ', 140 * 1024);
        if (v23_sandbox_load_code(&sb, "over.js", over, 140 * 1024) == 0) {
            fprintf(stderr, "FAIL 140KB oversize not rejected\n"); fails++;
        }
        free(over);
        v23_sandbox_destroy(&sb);
    }

    /* 6. 7 Safety fuses (incl. >80ms timeout message check) */
    fails += assert_fault("syntax", "const THEME={}; function render(){ const a = ((1+; }", 1);
    fails += assert_fault("ref_err", "const THEME={}; function render(){ return nope.x; }", 0);
    {
        mock_rec_t rec; memset(&rec, 0, sizeof(rec));
        v23_draw_ops_t ops = make_ops(&rec);
        v23_sandbox_t sb;
        v23_sandbox_init(&sb, &ops);
        const char *loop_js = "const THEME={}; function render(){ while(true){} }";
        v23_bus_t bus = make_bus(1, 0);
        if (v23_sandbox_load_code(&sb, "loop.js", loop_js, strlen(loop_js)) != 0 ||
            v23_sandbox_render_frame(&sb, &bus, NULL, NULL) == 0 ||
            strstr(sb.last_err, ">80ms") == NULL || strstr(sb.last_err, "35ms") != NULL) {
            fprintf(stderr, "FAIL loop_80ms fuse message: got '%s'\n", sb.last_err);
            fails++;
        }
        v23_sandbox_destroy(&sb);
    }
    fails += assert_fault("oom_4mb", "const THEME={}; function render(){ var a=[]; while(true) a.push('X'.repeat(8192)); }", 0);
    fails += assert_fault("stack_256k", "const THEME={}; function f(n){return f(n+1)+1;} function render(){f(0);}", 0);
    fails += assert_fault("no_eval", "const THEME={}; function render(){ eval('1+1'); }", 0);
    fails += assert_fault("no_Function", "const THEME={}; function render(){ return new Function('return 1')(); }", 0);

    /* 7. Auto day/night RGBX luminance hysteresis */
    {
        int W = 320, H = 120;
        uint8_t *img = (uint8_t *)malloc((size_t)W * (size_t)H * 4u);
        memset(img, 190, (size_t)W * (size_t)H * 4u);
        int n1 = v23_detect_night_rgbx(img, W, H, W * 4, 1); /* bright -> day(0) */
        memset(img, 115, (size_t)W * (size_t)H * 4u);
        int n2 = v23_detect_night_rgbx(img, W, H, W * 4, n1); /* mid -> stay day(0) */
        memset(img, 35, (size_t)W * (size_t)H * 4u);
        int n3 = v23_detect_night_rgbx(img, W, H, W * 4, n2); /* dark -> night(1) */
        memset(img, 120, (size_t)W * (size_t)H * 4u);
        int n4 = v23_detect_night_rgbx(img, W, H, W * 4, n3); /* mid -> stay night(1) */
        free(img);
        if (!(n1 == 0 && n2 == 0 && n3 == 1 && n4 == 1)) {
            fprintf(stderr, "FAIL night hysteresis (%d,%d,%d,%d)\n", n1, n2, n3, n4); fails++;
        }
    }

    /* 8. OEM gear decoding (P/R/N/D/S/M/E/B and unready "-") + JS empty gear fallback "-" */
    {
        char gbuf[12];
        v23_format_gear(1, 0, gbuf, sizeof(gbuf));     if (strcmp(gbuf, "P") != 0)  { fprintf(stderr, "FAIL gear P: %s\n", gbuf); fails++; }
        v23_format_gear(2, 0, gbuf, sizeof(gbuf));     if (strcmp(gbuf, "R") != 0)  { fprintf(stderr, "FAIL gear R: %s\n", gbuf); fails++; }
        v23_format_gear(3, 0, gbuf, sizeof(gbuf));     if (strcmp(gbuf, "N") != 0)  { fprintf(stderr, "FAIL gear N: %s\n", gbuf); fails++; }
        v23_format_gear(4, 5, gbuf, sizeof(gbuf));     if (strcmp(gbuf, "D5") != 0) { fprintf(stderr, "FAIL gear D5: %s\n", gbuf); fails++; }
        v23_format_gear(13, 3, gbuf, sizeof(gbuf));    if (strcmp(gbuf, "D3") != 0) { fprintf(stderr, "FAIL gear D3: %s\n", gbuf); fails++; }
        v23_format_gear(5, 4, gbuf, sizeof(gbuf));     if (strcmp(gbuf, "S4") != 0) { fprintf(stderr, "FAIL gear S4: %s\n", gbuf); fails++; }
        v23_format_gear(11, 2, gbuf, sizeof(gbuf));    if (strcmp(gbuf, "S2") != 0) { fprintf(stderr, "FAIL gear S2: %s\n", gbuf); fails++; }
        v23_format_gear(6, 6, gbuf, sizeof(gbuf));     if (strcmp(gbuf, "M6") != 0) { fprintf(stderr, "FAIL gear M6: %s\n", gbuf); fails++; }
        v23_format_gear(10, 8, gbuf, sizeof(gbuf));    if (strcmp(gbuf, "M8") != 0) { fprintf(stderr, "FAIL gear M8: %s\n", gbuf); fails++; }
        v23_format_gear(8, 4, gbuf, sizeof(gbuf));     if (strcmp(gbuf, "E4") != 0) { fprintf(stderr, "FAIL gear E4: %s\n", gbuf); fails++; }
        v23_format_gear(8, 0, gbuf, sizeof(gbuf));     if (strcmp(gbuf, "E") != 0)  { fprintf(stderr, "FAIL gear E: %s\n", gbuf); fails++; }
        v23_format_gear(9, 3, gbuf, sizeof(gbuf));     if (strcmp(gbuf, "B3") != 0) { fprintf(stderr, "FAIL gear B3: %s\n", gbuf); fails++; }
        v23_format_gear(9, 0, gbuf, sizeof(gbuf));     if (strcmp(gbuf, "B") != 0)  { fprintf(stderr, "FAIL gear B: %s\n", gbuf); fails++; }
        v23_format_gear(-999, 0, gbuf, sizeof(gbuf));  if (strcmp(gbuf, "-") != 0)  { fprintf(stderr, "FAIL gear unready: %s\n", gbuf); fails++; }
        v23_format_gear(0, 5, gbuf, sizeof(gbuf));     if (strcmp(gbuf, "-") != 0)  { fprintf(stderr, "FAIL gear unknown: %s\n", gbuf); fails++; }

        mock_rec_t rec; memset(&rec, 0, sizeof(rec));
        v23_draw_ops_t ops = make_ops(&rec);
        v23_sandbox_t sb;
        v23_sandbox_init(&sb, &ops);
        const char *gjs = "const THEME={id:'g'}; function render(ctx,bus){ ctx.text(bus.gear, 0, 0); }\n";
        v23_bus_t bus = make_bus(1, 0);
        bus.gear[0] = '\0';
        if (v23_sandbox_load_code(&sb, "g.js", gjs, strlen(gjs)) != 0 ||
            v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0 ||
            strcmp(rec.last_text, "-") != 0) {
            fprintf(stderr, "FAIL empty gear fallback: got '%s' err=%s\n", rec.last_text, sb.last_err); fails++;
        }
        v23_format_gear(8, 5, bus.gear, sizeof(bus.gear));
        if (v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0 || strcmp(rec.last_text, "E5") != 0) {
            fprintf(stderr, "FAIL JS E5 gear: got '%s'\n", rec.last_text); fails++;
        }
        v23_sandbox_destroy(&sb);
    }

    /* 9. iAP2 maneuverType mapping + uturn/roundabout turn arrow dispatch */
    {
        if (v23_step_theme(2, 1, 1, 0) != 2 || v23_step_theme(2, 0, -1, 0) != 2 ||
            v23_step_theme(2, 1, 1, 1) != 0 || v23_step_theme(2, 0, -1, 1) != 1 ||
            v23_step_theme(2, 2, -1, 1) != 1 || v23_step_theme(2, 2, 1, 1) != 0 ||
            v23_step_theme(1, -1, -1, 1) != 0 || v23_step_theme(1, 0, 1, 1) != 0) {
            fprintf(stderr, "FAIL manual offroad slot selection\n"); fails++;
        }
        if (strcmp(v23_map_turn_type(255, 0, 0), "unknown") != 0 ||
            strcmp(v23_map_turn_type(-1, 1, 0), "unknown") != 0 ||
            strcmp(v23_map_turn_type(4, 0, 0), "uturn") != 0 ||
            strcmp(v23_map_turn_type(18, 0, 0), "uturn") != 0 ||
            strcmp(v23_map_turn_type(26, 0, 0), "uturn") != 0 ||
            strcmp(v23_map_turn_type(6, 0, 0), "roundabout") != 0 ||
            strcmp(v23_map_turn_type(7, 0, 0), "roundabout") != 0 ||
            strcmp(v23_map_turn_type(19, 1, 0), "roundabout") != 0 ||
            strcmp(v23_map_turn_type(30, 1, 0), "roundabout") != 0 ||
            strcmp(v23_map_turn_type(0, 1, 0), "roundabout") != 0 ||
            strcmp(v23_map_turn_type(8, 0, 0), "slight_right") != 0 ||
            strcmp(v23_map_turn_type(8, 0, 1), "slight_left") != 0 ||
            strcmp(v23_map_turn_type(1, 0, 0), "left") != 0 ||
            strcmp(v23_map_turn_type(2, 0, 0), "right") != 0 ||
            strcmp(v23_map_turn_type(13, 0, 0), "slight_left") != 0 ||
            strcmp(v23_map_turn_type(14, 0, 0), "slight_right") != 0 ||
            strcmp(v23_map_turn_type(3, 0, 0), "straight") != 0) {
            fprintf(stderr, "FAIL iAP2 maneuverType mapping\n"); fails++;
        }

        mock_rec_t rec; memset(&rec, 0, sizeof(rec));
        v23_draw_ops_t ops = make_ops(&rec);
        v23_sandbox_t sb;
        v23_sandbox_init(&sb, &ops);
        const char *ajs =
            "const THEME={id:'arr'};\n"
            "function render(ctx,bus){\n"
            "  ctx.drawTurnArrow(100,100,64,'uturn',{color:'#fff'});\n"
            "  ctx.drawTurnArrow(200,100,64,'roundabout',{color:'#22d3ee'});\n"
            "}\n";
        v23_bus_t bus = make_bus(1, 0);
        if (v23_sandbox_load_code(&sb, "arr.js", ajs, strlen(ajs)) != 0 ||
            v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0 ||
            rec.arrow_n != 2 || strcmp(rec.last_arrow, "roundabout") != 0) {
            fprintf(stderr, "FAIL uturn/roundabout arrow dispatch (n=%d last=%s)\n", rec.arrow_n, rec.last_arrow); fails++;
        }
        v23_sandbox_destroy(&sb);
    }

    /* 10. Fuel litres conversion, 13 board-computer fields, ETA/remMin, per-wheel tires */
    {
        int r = -1;
        double f90 = v23_calc_fuel(50, 90, &r);
        if (r != 1 || fabs(f90 - 45.0) > 1e-6) { fprintf(stderr, "FAIL fuel 90L: %.2f r=%d\n", f90, r); fails++; }
        double f76 = v23_calc_fuel(50, 76, &r);
        if (r != 1 || fabs(f76 - 38.0) > 1e-6) { fprintf(stderr, "FAIL fuel 76L: %.2f r=%d\n", f76, r); fails++; }
        double fpct = v23_calc_fuel(64, 0, &r);
        if (r != 1 || fabs(fpct - 64.0) > 1e-6) { fprintf(stderr, "FAIL fuel pct: %.2f r=%d\n", fpct, r); fails++; }
        double fbad = v23_calc_fuel(-999, 90, &r);
        if (r != 0 || fbad != 0.0) { fprintf(stderr, "FAIL fuel invalid: %.2f r=%d\n", fbad, r); fails++; }

        if (v23_calc_rem_min(61) != 2 || v23_calc_rem_min(60) != 1 || v23_calc_rem_min(0) != 0 || v23_calc_rem_min(-5) != 0) {
            fprintf(stderr, "FAIL rem_min ceiling\n"); fails++;
        }

        char eta[16];
        /* 1700000000 UTC = 2023-11-14 22:13:20 UTC -> +8h = 06:13:20; +29s=06:13, +30s=06:14 */
        v23_format_eta(1700000000U, 0, 8, 1700000000L, eta, sizeof(eta));
        if (strcmp(eta, "06:13") != 0) { fprintf(stderr, "FAIL eta 06:13: %s\n", eta); fails++; }
        v23_format_eta(1700000010U, 0, 8, 1700000000L, eta, sizeof(eta)); /* 22:13:30 UTC -> rounds to 06:14 */
        if (strcmp(eta, "06:14") != 0) { fprintf(stderr, "FAIL eta +30s round 06:14: %s\n", eta); fails++; }
        /* Fallback when eta_ts < 1577836800 (1970 clock / missing ETA) */
        v23_format_eta(0U, 600, 8, 1700000000L, eta, sizeof(eta)); /* +10 min -> 06:23 */
        if (strcmp(eta, "06:23") != 0) { fprintf(stderr, "FAIL eta fallback 06:23: %s\n", eta); fails++; }
        v23_format_eta(0U, 600, 8, 100L, eta, sizeof(eta));
        if (strcmp(eta, "--:--") != 0) { fprintf(stderr, "FAIL eta invalid --:--: %s\n", eta); fails++; }

        char tbuf[24]; int tr = -1;
        /* Missing FL wheel must not gate ready_tires or pull front average down to 1.2 */
        v23_calc_tires(NAN, 2.4, 2.6, 2.8, &tr, tbuf, sizeof(tbuf));
        if (tr != 1 || strcmp(tbuf, "2.4·2.7") != 0) { fprintf(stderr, "FAIL tires partial: tr=%d %s\n", tr, tbuf); fails++; }
        v23_calc_tires(NAN, NAN, NAN, NAN, &tr, tbuf, sizeof(tbuf));
        if (tr != 0 || strcmp(tbuf, "--·--") != 0) { fprintf(stderr, "FAIL tires all-nan: tr=%d %s\n", tr, tbuf); fails++; }
        v23_calc_tires(2.5, 2.5, NAN, NAN, &tr, tbuf, sizeof(tbuf));
        if (tr != 1 || strcmp(tbuf, "2.5") != 0) { fprintf(stderr, "FAIL tires front-only: tr=%d %s\n", tr, tbuf); fails++; }

        /* 13 board-computer fields end-to-end through QuickJS marshal */
        v23_bus_t bus = make_bus(1, 0);
        bus.fuel = v23_calc_fuel(60, 90, &r);
        float avg[3]  = { 9.8f, 10.4f, 11.2f };
        float dist[3] = { 42.5f, 310.0f, 4560.0f };
        float bspd[3] = { 52.0f, 48.0f, 39.0f };
        int btime[3]  = { 49, 390, 7015 };
        v23_fill_board_computer(&bus, avg, dist, bspd, btime, 12345.6, 12000.0);

        mock_rec_t rec; memset(&rec, 0, sizeof(rec));
        v23_draw_ops_t ops = make_ops(&rec);
        v23_sandbox_t sb;
        v23_sandbox_init(&sb, &ops);
        const char *bcjs =
            "const THEME={id:'bc'};\n"
            "function render(ctx,b){\n"
            "  var s = [b.fuel.toFixed(0), b.trip.toFixed(1), b.tripdist.toFixed(1), b.tripspeed.toFixed(0), b.triptime,\n"
            "           b.refuel.toFixed(1), b.refueldist.toFixed(0), b.refuelspeed.toFixed(0), b.refueltime,\n"
            "           b.total.toFixed(1), b.totaldist.toFixed(0), b.totalspeed.toFixed(0), b.totaltime, b.tripkm.toFixed(1)].join('|');\n"
            "  ctx.text(s, 0, 0);\n"
            "}\n";
        const char *want = "54|9.8|42.5|52|0:49|10.4|310|48|6:30|11.2|4560|39|116:55|345.6";
        if (v23_sandbox_load_code(&sb, "bc.js", bcjs, strlen(bcjs)) != 0 ||
            v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0 ||
            strcmp(rec.last_text, want) != 0) {
            fprintf(stderr, "FAIL 13 BC fields: got '%s' want '%s' err=%s\n", rec.last_text, want, sb.last_err); fails++;
        }
        /* Verify invalid BC inputs degrade safely to 0 / "--:--" */
        float bad_f[3] = { NAN, -1.0f, 1500.0f };
        int bad_t[3] = { -999, -1, -999 };
        v23_fill_board_computer(&bus, bad_f, bad_f, bad_f, bad_t, NAN, 100.0);
        if (bus.trip != 0.0 || bus.refuel != 0.0 || bus.total != 0.0 || bus.tripkm != 0.0 ||
            strcmp(bus.triptime, "--:--") != 0 || strcmp(bus.refueltime, "--:--") != 0 || strcmp(bus.totaltime, "--:--") != 0) {
            fprintf(stderr, "FAIL invalid BC sanitize\n"); fails++;
        }
        v23_sandbox_destroy(&sb);
    }

    /* 11. v23.5 new telemetry (realSpeed/yaw/cabin/4-wheel/cond/ready.power&torque/conf.accent) */
    {
        v23_bus_t bus = make_bus(1, 0);
        bus.real_speed = 83.1; bus.real_speed_raw = 83.1;
        bus.yaw = 6.2; bus.cabin = 24.5;
        bus.wfl = 83.2; bus.wfr = 83.4; bus.wrl = 83.1; bus.wrr = 83.3;
        bus.cond_flags = (1 << 0) | (1 << 3) | (1 << 6); /* kickdown + esp + brakeHot */
        bus.ready_power = 0; bus.ready_torque = 0; bus.ready_cabin = 1; bus.ready_wheels = 1;
        snprintf(bus.conf_accent, sizeof(bus.conf_accent), "%s", "#d926ef");

        mock_rec_t rec; memset(&rec, 0, sizeof(rec));
        v23_draw_ops_t ops = make_ops(&rec);
        v23_sandbox_t sb;
        v23_sandbox_init(&sb, &ops);
        const char *v235js =
            "const THEME={id:'v235'};\n"
            "function render(ctx,b){\n"
            "  var s = [b.realSpeed.toFixed(1), b.yaw.toFixed(1), b.cabin.toFixed(1),\n"
            "           b.wfl.toFixed(1), b.wrr.toFixed(1),\n"
            "           b.ready.power?1:0, b.ready.torque?1:0, b.ready.cabin?1:0, b.ready.wheels?1:0,\n"
            "           b.cond.kickdown?1:0, b.cond.esp?1:0, b.cond.brakeHot?1:0, b.cond.hdc?1:0,\n"
            "           b.conf.accent].join('|');\n"
            "  ctx.text(s, 0, 0);\n"
            "}\n";
        const char *want = "83.1|6.2|24.5|83.2|83.3|0|0|1|1|1|1|1|0|#d926ef";
        if (v23_sandbox_load_code(&sb, "v235.js", v235js, strlen(v235js)) != 0 ||
            v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0 ||
            strcmp(rec.last_text, want) != 0) {
            fprintf(stderr, "FAIL v23.5 fields: got '%s' want '%s' err=%s\n", rec.last_text, want, sb.last_err); fails++;
        }
        v23_sandbox_destroy(&sb);
    }

    /* 12. Music cover & media primitives via tools/preview/apple_music_demo.js */
    {
        FILE *fp = fopen("tools/preview/apple_music_demo.js", "rb");
        if (!fp) {
            fprintf(stderr, "FAIL music demo: cannot open tools/preview/apple_music_demo.js\n");
            fails++;
        } else {
            fseek(fp, 0, SEEK_END);
            long fsz = ftell(fp);
            fseek(fp, 0, SEEK_SET);
            char *code = (fsz > 0) ? (char *)malloc((size_t)fsz + 1u) : NULL;
            size_t got = (code && fsz > 0) ? fread(code, 1, (size_t)fsz, fp) : 0u;
            fclose(fp);
            if (!code || got == 0u) {
                fprintf(stderr, "FAIL music demo: empty or alloc failed\n");
                free(code);
                fails++;
            } else {
                code[got] = '\0';
                mock_rec_t rec; memset(&rec, 0, sizeof(rec));
                v23_draw_ops_t ops = make_ops(&rec);
                v23_sandbox_t sb;
                v23_sandbox_init(&sb, &ops);
                v23_bus_t bus = make_bus(1, 0);
                bus.media_active = 1;
                bus.media_playing = 1;
                bus.media_has_cover = 1;
                bus.media_cover_seq = 1;
                bus.media_pos_ms = 65000.0;
                bus.media_dur_ms = 240000.0;
                snprintf(bus.media_source, sizeof(bus.media_source), "carplay");
                snprintf(bus.media_app, sizeof(bus.media_app), "Apple Music");
                snprintf(bus.media_title, sizeof(bus.media_title), "滨江夜曲");
                snprintf(bus.media_artist, sizeof(bus.media_artist), "试驾乐队");
                snprintf(bus.media_album, sizeof(bus.media_album), "测试专辑");
                if (v23_sandbox_load_code(&sb, "apple_music_demo.js", code, got) != 0 ||
                    v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0 ||
                    rec.cover_blur_n < 1 || rec.cover_n < 1 || rec.media_text_n < 2) {
                    fprintf(stderr, "FAIL music demo ops: blur=%d cover=%d mtext=%d err=%s\n",
                            rec.cover_blur_n, rec.cover_n, rec.media_text_n, sb.last_err);
                    fails++;
                }
                v23_sandbox_destroy(&sb);
                free(code);
            }
        }
    }

    /* 13. Issue #16 ctx.drawCover({ rotationDeg }): positive/negative, >360 wrap, NaN/Infinity/overflow guards */
    {
        if (fabsf(v23_normalize_rotation_deg(0.0f) - 0.0f) > 1e-5f ||
            fabsf(v23_normalize_rotation_deg(45.5f) - 45.5f) > 1e-5f ||
            fabsf(v23_normalize_rotation_deg(-135.25f) - (-135.25f)) > 1e-5f ||
            fabsf(v23_normalize_rotation_deg(360.0f) - 0.0f) > 1e-5f ||
            fabsf(v23_normalize_rotation_deg(-360.0f) - 0.0f) > 1e-5f ||
            fabsf(v23_normalize_rotation_deg(765.0f) - 45.0f) > 1e-5f ||
            fabsf(v23_normalize_rotation_deg(-405.0f) - (-45.0f)) > 1e-5f ||
            fabsf(v23_normalize_rotation_deg(36000.25f) - 0.25f) > 1e-4f ||
            v23_normalize_rotation_deg(NAN) != 0.0f ||
            v23_normalize_rotation_deg(INFINITY) != 0.0f ||
            v23_normalize_rotation_deg(-INFINITY) != 0.0f) {
            fprintf(stderr, "FAIL v23_normalize_rotation_deg direct bounds\n");
            fails++;
        }

        mock_rec_t rec; memset(&rec, 0, sizeof(rec));
        v23_draw_ops_t ops = make_ops(&rec);
        v23_sandbox_t sb;
        v23_sandbox_init(&sb, &ops);
        const char *rotjs =
            "const THEME={id:'vinyl_rot',name:'黑胶旋转单测'};\n"
            "function render(ctx, bus) {\n"
            "  ctx.drawCover(100, 200, 280, 280, { radius: 140 });\n"
            "  ctx.drawCover(100, 200, 280, 280, { radius: 140, rotationDeg: 45 });\n"
            "  ctx.drawCover(100, 200, 280, 280, { radius: 140, rotationDeg: -135.5 });\n"
            "  ctx.drawCover(100, 200, 280, 280, { radius: 140, rotationDeg: 765 });\n"
            "  ctx.drawCover(100, 200, 280, 280, { radius: 140, rotationDeg: -405 });\n"
            "  ctx.drawCover(100, 200, 280, 280, { radius: 140, rotationDeg: 36000.25 });\n"
            "  ctx.drawCover(100, 200, 280, 280, { radius: 140, rotationDeg: NaN });\n"
            "  ctx.drawCover(100, 200, 280, 280, { radius: 140, rotationDeg: Infinity });\n"
            "  ctx.drawCover(100, 200, 280, 280, { radius: 140, rotationDeg: -Infinity });\n"
            "  ctx.drawCover(100, 200, 280, 280, { radius: 140, rotationDeg: 1e40 });\n"
            "}\n";
        v23_bus_t bus = make_bus(1, 0);
        bus.media_has_cover = 1;
        const float want_rots[10] = { 0.0f, 45.0f, -135.5f, 45.0f, -45.0f, 0.25f, 0.0f, 0.0f, 0.0f, 0.0f };
        if (v23_sandbox_load_code(&sb, "vinyl_rot.js", rotjs, strlen(rotjs)) != 0 ||
            v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0 ||
            rec.cover_rot_n != 10) {
            fprintf(stderr, "FAIL drawCover rotationDeg load/render (n=%d err=%s)\n", rec.cover_rot_n, sb.last_err);
            fails++;
        } else {
            for (int i = 0; i < 10; i++) {
                if (!isfinite(rec.cover_rots[i]) || fabsf(rec.cover_rots[i] - want_rots[i]) > 1e-3f) {
                    fprintf(stderr, "FAIL drawCover rotationDeg[%d]: got=%.4f want=%.4f\n",
                            i, rec.cover_rots[i], want_rots[i]);
                    fails++;
                }
            }
        }
        v23_sandbox_destroy(&sb);
    }

    /* 14. Issue #14: cold-start load timeout (>=800ms + distinct message) + thread CPU time preemption immunity + wall cap */
    {
        if (V23_LOAD_TIMEOUT_US < 800000ULL || V23_LOAD_TIMEOUT_US > 2000000ULL ||
            V23_FRAME_TIMEOUT_US != 80000ULL || V23_FRAME_WALL_TIMEOUT_US < 400000ULL) {
            fprintf(stderr, "FAIL Issue #14 timeout constants out of expected range\n");
            fails++;
        }

        /* 14a. 冷启动顶层死循环必须报「加载编译超时 (>1000ms...)」，绝不与单帧 >80ms 混用误导文案 */
        {
            mock_rec_t rec; memset(&rec, 0, sizeof(rec));
            v23_draw_ops_t ops = make_ops(&rec);
            v23_sandbox_t sb;
            v23_sandbox_init(&sb, &ops);
            const char *load_loop = "while(true){}\nconst THEME={id:'x'}; function render(){}\n";
            int lrc = v23_sandbox_load_code(&sb, "load_loop.js", load_loop, strlen(load_loop));
            if (lrc == 0 || sb.guard.timed_out != 1 || sb.guard.phase != V23_PHASE_LOAD ||
                strstr(sb.last_err, "加载") == NULL || strstr(sb.last_err, ">1000ms") == NULL ||
                strstr(sb.last_err, "单帧") != NULL || strstr(sb.last_err, ">80ms") != NULL) {
                fprintf(stderr, "FAIL Issue #14 load timeout distinct message: rc=%d to=%d ph=%d err='%s'\n",
                        lrc, sb.guard.timed_out, sb.guard.phase, sb.last_err);
                fails++;
            }
            v23_sandbox_destroy(&sb);
        }

        /* 14b. 模拟原厂 5.000s 高优进程抢占 150ms（挂钟 >80ms，但线程 CPU <50ms）：
         *      回调内 nanosleep(150ms) 后继续执行 >15000 次 JS 迭代必触发 QuickJS interrupt_cb，绝不能误杀！ */
        {
            uint64_t cpu_probe = 0;
            if (v23_thread_cpu_us(&cpu_probe)) {
                mock_rec_t rec; memset(&rec, 0, sizeof(rec));
                rec.sleep_ms_on_clear = 150;
                v23_draw_ops_t ops = make_ops(&rec);
                v23_sandbox_t sb;
                v23_sandbox_init(&sb, &ops);
                const char *preempt_js =
                    "const THEME={id:'preempt_ok',name:'抗抢占验证'};\n"
                    "function render(ctx, bus) {\n"
                    "  ctx.clear(0,0,0,1);\n"
                    "  var s = 0; for (var i = 0; i < 20000; i++) s += (i & 3);\n"
                    "  ctx.text(String(s), 100, 100);\n"
                    "}\n";
                v23_bus_t bus = make_bus(1, 0);
                uint64_t out_us = 0;
                if (v23_sandbox_load_code(&sb, "preempt_ok.js", preempt_js, strlen(preempt_js)) != 0 ||
                    v23_sandbox_render_frame(&sb, &bus, &out_us, NULL) != 0 ||
                    sb.guard.timed_out != 0 ||
                    sb.guard.last_wall_us < 140000ULL ||
                    sb.guard.last_cpu_us >= 80000ULL ||
                    out_us >= 80000ULL) {
                    fprintf(stderr, "FAIL Issue #14 preemption immunity: to=%d wall=%llu cpu=%llu out=%llu err='%s'\n",
                            sb.guard.timed_out, (unsigned long long)sb.guard.last_wall_us,
                            (unsigned long long)sb.guard.last_cpu_us, (unsigned long long)out_us, sb.last_err);
                    fails++;
                }
                v23_sandbox_destroy(&sb);

                /* 14c. 挂钟硬兜底上限（>500ms 阻塞后进入 JS 迭代）：必须触发 timed_out=2 并输出挂钟超时文案 */
                memset(&rec, 0, sizeof(rec));
                rec.sleep_ms_on_clear = 530;
                v23_draw_ops_t ops2 = make_ops(&rec);
                v23_sandbox_init(&sb, &ops2);
                if (v23_sandbox_load_code(&sb, "wall_cap.js", preempt_js, strlen(preempt_js)) != 0 ||
                    v23_sandbox_render_frame(&sb, &bus, NULL, NULL) == 0 ||
                    sb.guard.timed_out != 2 ||
                    strstr(sb.last_err, "挂钟超时") == NULL || strstr(sb.last_err, ">500ms") == NULL) {
                    fprintf(stderr, "FAIL Issue #14 wall-cap fallback: to=%d wall=%llu cpu=%llu err='%s'\n",
                            sb.guard.timed_out, (unsigned long long)sb.guard.last_wall_us,
                            (unsigned long long)sb.guard.last_cpu_us, sb.last_err);
                    fails++;
                }
                v23_sandbox_destroy(&sb);
            }
        }
    }

    /* 15. v25.0: bus.heading / ready.heading / ready.incline + persistent bus + vinyl_music_theme.js zero play/pause blur flicker */
    {
        mock_rec_t rec; memset(&rec, 0, sizeof(rec));
        v23_draw_ops_t ops = make_ops(&rec);
        v23_sandbox_t sb;
        v23_sandbox_init(&sb, &ops);
        const char *hdg_js =
            "const THEME = { id:'hdg_test', name:'航向测试' };\n"
            "function render(ctx, bus) {\n"
            "  ctx.clear(0,0,0,1);\n"
            "  ctx.text(Math.round(bus.heading) + '|' + (bus.ready.heading?1:0) + '|' + (bus.ready.incline?1:0), 100, 100);\n"
            "}\n";
        if (v23_sandbox_load_code(&sb, "hdg_test.js", hdg_js, strlen(hdg_js)) != 0) {
            fprintf(stderr, "FAIL v25 heading load: %s\n", sb.last_err);
            fails++;
        } else {
            v23_bus_t bus = make_bus(1, 0);
            bus.heading = 284.0;
            bus.ready_heading = 1;
            bus.ready_incline = 0;
            for (int f = 0; f < 30; f++) {
                bus.heading = (double)((284 + f) % 360);
                if (v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0) {
                    fprintf(stderr, "FAIL v25 persistent bus frame %d: %s\n", f, sb.last_err);
                    fails++;
                    break;
                }
            }
            if (strcmp(rec.last_text, "313|1|0") != 0) {
                fprintf(stderr, "FAIL v25 heading bus mismatch: got '%s'\n", rec.last_text);
                fails++;
            }
        }
        v23_sandbox_destroy(&sb);

        /* 验证公开版黑胶皮肤播放/暂停毛玻璃亮度恒定无闪烁 */
        FILE *vf = fopen("tools/preview/vinyl_music_theme.js", "rb");
        if (!vf) {
            fprintf(stderr, "FAIL v25 missing tools/preview/vinyl_music_theme.js\n");
            fails++;
        } else {
            fseek(vf, 0, SEEK_END);
            long vsz = ftell(vf);
            fseek(vf, 0, SEEK_SET);
            char *vcode = (char *)malloc((size_t)vsz + 1u);
            if (!vcode || fread(vcode, 1, (size_t)vsz, vf) != (size_t)vsz) {
                fprintf(stderr, "FAIL v25 read vinyl_music_theme.js\n");
                fails++;
            } else {
                vcode[vsz] = '\0';
                memset(&rec, 0, sizeof(rec));
                v23_sandbox_init(&sb, &ops);
                if (v23_sandbox_load_code(&sb, "vinyl_music_theme.js", vcode, (size_t)vsz) != 0 || sb.entry_count != 2) {
                    fprintf(stderr, "FAIL v25 vinyl load: cnt=%d err='%s'\n", sb.entry_count, sb.last_err);
                    fails++;
                } else {
                    v23_bus_t bus = make_bus(1, 0);
                    bus.media_active = 1;
                    bus.media_has_cover = 1;
                    bus.media_playing = 1;
                    bus.media_pos_ms = 42000;
                    bus.media_dur_ms = 210000;
                    snprintf(bus.media_title, sizeof(bus.media_title), "晴天");
                    snprintf(bus.media_artist, sizeof(bus.media_artist), "周杰伦");
                    /* 切到主题 2 (vinyl_music) */
                    sb.active_idx = 1;
                    if (v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0) {
                        fprintf(stderr, "FAIL v25 vinyl playing render: %s\n", sb.last_err);
                        fails++;
                    }
                    float play_darken = rec.last_blur_darken;
                    float play_vig    = rec.last_blur_vignette;
                    float play_calpha = rec.last_cover_alpha;

                    bus.media_playing = 0;
                    if (v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0) {
                        fprintf(stderr, "FAIL v25 vinyl paused render: %s\n", sb.last_err);
                        fails++;
                    }
                    if (rec.cover_blur_n < 2 || rec.cover_n < 2 ||
                        fabsf(rec.last_blur_darken - play_darken) > 1e-4f ||
                        fabsf(rec.last_blur_vignette - play_vig) > 1e-4f ||
                        fabsf(rec.last_cover_alpha - play_calpha) > 1e-4f) {
                        fprintf(stderr, "FAIL v25 vinyl play/pause blur flicker: blur=%d cov=%d play(%.2f,%.2f,%.2f) vs pause(%.2f,%.2f,%.2f)\n",
                                rec.cover_blur_n, rec.cover_n,
                                play_darken, play_vig, play_calpha,
                                rec.last_blur_darken, rec.last_blur_vignette, rec.last_cover_alpha);
                        fails++;
                    }
                }
                v23_sandbox_destroy(&sb);
            }
            free(vcode);
            fclose(vf);
        }
    }

    /* 16. v25.0 Ultra 双主题大字皮肤 (tools/preview/ultra_dual_theme.js): 双主题 + ≥24px 大字 + 0 闪烁 + 30 帧旋转无泄漏 */
    {
        FILE *uf = fopen("tools/preview/ultra_dual_theme.js", "rb");
        if (!uf) {
            fprintf(stderr, "FAIL v25 missing tools/preview/ultra_dual_theme.js\n");
            fails++;
        } else {
            fseek(uf, 0, SEEK_END);
            long usz = ftell(uf);
            fseek(uf, 0, SEEK_SET);
            char *ucode = (usz > 0) ? (char *)malloc((size_t)usz + 1u) : NULL;
            if (!ucode || fread(ucode, 1, (size_t)usz, uf) != (size_t)usz) {
                fprintf(stderr, "FAIL v25 read ultra_dual_theme.js\n");
                fails++;
            } else {
                ucode[usz] = '\0';
                mock_rec_t rec; memset(&rec, 0, sizeof(rec));
                v23_draw_ops_t ops = make_ops(&rec);
                v23_sandbox_t sb;
                v23_sandbox_init(&sb, &ops);
                if (v23_sandbox_load_code(&sb, "ultra_dual_theme.js", ucode, (size_t)usz) != 0 ||
                    sb.entry_count != 2 ||
                    strcmp(sb.metas[0].id, "ultra_nav_big") != 0 ||
                    strcmp(sb.metas[1].id, "ultra_vinyl_music") != 0) {
                    fprintf(stderr, "FAIL v25 ultra load: cnt=%d id0='%s' id1='%s' err='%s'\n",
                            sb.entry_count, sb.metas[0].id, sb.metas[1].id, sb.last_err);
                    fails++;
                } else {
                    /* 16a. 主题 1 (ultra_nav_big): CarPlay 地图 + 断流仪表 + 导航卡互斥 */
                    v23_bus_t bus = make_bus(1, 0);
                    bus.sys_dt = 1.0 / 30.0;
                    sb.active_idx = 0;
                    if (v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0 ||
                        rec.map_n != 1 || rec.dash_left_n != 1 || rec.dash_right_n != 0 || rec.nav_right_n != 1) {
                        fprintf(stderr, "FAIL v25 ultra_nav_big live: map=%d dashL=%d dashR=%d navR=%d err='%s'\n",
                                rec.map_n, rec.dash_left_n, rec.dash_right_n, rec.nav_right_n, sb.last_err);
                        fails++;
                    }
                    bus.sys_map_live = 0;
                    bus.nav_live = 0;
                    rec.has_arc_bounds = 0;
                    if (v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0 || rec.arc_n < 2 ||
                        !rec.has_arc_bounds || rec.min_arc_top < 200.0f || rec.max_arc_bot > 508.0f) {
                        fprintf(stderr, "FAIL v25 ultra_nav_big idle safe zone: arc=%d top=%.1f bot=%.1f err='%s'\n",
                                rec.arc_n, rec.min_arc_top, rec.max_arc_bot, sb.last_err);
                        fails++;
                    }

                    /* 16b. 主题 2 (ultra_vinyl_music): 待机 + 播放/暂停零闪烁 + 导航左卡按需弹出 + 30 帧旋转 */
                    memset(&rec, 0, sizeof(rec));
                    sb.active_idx = 1;
                    bus.sys_map_live = 1;
                    bus.nav_live = 0;
                    bus.media_active = 0; bus.media_playing = 0; bus.media_has_cover = 0;
                    bus.media_title[0] = '\0'; bus.media_artist[0] = '\0';
                    if (v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0 || rec.dash_n != 0 || rec.nav_n != 0) {
                        fprintf(stderr, "FAIL v25 ultra_vinyl idle: dash=%d nav=%d err='%s'\n", rec.dash_n, rec.nav_n, sb.last_err);
                        fails++;
                    }

                    bus.media_active = 1;
                    bus.media_has_cover = 1;
                    bus.media_playing = 1;
                    bus.media_pos_ms = 65000;
                    bus.media_dur_ms = 210000;
                    snprintf(bus.media_title, sizeof(bus.media_title), "晴天");
                    snprintf(bus.media_artist, sizeof(bus.media_artist), "周杰伦");
                    snprintf(bus.media_app, sizeof(bus.media_app), "Apple Music");
                    for (int f = 0; f < 30; f++) {
                        bus.sys_time += bus.sys_dt;
                        bus.media_pos_ms += 33.0;
                        bus.nav_live = (f >= 20) ? 1 : 0;
                        if (v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0) {
                            fprintf(stderr, "FAIL v25 ultra_vinyl frame %d: %s\n", f, sb.last_err);
                            fails++;
                            break;
                        }
                    }
                    float play_darken = rec.last_blur_darken;
                    float play_vig    = rec.last_blur_vignette;
                    float play_calpha = rec.last_cover_alpha;

                    bus.media_playing = 0;
                    if (v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0) {
                        fprintf(stderr, "FAIL v25 ultra_vinyl paused render: %s\n", sb.last_err);
                        fails++;
                    }
                    if (rec.dash_n != 0 || rec.nav_left_n < 10 || rec.cover_blur_n < 31 || rec.cover_n < 31 ||
                        rec.media_text_n < 60 || rec.min_font_size < 24.0f ||
                        fabsf(rec.last_blur_darken - play_darken) > 1e-4f ||
                        fabsf(rec.last_blur_vignette - play_vig) > 1e-4f ||
                        fabsf(rec.last_cover_alpha - play_calpha) > 1e-4f) {
                        fprintf(stderr, "FAIL v25 ultra_vinyl invariants: dash=%d navL=%d blur=%d cov=%d mtext=%d minFont=%.1f play(%.2f,%.2f,%.2f) pause(%.2f,%.2f,%.2f)\n",
                                rec.dash_n, rec.nav_left_n, rec.cover_blur_n, rec.cover_n, rec.media_text_n, rec.min_font_size,
                                play_darken, play_vig, play_calpha,
                                rec.last_blur_darken, rec.last_blur_vignette, rec.last_cover_alpha);
                        fails++;
                    }

                    /* #32: 切歌首帧记忆歌名 + ±3s 时长抖动容错 + 滚动歌词副行切「歌名 — 歌手」 */
                    bus.media_playing = 1;
                    bus.media_dur_ms = 212000; /* +2s 抖动仍属同一首歌，不应清掉歌名记忆 */
                    snprintf(bus.media_title, sizeof(bus.media_title), "故事的小黄花 从出生那年就飘着");
                    if (v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0 ||
                        strcmp(rec.last_media_text[0], "故事的小黄花 从出生那年就飘着") != 0 ||
                        strcmp(rec.last_media_text[1], "晴天 — 周杰伦") != 0) {
                        fprintf(stderr, "FAIL #32 ultra_vinyl lyric subtitle: slot0='%s' slot1='%s' err='%s'\n",
                                rec.last_media_text[0], rec.last_media_text[1], sb.last_err);
                        fails++;
                    }
                    /* 切新歌（时长差 >3s）：重置歌名记忆，首帧副行回退歌手 · 专辑 */
                    bus.media_dur_ms = 260000;
                    snprintf(bus.media_title, sizeof(bus.media_title), "稻香");
                    snprintf(bus.media_album, sizeof(bus.media_album), "魔杰座");
                    if (v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0 ||
                        strcmp(rec.last_media_text[0], "稻香") != 0 ||
                        strcmp(rec.last_media_text[1], "周杰伦 · 魔杰座") != 0) {
                        fprintf(stderr, "FAIL #32 ultra_vinyl new-track reset: slot0='%s' slot1='%s'\n",
                                rec.last_media_text[0], rec.last_media_text[1]);
                        fails++;
                    }
                    /* 新歌随后进滚动歌词：副行切为「稻香 — 周杰伦」 */
                    bus.media_dur_ms = 258000; /* -2s 抖动容错 */
                    snprintf(bus.media_title, sizeof(bus.media_title), "对这个世界如果你有太多的抱怨");
                    if (v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0 ||
                        strcmp(rec.last_media_text[1], "稻香 — 周杰伦") != 0) {
                        fprintf(stderr, "FAIL #32 ultra_vinyl new-track lyric subtitle: slot1='%s'\n",
                                rec.last_media_text[1]);
                        fails++;
                    }
                }
                v23_sandbox_destroy(&sb);
            }
            free(ucode);
            fclose(uf);
        }

        /* 同步核验独立 vinyl_music_theme.js 滚动歌词副行「歌名 — 歌手」与 ±3s 时长抖动容错 */
        FILE *vf = fopen("tools/preview/vinyl_music_theme.js", "rb");
        if (!vf) {
            fprintf(stderr, "FAIL missing tools/preview/vinyl_music_theme.js\n");
            fails++;
        } else {
            fseek(vf, 0, SEEK_END);
            long vsz = ftell(vf);
            fseek(vf, 0, SEEK_SET);
            char *vcode = (char *)malloc((size_t)vsz + 1);
            if (vcode && vsz > 0 && fread(vcode, 1, (size_t)vsz, vf) == (size_t)vsz) {
                vcode[vsz] = '\0';
                mock_rec_t rec;
                memset(&rec, 0, sizeof(rec));
                v23_draw_ops_t ops = make_ops(&rec);
                v23_sandbox_t sb;
                v23_sandbox_init(&sb, &ops);
                if (v23_sandbox_load_code(&sb, "vinyl_music_theme.js", vcode, (size_t)vsz) != 0) {
                    fprintf(stderr, "FAIL load vinyl_music_theme.js: %s\n", sb.last_err);
                    fails++;
                } else {
                    v23_bus_t bus = make_bus(0, 0);
                    sb.active_idx = 1; /* vinyl_music */
                    bus.sys_dt = 0.033; bus.media_active = 1; bus.media_playing = 1; bus.media_has_cover = 1;
                    bus.media_pos_ms = 5000; bus.media_dur_ms = 240000;
                    snprintf(bus.media_title, sizeof(bus.media_title), "七里香");
                    snprintf(bus.media_artist, sizeof(bus.media_artist), "周杰伦");
                    snprintf(bus.media_album, sizeof(bus.media_album), "七里香");
                    if (v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0 ||
                        strcmp(rec.last_media_text[0], "七里香") != 0) {
                        fprintf(stderr, "FAIL #32 vinyl first frame: slot0='%s' err='%s'\n",
                                rec.last_media_text[0], sb.last_err);
                        fails++;
                    }
                    bus.media_dur_ms = 242500; /* +2.5s 抖动 */
                    snprintf(bus.media_title, sizeof(bus.media_title), "窗外的麻雀 在电线杆上多嘴");
                    if (v23_sandbox_render_frame(&sb, &bus, NULL, NULL) != 0 ||
                        strcmp(rec.last_media_text[0], "窗外的麻雀 在电线杆上多嘴") != 0 ||
                        strcmp(rec.last_media_text[1], "七里香 — 周杰伦") != 0) {
                        fprintf(stderr, "FAIL #32 vinyl lyric subtitle: slot0='%s' slot1='%s'\n",
                                rec.last_media_text[0], rec.last_media_text[1]);
                        fails++;
                    }
                }
                v23_sandbox_destroy(&sb);
            }
            free(vcode);
            fclose(vf);
        }
    }

    /* 17. v25.5 [A-P2-9]: gearbox <-40 过滤与 cons <1000 哨兵防御 */
    {
        int rdy = -1;
        double gb_neg50 = v23_sanitize_gearbox(-50.0, &rdy);
        if (rdy != 0 || gb_neg50 != 0.0) { fprintf(stderr, "FAIL gearbox -50 filter: rdy=%d v=%.1f\n", rdy, gb_neg50); fails++; }
        double gb_neg999 = v23_sanitize_gearbox(-999.0, &rdy);
        if (rdy != 0 || gb_neg999 != 0.0) { fprintf(stderr, "FAIL gearbox -999 filter\n"); fails++; }
        double gb_nan = v23_sanitize_gearbox(NAN, &rdy);
        if (rdy != 0 || gb_nan != 0.0) { fprintf(stderr, "FAIL gearbox NaN filter\n"); fails++; }
        double gb_neg40 = v23_sanitize_gearbox(-40.0, &rdy);
        if (rdy != 1 || fabs(gb_neg40 - (-40.0)) > 1e-6) { fprintf(stderr, "FAIL gearbox -40 edge\n"); fails++; }
        double gb_85 = v23_sanitize_gearbox(85.0, &rdy);
        if (rdy != 1 || fabs(gb_85 - 85.0) > 1e-6) { fprintf(stderr, "FAIL gearbox 85 valid\n"); fails++; }

        double c_32770 = v23_sanitize_cons(32770.0, &rdy);
        if (rdy != 0 || c_32770 != 0.0) { fprintf(stderr, "FAIL cons 32770 filter\n"); fails++; }
        double c_1000 = v23_sanitize_cons(1000.0, &rdy);
        if (rdy != 0 || c_1000 != 0.0) { fprintf(stderr, "FAIL cons 1000 filter\n"); fails++; }
        double c_neg = v23_sanitize_cons(-1.0, &rdy);
        if (rdy != 0 || c_neg != 0.0) { fprintf(stderr, "FAIL cons -1 filter\n"); fails++; }
        double c_nan = v23_sanitize_cons(NAN, &rdy);
        if (rdy != 0 || c_nan != 0.0) { fprintf(stderr, "FAIL cons NaN filter\n"); fails++; }
        double c_ok = v23_sanitize_cons(9.4, &rdy);
        if (rdy != 1 || fabs(c_ok - 9.4) > 1e-6) { fprintf(stderr, "FAIL cons 9.4 valid\n"); fails++; }
    }

    if (fails == 0) printf("test_v23_theme: ALL PASSED (17 ctx ops + 3 media ops + rotationDeg + 7 fuses + Issue#14 load/CPU-preemption/wall-cap + v25 heading/persistent-bus/vinyl+ultra-no-flicker + v25.5 safe-ring/gearbox/cons)\n");
    return fails;
}
