/*
 * cl_flash_ring.h — 偶发 0.1s 整屏闪屏持久化有界环形诊断留痕（纯 C99，零动态分配，零 /tmp rename）
 *
 * SPDX-License-Identifier: CC-BY-NC-SA-4.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Derived from fifthBro/mh2p-cluster; licensed under CC BY-NC-SA 4.0
 * FREE & OPEN SOURCE — STRICTLY PROHIBITED FOR COMMERCIAL SALE.
 */
#ifndef CL_FLASH_RING_H
#define CL_FLASH_RING_H

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CL_FLASH_RING_PATH     "/tmp/cl_flash_ring.log"
#define CL_FLASH_MARK_REQ_PATH "/tmp/cl_flash_mark_req"
#define CL_FLASH_SAMPLES       256u
#define CL_FLASH_EVENTS        96u
#define CL_FLASH_EVT_LEN       160u
#define CL_FLASH_DUMP_CAP      (24u * 1024u)

typedef struct {
    uint64_t mono_ms;
    uint32_t gap_ms;
    uint32_t swap_ms;
    uint32_t seq;
    uint16_t luma;
    uint16_t edges;
    int16_t  didx;
    uint8_t  ok;
    uint8_t  sparse;
    int32_t  err;
} cl_flash_sample_t;

typedef struct {
    pthread_mutex_t mx;
    int      inited;
    char     mode[24];
    int      win_w, win_h, win_bufs, opt_flags;
    uint32_t spike_gap_ms;
    uint32_t spike_swap_ms;

    cl_flash_sample_t samples[CL_FLASH_SAMPLES];
    uint32_t sample_put;

    char     events[CL_FLASH_EVENTS][CL_FLASH_EVT_LEN];
    uint32_t evt_put;

    uint32_t swaps;
    uint32_t skips;
    uint32_t spikes;
    uint32_t errors;
    uint32_t dark_drops;
    uint32_t max_gap_ms;
    uint32_t max_swap_ms;
    uint32_t hb_swaps;
    uint32_t hb_skips;
    uint32_t hb_spikes;
    uint32_t hb_max_gap_ms;
    uint32_t hb_max_swap_ms;
    uint16_t last_luma;
    uint16_t last_edges;
    uint16_t hb_min_luma;
    uint16_t hb_max_luma;

    uint64_t last_present_ms;
    uint64_t last_spike_evt_ms;
    uint32_t spike_evt_cnt;
    uint64_t last_hb_ms;
    uint64_t last_flush_ms;
    int      dirty;
    int      flush_now;
    int      has_mark;
    uint32_t mark_seq;
    uint64_t mark_mono_ms;
    uint64_t mark_wall_ms;
} cl_flash_ring_t;

static cl_flash_ring_t g_cl_flash_ring = {
    .mx = PTHREAD_MUTEX_INITIALIZER,
    .spike_gap_ms = 60u,
    .spike_swap_ms = 45u,
    .hb_min_luma = 65535u
};

/* 卡外接矩形（2 像素水平对齐，供 dash_overlay_opt 缩窗与主机单测共用） */
static inline int cl_overlay_calc_bbox(int full_w, int full_h,
                                       const int ben[2], const int bx[2], const int by[2],
                                       const int bw[2], const int bh[2],
                                       int *ox, int *oy, int *ow, int *oh) {
    int x0 = full_w, y0 = full_h, x1 = 0, y1 = 0, found = 0;
    for (int i = 0; i < 2; i++) {
        if (!ben[i] || bw[i] <= 0 || bh[i] <= 0) continue;
        int lx0 = bx[i] < 0 ? 0 : bx[i];
        int ly0 = by[i] < 0 ? 0 : by[i];
        int lx1 = (bx[i] + bw[i] > full_w) ? full_w : (bx[i] + bw[i]);
        int ly1 = (by[i] + bh[i] > full_h) ? full_h : (by[i] + bh[i]);
        if (lx1 <= lx0 || ly1 <= ly0) continue;
        if (lx0 < x0) x0 = lx0;
        if (ly0 < y0) y0 = ly0;
        if (lx1 > x1) x1 = lx1;
        if (ly1 > y1) y1 = ly1;
        found = 1;
    }
    if (!found) {
        *ox = 0; *oy = 0; *ow = full_w; *oh = full_h;
        return 0;
    }
    if (x0 & 1) x0--;
    if ((x1 - x0) & 1) {
        if (x1 < full_w) x1++;
        else if (x0 > 0) x0--;
    }
    *ox = x0; *oy = y0; *ow = x1 - x0; *oh = y1 - y0;
    return 1;
}

