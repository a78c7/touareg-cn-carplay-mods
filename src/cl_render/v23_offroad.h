/*
 * v23_offroad.h — 途锐 MH2p 纯 C 全天候纯黑原厂风 HUD 越野仪表（1:1 拍板定稿 + 实战专业增强）
 *
 * 布局严格守死原车 FPK 1920x639 安全区（y=200..508，全屏字号 >= 24px），全天候纯黑微中心暗光背景（无白底 / 无卡片框）：
 *   - 顶部中央 (y=200..272): 放大 18% 纯俯仰双轮斜坡蓝光激光线 + 车头蓝箭头 + 48px 大字坡度（无指南针）
 *       * 超温保命告警（平时彻底隐藏）：波箱>=120°C / 机油>=125°C / 水温>=108°C 时顶部弹出高对比实心红底白字强告警条
 *   - 左右对称原厂折耳括号弧 (lcx=928 / rcx=992, R=235, cy=394) + 13 档对称竖梯刻度 + 一高一低联动蓝光激光横线
 *       * 侧倾文字与 60px 度数永远固定在右侧锚点 (x=1360, cy=394) 绝不左右/上下乱跳，左侧彻底留白
 *   - 正中央 C 位 (cx=960, ccy=376): 途锐 1.60:1 修长比例 H 型机械四驱骨架 + 中下香槟钛金托森中央差速器（零文字标注）
 *       + 4 只修长圆角轮胎（前轮实时转向修复极性 -steer_deg*0.075 / 空转琥珀脉冲 / 低压红脉冲）+ 四角 34px 胎压
 *       + 骨架正下方安全区动态浮现 EDS/ESP/HDC/打滑状态词（平时隐藏）或极简「前轮回正 / 左转 X° / 右转 X°」微标
 *   - 最左翼 (x=72): 波箱油温 / 机油温度 / 海拔高度 3 项硬核越野真数据（超温翻红，冷车机油 <50°C 显 --）
 *   - 最右翼 (x=1674..1848): 原厂直觉 +2 / +1 / 0 / -1 / -2 底盘高度蓝光标尺 + 升降目标挡琥珀呼吸闪烁横线（无空悬降级四轮车速）
 *
 * SPDX-License-Identifier: CC-BY-NC-SA-4.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Derived from fifthBro/mh2p-cluster; licensed under CC BY-NC-SA 4.0
 * (see docs/licenses/CC-BY-NC-SA-4.0.md and docs/licenses/THIRD_PARTY_NOTICES.md)
 * FREE & OPEN SOURCE — STRICTLY PROHIBITED FOR COMMERCIAL SALE.
 */
#ifndef V23_OFFROAD_H
#define V23_OFFROAD_H

#ifdef USE_DASH

typedef struct {
    float sm_roll, sm_pitch, sm_steer, sm_hdg, sm_gx, sm_gy;
    int   inited;
    int   sm_hdg_inited;
} v23_off_state_t;

/* 倾角有效判定（与 v23_gles.c:2645 严格一致：即使 incok==1，若 roll/pitch 全 NaN 也必须降级而非假 0°） */
static inline int v23_off_has_incline(const dash_vals_t *raw) {
    return (raw->incok != 0) && (!DASH_NAN(raw->roll) || !DASH_NAN(raw->pitch));
}

/* 越野航向角最短圆弧平滑（首次有效直接锚定，杜绝首进越野页从 0° 甩动） */
static inline void v23_off_step_heading(v23_off_state_t *st, float raw_hdg, float alpha) {
    if (DASH_NAN(raw_hdg)) return;
    float h = (float)nav_fmod((double)raw_hdg, 360.0);
    if (h < 0.0f) h += 360.0f;
    if (!st->sm_hdg_inited) {
        st->sm_hdg = h;
        st->sm_hdg_inited = 1;
        return;
    }
    float dh = h - st->sm_hdg;
    if (dh > 180.0f) dh -= 360.0f;
    else if (dh < -180.0f) dh += 360.0f;
    st->sm_hdg += dh * alpha;
    if (st->sm_hdg < 0.0f) st->sm_hdg += 360.0f;
    else if (st->sm_hdg >= 360.0f) st->sm_hdg -= 360.0f;
}

#ifndef V23_OFFROAD_STATE_ONLY

static v23_off_state_t g_v23_off_state;

static inline v23_rgba_t v23_off_col(int r, int g, int b, float a) {
    v23_rgba_t c = { (float)r / 255.0f, (float)g / 255.0f, (float)b / 255.0f, a, 1 };
    return c;
}

static inline v23_rgba_t v23_off_none(void) {
    v23_rgba_t c = { 0.0f, 0.0f, 0.0f, 0.0f, 0 };
    return c;
}

static void v23_off_txt(v23_gl_ctx_t *gc, const char *s, float x, float y, float sz, int bold,
                        int align, int baseline, float max_w, v23_rgba_t col) {
    if (!s || !s[0]) return;
    v23_text_opts_t to;
    memset(&to, 0, sizeof(to));
    to.size = sz;
    to.bold = bold;
    to.align = align;
    to.baseline = baseline;
    to.max_width = max_w;
    to.color = col;
    v23_op_text(gc, s, x, y, &to);
}

/* 量测字形真实排布像素宽，用于数字与紧邻单位（°C / m）精准衔接 */
static float v23_off_measure_txt(v23_gl_ctx_t *gc, const char *s, float sz, int bold) {
    if (!s || !s[0] || !gc->atlas.inited) return 0.0f;
    int px = (int)(sz + 0.5f);
    float w = 0.0f;
    const char *p = s;
    uint32_t cp;
    while ((cp = nav_utf8_next(&p)) != 0) {
        const v23_aglyph_t *g = v23_atlas_get(gc, cp, px, bold);
        if (g) w += (float)g->adv;
    }
    return w;
}

