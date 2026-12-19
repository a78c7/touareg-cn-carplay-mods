/* SPDX-License-Identifier: CC-BY-NC-SA-4.0 */
#ifndef CL_DISPLAY_EVENTS_H
#define CL_DISPLAY_EVENTS_H

#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include "cl_flash_ring.h"

/* Per-process bounded failure telemetry. No file access, allocation or
 * waiting for a consumer on the rendering path. Worker lives until exit. */
enum cl_event_kind {
    CL_PROBE_PASS, CL_PROBE_HOLD, CL_PROBE_UNSAFE, CL_PROBE_CLASSIC,
    CL_PROBE_ONLY, CL_BLIT_FAIL, CL_SYNC_FAIL, CL_SWAP_FAIL, CL_OVERLAY_FAIL, CL_POST_FAIL,
    CL_EVENT_KINDS
};
typedef struct {
    uint64_t mono_ms, wall_ms;
    unsigned frame, seq, count;
    int kind, slot, rc, err;
} cl_display_event;
typedef struct {
    uint64_t last_ms;
    unsigned count, emitted;
} cl_event_limit;
static cl_event_limit cl_limits[CL_EVENT_KINDS];
static cl_display_event cl_events[16];
static unsigned cl_take, cl_put;
static int cl_events_enabled;
static pthread_mutex_t cl_event_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cl_event_ready = PTHREAD_COND_INITIALIZER;

/* Per kind: first two, then at most once per 10 s, <= 24 lines per run.
 * Each kind has a single producer (decoder, GLES or standalone overlay). */
static void cl_note_event(enum cl_event_kind kind, unsigned frame, unsigned seq,
                          int slot, int rc, int err) {
    if (!cl_events_enabled || (unsigned)kind >= CL_EVENT_KINDS) return;
    cl_event_limit *lim = &cl_limits[kind];
    ++lim->count;
    if (lim->emitted >= 24) return;
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) return;
    uint64_t ms = (uint64_t)t.tv_sec * 1000u + t.tv_nsec / 1000000u;
    if (lim->emitted >= 2 && ms - lim->last_ms < 10000u) return;
    uint64_t wall = 0;
    if (clock_gettime(CLOCK_REALTIME, &t) == 0)
        wall = (uint64_t)t.tv_sec * 1000u + t.tv_nsec / 1000000u;
    if (pthread_mutex_trylock(&cl_event_lock) != 0) return;
    if (cl_put - cl_take < 16u) {
        cl_events[cl_put++ % 16u] = (cl_display_event){
            ms, wall, frame, seq, lim->count, kind, slot, rc, err };
        lim->emitted++;
        lim->last_ms = ms;
        pthread_cond_signal(&cl_event_ready);
    }
    pthread_mutex_unlock(&cl_event_lock);
}

static int cl_format_event(char *line, size_t cap, const cl_display_event *e) {
    static const char *const labels[] = {
        "sample_pass","sample_hold","no_sample","classic","probe_only",
        "blit","sync","egl","overlay","post"
    };
    return snprintf(line, cap,
        "[%llu] DISPLAY_EVT %s wall_ms=%llu pid=%d frame=%u seq=%u slot=%d rc=%d err=%d n=%u\n",
        (unsigned long long)e->mono_ms, labels[e->kind], (unsigned long long)e->wall_ms,
        (int)getpid(), e->frame, e->seq, e->slot, e->rc, e->err, e->count);
}

static void *cl_event_worker(void *unused) {
    (void)unused;
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGUSR1);
    sigaddset(&mask, SIGUSR2);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGINT);
    pthread_sigmask(SIG_BLOCK, &mask, NULL);
    time_t last_mark_mt = 0;
    uint32_t last_mark_seq = 0u;
    for (;;) {
        int have_evt = 0;
        cl_display_event e;
        memset(&e, 0, sizeof(e));
        pthread_mutex_lock(&cl_event_lock);
        if (cl_take == cl_put) {
            struct timespec ts;
            if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
                ts.tv_nsec += 500000000L;
                if (ts.tv_nsec >= 1000000000L) {
                    ts.tv_sec += 1;
                    ts.tv_nsec -= 1000000000L;
                }
                (void)pthread_cond_timedwait(&cl_event_ready, &cl_event_lock, &ts);
            }
        }
        if (cl_take != cl_put) {
            e = cl_events[cl_take++ % 16u];
            have_evt = 1;
        }
        pthread_mutex_unlock(&cl_event_lock);
        if (have_evt) {
            char line[224];
            int n = cl_format_event(line, sizeof line, &e);
            if (n > 0 && (size_t)n < sizeof line) {
                cl_flash_ring_note_line(line);
                /* Same bounded startup/diagnostic log already collected by netd.
                 * Separate descriptor avoids racing rdbg's counters or sharing offsets. */
                int fd = open("/tmp/cl_render_dbg", O_WRONLY | O_APPEND | O_NONBLOCK);
                if (fd >= 0) {
                    (void)write(fd, line, (size_t)n);
                    close(fd);
                }
            }
        }
        cl_flash_ring_worker_tick(CL_FLASH_MARK_REQ_PATH, CL_FLASH_RING_PATH,
                                  &last_mark_mt, &last_mark_seq);
    }
    return NULL;
}

static int cl_events_start(void) {
    pthread_t tid;
    pthread_attr_t attr;
    if (pthread_attr_init(&attr) != 0) return 0;
    if (pthread_attr_setstacksize(&attr, 65536u) == 0 &&
        pthread_create(&tid, &attr, cl_event_worker, NULL) == 0) {
        pthread_detach(tid);
        cl_events_enabled = 1;
    }
    pthread_attr_destroy(&attr);
    return cl_events_enabled;
}
#endif
