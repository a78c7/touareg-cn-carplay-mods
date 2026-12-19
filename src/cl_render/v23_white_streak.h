/*
 * v23_white_streak.h — 可移植纯 C99 辅助算法：
 *   1. 单帧纯白横条突变检测（Issue #14 B 轮 GLITCH_TRAP wrows>=1 主动护盾）；
 *   2. 专辑封面缩放（降采样走盒式平均，低清小图放大走双线性插值，Issue #32）。
 *
 * SPDX-License-Identifier: CC-BY-NC-SA-4.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Derived from fifthBro/mh2p-cluster; licensed under CC BY-NC-SA 4.0
 * (see docs/licenses/CC-BY-NC-SA-4.0.md and docs/licenses/THIRD_PARTY_NOTICES.md)
 * FREE & OPEN SOURCE — STRICTLY PROHIBITED FOR COMMERCIAL SALE.
 */
#ifndef V23_WHITE_STREAK_H
#define V23_WHITE_STREAK_H

#include <stddef.h>
#include <stdint.h>

/*
 * 检测暗底单帧突发纯白横条撕裂（输入为 QNX RGBX8888 小端 [B, G, R, X] 探针缓冲，如 160x64）。
 * - 仅在上一有效帧为暗/中性底图（prev_nbright_pct < 35）时启用，彻底杜绝白天浅白高德地图
 *   （常态 nbright=55%~73%、底色 #F5F3EE=(245,243,238)）滚动时持续误触发（Issue #14）；
 * - 仅扫描中央地图有效纵带（h>=32 时跳过顶部/底部 8px UI 栏，避免顶部白色导航卡片误判）；
 * - 像素阈值收紧为 r>=246 && g>=246 && b>=246（排除高德正常暖白底 #F5F3EE），
 *   单行纯白占比 >= 75%（如 80 点中 >= 60）而上一有效帧同行 < 25%（< 20）时记为异常白横条。
 * 返回触发白横条的行数（>= 1 即触发护盾）。
 */
static inline int v23_detect_white_streak_row(const uint8_t *cur, const uint8_t *prev,
                                              int w, int h, int prev_nbright_pct) {
    if (!cur || !prev || w < 16 || h < 8) return 0;
    if (prev_nbright_pct >= 35) return 0;

    int y_start = (h >= 32) ? 8 : 0;
    int y_end   = (h >= 32) ? (h - 8) : h;
    int row_samples = (w + 1) / 2;
    int cur_thresh  = (row_samples * 3) / 4; /* >= 75% (80 -> 60) */
    int prev_thresh = row_samples / 4;       /* <  25% (80 -> 20) */
    int hit_rows = 0;

    for (int y = y_start; y < y_end; y += 2) {
        int w_cur = 0, w_prev = 0;
        const uint8_t *rc = cur  + (size_t)y * (size_t)w * 4u;
        const uint8_t *rp = prev + (size_t)y * (size_t)w * 4u;
        for (int x = 0; x < w; x += 2) {
            const uint8_t *pc = rc + (size_t)x * 4u;
            const uint8_t *pp = rp + (size_t)x * 4u;
            if (pc[2] >= 246u && pc[1] >= 246u && pc[0] >= 246u) w_cur++;
            if (pp[2] >= 246u && pp[1] >= 246u && pp[0] >= 246u) w_prev++;
        }
        if (w_cur >= cur_thresh && w_prev < prev_thresh) {
            hit_rows++;
        }
    }
    return hit_rows;
}

/*
 * 同坐标逐像素「非白 -> 绝对纯白」底图蒸发检测（2026-12-11 实车 7 组真白闪 + 留蓝湖半清空穿透图实锤）：
 * - 输入为 QNX RGBX8888 小端 [B, G, R, X] 探针缓冲（默认 160x64，中央有效地图视口 x=24..136, y=8..56，步长 2）；
 * - 专门解决高德底图两类漏网闪白：
 *   1) 分图层半清空（绿地蒸发为纯白 RGB>=248、蓝湖留 1 帧致边缘数不降反暴涨骗过 is_crisp_day_map）；
 *   2) 白天浅色城区底图（经 Tegra VIC 限幅扩张后 prev_nbright 逼近/超过 35% 导致 white_streak 自关）。
 * - 物理断层实测（7/7 真白闪 vs 114 km/h 正常行驶）：
 *   真白闪 cur_pw248=81.8%~96.8%, evap=81.9%~96.8%, nw_drop=82.2%~97.0%；
 *   正常高速滚动 cur_pw248=4.7%, evap=4.3%, nw_drop=3.0%（拉开约 20 倍断层）。
 * - 阈值：prev 非白占比 >= 10%，且 cur_pw248 >= 75%、jump >= 18%、evap >= 60%、nw_drop >= 60%。
 * 返回 1 表示命中底图蒸发白闪，0 表示正常帧。
 */