static inline uint64_t cl_flash_now_mono_ms(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) return 0ULL;
    return (uint64_t)t.tv_sec * 1000ULL + (uint64_t)(t.tv_nsec / 1000000L);
}

static inline uint64_t cl_flash_now_wall_ms(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_REALTIME, &t) != 0) return 0ULL;
    return (uint64_t)t.tv_sec * 1000ULL + (uint64_t)(t.tv_nsec / 1000000L);
}

static inline void cl_flash_push_evt_locked(const char *msg) {
    if (!msg || !msg[0]) return;
    char *dst = g_cl_flash_ring.events[g_cl_flash_ring.evt_put % CL_FLASH_EVENTS];
    size_t n = strlen(msg);
    while (n > 0u && (msg[n - 1u] == '\n' || msg[n - 1u] == '\r')) n--;
    if (n >= CL_FLASH_EVT_LEN) n = CL_FLASH_EVT_LEN - 1u;
    memcpy(dst, msg, n);
    dst[n] = '\0';
    g_cl_flash_ring.evt_put++;
    g_cl_flash_ring.dirty = 1;
}

static inline void cl_flash_ring_init(const char *mode, int ww, int wh, int bufs, int opt_flags) {
    pthread_mutex_lock(&g_cl_flash_ring.mx);
    uint64_t ms = cl_flash_now_mono_ms();
    uint64_t wall = cl_flash_now_wall_ms();
    snprintf(g_cl_flash_ring.mode, sizeof(g_cl_flash_ring.mode), "%s", mode ? mode : "unknown");
    g_cl_flash_ring.win_w = ww;
    g_cl_flash_ring.win_h = wh;
    g_cl_flash_ring.win_bufs = bufs;
    g_cl_flash_ring.opt_flags = opt_flags;
    g_cl_flash_ring.spike_gap_ms = (mode && strcmp(mode, "dash_overlay") == 0) ? 160u : 60u;
    g_cl_flash_ring.spike_swap_ms = 45u;
    g_cl_flash_ring.sample_put = 0;
    g_cl_flash_ring.evt_put = 0;
    g_cl_flash_ring.swaps = 0;
    g_cl_flash_ring.skips = 0;
    g_cl_flash_ring.spikes = 0;
    g_cl_flash_ring.errors = 0;
    g_cl_flash_ring.dark_drops = 0;
    g_cl_flash_ring.max_gap_ms = 0;
    g_cl_flash_ring.max_swap_ms = 0;
    g_cl_flash_ring.hb_swaps = 0;
    g_cl_flash_ring.hb_skips = 0;
    g_cl_flash_ring.hb_spikes = 0;
    g_cl_flash_ring.hb_max_gap_ms = 0;
    g_cl_flash_ring.hb_max_swap_ms = 0;
    g_cl_flash_ring.last_luma = 0;
    g_cl_flash_ring.last_edges = 0;
    g_cl_flash_ring.hb_min_luma = 65535u;
    g_cl_flash_ring.hb_max_luma = 0;
    g_cl_flash_ring.last_present_ms = 0;
    g_cl_flash_ring.last_spike_evt_ms = 0;
    g_cl_flash_ring.spike_evt_cnt = 0;
    g_cl_flash_ring.last_hb_ms = ms;
    g_cl_flash_ring.last_flush_ms = 0;
    g_cl_flash_ring.has_mark = 0;
    g_cl_flash_ring.mark_seq = 0;
    g_cl_flash_ring.mark_mono_ms = 0;
    g_cl_flash_ring.mark_wall_ms = 0;
    g_cl_flash_ring.inited = 1;
    char line[CL_FLASH_EVT_LEN];
    snprintf(line, sizeof(line),
             "[%llu] START wall_ms=%llu mode=%s pid=%d win=%dx%d bufs=%d opt=0x%x spike_gap>%ums",
             (unsigned long long)ms, (unsigned long long)wall,
             g_cl_flash_ring.mode, (int)getpid(), ww, wh, bufs, opt_flags,
             (unsigned)g_cl_flash_ring.spike_gap_ms);
    cl_flash_push_evt_locked(line);
    g_cl_flash_ring.flush_now = 1;
    pthread_mutex_unlock(&g_cl_flash_ring.mx);
}

