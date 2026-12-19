/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */

/* clusterd: run the cluster renderer only while the phone streams the cluster video.
 * Watches flags bit0 of /cluster_h264_shm (set by cl_alt while stream 111 is live).
 * usage: clusterd <renderer path> [renderer args...] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "aeabi_shim.h"
#include "cl_conf_parse.h"
#include "clusterd_wd.h"
#include "touareg_state_shm.h"

#ifndef TOUAREG_VERSION
#define TOUAREG_VERSION "v25.0"
#endif

typedef struct { volatile uint32_t magic, write_pos, total_bytes, flags; } shm_head_t;

static touareg_state_shm_t *g_state_shm = NULL;

static time_t mono_sec(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) return ts.tv_sec;
    return time(NULL);
}

static uint64_t mono_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
    }
    return (uint64_t)mono_sec() * 1000ULL;
}

static void logm(const char *m, int v) {
    FILE *f = fopen("/tmp/clusterd.log", "a");
    if (f) { fprintf(f, "[%ld] %s %d\n", (long)time(NULL), m, v); fclose(f); }
}
/* v15: every request gets a ";#<n>" suffix so VWClusterNav sees a new string even when two requests land in
 * the same second or before it started (it ignores '#' groups). */
static void rebind(const char *seq) {
    static unsigned n; char b[160];
    int l = snprintf(b, sizeof b, "%s;#%ld-%u", seq, (long)time(NULL), ++n);
    if (l <= 0) return;
    if ((size_t)l >= sizeof b) l = (int)(sizeof b - 1u);
    int fd = open("/tmp/vwcn_rebind", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) { (void)write(fd, b, (size_t)l); close(fd); chmod("/tmp/vwcn_rebind", 0666); }
}
static void send_cmd(const char *c) {
    int fd = open("/tmp/cl_alt_cmd", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) {
        fchmod(fd, 0666);
        (void)write(fd, c, strlen(c));
        close(fd);
    }
}

/* ---- lo0 UDP (127.0.0.1:47201) 接收桥 + /touareg_dash_shm 无锁 Seqlock 单写者 ---- */
static char g_last_dash_mirror[TOUAREG_DASH_LINE_CAP];
static size_t g_last_dash_mirror_len = 0;
static uint64_t g_last_dash_mirror_ms = 0;
static uint32_t g_last_k_seq = 0;
static uint64_t g_last_k_ms = 0;

static void write_tmp_file_once(const char *path, const char *data, size_t len, int ensure_nl) {
    enum { MAX_TMP_CAP = (TOUAREG_MEDIA_LINE_CAP > TOUAREG_DASH_LINE_CAP ? TOUAREG_MEDIA_LINE_CAP : TOUAREG_DASH_LINE_CAP) };
    char buf[MAX_TMP_CAP + 4];
    if (len > MAX_TMP_CAP) len = MAX_TMP_CAP;
    memcpy(buf, data, len);
    if (ensure_nl && (len == 0 || buf[len - 1] != '\n')) buf[len++] = '\n';
    /* QNX /tmp (/dev/shmem) 不支持 rename()；避免 O_TRUNC 先清零，循环写满后再 ftruncate() 防短写截断 */
    int fd = open(path, O_WRONLY | O_CREAT, 0666);
    if (fd >= 0) {
        fchmod(fd, 0666);
        size_t off = 0;
        while (off < len) {
            ssize_t wn = write(fd, buf + off, len - off);
            if (wn < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (wn == 0) break;
            off += (size_t)wn;
        }
        if (off == len) {
            if (ftruncate(fd, (off_t)len) < 0) {}
        }
        close(fd);
    }
}

static void state_shm_init(void) {
    int fd = shm_open(TOUAREG_STATE_SHM_NAME, O_RDWR | O_CREAT, 0666);
    if (fd < 0) {
        logm("state_shm open errno", errno);
        return;
    }
    fchmod(fd, 0666);
    if (ftruncate(fd, (off_t)sizeof(touareg_state_shm_t)) < 0) {
        logm("state_shm ftruncate errno", errno);
        close(fd);
        return;
    }
    void *p = mmap(NULL, sizeof(touareg_state_shm_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) {
        logm("state_shm mmap errno", errno);
        return;
    }
    g_state_shm = (touareg_state_shm_t *)p;
    touareg_shm_init(g_state_shm);
    logm("state_shm ready", (int)sizeof(touareg_state_shm_t));
}

static int udp_bridge_open(void) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        logm("udp_bridge socket errno", errno);
        return -1;
    }
    int on = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
#ifdef __QNXNTO__
    addr.sin_len = sizeof(addr);
#endif
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)TOUAREG_UDP_BRIDGE_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        logm("udp_bridge bind errno", errno);
        close(fd);
        return -1;
    }
    logm("udp_bridge listening port", TOUAREG_UDP_BRIDGE_PORT);
    return fd;
}

static void udp_bridge_handle_pkt(const char *buf, size_t n) {
    if (n < 4u || buf[1] != ' ') return;
    char kind = buf[0];
    if (kind != 'D' && kind != 'M' && kind != 'K') return;

    char *endp = NULL;
    unsigned long seq_ul = strtoul(buf + 2, &endp, 10);
    if (!endp || endp == buf + 2 || *endp != ' ') return;
    uint32_t seq = (uint32_t)seq_ul;
    const char *payload = endp + 1;
    size_t plen = (size_t)((buf + n) - payload);
    if (plen == 0u) return;

    uint64_t now_ms = mono_ms();
    if (kind == 'D') {
        while (plen > 0u && (payload[plen - 1u] == '\n' || payload[plen - 1u] == '\r')) plen--;
        if (plen == 0u) return;
        if (plen >= TOUAREG_DASH_LINE_CAP) plen = TOUAREG_DASH_LINE_CAP - 1u;
        if (g_state_shm) touareg_shm_write_dash(g_state_shm, payload, plen, now_ms);
        int changed = (plen != g_last_dash_mirror_len || memcmp(payload, g_last_dash_mirror, plen) != 0);
        if (g_last_dash_mirror_ms == 0ULL ||
            (changed && now_ms - g_last_dash_mirror_ms >= 250ULL) ||
            (now_ms - g_last_dash_mirror_ms >= 1000ULL)) {
            write_tmp_file_once("/tmp/dash.state", payload, plen, 1);
            memcpy(g_last_dash_mirror, payload, plen);
            g_last_dash_mirror[plen] = '\0';
            g_last_dash_mirror_len = plen;
            g_last_dash_mirror_ms = now_ms;
        }
    } else if (kind == 'M') {
        if (plen >= TOUAREG_MEDIA_LINE_CAP) plen = TOUAREG_MEDIA_LINE_CAP - 1u;
        if (g_state_shm) touareg_shm_write_media(g_state_shm, payload, plen, now_ms);
        write_tmp_file_once("/tmp/media.state", payload, plen, 1);
    } else if (kind == 'K') {
        while (plen > 0u && (payload[plen - 1u] == '\n' || payload[plen - 1u] == '\r')) plen--;
        if (plen == 0u || plen > 52u) return;
        for (size_t i = 0; i < plen; i++) {
            unsigned char c = (unsigned char)payload[i];
            if (c < 0x20u || c >= 0x7Fu) return;
        }
        /* 按 seq 去重（2s 窗口兼顾重复发包防抖与 J9 重启后 seq 回卷归 1） */
        if (seq != 0u && seq == g_last_k_seq && now_ms - g_last_k_ms < 2000ULL) return;
        g_last_k_seq = seq;
        g_last_k_ms = now_ms;

        char cmd[72];
        memcpy(cmd, payload, plen);
        cmd[plen] = '\0';
        if (strchr(cmd, '#') == NULL) {
            char full[80];
            snprintf(full, sizeof(full), "%s #%u\n", cmd, (unsigned)seq);
            send_cmd(full);
        } else {
            char full[80];
            snprintf(full, sizeof(full), "%s\n", cmd);
            send_cmd(full);
        }
    }
}

static void udp_bridge_drain(int ufd) {
    if (ufd < 0) return;
    char pkt[TOUAREG_MEDIA_LINE_CAP + 64u];
    for (int i = 0; i < 64; i++) {
        ssize_t r = recvfrom(ufd, pkt, sizeof(pkt) - 1u, 0, NULL, NULL);
        if (r <= 0) break;
        pkt[r] = '\0';
        udp_bridge_handle_pkt(pkt, (size_t)r);
    }
}