static inline int v23_detect_white_evap(const uint8_t *cur, const uint8_t *prev,
                                        int w, int h,
                                        int *out_evap_pct, int *out_nw_drop_pct) {
    if (out_evap_pct) *out_evap_pct = 0;
    if (out_nw_drop_pct) *out_nw_drop_pct = 0;
    if (!cur || !prev || w < 16 || h < 8) return 0;

    int x_start = (w >= 160) ? 24 : 0;
    int x_end   = (w >= 160) ? (w - 24) : w;
    int y_start = (h >= 32)  ? 8  : 0;
    int y_end   = (h >= 32)  ? (h - 8) : h;

    uint32_t total = 0, cur_w248 = 0, prev_w248 = 0;
    uint32_t prev_nw = 0, cur_nw = 0, evap_cnt = 0;

    for (int y = y_start; y < y_end; y += 2) {
        const uint8_t *rc = cur  + (size_t)y * (size_t)w * 4u;
        const uint8_t *rp = prev + (size_t)y * (size_t)w * 4u;
        for (int x = x_start; x < x_end; x += 2) {
            const uint8_t *pc = rc + (size_t)x * 4u;
            const uint8_t *pp = rp + (size_t)x * 4u;
            int cw = (pc[2] >= 248u && pc[1] >= 248u && pc[0] >= 248u);
            int pw = (pp[2] >= 248u && pp[1] >= 248u && pp[0] >= 248u);
            int pnw = (pp[2] < 240u || pp[1] < 240u || pp[0] < 240u);
            int cnw = (pc[2] < 240u || pc[1] < 240u || pc[0] < 240u);
            total++;
            if (cw) cur_w248++;
            if (pw) prev_w248++;
            if (pnw) {
                prev_nw++;
                if (cw) evap_cnt++;
            }
            if (cnw) cur_nw++;
        }
    }
    if (total == 0u || prev_nw * 10u < total) return 0;

    int cur_pct  = (int)((cur_w248 * 100u) / total);
    int prev_pct = (int)((prev_w248 * 100u) / total);
    int jump_pct = cur_pct - prev_pct;
    int evap_pct = (int)((evap_cnt * 100u) / prev_nw);
    int nw_drop  = (prev_nw > cur_nw) ? (int)(((prev_nw - cur_nw) * 100u) / prev_nw) : 0;

    if (out_evap_pct) *out_evap_pct = evap_pct;
    if (out_nw_drop_pct) *out_nw_drop_pct = nw_drop;

    return (cur_pct >= 75 && jump_pct >= 18 && evap_pct >= 60 && nw_drop >= 60) ? 1 : 0;
}

/*
 * 专辑封面 RGBA 缩放（零额外 libm 符号依赖）：
 * - 当 scw < dw || sch < dh（低清小图放大，如 HiCar 盒子 128x128 -> 384x384）时走双线性插值；
 * - 否则（降采样）走区域盒式平均，抗锯齿且无混叠。
 */