/* 纯黑微中心暗光无缝背景（1:1 复刻 radialGradient cx=50% cy=56% r=54%：#131A26 -> #080B11 -> #040508） */
static void v23_off_draw_bg(v23_gl_ctx_t *gc) {
    v23_rgba_t c_edge = v23_off_col(4,  5,  8,  1.00f);
    v23_rgba_t c_mid  = v23_off_col(8,  11, 17, 1.00f);
    v23_rgba_t c_ctr  = v23_off_col(19, 26, 38, 1.00f);

    v23_op_clear(gc, c_edge.r, c_edge.g, c_edge.b, 1.0f);

    const float ww = (float)gc->win_w;
    const float wh = (float)gc->win_h;
    const float cx = ww * 0.50f;
    const float cy = wh * 0.56f;
    const float rx1 = ww * 0.54f * 0.65f;
    const float ry1 = wh * 0.54f * 0.65f;
    const float rx2 = ww * 0.54f;
    const float ry2 = wh * 0.54f;

    const int SEGS = 36;
    const float TWO_PI = 6.283185307f;
    float verts[36 * 9 * 6];
    int nv = 0;

    for (int i = 0; i < SEGS; i++) {
        float a0 = TWO_PI * (float)i / (float)SEGS;
        float a1 = TWO_PI * (float)(i + 1) / (float)SEGS;
        float c0 = nav_cosf(a0), s0 = nav_sinf(a0);
        float c1 = nav_cosf(a1), s1 = nav_sinf(a1);

        float x10 = cx + c0 * rx1, y10 = cy + s0 * ry1;
        float x11 = cx + c1 * rx1, y11 = cy + s1 * ry1;
        float x20 = cx + c0 * rx2, y20 = cy + s0 * ry2;
        float x21 = cx + c1 * rx2, y21 = cy + s1 * ry2;

        v23_push_v(verts, &nv, cx,  cy,  ww, wh, c_ctr);
        v23_push_v(verts, &nv, x10, y10, ww, wh, c_mid);
        v23_push_v(verts, &nv, x11, y11, ww, wh, c_mid);

        v23_push_v(verts, &nv, x10, y10, ww, wh, c_mid);
        v23_push_v(verts, &nv, x20, y20, ww, wh, c_edge);
        v23_push_v(verts, &nv, x21, y21, ww, wh, c_edge);

        v23_push_v(verts, &nv, x10, y10, ww, wh, c_mid);
        v23_push_v(verts, &nv, x21, y21, ww, wh, c_edge);
        v23_push_v(verts, &nv, x11, y11, ww, wh, c_mid);
    }
    v23_draw_solid_tris(gc, verts, nv);
}

/* 原厂多通道发光激光线（支持整体亮度系数 alpha_scale，用于凸显下沉侧或呼吸闪烁） */
static void v23_off_laser_line(v23_gl_ctx_t *gc, float x1, float y1, float x2, float y2,
                               v23_rgba_t beam, v23_rgba_t core, float lw, float fil_lw,
                               float fil_x1, float fil_y1, float fil_x2, float fil_y2,
                               int round_cap, float alpha_scale) {
    v23_rgba_t g1 = beam; g1.a = 0.14f * alpha_scale;
    v23_rgba_t g2 = beam; g2.a = 0.28f * alpha_scale;
    v23_rgba_t bm = beam; bm.a = beam.a * alpha_scale;
    v23_rgba_t cr = core; cr.a = core.a * alpha_scale;

    v23_line_opts_t lo1 = { g1, v23_off_none(), lw + 9.5f, 0.0f, 0 };
    v23_line_opts_t lo2 = { g2, v23_off_none(), lw + 4.5f, 0.0f, 0 };
    v23_line_opts_t lo3 = { bm, v23_off_none(), lw, 0.0f, 0 };
    v23_op_line(gc, x1, y1, x2, y2, &lo1);
    v23_op_line(gc, x1, y1, x2, y2, &lo2);
    v23_op_line(gc, x1, y1, x2, y2, &lo3);
    if (round_cap && lw >= 3.0f) {
        v23_circle_opts_t co = { bm, v23_off_none(), v23_off_none(), 0.0f, 0.0f };
        v23_op_circle(gc, x1, y1, lw * 0.5f, &co);
        v23_op_circle(gc, x2, y2, lw * 0.5f, &co);
    }
    if (fil_lw > 0.2f) {
        v23_line_opts_t lof = { cr, v23_off_none(), fil_lw, 0.0f, 0 };
        v23_op_line(gc, fil_x1, fil_y1, fil_x2, fil_y2, &lof);
    }
}

/* 围绕 (cx, cy) 旋转的严格凸 20 顶点圆角矩形（精致修长圆角轮胎，20 <= V23_MAX_POLY_PTS=64） */
static void v23_off_rot_rrect(v23_gl_ctx_t *gc, float cx, float cy, float deg,
                              float hw, float hh, float rad,
                              v23_rgba_t fill, v23_rgba_t stroke, float sw) {
    if (rad > hw) rad = hw;
    if (rad > hh) rad = hh;
    float a = deg * 0.0174532925f;
    float ca = nav_cosf(a), sa = nav_sinf(a);

    const float ccx[4] = {  hw - rad, -(hw - rad), -(hw - rad),  hw - rad };
    const float ccy[4] = {  hh - rad,   hh - rad,  -(hh - rad), -(hh - rad) };
    const float ang0[4] = { 0.0f, 1.57079633f, 3.14159265f, 4.71238898f };

    float pts[20 * 2];
    int idx = 0;
    for (int corner = 0; corner < 4; corner++) {
        for (int k = 0; k < 5; k++) {
            float th = ang0[corner] + 1.57079633f * ((float)k / 4.0f);
            float lx = ccx[corner] + nav_cosf(th) * rad;
            float ly = ccy[corner] + nav_sinf(th) * rad;
            pts[idx * 2]     = cx + lx * ca - ly * sa;
            pts[idx * 2 + 1] = cy + lx * sa + ly * ca;
            idx++;
        }
    }
    v23_circle_opts_t co;
    memset(&co, 0, sizeof(co));
    co.fill = fill;
    co.stroke = stroke;
    co.line_width = sw;
    v23_op_poly(gc, pts, 20, &co);
}

static void v23_off_pill(v23_gl_ctx_t *gc, float x, float y, float w, float h, float rad,
                         v23_rgba_t fill, v23_rgba_t stroke, float sw) {
    v23_rect_opts_t ro;
    memset(&ro, 0, sizeof(ro));
    ro.fill = fill;
    ro.stroke = stroke;
    ro.line_width = sw;
    ro.radius = rad;
    v23_op_rect(gc, x, y, w, h, &ro);
}

static const char *v23_off_heading_dir(int deg) {
    static const char *dirs[8] = { "正北", "东北", "正东", "东南", "正南", "西南", "正西", "西北" };
    int idx = ((deg + 22) % 360) / 45;
    if (idx < 0 || idx > 7) idx = 0;
    return dirs[idx];
}