/* 非阻塞记录（渲染线程调用，抢不到锁立即跳过避免抖动） */
static inline void cl_flash_ring_note_line(const char *line) {
    if (!line || !line[0]) return;
    if (pthread_mutex_trylock(&g_cl_flash_ring.mx) != 0) return;
    cl_flash_push_evt_locked(line);
    pthread_mutex_unlock(&g_cl_flash_ring.mx);
}

static inline void cl_flash_ring_record_skip(void) {
    if (pthread_mutex_trylock(&g_cl_flash_ring.mx) != 0) return;
    g_cl_flash_ring.skips++;
    g_cl_flash_ring.hb_skips++;
    pthread_mutex_unlock(&g_cl_flash_ring.mx);
}

static inline void cl_flash_ring_note_dark_drop(uint64_t mono_ms, uint64_t wall_ms,
                                                unsigned frames, unsigned dur_ms,
                                                int base_l, int min_l, int rec_l,
                                                int base_e, int rec_e, int didx) {
    if (pthread_mutex_trylock(&g_cl_flash_ring.mx) != 0) return;
    g_cl_flash_ring.dark_drops++;
    char line[CL_FLASH_EVT_LEN];
    snprintf(line, sizeof(line),
             "[%llu] DARK_DROP wall_ms=%llu frames=%u dur_ms=%u base_l=%d min_l=%d rec_l=%d base_e=%d rec_e=%d didx=%d",
             (unsigned long long)mono_ms, (unsigned long long)wall_ms,
             frames, dur_ms, base_l, min_l, rec_l, base_e, rec_e, didx);
    cl_flash_push_evt_locked(line);
    g_cl_flash_ring.flush_now = 1;
    pthread_mutex_unlock(&g_cl_flash_ring.mx);
}

