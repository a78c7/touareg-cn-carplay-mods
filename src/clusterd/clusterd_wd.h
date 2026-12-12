/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 *
 * clusterd_wd.h — 行车仪表地图静止流看门狗状态机（Issue #14）
 *
 * 设计要点（实车 104 分钟阴雨夜间高速日志实锤复盘）：
 *   1. 夜间高速深色直线路段 H.264 帧间压缩率极高，正常 30fps 视频码率可自然跌至 200~550 kbps；
 *      旧阈值 75 KB/s (600 kbps) + 6 秒在夜间长途误判 12 次，并发送带 zoomin/zoomout 的 wake 2 抖动地图。
 *   2. 改为真停流/真静止阈值：< 15 KB/s (≈ 120 kbps) 连续 12 秒，且冷却间隔 >= 60 秒；
 *   3. 分级无感唤醒：第 1 级仅发轻量无感的 "idr #wN" (forceKeyFrame)，零界面切换、零缩放抖动；
 *      仅当 60 秒冷却后码率仍未恢复时，第 2 级温和升为 "wake 1 #wN" (showUI+va+forceKeyFrame)，
 *      彻底不再在行车看门狗中发送会晃动地图的 wake 2 (zoomin/zoomout)。
 */
#ifndef TOUAREG_CLUSTERD_WD_H
#define TOUAREG_CLUSTERD_WD_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#define CLUSTERD_WD_MIN_SPEED_KMH     18.0f
#define CLUSTERD_WD_LOW_BYTES_PER_SEC 15000u  /* ~120 kbps */
#define CLUSTERD_WD_FROZEN_SECS       12
#define CLUSTERD_WD_COOLDOWN_SECS     60

typedef enum {
    CLUSTERD_WD_NONE       = 0,
    CLUSTERD_WD_SEND_IDR   = 1,
    CLUSTERD_WD_SEND_WAKE1 = 2
} clusterd_wd_action_t;

typedef struct {
    int init;
    uint32_t last_bytes;
    int frozen_sec;
    int tier;           /* 0=下次先发无感 idr, 1=已发 idr 未恢复则温和升 wake 1 */
    int has_woken;
    time_t last_wake_sec;
    unsigned seq;
} clusterd_wd_t;

static inline void clusterd_wd_reset_session(clusterd_wd_t *w) {
    if (!w) return;
    w->init = 0;
    w->last_bytes = 0;
    w->frozen_sec = 0;
    w->tier = 0;
    w->has_woken = 0;
    w->last_wake_sec = 0;
}

static inline void clusterd_wd_on_va_change(clusterd_wd_t *w, uint32_t cur_bytes) {
    if (!w) return;
    w->init = 1;
    w->last_bytes = cur_bytes;
    w->frozen_sec = 0;
}

/* 每秒调用一次（now_mono 必须来自 CLOCK_MONOTONIC）；返回需执行的唤醒动作并格式化命令写入 cmd_out */
static inline clusterd_wd_action_t clusterd_wd_tick(
    clusterd_wd_t *w, int nav, float speed_kmh, uint32_t cur_bytes, time_t now_mono,
    char *cmd_out, size_t cmd_cap)
{
    if (!w) return CLUSTERD_WD_NONE;
    if (cmd_out && cmd_cap > 0) cmd_out[0] = '\0';

    if (!w->init) {
        w->init = 1;
        w->last_bytes = cur_bytes;
        w->frozen_sec = 0;
        w->tier = 0;
        return CLUSTERD_WD_NONE;
    }

    uint32_t db = cur_bytes - w->last_bytes;
    w->last_bytes = cur_bytes;

    /* 一旦字节率回到 >= 120 kbps，视为流完全正常，立即清零连续静止计数与升级档位 */
    if (db >= CLUSTERD_WD_LOW_BYTES_PER_SEC) {
        w->frozen_sec = 0;
        w->tier = 0;
        return CLUSTERD_WD_NONE;
    }

    /* 非导航、低速/停车或 NaN 车速时不判定为行车假死 */
    if (!nav || !(speed_kmh >= CLUSTERD_WD_MIN_SPEED_KMH)) {
        w->frozen_sec = 0;
        return CLUSTERD_WD_NONE;
    }

    w->frozen_sec++;
    if (w->frozen_sec >= CLUSTERD_WD_FROZEN_SECS &&
        (!w->has_woken || now_mono - w->last_wake_sec >= CLUSTERD_WD_COOLDOWN_SECS)) {
        w->has_woken = 1;
        w->last_wake_sec = now_mono;
        w->frozen_sec = 0;
        w->seq++;
        if (w->tier == 0) {
            w->tier = 1;
            if (cmd_out && cmd_cap > 0) snprintf(cmd_out, cmd_cap, "idr #w%u\n", w->seq);
            return CLUSTERD_WD_SEND_IDR;
        }
        if (cmd_out && cmd_cap > 0) snprintf(cmd_out, cmd_cap, "wake 1 #w%u\n", w->seq);
        return CLUSTERD_WD_SEND_WAKE1;
    }
    return CLUSTERD_WD_NONE;
}

#endif /* TOUAREG_CLUSTERD_WD_H */