/* 按倾角安全阈值返回激光蓝 / 琥珀 / 红双层配色（灰字提亮至 #9AA8BC 确保日照清晰） */
static void v23_off_angle_colors(float abs_deg, float rsw, float rhw,
                                 v23_rgba_t *beam_out, v23_rgba_t *core_out,
                                 v23_rgba_t *txt_out, v23_rgba_t *lbl_out) {
    if (abs_deg >= rhw) {
        *beam_out = v23_off_col(239, 68,  68,  1.00f);
        *core_out = v23_off_col(252, 165, 165, 1.00f);
        *txt_out  = v23_off_col(239, 68,  68,  1.00f);
        *lbl_out  = v23_off_col(248, 113, 113, 1.00f);
    } else if (abs_deg >= rsw) {
        *beam_out = v23_off_col(245, 158, 11,  1.00f);
        *core_out = v23_off_col(253, 230, 138, 1.00f);
        *txt_out  = v23_off_col(245, 158, 11,  1.00f);
        *lbl_out  = v23_off_col(251, 191, 36,  1.00f);
    } else {
        *beam_out = v23_off_col(43,  127, 255, 1.00f); /* #2B7FFF */
        *core_out = v23_off_col(124, 196, 255, 1.00f); /* #7CC4FF */
        *txt_out  = v23_off_col(244, 247, 251, 1.00f); /* #F4F7FB */
        *lbl_out  = v23_off_col(154, 168, 188, 1.00f); /* #9AA8BC */
    }
}

/* 计算 4 轮轮速中位数，检出真实打滑/空转轮（绝不虚构四驱扭矩分配） */
static void v23_off_detect_slip(const dash_vals_t *raw, int slip_out[4]) {
    slip_out[0] = slip_out[1] = slip_out[2] = slip_out[3] = 0;
    float w[4] = { raw->wfl, raw->wfr, raw->wrl, raw->wrr };
    float okv[4];
    int n = 0;
    for (int i = 0; i < 4; i++) {
        if (!DASH_NAN(w[i]) && w[i] >= 0.0f && w[i] < 350.0f) okv[n++] = w[i];
    }
    if (n < 3) return;
    for (int i = 1; i < n; i++) {
        float key = okv[i];
        int j = i - 1;
        while (j >= 0 && okv[j] > key) { okv[j + 1] = okv[j]; j--; }
        okv[j + 1] = key;
    }
    float med = (n == 4) ? (0.5f * (okv[1] + okv[2])) : okv[1];
    if (med < 2.5f) return;
    float thresh = med * 0.14f;
    if (thresh < 2.8f) thresh = 2.8f;
    for (int i = 0; i < 4; i++) {
        if (!DASH_NAN(w[i]) && nav_fabsf(w[i] - med) > thresh) {
            slip_out[i] = 1;
        }
    }
}

/* 检测波箱(>=120°C) / 机油(>=125°C) / 冷却液(>=108°C) 超温紧急告警 */
static int v23_off_check_overheat(const dash_vals_t *raw, char *msg, size_t cap) {
    if (raw->gbt != -999 && raw->gbt >= 120 && raw->gbt < 220) {
        snprintf(msg, cap, "波箱高温 %d°C!", raw->gbt);
        return 1;
    }
    if (raw->oil != -999 && raw->oil >= 125 && raw->oil < 220) {
        snprintf(msg, cap, "机油高温 %d°C!", raw->oil);
        return 1;
    }
    if (raw->cool != -999 && raw->cool >= 108 && raw->cool < 220) {
        snprintf(msg, cap, "水温过高 %d°C!", raw->cool);
        return 1;
    }
    return 0;
}