static inline void cl_flash_ring_record_present(uint64_t mono_ms, uint64_t wall_ms,
                                                uint32_t swap_ms, uint32_t seq, int didx,
                                                uint16_t luma, uint16_t edges,
                                                int ok, int err, int expect_sparse) {
    if (pthread_mutex_trylock(&g_cl_flash_ring.mx) != 0) return;
    uint32_t gap_ms = 0u;
    if (g_cl_flash_ring.last_present_ms > 0ULL && mono_ms >= g_cl_flash_ring.last_present_ms) {
        uint64_t d = mono_ms - g_cl_flash_ring.last_present_ms;
        gap_ms = (d > 600000ULL) ? 600000u : (uint32_t)d;
    }
    g_cl_flash_ring.last_present_ms = mono_ms;
    g_cl_flash_ring.swaps++;
    g_cl_flash_ring.hb_swaps++;
    if (gap_ms > g_cl_flash_ring.max_gap_ms) g_cl_flash_ring.max_gap_ms = gap_ms;
    if (swap_ms > g_cl_flash_ring.max_swap_ms) g_cl_flash_ring.max_swap_ms = swap_ms;
    if (gap_ms > g_cl_flash_ring.hb_max_gap_ms) g_cl_flash_ring.hb_max_gap_ms = gap_ms;
    if (swap_ms > g_cl_flash_ring.hb_max_swap_ms) g_cl_flash_ring.hb_max_swap_ms = swap_ms;
    g_cl_flash_ring.last_luma = luma;
    g_cl_flash_ring.last_edges = edges;
    if (luma < g_cl_flash_ring.hb_min_luma) g_cl_flash_ring.hb_min_luma = luma;
    if (luma > g_cl_flash_ring.hb_max_luma) g_cl_flash_ring.hb_max_luma = luma;

    cl_flash_sample_t *s = &g_cl_flash_ring.samples[g_cl_flash_ring.sample_put % CL_FLASH_SAMPLES];
    s->mono_ms = mono_ms;
    s->gap_ms = gap_ms;
    s->swap_ms = swap_ms;
    s->seq = seq;
    s->luma = luma;
    s->edges = edges;
    s->didx = (int16_t)didx;
    s->ok = ok ? 1u : 0u;
    s->sparse = expect_sparse ? 1u : 0u;
    s->err = err;
    g_cl_flash_ring.sample_put++;

    int is_spike = (!expect_sparse && gap_ms > g_cl_flash_ring.spike_gap_ms) ||
                   (swap_ms > g_cl_flash_ring.spike_swap_ms);
    if (!ok) {
        g_cl_flash_ring.errors++;
        char line[CL_FLASH_EVT_LEN];
        snprintf(line, sizeof(line),
                 "[%llu] PRESENT_ERR wall_ms=%llu gap=%ums swap=%ums seq=%u didx=%d err=0x%x l=%u e=%u",
                 (unsigned long long)mono_ms, (unsigned long long)wall_ms,
                 (unsigned)gap_ms, (unsigned)swap_ms, (unsigned)seq, didx, (unsigned)err,
                 (unsigned)luma, (unsigned)edges);
        cl_flash_push_evt_locked(line);
        g_cl_flash_ring.flush_now = 1;
    } else if (is_spike) {
        g_cl_flash_ring.spikes++;
        g_cl_flash_ring.hb_spikes++;
        if (g_cl_flash_ring.spike_evt_cnt < 4u ||
            mono_ms - g_cl_flash_ring.last_spike_evt_ms >= 1000ULL) {
            g_cl_flash_ring.spike_evt_cnt++;
            g_cl_flash_ring.last_spike_evt_ms = mono_ms;
            char line[CL_FLASH_EVT_LEN];
            snprintf(line, sizeof(line),
                     "[%llu] SPIKE gap=%ums swap=%ums seq=%u didx=%d l=%u e=%u",
                     (unsigned long long)mono_ms, (unsigned)gap_ms, (unsigned)swap_ms,
                     (unsigned)seq, didx, (unsigned)luma, (unsigned)edges);
            cl_flash_push_evt_locked(line);
        }
    }

    if (g_cl_flash_ring.last_hb_ms == 0ULL) g_cl_flash_ring.last_hb_ms = mono_ms;
    if (mono_ms - g_cl_flash_ring.last_hb_ms >= 10000ULL) {
        unsigned min_l = (g_cl_flash_ring.hb_min_luma == 65535u) ? 0u : g_cl_flash_ring.hb_min_luma;
        char line[CL_FLASH_EVT_LEN];
        snprintf(line, sizeof(line),
                 "[%llu] HB swaps=%u skips=%u spikes=%u max_gap=%ums max_swap=%ums luma=%u..%u dark=%u err=%u",
                 (unsigned long long)mono_ms,
                 (unsigned)g_cl_flash_ring.hb_swaps, (unsigned)g_cl_flash_ring.hb_skips,
                 (unsigned)g_cl_flash_ring.hb_spikes, (unsigned)g_cl_flash_ring.hb_max_gap_ms,
                 (unsigned)g_cl_flash_ring.hb_max_swap_ms, min_l, (unsigned)g_cl_flash_ring.hb_max_luma,
                 (unsigned)g_cl_flash_ring.dark_drops, (unsigned)g_cl_flash_ring.errors);
        cl_flash_push_evt_locked(line);
        g_cl_flash_ring.last_hb_ms = mono_ms;
        g_cl_flash_ring.hb_swaps = 0;
        g_cl_flash_ring.hb_skips = 0;
        g_cl_flash_ring.hb_spikes = 0;
        g_cl_flash_ring.hb_max_gap_ms = 0;
        g_cl_flash_ring.hb_max_swap_ms = 0;
        g_cl_flash_ring.hb_min_luma = 65535u;
        g_cl_flash_ring.hb_max_luma = 0;
    }
    pthread_mutex_unlock(&g_cl_flash_ring.mx);
}