static inline void v23_resize_rgba_box_or_bilinear(const uint8_t *src, int sw, int sh,
                                                   int sx0, int sy0, int scw, int sch,
                                                   uint8_t *dst, int dw, int dh) {
    if (!src || !dst || sw <= 0 || sh <= 0 || scw <= 0 || sch <= 0 || dw <= 0 || dh <= 0) return;

    if (scw < dw || sch < dh) {
        /* 像素中心对齐的双线性插值，严格钳位在裁剪源矩形 [sx0, sx0+scw-1] x [sy0, sy0+sch-1] 内 */
        int min_x = sx0 < 0 ? 0 : sx0;
        int min_y = sy0 < 0 ? 0 : sy0;
        int max_x = sx0 + scw - 1;
        int max_y = sy0 + sch - 1;
        if (max_x >= sw) max_x = sw - 1;
        if (max_y >= sh) max_y = sh - 1;
        if (max_x < min_x) max_x = min_x;
        if (max_y < min_y) max_y = min_y;

        float scale_x = (float)scw / (float)dw;
        float scale_y = (float)sch / (float)dh;

        for (int y = 0; y < dh; y++) {
            float fy = (float)sy0 + ((float)y + 0.5f) * scale_y - 0.5f;
            if (fy < (float)min_y) fy = (float)min_y;
            if (fy > (float)max_y) fy = (float)max_y;
            int y0 = (int)fy;
            int y1 = (y0 < max_y) ? (y0 + 1) : max_y;
            float wy = fy - (float)y0;
            if (wy < 0.0f) wy = 0.0f;
            if (wy > 1.0f) wy = 1.0f;
            int iy1 = (int)(wy * 256.0f + 0.5f);
            int iy0 = 256 - iy1;

            const uint8_t *row0 = src + (size_t)y0 * (size_t)sw * 4u;
            const uint8_t *row1 = src + (size_t)y1 * (size_t)sw * 4u;
            uint8_t *drow = dst + (size_t)y * (size_t)dw * 4u;

            for (int x = 0; x < dw; x++) {
                float fx = (float)sx0 + ((float)x + 0.5f) * scale_x - 0.5f;
                if (fx < (float)min_x) fx = (float)min_x;
                if (fx > (float)max_x) fx = (float)max_x;
                int x0 = (int)fx;
                int x1 = (x0 < max_x) ? (x0 + 1) : max_x;
                float wx = fx - (float)x0;
                if (wx < 0.0f) wx = 0.0f;
                if (wx > 1.0f) wx = 1.0f;
                int ix1 = (int)(wx * 256.0f + 0.5f);
                int ix0 = 256 - ix1;

                const uint8_t *p00 = row0 + (size_t)x0 * 4u;
                const uint8_t *p10 = row0 + (size_t)x1 * 4u;
                const uint8_t *p01 = row1 + (size_t)x0 * 4u;
                const uint8_t *p11 = row1 + (size_t)x1 * 4u;

                int w00 = ix0 * iy0;
                int w10 = ix1 * iy0;
                int w01 = ix0 * iy1;
                int w11 = ix1 * iy1;

                uint8_t *dp = drow + (size_t)x * 4u;
                dp[0] = (uint8_t)((p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11 + 32768) >> 16);
                dp[1] = (uint8_t)((p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11 + 32768) >> 16);
                dp[2] = (uint8_t)((p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11 + 32768) >> 16);
                dp[3] = 255u;
            }
        }
        return;
    }

    for (int y = 0; y < dh; y++) {
        int y0 = sy0 + (y * sch) / dh;
        int y1 = sy0 + ((y + 1) * sch) / dh;
        if (y1 <= y0) y1 = y0 + 1;
        if (y1 > sh) y1 = sh;
        for (int x = 0; x < dw; x++) {
            int x0 = sx0 + (x * scw) / dw;
            int x1 = sx0 + ((x + 1) * scw) / dw;
            if (x1 <= x0) x1 = x0 + 1;
            if (x1 > sw) x1 = sw;
            uint32_t r = 0, g = 0, b = 0, cnt = 0;
            for (int yy = y0; yy < y1; yy++) {
                const uint8_t *row = src + ((size_t)yy * (size_t)sw + (size_t)x0) * 4u;
                for (int xx = x0; xx < x1; xx++) {
                    r += row[0]; g += row[1]; b += row[2];
                    row += 4;
                    cnt++;
                }
            }
            uint8_t *dp = dst + ((size_t)y * (size_t)dw + (size_t)x) * 4u;
            if (cnt > 0) {
                dp[0] = (uint8_t)(r / cnt);
                dp[1] = (uint8_t)(g / cnt);
                dp[2] = (uint8_t)(b / cnt);
                dp[3] = 255u;
            } else {
                dp[0] = dp[1] = dp[2] = 0u;
                dp[3] = 255u;
            }
        }
    }
}