/* ==================== 1. 顶部中央：放大 18% 纯俯仰斜坡蓝光激光线（超温时弹出实心红底强告警条） ==================== */
static void v23_off_draw_pitch_top(v23_gl_ctx_t *gc, const dash_vals_t *raw, const v23_off_state_t *st, double sim_t) {
    /* 优先判断超温保命告警条（平时 0 存在感；触发时占据顶部安全区正中，绝不遮挡核心四驱骨架） */
    char hot_msg[48];
    if (v23_off_check_overheat(raw, hot_msg, sizeof(hot_msg))) {
        float pulse = 0.78f + 0.22f * nav_sinf((float)sim_t * 9.0f);
        v23_rgba_t bg  = v23_off_col(220, 38,  38,  0.96f);
        v23_rgba_t stc = v23_off_col(254, 202, 202, pulse);
        v23_rgba_t wht = v23_off_col(255, 255, 255, 1.00f);
        v23_off_pill(gc, 748.0f, 204.0f, 424.0f, 48.0f, 10.0f, bg, stc, 2.2f);
        v23_off_txt(gc, hot_msg, 960.0f, 228.0f, 28.0f, 1, 1, 1, 396.0f, wht);
        return;
    }

    int has_inc = v23_off_has_incline(raw);
    if (!has_inc) {
        /* 无倾角传感器车型或冷车 roll/pitch 全 NaN：顶部中央纯黑原厂风格优雅降级为航向 */
        v23_rgba_t c_lbl = v23_off_col(154, 168, 188, 1.00f);
        v23_rgba_t c_val = v23_off_col(244, 247, 251, 1.00f);
        char hbuf[32];
        if (!DASH_NAN(raw->hdg)) {
            int hd = (dash_round(st->sm_hdg) % 360 + 360) % 360;
            snprintf(hbuf, sizeof(hbuf), "%s %03d°", v23_off_heading_dir(hd), hd);
        } else {
            snprintf(hbuf, sizeof(hbuf), "--°");
        }
        v23_off_txt(gc, "航向", 918.0f, 248.0f, 24.0f, 0, 2, 0, 80.0f, c_lbl);
        v23_off_txt(gc, hbuf,  934.0f, 252.0f, 44.0f, 1, 0, 0, 260.0f, c_val);
        return;
    }

    float pitch  = st->sm_pitch;
    float apitch = nav_fabsf(pitch);
    float rsw    = (raw->rsw >= 5 && raw->rsw <= 40) ? (float)raw->rsw : 20.0f;
    float rhw    = (raw->rhw >= 15 && raw->rhw <= 55 && raw->rhw > (int)rsw) ? (float)raw->rhw : 35.0f;
    int hdc_on   = (raw->cf >= 0) && ((raw->cf & (1 << 5)) != 0);

    v23_rgba_t beam, core, txt_c, lbl_c;
    v23_off_angle_colors(apitch, rsw, rhw, &beam, &core, &txt_c, &lbl_c);

    /* 顶部俯仰双轮斜坡线放大 ~18%（中心 pcx=854, pcy=236，视觉旋转限幅 ±26° 严守 y=200..272 安全区） */
    const float pcx = 854.0f, pcy = 236.0f;
    float p_vis = pitch < -26.0f ? -26.0f : (pitch > 26.0f ? 26.0f : pitch);
    float gl_ang = -p_vis; /* 上坡(>0)车头向上昂起 = 屏幕坐标逆时针负角 */

    /* 1. 水平 0° 虚线基准 (x=772..958, y=236, dash 4,4) */
    {
        v23_rgba_t dash_c = v23_off_col(154, 168, 188, 0.38f);
        v23_line_opts_t dlo = { dash_c, v23_off_none(), 1.3f, 0.0f, 0 };
        for (float dx = 772.0f; dx < 956.0f; dx += 8.0f) {
            float dx2 = dx + 4.0f;
            if (dx2 > 958.0f) dx2 = 958.0f;
            v23_op_line(gc, dx, pcy, dx2, pcy, &dlo);
        }
    }

    /* 2. 右端极简弧度锚点 (center 860,236, R=98, -21°..+21°, #3E4B5E, lw=1.6) */
    {
        v23_arc_opts_t ao;
        memset(&ao, 0, sizeof(ao));
        ao.color = v23_off_col(62, 75, 94, 1.00f);
        ao.line_width = 1.6f;
        v23_op_arc(gc, 860.0f, pcy, 98.0f, -21.0f, 21.0f, &ao);
    }

    /* 3. 随 pitch 旋转的放大版发光坡道线 + 车头朝右蓝箭头 + 双空心侧视圆轮 */
    {
        float rad = gl_ang * 0.0174532925f;
        float ca = nav_cosf(rad), sa = nav_sinf(rad);

        float lx1 = pcx - 59.0f * ca, ly1 = pcy - 59.0f * sa;
        float lx2 = pcx + 59.0f * ca, ly2 = pcy + 59.0f * sa;
        float fx1 = pcx - 54.0f * ca, fy1 = pcy - 54.0f * sa;
        float fx2 = pcx + 54.0f * ca, fy2 = pcy + 54.0f * sa;
        v23_off_laser_line(gc, lx1, ly1, lx2, ly2, beam, core, 5.2f, 2.0f, fx1, fy1, fx2, fy2, 1, 1.0f);

        /* 车头朝右三角箭头：local (86,0), (70,-7), (70,7) + 柔和发光衬底 */
        float gtri[6] = {
            pcx + 90.0f * ca,               pcy + 90.0f * sa,
            pcx + 67.0f * ca + 10.0f * sa,  pcy + 67.0f * sa - 10.0f * ca,
            pcx + 67.0f * ca - 10.0f * sa,  pcy + 67.0f * sa + 10.0f * ca
        };
        v23_rgba_t tg = beam; tg.a = 0.28f;
        v23_circle_opts_t gco = { tg, v23_off_none(), v23_off_none(), 0.0f, 0.0f };
        v23_op_poly(gc, gtri, 3, &gco);

        float tri[6] = {
            pcx + 86.0f * ca,              pcy + 86.0f * sa,
            pcx + 70.0f * ca + 7.0f * sa,  pcy + 70.0f * sa - 7.0f * ca,
            pcx + 70.0f * ca - 7.0f * sa,  pcy + 70.0f * sa + 7.0f * ca
        };
        v23_circle_opts_t tco = { core, v23_off_none(), v23_off_none(), 0.0f, 0.0f };
        v23_op_poly(gc, tri, 3, &tco);

        /* 双空心侧视圆轮：local (-49,0) 与 (+49,0), r=12.0, fill=#05070B, stroke=#CBD5E1, sw=4.2 */
        v23_circle_opts_t wco = {
            v23_off_col(5, 7, 11, 1.00f),
            v23_off_col(203, 213, 225, 1.00f),
            v23_off_none(),
            4.2f, 0.0f
        };
        v23_op_circle(gc, pcx - 49.0f * ca, pcy - 49.0f * sa, 12.0f, &wco);
        v23_op_circle(gc, pcx + 49.0f * ca, pcy + 49.0f * sa, 12.0f, &wco);
    }

    /* 4. 右侧紧挨大字状态与度数：24px 方向字 (990,246) + 48px 纯白粗体度数 (1052,252) */
    const char *pdir = hdc_on ? "缓降"
                     : (apitch <= 0.8f ? "水平"
                     : (pitch > 0.0f ? "上坡" : "下坡"));
    char pbuf[24];
    if (DASH_NAN(raw->pitch)) snprintf(pbuf, sizeof(pbuf), "--°");
    else snprintf(pbuf, sizeof(pbuf), "%.1f°", apitch);

    v23_off_txt(gc, pdir, 990.0f,  246.0f, 24.0f, 0, 0, 0, 72.0f, hdc_on ? core : lbl_c);
    v23_off_txt(gc, pbuf, 1052.0f, 252.0f, 48.0f, 1, 0, 0, 170.0f, txt_c);
}