/* 使用单次 poll 切片替代 usleep，零额外线程即时消费 lo0 UDP 包 */
static void udp_bridge_wait(int ufd, int wait_ms) {
    if (ufd < 0) {
        if (wait_ms > 0) usleep((useconds_t)wait_ms * 1000u);
        return;
    }
    uint64_t end = mono_ms() + (uint64_t)(wait_ms > 0 ? wait_ms : 0);
    for (;;) {
        udp_bridge_drain(ufd);
        uint64_t now = mono_ms();
        if (now >= end) break;
        int rem = (int)(end - now);
        struct pollfd pfd;
        pfd.fd = ufd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int rc = poll(&pfd, 1, rem);
        if (rc < 0 && errno != EINTR) {
            usleep(20000);
            break;
        }
    }
}

/* v15 auto view area: rules in cl.conf ("rule=<app name part or *>,<1 navigating|0 not|*>,<area index>",
 * first match wins, else "va="). The app comes from source_name in /tmp/cluster_cp.state (e.g. 高德地图, 地图, 百度地图). */
static int read_file(const char *p, char *b, int cap) {
    int fd = open(p, O_RDONLY); if (fd < 0) return -1;
    int n = read(fd, b, cap - 1); close(fd);
    if (n < 0) n = 0; b[n] = 0; return n;
}
/* iAP2 ManeuverType of the next maneuver: -1 left-hand, 1 right-hand, 0 other (AMap shifts the car ~210 px
 * toward the side of the next turn while navigating; "turn=<app>,<area if left>,<area if right>" compensates) */
static int turn_side(int t) {
    switch (t) { case 1: case 4: case 13: case 20: case 22: case 24: return -1;
                 case 2: case 14: case 21: case 23: case 25: return 1; }
    return 0;
}
static void logs(const char *m) {
    FILE *f = fopen("/tmp/clusterd.log", "a");
    if (f) { fprintf(f, "[%ld] %s\n", (long)time(NULL), m); fclose(f); }
}
/* v19.3: AMap's turn shift is not reliable after a reconnect. Seen on the car (same spot, same right turn, same
 * area 14): when CarPlay reconnected while a guidance was already running, AMap sometimes kept the car centred
 * (no shift toward the turn), so the compensation pushed it ~210 px off; after the guidance was restarted on the
 * phone AMap shifted again and the compensation was right. Both cases send the same data to the head unit.
 * So the compensation applies only to a guidance that started during the current CarPlay session (app name
 * received, or guidance went from off to on more than 10 s after the session started); a guidance that was
 * already running when CarPlay connected gets none until a new guidance starts. Maneuver changes in that state
 * are logged to learn whether AMap starts shifting again by itself. */
