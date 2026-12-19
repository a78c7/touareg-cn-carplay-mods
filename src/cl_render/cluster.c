/*
 * SPDX-License-Identifier: CC-BY-NC-SA-4.0
 * Copyright (c) 2026 fifthBro
 * https://fifthbro.github.io
 *
 * Licensed under CC BY-NC-SA 4.0
 * https://creativecommons.org/licenses/by-nc-sa/4.0/
 * NOT FOR COMMERCIAL USE
 */

/*
 * cluster.c — VW Touareg CR (MH2p / QNX 6.6 Tegra K1) CarPlay cluster renderer
 *
 * Adapted from fifthBro/mh2p-cluster (aa_cluster_mirror.c) under CC BY-NC-SA 4.0.
 * Modes (v25.0):
 *   - capture=h264     : classic NVDEC H.264 -> QNX Screen window 58 + dash/navbox CPU overlay
 *   - capture=v23      : unified 30fps GLES2 + QuickJS theme engine (v23_gles.c) with live CarPlay map
 *   - capture=v23_idle : parked custom-theme renderer when CarPlay is disconnected
 *
 * Cross-built via src/build.sh (clang + GNU ld, linked against soname stubs for libscreen/libEGL/libGLESv2).
 */

#include <screen/screen.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <dlfcn.h>                /* h264 mode: dlopen NvMedia/parser */
#include "cluster_h264_shm.h"
/* Embedded 2s boot splash removed for instant map startup;
 * CC BY-NC-SA 4.0 credit is preserved in README and docs/licenses/THIRD_PARTY_NOTICES.md. */
#include <sys/stat.h>
#include <sys/mman.h>
#include <signal.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <stdint.h>
#include <time.h>
#include "cl_conf_parse.h"
#include "cl_display_events.h"

static const char *cl_disp_id(void) { const char *e = getenv("CL_DISPID"); return (e && *e) ? e : "33"; }

#ifdef USE_DASH
#include "dash.c"                 /* v16/v21/v25: cluster info box + Seqlock SHM telemetry */
#include "navbox.c"               /* v20/v21/v25: large-font CarPlay navigation card (AMap/Baidu/Apple) */
static void dash_setup(int win_w, int win_h);
#endif
/* SCREEN_FORMAT_YV12 — used in h264 mode for the decode window */
#define SCREEN_FORMAT_YV12  13

/* Default cluster display size — auto-detected at startup from displayable 33
 * via QNX screen API; VW Touareg CR7 Digital Cockpit is 1920x720 (displayable
 * 33/58 map viewport 1920x639), passed explicitly via xres=1920 yres=639. */
#define DISP_W_DEFAULT  1280
#define DISP_H_DEFAULT   860
#define DISP_ID_TARGET  33
static int DISP_W = DISP_W_DEFAULT;
static int DISP_H = DISP_H_DEFAULT;

/* Query the actual pixel dimensions of displayable 33 via the QNX screen API.
 * Returns 0 on success (sets *out_w, *out_h), non-zero on failure (caller
 * should fall back to defaults / explicit args).
 *
 * Enumerates all displays in the application context, picks the one whose
 * integer SCREEN_PROPERTY_ID matches DISP_ID_TARGET (=33 on MH2P/Macan),
 * then reads its SCREEN_PROPERTY_SIZE. */
static int detect_disp_size(int target_id, int* out_w, int* out_h) {
    screen_context_t ctx = NULL;
    if (screen_create_context(&ctx, SCREEN_APPLICATION_CONTEXT) != 0)
        return -1;

    int n_displays = 0;
    if (screen_get_context_property_iv(ctx, SCREEN_PROPERTY_DISPLAY_COUNT,
                                       &n_displays) != 0 || n_displays <= 0) {
        screen_destroy_context(ctx);
        return -2;
    }

    screen_display_t* displays =
        (screen_display_t*)malloc((size_t)n_displays * sizeof(screen_display_t));
    if (!displays) {
        screen_destroy_context(ctx);
        return -3;
    }
    if (screen_get_context_property_pv(ctx, SCREEN_PROPERTY_DISPLAYS,
                                       (void**)displays) != 0) {
        free(displays);
        screen_destroy_context(ctx);
        return -4;
    }

    int found = -5;
    for (int i = 0; i < n_displays; i++) {
        int id = 0;
        if (screen_get_display_property_iv(displays[i], SCREEN_PROPERTY_ID,
                                           &id) != 0)
            continue;
        if (id != target_id) continue;

        int size[2] = { 0, 0 };
        if (screen_get_display_property_iv(displays[i], SCREEN_PROPERTY_SIZE,
                                           size) == 0
                && size[0] >= 64 && size[1] >= 64) {
            *out_w = size[0];
            *out_h = size[1];
            found = 0;
        }
        break;
    }

    free(displays);
    screen_destroy_context(ctx);
    return found;
}

/* -------- GL via eglGetProcAddress (never link -lGLESv2 directly) -------- */
typedef void   (*PFN_Viewport)(GLint,GLint,GLsizei,GLsizei);
typedef void   (*PFN_ClearColor)(GLfloat,GLfloat,GLfloat,GLfloat);
typedef void   (*PFN_Clear)(GLbitfield);
typedef GLuint (*PFN_CreateShader)(GLenum);
typedef void   (*PFN_ShaderSource)(GLuint,GLsizei,const GLchar**,const GLint*);
typedef void   (*PFN_CompileShader)(GLuint);
typedef GLuint (*PFN_CreateProgram)(void);
typedef void   (*PFN_AttachShader)(GLuint,GLuint);
typedef void   (*PFN_LinkProgram)(GLuint);
typedef void   (*PFN_UseProgram)(GLuint);
typedef void   (*PFN_GenTextures)(GLsizei,GLuint*);
typedef void   (*PFN_BindTexture)(GLenum,GLuint);
typedef void   (*PFN_TexParameteri)(GLenum,GLenum,GLint);
typedef void   (*PFN_TexImage2D)(GLenum,GLint,GLint,GLsizei,GLsizei,GLint,GLenum,GLenum,const void*);
typedef void   (*PFN_TexSubImage2D)(GLenum,GLint,GLint,GLint,GLsizei,GLsizei,GLenum,GLenum,const void*);
typedef GLint  (*PFN_GetAttribLocation)(GLuint,const GLchar*);
typedef void   (*PFN_EnableVertexAttribArray)(GLuint);
typedef void   (*PFN_VertexAttribPointer)(GLuint,GLint,GLenum,GLboolean,GLsizei,const void*);
typedef void   (*PFN_DrawArrays)(GLenum,GLint,GLsizei);
typedef GLint  (*PFN_GetUniformLocation)(GLuint,const GLchar*);
typedef void   (*PFN_Uniform1i)(GLint,GLint);
typedef void   (*PFN_ActiveTexture)(GLenum);

static PFN_Viewport              gl_Viewport;
static PFN_ClearColor            gl_ClearColor;
static PFN_Clear                 gl_Clear;
static PFN_CreateShader          gl_CreateShader;
static PFN_ShaderSource          gl_ShaderSource;
static PFN_CompileShader         gl_CompileShader;
static PFN_CreateProgram         gl_CreateProgram;
static PFN_AttachShader          gl_AttachShader;
static PFN_LinkProgram           gl_LinkProgram;
static PFN_UseProgram            gl_UseProgram;
static PFN_GenTextures           gl_GenTextures;
static PFN_BindTexture           gl_BindTexture;
static PFN_TexParameteri         gl_TexParameteri;
static PFN_TexImage2D            gl_TexImage2D;
static PFN_TexSubImage2D         gl_TexSubImage2D;
static PFN_GetAttribLocation     gl_GetAttribLocation;
static PFN_EnableVertexAttribArray gl_EnableVertexAttribArray;
static PFN_VertexAttribPointer   gl_VertexAttribPointer;
static PFN_DrawArrays            gl_DrawArrays;
static PFN_GetUniformLocation    gl_GetUniformLocation;
static PFN_Uniform1i             gl_Uniform1i;
static PFN_ActiveTexture         gl_ActiveTexture;

static void *cl_gl_sym(const char *name) {
    static void *h_gles = NULL;
    static int tried_dl = 0;
    void *p = (void *)eglGetProcAddress(name);
    if (!p) p = dlsym(RTLD_DEFAULT, name);
    if (!p && !tried_dl) {
        tried_dl = 1;
        h_gles = dlopen("libGLESv2.so.2", RTLD_LAZY | RTLD_GLOBAL);
    }
    if (!p && h_gles) p = dlsym(h_gles, name);
    return p;
}

static void load_gl(void) {
#define L(n) gl_##n = (PFN_##n)cl_gl_sym("gl" #n)
    L(Viewport); L(ClearColor); L(Clear);
    L(CreateShader); L(ShaderSource); L(CompileShader);
    L(CreateProgram); L(AttachShader); L(LinkProgram); L(UseProgram);
    L(GenTextures); L(BindTexture); L(TexParameteri);
    L(TexImage2D); L(TexSubImage2D);
    L(GetAttribLocation); L(EnableVertexAttribArray); L(VertexAttribPointer);
    L(DrawArrays); L(GetUniformLocation); L(Uniform1i); L(ActiveTexture);
#undef L
}

/* parse "key=value" args */
static float get_arg_f(int argc, char **argv, const char *key, float def) {
    int i;
    size_t klen = strlen(key);
    for (i = 1; i < argc; i++) {
        if (strncmp(argv[i], key, klen) == 0 && argv[i][klen] == '=')
            return (float)atof(argv[i] + klen + 1);
    }
    return def;
}

static const char *get_arg_s(int argc, char **argv, const char *key, const char *def) {
    int i;
    size_t klen = strlen(key);
    for (i = 1; i < argc; i++) {
        if (strncmp(argv[i], key, klen) == 0 && argv[i][klen] == '=')
            return argv[i] + klen + 1;
    }
    return def;
}

/* Verbose log level (set from verbose= arg, gates LOG() stdout output). */
int g_verbose = 0;
/* v19.4: the renderer runs with stdout on /dev/null, so a start-up that never gets its window left no trace. Until the
 * window exists, every LOG line also goes to /tmp/cl_render_dbg (appended per run with a pid header, kept < 64 KB). */