/* ==================== 2. 左右对称原厂折耳括号弧 + 竖梯刻度 + 一高一低联动蓝光侧倾线（读数固定右侧） ==================== */
static void v23_off_draw_roll_wings(v23_gl_ctx_t *gc, const dash_vals_t *raw, const v23_off_state_t *st) {
    const float cy = 394.0f;
    const float lcx = 928.0f, rcx = 992.0f, R = 235.0f;
    v23_rgba_t w_arc = v23_off_col(244, 247, 251, 0.88f);

    /* 1. 左右对称一对原厂标志性细白折耳括号弧 (152°..208° 与 -28°..+28°) + 16px 内折小钩 */
    {
        v23_arc_opts_t ao;
        memset(&ao, 0, sizeof(ao));
        ao.color = w_arc;
        ao.line_width = 2.0f;
        v23_op_arc(gc, lcx, cy, R, 152.0f, 208.0f, &ao);
        v23_op_arc(gc, rcx, cy, R, -28.0f,  28.0f, &ao);

        v23_line_opts_t hlo = { w_arc, v23_off_none(), 2.0f, 0.0f, 0 };
        v23_op_line(gc, 720.5f,  504.3f, 736.5f,  495.3f, &hlo);
        v23_op_line(gc, 720.5f,  283.7f, 736.5f,  292.7f, &hlo);
        v23_op_line(gc, 1199.5f, 283.7f, 1183.5f, 292.7f, &hlo);
        v23_op_line(gc, 1199.5f, 504.3f, 1183.5f, 495.3f, &hlo);
    }

    /* 2. 外侧对称竖梯刻度（lx_sc=612, rx_sc=1308, ±30° 共 13 条，步进 14px，0° 亮白加粗） */
    {
        v23_rgba_t c_zero = v23_off_col(244, 247, 251, 0.95f);
        v23_rgba_t c_tick = v23_off_col(154, 168, 188, 0.56f);
        for (int k = -6; k <= 6; k++) {
            float ty = cy + (float)k * 14.0f;
            float len = (k == 0) ? 32.0f : ((k % 3 == 0) ? 20.0f : 11.0f);
            float lw  = (k == 0) ? 3.0f  : ((k % 3 == 0) ? 1.7f  : 1.1f);
            v23_line_opts_t tlo = { (k == 0) ? c_zero : c_tick, v23_off_none(), lw, 0.0f, 0 };
            v23_op_line(gc, 612.0f - len, ty, 612.0f, ty, &tlo);
            v23_op_line(gc, 1308.0f, ty, 1308.0f + len, ty, &tlo);
        }
    }

    int has_inc = v23_off_has_incline(raw);
    if (!has_inc) {
        /* 无倾角传感器车型或冷车全 NaN 优雅降级：横向 G 值沿同一套联动激光线显示，gy=NaN 显 --g 绝不伪造 0.00g */
        int has_gy = !DASH_NAN(raw->gy);
        float gy = has_gy ? st->sm_gy : 0.0f;
        float agy = nav_fabsf(gy);
        float dy = gy * 84.0f;
        if (dy > 84.0f) dy = 84.0f;
        if (dy < -84.0f) dy = -84.0f;
        float y_l = cy - dy, y_r = cy + dy;

        v23_rgba_t beam, core, txt_c, lbl_c;
        v23_off_angle_colors(agy * 50.0f, 20.0f, 35.0f, &beam, &core, &txt_c, &lbl_c);
        float al = (has_gy && gy < -0.05f) ? 1.00f : ((has_gy && gy > 0.05f) ? 0.72f : 0.95f);
        float ar = (has_gy && gy >  0.05f) ? 1.00f : ((has_gy && gy < -0.05f) ? 0.72f : 0.95f);
        v23_off_laser_line(gc, 576.0f,  y_l, 722.0f,  y_l, beam, core, 3.2f, 1.6f, 612.0f,  y_l, 704.0f,  y_l, 0, al);
        v23_off_laser_line(gc, 1198.0f, y_r, 1344.0f, y_r, beam, core, 3.2f, 1.6f, 1216.0f, y_r, 1308.0f, y_r, 0, ar);

        char gbuf[24];
        if (has_gy) snprintf(gbuf, sizeof(gbuf), "%.2fg", agy);
        else snprintf(gbuf, sizeof(gbuf), "--g");
        const char *glbl = (!has_gy || agy <= 0.05f) ? "横向 G" : (gy < 0.0f ? "左偏 G" : "右偏 G");
        v23_off_txt(gc, glbl, 1364.0f, cy - 38.0f, 24.0f, 0, 0, 0, 120.0f, lbl_c);
        v23_off_txt(gc, gbuf, 1360.0f, cy + 22.0f, 52.0f, 1, 0, 0, 220.0f, has_gy ? txt_c : lbl_c);
        return;
    }

    /* 3. 左右两条蓝光激光横线按真实 roll 一高一低联动（下沉侧略加亮凸显下沉感，2.8px/度） */
    float roll  = st->sm_roll;
    float aroll = nav_fabsf(roll);
    float rsw   = (raw->rsw >= 5 && raw->rsw <= 40) ? (float)raw->rsw : 20.0f;
    float rhw   = (raw->rhw >= 15 && raw->rhw <= 55 && raw->rhw > (int)rsw) ? (float)raw->rhw : 35.0f;

    v23_rgba_t beam, core, txt_c, lbl_c;
    v23_off_angle_colors(aroll, rsw, rhw, &beam, &core, &txt_c, &lbl_c);

    float r_disp = roll < -30.0f ? -30.0f : (roll > 30.0f ? 30.0f : roll);
    float dy_r = r_disp * 2.8f;
    float y_l = cy - dy_r;
    float y_r = cy + dy_r;

    float alpha_l = (roll < -0.8f) ? 1.00f : ((roll > 0.8f) ? 0.72f : 0.96f);
    float alpha_r = (roll >  0.8f) ? 1.00f : ((roll < -0.8f) ? 0.72f : 0.96f);
    float lw_l    = (roll < -0.8f) ? 3.8f  : 3.0f;
    float lw_r    = (roll >  0.8f) ? 3.8f  : 3.0f;

    v23_off_laser_line(gc, 576.0f,  y_l, 722.0f,  y_l, beam, core, lw_l, 1.6f, 612.0f,  y_l, 704.0f,  y_l, 0, alpha_l);
    v23_off_laser_line(gc, 1198.0f, y_r, 1344.0f, y_r, beam, core, lw_r, 1.6f, 1216.0f, y_r, 1308.0f, y_r, 0, alpha_r);

    /* 4. 侧倾文字与 60px 度数永远固定锚定右侧 (x=1360, cy=394)，左侧彻底留白（避免炮弹坑/交叉轴读数左右瞬移） */
    const char *rlbl = (aroll <= 0.8f) ? "水平" : (roll > 0.0f ? "右倾" : "左倾");
    char rbuf[24];
    if (DASH_NAN(raw->roll)) snprintf(rbuf, sizeof(rbuf), "--°");
    else snprintf(rbuf, sizeof(rbuf), "%.1f°", aroll);

    v23_off_txt(gc, rlbl, 1364.0f, cy - 38.0f, 24.0f, 0, 0, 0, 120.0f, lbl_c);
    v23_off_txt(gc, rbuf, 1360.0f, cy + 22.0f, 60.0f, 1, 0, 0, 220.0f, txt_c);
}

