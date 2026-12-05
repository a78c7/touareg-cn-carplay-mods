/* clusterd: run the cluster renderer only while the phone streams the cluster video.
 * Watches flags bit0 of /cluster_h264_shm (set by cl_alt while stream 111 is live).
 * usage: clusterd <renderer path> [renderer args...] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include "aeabi_shim.h"

typedef struct { volatile uint32_t magic, write_pos, total_bytes, flags; } shm_head_t;

static time_t mono_sec(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) return ts.tv_sec;
    return time(NULL);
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
    int fd = open("/tmp/vwcn_rebind", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) { write(fd, b, l); close(fd); chmod("/tmp/vwcn_rebind", 0666); }
}
static void send_cmd(const char *c) {
    int fd = open("/tmp/cl_alt_cmd", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) { write(fd, c, strlen(c)); close(fd); chmod("/tmp/cl_alt_cmd", 0666); }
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
static int pick_va(char *app, int appcap, int *nav) {
    char st[4096], cf[2048];
    int side = 0, lanes = 0;
    app[0] = 0; *nav = 0;
    if (read_file("/tmp/cluster_cp.state", st, sizeof st) > 0) {
        int sess = strstr(st, "session_active:b:true") != NULL, rs = -1, rg = -1;
        char *p = strstr(st, "\nroute_state:n:"); if (p) rs = atoi(p + 15);
        p = strstr(st, "\nsource_supports_rg:n:"); if (p) rg = atoi(p + 22);
        *nav = sess && rs >= 1 && rs != 2 && rg != 0;
        p = strstr(st, "\nslot_0_type:n:"); if (p) side = turn_side(atoi(p + 15));
        lanes = strstr(st, "\nlane_active:b:true") || strstr(st, "\nlane_active:n:1");
        p = strstr(st, "\nsource_name:s:");
        if (p) { p += 15; int i = 0; while (p[i] && p[i] != '\n' && i < appcap - 1) { app[i] = p[i]; i++; } app[i] = 0; }
        p = strstr(st, "\nslot_0_road:s:");
        if (p && g_fresh == 0 && *nav) {
            char r[96]; int i = 0; p += 15;
            while (p[i] && p[i] != '\n' && i < (int)sizeof r - 1) { r[i] = p[i]; i++; } r[i] = 0;
            if (strcmp(r, g_last_road)) {
                char m[160]; snprintf(m, sizeof m, "resumed guidance: next maneuver now \"%s\" side %d", r, side);
                if (g_last_road[0]) logs(m);
                snprintf(g_last_road, sizeof g_last_road, "%s", r);
            }
        }
    }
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
    if (read_file("/tmp/cl.conf", cf, sizeof cf) < 0 && read_file("/mnt/app/eso/bin/apps/cluster/cl.conf", cf, sizeof cf) < 0) return -1;
    int def = -1;
    /* v19.4: 3 = look at the picture (vision_va). Default 0 (off). 53 cluster screenshots from one drive: AMap puts the car at the centre of the safe area or
     * exactly ~213 px left/right of it, and the side follows the direction of the destination (the red line from the car),
     * not the next maneuver; after a reconnect it often does not shift at all. The head unit does not get the destination
     * direction, so a turn-based compensation is right only by chance. 1 = old turn-based compensation, 2 = auto as below.
     * v19.2: amap_turn in dash.conf (改装设置): 0 off, 1 on, 2 auto. AMap lane-level guidance does not move the
     * car toward the next turn, so the compensation would push it off-centre. The phone does not tell us that setting;
     * the clue is lane guidance data: two cars so far, the AMap that sends lanes is the one that does not shift the car.
     * Auto: once lanes were seen during the current guidance, compensation stays off until guidance ends. */
    char dc[8192];
    int mode = 0;
    if (read_file("/mnt/app/eso/bin/apps/cluster/dash.conf", dc, sizeof dc) > 0) {
        char *m = strstr(dc, "\namap_turn="); if (m) mode = atoi(m + 11);
    }
    static int lanes_seen = 0;
    if (!*nav) lanes_seen = 0;
    else if (lanes && !lanes_seen) { lanes_seen = 1; FILE *lf = fopen("/tmp/clusterd.log", "a"); if (lf) { fprintf(lf, "[%ld] lane data in this guidance (amap_turn=%d): turn compensation %s\n", (long)time(NULL), mode, mode == 2 ? "off" : "unchanged"); fclose(lf); } }
    g_mode = mode;
    int turn_on = mode == 1 || (mode == 2 && !lanes_seen && g_fresh == 1);
    for (char *l = strtok(cf, "\n"); l; l = strtok(NULL, "\n")) {
        while (*l == ' ') l++;
        if (!strncmp(l, "va=", 3)) { def = atoi(l + 3); continue; }
        if (!strncmp(l, "turn=", 5) && *nav && side && turn_on) {
            char *a = l + 5, *c1 = strchr(a, ','); if (!c1) continue;
            char *c2 = strchr(c1 + 1, ','); if (!c2) continue;
            *c1 = 0;
            if (app[0] && strstr(app, a)) return side < 0 ? atoi(c1 + 1) : atoi(c2 + 1);
            continue;
        }
        if (strncmp(l, "rule=", 5)) continue;
        char *a = l + 5, *c1 = strchr(a, ','); if (!c1) continue;
        char *c2 = strchr(c1 + 1, ','); if (!c2) continue;
        *c1 = 0;
        int nv = (c1[1] == '*') ? -1 : atoi(c1 + 1);
        int ok_app = !strcmp(a, "*") || (app[0] && strstr(app, a));
        if (ok_app && (nv < 0 || nv == *nav)) return atoi(c2 + 1);
    }
    return def;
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
    char cf[2048]; int i = 0;
    if (read_file("/tmp/cl.conf", cf, sizeof cf) < 0 && read_file("/mnt/app/eso/bin/apps/cluster/cl.conf", cf, sizeof cf) < 0) return -1;
    for (char *l = strtok(cf, "\n"); l; l = strtok(NULL, "\n")) {
        while (*l == ' ') l++;
        if (strncmp(l, "area=", 5)) continue;
        if (i++ == idx) { int x, y, w, h; if (sscanf(l + 5, "%d,%d,%d,%d", &x, &y, &w, &h) == 4) return x + w / 2; return -1; }
    }
    return -1;
}
static int turn_areas(const char *app, int *left, int *right) {
    char cf[2048];
    if (!app[0]) return 0;
    if (read_file("/tmp/cl.conf", cf, sizeof cf) < 0 && read_file("/mnt/app/eso/bin/apps/cluster/cl.conf", cf, sizeof cf) < 0) return 0;
    for (char *l = strtok(cf, "\n"); l; l = strtok(NULL, "\n")) {
        while (*l == ' ') l++;
        if (strncmp(l, "turn=", 5)) continue;
        char *a = l + 5, *c1 = strchr(a, ','); if (!c1) continue;
        *c1 = 0;
        if (strstr(app, a) && sscanf(c1 + 1, "%d,%d", left, right) == 2) return 1;
    }
    return 0;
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
    char b[1024];
    if (read_file("/tmp/dash.state", b, sizeof b) <= 0) return -1.0f;
    char *p = strstr(b, " spd=");
    return p ? (float)atof(p + 5) : -1.0f;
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
    /* 保持原厂默认 NVWSI_ENABLE_BUFFER_SYNC_OPTS=0（libnvwsi.so@0x5328 在 nbufs>2 遇乱序归还会永久掐死渲染；
     * 正常 EGL 路径由 libnvwsi 后台线程 NvRmSyncWait(2000) + displaymanager 消费端 glFinish() 双向封闭同步）。
     * 仅显式建 v23_nvwsi_fifo 时才开启实验性严格 FIFO。 */
    int no_fifo = (access("/mnt/app/eso/bin/apps/cluster/v23_no_fifo", F_OK) == 0 ||
                   access("/tmp/v23_no_fifo", F_OK) == 0 ||
                   access("/mnt/app/eso/bin/apps/cluster/v23_no_nvwsi_fifo", F_OK) == 0 ||
                   access("/tmp/v23_no_nvwsi_fifo", F_OK) == 0);
    int force_fifo = (access("/mnt/app/eso/bin/apps/cluster/v23_nvwsi_fifo", F_OK) == 0 ||
                      access("/tmp/v23_nvwsi_fifo", F_OK) == 0);
    if (force_fifo && !no_fifo) {
        setenv("NVWSI_ENABLE_BUFFER_SYNC_OPTS", "1", 1);
    } else {
        unsetenv("NVWSI_ENABLE_BUFFER_SYNC_OPTS");
    }
    /* 防复发自愈：若从裸 SSH 会话手动启动 clusterd 未继承 Persist/install.sh 的 LD_LIBRARY_PATH，
     * 自动补齐 /mnt/app/armle/usr/lib 等路径，杜绝子进程 cl_render 找不到 libz.so.2 退出触发误熔断。 */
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
    int new_stream = 1, stage = 0, zoomed = 0, idr_retried = 0;
    int fast_crash_cnt = 0, v23_fail_cnt = 0, safe_logged = 0, gles_child = 0, v23_child = 0;
    uint32_t wd_bytes = 0; int wd_init = 0, wd_frozen = 0; time_t wd_last_wake = 0; unsigned wd_seq = 0;
    time_t shown_t = 0;
    const char *did = getenv("CL_DISPID");
    if (!did || !*did) { setenv("CL_DISPID", "58", 1); did = "58"; }
    /* v23.8: 默认投屏激活期 Display 4 合成器对齐 rate30 (30Hz=33.3ms/帧)：
     *   - 与 iPhone CarPlay 仪表地图流 (28~30fps) 1:1 同步、较 v23.6 rate10 仍丝滑 3 倍；
     *   - 配合 v23 30fps 4 缓冲 (133.3ms 安全环深) 与原厂默认 NVWSI_ENABLE_BUFFER_SYNC_OPTS=0，
     *     彻底覆盖主屏 10208 整分唤醒 WFD_COMMIT_ENTIRE_DEVICE 的 70~100ms 阻塞窗，消除 P2869 1 帧整屏黑闪 (#14)；
     *   - 建 v23_rate60 可实验开启 rate60，建 v23_rate10 可切回 rate10；断开回退 back_seq 仍恢复原厂 rate10。 */
    const char *disp_rate = "rate30";
    if (access("/mnt/app/eso/bin/apps/cluster/v23_rate60", F_OK) == 0 ||
        access("/tmp/v23_rate60", F_OK) == 0) {
        disp_rate = "rate60";
    } else if (access("/mnt/app/eso/bin/apps/cluster/v23_rate10", F_OK) == 0 ||
               access("/tmp/v23_rate10", F_OK) == 0) {
        disp_rate = "rate10";
    }
    /* 实车冷启动验证（2026-11-29）：开机早期发出 vis0（setMapViewerClusterInvisible）会把尚未完成初始化的原车仪表地图
     * 状态机卡死在 vis=false, inst=1、阻断 win-33 挂入 displaymanager，导致仪表盘地图整块黑屏，且对 #14 闪屏无改善。
     * 因此默认绝不发送 vis0（保持稳定原厂行为 hold58,33;rate30;st）；仅显式建 v23_force_vis0 时才用于定向调试。 */
    int force_vis0 = (access("/mnt/app/eso/bin/apps/cluster/v23_force_vis0", F_OK) == 0 ||
                      access("/tmp/v23_force_vis0", F_OK) == 0) &&
                     (access("/mnt/app/eso/bin/apps/cluster/v23_keep_vis1", F_OK) != 0 &&
                      access("/tmp/v23_keep_vis1", F_OK) != 0);
    char show_seq[64];
    snprintf(show_seq, sizeof show_seq, force_vis0 ? "hold%s,33;vis0;%s;st" : "hold%s,33;%s;st", did, disp_rate);
    const char *back_seq = getenv("CL_BACKSEQ") ? getenv("CL_BACKSEQ") : "unhold;33;vis1;rate10;st";
    logm("clusterd v24.3.3 start", getpid());
    for (;;) {
        int safe_mode = (access("/mnt/app/eso/bin/apps/cluster/safe_mode", F_OK) == 0 ||
                         access("/tmp/vw_cluster_safe_mode", F_OK) == 0 ||
                         access("/tmp/cl_render_fused", F_OK) == 0);
        if (safe_mode) {
            write_cp_active(0);
            if (!safe_logged) { logs("safe_mode / render fuse active -> yielding cluster back to stock map [33]"); safe_logged = 1; }
            if (child > 0) {
                kill(child, SIGTERM); usleep(300000); kill(child, SIGKILL);
                waitpid(child, NULL, 0); child = 0; gles_child = 0; v23_child = 0; new_stream = 1;
                rebind(back_seq);
            }
            usleep(1000000);
            continue;
        }
        if (safe_logged) { safe_logged = 0; fast_crash_cnt = 0; v23_fail_cnt = 0; logs("safe_mode cleared -> clusterd resuming"); }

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
        /* 必须在 shm stall timeout 判定之后再计算 want_gles60，确保 dio_manager 崩溃停流时可立即平滑拉起 v23_idle（Issue #32） */
        int want_gles60 = (!active && access("/mnt/app/eso/bin/apps/cluster/gles60_mode", F_OK) == 0);
        write_cp_active(active ? 1 : 0);
        if (child > 0) {
            int wst = 0;
            if (waitpid(child, &wst, WNOHANG) == child) {
                time_t alive = mono_sec() - started;
                logm("renderer exited", child);
                child = 0;
                int was_gles = gles_child;
                int was_v23 = v23_child;
                gles_child = 0;
                v23_child = 0;
                /* v23 第 2 层熔断：信号硬崩溃（SIGSEGV/SIGABRT 等）立即退回经典 v22 通道；
                 * 冷启动阶段的非零退出（如 EGL/Screen 尚未就绪）允许自动重试 1 次，连续 2 次失败再写入 /tmp/v23_fallback_v22。 */
                if (was_v23 && alive < 30 && (!WIFEXITED(wst) || WEXITSTATUS(wst) != 0)) {
                    if (WIFSIGNALED(wst) || ++v23_fail_cnt >= 2) {
                        int ffd = open("/tmp/v23_fallback_v22", O_WRONLY | O_CREAT | O_TRUNC, 0666);
                        if (ffd >= 0) { const char *msg = "v23 rapid exit\n"; (void)write(ffd, msg, strlen(msg)); close(ffd); }
                        logs("LAYER-2 FUSE: v23 renderer exited abnormally -> auto fallback to v22.1 classic renderer");
                    } else {
                        logs("v23 renderer exited during cold start (1/2), retrying once before v22 fallback");
                    }
                    continue;
                }
                /* v22.0 Layer-3 fuse: 3 rapid crashes within 30s -> fuse off renderer and restore stock map [33] */
                if (alive < 30 && (!WIFEXITED(wst) || WEXITSTATUS(wst) != 0)) {
                    fast_crash_cnt++;
                    logm("renderer rapid crash count", fast_crash_cnt);
                    if (fast_crash_cnt >= 3) {
                        int ffd = open("/tmp/cl_render_fused", O_WRONLY | O_CREAT | O_TRUNC, 0666);
                        if (ffd >= 0) { const char *msg = "3 rapid crashes\n"; (void)write(ffd, msg, strlen(msg)); close(ffd); }
                        logs("FUSE TRIPPED: cl_render crashed 3 times rapidly -> restored stock map [33]");
                        rebind(back_seq);
                        continue;
                    }
                } else if (alive >= 60) {
                    fast_crash_cnt = 0;
                    v23_fail_cnt = 0;
                }
                (void)was_gles;
            } else if (mono_sec() - started >= 60 && (fast_crash_cnt > 0 || v23_fail_cnt > 0)) {
                fast_crash_cnt = 0;
                v23_fail_cnt = 0;
            }
        }
        if (active) {
            inactive = 0;
            if (child > 0 && gles_child) {
                kill(child, SIGTERM); usleep(300000); kill(child, SIGKILL);
                waitpid(child, NULL, 0); child = 0; gles_child = 0; v23_child = 0; new_stream = 1;
            }
            if (child <= 0) {
                child = fork();
                if (child == 0) {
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
                started = mono_sec(); stage = 0; idr_retried = 0; gles_child = 0; v23_child = want_v23;
                if (new_stream) { unlink("/tmp/cl_pan_mode"); new_stream = 0; zoomed = 0; v23_fail_cnt = 0; wd_init = 0; wd_frozen = 0; g_sess_t = started; g_fresh = -1; g_prev_nav = 0; g_last_road[0] = 0; }
                logm(want_v23 ? "v23 60fps renderer started" : "renderer started", child);
            } else if (stage == 0 && mono_sec() - started >= 2) {
                /* get a fresh key frame: the renderer creates its window on it. v19.4.1: the renderer also asks by itself
                 * once its decoder listens (a cold start took 2.4 s to get there, so this 2 s request was missed) */
                send_cmd("idr");
                stage = 1;
                logm("idr requested", 0);
            } else if (stage == 1) {
                char rb[32]; int ready = read_file("/tmp/cl_render_ready", rb, sizeof rb) > 0 && atoi(rb) == child;
                time_t ready_timeout = v23_child ? 20 : 8;
                if (ready) {
                    if (strcmp(did, "33") != 0) rebind(show_seq);   /* show our own displayable on the cluster */
                    stage = 2; shown_t = mono_sec();
                    if (v23_child) v23_fail_cnt = 0;
                    logm("renderer window ready, cluster list set (s after start)", (int)(shown_t - started));
                } else if (v23_child && !idr_retried && mono_sec() - started >= 6) {
                    /* 冷启动 CPU 100% 时第 2 秒的首次 idr 可能早于解码器就绪，第 6 秒补发一次催帧 */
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
                            logs("LAYER-2 FUSE: v23 window ready timeout (20s x2) -> auto fallback to v22.1 classic renderer");
                        } else {
                            logs("v23 window ready timeout (20s, 1/2), retrying once before v22 fallback");
                        }
                    } else {
                        logm("renderer window not ready after 8 s, restarting", child);
                    }
                    child = 0; v23_child = 0;
                }
            } else if (stage == 2 && mono_sec() - shown_t >= 2) {
                /* the phone keeps its zoom for the whole connection: zoom in once per connection, not per renderer */
                if (zoom_n > 0 && !zoomed) { char b[32]; snprintf(b, sizeof b, "zoomin %d", zoom_n); send_cmd(b); }
                /* set the list once more now that frames are being posted (cheap; the same list, no blink) */
                if (strcmp(did, "33") != 0) rebind(show_seq);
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
                    if (s) { wd_init = 1; wd_bytes = s->total_bytes; wd_frozen = 0; }
                } else if (s) {
                    /* 行车静止流看门狗：车速 >= 18 km/h 正常导航行驶时若连续 6 秒码率 < 600 kbps，自动唤醒高德副屏 */
                    uint32_t cur_b = s->total_bytes;
                    if (!wd_init) { wd_init = 1; wd_bytes = cur_b; }
                    else {
                        uint32_t db = cur_b - wd_bytes;
                        wd_bytes = cur_b;
                        float spd = nav ? read_speed_kmh() : -1.0f;
                        if (nav && spd >= 18.0f && db < 75000u) {
                            if (++wd_frozen >= 6 && (wd_last_wake == 0 || now_t - wd_last_wake >= 25)) {
                                char cmd[48];
                                snprintf(cmd, sizeof cmd, "wake 2 #w%u\n", ++wd_seq);
                                send_cmd(cmd);
                                logs("watchdog: cluster stream static while driving, sent wake");
                                wd_last_wake = now_t;
                                wd_frozen = 0;
                            }
                        } else {
                            wd_frozen = 0;
                        }
                    }
                }
            }
        } else if (want_gles60) {
            inactive = 0;
            if (child > 0 && !gles_child) {
                kill(child, SIGTERM); usleep(300000); kill(child, SIGKILL);
                waitpid(child, NULL, 0); child = 0; v23_child = 0; new_stream = 1;
            }
            if (child <= 0) {
                child = fork();
                if (child == 0) {
                    set_child_nvwsi_env();
                    char *gargv[] = { argv[1], (char *)(want_v23 ? "capture=v23_idle" : "capture=gles60"), (char *)"xres=1920", (char *)"yres=639", NULL };
                    execv(argv[1], gargv);
                    _exit(127);
                }
                started = mono_sec(); stage = 0; gles_child = 1; v23_child = want_v23;
                logm(want_v23 ? "v23 idle 60fps renderer started" : "gles60 standalone renderer started", child);
            } else if (stage == 0) {
                char rb[32];
                if (read_file("/tmp/cl_render_ready", rb, sizeof rb) > 0 && atoi(rb) == child) {
                    if (strcmp(did, "33") != 0) rebind(show_seq);
                    stage = 2; shown_t = mono_sec();
                    if (v23_child) v23_fail_cnt = 0;
                    logm("gles60 window ready", child);
                } else if (mono_sec() - started >= (time_t)(v23_child ? 20 : 8)) {
                    kill(child, SIGTERM); usleep(300000); kill(child, SIGKILL);
                    waitpid(child, NULL, 0);
                    if (v23_child) {
                        if (++v23_fail_cnt >= 2) {
                            int ffd = open("/tmp/v23_fallback_v22", O_WRONLY | O_CREAT | O_TRUNC, 0666);
                            if (ffd >= 0) { const char *msg = "v23_idle init timeout\n"; (void)write(ffd, msg, strlen(msg)); close(ffd); }
                            logs("LAYER-2 FUSE: v23_idle window ready timeout (20s x2) -> auto fallback to gles60 classic renderer");
                        } else {
                            logs("v23_idle window ready timeout (20s, 1/2), retrying once before gles60 fallback");
                        }
                    } else {
                        logm("gles60 window not ready after 8 s, restarting", child);
                    }
                    child = 0; gles_child = 0; v23_child = 0;
                }
            }
        } else if (child > 0 && ++inactive >= 6) {   /* ~3 s without stream: release window 33 */
            kill(child, SIGTERM); usleep(500000); kill(child, SIGKILL);
            waitpid(child, NULL, 0); logm("renderer stopped", child); child = 0; gles_child = 0; v23_child = 0;
            new_stream = 1;
            usleep(500000);
            rebind(back_seq);                 /* back to native map 33, same steps as the VIEW key */
            logm("rebind requested", 0);
        }
        usleep(500000);
    }
}