static inline size_t cl_flash_ring_format_dump(char *out, size_t cap,
                                               uint32_t mark_seq, uint64_t mark_mono_ms,
                                               uint64_t mark_wall_ms) {
    if (!out || cap < 256u) return 0u;
    size_t l = 0u;
    pthread_mutex_lock(&g_cl_flash_ring.mx);
    uint64_t now_ms = cl_flash_now_mono_ms();
    int n = snprintf(out + l, cap - l,
        "mode=%s win=%dx%d bufs=%d opt=0x%x swaps=%u skips=%u spikes=%u errors=%u dark_drops=%u max_gap=%ums max_swap=%ums\n",
        g_cl_flash_ring.inited ? g_cl_flash_ring.mode : "uninit",
        g_cl_flash_ring.win_w, g_cl_flash_ring.win_h, g_cl_flash_ring.win_bufs,
        g_cl_flash_ring.opt_flags,
        (unsigned)g_cl_flash_ring.swaps, (unsigned)g_cl_flash_ring.skips,
        (unsigned)g_cl_flash_ring.spikes, (unsigned)g_cl_flash_ring.errors,
        (unsigned)g_cl_flash_ring.dark_drops,
        (unsigned)g_cl_flash_ring.max_gap_ms, (unsigned)g_cl_flash_ring.max_swap_ms);
    if (n > 0 && (size_t)n < cap - l) l += (size_t)n;

    if (mark_seq > 0u) {
        g_cl_flash_ring.has_mark = 1;
        g_cl_flash_ring.mark_seq = mark_seq;
        g_cl_flash_ring.mark_mono_ms = mark_mono_ms;
        g_cl_flash_ring.mark_wall_ms = mark_wall_ms;
    }
    if (g_cl_flash_ring.has_mark) {
        n = snprintf(out + l, cap - l,
            "last_mark: seq=%u mono_ms=%llu wall_ms=%llu\n",
            (unsigned)g_cl_flash_ring.mark_seq,
            (unsigned long long)g_cl_flash_ring.mark_mono_ms,
            (unsigned long long)g_cl_flash_ring.mark_wall_ms);
        if (n > 0 && (size_t)n < cap - l) l += (size_t)n;
    }

    uint32_t e_cnt = g_cl_flash_ring.evt_put < CL_FLASH_EVENTS ? g_cl_flash_ring.evt_put : CL_FLASH_EVENTS;
    uint32_t e_start = g_cl_flash_ring.evt_put - e_cnt;
    n = snprintf(out + l, cap - l, "--- events (%u) ---\n", (unsigned)e_cnt);
    if (n > 0 && (size_t)n < cap - l) l += (size_t)n;
    for (uint32_t i = 0; i < e_cnt && l + CL_FLASH_EVT_LEN + 8u < cap; i++) {
        const char *ev = g_cl_flash_ring.events[(e_start + i) % CL_FLASH_EVENTS];
        n = snprintf(out + l, cap - l, "%s\n", ev);
        if (n > 0 && (size_t)n < cap - l) l += (size_t)n;
    }

    /* 输出最近 ~5s 的帧级节奏快照（或无标记时仅输出最近 24 帧） */
    uint32_t s_cnt = g_cl_flash_ring.sample_put < CL_FLASH_SAMPLES ? g_cl_flash_ring.sample_put : CL_FLASH_SAMPLES;
    uint32_t s_start = g_cl_flash_ring.sample_put - s_cnt;
    uint64_t ref_ms = g_cl_flash_ring.has_mark && g_cl_flash_ring.mark_mono_ms > 0ULL
                    ? g_cl_flash_ring.mark_mono_ms : now_ms;
    uint64_t win_ms = g_cl_flash_ring.has_mark ? 5500ULL : 2000ULL;
    uint32_t first_idx = s_cnt;
    for (uint32_t i = 0; i < s_cnt; i++) {
        const cl_flash_sample_t *sm = &g_cl_flash_ring.samples[(s_start + i) % CL_FLASH_SAMPLES];
        if (ref_ms >= sm->mono_ms && (ref_ms - sm->mono_ms) <= win_ms) {
            first_idx = i;
            break;
        }
    }
    if (first_idx == s_cnt && s_cnt > 0u) {
        first_idx = s_cnt > 24u ? s_cnt - 24u : 0u;
    }
    uint32_t show_cnt = s_cnt - first_idx;
    if (!g_cl_flash_ring.has_mark && show_cnt > 24u) {
        first_idx = s_cnt - 24u;
        show_cnt = 24u;
    }
    n = snprintf(out + l, cap - l, "--- frames (%u) ---\n", (unsigned)show_cnt);
    if (n > 0 && (size_t)n < cap - l) l += (size_t)n;
    for (uint32_t i = first_idx; i < s_cnt && l + 96u < cap; i++) {
        const cl_flash_sample_t *sm = &g_cl_flash_ring.samples[(s_start + i) % CL_FLASH_SAMPLES];
        n = snprintf(out + l, cap - l,
            "%llu gap=%u swap=%u seq=%u d=%d l=%u e=%u ok=%u err=0x%x\n",
            (unsigned long long)sm->mono_ms, (unsigned)sm->gap_ms, (unsigned)sm->swap_ms,
            (unsigned)sm->seq, (int)sm->didx, (unsigned)sm->luma, (unsigned)sm->edges,
            (unsigned)sm->ok, (unsigned)sm->err);
        if (n > 0 && (size_t)n < cap - l) l += (size_t)n;
    }
    g_cl_flash_ring.dirty = 0;
    g_cl_flash_ring.flush_now = 0;
    g_cl_flash_ring.last_flush_ms = now_ms;
    pthread_mutex_unlock(&g_cl_flash_ring.mx);
    return l;
}