/* ==================== 3. 正中央 C 位：途锐 1.60:1 四驱骨架 + 香槟钛金托森 + 34px 胎压 + 底部微标 ==================== */
static void v23_off_draw_chassis_center(v23_gl_ctx_t *gc, const dash_vals_t *raw, float steer_deg, double sim_t) {
    /* ccy=376, dx=47, dy=75 (轮距:轴距 = 94:150 ≈ 1:1.60 途锐修长比例)，底端留出 y=478..508 专放状态/转角微标 */
    const float cx = 960.0f;
    const float ccy = 376.0f;
    const float dx = 47.0f;
    const float dy = 75.0f;
    const float front_y = ccy - dy; /* 301 */
    const float rear_y  = ccy + dy; /* 451 */

    int cf = (raw->cf >= 0) ? raw->cf : 0;
    int slip[4];
    v23_off_detect_slip(raw, slip);
    int any_slip = slip[0] || slip[1] || slip[2] || slip[3];
    int t_active = any_slip || (((cf & ((1 << 3) | (1 << 4))) != 0) && raw->spd > 2.0f);
    float pulse = 0.65f + 0.35f * nav_sinf((float)sim_t * 7.5f);

    /* 1. 细锐银灰 H 型前/后/中央传动轴 (#6E7D91) */
    {
        v23_rgba_t sh = v23_off_col(110, 125, 145, 1.00f);
        v23_line_opts_t lo5 = { sh, v23_off_none(), 5.0f, 0.0f, 0 };
        v23_line_opts_t lo6 = { sh, v23_off_none(), 6.0f, 0.0f, 0 };
        v23_op_line(gc, cx - dx, front_y, cx + dx, front_y, &lo5);
        v23_op_line(gc, cx - dx, rear_y,  cx + dx, rear_y,  &lo5);
        v23_op_line(gc, cx, front_y, cx, rear_y, &lo6);
    }

    /* 2. 中下香槟钛金托森中央差速器（w=18, h=40, rx=5，中下位 ccy+14，零文字标注） */
    {
        const float tw = 18.0f, th = 40.0f;
        const float tx = cx - tw * 0.5f;
        const float ty = ccy + 14.0f - th * 0.5f; /* 370..410 */
        if (t_active) {
            v23_rgba_t tg = v23_off_col(245, 158, 11, 0.24f + 0.24f * pulse);
            v23_circle_opts_t gco = { tg, v23_off_none(), tg, 0.0f, 12.0f };
            v23_op_circle(gc, cx, ty + th * 0.5f, 24.0f, &gco);
        }
        v23_rgba_t t_fill = t_active ? v23_off_col(226, 178, 88, 1.00f) : v23_off_col(200, 164, 100, 1.00f); /* #C8A464 */
        v23_rgba_t t_st   = t_active ? v23_off_col(253, 224, 138, 1.00f) : v23_off_col(226, 196, 138, 1.00f); /* #E2C48A */
        v23_off_pill(gc, tx, ty, tw, th, 5.0f, t_fill, t_st, t_active ? 2.0f : 1.2f);

        float tmid = ty + th * 0.5f;
        v23_line_opts_t glo = { v23_off_col(5, 7, 11, 0.45f), v23_off_none(), 1.4f, 0.0f, 0 };
        v23_op_line(gc, cx - 6.0f, tmid - 6.0f, cx + 6.0f, tmid - 6.0f, &glo);
        v23_op_line(gc, cx - 6.0f, tmid,        cx + 6.0f, tmid,        &glo);
        v23_op_line(gc, cx - 6.0f, tmid + 6.0f, cx + 6.0f, tmid + 6.0f, &glo);
    }

    /* 3. 4 只精致修长圆角轮胎（21x48, rx=6, #CBD5E1）+ 四角 34px 胎压 */
    const float wx[4] = { cx - dx, cx + dx, cx - dx, cx + dx };
    const float wy[4] = { front_y, front_y, rear_y, rear_y };
    const float tx_pos[4] = { 883.0f, 1037.0f, 883.0f, 1037.0f };
    const float ty_pos[4] = { front_y + 12.0f, front_y + 12.0f, rear_y + 12.0f, rear_y + 12.0f };
    float tp[4] = { raw->tpfl, raw->tpfr, raw->tprl, raw->tprr };

    /* 实车验证极性修复：左打 steer_deg>0，取反确保左打前轮逆时针偏左、右打顺时针偏右 */
    float wheel_ang = -steer_deg * 0.075f;
    if (wheel_ang > 35.0f) wheel_ang = 35.0f;
    if (wheel_ang < -35.0f) wheel_ang = -35.0f;

    v23_rgba_t c_tire = v23_off_col(203, 213, 225, 1.00f); /* #CBD5E1 */
    v23_rgba_t c_warn = v23_off_col(245, 158, 11,  1.00f);
    v23_rgba_t c_dang = v23_off_col(239, 68,  68,  1.00f);
    v23_rgba_t c_wht  = v23_off_col(244, 247, 251, 1.00f); /* #F4F7FB */
    v23_rgba_t c_mut  = v23_off_col(154, 168, 188, 1.00f); /* #9AA8BC */
    v23_rgba_t c_ice  = v23_off_col(124, 196, 255, 1.00f); /* #7CC4FF */
    v23_rgba_t c_ok   = v23_off_col(110, 231, 183, 0.88f); /* 柔和回正淡绿 */

    for (int i = 0; i < 4; i++) {
        int is_front = (i < 2);
        int is_left  = (i == 0 || i == 2);
        int tp_ok    = !DASH_NAN(tp[i]) && tp[i] > 0.5f && tp[i] < 6.0f;
        int tp_low   = ((raw->tpst & (1 << i)) != 0) || (tp_ok && tp[i] < 1.95f);
        int is_slip  = slip[i] || (!any_slip && (cf & ((1 << 3) | (1 << 4))) && raw->spd > 2.0f);
        float ang    = is_front ? wheel_ang : 0.0f;

        v23_rgba_t wfill = c_tire;
        if (tp_low)       wfill = c_dang;
        else if (is_slip) wfill = c_warn;

        if (tp_low || is_slip) {
            v23_rgba_t halo = tp_low ? c_dang : c_warn;
            halo.a = 0.20f + 0.22f * pulse;
            v23_circle_opts_t hco = { halo, v23_off_none(), halo, 0.0f, 10.0f };
            v23_op_circle(gc, wx[i], wy[i], 27.0f, &hco);
        }
        v23_off_rot_rrect(gc, wx[i], wy[i], ang, 10.5f, 24.0f, 6.0f, wfill, v23_off_none(), 0.0f);

        char tbuf[16];
        if (tp_ok) snprintf(tbuf, sizeof(tbuf), tp_low ? "%.1f!" : "%.1f", tp[i]);
        else snprintf(tbuf, sizeof(tbuf), "--");
        v23_rgba_t tcol = tp_low ? c_dang : (tp_ok ? c_wht : c_mut);
        v23_off_txt(gc, tbuf, tx_pos[i], ty_pos[i], 34.0f, 1, is_left ? 2 : 0, 0, 96.0f, tcol);
    }

    /* 4. 骨架正下方安全区 (cx=960, y=502)：优先动态浮现 EDS/ESP/HDC/打滑状态词，否则显示极简前轮回正/转角微标 */
    if (cf & (1 << 5)) {
        v23_off_txt(gc, "HDC 缓降", cx, 502.0f, 24.0f, 1, 1, 0, 220.0f, c_ice);
    } else if (cf & (1 << 4)) {
        v23_off_txt(gc, "EDS 限滑", cx, 502.0f, 24.0f, 1, 1, 0, 220.0f, c_warn);
    } else if (cf & (1 << 3)) {
        v23_off_txt(gc, "ESP 介入", cx, 502.0f, 24.0f, 1, 1, 0, 220.0f, c_warn);
    } else if (any_slip) {
        v23_off_txt(gc, "车轮打滑", cx, 502.0f, 24.0f, 1, 1, 0, 220.0f, c_warn);
    } else if (raw->str != -999) {
        if (nav_fabsf(steer_deg) <= 12.0f) {
            v23_off_txt(gc, "前轮回正", cx, 502.0f, 24.0f, 0, 1, 0, 220.0f, c_ok);
        } else {
            int wdeg = (int)(nav_fabsf(wheel_ang) + 0.5f);
            if (wdeg < 1) wdeg = 1;
            char sbuf[24];
            snprintf(sbuf, sizeof(sbuf), "%s %d°", steer_deg > 0.0f ? "左转" : "右转", wdeg);
            v23_off_txt(gc, sbuf, cx, 502.0f, 24.0f, 1, 1, 0, 220.0f, c_ice);
        }
    }
}