#include <stdarg.h>
static int g_rdbg = 1;
static uint64_t now_us(void);
static void rdbg_write_ex(int is_err, const char *fmt, va_list ap) {
    static int fd = -2;
    if (fd == -2) {
        struct stat st;
        if (stat("/tmp/cl_render_dbg", &st) == 0 && st.st_size > 65536) unlink("/tmp/cl_render_dbg");
        fd = open("/tmp/cl_render_dbg", O_WRONLY | O_CREAT | O_APPEND, 0666);
        if (fd >= 0) { char h[64]; int n = snprintf(h, sizeof h, "=== pid %d\n", (int)getpid()); write(fd, h, n); }
    }
    static int total;
    /* 常规流水上限 48KB 防撑爆 /tmp RAMFS；额外预留 48KB..64KB 专供运行期硬解/送显/溢出异常告警 */
    int cap = is_err ? 64000 : 48000;
    if (fd < 0 || total > cap) return;
    char b[320]; int n = snprintf(b, sizeof b, "[%llu] ", (unsigned long long)(now_us() / 1000ULL));
    int m = vsnprintf(b + n, sizeof b - n, fmt, ap);
    if (m > (int)sizeof b - n - 1) m = (int)sizeof b - n - 1;
    if (m > 0) { write(fd, b, n + m); total += n + m; }
}
static void rdbg_printf(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); rdbg_write_ex(0, fmt, ap); va_end(ap);
}
static void rdbg_err(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); rdbg_write_ex(1, fmt, ap); va_end(ap);
}
#define LOG(...) do { if (g_verbose) printf(__VA_ARGS__); if (g_rdbg) rdbg_printf(__VA_ARGS__); } while(0)
static volatile int g_wait_idr;
/* v19.5: ask cl_probe (in the CarPlay process) for a key frame; "#<tag><n>" keeps repeated requests distinct */
static void request_key_frame(const char *why) {
    static unsigned n;
    int cfd = open("/tmp/cl_alt_cmd", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (cfd >= 0) { char cb[48]; int cl = snprintf(cb, sizeof cb, "idr 1 #%c%u\n", why[0], ++n); write(cfd, cb, cl); close(cfd); }
}

/* -------- verbose=2: redirect stdout to rotating log file -------- */
#define LOG_FILENAME   "cluster_daemon.log"
#define LOG_MAX_BYTES  (1024 * 1024)   /* 1 MB — truncate and restart */

static void log_open(void) {
    static const char *fs_roots[] = {
        "/fs/usb0_0", "/fs/usb1_0", "/fs/sda0", "/fs/sdb0", "/tmp", NULL
    };
    char path[256];
    int i;
    for (i = 0; fs_roots[i]; i++) {
        snprintf(path, sizeof(path), "%s/" LOG_FILENAME, fs_roots[i]);

        /* probe writability */
        FILE *f = fopen(path, "a");
        if (!f) continue;

        /* truncate if already >= 1MB */
        struct stat st;
        if (fstat(fileno(f), &st) == 0 && st.st_size >= LOG_MAX_BYTES) {
            fclose(f);
            f = fopen(path, "w");
            if (!f) continue;
        }

        dup2(fileno(f), STDOUT_FILENO);
        dup2(STDOUT_FILENO, STDERR_FILENO);
        fclose(f);
        setvbuf(stdout, NULL, _IOLBF, 0);
        printf("[log] %s\n", path);
        return;
    }
    fprintf(stderr, "[log] no writable fs found, falling back to console\n");
}

/* Forward declaration — h264/v23 decode entry defined below. Reads raw H.264 from
 * /dev/shmem/cluster_h264_shm (filled by cl_probe.so), NvMedia decodes to YV12,
 * and either blits via QNX Screen (h264 mode) or hands off to the v23 GLES2 thread. */
int run_h264_mode(int argc, char **argv);
static const cluster_h264_shm_base_t *g_shm_ro = NULL;
static volatile uint32_t g_shm_last_total = 0;
static volatile uint32_t g_shm_overrun_cnt = 0;
static int g_h264_exit_code = 0;

static inline uint32_t cl_shm_live_backlog(void) {
    return cluster_shm_backlog_bytes(g_shm_ro, g_shm_last_total);
}
#ifdef USE_DASH
static volatile int g_v23_mode = 0;
static volatile sig_atomic_t g_v23_stop = 0;
static int v23_map_setup(int w, int h);
static int v23_map_on_decoded_frame(int didx, const int *blit_attribs);
static void v23_map_shutdown(void);
static void v23_probe_init_classic(void);
static int v23_probe_enqueue_blit(int didx, const int *blit_attribs);
static int v23_classic_should_shield(int didx, int have_clean_frame);
static int run_v23_idle_mode(int argc, char **argv);
static int run_v23_offroad_mode(int argc, char **argv);
static int run_dash_overlay_mode(int argc, char **argv);
static volatile int g_v23_extra_up = 0;
#endif

static uint64_t now_us(void);

int main(int argc, char **argv) {
    /* 焊死原厂默认 NVWSI_ENABLE_BUFFER_SYNC_OPTS=0（libnvwsi.so@0x5328 在 nbufs>2 遇乱序归还会永久掐死渲染；
     * 正常 EGL 路径由 libnvwsi 后台线程 NvRmSyncWait(2000) + displaymanager 消费端 glFinish() 双向封闭同步）。 */
    unsetenv("NVWSI_ENABLE_BUFFER_SYNC_OPTS");

    /* Parse verbose= early so log_open() can take effect before any LOG calls. */
    g_verbose = (int)get_arg_f(argc, argv, "verbose", 0.0f);
    if (g_verbose >= 2) log_open();

    /* Resolve cluster display resolution. */
    float xres_arg = get_arg_f(argc, argv, "xres", -1.0f);
    float yres_arg = get_arg_f(argc, argv, "yres", -1.0f);
    if (xres_arg >= 64.0f && yres_arg >= 64.0f) {
        DISP_W = (int)xres_arg;
        DISP_H = (int)yres_arg;
        LOG("display size: %dx%d (from args, auto-detect skipped)\n", DISP_W, DISP_H);
    } else {
        int auto_w = 0, auto_h = 0;
        int auto_ok = (detect_disp_size(DISP_ID_TARGET, &auto_w, &auto_h) == 0);
        DISP_W = (xres_arg >= 64.0f) ? (int)xres_arg
               : (auto_ok ? auto_w : DISP_W_DEFAULT);
        DISP_H = (yres_arg >= 64.0f) ? (int)yres_arg
               : (auto_ok ? auto_h : DISP_H_DEFAULT);
        LOG("display size: %dx%d (xres_arg=%.0f yres_arg=%.0f auto=%s %dx%d)\n",
            DISP_W, DISP_H, xres_arg, yres_arg,
            auto_ok ? "ok" : "fail", auto_w, auto_h);
    }

    int events_ok = cl_events_start();
    LOG("DISPLAY_EVT enabled=%d\n", events_ok);
    /* capture= 渲染模式选择（v25.0 仅保留 h264 经典硬解 + v23/v23_idle 30fps GLES2 引擎） */
    const char *capture = get_arg_s(argc, argv, "capture", "h264");
    if (strcmp(capture, "h264") == 0) {
        return run_h264_mode(argc, argv);
    }
#ifdef USE_DASH
    if (strcmp(capture, "v23") == 0) {
        g_v23_mode = 1;
        return run_h264_mode(argc, argv);
    }
    if (strcmp(capture, "v23_idle") == 0) {
        return run_v23_idle_mode(argc, argv);
    }
    if (strcmp(capture, "v23_offroad") == 0) {
        return run_v23_offroad_mode(argc, argv);
    }
    if (strcmp(capture, "dash_overlay") == 0) {
        return run_dash_overlay_mode(argc, argv);
    }
#endif
    LOG("unsupported capture mode: '%s' (supported: h264, v23, v23_idle, v23_offroad, dash_overlay)\n", capture);
    return 2;
}
/* Args populated by run_h264_mode(). Read
 * inside cb_display_picture to compute SCREEN_BLIT_* attribs from
 * mode / zoom / pan. */
struct h264_args {
    const char* mode;     /* letter, fill, stretch, native */
    float zoomX, zoomY;
    float panX, panY;
    int   xres, yres;     /* cluster window (output) dimensions */
};
static struct h264_args g_h264_args = {
    .mode = "letter", .zoomX = 1.0f, .zoomY = 1.0f,
    .panX = 0.0f, .panY = 0.0f, .xres = 0, .yres = 0,
};
/* Touareg v15 "tall" mode: the phone is told the cluster is 1920xH (H > 640) and centres the map/car in that
 * taller frame; we show only rows [g_crop_top, g_crop_top + yres) so the car sits in the lower part of the panel.
 * Active only when the decoded height is clearly larger than yres. g_post_w/h = post window size. */
static int g_crop_top = 0;
static int g_post_w = 0, g_post_h = 0;
/* v19.2: while adaptive cruise control is on, the cluster draws the ACC symbol at the bottom centre, right where the
 * car icon sits. The Java plug-in writes acc=0/1 into /tmp/dash.state; we then show rows acc_up lower in the tall
 * frame (= the whole map moves up by acc_up), stepping a few rows per frame. Works for every app because it only
 * changes which rows of the phone's frame are shown. cl.conf: acc_up=<rows> (0 = off). */
/* Note: in-binary fallback defaults below (car_up=0, acc_up=55) are overridden by
 * dash.conf / touareg_netd unified defaults (car_up=35, acc_up=55; 0..90 lossless crop,
 * 91..150 extra upward shift with soft bottom fade for AMap minimalist blue-dot mode). */
static int g_crop_base = 0, g_crop_target = 0, g_acc_up = 55, g_car_up = 0, g_acc_on = 0;
static int g_extra_up = 0, g_extra_target = 0;
/* v19.5: wide stream (cl.conf wide= in cl_probe): the phone draws on a canvas wider than the cluster, the 1920 layout
 * sits in its middle (g_x0 = (W-1920)/2). We show a window of it: anchored so canvas point (g_x0+959+pan, croptop+
 * g_anchor_y) lands on the cluster target (959, g_anchor_y); view=<percent> shows the canvas at that size (85 =
 * 1/0.85 of the canvas in each direction, more map ahead, everything smaller); pan follows the AMap car icon. */
static int g_view = 100, g_anchor_y = 556, g_x0 = 0, g_pan_mode = 0;
static volatile int g_pan_tgt = 0;
static int g_pan_cur = 0;
static uint64_t g_acc_poll_ms = 0;
static void read_crop_conf(void) {
    static const char *paths[] = { "/tmp/cl.conf", "/mnt/app/eso/bin/apps/cluster/cl.conf" };
    for (unsigned i = 0; i < 2; i++) {
        FILE *f = fopen(paths[i], "r"); if (!f) continue;
        char l[CL_CONF_LINE_MAX]; int v;
        while (cl_conf_fgets_line(f, l, sizeof l, NULL)) {
            char *p = cl_conf_ltrim(l);
            if (*p == '\0' || *p == '#') continue;
            if (sscanf(p, "croptop = %d", &v) == 1) g_crop_top = v;
            else if (sscanf(p, "view = %d", &v) == 1) g_view = v < 60 ? 60 : v > 100 ? 100 : v;
            else if (sscanf(p, "anchor_y = %d", &v) == 1) g_anchor_y = v < 100 ? 100 : v > 630 ? 630 : v;
            else if (sscanf(p, "acc_up = %d", &v) == 1) g_acc_up = v < 0 ? 0 : v;
        }
        fclose(f);
        break;
    }
    /* v19.2: dash.conf (refreshed by every USB install, edited by 改装设置) wins: car_up = always, acc_up = with ACC */
    FILE *f = fopen("/mnt/app/eso/bin/apps/cluster/dash.conf", "r");
    if (f) {
        char l[CL_CONF_LINE_MAX]; int v;
        while (cl_conf_fgets_line(f, l, sizeof l, NULL)) {
            char *p = cl_conf_ltrim(l);
            if (*p == '\0' || *p == '#') continue;
            if (sscanf(p, "car_up = %d", &v) == 1) g_car_up = v < 0 ? 0 : (v > 150 ? 150 : v);
            else if (sscanf(p, "acc_up = %d", &v) == 1) g_acc_up = v < 0 ? 0 : (v > 90 ? 90 : v);
        }
        fclose(f);
    }
}
/* acc=1 in dash telemetry that is still being updated (stale >5s -> treat as off) */
#ifndef USE_DASH
static long g_acc_last_n = -1;
static uint64_t g_acc_n_ms = 0;
#endif
static int read_acc_flag(uint64_t now_ms) {
#ifdef USE_DASH
    /* 线程安全读取 Seqlock SHM 遥测快照，统一防无符号下溢并严守 >5s 过期防呆 */
    dash_vals_t snap;
    uint64_t last_new_ms = 0;
    long last_n = -1;
    if (!dash_get_latest_snapshot(now_ms, &snap, NULL, &last_new_ms, &last_n)) return 0;
    uint64_t cur_ms = dash_mono_ms(now_ms);
    if (last_n < 0 || dash_elapsed_ms(cur_ms, last_new_ms) >= 5000ULL) return 0;
    return snap.acc ? 1 : 0;
#else
    FILE *f = fopen("/tmp/dash.state", "r");
    if (!f) f = fopen("/tmp/dash.state.new", "r");
    if (!f) return 0;
    char l[1024]; int on = 0; long n = -1;
    if (fgets(l, sizeof l, f) && strchr(l, '\n')) {
        if (sscanf(l, "n=%ld", &n) == 1 && n != g_acc_last_n) { g_acc_last_n = n; g_acc_n_ms = now_ms; }
        const char *a = strstr(l, " acc=");
        on = a && a[5] == '1';
    }
    fclose(f);
    return on && (now_ms >= g_acc_n_ms ? (now_ms - g_acc_n_ms) : 0ULL) < 5000ULL;
#endif
}
/* once per frame in tall mode: poll every 300 ms, move g_crop_top (0..max lossless) and
 * g_extra_up (0..60 excess beyond max, total up-shift up to 150 px) toward targets by up to 4 rows/frame */
static void crop_tick(int dec_h, int out_h) {
    int max = dec_h - out_h; if (max < 0) max = 0;
    uint64_t now = now_us() / 1000ULL;
    if (g_acc_up > 0 && now - g_acc_poll_ms >= 300) {
        g_acc_poll_ms = now;
        int on = read_acc_flag(now);
        if (on != g_acc_on) { g_acc_on = on; LOG("acc %s: map %s %d rows\n", on ? "on" : "off", on ? "up" : "back", g_acc_up); }
    }
    int raw_want = g_crop_base + g_car_up + (g_acc_on ? g_acc_up : 0);
    if (raw_want < 0) raw_want = 0;
    int max_total = g_crop_base + 150;
    if (raw_want > max_total) raw_want = max_total;
    g_crop_target = raw_want > max ? max : raw_want;
    g_extra_target = raw_want > max ? (raw_want - max) : 0;
    if (g_extra_target > 60) g_extra_target = 60;
    if (g_crop_top < g_crop_target) g_crop_top = g_crop_top + 4 > g_crop_target ? g_crop_target : g_crop_top + 4;
    else if (g_crop_top > g_crop_target) g_crop_top = g_crop_top - 4 < g_crop_target ? g_crop_target : g_crop_top - 4;
    if (g_extra_up < g_extra_target) g_extra_up = g_extra_up + 4 > g_extra_target ? g_extra_target : g_extra_up + 4;
    else if (g_extra_up > g_extra_target) g_extra_up = g_extra_up - 4 < g_extra_target ? g_extra_target : g_extra_up - 4;
#ifdef USE_DASH
    g_v23_extra_up = g_extra_up;
#endif
}

/* Three-stage render state for daemon-controlled h264 lifecycle:
 *   STAGE_PREPARE   — decoder running, NOT posting to displayable 33.
 *                     post_win created with VISIBLE=0 so other apps own 33.
 *   STAGE_RENDERING — full pipeline: blit + screen_post_window per decoded frame.
 *   STAGE_PAUSED    — like PREPARE: decoder runs, post_win VISIBLE=0, no posts.
 *
 * SIGUSR1 → request promote to RENDERING (from PREPARE or PAUSED).
 * SIGUSR2 → request pause (RENDERING → PAUSED).
 * SIGTERM → exit.
 *
 * Whether Java actually asks h264 to pause is its own decision — daemon just
 * forwards signals. Today we keep h264 rendering through HMI focus changes
 * (cluster channel is independent of HMI video focus); pause path exists for
 * when/if we change that.
 *
 * Default state (no `prepare` arg) is RENDERING — backward-compatible with
 * direct CLI invocation (`cluster capture=h264 ...`). */
typedef enum { STAGE_PREPARE = 0, STAGE_RENDERING = 1, STAGE_PAUSED = 2 } render_stage_t;
static volatile sig_atomic_t g_render_stage = STAGE_RENDERING;
static volatile sig_atomic_t g_resume_requested = 0;
static volatile sig_atomic_t g_pause_requested  = 0;
static volatile sig_atomic_t g_term_req         = 0;

static void on_sigusr1(int sig) { (void)sig; g_resume_requested = 1; }
static void on_sigusr2(int sig) { (void)sig; g_pause_requested  = 1; }
static void on_sigterm(int sig) {
    (void)sig;
    g_term_req = 1;
#ifdef USE_DASH
    g_v23_stop = 1;
#endif
}

/* Heartbeat re-post: when the decoder goes idle (phone stops sending H.264,
 * e.g. CarPlay / overseas AA loading splash → wait for user nav), cb_display_picture stops
 * firing, no new posts arrive, and the compositor releases post_win's buffer
 * → cluster goes BLACK. Track the last-posted pidx and re-post it from the
 * decode loop's idle path every ~50ms so the compositor stays active. */
static int      g_last_posted_pidx = -1;
static uint64_t g_last_post_ms     = 0;

/* DISP_W / DISP_H are runtime statics declared at file top (line ~80).
 * Auto-detected from displayable 33 at startup, overridable via xres=/yres=.
 * Earlier this section had its own `#define DISP_W 1280` / `DISP_H 860`
 * which shadowed the statics for all code from here to EOF — removed. */
#define MAX_SURFACES     12
#define MAX_POST_BUFFERS 8

/* ------------------------------------------------------------------ */
/*  NvMedia function types (all loaded via dlsym)                     */
/* ------------------------------------------------------------------ */
typedef void* (*fn_device_create)(void);
typedef void  (*fn_device_destroy)(void*);
typedef void* (*fn_decoder_create)(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
typedef void  (*fn_destroy)(void*);
typedef int   (*fn_decoder_render)(void*,void*,void*,uint32_t,void*);
typedef void  (*fn_decoder_set_attr)(void*,uint32_t,void*);
typedef void* (*fn_surface_create)(void*,uint32_t,uint32_t,uint32_t);
typedef int   (*fn_surface_wait)(void*,uint32_t);
typedef int   (*fn_surface_lock)(void*,void*);
typedef void  (*fn_surface_unlock)(void*);
typedef void* (*fn_parser_create)(void*);
typedef int   (*fn_parser_set_attr)(void*,uint32_t,uint32_t,void*);
typedef int   (*fn_parser_parse)(void*,void*);
typedef void  (*fn_parser_flush)(void*);
typedef void  (*fn_parser_destroy)(void*);
typedef int   (*fn_sibling_create)(void*,void*,void**);

static struct {
    fn_device_create    DeviceCreate;
    fn_device_destroy   DeviceDestroy;
    fn_decoder_create   DecoderCreate;
    fn_destroy          DecoderDestroy;
    fn_decoder_render   DecoderRender;
    fn_decoder_set_attr DecoderSetAttr;
    fn_surface_create   SurfaceCreate;
    fn_destroy          SurfaceDestroy;
    fn_surface_wait     SurfaceWait;
    fn_surface_lock     SurfaceLock;
    fn_surface_unlock   SurfaceUnlock;
    fn_parser_create    ParserCreate;
    fn_parser_set_attr  ParserSetAttr;
    fn_parser_parse     ParserParse;
    fn_parser_flush     ParserFlush;
    fn_parser_destroy   ParserDestroy;
    fn_sibling_create   SiblingCreate;
} nv;

static int load_nvmedia(void) {
    void* h1 = dlopen("libnvmedia.so", RTLD_NOW);
    void* h2 = dlopen("libnvparser.so", RTLD_NOW);
    if (!h1) { LOG("dlopen libnvmedia.so failed: %s\n", dlerror()); return -1; }
    if (!h2) { LOG("dlopen libnvparser.so failed: %s\n", dlerror()); return -1; }

    nv.DeviceCreate  = (fn_device_create)dlsym(h1, "NvMediaDeviceCreate");
    nv.DeviceDestroy = (fn_device_destroy)dlsym(h1, "NvMediaDeviceDestroy");
    nv.DecoderCreate = (fn_decoder_create)dlsym(h1, "NvMediaVideoDecoderCreateEx");
    nv.DecoderDestroy= (fn_destroy)dlsym(h1, "NvMediaVideoDecoderDestroy");
    nv.DecoderRender = (fn_decoder_render)dlsym(h1, "NvMediaVideoDecoderRender");
    nv.DecoderSetAttr= (fn_decoder_set_attr)dlsym(h1, "NvMediaVideoDecoderSetAttributes");
    nv.SurfaceCreate = (fn_surface_create)dlsym(h1, "NvMediaVideoSurfaceCreate");
    nv.SurfaceDestroy= (fn_destroy)dlsym(h1, "NvMediaVideoSurfaceDestroy");
    nv.SurfaceWait   = (fn_surface_wait)dlsym(h1, "NvMediaVideoSurfaceWaitForCompletion");
    nv.SurfaceLock   = (fn_surface_lock)dlsym(h1, "NvMediaVideoSurfaceLock");
    nv.SurfaceUnlock = (fn_surface_unlock)dlsym(h1, "NvMediaVideoSurfaceUnlock");
    nv.SiblingCreate = (fn_sibling_create)dlsym(h1, "NvxScreenCreateNvMediaVideoSurfaceSibling");
    nv.ParserCreate  = (fn_parser_create)dlsym(h2, "video_parser_create");
    nv.ParserSetAttr = (fn_parser_set_attr)dlsym(h2, "video_parser_set_attribute");
    nv.ParserParse   = (fn_parser_parse)dlsym(h2, "video_parser_parse");
    nv.ParserFlush   = (fn_parser_flush)dlsym(h2, "video_parser_flush");
    nv.ParserDestroy = (fn_parser_destroy)dlsym(h2, "video_parser_destroy");

    if (!nv.DeviceCreate || !nv.DecoderCreate || !nv.ParserCreate || !nv.ParserParse) {
        LOG("critical NvMedia symbols missing\n");
        return -1;
    }
    LOG("NvMedia loaded OK\n");
    return 0;
}

/* ------------------------------------------------------------------ */
/*  Decoder state                                                     */
/* ------------------------------------------------------------------ */
typedef struct {
    void* device;
    void* decoder;
    void* surfaces[MAX_SURFACES];
    int   surf_refcount[MAX_SURFACES];
    int   num_surfaces;
    int   alloc_surfaces;
    int   max_refs;
    int   width;
    int   height;
    int   frames_decoded;
    int   frames_displayed;
    int   frame_counter;      /* monotonic counter written to pCurrPic[5] per gal */
    /* Classic mode displayable window buffers (8-slot FIFO). */
    screen_context_t scr_ctx;
    screen_window_t  post_win;
    screen_buffer_t  post_bufs[MAX_POST_BUFFERS];
    int    post_buf_idx;
    /* Separate YV12 non-displayable window for NVDEC sibling targets. */
    screen_window_t  decode_win;
    screen_buffer_t  decode_bufs[MAX_SURFACES];
    void*  decode_siblings[MAX_SURFACES];  /* YV12 siblings (decode targets) */
    int    scr_ready;
} DecoderState;

static DecoderState g_dec = {0};

/* ------------------------------------------------------------------ */
/*  Screen display setup (display 33)                                 */
/* ------------------------------------------------------------------ */
static int setup_screen(int width, int height) {
    int rc;
    /* Block daemon signals (SIGUSR1=resume, SIGUSR2=pause) for the duration
     * of this function. QNX 6.6 has no SA_RESTART, so without this a signal
     * arriving mid-screen-call (e.g. resume sent right after prepare while
     * we're still creating window buffers) returns EINTR and we fail with
     * scr_ready=0 — disp 33 never comes up. The signal stays pending and
     * fires immediately after we unblock at the end of setup. */
    sigset_t sig_mask, old_sig_mask;
    sigemptyset(&sig_mask);
    sigaddset(&sig_mask, SIGUSR1);
    sigaddset(&sig_mask, SIGUSR2);
    sigprocmask(SIG_BLOCK, &sig_mask, &old_sig_mask);
    rc = screen_create_context(&g_dec.scr_ctx, 0 /* APPLICATION_CONTEXT */);
    if (rc) {
        LOG("screen_create_context failed\n");
        sigprocmask(SIG_SETMASK, &old_sig_mask, NULL);
        return -1;
    }

    /* --- Post window: replicate DINT setup exactly (same as gal's video window) ---
     * v23.4 根治跨线程 screen_context_t 并发重入竞态：
     * QNX libscreen 的 screen_context_t 命令环形队列并非线程安全。当 g_v23_mode==1 时，
     * 30fps OpenGL ES 2.0 线程若绑定在 g_dec.scr_ctx 创建的 post_win 上调用 eglSwapBuffers，
     * 会与解码线程的 screen_blit(g_dec.scr_ctx, ...) + cl_flush_blits_idle() 无锁并发写同一上下文
     * （实车黑匣子 7 分钟捕获 5,911 次碰撞），引发偶发 0.1s 扫描线白横条纹或 UV 色块。
     * 因此在 v23_mode 下不在 g_dec.scr_ctx 上创建 post_win，改由 GL 线程自建独立 own_ctx + 4 缓冲 own_win。 */
#ifdef USE_DASH
    if (!g_v23_mode)
#endif
    {
        typedef int (*fn_cwt)(screen_window_t*, screen_context_t, int);
        fn_cwt cwt = (fn_cwt)dlsym(RTLD_DEFAULT, "screen_create_window_type");
        if (cwt) rc = cwt(&g_dec.post_win, g_dec.scr_ctx, 0);
        else     rc = screen_create_window(&g_dec.post_win, g_dec.scr_ctx);
        if (rc) {
            LOG("create post_win failed rc=%d\n", rc);
            sigprocmask(SIG_SETMASK, &old_sig_mask, NULL);
            return -1;
        }
    }
    /* OPTION B-PRIME v1: decode_win = YV12 non-displayable window for decode
     * sibling targets. Decoder writes via sibling path so TVMR +8 flag is set.
     * Then mixer reads from decode_siblings → writes to post_win's RGBA
     * siblings → screen_post to cluster. */
    {
        typedef int (*fn_cwt)(screen_window_t*, screen_context_t, int);
        fn_cwt cwt = (fn_cwt)dlsym(RTLD_DEFAULT, "screen_create_window_type");
        if (cwt) rc = cwt(&g_dec.decode_win, g_dec.scr_ctx, 0);
        else     rc = screen_create_window(&g_dec.decode_win, g_dec.scr_ctx);
        if (rc) {
            LOG("create decode_win failed rc=%d\n", rc);
            sigprocmask(SIG_SETMASK, &old_sig_mask, NULL);
            return -1;
        }
    }
    /* v23.7 对齐原厂 gal (0x107ea4)：SCREEN_FORMAT_YV12 (13) 由 libqnx-nvutil.so.1 内部自动追加 UV 行，
     * BUFFER_SIZE 传 {width, align16(height)} 即可（此前误传 height*1.5 导致驱动二次乘 1.5 分配 2208 行浪费显存）；
     * 同时将硬解表面池扩至 12 槽（4 参考帧 + 2 锁定槽 + 6 空闲周转槽，显存不足时自动降级 8 槽）。 */
    int dec_h_aligned = (height + 15) & ~15;
    int dec_buffer_size[2] = { width, dec_h_aligned };
    int dec_visible_size[2] = { width, height };  /* visible Y-plane dims */
    int dec_fmt = 13;          /* YV12 */
    int dec_usage = 0x480;     /* gal0's exact usage */
    screen_set_window_property_iv(g_dec.decode_win, 0x28, dec_visible_size); /* SIZE = visible */
    screen_set_window_property_iv(g_dec.decode_win, 0x05, dec_buffer_size);  /* BUFFER_SIZE = Y-plane aligned dims */
    screen_set_window_property_iv(g_dec.decode_win, 0x0e, &dec_fmt);
    screen_set_window_property_iv(g_dec.decode_win, 0x30, &dec_usage);
    int alloc_surfs = MAX_SURFACES;
    do {
        rc = screen_create_window_buffers(g_dec.decode_win, alloc_surfs);
    } while (rc < 0 && errno == EINTR);
    if (rc != 0 && alloc_surfs > 8) {
        alloc_surfs = 8;
        do {
            rc = screen_create_window_buffers(g_dec.decode_win, alloc_surfs);
        } while (rc < 0 && errno == EINTR);
    }
    if (rc) {
        LOG("create decode_win buffers failed rc=%d errno=%d\n", rc, errno);
        sigprocmask(SIG_SETMASK, &old_sig_mask, NULL);
        return -1;
    }
    g_dec.alloc_surfaces = alloc_surfs;
    screen_get_window_property_pv(g_dec.decode_win, SCREEN_PROPERTY_RENDER_BUFFERS,
                                  (void**)g_dec.decode_bufs);
    LOG("  decode_win YV12: %dx%d (bh=%d surfs=%d) bufs[0]=%p\n",
        width, height, dec_h_aligned, alloc_surfs, g_dec.decode_bufs[0]);
    if (nv.SiblingCreate && g_dec.device) {
        for (int i = 0; i < alloc_surfs; i++) {
            int sr = nv.SiblingCreate(g_dec.device, g_dec.decode_bufs[i], &g_dec.decode_siblings[i]);
            if (sr != 0) { LOG("  decode_sibling[%d] FAILED rc=%d\n", i, sr); g_dec.decode_siblings[i] = NULL; }
        }
        LOG("  decode_siblings[0..%d]=%p..%p\n", alloc_surfs - 1,
            g_dec.decode_siblings[0], g_dec.decode_siblings[alloc_surfs - 1]);
    }

    /* post_win = RGBX8888 displayable. RGBA siblings will be mixer outputs. */
    if (g_h264_args.yres > 0 && height > g_h264_args.yres + 16) {
        read_crop_conf();
        if (g_crop_top < 0) g_crop_top = 0;
        if (g_crop_top > height - g_h264_args.yres) g_crop_top = height - g_h264_args.yres;
        g_crop_base = g_crop_top;
        {
            int max_crop = height - g_h264_args.yres;
            int init_want = g_crop_base + g_car_up;
            if (init_want > g_crop_base + 150) init_want = g_crop_base + 150;
            g_crop_top = g_crop_target = (init_want > max_crop) ? max_crop : init_want;
            g_extra_up = g_extra_target = (init_want > max_crop) ? (init_want - max_crop) : 0;
            if (g_extra_up > 60) g_extra_up = g_extra_target = 60;
#ifdef USE_DASH
            g_v23_extra_up = g_extra_up;
#endif
        }
        LOG("car_up %d, acc_up %d (room for %d rows above croptop, init extra_up=%d)\n",
            g_car_up, g_acc_up, height - g_h264_args.yres - g_crop_base, g_extra_up);
        LOG("tall stream %dx%d: post window %dx%d, showing rows %d..%d\n", width, height,
            width, g_h264_args.yres, g_crop_top, g_crop_top + g_h264_args.yres - 1);
        height = g_h264_args.yres;
        /* v19.5: wider than the cluster -> the post window stays cluster-wide; we show a window of the canvas */
        if (g_h264_args.xres > 0 && width > g_h264_args.xres + 16) {
            g_x0 = (width - g_h264_args.xres) / 2;
            /* panning +-213 px (AMap) needs that much canvas beside the shown window, at this view scale */
            g_pan_mode = g_x0 >= 213 + (959 * (100 - g_view) + g_view - 1) / g_view;
            LOG("wide stream: x0=%d view=%d%% pan %s\n", g_x0, g_view, g_pan_mode ? "on" : "off (not enough margin)");
            int pfd = open("/tmp/cl_pan_mode", O_WRONLY | O_CREAT | O_TRUNC, 0666);   /* clusterd: no area switching */
            if (pfd >= 0) { write(pfd, g_pan_mode ? "1\n" : "0\n", 2); close(pfd); }
            width = g_h264_args.xres;
        }
    }
    g_post_w = width; g_post_h = height;
#ifdef USE_DASH
    if (g_v23_mode) {
        LOG("  post_win: skipped on g_dec.scr_ctx in v23_mode (GL thread creates isolated own_ctx + 4-buf own_win %dx%d)\n",
            width, height);
    } else
#endif
    {
        int win_size[2] = { width, height };
        int pfmt = SCREEN_FORMAT_RGBX8888;
        /* post_win 接收 VIC screen_blit 写入同时作为仪表盘显示窗口，保留 OPENGL_ES2 以支持 id_string="33" 绑定 */
        int pusage = (SCREEN_USAGE_NATIVE | SCREEN_USAGE_WRITE | SCREEN_USAGE_OPENGL_ES2);
        int vis = (g_render_stage == STAGE_PREPARE) ? 0 : 1;
        int transp = SCREEN_TRANSPARENCY_NONE;
        int bg_col = (int)0xff000000u;
        screen_set_window_property_iv(g_dec.post_win, 0x28, win_size);   /* SIZE */
        screen_set_window_property_iv(g_dec.post_win, 0x05, win_size);   /* BUFFER_SIZE = same as SIZE for RGBA */
        screen_set_window_property_iv(g_dec.post_win, 0x0e, &pfmt);      /* FORMAT=RGBX8888 */
        screen_set_window_property_iv(g_dec.post_win, 0x30, &pusage);    /* USAGE=OPENGL_ES2 */
        /* 显式锁定窗口 58 为完全不透明（NONE）且窗口背景底色为纯黑 #000000（覆盖 /sbin/screen 默认 #cfcfcf 浅灰白底色） */
        screen_set_window_property_iv(g_dec.post_win, SCREEN_PROPERTY_TRANSPARENCY, &transp);
#ifdef SCREEN_PROPERTY_COLOR
        screen_set_window_property_iv(g_dec.post_win, SCREEN_PROPERTY_COLOR, &bg_col);
#else
        screen_set_window_property_iv(g_dec.post_win, 93, &bg_col);
#endif
        int id_rc = screen_set_window_property_cv(g_dec.post_win,
                                                   SCREEN_PROPERTY_ID_STRING, (int)strlen(cl_disp_id()), cl_disp_id());
        int vis_rc = screen_set_window_property_iv(g_dec.post_win,
                                                    SCREEN_PROPERTY_VISIBLE, &vis);
        screen_flush_context(g_dec.scr_ctx, 0);
        do {
            rc = screen_create_window_buffers(g_dec.post_win, MAX_POST_BUFFERS);
        } while (rc < 0 && errno == EINTR);
        if (rc) {
            LOG("create post_win buffers failed rc=%d errno=%d\n", rc, errno);
            sigprocmask(SIG_SETMASK, &old_sig_mask, NULL);
            return -1;
        }
        screen_get_window_property_pv(g_dec.post_win, SCREEN_PROPERTY_RENDER_BUFFERS,
                                      (void**)g_dec.post_bufs);
#ifdef USE_DASH
        dash_setup(width, height);
#endif
        char idbuf[16] = {0};
        int got_vis = 0;
        screen_get_window_property_cv(g_dec.post_win, SCREEN_PROPERTY_ID_STRING,
                                       sizeof(idbuf), idbuf);
        screen_get_window_property_iv(g_dec.post_win, SCREEN_PROPERTY_VISIBLE, &got_vis);
        LOG("  post_win: %dx%d fmt=%d usage=0x%x set_id_rc=%d set_vis_rc=%d "
            "got_id=\"%s\" got_visible=%d (n=%d bufs=[%p,%p])\n",
            width, height, pfmt, pusage,
            id_rc, vis_rc, idbuf, got_vis, MAX_POST_BUFFERS,
            g_dec.post_bufs[0], g_dec.post_bufs[1]);
    }


#ifdef USE_DASH
    if (g_v23_mode) {
        /* Main-thread screen setup finished; now create offscreen pixmaps and spawn 30fps EGL thread. */
        if (v23_map_setup(width, height) != 0) {
            LOG("v23_map_setup failed\n");
            sigprocmask(SIG_SETMASK, &old_sig_mask, NULL);
            return -1;
        }
    } else {
        v23_probe_init_classic();
        screen_flush_context(g_dec.scr_ctx, SCREEN_WAIT_IDLE);
    }
#endif
    g_dec.scr_ready = 1;
    LOG("screen setup complete (Option B: direct YV12 post to displayable 33)\n");
    /* v19.3: tell clusterd the window exists; it sets the cluster display list only after this (a list set
     * before the window existed left the stock map showing).
     * v23: /tmp/cl_render_ready is written by v23_run_gl_loop() only AFTER EGL+GLES2+first swap succeed. */
#ifdef USE_DASH
    if (!g_v23_mode)
#endif
    {
        int rfd = open("/tmp/cl_render_ready", O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (rfd >= 0) { char rb[16]; int rl = snprintf(rb, sizeof rb, "%d\n", (int)getpid()); write(rfd, rb, rl); close(rfd); }
        LOG("window ready (cl_render_ready written)\n");
        g_rdbg = 0;
    }

    sigprocmask(SIG_SETMASK, &old_sig_mask, NULL);
    return 0;
}

/* ------------------------------------------------------------------ */
/*  Parser callbacks                                                  */
/* ------------------------------------------------------------------ */

/* BeginSequence: SPS parsed → create decoder + mixer + surfaces
 * v23.7 根治大面积红块/绿块/宏块花屏（对齐原厂 gal 0x107db0 与 libairplay.so 0xbac1e..0xbacee）：
 *   _NVDSequenceInfo 中 si[4] (+0x10) 才是 nDecodeBuffers（iPhone 高德流为 5），si[5] (+0x14) 是 bProgSeq (=1)。
 *   旧版误读 si[5] 导致 NvMediaVideoDecoderCreateEx(maxReferences=1)，当 iPhone High Profile 使用多参考帧
 *   (ref_idx_l0 >= 1，实车稳态持有 4 个参考帧) 时硬件参考槽/colMV 表越界损坏单帧，下一帧切回 ref_idx=0 自愈。 */
static int cb_begin_sequence(void* user, int* si) {
    (void)user;
    if (!si) return 0;
    int w = si[10] > 0 ? si[10] : si[8];
    int h = si[0xb] > 0 ? si[0xb] : si[9];
    int n_dec = si[4];
    int prog_seq = si[5];
    int bs_size = si[0x16];
    if (bs_size < 0x100000) bs_size = 0x100000;

    int base_n = (n_dec > 3) ? n_dec : 3;
    int max_refs = base_n - 1;
    if (max_refs < 8) max_refs = 8;
    if (max_refs > 16) max_refs = 16;
    int in_bufs = (base_n < 8) ? base_n : 8;

    /* Setup screen display FIRST — siblings must exist before we use them
     * as decoder targets (gal0 sibling-as-target pattern). */
    if (!g_dec.scr_ready) {
        g_dec.width = w;
        g_dec.height = h;
        if (setup_screen(w, h) != 0) {
            if (!g_term_req) g_h264_exit_code = 1;
            rdbg_err("BeginSequence: setup_screen(%dx%d) failed -> exiting with rc=%d\n", w, h, g_h264_exit_code);
            g_term_req = 1;
#ifdef USE_DASH
            g_v23_stop = 1;
#endif
            return 0;
        }
    }

    int avail_surfs = (g_dec.alloc_surfaces > 0) ? g_dec.alloc_surfaces : MAX_SURFACES;
    if (g_dec.num_surfaces == 0) {
        g_dec.num_surfaces = avail_surfs;
        for (int i = 0; i < avail_surfs; i++) {
            g_dec.surfaces[i] = g_dec.decode_siblings[i];
            g_dec.surf_refcount[i] = 0;
            LOG("  surface[%d]=%p (YV12 decode sibling)\n", i, g_dec.surfaces[i]);
        }
    }

    int nbuf = n_dec + 5;
    if (nbuf < 10) nbuf = 10;
    if (nbuf > g_dec.num_surfaces) nbuf = g_dec.num_surfaces;

    LOG("BeginSequence: %dx%d n_dec=%d prog=%d max_refs=%d in_bufs=%d nbuf=%d bs_size=0x%x\n",
        w, h, n_dec, prog_seq, max_refs, in_bufs, nbuf, bs_size);

    /* 若运行期流中途变更分辨率（scr_ready && decoder 均已就绪）：不可复用旧维度 decode_bufs/g_v23_map（会导致 stride 错位花屏），
     * 触发优雅退出（返回码 0，绝不触发 clusterd 30s Layer-2 熔断回退）交由 clusterd 无缝重启重建全部表面。 */
    if (g_dec.scr_ready && g_dec.decoder && (w != g_dec.width || h != g_dec.height)) {
        rdbg_err("BeginSequence: mid-stream resolution changed %dx%d -> %dx%d, requesting clean restart\n",
                 g_dec.width, g_dec.height, w, h);
        g_term_req = 1;
#ifdef USE_DASH
        g_v23_stop = 1;
#endif
        return 0;
    }
    /* 若仅所需参考帧上限增大，安全销毁旧硬解实例重建 */
    if (g_dec.decoder && max_refs > g_dec.max_refs) {
        LOG("  recreating decoder (%dx%d refs=%d -> %dx%d refs=%d)\n",
            g_dec.width, g_dec.height, g_dec.max_refs, w, h, max_refs);
        if (nv.DecoderDestroy) nv.DecoderDestroy(g_dec.decoder);
        g_dec.decoder = NULL;
    }
    g_dec.width = w;
    g_dec.height = h;

    /* Create decoder with proper maxReferences (>= 8) and bProgSeq attribute */
    if (!g_dec.decoder && nv.DecoderCreate) {
        g_dec.decoder = nv.DecoderCreate(0, (uint32_t)w, (uint32_t)h,
                                          (uint32_t)max_refs, (uint32_t)bs_size, (uint32_t)in_bufs, 0);
        g_dec.max_refs = max_refs;
        LOG("  decoder=%p (max_refs=%d in_bufs=%d)\n", g_dec.decoder, max_refs, in_bufs);
        if (g_dec.decoder && nv.DecoderSetAttr) {
            int prog_val = prog_seq;
            nv.DecoderSetAttr(g_dec.decoder, 1, &prog_val);
        }
    }

    return nbuf;
}

/* Port of gal::nvSetParamsH264 (gal.c FUN_00115eb0 @ 167431).
 * Translates NvParser's picture-descriptor struct (pd) into the NvMedia
 * H.264 pic_info layout that NvMediaVideoDecoderRender expects.
 * Without this translation TVMRVideoDecoderRender rejects the input. */
static void cl_translate_h264_pd(const void* parser_pd, void* nv_pic_info_out) {
    const uint8_t* pd = (const uint8_t*)parser_pd;
    uint8_t* pi = (uint8_t*)nv_pic_info_out;

    memset(pi, 0, 0x2e0);

    *(uint32_t*)(pi +  0) = *(const uint32_t*)(pd + 200);
    *(uint32_t*)(pi +  4) = *(const uint32_t*)(pd + 0xcc);
    *(uint32_t*)(pi +  8) = *(const uint32_t*)(pd + 0x24);

    *(uint16_t*)(pi + 12) = *(const uint16_t*)(pd + 0x2c);
    *(uint16_t*)(pi + 14) = *(const uint16_t*)(pd + 0xc4);

    pi[0x10] = *(const uint8_t*)(pd + 0x0c);
    pi[0x11] = *(const uint8_t*)(pd + 0x10);
    pi[0x12] = *(const uint8_t*)(pd + 0x90);
    pi[0x13] = *(const uint8_t*)(pd + 0xbe);
    pi[0x14] = *(const uint8_t*)(pd + 0xbf);
    pi[0x15] = *(const uint8_t*)(pd + 0xac);
    pi[0x16] = *(const uint8_t*)(pd + 0xb0);
    pi[0x17] = *(const uint8_t*)(pd + 0x88);
    pi[0x18] = *(const uint8_t*)(pd + 0xbd);
    pi[0x19] = *(const uint8_t*)(pd + 0xc2);
    pi[0x1a] = *(const uint8_t*)(pd + 0xc3);
    pi[0x1b] = *(const uint8_t*)(pd + 0xb4);
    pi[0x1c] = *(const uint8_t*)(pd + 0xa4);
    pi[0x1d] = *(const uint8_t*)(pd + 0xa8);
    pi[0x1e] = *(const uint8_t*)(pd + 0x78);
    pi[0x1f] = *(const uint8_t*)(pd + 0x7c);
    pi[0x20] = *(const uint8_t*)(pd + 0x80);
    pi[0x21] = *(const uint8_t*)(pd + 0x84);
    pi[0x22] = *(const uint8_t*)(pd + 0x8c);
    pi[0x23] = *(const uint8_t*)(pd + 0xc0);
    pi[0x24] = *(const uint8_t*)(pd + 0xc1);
    pi[0x25] = *(const uint8_t*)(pd + 0xbc);
    pi[0x26] = *(const uint8_t*)(pd + 0xb8);
    pi[0x27] = *(const uint8_t*)(pd + 0xd2);
    pi[0x28] = *(const uint8_t*)(pd + 0xd3);

    *(uint32_t*)(pi + 0x2c) = *(const uint32_t*)(pd + 0xd8);
    *(uint32_t*)(pi + 0x30) = *(const uint32_t*)(pd + 0xdc);

    pi[0x34] = *(const uint8_t*)(pd + 0xd0);
    pi[0x35] = *(const uint8_t*)(pd + 0xd1);

    memcpy(pi + 0x36, pd + 0x6a8, 0x60);
    memcpy(pi + 0x96, pd + 0x708, 0x80);

    *(uint32_t*)(pi + 0x2d8) = *(const uint32_t*)(pd + 0x44);
    *(uint32_t*)(pi + 0x2dc) = *(const uint32_t*)(pd + 0x48);

    /* Reference picture loop: 16 entries × 7 words. */
    uint8_t* rpi = pi;
    const uint8_t* rpd = pd;
    for (int i = 0; i < 16; i++) {
        int32_t  ref_obj = *(const int32_t*)(rpd + 0xe8);
        uint32_t flags   = *(const uint32_t*)(rpd + 0xfc);

        *(uint16_t*)(rpi + 0x4c*4) = (uint16_t)*(const uint32_t*)(rpd + 0xec);
        *(uint32_t*)(rpi + 0x47*4) = *(const uint32_t*)(rpd + 0xf0);
        *(uint32_t*)(rpi + 0x4a*4) = *(const uint32_t*)(rpd + 0x100);
        *(uint32_t*)(rpi + 0x48*4) = flags & 1u;
        *(uint32_t*)(rpi + 0x49*4) = (flags << 30) >> 31;
        *(uint32_t*)(rpi + 0x4b*4) = *(const uint32_t*)(rpd + 0x104);

        int32_t ref_handle = 0;
        if (ref_obj != 0) ref_handle = *(const int32_t*)((uintptr_t)(uint32_t)ref_obj + 8u);
        *(uint32_t*)(rpi + 0x46*4) = (uint32_t)ref_handle;

        rpi += 7 * 4;
        rpd += 0x20;
    }
}

/* 按硬解目标表面记录最近一次 NvMediaVideoDecoderRender / SurfaceWait 状态，拦截异常解码表面流入 2D Blit */
static uint8_t g_surf_decode_bad[MAX_SURFACES];

/* DecodePicture: parser prepared picture_info, decode the frame.
 * v23.6 根治高德白天高码率多帧突发时的描述符覆写与异步码流竞态（经典模式与 v23 模式共用）：
 *   1. 将 bs_desc 与 nv_pi[1024] 按目标表面槽位 [MAX_SURFACES] 独立隔离，彻底杜绝单次 ParserParse 含多帧突发时
 *      后一帧覆写前一帧尚未被 TVMR 异步工作线程消费完的描述符；
 *   2. DecoderRender 提交后立即对 target_surface 执行 SurfaceWait 同步等待硬解完成（~1.5~2.5ms，仅占 20fps 解码线程预算 <5%，
 *      30fps GLES2 UI 运行在独立线程零阻塞），确保 ParserParse 返回并 free(chunk) 前硬解 DMA 已 100% 读完码流并落盘 YV12。 */
static int cb_decode_picture(void* user, void* pic_info) {
    (void)user;
    if (!pic_info || !g_dec.decoder || !nv.DecoderRender) return 1;

    /* pic_info+0x08 = pCurrPic, pCurrPic+0x08 = target surface */
    int* pi = (int*)pic_info;
    int* curr_pic = (int*)(uintptr_t)(uint32_t)pi[2];
    if (!curr_pic) return 1;
    void* target_surface = (void*)(uintptr_t)(uint32_t)curr_pic[2];
    if (!target_surface) return 1;

    int slot = -1;
    for (int i = 0; i < MAX_SURFACES; i++) {
        if (g_dec.decode_siblings[i] == target_surface) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        rdbg_err("DecodePicture ERROR: unmatched target_surface=%p -> dropping frame\n", target_surface);
        return 1;
    }

    /* gal writes a frame counter to pCurrPic[5] before DecoderRender
     * (see gal.c:169320-169321). TVMR may dereference through pCurrPic. */
    g_dec.frame_counter++;
    curr_pic[5] = g_dec.frame_counter;

    static struct { void* pBitstreamData; uint32_t nBitstreamDataLen; uint32_t pad[6]; }
        bs_desc_slots[MAX_SURFACES] __attribute__((aligned(8)));
    bs_desc_slots[slot].pBitstreamData    = (void*)(uintptr_t)pi[14];
    bs_desc_slots[slot].nBitstreamDataLen = (uint32_t)pi[13];

    /* Translate parser output to NvMedia pic_info (per gal::nvSetParamsH264) */
    static uint8_t nv_pi_slots[MAX_SURFACES][1024] __attribute__((aligned(8)));
    cl_translate_h264_pd(pic_info, nv_pi_slots[slot]);

    int rc = nv.DecoderRender(g_dec.decoder, target_surface, nv_pi_slots[slot], 1, &bs_desc_slots[slot]);
    int wrc = (rc == 0 && nv.SurfaceWait) ? nv.SurfaceWait(target_surface, 0) : 0;
    g_surf_decode_bad[slot] = (rc != 0 || wrc != 0) ? 1u : 0u;

    g_dec.frames_decoded++;
    if (rc != 0 || wrc != 0) {
        rdbg_err("DecodePicture ERROR: rc=%d wait_rc=%d slot=%d surface=%p frame=%d bs_len=%u\n",
                 rc, wrc, slot, target_surface, g_dec.frames_decoded, bs_desc_slots[slot].nBitstreamDataLen);
    } else if (g_dec.frames_decoded <= 5 || (g_dec.frames_decoded % 100) == 0) {
        LOG("DecodePicture: rc=%d wait_rc=%d slot=%d surface=%p frame=%d bs_len=%u\n",
            rc, wrc, slot, target_surface, g_dec.frames_decoded, bs_desc_slots[slot].nBitstreamDataLen);
    }
    return 1;
}

/* Apply pause/resume signals from daemon (SIGUSR1/SIGUSR2).
 * Called from both cb_display_picture and the main decode loop's idle path. */
#ifdef USE_DASH
/* v16 info box glue: pixmap holding the panel, blitted (source-over) onto each frame for the cluster window. */
/* v19: one pixmap per box (0 left, 1 right) + v20.1 right-box navigation card */
static screen_pixmap_t g_dash_pix[2];
static screen_buffer_t g_dash_buf[2];
static unsigned char  *g_dash_ptr[2];
static int             g_dash_stride[2], g_dash_x[2], g_dash_y[2], g_dash_bw[2], g_dash_bh[2];
static screen_pixmap_t g_nav_pix;
static screen_buffer_t g_nav_buf;
static unsigned char  *g_nav_ptr;
static int             g_nav_stride, g_nav_logged;
/* 经典 h264 模式超距上移（car_up > 90）底部平滑渐变遮罩 pixmap（16x96 RGBA8888，零额外符号依赖） */
static screen_pixmap_t g_fade_pix;
static screen_buffer_t g_fade_buf;
static int             g_last_clean_didx = -1, g_have_clean_didx = 0;
static int             g_last_blit_attribs[19];
static int             g_last_extra_up = 0;
static int             g_dash_noblend, g_dash_logged;
static uint64_t        g_dash_poll_ms;

static int dash_read_conf_file(const char *const *paths) {
    for (unsigned i = 0; i < 2; i++) {
        FILE *f = fopen(paths[i], "r"); if (!f) continue;
        char l[CL_CONF_LINE_MAX];
        while (cl_conf_fgets_line(f, l, sizeof l, NULL)) {
            if (!nav_read_conf_line(l)) dash_read_conf_line(l);
        }
        fclose(f);
        return 1;
    }
    return 0;
}

static void nav_setup(int win_w, int win_h) {
    /* 即使 nav_box=0 也保留 406 KB 叠加层句柄，确保首次启动自动生成的无线控制台口令提示卡可随时弹出
     * （平时 nav_box=0 且无 /tmp/touareg_setup_pin 时 g_nav_active=0，零绘制与合成开销） */
    if (!g_nav_conf.enabled) { LOG("navbox: off (setup-pin overlay standby)\n"); }
    int side = g_nav_conf.side ? 1 : 0;
    int sym_w = g_dash_bw[0] >= 260 ? g_dash_bw[0] : (g_box[0].conf.right > g_box[0].conf.x ? (g_box[0].conf.right - g_box[0].conf.x) : 295);
    int bx = g_dash_bw[side] > 0 ? g_dash_x[side] : g_box[side].conf.x;
    int by = g_dash_bh[side] > 0 ? g_dash_y[side] : g_box[side].conf.y;
    int br = g_dash_bw[side] > 0 ? (g_dash_x[side] + g_dash_bw[side]) : g_box[side].conf.right;
    int x = g_nav_conf.x >= 0 ? g_nav_conf.x : bx;
    int y = g_nav_conf.y >= 0 ? g_nav_conf.y : by;
    int right = g_nav_conf.right > 0 ? g_nav_conf.right : br;
    /* Keep right navigation card mirror-symmetrical in width with the left card (default 295px, x=1620..1915) */
    if (side == 1 && g_nav_conf.x < 0 && right >= 1880) {
        x = right - sym_w;
    }
    int w = right > x ? (right - x) : sym_w;
    if (w < 260) w = 260;
    if (w > NAV_MAX_W) w = NAV_MAX_W;
    int h = 308;
    if (g_dash_bh[0] >= 280 && g_dash_bh[0] <= 320) h = g_dash_bh[0];
    else if (g_dash_bh[side] >= 280 && g_dash_bh[side] <= 320) h = g_dash_bh[side];
    if (h < 280) h = 280;
    if (h > NAV_MAX_H) h = NAV_MAX_H;
    if (x < 0) x = 0;
    if (x + w > win_w) x = win_w - w;
    if (y < 0) y = 0;
    if (y + h > win_h) y = win_h - h;
    g_nav_x = x; g_nav_y = y; g_nav_w = w; g_nav_h = h;
    g_nav_alpha = g_nav_conf.alpha >= 0 ? g_nav_conf.alpha : g_box[side].conf.alpha;
    nav_fonts_init_once();

    if (screen_create_pixmap(&g_nav_pix, g_dec.scr_ctx)) {
        LOG("navbox: pixmap create failed errno=%d\n", errno);
        g_nav_pix = NULL; return;
    }
    int fmt = SCREEN_FORMAT_RGBA8888, usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE, size[2] = { w, h };
    screen_set_pixmap_property_iv(g_nav_pix, SCREEN_PROPERTY_FORMAT, &fmt);
    screen_set_pixmap_property_iv(g_nav_pix, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_pixmap_property_iv(g_nav_pix, SCREEN_PROPERTY_BUFFER_SIZE, size);
    int rc;
    do { rc = screen_create_pixmap_buffer(g_nav_pix); } while (rc < 0 && errno == EINTR);
    if (rc) {
        LOG("navbox: pixmap buffer failed errno=%d\n", errno);
        screen_destroy_pixmap(g_nav_pix); g_nav_pix = NULL; return;
    }
    screen_get_pixmap_property_pv(g_nav_pix, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)&g_nav_buf);
    void *ptr = NULL;
    screen_get_buffer_property_pv(g_nav_buf, SCREEN_PROPERTY_POINTER, &ptr);
    screen_get_buffer_property_iv(g_nav_buf, SCREEN_PROPERTY_STRIDE, &g_nav_stride);
    g_nav_ptr = (unsigned char *)ptr;
    if (!g_nav_ptr || g_nav_stride < w * 4) {
        LOG("navbox: no CPU access (ptr=%p stride=%d), disabled\n", ptr, g_nav_stride);
        screen_destroy_pixmap(g_nav_pix); g_nav_pix = NULL; return;
    }
    LOG("navbox: side=%s %dx%d at %d,%d alpha=%d tz=%+d stride=%d fonts=cjk:%d,lat:%d\n",
        side ? "right" : "left", w, h, x, y, g_nav_alpha, g_nav_conf.tz_offset, g_nav_stride, g_nav_font[0].loaded, g_nav_font[1].loaded);
}

static void dash_setup_box(int b, int win_w, int win_h) {
    dash_use(b);
    if (!g_dash_conf.enabled || g_nrows <= 0) { LOG("dash: box %d off\n", b); return; }   /* laid out by dash_layout_all */
    int x = g_dash_conf.x, y = g_dash_conf.y < 0 ? (win_h - g_dash_h) / 2 : g_dash_conf.y;
    if (x < 0) x = 0;
    if (x + g_dash_w > win_w) x = win_w - g_dash_w;
    if (y < 0) y = 0;
    if (y + g_dash_h > win_h) y = win_h - g_dash_h;
    g_dash_x[b] = x; g_dash_y[b] = y; g_dash_bw[b] = g_dash_w; g_dash_bh[b] = g_dash_h;
    if (screen_create_pixmap(&g_dash_pix[b], g_dec.scr_ctx)) { LOG("dash: pixmap create failed errno=%d\n", errno); g_dash_pix[b] = NULL; return; }
    int fmt = SCREEN_FORMAT_RGBA8888, usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE, size[2] = { g_dash_w, g_dash_h };
    screen_set_pixmap_property_iv(g_dash_pix[b], SCREEN_PROPERTY_FORMAT, &fmt);
    screen_set_pixmap_property_iv(g_dash_pix[b], SCREEN_PROPERTY_USAGE, &usage);
    screen_set_pixmap_property_iv(g_dash_pix[b], SCREEN_PROPERTY_BUFFER_SIZE, size);
    int rc;
    do { rc = screen_create_pixmap_buffer(g_dash_pix[b]); } while (rc < 0 && errno == EINTR);
    if (rc) { LOG("dash: pixmap buffer failed errno=%d\n", errno); screen_destroy_pixmap(g_dash_pix[b]); g_dash_pix[b] = NULL; return; }
    screen_get_pixmap_property_pv(g_dash_pix[b], SCREEN_PROPERTY_RENDER_BUFFERS, (void **)&g_dash_buf[b]);
    void *ptr = NULL;
    screen_get_buffer_property_pv(g_dash_buf[b], SCREEN_PROPERTY_POINTER, &ptr);
    screen_get_buffer_property_iv(g_dash_buf[b], SCREEN_PROPERTY_STRIDE, &g_dash_stride[b]);
    g_dash_ptr[b] = (unsigned char *)ptr;
    if (!g_dash_ptr[b] || g_dash_stride[b] < g_dash_w * 4) {
        LOG("dash: no CPU access (ptr=%p stride=%d), box %d disabled\n", ptr, g_dash_stride[b], b);
        screen_destroy_pixmap(g_dash_pix[b]); g_dash_pix[b] = NULL; return;
    }
    LOG("dash: box %d %d rows %dx%d at %d,%d alpha=%d stride=%d\n", b, g_nrows, g_dash_w, g_dash_h, x, y,
        g_dash_conf.alpha, g_dash_stride[b]);
}

static void dash_setup(int win_w, int win_h) {
    /* v16 kept the info_* keys in cl.conf; v17 reads them there first, then dash.conf (items/order/position);
     * v19: keys with an "r_" prefix configure the right box; v20.1: nav_* keys configure right-box navigation card */
    static const char *cl[] = { "/tmp/cl.conf", "/mnt/app/eso/bin/apps/cluster/cl.conf" };
    static const char *dc[] = { "/tmp/dash.conf", "/mnt/app/eso/bin/apps/cluster/dash.conf" };
    dash_read_conf_file(cl);
    int have = dash_read_conf_file(dc);
    LOG("dash: %s\n", have ? "dash.conf" : "defaults");
    dash_layout_all();
    dash_setup_box(0, win_w, win_h);
    dash_setup_box(1, win_w, win_h);
    dash_use(0);
    nav_setup(win_w, win_h);

    /* 初始化经典 h264 模式超距上移底部柔和过渡遮罩（16x96：前 28 行 alpha 0->255 渐变，后 68 行实底 #080d14） */
    if (!g_fade_pix && screen_create_pixmap(&g_fade_pix, g_dec.scr_ctx) == 0) {
        int fmt = SCREEN_FORMAT_RGBA8888, usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE, sz[2] = { 16, 96 };
        screen_set_pixmap_property_iv(g_fade_pix, SCREEN_PROPERTY_FORMAT, &fmt);
        screen_set_pixmap_property_iv(g_fade_pix, SCREEN_PROPERTY_USAGE, &usage);
        screen_set_pixmap_property_iv(g_fade_pix, SCREEN_PROPERTY_BUFFER_SIZE, sz);
        int rc;
        do { rc = screen_create_pixmap_buffer(g_fade_pix); } while (rc < 0 && errno == EINTR);
        if (rc == 0) {
            screen_get_pixmap_property_pv(g_fade_pix, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)&g_fade_buf);
            void *fp = NULL; int fst = 0;
            screen_get_buffer_property_pv(g_fade_buf, SCREEN_PROPERTY_POINTER, &fp);
            screen_get_buffer_property_iv(g_fade_buf, SCREEN_PROPERTY_STRIDE, &fst);
            if (fp && fst >= 16 * 4) {
                for (int y = 0; y < 96; y++) {
                    int a = (y < 28) ? ((y * 255 + 14) / 28) : 255;
                    /* 小端 0xAARRGGBB -> RGB #080d14，与原车底部仪表暗影框无缝衔接 */
                    uint32_t px = (a == 0) ? 0u : (((uint32_t)a << 24) | (8u << 16) | (13u << 8) | 20u);
                    uint32_t *row = (uint32_t *)((unsigned char *)fp + (size_t)y * (size_t)fst);
                    for (int x = 0; x < 16; x++) row[x] = px;
                }
            } else {
                screen_destroy_pixmap(g_fade_pix);
                g_fade_pix = NULL; g_fade_buf = NULL;
            }
        } else {
            screen_destroy_pixmap(g_fade_pix);
            g_fade_pix = NULL; g_fade_buf = NULL;
        }
    }
}

/* v22.0: poll /tmp/dash.state every 100 ms (or 33 ms while bar damping animation is in flight); copy changed boxes into pixmaps. */
static int dash_tick(void) {
    if (!g_dash_pix[0] && !g_dash_pix[1] && !g_nav_pix) return 0;
    uint64_t now = now_us() / 1000ULL;
    uint64_t min_iv = g_dash_animating ? 33ULL : 100ULL;
    if (now - g_dash_poll_ms < min_iv) return 0;
    g_dash_poll_ms = now;
    int ch = dash_poll(now);
    if (ch && g_dash_have) {
        for (int b = 0; b < 2; b++) {
            if (!g_dash_pix[b]) continue;
            const uint32_t *px = g_dash_pxbuf[b];
            for (int y = 0; y < g_dash_bh[b]; y++)
                memcpy(g_dash_ptr[b] + y * g_dash_stride[b], &px[y * g_dash_bw[b]], g_dash_bw[b] * 4);
        }
    }
    if (ch && g_dash_logged < 3) { g_dash_logged++; LOG("dash: %s %s", g_dash_have ? "show" : "hide", g_dash_line); }

    int nch = g_nav_pix ? nav_poll() : 0;
    if (nch && g_nav_active && g_nav_dirty) {
        for (int y = 0; y < g_nav_h; y++)
            memcpy(g_nav_ptr + y * g_nav_stride, &g_nav_px[y * g_nav_w], g_nav_w * 4);
    }
    if (nch && g_nav_logged < 6) { g_nav_logged++; LOG("navbox: %s\n", g_nav_active ? "show" : "hide"); }
    return ch || nch;
}

static void dash_blit_one(screen_buffer_t dst, screen_buffer_t src, int x, int y, int w, int h) {
    if (!dst || !src) return;
    int a[] = {
        SCREEN_BLIT_SOURCE_X, 0, SCREEN_BLIT_SOURCE_Y, 0,
        SCREEN_BLIT_SOURCE_WIDTH, w, SCREEN_BLIT_SOURCE_HEIGHT, h,
        SCREEN_BLIT_DESTINATION_X, x, SCREEN_BLIT_DESTINATION_Y, y,
        SCREEN_BLIT_DESTINATION_WIDTH, w, SCREEN_BLIT_DESTINATION_HEIGHT, h,
        SCREEN_BLIT_TRANSPARENCY, SCREEN_TRANSPARENCY_SOURCE_OVER,
        SCREEN_BLIT_END
    };
    if (g_dash_noblend) { a[16] = SCREEN_BLIT_END; }
    int rc = screen_blit(g_dec.scr_ctx, dst, src, a);
    if (rc && !g_dash_noblend) {
        g_dash_noblend = 1;
        a[16] = SCREEN_BLIT_END;
        rc = screen_blit(g_dec.scr_ctx, dst, src, a);
        LOG("dash: source-over blit not supported (errno=%d), opaque blit rc=%d\n", errno, rc);
    }
}

static void dash_overlay_bottom_fade(screen_buffer_t dst, int extra_up) {
    if (!dst || !g_fade_buf || extra_up <= 0) return;
    int win_w = g_post_w > 0 ? g_post_w : g_dec.width;
    int win_h = g_post_h > 0 ? g_post_h : g_dec.height;
    if (win_w <= 0 || win_h <= 0) return;
    if (extra_up > 60) extra_up = 60;
    const int fade_h = 28;
    int top_y = win_h - extra_up - fade_h;
    if (top_y < 0) top_y = 0;
    int draw_h = win_h - top_y;
    if (draw_h > 96) draw_h = 96;
    /* 1) 上半 28px 柔和半透明渐变叠在地图底边（消除硬切线） */
    int fh = (draw_h > fade_h) ? fade_h : draw_h;
    if (fh > 0 && !g_dash_noblend) {
        int fa[] = {
            SCREEN_BLIT_SOURCE_X, 0, SCREEN_BLIT_SOURCE_Y, 0,
            SCREEN_BLIT_SOURCE_WIDTH, 16, SCREEN_BLIT_SOURCE_HEIGHT, fh,
            SCREEN_BLIT_DESTINATION_X, 0, SCREEN_BLIT_DESTINATION_Y, top_y,
            SCREEN_BLIT_DESTINATION_WIDTH, win_w, SCREEN_BLIT_DESTINATION_HEIGHT, fh,
            SCREEN_BLIT_TRANSPARENCY, SCREEN_TRANSPARENCY_SOURCE_OVER,
            SCREEN_BLIT_END
        };
        (void)screen_blit(g_dec.scr_ctx, dst, g_fade_buf, fa);
    }
    /* 2) 底部 extra_up 露出带以全不透明 #080d14 实底覆盖（彻底杜绝旧槽残影） */
    int solid_y = win_h - extra_up;
    int sa[] = {
        SCREEN_BLIT_SOURCE_X, 0, SCREEN_BLIT_SOURCE_Y, 32,
        SCREEN_BLIT_SOURCE_WIDTH, 16, SCREEN_BLIT_SOURCE_HEIGHT, 64,
        SCREEN_BLIT_DESTINATION_X, 0, SCREEN_BLIT_DESTINATION_Y, solid_y,
        SCREEN_BLIT_DESTINATION_WIDTH, win_w, SCREEN_BLIT_DESTINATION_HEIGHT, extra_up,
        SCREEN_BLIT_END
    };
    (void)screen_blit(g_dec.scr_ctx, dst, g_fade_buf, sa);
}

static void dash_overlay_buf(screen_buffer_t dst, int extra_up) {
    if (!dst) return;
    if (extra_up > 0) {
        dash_overlay_bottom_fade(dst, extra_up);
    }
    int nav_side = g_nav_conf.side ? 1 : 0;
    for (int b = 0; b < 2; b++) {
        if (b == nav_side && g_nav_active && g_nav_pix) {
            dash_blit_one(dst, g_nav_buf, g_nav_x, g_nav_y, g_nav_w, g_nav_h);
        } else if (g_dash_have && g_dash_pix[b]) {
            dash_blit_one(dst, g_dash_buf[b], g_dash_x[b], g_dash_y[b], g_dash_bw[b], g_dash_bh[b]);
        }
    }
}
#endif /* USE_DASH */

static int cl_flush_blits_idle(void) {
    static int (*flush_blits)(screen_context_t, int) = NULL;
    static int looked = 0;
    int frc;
    if (!looked) {
        looked = 1;
        flush_blits = (int (*)(screen_context_t, int))dlsym(RTLD_DEFAULT, "screen_flush_blits");
    }
    if (flush_blits) {
        do { frc = flush_blits(g_dec.scr_ctx, SCREEN_WAIT_IDLE); } while (frc < 0 && errno == EINTR);
    } else {
        do { frc = screen_flush_context(g_dec.scr_ctx, SCREEN_WAIT_IDLE); } while (frc < 0 && errno == EINTR);
    }
    return frc;
}

static screen_buffer_t g_last_posted_buf = NULL;
static volatile int    g_pinned_didx = -1;
static volatile int    g_prev_pinned_didx = -1;
static int             g_batch_deferred = 0;
static uint64_t        g_last_real_post_ms = 0;
static int             g_post_err_cnt = 0;

static int cl_pick_next_pidx(void) {
    int pidx = g_dec.post_buf_idx;
    if (pidx == g_last_posted_pidx) pidx = (pidx + 1) % MAX_POST_BUFFERS;
    g_dec.post_buf_idx = (pidx + 1) % MAX_POST_BUFFERS;
    return pidx;
}

/* v23.7: 经典模式 8 缓冲严格 FIFO 轮转选槽：
 * /sbin/screen (0x080717b8) 在 Mailbox 模式下将刚弹出的缓冲插回 RENDER_BUFFERS[0]，若每次固定取 rbufs[0]
 * 会使 8 缓冲退化为 2 缓冲热乒乓覆写；改为按 post_buf_idx FIFO 顺序挑选当前在 RENDER_BUFFERS 池中且非在显的缓冲。 */
static screen_buffer_t cl_pick_render_buf(int *out_pidx) {
    screen_buffer_t rbufs[MAX_POST_BUFFERS];
    memset(rbufs, 0, sizeof(rbufs));
    if (g_dec.post_win &&
        screen_get_window_property_pv(g_dec.post_win, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)rbufs) == 0 &&
        rbufs[0] != NULL) {
        int start = g_dec.post_buf_idx % MAX_POST_BUFFERS;
        for (int step = 0; step < MAX_POST_BUFFERS; step++) {
            int cand = (start + step) % MAX_POST_BUFFERS;
            screen_buffer_t cb = g_dec.post_bufs[cand];
            if (!cb || cb == g_last_posted_buf) continue;
            for (int r = 0; r < MAX_POST_BUFFERS && rbufs[r] != NULL; r++) {
                if (rbufs[r] == cb) {
                    g_dec.post_buf_idx = (cand + 1) % MAX_POST_BUFFERS;
                    if (out_pidx) *out_pidx = cand;
                    return cb;
                }
            }
        }
        screen_buffer_t chosen = rbufs[0];
        if (g_last_posted_buf && chosen == g_last_posted_buf && rbufs[1] != NULL) {
            chosen = rbufs[1];
        }
        if (out_pidx) {
            int found = -1;
            for (int i = 0; i < MAX_POST_BUFFERS; i++) {
                if (g_dec.post_bufs[i] == chosen) { found = i; break; }
            }
            *out_pidx = found;
        }
        return chosen;
    }
    int pidx = cl_pick_next_pidx();
    if (out_pidx) *out_pidx = pidx;
    return g_dec.post_bufs[pidx];
}

static void cl_post_buf(screen_buffer_t dst, int pidx, int is_real_frame) {
#ifdef USE_DASH
    if (g_v23_mode) return;
#endif
    if (!dst || !g_dec.post_win) return;
    int dd[4] = { 0, 0, g_post_w ? g_post_w : g_dec.width, g_post_h ? g_post_h : g_dec.height };
    if (!g_cl_flash_ring.inited) {
        int w58_only = (access("/mnt/app/eso/bin/apps/cluster/win58_only", F_OK) == 0 ||
                        access("/tmp/win58_only", F_OK) == 0) ? 1 : 0;
        cl_flash_ring_init("h264", dd[2], dd[3], MAX_POST_BUFFERS, w58_only ? 2 : 0);
    }
    uint64_t t0 = now_us();
    int rc = screen_post_window(g_dec.post_win, dst, 1, dd, 0);
    int post_errno = rc ? errno : 0;
    uint64_t t1 = now_us();
    uint32_t swap_ms = (t1 >= t0) ? (uint32_t)((t1 - t0) / 1000ULL) : 0u;
    cl_flash_ring_record_present(t1 / 1000ULL, cl_flash_now_wall_ms(), swap_ms,
                                 (uint32_t)g_dec.frames_displayed, pidx, 0u, 0u,
                                 rc == 0 ? 1 : 0, post_errno, is_real_frame ? 0 : 1);
    if (rc != 0) cl_note_event(CL_POST_FAIL, g_dec.frames_displayed, 0, pidx, rc, post_errno);
    if (rc != 0 && g_post_err_cnt < 5) {
        g_post_err_cnt++;
        rdbg_printf("screen_post_window failed rc=%d errno=%d pidx=%d\n", rc, post_errno, pidx);
    }
    screen_flush_context(g_dec.scr_ctx, 0);
    g_last_posted_buf  = dst;
    g_last_posted_pidx = (pidx >= 0) ? pidx : 0;
    uint64_t now_ms    = t1 / 1000ULL;
    g_last_post_ms     = now_ms;
    if (is_real_frame) g_last_real_post_ms = now_ms;
}

static void apply_stage_signals(void) {
#ifdef USE_DASH
    if (g_v23_mode) return;
    /* 突发多帧连解节流收尾：距上次真实帧送显满 20ms 后立即补齐最新锁定解码帧的同步 Blit + Post */
    if (g_batch_deferred && g_have_clean_didx && g_last_clean_didx >= 0 &&
        g_dec.scr_ready && g_render_stage == STAGE_RENDERING &&
        (now_us() / 1000ULL) - g_last_real_post_ms >= 20) {
        g_batch_deferred = 0;
        int pidx = -1;
        screen_buffer_t dst = cl_pick_render_buf(&pidx);
        if (dst) {
            screen_blit(g_dec.scr_ctx, dst, g_dec.decode_bufs[g_last_clean_didx], g_last_blit_attribs);
            dash_tick();
            dash_overlay_buf(dst, g_last_extra_up);
            cl_flush_blits_idle();
            cl_post_buf(dst, pidx, 1);
        }
    }
    /* idle refresh: no decoded frame for 300 ms (or 33 ms while smooth bar interpolation is active) -> re-blit pinned clean base frame into a real back buffer */
    uint64_t idle_iv = g_dash_animating ? 33ULL : 300ULL;
    if (g_dec.scr_ready && g_render_stage == STAGE_RENDERING && g_last_posted_pidx >= 0 &&
        g_have_clean_didx && g_last_clean_didx >= 0 &&
        (now_us() / 1000ULL) - g_last_post_ms >= idle_iv &&
        dash_tick()) {
        int pidx = -1;
        screen_buffer_t dst = cl_pick_render_buf(&pidx);
        if (dst) {
            screen_blit(g_dec.scr_ctx, dst, g_dec.decode_bufs[g_last_clean_didx], g_last_blit_attribs);
            dash_overlay_buf(dst, g_last_extra_up);
            cl_flush_blits_idle();
            cl_post_buf(dst, pidx, 0);
        }
    }
#endif
    if (g_resume_requested) {
        g_resume_requested = 0;
        if (g_dec.scr_ready && g_render_stage == STAGE_PREPARE) {
            int vis = 1;
            screen_set_window_property_iv(g_dec.post_win, SCREEN_PROPERTY_VISIBLE, &vis);
            screen_flush_context(g_dec.scr_ctx, 0);
        }
        g_render_stage = STAGE_RENDERING;
        LOG("h264: resume → RENDERING (frame=%d)\n", g_dec.frames_displayed);
    }
    if (g_pause_requested) {
        g_pause_requested = 0;
        LOG("h264: pause → PAUSED (frame=%d)\n", g_dec.frames_displayed);
        g_render_stage = STAGE_PAUSED;
    }

    /* v21.1 Heartbeat: only when truly idle (>500ms without any post), blit the pinned clean frame
     * into a genuine back buffer from SCREEN_PROPERTY_RENDER_BUFFERS — NEVER re-post the active front buffer! */
    if (g_dec.scr_ready && g_render_stage == STAGE_RENDERING &&
        g_last_posted_pidx >= 0) {
        uint64_t now_ms = now_us() / 1000ULL;
        if (now_ms - g_last_post_ms > 500) {
#ifdef USE_DASH
            if (g_have_clean_didx && g_last_clean_didx >= 0) {
                int pidx = -1;
                screen_buffer_t dst = cl_pick_render_buf(&pidx);
                if (dst) {
                    screen_blit(g_dec.scr_ctx, dst, g_dec.decode_bufs[g_last_clean_didx], g_last_blit_attribs);
                    dash_tick();
                    dash_overlay_buf(dst, g_last_extra_up);
                    cl_flush_blits_idle();
                    cl_post_buf(dst, pidx, 0);
                }
            }
#endif
            g_last_post_ms = now_ms;
        }
    }
}

/* v19.4: AMap car icon position for clusterd (amap_turn=3). While /tmp/cl_det_on exists, once a second: blit the
 * band under the map centre from the decoded frame at half size into a CPU-readable pixmap (the GPU scales), copy it
 * out, and let a worker thread do the template search (~10 ms on a PC, more on the head unit; kept off the frame
 * path). Result: /tmp/cl_car = "<seq> <x> <y> <score*1000> <croptop>", x/y in cluster pixels. */
#include <pthread.h>
#include "carpos.c"
static screen_pixmap_t g_cp_pix;
static screen_buffer_t g_cp_buf;
static unsigned char  *g_cp_ptr;
static int             g_cp_stride, g_cp_state;        /* 0 = not set up, 1 = ready, -1 = off for this run */
static uint64_t        g_cp_ms;
static unsigned char   g_cp_copy[CARPOS_W * CARPOS_H * 4];
static volatile int    g_cp_busy;
static volatile int    g_cp_tail_mode;
static int             g_cp_hits, g_cp_last;
static int             g_cp_crop;
static pthread_mutex_t g_cp_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_cp_cv = PTHREAD_COND_INITIALIZER;

/* state for troubleshooting (the renderer's own log is off in normal runs): /tmp/cl_car_dbg, rewritten on change */
static void carpos_dbg(const char *what, int a, int b) {
    static char last[96];
    char m[96]; int n = snprintf(m, sizeof m, "%s %d %d\n", what, a, b);
    if (n <= 0 || !strcmp(m, last)) return;
    snprintf(last, sizeof last, "%s", m);
    size_t wlen = ((size_t)n < sizeof m) ? (size_t)n : (sizeof m - 1);
    int fd = open("/tmp/cl_car_dbg", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) { if (write(fd, m, wlen) < 0) {} close(fd); }
}

static void *carpos_worker(void *arg) {
    (void)arg;
    sigset_t all; sigfillset(&all); pthread_sigmask(SIG_BLOCK, &all, NULL);   /* daemon signals stay on the main thread */
#ifdef USE_DASH
    /* 车标视觉识别属后台低频 CPU 扫描（单次 ~70-155ms），显式较解码/GL 渲染线程（base-1）再降 2 级至 base-3，
     * 与封面异步解码线程同级，杜绝同优先级抢占把 QuickJS 80ms 挂钟超时顶爆触发跳帧（Issue #14） */
    nav_lower_thread_prio(2);
#endif
    unsigned seq = 0;
    carpos_dbg("worker-started", 0, 0);
    for (;;) {
        int local_crop, local_tail;
        pthread_mutex_lock(&g_cp_mx);
        while (!g_cp_busy) pthread_cond_wait(&g_cp_cv, &g_cp_mx);
        local_crop = g_cp_crop;
        local_tail = g_cp_tail_mode;
        pthread_mutex_unlock(&g_cp_mx);

        int x, y, side; double best, second;
        uint64_t t0 = now_us();
        carpos_find3(g_cp_copy, CARPOS_W * 4, &side, &best, &second, &x, &y);
        int ms = (int)((now_us() - t0) / 1000ULL);
        /* v19.5: accepted only if the spot stands out (offline: 117 of 117 AMap screenshots right, none wrong) */
        int ok = best >= 0.58 && best - second >= 0.12;
        x += CARPOS_X0; y += CARPOS_Y0;                    /* in the 1920 layout, as before */
        static int tail_miss = 0;
        int pan_changed = 0, pan_off_log = 0, pan_cur_snap = 0;

        pthread_mutex_lock(&g_cp_mx);
        if (g_pan_mode) {
            /* pan to where the icon is (AMap: 0 or about +-213); two agreeing results in a row before moving */
            int off = x - 959;
            if (ok) {
                tail_miss = 0;
                if (off - g_pan_tgt > 20 || off - g_pan_tgt < -20) {
                    if (++g_cp_hits >= 2 && (off - g_cp_last > -30 && off - g_cp_last < 30)) {
                        g_pan_tgt = off; g_cp_hits = 0;
                        pan_changed = 1; pan_off_log = off;
                    }
                    g_cp_last = off;
                } else g_cp_hits = 0;
            } else if (local_tail && ++tail_miss >= 2) {
                g_pan_tgt = 0; g_cp_hits = 0; tail_miss = 0;
            }
        }
        pan_cur_snap = g_pan_tgt;
        g_cp_busy = 0;
        pthread_mutex_unlock(&g_cp_mx);

        if (pan_changed) {
            FILE *lf = fopen("/tmp/clusterd.log", "a");
            if (lf) {
                fprintf(lf, "[%ld] car icon at x=%d (score %d, next %d): map follows, pan %d\n",
                        (long)time(NULL), x, (int)(best * 1000), (int)(second * 1000), pan_off_log);
                fclose(lf);
            }
        }
        char b[96];
        int n = snprintf(b, sizeof b, "%u %d %d %d %d\n", ++seq, x, y,
                         ok ? (int)(best * 1000) : (best > 0.5 ? 500 : (int)(best * 1000)), local_crop);
        /* one write() of a short line; rename() does not work on the head unit's /tmp. clusterd checks the 5 fields */
        int fd = open("/tmp/cl_car", O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (fd >= 0) { if (n > 0 && write(fd, b, (size_t)n) < 0) {} close(fd); }
        if (seq <= 3 || seq % 300 == 0)
            rdbg_printf("carpos: #%u x=%d y=%d score=%.2f next=%.2f side=%d ok=%d pan=%d (%d ms)\n",
                        seq, x, y, best, second, side, ok, pan_cur_snap, ms);
    }
    return NULL;
}

static int carpos_setup(void) {
    int rc = screen_create_pixmap(&g_cp_pix, g_dec.scr_ctx);
    if (rc) { LOG("carpos: pixmap create failed errno=%d\n", errno); return -1; }
    int fmt = SCREEN_FORMAT_RGBA8888, usage = SCREEN_USAGE_READ | SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE;
    int size[2] = { CARPOS_W, CARPOS_H };
    screen_set_pixmap_property_iv(g_cp_pix, SCREEN_PROPERTY_FORMAT, &fmt);
    screen_set_pixmap_property_iv(g_cp_pix, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_pixmap_property_iv(g_cp_pix, SCREEN_PROPERTY_BUFFER_SIZE, size);
    do { rc = screen_create_pixmap_buffer(g_cp_pix); } while (rc < 0 && errno == EINTR);
    if (rc) { LOG("carpos: pixmap buffer failed errno=%d\n", errno); return -1; }
    screen_get_pixmap_property_pv(g_cp_pix, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)&g_cp_buf);
    void *p = NULL;
    screen_get_buffer_property_pv(g_cp_buf, SCREEN_PROPERTY_POINTER, &p);
    screen_get_buffer_property_iv(g_cp_buf, SCREEN_PROPERTY_STRIDE, &g_cp_stride);
    g_cp_ptr = (unsigned char *)p;
    if (!g_cp_ptr || g_cp_stride < CARPOS_W * 4) { LOG("carpos: no CPU access (ptr=%p stride=%d)\n", p, g_cp_stride); return -1; }
    pthread_t th;
    if (pthread_create(&th, NULL, carpos_worker, NULL)) { LOG("carpos: thread failed\n"); return -1; }
    pthread_detach(th);
    LOG("carpos: ready, %dx%d stride %d\n", CARPOS_W, CARPOS_H, g_cp_stride);
    return 1;
}

/* called after the frame blit; didx = decode buffer of this frame */
static void carpos_tick(int didx) {
    if (g_cp_state < 0 || didx < 0) return;
    uint64_t now = now_us() / 1000ULL;
    if (now - g_cp_ms < 1000) return;
    g_cp_ms = now;
    int tail_mode = 0;
    {
        char det_ch = 0;
        int dfd = open("/tmp/cl_det_on", O_RDONLY);
        if (dfd < 0) {
            pthread_mutex_lock(&g_cp_mx);
            g_pan_tgt = 0; g_cp_hits = 0; g_cp_tail_mode = 0;
            pthread_mutex_unlock(&g_cp_mx);
            return;
        }
        if (read(dfd, &det_ch, 1) <= 0) det_ch = '1';
        close(dfd);
        tail_mode = (det_ch == '0');
    }
    pthread_mutex_lock(&g_cp_mx);
    int busy = g_cp_busy;
    pthread_mutex_unlock(&g_cp_mx);
    if (busy) return;
    /* the band is in canvas pixels around the canvas point under the clock: only for the tall Touareg stream */
    if (g_dec.width < 1920 || !g_post_h || g_dec.height <= g_post_h + 16) { carpos_dbg("not-tall", g_dec.width, g_dec.height); return; }
    if (!g_cp_state) { g_cp_state = carpos_setup(); if (g_cp_state < 0) { carpos_dbg("setup-failed", errno, 0); return; } }
    int sy = (g_crop_top + g_anchor_y - (556 - CARPOS_Y0)) & ~1, sx0 = (g_x0 + CARPOS_X0) & ~1;
    if (sy < 0 || sy + CARPOS_BH > g_dec.height || sx0 + CARPOS_BW > g_dec.width) { carpos_dbg("band-outside", sy, g_dec.height); return; }
    int a[] = {
        SCREEN_BLIT_SOURCE_X, sx0, SCREEN_BLIT_SOURCE_Y, sy,
        SCREEN_BLIT_SOURCE_WIDTH, CARPOS_BW, SCREEN_BLIT_SOURCE_HEIGHT, CARPOS_BH,
        SCREEN_BLIT_DESTINATION_X, 0, SCREEN_BLIT_DESTINATION_Y, 0,
        SCREEN_BLIT_DESTINATION_WIDTH, CARPOS_W, SCREEN_BLIT_DESTINATION_HEIGHT, CARPOS_H,
        SCREEN_BLIT_END
    };
    /* screen_flush_blits looked up at run time: a symbol missing from the car's libscreen must not stop the renderer */
    static int (*flush_blits)(screen_context_t, int) = NULL; static int looked = 0;
    if (!looked) { looked = 1; flush_blits = (int (*)(screen_context_t, int))dlsym(RTLD_DEFAULT, "screen_flush_blits"); }
    int rc = screen_blit(g_dec.scr_ctx, g_cp_buf, g_dec.decode_bufs[didx], a);
    if (!rc) rc = flush_blits ? flush_blits(g_dec.scr_ctx, SCREEN_WAIT_IDLE) : screen_flush_context(g_dec.scr_ctx, SCREEN_WAIT_IDLE);
    if (rc) { LOG("carpos: blit failed rc=%d errno=%d, off\n", rc, errno); carpos_dbg("blit-failed", rc, errno); g_cp_state = -1; return; }
    carpos_dbg("running", flush_blits != NULL, g_cp_stride);
    for (int y = 0; y < CARPOS_H; y++) memcpy(g_cp_copy + y * CARPOS_W * 4, g_cp_ptr + y * g_cp_stride, CARPOS_W * 4);
    pthread_mutex_lock(&g_cp_mx);
    g_cp_tail_mode = tail_mode;
    g_cp_crop = g_crop_top;
    g_cp_busy = 1;
    pthread_cond_signal(&g_cp_cv);
    pthread_mutex_unlock(&g_cp_mx);
}

static int cb_display_picture(void* user, void* disp_info) {
    (void)user;
    g_dec.frames_displayed++;

    apply_stage_signals();

    if (!disp_info || !g_dec.scr_ready) return 1;

    int* di = (int*)disp_info;
    void* yuv_surface = (void*)(uintptr_t)(uint32_t)di[2];
    if (!yuv_surface) return 1;

    struct timespec ts0, ts1, ts2, ts3;
    clock_gettime(CLOCK_MONOTONIC, &ts0);

    /* Wait for decoder before VIC screen_blit reads; 对齐原厂 libairplay.so (0xb8264) 与 gal (0x10883a)，
     * 由于 screen-nvidia.so nv_blit 仅识别 VIC 栅栏魔数 0x6789abcd 而对 NVDEC 栅栏失明，此处显式执行
     * SurfaceWait + SurfaceLock/Unlock 排空 TVMR DMA 与内存控制器写缓冲后再交给 VIC screen_blit。 */
    int sw_rc = nv.SurfaceWait ? nv.SurfaceWait(yuv_surface, 0) : 0;
    if (sw_rc == 0 && nv.SurfaceLock && nv.SurfaceUnlock) {
        uint8_t smap[256] __attribute__((aligned(8)));
        memset(smap, 0, sizeof(smap));
        if (nv.SurfaceLock(yuv_surface, smap) == 0) {
            nv.SurfaceUnlock(yuv_surface);
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &ts1);

    int pidx = -1;

    /* Compositor screen_blit YV12 (decode_buf) → RGBX8888 (post_buf). */
    int didx = -1;
    for (int i = 0; i < MAX_SURFACES; i++) {
        if (g_dec.decode_siblings[i] == yuv_surface) { didx = i; break; }
    }
    if (didx < 0) {
        rdbg_err("DisplayPicture: unmatched yuv_surface=%p -> dropping frame\n", yuv_surface);
        return 1;
    }
    if (sw_rc != 0 || g_surf_decode_bad[didx]) {
        rdbg_err("DisplayPicture: skip dirty YV12 surface didx=%d sw_rc=%d dec_bad=%u frame=%d\n",
                 didx, sw_rc, (unsigned)g_surf_decode_bad[didx], g_dec.frames_displayed);
        return 1;
    }
    /* Compute src/dst rects from g_h264_args (mode / zoom / pan / xres / yres).
     * Source = visible Y-plane area (g_dec.width × g_dec.height) inside the
     * larger YV12 buffer. Destination = post_win render buffer (xres × yres,
     * defaulting to the source size if not set). */
    int sx = 0, sy = 0, sw = g_dec.width, sh = g_dec.height;
    int dst_w = (g_h264_args.xres > 0) ? g_h264_args.xres : g_dec.width;
    int dst_h = (g_h264_args.yres > 0) ? g_h264_args.yres : g_dec.height;
    int dx = 0, dy = 0, dw = dst_w, dh = dst_h;
    {
        float src_ar = (float)g_dec.width / (float)g_dec.height;
        float dst_ar = (float)dst_w / (float)dst_h;
        const char* m = g_h264_args.mode ? g_h264_args.mode : "letter";
        if (g_post_h && g_dec.height > g_post_h + 16) {
            /* tall stream: rows from g_crop_top (v19.2: moves up while ACC is on); v19.5: window of a wider canvas,
             * optional view scale, horizontal pan toward the AMap car icon */
            crop_tick(g_dec.height, dst_h);
            {
                int tgt = 0;
                if (g_pan_mode) {
                    pthread_mutex_lock(&g_cp_mx);
                    tgt = g_pan_tgt;
                    pthread_mutex_unlock(&g_cp_mx);
                }
                if (g_pan_cur < tgt) g_pan_cur = g_pan_cur + 12 > tgt ? tgt : g_pan_cur + 12;
                else if (g_pan_cur > tgt) g_pan_cur = g_pan_cur - 12 < tgt ? tgt : g_pan_cur - 12;
                sw = (1920 * 100 + g_view / 2) / g_view; sh = (dst_h * 100 + g_view / 2) / g_view;
                if (sw > g_dec.width) sw = g_dec.width;
                if (sh > g_dec.height) sh = g_dec.height;
                sx = g_x0 + 959 + g_pan_cur - (959 * 100 + g_view / 2) / g_view;
                sy = g_crop_top + g_anchor_y - (g_anchor_y * 100 + g_view / 2) / g_view;
                if (sx < 0) sx = 0; if (sx + sw > g_dec.width) sx = g_dec.width - sw;
                if (sy < 0) sy = 0; if (sy + sh > g_dec.height) sy = g_dec.height - sh;
#ifdef USE_DASH
                /* 经典 h264 通道支持超 90px 上移（g_extra_up=1..60）：保持 1:1 比例向上平移画面，
                 * 底部露出的 g_extra_up 带由 dash_overlay_bottom_fade 平滑暗渐层覆盖；v23 通道保持完整纹理交给 GLES2 渲染。 */
                if (!g_v23_mode && g_extra_up > 0) {
                    int ex = g_extra_up & ~1;
                    if (ex > 60) ex = 60;
                    if (ex > dst_h / 4) ex = (dst_h / 4) & ~1;
                    int src_ex = (ex * sh + dst_h / 2) / dst_h;
                    src_ex &= ~1;
                    if (ex >= 2 && src_ex >= 2 && sh - src_ex >= 64 && sy + src_ex + (sh - src_ex) <= g_dec.height) {
                        sy += src_ex;
                        sh -= src_ex;
                        dh = dst_h - ex;
                    }
                }
#endif
            }
        } else if (strcmp(m, "stretch") == 0) {
            /* dst = full, src = full — HW scales to fill */
        } else if (strcmp(m, "fill") == 0) {
            /* preserve aspect, crop source to fill dst */
            if (src_ar > dst_ar) {
                int new_sw = (int)((float)g_dec.height * dst_ar);
                sx = (g_dec.width - new_sw) / 2; sw = new_sw;
            } else {
                int new_sh = (int)((float)g_dec.width / dst_ar);
                sy = (g_dec.height - new_sh) / 2; sh = new_sh;
            }
        } else if (strcmp(m, "native") == 0) {
            /* 1:1 pixel mapping centered, with letterbox/pillarbox */
            int nw = g_dec.width  < dst_w ? g_dec.width  : dst_w;
            int nh = g_dec.height < dst_h ? g_dec.height : dst_h;
            dx = (dst_w - nw) / 2; dy = (dst_h - nh) / 2; dw = nw; dh = nh;
            sw = nw; sh = nh;
            sx = (g_dec.width - sw) / 2; sy = (g_dec.height - sh) / 2;
        } else {
            /* letter (default): preserve aspect, fit dst, letterbox/pillarbox */
            if (src_ar > dst_ar) {
                int new_dh = (int)((float)dst_w / src_ar);
                dy = (dst_h - new_dh) / 2; dh = new_dh;
            } else {
                int new_dw = (int)((float)dst_h * src_ar);
                dx = (dst_w - new_dw) / 2; dw = new_dw;
            }
        }
        /* zoom: shrink src around its center (after mode applied) */
        if (g_h264_args.zoomX > 0.0f && g_h264_args.zoomX != 1.0f) {
            int cx = sx + sw / 2; int new_sw = (int)((float)sw / g_h264_args.zoomX);
            sx = cx - new_sw / 2; sw = new_sw;
        }
        if (g_h264_args.zoomY > 0.0f && g_h264_args.zoomY != 1.0f) {
            int cy = sy + sh / 2; int new_sh = (int)((float)sh / g_h264_args.zoomY);
            sy = cy - new_sh / 2; sh = new_sh;
        }
        /* pan: shift src origin (positive = image moves left/up) */
        sx += (int)(g_h264_args.panX * (float)sw);
        sy += (int)(g_h264_args.panY * (float)sh);
        /* clamp src to the visible Y-plane area + 强制 YV12 (4:2:0) 2x2 偶数像素边界对齐，
         * 防止 wide=2688/view=85/pan=214 等产生奇数 sx/sy/sw/sh 导致 Tegra VIC 色度平面错位或偏红 */
        if (sx < 0) sx = 0; if (sy < 0) sy = 0;
        sx &= ~1;
        sy &= ~1;
        if (sx + sw > g_dec.width)  sw = g_dec.width  - sx;
        if (sy + sh > g_dec.height) sh = g_dec.height - sy;
        sw &= ~1;
        sh &= ~1;
        if (sw < 2) sw = (g_dec.width  >= 2) ? 2 : 1;
        if (sh < 2) sh = (g_dec.height >= 2) ? 2 : 1;
    }
    int blit_attribs[] = {
        SCREEN_BLIT_SOURCE_X,         sx,
        SCREEN_BLIT_SOURCE_Y,         sy,
        SCREEN_BLIT_SOURCE_WIDTH,     sw,
        SCREEN_BLIT_SOURCE_HEIGHT,    sh,
        SCREEN_BLIT_DESTINATION_X,    dx,
        SCREEN_BLIT_DESTINATION_Y,    dy,
        SCREEN_BLIT_DESTINATION_WIDTH, dw,
        SCREEN_BLIT_DESTINATION_HEIGHT, dh,
        SCREEN_BLIT_END
    };
    carpos_tick(didx);
#ifdef USE_DASH
    if (g_v23_mode) {
        if (v23_map_on_decoded_frame(didx, blit_attribs)) {
            if (g_pinned_didx >= 0 && g_pinned_didx != didx) g_prev_pinned_didx = g_pinned_didx;
            g_pinned_didx = didx;
            g_last_clean_didx = didx;
            memcpy(g_last_blit_attribs, blit_attribs, sizeof(blit_attribs));
            g_have_clean_didx = 1;
        }
        return 1;
    }
#endif
    /* 若 Wi-Fi 抖动积压导致距上次送显不足 20ms，合并跳过中间帧主画布 Blit/Post，
     * 仅做 40KB 微型探针校验：通过空帧护盾后才更新锁定帧，在满 20ms 时送显 */
    if (g_render_stage == STAGE_RENDERING &&
        g_last_posted_pidx >= 0 &&
        g_last_real_post_ms > 0 &&
        (now_us() / 1000ULL) - g_last_real_post_ms < 20) {
#ifdef USE_DASH
        int prc = v23_probe_enqueue_blit(didx, blit_attribs);
        int perr = prc ? errno : 0;
        if (cl_flush_blits_idle() != 0) return 1;
        if (prc) cl_note_event(CL_PROBE_ONLY, g_dec.frames_displayed, 0, didx, prc, perr);
        if (!prc && v23_classic_should_shield(didx, g_have_clean_didx)) {
            return 1;
        }
        if (g_pinned_didx >= 0 && g_pinned_didx != didx) g_prev_pinned_didx = g_pinned_didx;
        g_pinned_didx = didx;
        g_last_clean_didx = didx;
        memcpy(g_last_blit_attribs, blit_attribs, sizeof(blit_attribs));
        g_last_extra_up = (dst_h > dh) ? (dst_h - dh) : 0;
        g_have_clean_didx = 1;
#endif
        g_batch_deferred = 1;
        return 1;
    }
    g_batch_deferred = 0;
    screen_buffer_t dst_buf = cl_pick_render_buf(&pidx);
    if (!dst_buf) return 1;
    int mr = screen_blit(g_dec.scr_ctx, dst_buf,
                         g_dec.decode_bufs[didx], blit_attribs);
#ifdef USE_DASH
    /* 先连续完成同目标 dst_buf（底图 + 信息框）再最后 blit 探针画板，避免 screen-nvidia.so 切换目标把 VIC 劈成 3 次串行 flush */
    int cur_extra = (dst_h > dh) ? (dst_h - dh) : 0;
    dash_tick();
    dash_overlay_buf(dst_buf, cur_extra);
    int prc = v23_probe_enqueue_blit(didx, blit_attribs);
    int perr = prc ? errno : 0;
#endif
    /* 同步等待 GPU 2D Blit 完成（~1ms）并严格校验 VIC 错误码，杜绝失败旧槽上屏 */
    int fl_rc = cl_flush_blits_idle();
    if (mr != 0 || fl_rc != 0) {
        rdbg_err("DisplayPicture: classic VIC blit/flush failed mr=%d fl_rc=%d errno=%d didx=%d\n", mr, fl_rc, errno, didx);
        return 1;
    }
#ifdef USE_DASH
    /* dst_buf already contains overlays and is not a CPU-readable map. */
    if (prc) cl_note_event(CL_PROBE_CLASSIC, g_dec.frames_displayed, 0, didx, prc, perr);
    if (!prc && v23_classic_should_shield(didx, g_have_clean_didx)) {
        return 1;
    }
    if (g_pinned_didx >= 0 && g_pinned_didx != didx) g_prev_pinned_didx = g_pinned_didx;
    g_pinned_didx = didx;
    g_last_clean_didx = didx;
    memcpy(g_last_blit_attribs, blit_attribs, sizeof(blit_attribs));
    g_last_extra_up = cur_extra;
    g_have_clean_didx = 1;
#endif
    clock_gettime(CLOCK_MONOTONIC, &ts2);

    /* Post the RGBA buffer to cluster displayable, but ONLY if rendering.
     * In PREPARE/PAUSED we still blit (so the latest frame is ready to be posted
     * on the next resume) but skip the post itself. */
    if (g_render_stage == STAGE_RENDERING) {
        cl_post_buf(dst_buf, pidx, 1);
    }
    clock_gettime(CLOCK_MONOTONIC, &ts3);

    if (g_dec.frames_displayed <= 3 || (g_dec.frames_displayed % 100) == 0) {
        long us_wait  = (ts1.tv_sec-ts0.tv_sec)*1000000L + (ts1.tv_nsec-ts0.tv_nsec)/1000L;
        long us_mix   = (ts2.tv_sec-ts1.tv_sec)*1000000L + (ts2.tv_nsec-ts1.tv_nsec)/1000L;
        long us_post  = (ts3.tv_sec-ts2.tv_sec)*1000000L + (ts3.tv_nsec-ts2.tv_nsec)/1000L;
        long us_total = (ts3.tv_sec-ts0.tv_sec)*1000000L + (ts3.tv_nsec-ts0.tv_nsec)/1000L;
        LOG("frame=%d wait=%ldus mixer=%ldus(rc=%d) post+flush=%ldus total=%ldus pidx=%d\n",
            g_dec.frames_displayed, us_wait, us_mix, mr, us_post, us_total, pidx);
    }

    return 1;
}

/* AllocPictureBuffer: return a free surface */
static int cb_alloc_picture(void* user, void** pic_buf) {
    (void)user;
    if (!pic_buf) return 0;
    /* Diagnostic: log first 12 alloc calls' state, then every 100th if still
     * starved. Surface-leak symptom is "no free surfaces" right after
     * BeginSequence even though refcounts should be fresh — log shows whether
     * num_surfaces was set, refcounts, and surfaces[] pointers. */
    static int alloc_dbg = 0;
    alloc_dbg++;
    if (alloc_dbg <= 12 || (alloc_dbg % 100) == 0) {
        char rcbuf[64]; int o = 0;
        for (int i = 0; i < g_dec.num_surfaces && o < 60; i++)
            o += snprintf(rcbuf + o, sizeof(rcbuf) - o, "%d%s",
                          g_dec.surf_refcount[i],
                          i == g_dec.num_surfaces - 1 ? "" : ",");
        rcbuf[o] = '\0';
        LOG("alloc #%d: num_surfaces=%d rc=[%s] s[0]=%p s[%d]=%p\n",
            alloc_dbg, g_dec.num_surfaces, rcbuf,
            g_dec.surfaces[0],
            g_dec.num_surfaces > 0 ? g_dec.num_surfaces - 1 : 0,
            g_dec.num_surfaces > 0 ? g_dec.surfaces[g_dec.num_surfaces - 1] : NULL);
    }
    /* v23.7: 12 槽轮转分配，严禁在任何分支覆盖 surf_refcount > 0 的 DPB 参考帧或当前锁定的 g_pinned_didx；
     * pass 0 同时避开 g_pinned_didx 与 g_prev_pinned_didx，pass 1 仅允许回收 g_prev_pinned_didx。 */
    static int rr_next = 0;
    static int pic_bufs[MAX_SURFACES][6];
    for (int attempt = 0; attempt < 3; attempt++) {
        if (attempt > 0) usleep(2000);
        for (int pass = 0; pass < 2; pass++) {
            for (int k = 0; k < g_dec.num_surfaces; k++) {
                int i = (rr_next + k) % g_dec.num_surfaces;
                if (g_dec.surf_refcount[i] == 0 && g_dec.surfaces[i] &&
                    i != g_pinned_didx &&
                    (pass == 1 || i != g_prev_pinned_didx)) {
                    if (i == g_prev_pinned_didx) g_prev_pinned_didx = -1;
                    rr_next = (i + 1) % g_dec.num_surfaces;
                    pic_bufs[i][0] = i;
                    pic_bufs[i][1] = 0;
                    pic_bufs[i][2] = (int)(uintptr_t)g_dec.surfaces[i];
                    pic_bufs[i][3] = 0;
                    pic_bufs[i][4] = 1; /* refcount = 1 */
                    pic_bufs[i][5] = g_dec.frames_decoded;
                    g_dec.surf_refcount[i] = 1;
                    *pic_buf = &pic_bufs[i][0];
                    return 1;
                }
            }
        }
    }
    /* Failure path: dump full state so we can see WHY no surface was free. */
    {
        char rcbuf[96]; int o = 0;
        int n = g_dec.num_surfaces > 0 ? g_dec.num_surfaces : MAX_SURFACES;
        for (int i = 0; i < n && o < 84; i++)
            o += snprintf(rcbuf + o, sizeof(rcbuf) - o, "%d%s",
                          g_dec.surf_refcount[i], i == n - 1 ? "" : ",");
        rcbuf[o] = '\0';
        rdbg_err("AllocPictureBuffer: no free surfaces! (call #%d) num=%d pin=%d rc=[%s]\n",
                 alloc_dbg, g_dec.num_surfaces, g_pinned_didx, rcbuf);
    }
    return 0;
}

static int cb_release(void* user, void* pic) {
    (void)user;
    /* Diagnostic: log first 16 + every 200th. Shows refcount transitions so
     * we can spot leak / imbalance with cb_alloc and cb_addref. */
    static int rel_dbg = 0;
    rel_dbg++;
    if (!pic) {
        if (rel_dbg <= 16) LOG("release #%d: pic=NULL\n", rel_dbg);
        return 1;
    }
    int* p = (int*)pic;
    int idx = p[0];
    if (idx >= 0 && idx < MAX_SURFACES) {
        int rc_was = g_dec.surf_refcount[idx];
        if (g_dec.surf_refcount[idx] > 0) g_dec.surf_refcount[idx]--;
        if (p[4] > 0) p[4]--;
        if (rel_dbg <= 16 || (rel_dbg % 200) == 0)
            LOG("release #%d: idx=%d rc %d->%d (p4=%d)\n",
                rel_dbg, idx, rc_was, g_dec.surf_refcount[idx], p[4]);
    } else {
        if (rel_dbg <= 16) LOG("release #%d: BAD idx=%d\n", rel_dbg, idx);
    }
    return 1;
    /* Decrement, don't zero. The parser may call release multiple times
     * for the same picture (once per outstanding reference). The surface
     * is only truly free when refcount hits 0. Zeroing unconditionally
     * destroyed reference frames the decoder still needed for P-slice
     * decode → corrupted output (proven 2026-04-26 in aa_navimg_hook). */
}

static int cb_addref(void* user, void* pic) {
    (void)user;
    static int addref_dbg = 0;
    addref_dbg++;
    if (!pic) {
        if (addref_dbg <= 16) LOG("addref #%d: pic=NULL\n", addref_dbg);
        return 1;
    }
    int* p = (int*)pic;
    p[4]++;
    int idx = p[0];
    int rc_was = (idx >= 0 && idx < MAX_SURFACES) ? g_dec.surf_refcount[idx] : -1;
    if (idx >= 0 && idx < MAX_SURFACES)
        g_dec.surf_refcount[idx]++;
    if (addref_dbg <= 16 || (addref_dbg % 200) == 0)
        LOG("addref #%d: idx=%d rc %d->%d (p4=%d)\n",
            addref_dbg, idx, rc_was,
            (idx >= 0 && idx < MAX_SURFACES) ? g_dec.surf_refcount[idx] : -1,
            p[4]);
    return 1;
}

static int cb_stub(void* user, void* p) { (void)user; (void)p; return 0; }

/* ------------------------------------------------------------------ */
/*  SHM reader                                                        */
/* ------------------------------------------------------------------ */
static uint64_t now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
}

/* ------------------------------------------------------------------ */
/*  Entry point — h264 / v23 capture mode                             */
/*  Called from main() after capture=h264 or capture=v23 dispatch.    */
/* ------------------------------------------------------------------ */

int run_h264_mode(int argc, char** argv) {
    int dump_mode = (argc > 1 && strcmp(argv[1], "dump") == 0);

    /* Daemon two-stage support: bare `prepare` arg starts the process in
     * STAGE_PREPARE — decoder runs but post_win is invisible (does not claim
     * displayable 33). Daemon sends SIGUSR1 to flip to STAGE_RENDERING.
     * Without the flag the process starts in STAGE_RENDERING (backward-
     * compatible with manual `cluster capture=h264 ...` invocation). */
    {
        int prepare_mode = 0;
        for (int i = 1; i < argc; i++) {
            if (strcmp(argv[i], "prepare") == 0) {
                prepare_mode = 1;
                break;
            }
        }
        if (prepare_mode) {
            g_render_stage = STAGE_PREPARE;
        }
        signal(SIGUSR1, on_sigusr1);
        signal(SIGUSR2, on_sigusr2);
        signal(SIGTERM, on_sigterm);
        signal(SIGINT,  on_sigterm);
        LOG("h264 stage=%s (SIGUSR1=resume SIGUSR2=pause SIGTERM=exit)\n",
            prepare_mode ? "PREPARE" : "RENDERING");
    }

    /* Pull mode/zoom/pan/xres/yres from argv into g_h264_args so
     * cb_display_picture's blit-rect computation honors them. */
    g_h264_args.mode  = get_arg_s(argc, argv, "mode", "letter");
    g_h264_args.zoomX = get_arg_f(argc, argv, "zoomX", 1.0f);
    g_h264_args.zoomY = get_arg_f(argc, argv, "zoomY", 1.0f);
    g_h264_args.panX  = get_arg_f(argc, argv, "panX",  0.0f);
    g_h264_args.panY  = get_arg_f(argc, argv, "panY",  0.0f);
    g_h264_args.xres  = (int)get_arg_f(argc, argv, "xres", 0.0f);
    g_h264_args.yres  = (int)get_arg_f(argc, argv, "yres", 0.0f);
    if (g_h264_args.zoomX < 0.1f) g_h264_args.zoomX = 0.1f;
    if (g_h264_args.zoomY < 0.1f) g_h264_args.zoomY = 0.1f;

    LOG("aa_cluster_decoder: %s mode (mode=%s zoomX=%.3f zoomY=%.3f panX=%.3f panY=%.3f xres=%d yres=%d)\n",
        dump_mode ? "dump" : "decode",
        g_h264_args.mode, g_h264_args.zoomX, g_h264_args.zoomY,
        g_h264_args.panX, g_h264_args.panY, g_h264_args.xres, g_h264_args.yres);

    /* Open SHM（等待写端 ftruncate 完成 >= CLUSTER_SHM_BASE_SIZE 再 fstat 判版本与 mmap，彻底消除冷启动 0 字节 SIGBUS 竞态） */
    LOG("waiting for SHM %s...\n", CLUSTER_SHM_NAME);
    int sfd = -1;
    while (sfd < 0 && !g_term_req) { sfd = shm_open(CLUSTER_SHM_NAME, O_RDONLY, 0); if (sfd < 0) usleep(500000); }
    if (g_term_req) { if (sfd >= 0) close(sfd); return 0; }
    struct stat shm_st;
    memset(&shm_st, 0, sizeof(shm_st));
    while (!g_term_req) {
        if (fstat(sfd, &shm_st) == 0 && shm_st.st_size >= (off_t)CLUSTER_SHM_BASE_SIZE) break;
        usleep(50000);
    }
    if (g_term_req) { close(sfd); return 0; }
    int shm_has_ext = (shm_st.st_size >= (off_t)sizeof(cluster_h264_shm_t)) ? 1 : 0;
    size_t shm_map_sz = shm_has_ext ? sizeof(cluster_h264_shm_t) : (size_t)CLUSTER_SHM_BASE_SIZE;
    void *shm_raw = mmap(NULL, shm_map_sz, PROT_READ, MAP_SHARED, sfd, 0);
    close(sfd);
    if (shm_raw == MAP_FAILED) { perror("mmap"); return 1; }
    const cluster_h264_shm_base_t *shm = (const cluster_h264_shm_base_t *)shm_raw;
    const cluster_h264_shm_ext_t *shm_ext = shm_has_ext
        ? (const cluster_h264_shm_ext_t *)((const uint8_t *)shm_raw + CLUSTER_SHM_BASE_SIZE)
        : NULL;

    while (shm->magic != CLUSTER_SHM_MAGIC && !g_term_req) usleep(100000);
    if (g_term_req) { munmap(shm_raw, shm_map_sz); return 0; }
    LOG("SHM active (ext_v2_map=%d sz=%u)\n", shm_has_ext, (unsigned)shm_map_sz);

    /* Dump mode */
    if (dump_mode) {
        int out_fd = open("/tmp/cluster_from_shm.h264", O_WRONLY|O_CREAT|O_TRUNC, 0644);
        uint32_t last_total = shm->total_bytes;
        __sync_synchronize();
        uint32_t read_pos = last_total & (CLUSTER_RING_SIZE - 1u);
        int dump_bytes = 0;
        uint64_t t0 = now_us();
        LOG("dumping...\n");
        while (dump_bytes < 4*1024*1024) {
            uint32_t total = shm->total_bytes;
            if (total == last_total) { usleep(1000); if (dump_bytes>0 && now_us()-t0>10000000ULL) break; continue; }
            __sync_synchronize();
            t0 = now_us();
            uint32_t avail = total - last_total;
            if (avail > CLUSTER_RING_SIZE - 65536u) {
                last_total = total;
                read_pos = total & (CLUSTER_RING_SIZE - 1u);
                continue;
            }
            if (avail > 0 && out_fd >= 0) {
                if (read_pos+avail <= CLUSTER_RING_SIZE) { write(out_fd, shm->ring+read_pos, avail); }
                else { uint32_t f=CLUSTER_RING_SIZE-read_pos; write(out_fd,shm->ring+read_pos,f); write(out_fd,shm->ring,avail-f); }
                read_pos = (read_pos+avail) & (CLUSTER_RING_SIZE - 1u);
                dump_bytes += avail;
            }
            last_total = total;
            if ((dump_bytes%(100*1024))<1000) LOG("  %d KB\n", dump_bytes/1024);
        }
        close(out_fd);
        munmap(shm_raw, shm_map_sz);
        LOG("done: %d bytes\n", dump_bytes);
        return 0;
    }

    /* ---- Decode mode ---- */
    if (load_nvmedia() < 0) return 1;

    /* Create NvMedia device */
    g_dec.device = nv.DeviceCreate();
    if (!g_dec.device) { LOG("NvMediaDeviceCreate failed\n"); return 1; }
    LOG("device=%p\n", g_dec.device);

    /* Create parser */
    /* Parser reads callbacks from user_data + 0x28 (like gal's renderer).
     * Create a fake renderer object with callbacks at the right offset. */
    static uint8_t fake_renderer[512] = {0};
    void** cbs = (void**)(fake_renderer + 0x28);
    cbs[0] = (void*)cb_begin_sequence;
    cbs[1] = (void*)cb_decode_picture;
    cbs[2] = (void*)cb_display_picture;
    cbs[3] = (void*)cb_stub;
    cbs[4] = (void*)cb_alloc_picture;
    cbs[5] = (void*)cb_release;
    cbs[6] = (void*)cb_addref;
    { int i; for (i=7;i<15;i++) cbs[i]=(void*)cb_stub; }

    /* Store device handle at offset 0xD0 (like gal's renderer) */
    *(void**)(fake_renderer + 0xD0) = g_dec.device;

    uint32_t params[6] = {0};
    params[0] = (uint32_t)(uintptr_t)(fake_renderer + 0x28);  /* callbacks AT user_data+0x28 */
    params[1] = (uint32_t)(uintptr_t)fake_renderer;           /* user_data */
    params[4] = 4; /* codec = H.264 */

    void* parser = nv.ParserCreate(params);
    if (!parser) { LOG("video_parser_create FAILED\n"); return 1; }
    LOG("parser=%p\n", parser);

    float fps = 30.0f;
    /* v23.7 对齐原厂 libairplay.so (0xb7d46)：开启零显示重排扣帧延迟 (attr=4, ZeroDisplayDelay=1)，
     * 配合 cl_probe 12B AUD 双哨兵与 parse_data[3]=1，消除 decoded 领先 displayed 1 帧的驻车 250ms 延迟。 */
    if (nv.ParserSetAttr) {
        nv.ParserSetAttr(parser, 9, 4, &fps);
        uint8_t zero_disp_delay = 1;
        nv.ParserSetAttr(parser, 4, 1, &zero_disp_delay);
    }

    /* Main decode loop: read from SHM, feed to parser.
     * v23.7: CLUSTER_RING_SIZE (2^21) 为严格 2 的幂，读写偏移统一由单原子字 total_bytes & (RING_SIZE - 1) 派生，
     * 彻底根除跨进程并发写时双变量读取 (write_pos vs total_bytes) 引起的边界撕裂。 */
    uint32_t last_total = shm->total_bytes;
    __sync_synchronize();
    uint32_t read_pos = last_total & (CLUSTER_RING_SIZE - 1u);
    int feed_count = 0;
    uint64_t t0 = now_us();
    (void)t0;

    LOG("decode loop started (wp=%u total=%u, waiting for NEW H.264 data)...\n",
        read_pos, last_total);
    /* v19.4.1: ask the phone for a key frame now that we are reading. The window is created on the first key frame,
     * and we only read data written after this point. clusterd asked at a fixed 2 s after starting us, but a cold
     * start took 2.4 s to get here (NvMedia load), so that key frame came and went before we listened: no window,
     * a 6 s restart, the map ~6 s late. The "#pid" suffix makes the command differ from clusterd's own "idr". */
    {
        int cfd = open("/tmp/cl_alt_cmd", O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (cfd >= 0) { char cb[48]; int cl = snprintf(cb, sizeof cb, "idr 1 #r%d\n", (int)getpid()); write(cfd, cb, cl); close(cfd); }
        LOG("key frame requested (decoder listening)\n");
    }

    g_shm_ro = shm;
    g_shm_last_total = last_total;
    g_h264_exit_code = 0;

    while (!g_term_req) {
        /* Apply pause/resume signals here too so idle transitions fire promptly. */
        apply_stage_signals();
        uint32_t total = shm->total_bytes;
        if (total == last_total) {
            usleep(1000);
            continue;
        }
        __sync_synchronize();

        uint32_t delta = total - last_total;
        /* v19.5+: 若写入量逼近 2MB 环容量，直接跳过并请求 IDR，杜绝解码损坏帧 */
        if (delta > CLUSTER_RING_SIZE - 65536u) {
            total = shm->total_bytes;
            __sync_synchronize();
            g_shm_overrun_cnt++;
            rdbg_err("ring overrun: %u bytes behind, skipping to the newest data and waiting for a key frame\n",
                     (unsigned)delta);
            read_pos = total & (CLUSTER_RING_SIZE - 1u);
            last_total = total;
            g_shm_last_total = last_total;
            g_wait_idr = 1;
            request_key_frame("overrun");
            continue;
        }
        uint32_t avail = delta;
        if (avail == 0) continue;

        /* Read into contiguous buffer */
        uint8_t* chunk = (uint8_t*)malloc(avail);
        if (!chunk) continue;

        if (read_pos + avail <= CLUSTER_RING_SIZE) {
            memcpy(chunk, shm->ring + read_pos, avail);
        } else {
            uint32_t first = CLUSTER_RING_SIZE - read_pos;
            memcpy(chunk, shm->ring + read_pos, first);
            memcpy(chunk + first, shm->ring, avail - first);
        }
        __sync_synchronize();
        /* 精确检测写入中覆盖（共享生产内联函数：V2 核验 write_begin，旧 cl_probe 自动回退 512KB 保守警戒带） */
        if (cluster_shm_check_mid_overrun(shm, shm_ext, last_total)) {
            free(chunk);
            uint32_t newest = shm->total_bytes;
            __sync_synchronize();
            g_shm_overrun_cnt++;
            last_total = newest;
            g_shm_last_total = last_total;
            read_pos = newest & (CLUSTER_RING_SIZE - 1u);
            g_wait_idr = 1;
            request_key_frame("overrun-midread");
            continue;
        }
        read_pos = (read_pos + avail) & (CLUSTER_RING_SIZE - 1u);
        last_total += avail;
        g_shm_last_total = last_total;

        /* Feed directly to parser — it handles NAL discovery internally.
         * Log first chunks and any NAL start codes we see for diagnostics. */
        if (feed_count < 10 || (feed_count % 500) == 0) {
            LOG("feed %d: %u bytes, first16=[%02x %02x %02x %02x %02x %02x %02x %02x"
                " %02x %02x %02x %02x %02x %02x %02x %02x]\n",
                feed_count + 1, avail,
                avail>0?chunk[0]:0, avail>1?chunk[1]:0,
                avail>2?chunk[2]:0, avail>3?chunk[3]:0,
                avail>4?chunk[4]:0, avail>5?chunk[5]:0,
                avail>6?chunk[6]:0, avail>7?chunk[7]:0,
                avail>8?chunk[8]:0, avail>9?chunk[9]:0,
                avail>10?chunk[10]:0, avail>11?chunk[11]:0,
                avail>12?chunk[12]:0, avail>13?chunk[13]:0,
                avail>14?chunk[14]:0, avail>15?chunk[15]:0);
            /* Scan for NAL start codes (both 3-byte and 4-byte) */
            uint32_t ni, nal_count = 0;
            for (ni = 0; ni + 3 < avail && nal_count < 20; ni++) {
                if (chunk[ni]==0 && chunk[ni+1]==0) {
                    int is4 = (ni + 4 < avail && chunk[ni+2]==0 && chunk[ni+3]==1);
                    int is3 = (!is4 && chunk[ni+2]==1);
                    if (is4 || is3) {
                        int off = is4 ? 4 : 3;
                        uint8_t nal_byte = chunk[ni+off];
                        uint8_t nal_type = nal_byte & 0x1f;
                        const char* names[] = {"?","SLICE","A","B","C","IDR","SEI","SPS","PPS","AUD"};
                        const char* name = nal_type < 10 ? names[nal_type] : "?";
                        LOG("  NAL at +%u (%d-byte sc): type=%u (%s) byte=0x%02x\n",
                            ni, is4?4:3, nal_type, name, nal_byte);
                        nal_count++;
                        ni += off; /* skip past start code */
                    }
                }
            }
            if (nal_count == 0) LOG("  NO NAL start codes found in %u bytes!\n", avail);
        }

        uint32_t parse_data[9] = {0};
        uint32_t feed_off = 0;
        if (g_wait_idr) {          /* v19.5: after an overrun, decode nothing until SPS/IDR (keeps the last picture) */
            uint32_t ni; int found = 0;
            for (ni = 0; ni + 4 < avail; ni++)
                if (chunk[ni] == 0 && chunk[ni + 1] == 0 && chunk[ni + 2] == 1) {
                    int t = chunk[ni + 3] & 0x1f;
                    if (t == 7 || t == 5) { feed_off = (ni > 0 && chunk[ni - 1] == 0) ? ni - 1 : ni; found = 1; break; }
                }
            if (!found) { free(chunk); continue; }
            g_wait_idr = 0; rdbg_printf("key frame after overrun, decoding again\n");
        }
        parse_data[0] = (uint32_t)(uintptr_t)(chunk + feed_off);
        parse_data[1] = avail - feed_off;
        parse_data[3] = 1; /* bCompletePicture: 对齐原厂 libairplay.so 0xba48c 立即吐帧 */

        int pr = nv.ParserParse(parser, parse_data);
        feed_count++;

        /* Periodic rate snapshot — log every 250 frames decoded (so it fires
         * regardless of whether feeds are big-and-rare or small-and-frequent).
         * Tells us if we're skipping frames vs being rate-limited by the
         * phone via TCP backpressure. */
        static int next_log_frames = 250;
        if (feed_count <= 10 || g_dec.frames_decoded >= next_log_frames) {
            static uint64_t last_t = 0;
            static uint32_t last_bytes = 0;
            static int last_dec = 0, last_disp = 0;
            uint64_t now = now_us();
            if (last_t == 0) {
                last_t = now; last_bytes = total;
                last_dec = g_dec.frames_decoded; last_disp = g_dec.frames_displayed;
                LOG("parse rc=%d, decoded=%d displayed=%d (feed %d) ring_avail=%u\n",
                    pr, g_dec.frames_decoded, g_dec.frames_displayed, feed_count, avail);
            } else {
                double secs = (double)(now - last_t) / 1e6;
                if (secs > 0.0) {
                    uint32_t dbytes = total - last_bytes;
                    int ddec  = g_dec.frames_decoded  - last_dec;
                    int ddisp = g_dec.frames_displayed - last_disp;
                    double prod_kbps = (double)dbytes * 8.0 / secs / 1000.0;
                    double dec_fps  = (double)ddec  / secs;
                    double disp_fps = (double)ddisp / secs;
                    LOG("parse rc=%d, decoded=%d displayed=%d (feed %d) ring_avail=%u "
                        "producer=%.1fkbps decode_fps=%.1f display_fps=%.1f%s\n",
                        pr, g_dec.frames_decoded, g_dec.frames_displayed, feed_count, avail,
                        prod_kbps, dec_fps, disp_fps,
                        avail > (CLUSTER_RING_SIZE * 3 / 4) ? " RING_NEAR_FULL!" : "");
                    last_t = now; last_bytes = total;
                    last_dec = g_dec.frames_decoded; last_disp = g_dec.frames_displayed;
                }
            }
            if (g_dec.frames_decoded >= next_log_frames) next_log_frames += 250;
        }
        free(chunk);
    }

#ifdef USE_DASH
    v23_map_shutdown();
#endif
    g_shm_ro = NULL;
    munmap(shm_raw, shm_map_sz);
    return g_h264_exit_code;
}

#ifdef USE_DASH
#include "v23_gles.c"
#endif
