/*
 * touareg_state_shm.h — 无锁 Seqlock 共享内存（/touareg_dash_shm）与 lo0 UDP 轻量桥协议定义
 *
 * 物理基元：
 *   - 实车 pfctl -sr 首条规则已确认 pass quick on lo0 all，J9 通过 127.0.0.1:47201
 *     无连接 UDP 单包推送遥测（D）、媒体（M）与按键（K）事件给 clusterd；
 *   - clusterd 单写者写入本 Seqlock 共享内存并节流镜像至 /tmp/dash.state（兼容旧读端与诊断），
 *     cl_render 与 touareg_netd 零 syscall、零 O_TRUNC 半写撕裂直读最新一致快照。
 *
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0 OR CC-BY-NC-SA-4.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Dual-licensed:
 *   - PolyForm Noncommercial License 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (standalone / original components)
 *   - CC BY-NC-SA 4.0 without Additional Terms (when compiled into src/cl_render / cl_render)
 */
#ifndef TOUAREG_STATE_SHM_H
#define TOUAREG_STATE_SHM_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#define TOUAREG_STATE_SHM_NAME   "/touareg_dash_shm"
#define TOUAREG_STATE_SHM_MAGIC  0x54445348u /* "TDSH" */
#define TOUAREG_STATE_SHM_VER    2u
#define TOUAREG_UDP_BRIDGE_PORT  47201
#define TOUAREG_DASH_LINE_CAP    1920u
#define TOUAREG_MEDIA_LINE_CAP   4096u

typedef struct {
    volatile uint32_t magic;
    volatile uint32_t version;
    volatile uint32_t dash_seq;          /* 偶数=稳定，奇数=写入中 */
    volatile uint32_t dash_len;
    volatile uint64_t dash_mono_ms;      /* clusterd 写入时的 CLOCK_MONOTONIC 毫秒时间戳 */
    char              dash_line[TOUAREG_DASH_LINE_CAP];
    volatile uint32_t media_seq;         /* 偶数=稳定，奇数=写入中 */
    volatile uint32_t media_len;
    volatile uint64_t media_mono_ms;
    char              media_line[TOUAREG_MEDIA_LINE_CAP];
} touareg_state_shm_t;

static inline void touareg_shm_init(touareg_state_shm_t *s) {
    if (!s) return;
    memset((void *)s, 0, sizeof(*s));
    s->version = TOUAREG_STATE_SHM_VER;
    __sync_synchronize();
    s->magic = TOUAREG_STATE_SHM_MAGIC;
}

static inline void touareg_shm_write_dash(touareg_state_shm_t *s, const char *line,
                                          size_t len, uint64_t mono_ms) {
    if (!s || !line || len == 0) return;
    if (len >= TOUAREG_DASH_LINE_CAP) len = TOUAREG_DASH_LINE_CAP - 1u;
    uint32_t seq = s->dash_seq;
    if (seq & 1u) seq++;
    s->dash_seq = seq + 1u;
    __sync_synchronize();
    memcpy(s->dash_line, line, len);
    s->dash_line[len] = '\0';
    s->dash_len = (uint32_t)len;
    s->dash_mono_ms = mono_ms;
    __sync_synchronize();
    s->dash_seq = seq + 2u;
}

static inline void touareg_shm_write_media(touareg_state_shm_t *s, const char *line,
                                           size_t len, uint64_t mono_ms) {
    if (!s || !line || len == 0) return;
    if (len >= TOUAREG_MEDIA_LINE_CAP) len = TOUAREG_MEDIA_LINE_CAP - 1u;
    uint32_t seq = s->media_seq;
    if (seq & 1u) seq++;
    s->media_seq = seq + 1u;
    __sync_synchronize();
    memcpy(s->media_line, line, len);
    s->media_line[len] = '\0';
    s->media_len = (uint32_t)len;
    s->media_mono_ms = mono_ms;
    __sync_synchronize();
    s->media_seq = seq + 2u;
}

/* 读端无锁 Seqlock 读取：成功返回 1（写入 out/out_len/out_mono_ms/out_seq），未就绪或并发撕裂返回 0 */
static inline int touareg_shm_read_dash(const touareg_state_shm_t *s, char *out, size_t out_cap,
                                        uint64_t *out_mono_ms, uint32_t *out_seq) {
    if (!s || !out || out_cap < 2u) return 0;
    if (s->magic != TOUAREG_STATE_SHM_MAGIC || s->version != TOUAREG_STATE_SHM_VER) return 0;
    for (int tries = 0; tries < 4; tries++) {
        uint32_t s1 = s->dash_seq;
        __sync_synchronize();
        if (s1 == 0u || (s1 & 1u)) continue;
        uint32_t len = s->dash_len;
        uint64_t ts  = s->dash_mono_ms;
        if (len == 0u || len >= TOUAREG_DASH_LINE_CAP) continue;
        size_t copy_n = len < (out_cap - 1u) ? (size_t)len : (out_cap - 1u);
        memcpy(out, s->dash_line, copy_n);
        out[copy_n] = '\0';
        __sync_synchronize();
        uint32_t s2 = s->dash_seq;
        if (s1 == s2) {
            if (out_mono_ms) *out_mono_ms = ts;
            if (out_seq) *out_seq = s1;
            return 1;
        }
    }
    return 0;
}

static inline int touareg_shm_read_media(const touareg_state_shm_t *s, char *out, size_t out_cap,
                                         uint64_t *out_mono_ms, uint32_t *out_seq) {
    if (!s || !out || out_cap < 2u) return 0;
    if (s->magic != TOUAREG_STATE_SHM_MAGIC || s->version != TOUAREG_STATE_SHM_VER) return 0;
    for (int tries = 0; tries < 4; tries++) {
        uint32_t s1 = s->media_seq;
        __sync_synchronize();
        if (s1 == 0u || (s1 & 1u)) continue;
        uint32_t len = s->media_len;
        uint64_t ts  = s->media_mono_ms;
        if (len == 0u || len >= TOUAREG_MEDIA_LINE_CAP) continue;
        size_t copy_n = len < (out_cap - 1u) ? (size_t)len : (out_cap - 1u);
        memcpy(out, s->media_line, copy_n);
        out[copy_n] = '\0';
        __sync_synchronize();
        uint32_t s2 = s->media_seq;
        if (s1 == s2) {
            if (out_mono_ms) *out_mono_ms = ts;
            if (out_seq) *out_seq = s1;
            return 1;
        }
    }
    return 0;
}

#endif /* TOUAREG_STATE_SHM_H */