/* ==================== 4. 最左翼 (x=72): 波箱油温 / 机油温度 / 海拔高度 3 项硬核数据 ==================== */
static void v23_off_draw_left_vitals(v23_gl_ctx_t *gc, const dash_vals_t *raw) {
    v23_rgba_t c_lbl  = v23_off_col(154, 168, 188, 1.00f); /* #9AA8BC 提亮灰字 */
    v23_rgba_t c_val  = v23_off_col(244, 247, 251, 1.00f); /* #F4F7FB */
    v23_rgba_t c_warn = v23_off_col(245, 158, 11,  1.00f);
    v23_rgba_t c_dang = v23_off_col(239, 68,  68,  1.00f);

    const float x = 72.0f;
    char vbuf[24];

    /* 1) 波箱油温 (y=248 / 294，次级标签统一 24px；与 dash.c:936 统一过滤 <-40°C) */
    v23_off_txt(gc, "波箱油温", x, 248.0f, 24.0f, 0, 0, 0, 160.0f, c_lbl);
    if (raw->gbt != -999 && raw->gbt >= -40 && raw->gbt < 220) {
        snprintf(vbuf, sizeof(vbuf), "%d", raw->gbt);
        v23_rgba_t vc = (raw->gbt >= 120) ? c_dang : ((raw->gbt >= 110) ? c_warn : c_val);
        v23_off_txt(gc, vbuf, x, 294.0f, 44.0f, 1, 0, 0, 140.0f, vc);
        float vw = v23_off_measure_txt(gc, vbuf, 44.0f, 1);
        v23_off_txt(gc, "°C", x + vw + 3.0f, 294.0f, 24.0f, 0, 0, 0, 48.0f, (raw->gbt >= 120) ? c_dang : c_lbl);
    } else {
        v23_off_txt(gc, "--", x, 294.0f, 44.0f, 1, 0, 0, 120.0f, c_lbl);
    }

    /* 2) 机油温度 (y=344 / 390，冷车 <50°C 显示 --) */
    v23_off_txt(gc, "机油温度", x, 344.0f, 24.0f, 0, 0, 0, 160.0f, c_lbl);
    if (raw->oil != -999 && raw->oil >= 50 && raw->oil < 220) {
        snprintf(vbuf, sizeof(vbuf), "%d", raw->oil);
        v23_rgba_t vc = (raw->oil >= 125) ? c_dang : ((raw->oil >= 115) ? c_warn : c_val);
        v23_off_txt(gc, vbuf, x, 390.0f, 44.0f, 1, 0, 0, 140.0f, vc);
        float vw = v23_off_measure_txt(gc, vbuf, 44.0f, 1);
        v23_off_txt(gc, "°C", x + vw + 3.0f, 390.0f, 24.0f, 0, 0, 0, 48.0f, (raw->oil >= 125) ? c_dang : c_lbl);
    } else {
        v23_off_txt(gc, "--", x, 390.0f, 44.0f, 1, 0, 0, 120.0f, c_lbl);
    }

    /* 3) 海拔高度 (y=440 / 486) */
    v23_off_txt(gc, "海拔高度", x, 440.0f, 24.0f, 0, 0, 0, 160.0f, c_lbl);
    if (raw->alt != -999 && raw->alt > -500 && raw->alt < 9000) {
        snprintf(vbuf, sizeof(vbuf), "%d", raw->alt);
        v23_off_txt(gc, vbuf, x, 486.0f, 44.0f, 1, 0, 0, 160.0f, c_val);
        float vw = v23_off_measure_txt(gc, vbuf, 44.0f, 1);
        v23_off_txt(gc, " m", x + vw + 4.0f, 486.0f, 24.0f, 0, 0, 0, 48.0f, c_lbl);
    } else {
        v23_off_txt(gc, "--", x, 486.0f, 44.0f, 1, 0, 0, 120.0f, c_lbl);
    }
}