static inline int cl_flash_ring_flush_to(const char *path, uint32_t mark_seq,
                                         uint64_t mark_mono_ms, uint64_t mark_wall_ms) {
    if (!path) return -1;
    char *buf = (char *)malloc(CL_FLASH_DUMP_CAP);
    if (!buf) return -1;
    size_t len = cl_flash_ring_format_dump(buf, CL_FLASH_DUMP_CAP, mark_seq, mark_mono_ms, mark_wall_ms);
    int rc = -1;
    if (len > 0u) {
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (fd >= 0) {
            ssize_t w = write(fd, buf, len);
            if (w == (ssize_t)len) rc = 0;
            close(fd);
        }
    }
    free(buf);
    return rc;
}

/* 后台线程调用：按 2s 节流或 flush_now 落盘，并轮询用户「刚闪了」标记触发即时 5s 快照 */
static inline void cl_flash_ring_worker_tick(const char *req_path, const char *out_path,
                                             time_t *io_last_mt, uint32_t *io_last_seq) {
    uint32_t req_seq = 0u;
    uint64_t req_mono = 0ULL, req_wall = 0ULL;
    int got_mark = 0;
    struct stat st;
    if (req_path && stat(req_path, &st) == 0) {
        int fd = open(req_path, O_RDONLY);
        if (fd >= 0) {
            char rb[128];
            ssize_t rn = read(fd, rb, sizeof(rb) - 1u);
            close(fd);
            if (rn > 0) {
                rb[rn] = '\0';
                unsigned long s = 0, mm = 0, wm = 0;
                const char *ps = strstr(rb, "seq=");
                const char *pm = strstr(rb, "mono_ms=");
                const char *pw = strstr(rb, "wall_ms=");
                if (ps) s = strtoul(ps + 4, NULL, 10);
                if (pm) mm = strtoul(pm + 8, NULL, 10);
                if (pw) wm = strtoul(pw + 8, NULL, 10);
                if (s > 0u && ((uint32_t)s != *io_last_seq || st.st_mtime != *io_last_mt)) {
                    *io_last_mt = st.st_mtime;
                    *io_last_seq = (uint32_t)s;
                    req_seq = (uint32_t)s;
                    req_mono = (uint64_t)mm;
                    req_wall = (uint64_t)wm;
                    got_mark = 1;
                }
            }
        }
    }
    if (got_mark) {
        char line[CL_FLASH_EVT_LEN];
        snprintf(line, sizeof(line),
                 "[%llu] MARK_DUMP seq=%u mono_ms=%llu wall_ms=%llu",
                 (unsigned long long)cl_flash_now_mono_ms(), (unsigned)req_seq,
                 (unsigned long long)req_mono, (unsigned long long)req_wall);
        cl_flash_ring_note_line(line);
        (void)cl_flash_ring_flush_to(out_path ? out_path : CL_FLASH_RING_PATH,
                                     req_seq, req_mono, req_wall);
        return;
    }

    int need_flush = 0;
    uint64_t now_ms = cl_flash_now_mono_ms();
    pthread_mutex_lock(&g_cl_flash_ring.mx);
    if (g_cl_flash_ring.flush_now ||
        (g_cl_flash_ring.dirty && now_ms - g_cl_flash_ring.last_flush_ms >= 2000ULL)) {
        need_flush = 1;
    }
    pthread_mutex_unlock(&g_cl_flash_ring.mx);
    if (need_flush) {
        (void)cl_flash_ring_flush_to(out_path ? out_path : CL_FLASH_RING_PATH, 0u, 0ULL, 0ULL);
    }
}

#endif /* CL_FLASH_RING_H */