static time_t g_sess_t;          /* start of the current cluster stream (set by main) */
static int g_fresh = -1;         /* -1 no guidance yet, 0 guidance was already running at connect, 1 started here */
static int g_prev_nav;
static char g_last_road[96];
static int g_mode;               /* amap_turn from dash.conf, read by pick_va */
/* 跨会话需在 new_stream 时归零的导航防抖状态，防止拔线重连后残留 2s 幽灵 nav=1 */
static int g_nav_state_valid;
static int g_nav_stable;
static int g_last_side;
static int g_last_lanes;
static uint64_t g_nav_off_since_ms;
static const char *const CL_CONF_PATHS[2] = {
    "/tmp/cl.conf",
    "/mnt/app/eso/bin/apps/cluster/cl.conf"
};
static int pick_va(char *app, int appcap, int *nav) {
    char st[16384];
    int side = 0, lanes = 0;
    app[0] = 0; *nav = 0;
    int rn = read_file("/tmp/cluster_cp.state", st, sizeof st);
    /* 必须校验完整性标记（含 current_slot: 且以换行收尾），屏蔽 dio_cluster.so O_TRUNC 写空瞬间；
     * 同时对退出导航施加 >= 2000ms 单调毫秒防抖，根治高速导航中 1 秒无故连切 auto va 1 -> va 0（2026-12-11 实车抓现行）。 */
    int complete = (rn > 0 && st[rn - 1] == '\n' && strstr(st, "current_slot:") != NULL);
    if (complete) {
        int sess = strstr(st, "session_active:b:true") != NULL, rs = -1, rg = -1;
        char *p = strstr(st, "\nroute_state:n:"); if (p) rs = atoi(p + 15);
        p = strstr(st, "\nsource_supports_rg:n:"); if (p) rg = atoi(p + 22);
        int raw_nav = sess && rs >= 1 && rs != 2 && rg != 0;
        p = strstr(st, "\nslot_0_type:n:"); if (p) side = turn_side(atoi(p + 15));
        lanes = strstr(st, "\nlane_active:b:true") || strstr(st, "\nlane_active:n:1");
        p = strstr(st, "\nsource_name:s:");
        if (p) { p += 15; int i = 0; while (p[i] && p[i] != '\n' && i < appcap - 1) { app[i] = p[i]; i++; } app[i] = 0; }
        p = strstr(st, "\nslot_0_road:s:");
        if (p && g_fresh == 0 && raw_nav) {
            char r[96]; int i = 0; p += 15;
            while (p[i] && p[i] != '\n' && i < (int)sizeof r - 1) { r[i] = p[i]; i++; } r[i] = 0;
            if (strcmp(r, g_last_road)) {
                char m[160]; snprintf(m, sizeof m, "resumed guidance: next maneuver now \"%s\" side %d", r, side);
                if (g_last_road[0]) logs(m);
                snprintf(g_last_road, sizeof g_last_road, "%s", r);
            }
        }
        g_nav_state_valid = 1;
        if (raw_nav) {
            g_nav_stable = 1;
            g_nav_off_since_ms = 0ULL;
            g_last_side = side;
            g_last_lanes = lanes;
        } else if (g_nav_stable) {
            uint64_t now_ms = mono_ms();
            if (now_ms == 0ULL) now_ms = 1ULL;
            if (g_nav_off_since_ms == 0ULL) g_nav_off_since_ms = now_ms;
            if (now_ms >= g_nav_off_since_ms && (now_ms - g_nav_off_since_ms) >= 2000ULL) {
                g_nav_stable = 0;
                g_nav_off_since_ms = 0ULL;
                g_last_side = 0;
                g_last_lanes = 0;
            } else {
                side = g_last_side;
                lanes = g_last_lanes;
            }
        }
    } else if (g_nav_state_valid && g_nav_stable) {
        uint64_t now_ms = mono_ms();
        if (now_ms == 0ULL) now_ms = 1ULL;
        if (g_nav_off_since_ms == 0ULL) g_nav_off_since_ms = now_ms;
        if (now_ms >= g_nav_off_since_ms && (now_ms - g_nav_off_since_ms) >= 2000ULL) {
            g_nav_stable = 0;
            g_nav_off_since_ms = 0ULL;
            g_last_side = 0;
            g_last_lanes = 0;
        } else {
            side = g_last_side;
            lanes = g_last_lanes;
        }
    }
    *nav = g_nav_stable;
    if (!*nav) {
        if (g_fresh != -1) logs("guidance ended");
        g_fresh = -1; g_last_road[0] = 0;
    } else if (g_fresh != 1 && (app[0] || (g_fresh == -1 && !g_prev_nav && mono_sec() - g_sess_t > 10))) {
        g_fresh = 1; logs(app[0] ? "guidance started in this session (app name received): turn compensation allowed" : "guidance started in this session: turn compensation allowed");
    } else if (g_fresh == -1) {
        g_fresh = 0; logs("guidance was already running when CarPlay connected: no turn compensation until a new guidance starts");
    }
    g_prev_nav = *nav;
    /* the phone sends the app name only at the start of a guidance session: keep the last one we saw.
     * v19.2: also across head-unit restarts (/mnt/ota survives them, /tmp does not): after a restart CarPlay
     * reconnects and a guidance that was already running continues without a name, so the app rules (and the AMap
     * turn compensation) did not apply until the guidance was restarted. Written only when the app changes. */
    static char last_app[64];
    if (!last_app[0] && read_file("/tmp/cl_last_app", last_app, sizeof last_app) < 0)
        read_file("/mnt/ota/modkit/cl_last_app", last_app, sizeof last_app);
    if (app[0] && strcmp(app, last_app)) {
        strncpy(last_app, app, sizeof last_app - 1);
        int fd = open("/tmp/cl_last_app", O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (fd >= 0) { write(fd, last_app, strlen(last_app)); close(fd); }
        fd = open("/mnt/ota/modkit/cl_last_app", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) { write(fd, last_app, strlen(last_app)); close(fd); }
    }
    else if (last_app[0]) { strncpy(app, last_app, appcap - 1); app[appcap - 1] = 0; }
    FILE *cf_fp = cl_conf_open_first(CL_CONF_PATHS, 2, 1, NULL);
    if (!cf_fp) return -1;
    /* v19.4: 3 = look at the picture (vision_va). Default 0 (off). 53 cluster screenshots from one drive: AMap puts the car at the centre of the safe area or
     * exactly ~213 px left/right of it, and the side follows the direction of the destination (the red line from the car),
     * not the next maneuver; after a reconnect it often does not shift at all. The head unit does not get the destination
     * direction, so a turn-based compensation is right only by chance. 1 = old turn-based compensation, 2 = auto as below.
     * v19.2: amap_turn in dash.conf (改装设置): 0 off, 1 on, 2 auto. AMap lane-level guidance does not move the
     * car toward the next turn, so the compensation would push it off-centre. The phone does not tell us that setting;
     * the clue is lane guidance data: two cars so far, the AMap that sends lanes is the one that does not shift the car.
     * Auto: once lanes were seen during the current guidance, compensation stays off until guidance ends.
     * Issue #44: stream dash.conf & cl.conf line-by-line via fgets (zero 2KB/8KB file-size truncation). */
    static int conf_trunc_logged = 0;
    int mode = 0, trunc_warn = 0;
    cl_conf_read_amap_turn("/mnt/app/eso/bin/apps/cluster/dash.conf", &mode, &trunc_warn);
    static int lanes_seen = 0;
    if (!*nav) lanes_seen = 0;
    else if (lanes && !lanes_seen) { lanes_seen = 1; FILE *lf = fopen("/tmp/clusterd.log", "a"); if (lf) { fprintf(lf, "[%ld] lane data in this guidance (amap_turn=%d): turn compensation %s\n", (long)time(NULL), mode, mode == 2 ? "off" : "unchanged"); fclose(lf); } }
    g_mode = mode;
    int turn_on = mode == 1 || (mode == 2 && !lanes_seen && g_fresh == 1);
    int res = cl_conf_pick_va_fp(cf_fp, app, *nav, side, turn_on, &trunc_warn);
    fclose(cf_fp);
    if (trunc_warn && !conf_trunc_logged) {
        conf_trunc_logged = 1;
        logs("WARNING: overlong non-comment line (>511B) truncated while reading cl.conf/dash.conf");
    }
    return res;
}

/* v19.4 amap_turn=3: put AMap's car under the clock by looking at the picture. The renderer finds the car icon once a
 * second while /tmp/cl_det_on exists and writes /tmp/cl_car ("seq x y score*1000 croptop", cluster pixels). AMap puts
 * the car at the centre of the safe area or ~213 px left/right of it (the side follows the destination direction, which
 * the head unit does not get), and keeps doing that when the safe area changes. So s = round((x - centre) / 213) tells
 * which of the three AMap is using, and the area whose centre is 213*s the other way puts the car back under the clock:
 * s = 0 the normal area (rule), s = -1 the "left turn" area of the turn= line, s = +1 the "right turn" area.
 * Switch only after 3 matching results in a row, ignore 4 s after a switch (the phone redraws), and stop for the rest
 * of the guidance after 6 switches within 90 s (would mean AMap reacts to the area change itself). */
static int area_centre(int idx) {
    return cl_conf_area_centre(CL_CONF_PATHS, 2, idx, NULL);
}
static int turn_areas(const char *app, int *left, int *right) {
    return cl_conf_turn_areas(CL_CONF_PATHS, 2, app, left, right, NULL);
}
static void write_det_state(char mode_ch) {
    static char cur_mode = 0;
    if (mode_ch == 0) {
        if (cur_mode != 0 || access("/tmp/cl_det_on", F_OK) == 0) unlink("/tmp/cl_det_on");
        cur_mode = 0;
        return;
    }
    if (cur_mode == mode_ch && access("/tmp/cl_det_on", F_OK) == 0) return;
    int fd = open("/tmp/cl_det_on", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) { char b[2] = { mode_ch, '\n' }; write(fd, b, 2); close(fd); cur_mode = mode_ch; }
}
static float read_speed_kmh(void) {
    char b[TOUAREG_DASH_LINE_CAP];
    if (!g_state_shm || !touareg_shm_read_dash(g_state_shm, b, sizeof b, NULL, NULL)) {
        if (read_file("/tmp/dash.state", b, (int)sizeof b) <= 0) return -1.0f;
    }
    if (strncmp(b, "spd=", 4) == 0) return (float)atof(b + 4);
    char *p = strstr(b, " spd=");
    return p ? (float)atof(p + 5) : -1.0f;
}

/* 判断当前真车驾驶模式是否处于越野/雪地/沙地（offr=1），优先读无锁 SHM，回退镜像与 /tmp/dash.state */
static int clusterd_dash_is_offroad(void) {
    char b[TOUAREG_DASH_LINE_CAP];
    uint64_t ts_ms = 0;
    if (g_state_shm && touareg_shm_read_dash(g_state_shm, b, sizeof b, &ts_ms, NULL)) {
        uint64_t now = mono_ms();
        if (ts_ms > 0ULL && now >= ts_ms && (now - ts_ms) > 5000ULL) return 0;
    } else if (g_last_dash_mirror_len > 0u) {
        uint64_t now = mono_ms();
        if (g_last_dash_mirror_ms > 0ULL && now >= g_last_dash_mirror_ms && (now - g_last_dash_mirror_ms) > 5000ULL) return 0;
        snprintf(b, sizeof b, "%s", g_last_dash_mirror);
    } else if (read_file("/tmp/dash.state", b, (int)sizeof b) <= 0) {
        return 0;
    }
    const char *v = NULL;
    if (strncmp(b, "offr=", 5) == 0) v = b + 5;
    else {
        const char *p = strstr(b, " offr=");
        if (p) v = p + 6;
    }
    return (v && v[0] == '1') ? 1 : 0;
}
static int vision_va(const char *app, int nav, int base, int cur) {
    static unsigned last_seq; static int want = -1, cnt, frozen, nsw, chosen = -1, last_base = -1, kept = -1;
    static time_t sw_t[6], last_sw, gone_t, last_diag, det_hold_until;
    int on = g_mode == 3 && nav && app[0] && strstr(app, "高德");
    if (!on) {
        time_t now0 = mono_sec();
        if (!nav) { want = -1; cnt = 0; frozen = 0; nsw = 0; }
        if (chosen >= 0) { kept = chosen; gone_t = now0; det_hold_until = now0 + 10; }
        write_det_state(now0 < det_hold_until ? '0' : 0);
        chosen = -1;
        return base;
    }
    det_hold_until = mono_sec() + 10;
    write_det_state('1');
    /* start from the normal area of this app; a picture result moves it to a turn= area. The area actually
     * applied (cur) is what the icon position is measured against. v19.4: AMap ends and restarts the guidance
     * when it re-routes (seen 3 times within 20 s); a guidance that comes back within 30 s keeps the last area
     * instead of starting from the normal one again (the car jumped off-centre for a few seconds each time). */
    if (chosen < 0 || base != last_base) {
        time_t now_r = mono_sec();
        int resume = chosen < 0 && kept >= 0 && base == last_base && now_r - gone_t <= 30;
        chosen = resume ? kept : base; last_base = base; want = -1; cnt = 0; last_sw = now_r;
        if (resume) { char m[96]; snprintf(m, sizeof m, "car icon: guidance back within 30 s, keeping area %d", chosen); logs(m); }
    }
    if (frozen) return base;
    /* v19.5: wide canvas -> the renderer slides the map to the icon itself (no phone redraw, no area switching) */
    { char pm[8]; if (read_file("/tmp/cl_pan_mode", pm, sizeof pm) > 0 && pm[0] == '1') return base; }
    if (cur != chosen) return chosen;                         /* not applied yet */
    char b[96]; unsigned seq; int x, y, sc, crop;
    if (read_file("/tmp/cl_car", b, sizeof b) <= 0 || sscanf(b, "%u %d %d %d %d", &seq, &x, &y, &sc, &crop) != 5 || seq == last_seq) return chosen;
    last_seq = seq;
    time_t now = mono_sec();
    if (now - last_sw < 4) return chosen;
    int L, R, c = area_centre(cur);
    if (c < 0 || !turn_areas(app, &L, &R)) return chosen;
    /* v19.4: while navigating and the icon is not found under the clock, log what the picture shows every 10 s
     * (a drive where the correction did nothing left no trace of why) */
    if ((sc < 620 || x - 959 > 40 || x - 959 < -40) && now - last_diag >= 10) {
        char m[128]; snprintf(m, sizeof m, "car icon check: x=%d y=%d score=%d area %d (centre %d)", x, y, sc, cur, c);
        logs(m); last_diag = now;
    }
    if (sc < 620) { cnt = 0; return chosen; }                      /* no icon (cruise dot, map panned, other icon) */
    int d = x - c, s = d > 106 ? 1 : d < -106 ? -1 : 0;
    if (d - 213 * s > 60 || d - 213 * s < -60) { cnt = 0; return chosen; }   /* not one of AMap's three spots (v19.4: +-60, was 40) */
    int w = s == 0 ? base : s < 0 ? L : R;
    if (w == cur) { cnt = 0; want = -1; return chosen; }
    if (w != want) { want = w; cnt = 0; }
    if (++cnt < 3) return chosen;
    char m[160];
    snprintf(m, sizeof m, "car icon at x=%d (area %d centre %d, side %d, score %d): area %d", x, cur, c, s, sc, w);
    logs(m);
    cnt = 0; want = -1; last_sw = now;
    int recent = 0;
    sw_t[nsw++ % 6] = now;
    for (int i = 0; i < 6 && i < nsw; i++) if (now - sw_t[i] <= 90) recent++;
    if (recent >= 6) { frozen = 1; logs("car icon: 6 area changes within 90 s, back to the normal area until this guidance ends"); return base; }
    chosen = w;
    return w;
}

/* 供 MediaBridge 精确感知真实 CarPlay 视频流活跃状态（与 gles60_mode 独立仪表占位解耦，Issue #32）。
 * /tmp 位于 QNX /dev/shmem，直接原地覆写，绝不调用 rename()。 */
static void write_cp_active(int on) {
    static int last_state = -1;
    int val = on ? 1 : 0;
    if (last_state == val) return;
    int fd = open("/tmp/cluster_cp_active", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) {
        char b[2] = { val ? '1' : '0', '\n' };
        if (write(fd, b, 2) == 2) last_state = val;
        close(fd);
    }
}

static void set_child_nvwsi_env(void) {
    /* 焊死原厂默认 NVWSI_ENABLE_BUFFER_SYNC_OPTS=0（libnvwsi.so 在 nbufs>2 遇乱序归还会永久阻塞渲染；
     * 正常 EGL 路径由 libnvwsi 后台线程 NvRmSyncWait + displaymanager 消费端同步保障）。 */
    unsetenv("NVWSI_ENABLE_BUFFER_SYNC_OPTS");
    /* 防复发自愈：若从裸 SSH 会话手动启动 clusterd 未继承 Persist/install.sh 的 LD_LIBRARY_PATH，
     * 自动补齐系统图形与多媒体库搜索路径，避免子进程 cl_render 缺库异常退出触发误熔断。 */
    {
        const char *ldp = getenv("LD_LIBRARY_PATH");
        if (!ldp || !strstr(ldp, "/mnt/app/armle/usr/lib")) {
            setenv("LD_LIBRARY_PATH",
                   "/mnt/app/armle/lib:/mnt/app/armle/usr/lib:/mnt/app/armle/graphics:/eso/lib:/lib:/usr/lib", 1);
        }
    }
}

int main(int argc, char **argv) {
    if (argc < 2) return 1;
    signal(SIGHUP, SIG_IGN);
    state_shm_init();
    int udp_fd = udp_bridge_open();
    shm_head_t *s = NULL;
    pid_t child = 0;
    uint32_t last_total = 0, last_hb = 0; int stall = 0, stall_logged = 0;
    int inactive = 0, zoom_n = getenv("CL_ZOOM") ? atoi(getenv("CL_ZOOM")) : 3;
    time_t started = 0, last_auto = 0; int auto_va = -1; char app[64];
    /* v19.3: the map sometimes stayed hidden (stock map on the cluster although the list was [58,33]), after boot
     * and after CarPlay reconnects; restarting the renderer fixed it. Cause, from the logs: the renderer creates
     * its window only when the first key frame arrives, and the cluster list was set at a fixed 2 s after start.
     * Every hidden case had the list set before the window existed (boot: list 34.618 s, key frame 34.313 s;
     * reconnect: list 1762.205 s, key frame 1762.257 s); every good case had the key frame ~0.5-1 s earlier.
     * displaymanager resolves the ids when the list is set, and re-setting the same list does not pick up a
     * window created later. So the list is now set only after the renderer reports its window
     * (/tmp/cl_render_ready = its pid); a renderer that never reports within 12 s is restarted. */
    enum { CHILD_NONE = 0, CHILD_CARPLAY = 1, CHILD_V23_IDLE = 2, CHILD_DASH_OVERLAY = 3, CHILD_OFFROAD = 4 };
    int new_stream = 1, stage = 0, zoomed = 0, idr_retried = 0;
    int fast_crash_cnt = 0, v23_fail_cnt = 0, overlay_fail_cnt = 0, offroad_fail_cnt = 0, safe_logged = 0;
    int child_mode = CHILD_NONE, v23_child = 0, display_held = 0;
    int overlay_is_native = 0, native_inactive = 0;
    int offroad_dismissed = 0, offroad_prev_want = 0, offroad_prev_force = 0, offroad_from_native = 0;
    time_t offroad_dis_mt = 0;
    char offroad_dis_txt[48] = "";
    clusterd_wd_t wd;
    memset(&wd, 0, sizeof wd);
    time_t shown_t = 0;
    const char *did = getenv("CL_DISPID");
    if (!did || !*did) { setenv("CL_DISPID", "58", 1); did = "58"; }
    /* Display 4 合成器刷新率：默认 rate30（30Hz），保留 v23_rate60 / v23_rate10 开关用于实车对照。 */
    const char *disp_rate = "rate30";
    if (access("/mnt/app/eso/bin/apps/cluster/v23_rate60", F_OK) == 0 ||
        access("/tmp/v23_rate60", F_OK) == 0) {
        disp_rate = "rate60";
    } else if (access("/mnt/app/eso/bin/apps/cluster/v23_rate10", F_OK) == 0 ||
               access("/tmp/v23_rate10", F_OK) == 0) {
        disp_rate = "rate10";
    }
    char show_seq[64];
    snprintf(show_seq, sizeof show_seq, "hold%s,33;%s;st", did, disp_rate);
    /* P1-1 修复：从旧模式/旧进程（display_held==1）切换创建新窗口 58 时，必须单次原子穿越 [33] 再 hold[58,33]，
     * 防止 MH2p displaymanager 对同列表 [58,33] 不重新解析新建窗口 58 导致新画面被原车地图 33 盖住。 */
    char rebind_show_seq[80];
    snprintf(rebind_show_seq, sizeof rebind_show_seq, "unhold;33;hold%s,33;%s;st", did, disp_rate);
    char idle_seq[64];
    snprintf(idle_seq, sizeof idle_seq, "idle%s,33;%s;st", did, disp_rate);
    char rebind_idle_seq[80];
    snprintf(rebind_idle_seq, sizeof rebind_idle_seq, "unhold;33;idle%s,33;%s;st", did, disp_rate);
    char overlay_seq[64];
    snprintf(overlay_seq, sizeof overlay_seq, "unhold;33;vis1;overlay%s,33;rate10;st", did);
    /* #49/#50: 无 CarPlay 独立越野使用独立无流序列（overlay 不设 streamHold 且补发 vis1），避免误截上下键与切屏竞争 */
    char offroad_idle_seq[80];
    snprintf(offroad_idle_seq, sizeof offroad_idle_seq, "unhold;33;vis1;overlay%s,33;%s;st", did, disp_rate);
    char native_overlay_seq[64];
    snprintf(native_overlay_seq, sizeof native_overlay_seq, "nativeoverlay%s,33;rate10;st", did);
    const char *native_unoverlay_seq = "nativeunoverlay;rate10;st";
    const char *back_seq = getenv("CL_BACKSEQ") ? getenv("CL_BACKSEQ") : "unhold;33;vis1;rate10;st";
    logm("clusterd " TOUAREG_VERSION " start", getpid());
    for (;;) {
        udp_bridge_drain(udp_fd);
        int safe_mode = (access("/mnt/app/eso/bin/apps/cluster/safe_mode", F_OK) == 0 ||
                         access("/tmp/vw_cluster_safe_mode", F_OK) == 0 ||
                         access("/tmp/cl_render_fused", F_OK) == 0);
        if (safe_mode) {
            write_cp_active(0);
            if (!safe_logged) { logs("safe_mode / render fuse active -> yielding cluster back to stock map [33]"); safe_logged = 1; }
            if (child > 0) {
                kill(child, SIGTERM); usleep(300000); kill(child, SIGKILL);
                waitpid(child, NULL, 0);
                if (child_mode == CHILD_OFFROAD) unlink("/tmp/v23_offroad_shown");
                child = 0; child_mode = CHILD_NONE; v23_child = 0; offroad_from_native = 0; new_stream = 1;
                rebind(back_seq);
                display_held = 0;
            } else if (display_held) {
                rebind(back_seq);
                display_held = 0;
            }
            udp_bridge_wait(udp_fd, 1000);
            continue;
        }
        if (safe_logged) { safe_logged = 0; fast_crash_cnt = 0; v23_fail_cnt = 0; overlay_fail_cnt = 0; offroad_fail_cnt = 0; logs("safe_mode cleared -> clusterd resuming"); }

        if (!s) {
            int fd = shm_open("/cluster_h264_shm", O_RDONLY, 0);
            if (fd >= 0) {
                struct stat st;
                memset(&st, 0, sizeof(st));
                if (fstat(fd, &st) == 0 && st.st_size >= 0 && (size_t)st.st_size >= sizeof(shm_head_t)) {
                    void *p = mmap(NULL, sizeof(shm_head_t), PROT_READ, MAP_SHARED, fd, 0);
                    if (p != MAP_FAILED) { s = (shm_head_t *)p; logm("shm attached", 0); }
                }
                close(fd);
            }
        }
        uint32_t flags = s ? s->flags : 0u;
        int flag_on = s && s->magic == 0x48323634u && (flags & 1u);
        int active = flag_on;
        int want_v23 = ((access("/mnt/app/eso/bin/apps/cluster/v23_mode", F_OK) == 0 ||
                         access("/tmp/v23_mode", F_OK) == 0) &&
                        access("/tmp/v23_fallback_v22", F_OK) != 0);
        int dash_overlay_cfg = (access("/mnt/app/eso/bin/apps/cluster/dash_overlay", F_OK) == 0 ||
                                access("/tmp/dash_overlay", F_OK) == 0);
        int dash_overlay_native_cfg = (access("/mnt/app/eso/bin/apps/cluster/dash_overlay_native", F_OK) == 0 ||
                                       access("/tmp/dash_overlay_native", F_OK) == 0);
        if (!dash_overlay_cfg && overlay_fail_cnt > 0) overlay_fail_cnt = 0;
        /* v21.1 fallback: cl_probe increments upper 24 bits of flags on EVERY stream-111 packet (incl. op=5 keepalive
         * and wait_idr). Only treat a live flag as a crashed dio_manager if BOTH heartbeat and total_bytes freeze for 10 s. */
        if (s) {
            uint32_t t = s->total_bytes, hb = flags >> 8;
            if (t != last_total || hb != last_hb) { stall = 0; stall_logged = 0; last_total = t; last_hb = hb; }
            else stall++;
        }
        if (active && stall >= 20) {
            active = 0;
            if (!stall_logged) { logm("shm stall timeout (s*2)", stall); stall_logged = 1; }
        }
        int vwcn_user_native = (access("/tmp/vwcn_user_native", F_OK) == 0);
        /* 有线 CarLife 零二次硬解投仪表互锁：活跃时由 carlife_probe 独占 58 号窗，
         * clusterd 必须退让 v23_idle 与 dash_overlay 且绝不发 unhold 抢回，断连后自动恢复。 */
        int carlife_mirror = (access("/tmp/carlife_mirror_active", F_OK) == 0);
        /* 无流待机与连 CarPlay 切原车地图叠框策略（必须在 shm stall timeout 判定之后计算）：
         *   优先级 1：v23_idle（无流时全屏自定义待机皮肤，需 v23_mode 启用）；
         *   优先级 2：dash_overlay（无流时原车地图 33 透明叠加左右信息框）；
         *   扩展：dash_overlay_native 开启且连 CarPlay 双击切原车地图（/tmp/vwcn_user_native 存在）时，
         *         停 CarPlay 渲染器改拉透明 dash_overlay（保留 streamHold，切回 CarPlay 约 1.5~2s）。 */
        int want_native_overlay = (active && dash_overlay_cfg && dash_overlay_native_cfg &&
                                   vwcn_user_native && access("/tmp/dash_overlay_fused", F_OK) != 0);
        int want_v23_idle = (!active && !carlife_mirror && want_v23 &&
                             access("/mnt/app/eso/bin/apps/cluster/v23_idle", F_OK) == 0);
        int want_dash_overlay = (((!active && !want_v23_idle && !carlife_mirror) || want_native_overlay) && dash_overlay_cfg &&
                                 access("/tmp/dash_overlay_fused", F_OK) != 0);
        /* 全屏越野仪表在所有配置下的全覆盖判定：
         *   - 当 CarPlay+v23（未切原生叠框）或 无流+v23_idle 时，由运行中的 v23 GLES 引擎帧内 0ms 无缝切换；
         *   - 其余场景（经典 h264 模式、原车地图 33、无流/原生 dash_overlay）由独立 CHILD_OFFROAD 接管并受独立熔断保护。 */
        int offroad_auto_cfg = (access("/mnt/app/eso/bin/apps/cluster/offroad_auto", F_OK) == 0 ||
                                access("/tmp/offroad_auto", F_OK) == 0);
        int offroad_force_cfg = (access("/tmp/offroad_force", F_OK) == 0);
        if (offroad_force_cfg && !offroad_prev_force) offroad_dismissed = 0;
        offroad_prev_force = offroad_force_cfg;
        /* A-P1-9: 用户双击 OK 切到原车地图（/tmp/vwcn_user_native）时，v23 GLES 处于休眠且仪表显示原车 [33]，
         * 必须将 vwcn_user_native 排除出 in_v23_host，交由独立 CHILD_OFFROAD 接管越野仪表；
         * 当 CHILD_OFFROAD 触发 rebind 清掉 /tmp/vwcn_user_native 后，由 offroad_from_native 保持状态防抖至退出越野。 */
        int in_v23_host = ((active && !want_native_overlay && want_v23) || want_v23_idle)
                          && !vwcn_user_native && !offroad_from_native;
        int dash_offr = (!in_v23_host && offroad_auto_cfg) ? clusterd_dash_is_offroad() : 0;
        int want_offroad_raw = (!in_v23_host) && (offroad_force_cfg || dash_offr);
        if (in_v23_host) {
            /* 交回 v23 GLES 主引擎接管时清零本端状态，保留 /tmp/offroad_dismiss 供 v23_gles 消费与清理 */
            offroad_dismissed = 0;
            offroad_prev_want = 0;
        } else {
            if (!want_offroad_raw && offroad_prev_want) {
                offroad_dismissed = 0;
                unlink("/tmp/offroad_dismiss");
            }
            offroad_prev_want = want_offroad_raw;
        }
        if (!in_v23_host && want_offroad_raw) {
            struct stat st_dis;
            if (stat("/tmp/offroad_dismiss", &st_dis) == 0) {
                char db[48];
                if (read_file("/tmp/offroad_dismiss", db, sizeof db) > 0 &&
                    (st_dis.st_mtime != offroad_dis_mt || strcmp(db, offroad_dis_txt) != 0)) {
                    offroad_dis_mt = st_dis.st_mtime;
                    snprintf(offroad_dis_txt, sizeof offroad_dis_txt, "%s", db);
                    if (offroad_force_cfg) {
                        unlink("/tmp/offroad_force");
                        offroad_force_cfg = 0;
                        offroad_prev_force = 0;
                    }
                    if (dash_offr) offroad_dismissed = 1;
                    want_offroad_raw = dash_offr && !offroad_dismissed;
                    logs("offroad standalone: dismissed via OK double-tap");
                }
            }
        }
        if (!offroad_auto_cfg && !offroad_force_cfg && offroad_fail_cnt > 0) offroad_fail_cnt = 0;
        int want_offroad_standalone = (!in_v23_host && want_offroad_raw && !offroad_dismissed &&
                                       access("/tmp/offroad_fused", F_OK) != 0);
        if (!want_offroad_standalone) {
            offroad_from_native = 0;
        } else if (vwcn_user_native) {
            offroad_from_native = 1;
        }
        write_cp_active(active ? 1 : 0);
        if (child > 0) {
            int wst = 0;
            if (waitpid(child, &wst, WNOHANG) == child) {
                time_t alive = mono_sec() - started;
                logm("renderer exited", child);
                child = 0;
                int was_mode = child_mode;
                int was_v23 = v23_child;
                child_mode = CHILD_NONE;
                v23_child = 0;
                /* 独立全屏越野仪表独立熔断：失败仅置 /tmp/offroad_fused 并退回原模式，绝不触发 v23 回退或整车熔断 */
                if (was_mode == CHILD_OFFROAD) {
                    unlink("/tmp/v23_offroad_shown");
                    if (want_offroad_standalone && alive < 30 && (!WIFEXITED(wst) || WEXITSTATUS(wst) != 0)) {
                        if (WIFSIGNALED(wst) || ++offroad_fail_cnt >= 2) {
                            int ffd = open("/tmp/offroad_fused", O_WRONLY | O_CREAT | O_TRUNC, 0666);
                            if (ffd >= 0) { const char *msg = "offroad rapid exit\n"; (void)write(ffd, msg, strlen(msg)); close(ffd); }
                            logs("OFFROAD FUSE: offroad renderer exited abnormally -> yielded back");
                            want_offroad_standalone = 0;
                            offroad_from_native = 0;
                            if (!active && !want_v23_idle && !want_dash_overlay && display_held) {
                                if (!carlife_mirror) rebind(back_seq);
                                display_held = 0;
                            }
                        } else {
                            logs("offroad renderer exited during cold start (1/2), retrying once");
                        }
                    } else if (alive >= 60) {
                        offroad_fail_cnt = 0;
                    }
                    if (!active && !want_v23_idle && !want_dash_overlay && !want_offroad_standalone && display_held) {
                        if (!carlife_mirror) rebind(back_seq);
                        display_held = 0;
                    }
                    continue;
                }
                /* 原车地图透明信息框独立熔断：失败仅停用透明叠加并切回原车地图 [33]，绝不触发 v23 回退或连坐 CarPlay 主通道 */
                if (was_mode == CHILD_DASH_OVERLAY) {
                    int was_native_ov = overlay_is_native;
                    overlay_is_native = 0;
                    native_inactive = 0;
                    if (want_dash_overlay && alive < 30 && (!WIFEXITED(wst) || WEXITSTATUS(wst) != 0)) {
                        if (WIFSIGNALED(wst) || ++overlay_fail_cnt >= 2) {
                            int ffd = open("/tmp/dash_overlay_fused", O_WRONLY | O_CREAT | O_TRUNC, 0666);
                            if (ffd >= 0) { const char *msg = "dash_overlay rapid exit\n"; (void)write(ffd, msg, strlen(msg)); close(ffd); }
                            logs("OVERLAY FUSE: dash_overlay exited abnormally -> restored stock map [33]");
                            want_dash_overlay = 0;
                            want_native_overlay = 0;
                            if (display_held) {
                                if (was_native_ov && active && vwcn_user_native) {
                                    rebind(native_unoverlay_seq);
                                } else {
                                    if (!carlife_mirror) rebind(back_seq);
                                    display_held = 0;
                                }
                            }
                        } else {
                            logs("dash_overlay exited during cold start (1/2), retrying once");
                        }
                    } else if (alive >= 60) {
                        overlay_fail_cnt = 0;
                    }
                    if (!active && !want_v23_idle && !want_dash_overlay && !want_offroad_standalone && display_held) {
                        if (!carlife_mirror) rebind(back_seq);
                        display_held = 0;
                    }
                    continue;
                }
                /* v23 第 2 层熔断：仅在当前仍期望运行 v23 时触发（避免 8080 关闭 v23_mode 时误写 fallback）；
                 * 信号硬崩溃立即退回经典 v22 通道；冷启动非零退出允许自动重试 1 次。 */
                int still_want_v23 = (was_mode == CHILD_CARPLAY) ? (active && want_v23) : want_v23_idle;
                if (was_v23 && still_want_v23 && alive < 30 && (!WIFEXITED(wst) || WEXITSTATUS(wst) != 0)) {
                    if (WIFSIGNALED(wst) || ++v23_fail_cnt >= 2) {
                        int ffd = open("/tmp/v23_fallback_v22", O_WRONLY | O_CREAT | O_TRUNC, 0666);
                        if (ffd >= 0) { const char *msg = "v23 rapid exit\n"; (void)write(ffd, msg, strlen(msg)); close(ffd); }
                        logs("LAYER-2 FUSE: v23 renderer exited abnormally -> auto fallback to v22 classic renderer");
                        if (was_mode == CHILD_V23_IDLE && display_held) { if (!carlife_mirror) rebind(back_seq); display_held = 0; }
                    } else {
                        logs("v23 renderer exited during cold start (1/2), retrying once before v22 fallback");
                    }
                    continue;
                }
                /* 若无任何后续渲染需求且仪表仍停留在窗口 58，立即切回原车 [33] 防止空窗黑屏（CarLife 投仪表接管时让位不发 unhold） */
                if (!active && !want_v23_idle && !want_dash_overlay && !want_offroad_standalone && display_held) {
                    if (!carlife_mirror) rebind(back_seq);
                    else logs("yielded window 58 to CarLife cluster mirror");
                    display_held = 0;
                    continue;
                }
                /* v22.0 Layer-3 fuse: 3 rapid crashes within 30s -> fuse off renderer and restore stock map [33] */
                if (was_mode == CHILD_CARPLAY && active && alive < 30 && (!WIFEXITED(wst) || WEXITSTATUS(wst) != 0)) {
                    fast_crash_cnt++;
                    logm("renderer rapid crash count", fast_crash_cnt);
                    if (fast_crash_cnt >= 3) {
                        int ffd = open("/tmp/cl_render_fused", O_WRONLY | O_CREAT | O_TRUNC, 0666);
                        if (ffd >= 0) { const char *msg = "3 rapid crashes\n"; (void)write(ffd, msg, strlen(msg)); close(ffd); }
                        logs("FUSE TRIPPED: cl_render crashed 3 times rapidly -> restored stock map [33]");
                        rebind(back_seq);
                        display_held = 0;
                        continue;
                    }
                } else if (alive >= 60) {
                    fast_crash_cnt = 0;
                    v23_fail_cnt = 0;
                    overlay_fail_cnt = 0;
                    offroad_fail_cnt = 0;
                }
            } else if (mono_sec() - started >= 60 && (fast_crash_cnt > 0 || v23_fail_cnt > 0 || overlay_fail_cnt > 0 || offroad_fail_cnt > 0)) {
                fast_crash_cnt = 0;
                v23_fail_cnt = 0;
                overlay_fail_cnt = 0;
                offroad_fail_cnt = 0;
            }
        }
        if (want_offroad_standalone) {
            inactive = 0;
            if (!active) new_stream = 1;
            if (child > 0 && child_mode != CHILD_OFFROAD) {
                kill(child, SIGTERM); usleep(300000); kill(child, SIGKILL);
                waitpid(child, NULL, 0); child = 0; child_mode = CHILD_NONE; v23_child = 0;
                overlay_is_native = 0; native_inactive = 0;
            }
            if (child <= 0) {
                child = fork();
                if (child == 0) {
                    if (udp_fd >= 0) close(udp_fd);
                    set_child_nvwsi_env();
                    char *fargv[] = { argv[1], (char *)"capture=v23_offroad", (char *)"xres=1920", (char *)"yres=639", NULL };
                    execv(argv[1], fargv);
                    _exit(127);
                }
                if (child < 0) {
                    logm("offroad fork failed errno", errno);
                    child = 0;
                } else {
                    started = mono_sec(); stage = 0; child_mode = CHILD_OFFROAD; v23_child = 0;
                    logm("offroad renderer started", child);
                }
            } else if (stage == 0) {
                char rb[32];
                if (read_file("/tmp/cl_render_ready", rb, sizeof rb) > 0 && atoi(rb) == child) {
                    if (strcmp(did, "33") != 0) {
                        rebind(active ? (display_held ? rebind_show_seq : show_seq) : offroad_idle_seq);
                        display_held = 1;
                    }
                    stage = 2; shown_t = mono_sec();
                    offroad_fail_cnt = 0;
                    logm("offroad window ready", child);
                } else if (mono_sec() - started >= 15) {
                    kill(child, SIGTERM); usleep(300000); kill(child, SIGKILL);
                    waitpid(child, NULL, 0);
                    unlink("/tmp/v23_offroad_shown");
                    if (++offroad_fail_cnt >= 2) {
                        int ffd = open("/tmp/offroad_fused", O_WRONLY | O_CREAT | O_TRUNC, 0666);
                        if (ffd >= 0) { const char *msg = "offroad init timeout\n"; (void)write(ffd, msg, strlen(msg)); close(ffd); }
                        logs("OFFROAD FUSE: offroad window ready timeout (15s x2) -> yielding back");
                        offroad_from_native = 0;
                        if (!active && !want_v23_idle && !want_dash_overlay && display_held) {
                            if (!carlife_mirror) rebind(back_seq);
                            display_held = 0;
                        }
                    } else {
                        logs("offroad window ready timeout (15s, 1/2), retrying once");
                    }
                    child = 0; child_mode = CHILD_NONE; v23_child = 0;
                }
            }
        } else if (active && !want_native_overlay) {
            inactive = 0;
            if (child > 0 && child_mode != CHILD_CARPLAY) {
                int was_native_ov = (child_mode == CHILD_DASH_OVERLAY && overlay_is_native);
                int was_offroad = (child_mode == CHILD_OFFROAD);
                kill(child, SIGTERM); usleep(300000); kill(child, SIGKILL);
                waitpid(child, NULL, 0);
                if (was_offroad) unlink("/tmp/v23_offroad_shown");
                child = 0; child_mode = CHILD_NONE; v23_child = 0;
                overlay_is_native = 0; native_inactive = 0;
                if (was_native_ov) {
                    /* 同一次 CarPlay 会话从原生叠框切回：保留 zoomed，若用户仍在原车地图态（刚关闭叠框开关）则清掉旧叠框窗 */
                    if (vwcn_user_native) {
                        rebind(native_unoverlay_seq);
                    }
                } else if (!was_offroad) {
                    new_stream = 1;
                }
            }
            if (child <= 0) {
                child = fork();
                if (child == 0) {
                    if (udp_fd >= 0) close(udp_fd);
                    set_child_nvwsi_env();
                    if (want_v23) {
                        char *vargv[32];
                        int n = 0;
                        for (int i = 1; i < argc && n < 30; i++) {
                            if (strcmp(argv[i], "capture=h264") == 0) vargv[n++] = (char *)"capture=v23";
                            else vargv[n++] = argv[i];
                        }
                        vargv[n] = NULL;
                        execv(argv[1], vargv);
                    } else {
                        execv(argv[1], argv + 1);
                    }
                    _exit(127);
                }
                if (child < 0) {
                    logm("renderer fork failed errno", errno);
                    child = 0;
                } else {
                    started = mono_sec(); stage = 0; idr_retried = 0; child_mode = CHILD_CARPLAY; v23_child = want_v23;
                    if (new_stream) { unlink("/tmp/cl_pan_mode"); new_stream = 0; zoomed = 0; v23_fail_cnt = 0; clusterd_wd_reset_session(&wd); g_sess_t = started; g_fresh = -1; g_prev_nav = 0; g_last_road[0] = 0; g_nav_state_valid = 0; g_nav_stable = 0; g_last_side = 0; g_last_lanes = 0; g_nav_off_since_ms = 0ULL; }
                    logm(want_v23 ? "v23 renderer started" : "renderer started", child);
                }
            } else if (stage == 0 || stage == 1) {
                char rb[32];
                int ready = read_file("/tmp/cl_render_ready", rb, sizeof rb) > 0 && atoi(rb) == child;
                time_t ready_timeout = v23_child ? 20 : 8;
                time_t idr_wait = (v23_child && zoomed) ? 1 : 2;
                if (ready) {
                    if (strcmp(did, "33") != 0) {
                        if (access("/tmp/vwcn_user_native", F_OK) != 0) {
                            rebind(display_held ? rebind_show_seq : show_seq);
                            display_held = 1;
                        }
                    }
                    stage = 2; shown_t = mono_sec();
                    if (v23_child) v23_fail_cnt = 0;
                    logm("renderer window ready, cluster list set (s after start)", (int)(shown_t - started));
                } else if (stage == 0 && mono_sec() - started >= idr_wait) {
                    /* get a fresh key frame: the renderer creates its window on it. v19.4.1: the renderer also asks by itself
                     * once its decoder listens (a cold start took 2.4 s to get there, so this 2 s request was missed) */
                    send_cmd("idr");
                    stage = 1;
                    logm("idr requested", 0);
                } else if (stage == 1 && v23_child && !idr_retried && mono_sec() - started >= 6) {
                    /* 冷启动 CPU 100% 时首次 idr 可能早于解码器就绪，第 6 秒补发一次催帧 */
                    send_cmd("idr");
                    idr_retried = 1;
                    logm("v23 idr retry requested", 0);
                } else if (mono_sec() - started >= ready_timeout) {
                    /* 冷启动 CPU 满载时 v23（首帧 IDR + EGL + 皮肤）放宽至 20s 双保险且允许自动重试 1 次，
                     * 连续 2 次超时再触发第 2 层回退经典 v22 通道（#14 / #19）。 */
                    kill(child, SIGTERM); usleep(500000); kill(child, SIGKILL);
                    waitpid(child, NULL, 0);
                    if (v23_child) {
                        if (++v23_fail_cnt >= 2) {
                            int ffd = open("/tmp/v23_fallback_v22", O_WRONLY | O_CREAT | O_TRUNC, 0666);
                            if (ffd >= 0) { const char *msg = "v23 init timeout\n"; (void)write(ffd, msg, strlen(msg)); close(ffd); }
                            logs("LAYER-2 FUSE: v23 window ready timeout (20s x2) -> auto fallback to v22 classic renderer");
                        } else {
                            logs("v23 window ready timeout (20s, 1/2), retrying once before v22 fallback");
                        }
                    } else {
                        logm("renderer window not ready after 8 s, restarting", child);
                    }
                    child = 0; child_mode = CHILD_NONE; v23_child = 0;
                }
            } else if (stage == 2 && mono_sec() - shown_t >= 2) {
                /* the phone keeps its zoom for the whole connection: zoom in once per connection, not per renderer */
                if (zoom_n > 0 && !zoomed) { char b[32]; snprintf(b, sizeof b, "zoomin %d", zoom_n); send_cmd(b); }
                /* set the list once more now that frames are being posted (cheap; the same list, no blink) */
                if (strcmp(did, "33") != 0 && access("/tmp/vwcn_user_native", F_OK) != 0) {
                    rebind(show_seq);
                    display_held = 1;
                }
                logm(zoomed ? "zoom kept (same connection)" : "zoom requested", zoom_n);
                zoomed = 1; stage = 3;
                auto_va = -1; last_auto = mono_sec();
            } else if (stage == 3 && mono_sec() - last_auto >= 1) {
                int nav, v = pick_va(app, sizeof app, &nav);
                v = vision_va(app, nav, v, auto_va);
                time_t now_t = mono_sec();
                last_auto = now_t;
                if (v >= 0 && v != auto_va) {
                    char b[32]; snprintf(b, sizeof b, "va %d", v); send_cmd(b);
                    FILE *f = fopen("/tmp/clusterd.log", "a");
                    if (f) { fprintf(f, "[%ld] auto va %d (app=%s nav=%d)\n", (long)time(NULL), v, app, nav); fclose(f); }
                    auto_va = v;
                    if (s) clusterd_wd_on_va_change(&wd, s->total_bytes);
                } else if (s) {
                    /* 行车静止流看门狗（Issue #14）：车速 >= 18 km/h 且连续 12s 码率 < 120 kbps 才分级唤醒，
                     * 优先无感 idr，60s 冷却仍未恢复再温和 wake 1，绝不发 zoomin/zoomout 抖动地图 */
                    float spd = nav ? read_speed_kmh() : -1.0f;
                    char cmd[48];
                    clusterd_wd_action_t act = clusterd_wd_tick(&wd, nav, spd, s->total_bytes, now_t, cmd, sizeof cmd);
                    if (act == CLUSTERD_WD_SEND_IDR) {
                        send_cmd(cmd);
                        logs("watchdog: cluster stream static (<120kbps x12s) while driving, sent idr");
                    } else if (act == CLUSTERD_WD_SEND_WAKE1) {
                        send_cmd(cmd);
                        logs("watchdog: cluster stream still static after idr, sent wake 1");
                    }
                }
            }
        } else if (want_v23_idle) {
            inactive = 0;
            if (child > 0 && child_mode != CHILD_V23_IDLE) {
                kill(child, SIGTERM); usleep(300000); kill(child, SIGKILL);
                waitpid(child, NULL, 0);
                if (child_mode == CHILD_OFFROAD) unlink("/tmp/v23_offroad_shown");
                child = 0; child_mode = CHILD_NONE; v23_child = 0; offroad_from_native = 0; new_stream = 1;
            }
            if (child <= 0) {
                child = fork();
                if (child == 0) {
                    if (udp_fd >= 0) close(udp_fd);
                    set_child_nvwsi_env();
                    char *gargv[] = { argv[1], (char *)"capture=v23_idle", (char *)"xres=1920", (char *)"yres=639", NULL };
                    execv(argv[1], gargv);
                    _exit(127);
                }
                if (child < 0) {
                    logm("v23 idle fork failed errno", errno);
                    child = 0;
                } else {
                    started = mono_sec(); stage = 0; child_mode = CHILD_V23_IDLE; v23_child = 1;
                    logm("v23 idle renderer started", child);
                }
            } else if (stage == 0) {
                char rb[32];
                if (read_file("/tmp/cl_render_ready", rb, sizeof rb) > 0 && atoi(rb) == child) {
                    if (strcmp(did, "33") != 0 && access("/tmp/vwcn_user_native", F_OK) != 0) {
                        rebind(display_held ? rebind_idle_seq : idle_seq);
                        display_held = 1;
                    }
                    stage = 2; shown_t = mono_sec();
                    v23_fail_cnt = 0;
                    logm("v23 idle window ready", child);
                } else if (mono_sec() - started >= 20) {
                    kill(child, SIGTERM); usleep(300000); kill(child, SIGKILL);
                    waitpid(child, NULL, 0);
                    if (++v23_fail_cnt >= 2) {
                        int ffd = open("/tmp/v23_fallback_v22", O_WRONLY | O_CREAT | O_TRUNC, 0666);
                        if (ffd >= 0) { const char *msg = "v23_idle init timeout\n"; (void)write(ffd, msg, strlen(msg)); close(ffd); }
                        logs("LAYER-2 FUSE: v23_idle window ready timeout (20s x2) -> yielding to stock map [33]");
                        rebind(back_seq);
                        display_held = 0;
                    } else {
                        logs("v23_idle window ready timeout (20s, 1/2), retrying once");
                    }
                    child = 0; child_mode = CHILD_NONE; v23_child = 0;
                }
            }
        } else if (want_dash_overlay) {
            inactive = 0;
            if (child > 0 && child_mode != CHILD_DASH_OVERLAY) {
                int from_carplay_native = (child_mode == CHILD_CARPLAY && want_native_overlay);
                kill(child, SIGTERM); usleep(300000); kill(child, SIGKILL);
                waitpid(child, NULL, 0);
                if (child_mode == CHILD_OFFROAD) unlink("/tmp/v23_offroad_shown");
                child = 0; child_mode = CHILD_NONE; v23_child = 0;
                if (!from_carplay_native) new_stream = 1;
            }
            if (child <= 0) {
                child = fork();
                if (child == 0) {
                    if (udp_fd >= 0) close(udp_fd);
                    set_child_nvwsi_env();
                    char *oargv[] = { argv[1], (char *)"capture=dash_overlay", (char *)"xres=1920", (char *)"yres=639", NULL };
                    execv(argv[1], oargv);
                    _exit(127);
                }
                if (child < 0) {
                    logm("dash_overlay fork failed errno", errno);
                    child = 0;
                } else {
                    started = mono_sec(); stage = 0; child_mode = CHILD_DASH_OVERLAY; v23_child = 0;
                    overlay_is_native = want_native_overlay ? 1 : 0;
                    native_inactive = 0;
                    logm(overlay_is_native ? "dash_overlay(native) renderer started" : "dash_overlay renderer started", child);
                }
            } else if (stage == 0) {
                char rb[32];
                if (read_file("/tmp/cl_render_ready", rb, sizeof rb) > 0 && atoi(rb) == child) {
                    if (strcmp(did, "33") != 0) {
                        if (overlay_is_native) {
                            /* 再核验一次 /tmp/vwcn_user_native 防止启动期间用户已双击切回 CarPlay */
                            if (access("/tmp/vwcn_user_native", F_OK) == 0) {
                                rebind(native_overlay_seq);
                                display_held = 1;
                            }
                        } else {
                            rebind(overlay_seq);
                            display_held = 1;
                        }
                    }
                    stage = 2; shown_t = mono_sec();
                    overlay_fail_cnt = 0;
                    logm(overlay_is_native ? "dash_overlay(native) window ready" : "dash_overlay window ready", child);
                } else if (mono_sec() - started >= 15) {
                    int was_native_ov = overlay_is_native;
                    kill(child, SIGTERM); usleep(300000); kill(child, SIGKILL);
                    waitpid(child, NULL, 0);
                    overlay_is_native = 0; native_inactive = 0;
                    if (++overlay_fail_cnt >= 2) {
                        int ffd = open("/tmp/dash_overlay_fused", O_WRONLY | O_CREAT | O_TRUNC, 0666);
                        if (ffd >= 0) { const char *msg = "dash_overlay init timeout\n"; (void)write(ffd, msg, strlen(msg)); close(ffd); }
                        logs("OVERLAY FUSE: dash_overlay window ready timeout (15s x2) -> yielding to stock map [33]");
                        if (was_native_ov && active && vwcn_user_native) {
                            rebind(native_unoverlay_seq);
                        } else {
                            rebind(back_seq);
                            display_held = 0;
                        }
                    } else {
                        logs("dash_overlay window ready timeout (15s, 1/2), retrying once");
                    }
                    child = 0; child_mode = CHILD_NONE; v23_child = 0;
                }
            } else if (stage == 2 && overlay_is_native) {
                /* 连 CarPlay 原生叠框态下若 CarPlay 真正断链超过 ~3s，无感转为无流 overlay 模式并清 streamHold */
                if (!active) {
                    if (++native_inactive >= 6) {
                        overlay_is_native = 0;
                        native_inactive = 0;
                        if (strcmp(did, "33") != 0) {
                            rebind(overlay_seq);
                            display_held = 1;
                        }
                        logs("dash_overlay(native) -> idle overlay (CarPlay disconnected)");
                    }
                } else {
                    native_inactive = 0;
                }
            }
        } else if (child > 0 && (child_mode != CHILD_CARPLAY || ++inactive >= 6)) {   /* CarPlay ~3s 缓冲；待机/透明框关开关或 CarLife 投仪表接管后立即优雅释放窗口 58 */
            kill(child, SIGTERM); usleep(500000); kill(child, SIGKILL);
            waitpid(child, NULL, 0);
            if (child_mode == CHILD_OFFROAD) unlink("/tmp/v23_offroad_shown");
            logm("renderer stopped", child); child = 0; child_mode = CHILD_NONE; v23_child = 0;
            new_stream = 1;
            usleep(500000);
            if (!carlife_mirror) {
                rebind(back_seq);                 /* back to native map 33, same steps as the VIEW key */
                logm("rebind requested", 0);
            } else {
                logs("yielded window 58 to CarLife cluster mirror");
            }
            display_held = 0;
        } else if (child <= 0 && display_held) {
            if (!carlife_mirror) {
                rebind(back_seq);
                logm("rebind requested (idle recover)", 0);
            } else {
                logs("yielded window 58 to CarLife cluster mirror (idle)");
            }
            display_held = 0;
        }
        udp_bridge_wait(udp_fd, 500);
    }
}