/* ==================== 5. 最右翼 (x=1674..1848): 原厂 +2/+1/0/-1/-2 底盘高度标尺 + 琥珀目标呼吸线 ==================== */
static void v23_off_draw_right_height(v23_gl_ctx_t *gc, const dash_vals_t *raw, double sim_t) {
    v23_rgba_t c_lbl  = v23_off_col(154, 168, 188, 1.00f); /* #9AA8BC */
    v23_rgba_t c_val  = v23_off_col(244, 247, 251, 1.00f); /* #F4F7FB */
    v23_rgba_t c_beam = v23_off_col(43,  127, 255, 1.00f); /* #2B7FFF */
    v23_rgba_t c_core = v23_off_col(124, 196, 255, 1.00f); /* #7CC4FF */
    v23_rgba_t c_amb  = v23_off_col(245, 158, 11,  1.00f); /* #F59E0B 目标琥珀 */
    v23_rgba_t c_ambc = v23_off_col(253, 230, 138, 1.00f); /* #FDE68A */

    if (raw->sok == 0) {
        static const char *wl[4] = { "左前", "右前", "左后", "右后" };
        float wv[4] = { raw->wfl, raw->wfr, raw->wrl, raw->wrr };
        v23_off_txt(gc, "四轮车速", 1848.0f, 248.0f, 24.0f, 0, 2, 0, 180.0f, c_lbl);
        for (int i = 0; i < 4; i++) {
            float ry = 304.0f + (float)i * 52.0f;
            char wb[20];
            if (!DASH_NAN(wv[i]) && wv[i] >= 0.0f && wv[i] < 350.0f) snprintf(wb, sizeof(wb), "%.0f", wv[i]);
            else snprintf(wb, sizeof(wb), "--");
            v23_off_txt(gc, wl[i], 1712.0f, ry, 24.0f, 0, 0, 0, 68.0f, c_lbl);
            v23_off_txt(gc, wb,    1848.0f, ry, 32.0f, 1, 2, 0, 96.0f, c_val);
        }
        return;
    }

    int has_tgt = (raw->stgt >= 1 && raw->stgt <= 5 && raw->stgt != raw->slvl);
    int dir_mov = (raw->smov == 1) ? 1
                : (raw->smov == 2) ? 2
                : (has_tgt && raw->slvl > 0 ? ((raw->stgt > raw->slvl) ? 1 : 2) : 0);
    const char *hdr = (dir_mov == 1) ? "底盘高度 ▲"
                    : (dir_mov == 2) ? "底盘高度 ▼"
                    : "底盘高度";
    v23_off_txt(gc, hdr, 1848.0f, 248.0f, 24.0f, dir_mov != 0 ? 1 : 0, 2, 0, 180.0f,
                dir_mov != 0 ? c_amb : c_lbl);

    static const char *ltxt[5] = { "-2", "-1", "0", "+1", "+2" };
    float breath = 0.42f + 0.58f * (0.5f + 0.5f * nav_sinf((float)sim_t * 6.5f));

    for (int lv = 5; lv >= 1; lv--) {
        int row = 5 - lv;
        float ly = 294.0f + (float)row * 44.0f;
        float ty = ly + 10.0f;
        int is_cur   = (raw->slvl == lv);
        int is_tgt   = (has_tgt && raw->stgt == lv);
        int is_below = (raw->slvl > lv && raw->slvl > 0);

        if (is_cur) {
            v23_off_laser_line(gc, 1674.0f, ly, 1774.0f, ly, c_beam, c_core, 6.0f, 2.0f,
                               1678.0f, ly, 1770.0f, ly, 1, 1.0f);
            v23_off_txt(gc, ltxt[lv - 1], 1848.0f, ty, 32.0f, 1, 2, 0, 72.0f, c_val);
        } else if (is_tgt) {
            /* 空悬升降目标挡位：琥珀色 (#F59E0B) 呼吸闪烁横线 + 目标挡数字亮琥珀 */
            v23_off_laser_line(gc, 1686.0f, ly, 1774.0f, ly, c_amb, c_ambc, 4.6f, 1.6f,
                               1690.0f, ly, 1770.0f, ly, 1, breath);
            v23_rgba_t tc = c_amb; tc.a = 0.65f + 0.35f * breath;
            v23_off_txt(gc, ltxt[lv - 1], 1848.0f, ty, 28.0f, 1, 2, 0, 72.0f, tc);
        } else {
            v23_rgba_t bc = is_below ? v23_off_col(154, 168, 188, 0.68f)
                                     : v23_off_col(68,  80,  98,  0.48f);
            v23_line_opts_t blo = { bc, v23_off_none(), 3.0f, 0.0f, 0 };
            v23_op_line(gc, 1712.0f, ly, 1774.0f, ly, &blo);
            v23_off_txt(gc, ltxt[lv - 1], 1848.0f, ty, 26.0f, 0, 2, 0, 72.0f, c_lbl);
        }
    }
}

/* ==================== 越野主渲染入口（30fps 实时驱动） ==================== */
static void v23_render_offroad_c(v23_gl_ctx_t *gc, const dash_vals_t *raw, float dt, double sim_t,
                                 int is_night, int has_carplay_under, int is_preview) {
    (void)is_night;
    (void)has_carplay_under;
    (void)is_preview;

    /* 平滑滤波 */
    float a = 1.0f - v23_exp_negf(12.0f * dt);
    if (!g_v23_off_state.inited) {
        memset(&g_v23_off_state, 0, sizeof(g_v23_off_state));
        g_v23_off_state.inited = 1;
    }
    float t_roll  = (!DASH_NAN(raw->roll)  && raw->incok != 0) ? raw->roll  : 0.0f;
    float t_pitch = (!DASH_NAN(raw->pitch) && raw->incok != 0) ? raw->pitch : 0.0f;
    float t_steer = (raw->str != -999) ? (float)raw->str : 0.0f;
    float t_gx    = !DASH_NAN(raw->gx) ? raw->gx : 0.0f;
    float t_gy    = !DASH_NAN(raw->gy) ? (g_dash_conf.lat_flip ? -raw->gy : raw->gy) : 0.0f;

    g_v23_off_state.sm_roll  += (t_roll  - g_v23_off_state.sm_roll)  * a;
    g_v23_off_state.sm_pitch += (t_pitch - g_v23_off_state.sm_pitch) * a;
    g_v23_off_state.sm_steer += (t_steer - g_v23_off_state.sm_steer) * a;
    g_v23_off_state.sm_gx    += (t_gx    - g_v23_off_state.sm_gx)    * a;
    g_v23_off_state.sm_gy    += (t_gy    - g_v23_off_state.sm_gy)    * a;

    v23_off_step_heading(&g_v23_off_state, raw->hdg, a);

    /* 1. 全天候纯黑微中心暗光无缝背景 */
    v23_off_draw_bg(gc);

    /* 2. 顶部俯仰/超温红条 / 对称折耳侧倾(固定右读数) / C 位途锐四驱托森 / 左翼油温海拔 / 右翼空悬标尺 */
    v23_off_draw_pitch_top(gc, raw, &g_v23_off_state, sim_t);
    v23_off_draw_roll_wings(gc, raw, &g_v23_off_state);
    v23_off_draw_chassis_center(gc, raw, g_v23_off_state.sm_steer, sim_t);
    v23_off_draw_left_vitals(gc, raw);
    v23_off_draw_right_height(gc, raw, sim_t);
}

#endif /* !V23_OFFROAD_STATE_ONLY */
#endif /* USE_DASH */
#endif /* V23_OFFROAD_H */