/*
 * 夜间低亮度与 >=2 帧暗场跌落/黑闪纯观测检测（Issue #14 / v25.4.4-beta1 零干扰遥测）：
 * - 绝不拦截或冻结任何画面，仅在暗跌恢复（1~N 帧，持续 <=2500ms）时上报一次事件；
 * - 兼容夜间地图（dng=1，基线亮度可低至 10）与白天地图，靠相对跌落 + 纹理边缘坍塌识别；
 * - 若暗态持续超过 2500ms（真实进隧道/切深色主题），静默重置基线避免误报刷屏。
 */
typedef struct {
    int      has_base;
    int      base_luma;
    int      base_edges;
    int      base_blks;
    int      in_dark;
    unsigned dark_frames;
    uint64_t dark_start_ms;
    int      dark_min_luma;
    int      dark_base_luma;
    int      dark_base_edges;
} v23_dark_drop_state_t;

typedef struct {
    unsigned frames;
    unsigned dur_ms;
    int      base_luma;
    int      min_luma;
    int      recov_luma;
    int      base_edges;
    int      recov_edges;
} v23_dark_drop_evt_t;

static inline int v23_dark_drop_step(v23_dark_drop_state_t *st, uint64_t now_ms,
                                     int cur_luma, int cur_edges, int cur_blks,
                                     v23_dark_drop_evt_t *out_evt) {
    if (!st) return 0;
    if (out_evt) {
        out_evt->frames = 0u;
        out_evt->dur_ms = 0u;
        out_evt->base_luma = 0;
        out_evt->min_luma = 0;
        out_evt->recov_luma = 0;
        out_evt->base_edges = 0;
        out_evt->recov_edges = 0;
    }

    int is_dark = 0;
    if (st->has_base) {
        int pure_black = (cur_luma <= 4);
        int rel_collapse = (st->base_luma >= 18 &&
                            cur_luma * 10 <= st->base_luma * 3 &&
                            cur_edges * 3 <= st->base_edges);
        int night_wipe = (st->base_luma >= 12 &&
                          (st->base_luma - cur_luma) >= 8 &&
                          cur_edges <= 10 && st->base_edges >= 35);
        is_dark = (pure_black || rel_collapse || night_wipe);
    }

    if (is_dark) {
        if (!st->in_dark) {
            st->in_dark = 1;
            st->dark_frames = 1u;
            st->dark_start_ms = now_ms;
            st->dark_min_luma = cur_luma;
            st->dark_base_luma = st->base_luma;
            st->dark_base_edges = st->base_edges;
        } else {
            st->dark_frames++;
            if (cur_luma < st->dark_min_luma) st->dark_min_luma = cur_luma;
            if (now_ms >= st->dark_start_ms && (now_ms - st->dark_start_ms) > 2500ULL) {
                /* 持续 >2.5s 属真实暗屏/夜间切换：静默清除避免误报 */
                st->in_dark = 0;
                st->dark_frames = 0u;
                st->has_base = 0;
            }
        }
        return 0;
    }

    int fired = 0;
    if (st->in_dark) {
        uint64_t dur = (now_ms >= st->dark_start_ms) ? (now_ms - st->dark_start_ms) : 0ULL;
        int valid_recov = (cur_luma >= 10 && cur_edges >= 25);
        if (valid_recov && dur <= 2500ULL) {
            if (out_evt) {
                out_evt->frames = st->dark_frames;
                out_evt->dur_ms = (unsigned)dur;
                out_evt->base_luma = st->dark_base_luma;
                out_evt->min_luma = st->dark_min_luma;
                out_evt->recov_luma = cur_luma;
                out_evt->base_edges = st->dark_base_edges;
                out_evt->recov_edges = cur_edges;
            }
            fired = 1;
        }
        st->in_dark = 0;
        st->dark_frames = 0u;
    }

    if (cur_edges >= 35 && cur_blks >= 3 && cur_luma >= 10) {
        st->has_base = 1;
        st->base_luma = cur_luma;
        st->base_edges = cur_edges;
        st->base_blks = cur_blks;
    }
    return fired;
}

#endif /* V23_WHITE_STREAK_H */
