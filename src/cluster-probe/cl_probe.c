// cl_probe.c — LD_PRELOAD into dio_manager (VW MH2p P-series, libairplay 320.x)
// CarPlay secondary display (altScreen / stream 111) + ChaCha20-Poly1305 decrypt + Siri tap fallback.
// Files: /tmp/cl_probe_on -> logging to /tmp/cl_probe.log ; /tmp/cl_alt_on -> injection.
// Safety: bypassed cleanly if /mnt/app/eso/bin/apps/cluster/safe_mode or /tmp/vw_dio_safe_mode exists.
//
// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
// Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
// FREE & OPEN SOURCE — STRICTLY PROHIBITED FOR COMMERCIAL SALE.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <dlfcn.h>
#include <time.h>
#include <poll.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/time.h>
#include "cl_chacha.h"
#include "aeabi_shim.h"
#include "cl_conf_parse.h"
#include "cl_nal_pack.h"
#include "cl_bonjour_filter.h"
#include "../cl_render/cluster_h264_shm.h"

#define EXPORT __attribute__((visibility("default")))
#define CFENC_UTF8 0x08000100

/* VW window "33" (nav cluster map) buffer is 1920x639 -> advertise 1920x640 (even for H.264) */
#define CLUSTER_W 1920
#define CLUSTER_H_STD 640
#define CLUSTER_PHYS_W 292
#define CLUSTER_PHYS_H_STD 97
/* v15: settings from /tmp/cl.conf (testing, wins) or /mnt/app/eso/bin/apps/cluster/cl.conf, read at every /info:
 *   va=N      initial view area (safe area preset below)          default 0
 *   tall=H    advertise a 1920xH cluster (H 640..1080); cl_render shows only the top 639 rows, so the
 *             map centre (where the app puts the car) lands lower on the panel                  default 640
 *   ui=N      cluster scene URL preset (-1 = phone's suggestUI url or URL 0)                   default -1 */
static int g_cfg_va = 0, g_cfg_tall = CLUSTER_H_STD, g_cfg_ui = -1, g_cfg_wide = CLUSTER_W;
static int g_cl_h = CLUSTER_H_STD;          /* height advertised in the current /info */
/* v19.5: wide=W advertises a W x H cluster (W 1920..2880). The safe areas in cl.conf stay in 1920 coordinates and
 * are moved right by (W-1920)/2, so the apps draw as before in the middle; cl_render shows a 1920-wide window of it
 * that it can slide left/right (AMap car icon) or scale (view=) without asking the phone to redraw. */
static int g_cl_w = CLUSTER_W, g_cl_x0;
/* safe-area presets {x, y, w, h} inside the full 1920 x g_cl_h visible frame (car = centre of the safe area
 * if the app honours it). Wide (>= 660 px) keeps the CarPlay ETA card in a side column. */
static const int VA[][4] = {
    { 520,  70,  920, 380 },   /* 0: v14 default, centre y 260 */
    {   0,   0, 1920,   0 },   /* 1: whole frame (h filled in at build time) */
    { 480, 260,  960, 340 },   /* 2: lower centre, centre y 430 */
    { 320, 360, 1280, 260 },   /* 3: bottom band, centre y 490 */
    { 240, 120, 1440, 500 },   /* 4: large, lower, centre y 370 */
    { 560, 440,  800, 180 },   /* 5: low strip, centre y 530 */
    { 320, 320, 1280, 300 },   /* 6: for tall mode: inside the shown rows, centre y 470 */
    /* 7..22: fine grid, car centre x = 960 + dx (dx 0/-80/-160/-240), centre y 550/575/600/620 */
#define G(dx, y, h) { 560 + (dx), y, 800, h }
    G(0, 470, 160), G(0, 510, 130), G(0, 560, 80), G(0, 600, 40),
    G(-80, 470, 160), G(-80, 510, 130), G(-80, 560, 80), G(-80, 600, 40),
    G(-160, 470, 160), G(-160, 510, 130), G(-160, 560, 80), G(-160, 600, 40),
    G(-240, 470, 160), G(-240, 510, 130), G(-240, 560, 80), G(-240, 600, 40),
#undef G
};
#define VA_BUILTIN ((int)(sizeof VA / sizeof VA[0]))
/* "area=x,y,w,h" lines in cl.conf replace the built-in list (h=0: down to the bottom of the frame) */
#define VA_MAX 32
static int g_va[VA_MAX][4], g_va_n;
#define VA_N g_va_n
static const char *UI_URLS[] = {
    "maps:/car/instrumentcluster/map?showETA=no&maneuverLayout=no&showSpeedLimit=no",   /* 0: map only */
    "maps:/car/instrumentcluster/map?showETA=yes&maneuverLayout=no&showSpeedLimit=no",  /* 1: map + ETA card */
    "maps:/car/instrumentcluster?showETA=yes&showSpeedLimit=no",                        /* 2: map + turn card + ETA */
    "maps:/car/instrumentcluster?showETA=no&showSpeedLimit=no",                         /* 3: map + turn card */
};
#define UI_N ((int)(sizeof UI_URLS / sizeof UI_URLS[0]))
static void plog(const char *fmt, ...);
static void read_conf(void) {
    static const char *paths[2] = { "/tmp/cl.conf", "/mnt/app/eso/bin/apps/cluster/cl.conf" };
    cl_probe_conf_t cfg;
    if (cl_conf_read_probe(paths, 2, VA, VA_BUILTIN, UI_N, &cfg)) {
        g_cfg_va = cfg.va;
        g_cfg_tall = cfg.tall;
        g_cfg_ui = cfg.ui;
        g_cfg_wide = cfg.wide;
        g_va_n = cfg.va_n;
        memcpy(g_va, cfg.va_rects, (size_t)cfg.va_n * sizeof(g_va[0]));
        if (cfg.line_truncated) {
            plog("conf %s: WARNING overlong non-comment line (>511B) truncated", cfg.loaded_path);
        }
        plog("conf %s: va=%d tall=%d wide=%d ui=%d areas=%d",
             cfg.loaded_path, g_cfg_va, g_cfg_tall, g_cfg_wide, g_cfg_ui, g_va_n);
        return;
    }
    g_cfg_va = cfg.va;
    g_cfg_tall = cfg.tall;
    g_cfg_ui = cfg.ui;
    g_cfg_wide = cfg.wide;
    g_va_n = cfg.va_n;
    memcpy(g_va, cfg.va_rects, (size_t)cfg.va_n * sizeof(g_va[0]));
    plog("conf: none, defaults va=0 tall=640 ui=-1");
}
#define CLUSTER_UUID "C1057E12-A0D1-4E20-B0C0-1057E12A0D10"
#define CLUSTER_STREAM_UUID "D1057E12-A0D1-4E20-B0C0-1057E12A0D11"

EXPORT void *AirPlayCopyServerInfo(void *a, void *b, void *c, void *d);

static int g_log, g_alt, shm_init_early;
static int g_fd = -1;
static pthread_mutex_t g_lk = PTHREAD_MUTEX_INITIALIZER;
typedef int (*asprintf_t)(char **, const char *, ...);
static asprintf_t p_asprintf;

/* CFLite */
typedef void *(*cf_str_t)(void *, const char *, unsigned);
typedef void *(*cf_arrm_t)(void *, long, const void *);
typedef void *(*cf_arrmcopy_t)(void *, long, const void *);
typedef void  (*cf_arrapp_t)(void *, const void *);
typedef long  (*cf_arrcount_t)(const void *);
typedef void *(*cf_arrget_t)(const void *, long);
typedef void  (*cf_rel_t)(const void *);
typedef void *(*cf_ret_t)(const void *);
typedef void  (*cf_dictset_t)(void *, const void *, const void *);
typedef void *(*cf_dictm_t)(void *, long, const void *, const void *);
typedef void *(*cf_dictmcopy_t)(void *, long, const void *);
typedef int   (*cf_dictseti_t)(void *, const void *, int64_t);
typedef int64_t (*cf_dictgeti_t)(const void *, const void *, int *);
typedef void *(*cf_dictget_t)(const void *, const void *);
typedef unsigned long (*cf_typeid_t)(const void *);
typedef unsigned long (*cf_tid_t)(void);
static cf_str_t cf_str; static cf_arrm_t cf_arrm; static cf_arrmcopy_t cf_arrmcopy; static cf_arrapp_t cf_arrapp;
static cf_arrcount_t cf_arrcount; static cf_arrget_t cf_arrget; static cf_rel_t cf_rel; static cf_ret_t cf_ret;
static cf_dictset_t cf_dictset; static cf_dictm_t cf_dictm; static cf_dictmcopy_t cf_dictmcopy; static cf_dictseti_t cf_dictseti;
static cf_dictgeti_t cf_dictgeti; static cf_dictget_t cf_dictget; static cf_typeid_t cf_typeid; static cf_tid_t cf_arrtid, cf_dicttid;
static const void *arr_cb, *dkey_cb, *dval_cb;
static int cf_ready;

static void plog(const char *fmt, ...) {
    if (g_fd < 0) return;
    char buf[1024]; struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    int n = snprintf(buf, sizeof buf, "[%ld.%03ld] ", (long)ts.tv_sec, ts.tv_nsec / 1000000);
    va_list ap; va_start(ap, fmt); n += vsnprintf(buf + n, sizeof buf - n, fmt, ap); va_end(ap);
    if (n > (int)sizeof buf - 2) n = sizeof buf - 2;
    buf[n++] = '\n';
    pthread_mutex_lock(&g_lk); write(g_fd, buf, n); pthread_mutex_unlock(&g_lk);
}
static void plog_cf(const char *tag, const void *obj, size_t maxlen) {
    if (g_fd < 0) return;
    if (!obj) { plog("%s: (null)", tag); return; }
    char *s = NULL;
    if (p_asprintf && p_asprintf(&s, "%@", obj) >= 0 && s) {
        size_t l = strlen(s);
        plog("%s: (%u bytes)", tag, (unsigned)l);
        if (l > maxlen) l = maxlen;
        pthread_mutex_lock(&g_lk); write(g_fd, s, l); write(g_fd, "\n", 1); pthread_mutex_unlock(&g_lk);
        free(s);
    } else plog("%s: %p", tag, obj);
}

#define R(v, n) v = (void *)dlsym(RTLD_DEFAULT, n)
/* 原厂 libairplay.so 导出的 NEON 加速 ChaCha20-Poly1305 AEAD 完整验签解密函数 (0x6a1ec)：
 * r0=key(32B), r1=nonce_le(8B), r2=aad, r3=aad_len, [sp+0]=ct, [sp+4]=ct_len, [sp+8]=pt, [sp+12]=tag(16B) */
typedef int (*fn_cc_decrypt_all_64x64_t)(
    const uint8_t *, const uint8_t *, const void *, size_t,
    const void *, size_t, void *, const uint8_t *);
static fn_cc_decrypt_all_64x64_t p_cc_decrypt_all;
static int g_safe_mode;
#ifndef TOUAREG_VERSION
#define TOUAREG_VERSION "v25.0"
#endif

static void init_once(void) {
    struct stat st;
    g_safe_mode = (stat("/mnt/app/eso/bin/apps/cluster/safe_mode", &st) == 0 ||
                   stat("/tmp/vw_dio_safe_mode", &st) == 0);
    g_log = (stat("/tmp/cl_probe_on", &st) == 0);
    g_alt = g_safe_mode ? 0 : (stat("/tmp/cl_alt_on", &st) == 0);
    if (g_log || g_alt || g_safe_mode) {
        g_fd = open("/tmp/cl_probe.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
        if (g_fd >= 0) fchmod(g_fd, 0666);
    }
    p_asprintf = (asprintf_t)dlsym(RTLD_DEFAULT, "ASPrintF");
    p_cc_decrypt_all = (fn_cc_decrypt_all_64x64_t)dlsym(RTLD_DEFAULT, "chacha20_poly1305_decrypt_all_64x64");
    if (g_alt) shm_init_early = 1;
    plog("cl_alt %s loaded pid=%d uid=%d log=%d alt=%d safe=%d hw_aead=%d",
         TOUAREG_VERSION, getpid(), getuid(), g_log, g_alt, g_safe_mode, p_cc_decrypt_all != NULL);
}
static pthread_once_t g_once = PTHREAD_ONCE_INIT;
#define INIT() pthread_once(&g_once, init_once)
__attribute__((constructor)) static void ctor(void) { INIT(); }

static int cf_init(void) {
    if (cf_ready) return cf_ready > 0;
    R(cf_str, "CFStringCreateWithCString"); R(cf_arrm, "CFArrayCreateMutable"); R(cf_arrmcopy, "CFArrayCreateMutableCopy");
    R(cf_arrapp, "CFArrayAppendValue"); R(cf_arrcount, "CFArrayGetCount"); R(cf_arrget, "CFArrayGetValueAtIndex");
    R(cf_rel, "CFRelease"); R(cf_ret, "CFRetain"); R(cf_dictset, "CFDictionarySetValue"); R(cf_dictm, "CFDictionaryCreateMutable");
    R(cf_dictmcopy, "CFDictionaryCreateMutableCopy"); R(cf_dictseti, "CFDictionarySetInt64"); R(cf_dictgeti, "CFDictionaryGetInt64");
    R(cf_dictget, "CFDictionaryGetValue"); R(cf_typeid, "CFGetTypeID"); R(cf_arrtid, "CFArrayGetTypeID"); R(cf_dicttid, "CFDictionaryGetTypeID");
    R(arr_cb, "kCFLArrayCallBacksCFLTypes"); R(dkey_cb, "kCFLDictionaryKeyCallBacksCFLTypes"); R(dval_cb, "kCFLDictionaryValueCallBacksCFLTypes");
    cf_ready = (cf_str && cf_arrm && cf_arrmcopy && cf_arrapp && cf_arrcount && cf_arrget && cf_rel && cf_ret && cf_dictset && cf_dictm &&
                cf_dictmcopy && cf_dictseti && cf_dictgeti && cf_dictget && cf_typeid && cf_arrtid && cf_dicttid && arr_cb && dkey_cb && dval_cb) ? 1 : -1;
    plog("cf_init %s", cf_ready > 0 ? "ok" : "FAILED");
    return cf_ready > 0;
}

/* helpers */
static void *K(const char *s) { return cf_str(0, s, CFENC_UTF8); }
static void set_str(void *d, const char *k, const char *v) { void *kk = K(k), *vv = K(v); cf_dictset(d, kk, vv); cf_rel(vv); cf_rel(kk); }
static void set_i64(void *d, const char *k, int64_t v) { void *kk = K(k); cf_dictseti(d, kk, v); cf_rel(kk); }
static void set_obj(void *d, const char *k, void *v) { void *kk = K(k); cf_dictset(d, kk, v); cf_rel(kk); }
static void *get_obj(const void *d, const char *k) { void *kk = K(k); void *v = cf_dictget(d, kk); cf_rel(kk); return v; }
static int64_t get_i64(const void *d, const char *k) { void *kk = K(k); int e = 0; int64_t v = cf_dictgeti(d, kk, &e); cf_rel(kk); return v; }
static int is_arr(const void *o) { return o && cf_typeid(o) == cf_arrtid(); }
static int is_dict(const void *o) { return o && cf_typeid(o) == cf_dicttid(); }
static void arr_add_str(void *a, const char *s) { void *v = K(s); cf_arrapp(a, v); cf_rel(v); }
static void arr_add_obj(void *a, void *o) { cf_arrapp(a, o); cf_rel(o); }

static void *rect(int64_t x, int64_t y, int64_t w, int64_t h) {
    void *d = cf_dictm(0, 0, dkey_cb, dval_cb);
    set_i64(d, "originXPixels", x); set_i64(d, "originYPixels", y); set_i64(d, "widthPixels", w); set_i64(d, "heightPixels", h);
    return d;
}
static void *viewarea(int64_t sx, int64_t sy, int64_t sw, int64_t sh) {
    void *va = rect(0, 0, g_cl_w, g_cl_h);
    void *s = rect(sx, sy, sw, sh); set_obj(va, "safeArea", s); cf_rel(s);
    return va;
}
static void *stream_arr(void *uuidCF, const char *uuidStr) {
    void *a = cf_arrm(0, 1, arr_cb), *d = cf_dictm(0, 0, dkey_cb, dval_cb);
    set_i64(d, "originXPixels", 0); set_i64(d, "originYPixels", 0); set_i64(d, "zIndex", 0);
    if (uuidCF) set_obj(d, "uuid", uuidCF); else set_str(d, "uuid", uuidStr);
    arr_add_obj(a, d);
    return a;
}
static void *build_cluster(int night) {
    void *d = cf_dictm(0, 0, dkey_cb, dval_cb), *a;
    g_cl_h = g_cfg_tall; g_cl_w = g_cfg_wide; g_cl_x0 = (g_cl_w - CLUSTER_W) / 2;
    set_str(d, "name", "Instrument Cluster");
    set_i64(d, "type", 111);
    set_i64(d, "maxFPS", 30);
    set_i64(d, "widthPixels", g_cl_w); set_i64(d, "heightPixels", g_cl_h);
    /* keep the pixel pitch: physical size grows with the pixel size, so iOS keeps the same map scale */
    set_i64(d, "widthPhysical", (CLUSTER_PHYS_W * g_cl_w + CLUSTER_W / 2) / CLUSTER_W); set_i64(d, "heightPhysical", (CLUSTER_PHYS_H_STD * g_cl_h + CLUSTER_H_STD / 2) / CLUSTER_H_STD);
    set_str(d, "uid", CLUSTER_UUID); set_str(d, "uuid", CLUSTER_UUID);
    a = cf_arrm(0, 1, arr_cb); arr_add_str(a, "Instrument Cluster"); set_obj(d, "properties", a); cf_rel(a);
    a = cf_arrm(0, VA_N, arr_cb);
    for (int i = 0; i < VA_N; i++) {
        /* a safe area outside the frame makes the iPhone drop the whole CarPlay session: clamp */
        int x = g_va[i][0] + g_cl_x0, y = g_va[i][1], w = g_va[i][2], h = g_va[i][3];
        if (x < 0) x = 0; if (x > g_cl_w - 64) x = g_cl_w - 64;
        if (y < 0) y = 0; if (y > g_cl_h - 32) y = g_cl_h - 32;
        if (h <= 0) h = g_cl_h - y;
        if (w < 64) w = 64; if (x + w > g_cl_w) w = g_cl_w - x;
        if (h < 32) h = 32; if (y + h > g_cl_h) h = g_cl_h - y;
        arr_add_obj(a, viewarea(x, y, w, h));
    }
    set_obj(d, "viewAreas", a); cf_rel(a);
    set_i64(d, "initialViewArea", g_cfg_va);
    a = cf_arrm(0, 0, arr_cb); set_obj(d, "adjacentViewAreas", a); cf_rel(a);
    set_i64(d, "cornerMasks", 0); set_i64(d, "nightMode", night); set_i64(d, "limitedUI", 0);
    a = cf_arrm(0, 0, arr_cb); set_obj(d, "limitedUIElements", a); cf_rel(a);
    a = stream_arr(NULL, CLUSTER_STREAM_UUID); set_obj(d, "initialVideoStreams", a); cf_rel(a);
    return d;
}
static int modernize_main(void *m, int night) {
    void *uuid = get_obj(m, "uuid");
    if (!uuid) return -1;
    set_obj(m, "uid", uuid);
    set_i64(m, "cornerMasks", 0); set_i64(m, "nightMode", night); set_i64(m, "limitedUI", 0);
    void *a = cf_arrm(0, 0, arr_cb); set_obj(m, "limitedUIElements", a); cf_rel(a);
    a = stream_arr(uuid, NULL); set_obj(m, "initialVideoStreams", a); cf_rel(a);
    return 0;
}

/* ---------- session commands ---------- */
/* 实锤防崩溃加固（Issue #14 dio_manager 熄火/TearDown 产 core 排查）：
 *   原实现 g_session 为裸指针，TearDown 仅异步置 g_rx_stop=1 后即调 real() 销毁 session，
 *   此时后台 rx_thread 可能正持有旧 g_session 进入 AirPlayReceiverSessionSendCommand 引发 UAF。
 *   现引入 g_sess_lk + g_sess_inflight 引用计数 + shutting_down 标志，TearDown(full) 与进程析构
 *   均先置空 g_session 并等待所有在途 SendCommand 归零，杜绝自死锁与悬空指针崩溃。 */
static void *volatile g_session;
static volatile int g_rx_stop, g_rx_running;
static pthread_mutex_t g_sess_lk = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_sess_inflight = 0;
static volatile int g_shutting_down = 0;

static void *session_acquire(int require_rx) {
    pthread_mutex_lock(&g_sess_lk);
    void *sess = (g_shutting_down || (require_rx && g_rx_stop)) ? NULL : g_session;
    if (sess) g_sess_inflight++;
    pthread_mutex_unlock(&g_sess_lk);
    return sess;
}
static void session_release(void) {
    pthread_mutex_lock(&g_sess_lk);
    if (g_sess_inflight > 0) g_sess_inflight--;
    pthread_mutex_unlock(&g_sess_lk);
}
static void session_clear_and_drain(int max_wait_ms) {
    pthread_mutex_lock(&g_sess_lk);
    g_session = NULL;
    pthread_mutex_unlock(&g_sess_lk);
    for (int w = 0; w < max_wait_ms; w += 5) {
        pthread_mutex_lock(&g_sess_lk);
        int inf = g_sess_inflight;
        pthread_mutex_unlock(&g_sess_lk);
        if (inf <= 0) break;
        usleep(5000);
    }
}

typedef int (*fn_sendcmd_t)(void *, void *, void *, void *);
static void cmd_done(int status, void *resp, void *ctx) { (void)resp; plog("cmd '%s' completion status=%d", (const char *)ctx, status); }
static int send_cmd_ex(const char *type, const char *url, const char *ik1, int64_t iv1, const char *ik2, int64_t iv2, int adj_empty) {
    static fn_sendcmd_t sc; if (!sc) sc = (fn_sendcmd_t)dlsym(RTLD_DEFAULT, "AirPlayReceiverSessionSendCommand");
    if (!sc || cf_ready <= 0) return -1;
    void *sess = session_acquire(1);
    if (!sess) return -1;
    void *cmd = cf_dictm(0, 0, dkey_cb, dval_cb), *p = cf_dictm(0, 0, dkey_cb, dval_cb);
    set_str(cmd, "type", type);
    set_str(p, "uuid", CLUSTER_UUID);
    if (url) set_str(p, "url", url);
    if (ik1) set_i64(p, ik1, iv1);
    if (ik2) set_i64(p, ik2, iv2);
    if (adj_empty) { void *a = cf_arrm(0, 0, arr_cb); set_obj(p, "adjacentViewAreas", a); cf_rel(a); }
    set_obj(cmd, "params", p); cf_rel(p);
    int rc = sc(sess, cmd, (void *)cmd_done, (void *)type);
    cf_rel(cmd);
    session_release();
    plog("cmd '%s' sent rc=%d%s%s", type, rc, url ? " url=" : "", url ? url : "");
    return rc;
}
static int send_cmd(const char *type, const char *url) { return send_cmd_ex(type, url, NULL, 0, NULL, 0, 0); }
/* night mode: HU (dio_manager) calls AirPlayReceiverSessionSetNightMode(session, bool) which only targets the main
 * display; mirror the same value to the cluster display (params uuid + CFBoolean nightMode). */
static volatile int g_night = -1;
static int send_cluster_night(int night) {
    static fn_sendcmd_t sc; if (!sc) sc = (fn_sendcmd_t)dlsym(RTLD_DEFAULT, "AirPlayReceiverSessionSendCommand");
    void **bt = (void **)dlsym(RTLD_DEFAULT, "kCFLBooleanTrue"), **bf = (void **)dlsym(RTLD_DEFAULT, "kCFLBooleanFalse");
    if (!sc || !bt || !bf || cf_ready <= 0 || night < 0) return -1;
    void *sess = session_acquire(0);
    if (!sess) return -1;
    void *cmd = cf_dictm(0, 0, dkey_cb, dval_cb), *p = cf_dictm(0, 0, dkey_cb, dval_cb);
    set_str(cmd, "type", "setNightMode");
    set_str(p, "uuid", CLUSTER_UUID);
    set_obj(p, "nightMode", night ? *bt : *bf);
    set_obj(cmd, "params", p); cf_rel(p);
    int rc = sc(sess, cmd, (void *)cmd_done, (void *)"setNightMode(cluster)");
    cf_rel(cmd);
    session_release();
    plog("cluster setNightMode %d rc=%d", night, rc);
    return rc;
}
/* v22.0: Siri short-press fallback command over AirPlay control channel (buttonDown=1 -> buttonUp=2) */
static int send_siri_tap(void) {
    static fn_sendcmd_t sc; if (!sc) sc = (fn_sendcmd_t)dlsym(RTLD_DEFAULT, "AirPlayReceiverSessionSendCommand");
    if (!sc || cf_ready <= 0) return -1;
    int rc1 = -1, rc2 = -1;
    for (int step = 0; step < 2; step++) {
        void *sess = session_acquire(1);
        if (!sess) break;
        void *cmd = cf_dictm(0, 0, dkey_cb, dval_cb), *p = cf_dictm(0, 0, dkey_cb, dval_cb);
        set_str(cmd, "type", "requestSiri");
        set_i64(p, "siriAction", step == 0 ? 1 : 2);
        set_obj(cmd, "params", p); cf_rel(p);
        int rc = sc(sess, cmd, (void *)cmd_done, (void *)(step == 0 ? "requestSiri(down)" : "requestSiri(up)"));
        cf_rel(cmd);
        session_release();
        if (step == 0) {
            rc1 = rc;
            if (g_shutting_down || g_rx_stop) break;
            usleep(120000);
        } else {
            rc2 = rc;
        }
    }
    plog("cmd 'siri' tap sent rc1=%d rc2=%d", rc1, rc2);
    return (rc1 == 0 && rc2 == 0) ? 0 : -1;
}
static char g_cluster_url[512];      /* from the phone's suggestUI (AMap sends none) */
static pthread_mutex_t g_url_lk = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_ui = -1;        /* runtime override ("ui N" command), else g_cfg_ui */
static volatile int g_suggest_ui_seq; /* incremented on PlatformControl 'suggestUI' to re-assert showUI from rx_thread */
static void copy_cluster_url(char *out, size_t cap) {
    int u = g_ui >= 0 ? g_ui : g_cfg_ui;
    if (u >= 0 && u < UI_N) {
        snprintf(out, cap, "%s", UI_URLS[u]);
        return;
    }
    pthread_mutex_lock(&g_url_lk);
    snprintf(out, cap, "%s", g_cluster_url[0] ? g_cluster_url : UI_URLS[0]);
    pthread_mutex_unlock(&g_url_lk);
}
static int send_show_ui(void) {
    char url[sizeof g_cluster_url];
    copy_cluster_url(url, sizeof url);
    return send_cmd("showUI", url);
}
extern void cl_wired_on_teardown(void);
/* v15: one-line status for quick checks: cat /tmp/cl_status */
static volatile int st_info, st_ctl, st_s111, st_rx, st_ui; static volatile unsigned long st_frames, st_idr;
static void write_status(const char *ev) {
    char b[256]; struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    int n = snprintf(b, sizeof b, "t=%ld ev=%s info=%d ctl=%d s111=%d rx=%d frames=%lu idr=%lu ui=%d h=%d va=%d url=%d\n",
                     (long)ts.tv_sec, ev, st_info, st_ctl, st_s111, st_rx, st_frames, st_idr, st_ui, g_cl_h, g_cfg_va,
                     g_ui >= 0 ? g_ui : g_cfg_ui);
    int fd = open("/tmp/cl_status", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) { (void)fchmod(fd, 0666); (void)write(fd, b, n); close(fd); }
}

/* ---------- crypto (v21.1: dynamic HomeKit pairing capture across CN Touareg P-series firmwares) ---------- */
typedef int (*fn_pderive_t)(void *, const void *, size_t, const void *, size_t, size_t, uint8_t *);
typedef int (*fn_sethk_t)(void *, void *);
static void hex16(char *o, const uint8_t *b) {
    static const char hx[] = "0123456789abcdef";
    for (int i = 0; i < 16; i++) {
        o[2 * i]     = hx[(b[i] >> 4) & 0xFu];
        o[2 * i + 1] = hx[b[i] & 0xFu];
    }
    o[32] = '\0';
}
static uint8_t g_ckey[32]; static int g_have_ckey;
static void *volatile g_pairing_sess;
static void *volatile g_pairing_obj;
static void *resolve(const char *name);
EXPORT int AirPlayReceiverSessionSetHomeKitSecurityContext(void *session, void *pairing);

/* Fallback only if libairplay invokes SetHomeKitSecurityContext internally (bypassing PLT):
 * walk the real symbol's instructions (Thumb-2 or ARM32) to extract the exact struct offset safely. */
static int probe_pairing_offset(void) {
    void *fn = resolve("AirPlayReceiverSessionSetHomeKitSecurityContext");
    if (!fn || fn == (void *)AirPlayReceiverSessionSetHomeKitSecurityContext) return -1;
    uintptr_t addr = (uintptr_t)fn;
    if (addr & 1u) {
        const uint16_t *p = (const uint16_t *)(addr & ~(uintptr_t)1u);
        for (int i = 0; i < 24; ) {
            uint16_t hw1 = p[i];
            if ((hw1 >> 11) >= 0x1Du) {
                if (i + 1 >= 24) break;
                /* 32-bit Thumb-2 instruction: STR.W Rt, [Rn, #imm12] (Rn = r0..r12) */
                if ((hw1 & 0xfff0u) == 0xf8c0u && (hw1 & 0x000fu) <= 12u) {
                    unsigned off = p[i + 1] & 0x0fffu;
                    if (off >= 0x100u && off <= 0x0ff0u && (off & 3u) == 0u) return (int)off;
                }
                i += 2;
            } else {
                /* Stop at function return (POP {..., pc} or BX LR) */
                if ((hw1 & 0xff00u) == 0xbd00u || hw1 == 0x4770u) break;
                i += 1;
            }
        }
    } else if ((addr & 3u) == 0u) {
        const uint32_t *p = (const uint32_t *)addr;
        for (int i = 0; i < 16; i++) {
            uint32_t insn = p[i];
            /* ARM32: STR Rt, [Rn, #+imm12] (Rn = r0..r12) */
            if ((insn & 0x0ff00000u) == 0x05800000u && ((insn >> 16) & 0xfu) <= 12u) {
                unsigned off = insn & 0x0fffu;
                if (off >= 0x100u && off <= 0x0ff0u && (off & 3u) == 0u) return (int)off;
            }
            if (insn == 0xe12fff1eu || (insn & 0x0fff8000u) == 0x08bd8000u) break;
        }
    }
    return -1;
}

static int derive_keys(void *session, int64_t connID) {
    g_have_ckey = 0;
    void *pairing = NULL;
    const char *src = "none";
    if (session && g_pairing_sess == session && g_pairing_obj) {
        pairing = g_pairing_obj;
        src = "hook";
    } else if (session) {
        int off = probe_pairing_offset();
        if (off > 0) {
            pairing = *(void **)((uint8_t *)session + off);
            src = "probed";
            plog("crypto: SetHomeKitSecurityContext hook missed, probed offset=0x%x", off);
        }
    }
    fn_pderive_t pd = (fn_pderive_t)dlsym(RTLD_DEFAULT, "PairingSessionDeriveKey");
    plog("crypto: pairing=%p (%s) derive=%p connID=%llu", pairing, src, (void *)pd, (unsigned long long)connID);
    if (pairing && pd) {
        char salt[64]; int sl = snprintf(salt, sizeof salt, "DataStream-Salt%llu", (unsigned long long)connID);
        static const char info[] = "DataStream-Output-Encryption-Key";
        int r = pd(pairing, salt, sl, info, sizeof info - 1, 32, g_ckey);
        char a[33]; hex16(a, g_ckey);
        plog("crypto: chacha key r=%d prefix=%.8s...", r, a);
        if (r == 0) g_have_ckey = 1;
    } else {
        plog("crypto: pairing unavailable on this libairplay, skipping cluster stream");
    }
    return g_have_ckey ? 0 : -1;
}

/* ---------- shared memory ring for the cluster renderer (100% ABI 兼容尾部 V2 扩展区) ---------- */
#define SHM_NAME  CLUSTER_SHM_NAME
#define SHM_MAGIC CLUSTER_SHM_MAGIC
#define SHM_RING  CLUSTER_RING_SIZE
typedef cluster_h264_shm_t h264_shm_t;
static h264_shm_t *g_shm;
static void shm_init(void) {
    if (g_shm) return;
    int fd = shm_open(SHM_NAME, O_RDWR | O_CREAT, 0666);
    if (fd < 0) { plog("shm: open errno=%d", errno); return; }
    fchmod(fd, 0666);
    if (ftruncate(fd, (off_t)sizeof(h264_shm_t)) < 0) {
        plog("shm: ftruncate errno=%d, aborting", errno);
        close(fd);
        return;
    }
    struct stat st;
    memset(&st, 0, sizeof(st));
    if (fstat(fd, &st) != 0 || st.st_size < (off_t)sizeof(h264_shm_t)) {
        plog("shm: fstat size=%lld < %u, aborting", (long long)st.st_size, (unsigned)sizeof(h264_shm_t));
        close(fd);
        return;
    }
    void *p = mmap(NULL, sizeof(h264_shm_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) { plog("shm: mmap errno=%d", errno); return; }
    g_shm = (h264_shm_t *)p;
    g_shm->magic = SHM_MAGIC;
    /* 重连附着既有 SHM 时 total_bytes 可能高达数亿，必须先对齐 write_begin 再发布 ext_magic，防止无符号下溢误报 overrun */
    g_shm->write_begin = g_shm->total_bytes;
    g_shm->reserved[0] = 0u;
    g_shm->reserved[1] = 0u;
    __sync_synchronize();
    g_shm->ext_magic = CLUSTER_SHM_EXT_MAGIC;
    plog("shm: ready %s (wp=%u total=%u ext_v2=1)", SHM_NAME, g_shm->write_pos, g_shm->total_bytes);
}
static void shm_write(const uint8_t *d, uint32_t n) {
    if (!g_shm || !n || n >= SHM_RING) return;
    /* 先写 write_begin 宣告即将覆盖区间再 memcpy 入环，最后提交 total_bytes；彻底消灭高码率 IDR 写中覆盖逃逸 */
    uint32_t total = g_shm->total_bytes;
    uint32_t next_total = total + n;
    uint32_t wp = total & (SHM_RING - 1u);
    uint32_t first = SHM_RING - wp;
    g_shm->write_begin = next_total;
    __sync_synchronize();
    if (n <= first) memcpy(g_shm->ring + wp, d, n);
    else { memcpy(g_shm->ring + wp, d, first); memcpy(g_shm->ring, d + first, n - first); }
    __sync_synchronize();
    g_shm->write_pos = (wp + n) & (SHM_RING - 1u);
    __sync_synchronize();
    g_shm->total_bytes = next_total;
}

/* ---------- stream 111 receiver ---------- */
static int g_lsock = -1, g_port;
/* rx state (g_rx_stop / g_rx_running declared above session_acquire) */
static volatile long long g_last_rx_ms;   /* CLOCK_MONOTONIC ms of the last packet on stream 111 (keep-alive hold) */
static long long mono_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static pthread_mutex_t g_rx_lk = PTHREAD_MUTEX_INITIALIZER;
static int read_exact_timed(int fd, uint8_t *p, size_t n, const char *what, int *err_out) {
    long long stall_start = 0, last_warn = 0;
    while (n) {
        struct pollfd pf = { fd, POLLIN, 0 };
        int r = poll(&pf, 1, 100);
        if (g_rx_stop || g_shutting_down) { if (err_out) *err_out = -2; return -1; }
        if (r == 0) {
            long long nm = mono_ms();
            if (!stall_start) stall_start = nm;
            if (nm - stall_start >= 2000 && nm - last_warn >= 2000) {
                last_warn = nm;
                plog("rx: stall %lldms mid-%s rem=%u", nm - stall_start, what, (unsigned)n);
            }
            /* 仅在已收包头后的半包持续 30s 彻底无字节（TCP 假死）才退出防永久挂死，绝不误杀正常静默与短暂弱网抖动 */
            if (nm - stall_start >= 30000) {
                plog("rx: fatal mid-%s stall >=30s rem=%u, aborting dead socket", what, (unsigned)n);
                if (err_out) *err_out = ETIMEDOUT;
                return -1;
            }
            continue;
        }
        if (r < 0) {
            if (errno == EINTR) continue;
            if (err_out) *err_out = errno;
            return -1;
        }
        ssize_t k = read(fd, p, n);
        if (k == 0) { if (err_out) *err_out = 0; return -1; }
        if (k < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            if (err_out) *err_out = errno;
            return -1;
        }
        p += k; n -= (size_t)k;
        stall_start = 0;
    }
    return 0;
}
/* 包边界非阻塞轮询读 128B 包头：返回 0=读满完整包头，1=timeout_ms 内无包（安全回到循环执行命令/心跳），-1=断开或停止 */
static int read_hdr_poll(int fd, uint8_t *hdr, int timeout_ms, int *err_out) {
    struct pollfd pf = { fd, POLLIN, 0 };
    int r = poll(&pf, 1, timeout_ms);
    if (g_rx_stop) { if (err_out) *err_out = -2; return -1; }
    if (r == 0) return 1;
    if (r < 0) {
        if (errno == EINTR) return 1;
        if (err_out) *err_out = errno;
        return -1;
    }
    ssize_t k = read(fd, hdr, 128);
    if (k == 0) { if (err_out) *err_out = 0; return -1; }
    if (k < 0) {
        if (errno == EINTR || errno == EAGAIN) return 1;
        if (err_out) *err_out = errno;
        return -1;
    }
    if (k < 128) return read_exact_timed(fd, hdr + k, (size_t)(128 - k), "hdr_rest", err_out);
    return 0;
}
static void *rx_thread(void *arg) {
    int ls = (int)(long)arg, fd = -1;
    uint8_t *body = NULL, *pt = NULL, *ab = NULL;
    size_t cap = 0, ptcap = 0, abcap = 0;
    plog("rx: waiting for phone on port %d", g_port);
    for (int i = 0; i < 120 && !g_rx_stop; i++) {
        struct pollfd pf = { ls, POLLIN, 0 };
        if (poll(&pf, 1, 500) > 0) { fd = accept(ls, NULL, NULL); break; }
    }
    if (fd < 0) { plog("rx: no connection"); st_rx = -1; write_status("rx_timeout"); goto out; }
    plog("rx: phone connected fd=%d chacha=%d", fd, g_have_ckey);
    st_rx = 1; st_frames = 0; st_idr = 0; st_ui = 0; write_status("rx_connected");
    shm_init();
    uint32_t shm_hb = 1;
    if (g_shm) g_shm->flags = (shm_hb << 8) | CLUSTER_SHM_FLAG_ACTIVE | CLUSTER_SHM_FLAG_EXT_V2;
    uint8_t hdr[128];
    uint8_t ps[512]; size_t psn = 0; int lensz = 4;
    unsigned long frames = 0, bytes = 0, idr = 0, badnal = 0, cfg = 0, opc[256] = {0}, small0 = 0; uint64_t nonce = 0;
    int aead_boot_fails = 0, use_hw_aead = (p_cc_decrypt_all != NULL);
    static const uint8_t sc[4] = {0, 0, 0, 1};
    /* 原厂 libairplay.so (CNvMediaVideoDecoderBase::decodeDirect 0xba3ec / 0xef2a0) 帧尾 12B 双哨兵：
     * Access Unit Delimiter (00 00 00 01 09 e0) + Flush Sentinel (00 00 00 01 12 ff)，令 libnvparser 当包立即吐帧 */
    static const uint8_t au_tail[12] = { 0,0,0,1,0x09,0xe0, 0,0,0,1,0x12,0xff };
    struct timespec t0, t; clock_gettime(CLOCK_MONOTONIC, &t0); time_t lastrep = t0.tv_sec;
    int kf1 = 0, kf2 = 0, ui_sent = 0, cmd_seen = 0, kf_retry = 0; time_t last_cmd_mtime = 0, last_status = 0;
    int seen_sui = g_suggest_ui_seq; long long sui_due_ms = 0;
    long long last_cmd_poll_ms = 0; char last_cb[64] = "";
    int wait_idr = 0; long long kf_req_ms = 0, last_idr_ms = 0, wait_since_ms = 0;
    long long last_idle_log_ms = 0;
    const char *end_reason = "stop";
    int end_err = 0;
    g_last_rx_ms = mono_ms();
    while (!g_rx_stop) {
        int hrc = read_hdr_poll(fd, hdr, 200, &end_err);
        if (hrc < 0) {
            end_reason = (end_err == -2) ? "stop" : (end_err == 0 ? "eof" : "hdr_err");
            break;
        }
        if (hrc == 0) {
            uint32_t bs = hdr[0] | hdr[1] << 8 | hdr[2] << 16 | (uint32_t)hdr[3] << 24;
            unsigned op = hdr[4];
            if (bs > 4u << 20) { plog("rx: bodySize %u too big, abort", bs); end_reason = "oversize"; break; }
            if (bs > 0 && cl_buf_grow(&body, &cap, bs) != 0) {
                plog("rx: body OOM (%u bytes), abort", bs);
                end_reason = "oom";
                break;
            }
            if (bs && read_exact_timed(fd, body, bs, "body", &end_err)) {
                end_reason = (end_err == -2) ? "stop" : (end_err == 0 ? "body_eof" : (end_err == ETIMEDOUT ? "body_stall" : "body_err"));
                break;
            }
            bytes += bs; opc[op & 255]++;
            last_idle_log_ms = 0;
            /* v21.1+: 逐包刷新心跳并保持 CLUSTER_SHM_FLAG_EXT_V2 (bit 1) 不被覆写 */
            clock_gettime(CLOCK_MONOTONIC, &t);
            g_last_rx_ms = (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
            if (g_shm) {
                shm_hb = (shm_hb + 1u) & 0x00ffffffu;
                if (shm_hb == 0u) shm_hb = 1u;
                g_shm->flags = (shm_hb << 8) | CLUSTER_SHM_FLAG_ACTIVE | CLUSTER_SHM_FLAG_EXT_V2;
            }
            if ((op != 0 && op != 5 && opc[op] <= 5) || (op == 0 && bs <= 16 && ++small0 <= 5))
                plog("rx: op=%u body=%u hdr=%02x%02x%02x%02x %02x%02x%02x%02x %02x%02x%02x%02x", op, bs, hdr[4],hdr[5],hdr[6],hdr[7],hdr[8],hdr[9],hdr[10],hdr[11],hdr[12],hdr[13],hdr[14],hdr[15]);
            if (op == 1 && bs >= 7) {           /* avcC: keep SPS/PPS as Annex-B */
                cfg++; lensz = (body[4] & 3) + 1; psn = 0;
                size_t p = 5; int ns = body[p++] & 0x1f;
                for (int k = 0; k < ns && p + 2 <= bs; k++) { int n = body[p] << 8 | body[p + 1]; p += 2; if (p + n <= bs && psn + 4 + n <= sizeof ps) { memcpy(ps + psn, sc, 4); memcpy(ps + psn + 4, body + p, n); psn += 4 + n; } p += n; }
                if (p < bs) { int np = body[p++]; for (int k = 0; k < np && p + 2 <= bs; k++) { int n = body[p] << 8 | body[p + 1]; p += 2; if (p + n <= bs && psn + 4 + n <= sizeof ps) { memcpy(ps + psn, sc, 4); memcpy(ps + psn + 4, body + p, n); psn += 4 + n; } p += n; } }
                if (cfg <= 3) plog("rx: avcC lensz=%d ps=%u bytes", lensz, (unsigned)psn);
            } else if (op == 0 && bs == 16 && g_have_ckey) {
                /* v21.1: 0-byte encrypted frame with 16-byte AEAD tag still consumes a ChaCha20 nonce */
                nonce++;
            } else if (op == 0 && bs > 16 && g_have_ckey) {
                uint32_t n = bs - 16;
                uint64_t cur_nonce = nonce++;
                int aead_rc = 0;
                int mem_ok = (cl_buf_grow(&pt, &ptcap, n) == 0);
                if (mem_ok) {
                    if (use_hw_aead && p_cc_decrypt_all) {
                        uint8_t nbuf[8];
                        for (int ni = 0; ni < 8; ni++) nbuf[ni] = (uint8_t)(cur_nonce >> (ni * 8));
                        /* 独立明文输出缓冲 pt，绝不原地覆写密文 body，防止回退路径二次 XOR 破坏明文 */
                        aead_rc = p_cc_decrypt_all(g_ckey, nbuf, hdr, 128, body, n, pt, body + n);
                        if (aead_rc != 0 && frames < 3 && ++aead_boot_fails >= 3) {
                            plog("rx: hw_aead startup mismatch (%d), falling back to stream chacha", aead_rc);
                            use_hw_aead = 0;
                            memcpy(pt, body, n);
                            cc_aead_decrypt(g_ckey, cur_nonce, pt, n);
                            aead_rc = 0;
                        }
                    } else {
                        memcpy(pt, body, n);
                        cc_aead_decrypt(g_ckey, cur_nonce, pt, n);
                    }
                }
                frames++;
                /* 共享安全拆包核心（cl_nal_pack.h）：无溢出减法判界 + 逐 NAL 动态扩容 + 头部预留 psn + 尾追加 au_tail */
                size_t p = 0, w = psn;
                int isidr = 0;
                int good = (mem_ok && aead_rc == 0)
                               ? cl_avcc_to_annexb(pt, n, lensz, psn, au_tail, sizeof(au_tail),
                                                   &ab, &abcap, &w, &isidr, &p)
                               : 0;
                int emit_frame = 0;
                {
                    struct timespec tn; clock_gettime(CLOCK_MONOTONIC, &tn);
                    long long nm = (long long)tn.tv_sec * 1000 + tn.tv_nsec / 1000000;
                    if (!last_idr_ms) last_idr_ms = nm;
                    if (!good) {
                        badnal++; if (badnal <= 3 || badnal % 100 == 0) plog("rx: bad AEAD/NAL frame %lu (aead_rc=%d p=%u n=%u mem_ok=%d)", frames, aead_rc, (unsigned)p, (unsigned)n, mem_ok);
                        if (!wait_idr) { wait_idr = 1; wait_since_ms = nm; plog("rx: frame dropped -> holding the picture until a key frame"); }
                    }
                    if (wait_idr && !isidr && nm - kf_req_ms >= 2000) { kf_req_ms = nm; send_cmd("forceKeyFrame", NULL); }
                    /* 120s 温和周期 IDR 兜底（搭配 SHM write_begin 精准 overrun 即时请求 IDR） */
                    else if (!wait_idr && nm - last_idr_ms >= 120000 && nm - kf_req_ms >= 30000) {
                        kf_req_ms = nm;
                        send_cmd("forceKeyFrame", NULL);
                    }
                    /* 绝不使用 continue 跳出循环，确保尾部 /tmp/cl_alt_cmd（idr/wake 2）与状态心跳持续响应 */
                    if (good && (!wait_idr || isidr)) {
                        const uint8_t *out_ptr = (isidr && psn) ? ab : (ab + psn);
                        size_t out_len = (isidr && psn) ? w : (w - psn);
                        if (out_len >= SHM_RING) {
                            plog("rx: frame too large for SHM (%u >= %u), waiting for IDR", (unsigned)out_len, (unsigned)SHM_RING);
                            if (!wait_idr) { wait_idr = 1; wait_since_ms = nm; }
                        } else {
                            if (wait_idr) { wait_idr = 0; plog("rx: key frame after %lld ms, picture resumes", nm - wait_since_ms); }
                            if (isidr) last_idr_ms = nm;
                            emit_frame = 1;
                            (void)out_ptr;
                        }
                    }
                }
                if (emit_frame) {
                    long long shm_t0 = mono_ms();
                    const uint8_t *out_ptr = ab + psn;
                    size_t out_len = w - psn;
                    if (isidr) {
                        idr++; st_idr = idr;
                        if (psn) {
                            memcpy(ab, ps, psn);
                            out_ptr = ab;
                            out_len = w;
                        }
                        if (idr <= 5 || idr % 20 == 0) plog("rx: IDR #%lu at frame %lu", idr, frames);
                    }
                    shm_write(out_ptr, (uint32_t)out_len);
                    long long shm_dt = mono_ms() - shm_t0;
                    if (shm_dt >= 25) plog("rx: slow shm_write %lldms (frame=%lu bytes=%u)", shm_dt, frames, (unsigned)out_len);
                }
            }
            clock_gettime(CLOCK_MONOTONIC, &t);
            g_last_rx_ms = (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
        } else {
            /* 包边界静默等待：不刷新 g_last_rx_ms 与 shm 心跳，保留真断链检测，但持续执行命令轮询并每 2s 打诊断心跳 */
            clock_gettime(CLOCK_MONOTONIC, &t);
            long long nm = (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
            long long silent_ms = nm - g_last_rx_ms;
            if (silent_ms >= 2000 && nm - last_idle_log_ms >= 2000) {
                last_idle_log_ms = nm;
                plog("rx: idle %lldms waiting hdr (frames=%lu idr=%lu shm_total=%u op0=%lu op5=%lu)",
                     silent_ms, frames, idr, g_shm ? g_shm->total_bytes : 0, opc[0], opc[5]);
            }
        }
        long el = t.tv_sec - t0.tv_sec;
        st_frames = frames;
        if (!ui_sent && idr > 0) {
            send_show_ui();
            send_cluster_night(g_night < 0 ? 0 : g_night);
            send_cmd_ex("updateViewArea", NULL, "viewAreaIndex", g_cfg_va, "animationDurationMillis", 0, 1);
            ui_sent = 1; st_ui = 1; write_status("ui_sent");
        }
        /* v15: frames but no key frame yet (decoder cannot start): ask again at 3 s, 6 s, 9 s - never more
         * (a forceKeyFrame flood made the phone stop sending frames in v8/v9) */
        if (idr == 0 && kf_retry < 3 && el >= 3 * (kf_retry + 1)) {
            kf_retry++; plog("rx: no IDR after %lds (frames=%lu), forceKeyFrame #%d", el, frames, kf_retry);
            send_cmd("forceKeyFrame", NULL);
        }
        if (t.tv_sec - last_status >= 2) { last_status = t.tv_sec; write_status(hrc == 1 ? "rx_idle" : "rx"); }
        (void)kf1; (void)kf2;
        /* command file: written by root / the HMI plug-in, never deleted by us (uid 1037 cannot).
         * v19.2: polled every 100 ms and acted on when its content or mtime changes (writers add "#<seq>" so repeated
         * commands differ); v24.2: runs even during packet silence so watchdog 'wake 2' actually fires. */
        long long now_ms = (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
        if (ui_sent) {
            int cur_sui = g_suggest_ui_seq;
            if (cur_sui != seen_sui) {
                seen_sui = cur_sui;
                sui_due_ms = now_ms + 180;
            }
            if (sui_due_ms > 0 && now_ms >= sui_due_ms) {
                sui_due_ms = 0;
                plog("suggestUI follow-up: re-assert showUI + updateViewArea(%d)", g_cfg_va);
                send_show_ui();
                send_cmd_ex("updateViewArea", NULL, "viewAreaIndex", g_cfg_va, "animationDurationMillis", 0, 1);
            }
        }
        if (now_ms - last_cmd_poll_ms >= 100) {
            struct stat st; last_cmd_poll_ms = now_ms;
            char cb[64] = "";
            if (stat("/tmp/cl_alt_cmd", &st) == 0) {
                int cf = open("/tmp/cl_alt_cmd", O_RDONLY);
                if (cf >= 0) { int k = read(cf, cb, sizeof cb - 1); if (k > 0) cb[k] = 0; close(cf); }
            }
            if (cb[0] && (st.st_mtime != last_cmd_mtime || strcmp(cb, last_cb))) {
                int first = (last_cmd_mtime == 0 && cmd_seen == 0);
                last_cmd_mtime = st.st_mtime; cmd_seen = 1;
                strncpy(last_cb, cb, sizeof last_cb - 1);
                if (first && el < 2) { plog("cmd file present at start, ignoring: %s", cb); }
                else {
                    int raw_n = 1; char w[16] = ""; int has_n = (sscanf(cb, "%15s %d", w, &raw_n) >= 2);
                    int n = raw_n < 1 ? 1 : (raw_n > 10 ? 10 : raw_n);
                    long long cmd_t0 = mono_ms();
                    plog("cmd file: %s %d", w, has_n ? raw_n : 1);
                    if (!strcmp(w, "idr")) send_cmd("forceKeyFrame", NULL);
                    else if (!strcmp(w, "va")) {      /* "va N": switch safe-area preset live */
                        int v = 0; sscanf(cb, "%*s %d", &v);
                        if (v >= 0 && v < VA_N) { g_cfg_va = v; send_cmd_ex("updateViewArea", NULL, "viewAreaIndex", v, "animationDurationMillis", 0, 1); write_status("va"); }
                    } else if (!strcmp(w, "ui")) {    /* "ui N": switch cluster scene URL live (-1 = suggested/default) */
                        int v = -1; sscanf(cb, "%*s %d", &v);
                        g_ui = (v >= 0 && v < UI_N) ? v : -1;
                        send_show_ui(); write_status("ui");
                    } else if (!strcmp(w, "wake")) {  /* "wake 1": showUI+va; "wake 2": showUI+va+zoom nudge for frozen AMap */
                        send_show_ui();
                        send_cmd_ex("updateViewArea", NULL, "viewAreaIndex", g_cfg_va, "animationDurationMillis", 0, 1);
                        if (raw_n >= 2) {
                            usleep(50000);
                            send_cmd_ex("changeMapZoomLevel", NULL, "zoomDirection", 0, NULL, 0, 0);
                            usleep(60000);
                            send_cmd_ex("changeMapZoomLevel", NULL, "zoomDirection", 1, NULL, 0, 0);
                        }
                        send_cmd("forceKeyFrame", NULL);
                        write_status("wake");
                    }
                    else if (!strcmp(w, "zoomin") || !strcmp(w, "zoomout"))
                        for (int z = 0; z < n; z++) {   /* v19.2: no 300 ms stall of this receive loop per step */
                            if (z) usleep(60000);
                            send_cmd_ex("changeMapZoomLevel", NULL, "zoomDirection", w[4] == 'i' ? 0 : 1, NULL, 0, 0);
                        }
                    else if (!strcmp(w, "siri")) {
                        send_siri_tap();
                    }
                    long long cmd_dt = mono_ms() - cmd_t0;
                    if (cmd_dt >= 250) plog("cmd file: %s took %lldms", w, cmd_dt);
                }
            }
        }
        if (t.tv_sec - lastrep >= 10) {
            lastrep = t.tv_sec;
            plog("rx: %lds frames=%lu idr=%lu badnal=%lu bytes=%lu shm_total=%u op0=%lu op1=%lu op2=%lu op3=%lu op4=%lu op5=%lu other=%lu small0=%lu", el, frames, idr, badnal, bytes, g_shm ? g_shm->total_bytes : 0, opc[0], opc[1], opc[2], opc[3], opc[4], opc[5], bytes ? 0UL : 0UL, small0);
        }
    }
    plog("rx: ended (%s err=%d) frames=%lu idr=%lu badnal=%lu", end_reason, end_err, frames, idr, badnal);
    st_rx = 0; write_status("rx_ended");
    if (g_shm) g_shm->flags = 0u;
    close(fd);
out:
    free(body); free(pt); free(ab);
    /* 先在锁内摘除 g_lsock 再 close，杜绝与 rx_stop() 中的 shutdown(g_lsock) 竞态 */
    pthread_mutex_lock(&g_rx_lk);
    if (g_lsock == ls) g_lsock = -1;
    g_rx_running = 0;
    pthread_mutex_unlock(&g_rx_lk);
    close(ls);
    return NULL;
}
static void rx_stop(const char *why) {
    pthread_mutex_lock(&g_rx_lk);
    int running = g_rx_running;
    int ls = g_lsock;
    if (running) g_rx_stop = 1;
    if (ls >= 0) shutdown(ls, SHUT_RDWR);
    pthread_mutex_unlock(&g_rx_lk);
    if (running) plog("rx: stop (%s)", why);
}
static int rx_start(void) {
    rx_stop("restart");
    for (int i = 0; i < 40 && g_rx_running; i++) usleep(50000);
    if (g_rx_running) { plog("rx: old receiver still running"); return -1; }
    int s = socket(AF_INET6, SOCK_STREAM, 0);
    if (s < 0) { plog("rx: socket errno=%d", errno); return -1; }
    int on = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    /* head unit pf only passes fixed ports on carplay0/bcm0; 6030 is stock 110, 7000 is RTSP;
     * 避开 7100/6001 保留给其他本机服务，优先用 6200 / 6100 / 5010 / 6000 */
    static const int ports[] = { 6200, 6100, 5010, 6000 };
    struct sockaddr_in6 a; int bound = 0;
    for (unsigned i = 0; i < sizeof ports / sizeof ports[0] && !bound; i++) {
        memset(&a, 0, sizeof a); a.sin6_len = sizeof a; a.sin6_family = AF_INET6; a.sin6_port = htons(ports[i]);
        if (bind(s, (struct sockaddr *)&a, sizeof a) == 0) bound = 1; else plog("rx: bind %d errno=%d", ports[i], errno);
    }
    if (!bound) { close(s); return -1; }
    socklen_t l = sizeof a; getsockname(s, (struct sockaddr *)&a, &l);
    if (listen(s, 2) < 0) { plog("rx: listen errno=%d", errno); close(s); return -1; }
    g_port = ntohs(a.sin6_port);
    pthread_mutex_lock(&g_rx_lk);
    g_rx_stop = 0; g_rx_running = 1; g_lsock = s;
    pthread_mutex_unlock(&g_rx_lk);
    pthread_t th; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    int prc = pthread_create(&th, &at, rx_thread, (void *)(long)s);
    pthread_attr_destroy(&at);
    if (prc != 0) {
        pthread_mutex_lock(&g_rx_lk);
        g_rx_running = 0;
        if (g_lsock == s) g_lsock = -1;
        pthread_mutex_unlock(&g_rx_lk);
        close(s);
        return -1;
    }
    return g_port;
}

/* v15: dio_cluster.so keeps the last route in /tmp/cluster_cp.state after CarPlay goes away, so VWClusterNav kept
 * the old arrow / distance / ETA on the HUD and cluster. Empty it when a session ends or a new one starts; the
 * phone's next route update rewrites it. */
static void clear_rg_state(const char *why) {
    int fd = open("/tmp/cluster_cp.state", O_WRONLY | O_TRUNC);
    plog("route state cleared (%s) fd=%d", why, fd);
    if (fd >= 0) close(fd);
}

/* ---------- interposers ---------- */

/* v19.3: CarPlay dropped every 30 s while the head unit showed its own screen.
 * When the main screen stream is torn down ("Modes changed: screen accessory"), libairplay starts
 * _IdleStateKeepAliveThread (thread name "AirPlayKeepAliveReceiver"): select() on the keep-alive socket with a
 * 30 s timeout; on timeout it ends the session (kTimeoutErr -6722, "session ended: Dur=30 seconds") and
 * dio_manager reconnects. The phone sends those beacons only when it has no stream running - but the cluster
 * stream 111 (handled here, unknown to libairplay) keeps running, so no beacon ever came. Seen on the car:
 * frames kept arriving on 111 for the whole 30 s before each drop.
 * Fix: in that thread only, wait in 5 s slices and restart the countdown while stream 111 packets arrive
 * (the phone is demonstrably alive). Without cluster packets the original timeout runs as before, so a phone
 * that really left is still detected. Every other select() caller goes straight through. */
typedef int (*fn_select_t)(int, fd_set *, fd_set *, fd_set *, struct timeval *);
EXPORT int select(int n, fd_set *r, fd_set *w, fd_set *e, struct timeval *tv) {
    static fn_select_t real;
    if (!real) real = (fn_select_t)dlsym(RTLD_NEXT, "select");
    if (!real) { errno = ENOSYS; return -1; }
    if (!tv || tv->tv_sec < 20 || !g_alt || g_shutting_down) return real(n, r, w, e, tv);
    char nm[48] = "";
    if (pthread_getname_np(pthread_self(), nm, sizeof nm) != 0 || strcmp(nm, "AirPlayKeepAliveReceiver")) return real(n, r, w, e, tv);
    if (access("/mnt/app/eso/bin/apps/cluster/ka_off", F_OK) == 0) return real(n, r, w, e, tv);   /* switch: old behaviour */
    fd_set r0, w0, e0;
    if (r) r0 = *r;
    if (w) w0 = *w;
    if (e) e0 = *e;
    long long total = (long long)tv->tv_sec * 1000 + tv->tv_usec / 1000, left = total, start = mono_ms();
    int held = 0;
    for (;;) {
        long long slice = left < 5000 ? left : 5000;
        struct timeval t = { (time_t)(slice / 1000), (long)(slice % 1000) * 1000 };
        if (r) *r = r0;
        if (w) *w = w0;
        if (e) *e = e0;
        int rc = real(n, r, w, e, &t);
        if (rc != 0) {
            if (held) plog("keepalive: idle wait ended rc=%d after %lld ms (held by cluster stream)", rc, mono_ms() - start);
            return rc;
        }
        left -= slice;
        if (g_rx_running && mono_ms() - g_last_rx_ms < 3000) {
            if (!held) plog("keepalive: no beacon from the phone, cluster stream alive -> idle timeout held");
            held = 1; left = total;
        }
        if (left <= 0) {
            plog("keepalive: no beacon and no cluster packets for %lld ms -> timeout (session ends)", total);
            return 0;
        }
    }
}
typedef void *(*fn4_t)(void *, void *, void *, void *);
static void *resolve(const char *name) { return dlsym(RTLD_NEXT, name); }

/* 过滤原车移动热点 bcm1 混入 _carplay-ctrl Bonjour 浏览的竞态缺陷：
 * 车机同时开启 bcm0 (CarPlay) 与 bcm1 (原车移动热点) 且手机曾加入过 bcm1 时，
 * 不熄火下车再上车会在 mDNS 缓存残留 bcm1 记录；libairplay BonjourDevice_MergeInfo 将 bcm1
 * 置于 services[0]，原厂 dio_manager 校验 ifname=="bcm0" 失败后静默弃连并超时误报「未解锁」。
 * 应急开关：存在 /mnt/app/eso/bin/apps/cluster/bcm1_filter_off 或进入 safe_mode 时全透传。 */
static void on_bonjour_bcm1_drop(const char *ifname, uint32_t if_idx, cl_dnssd_flags_t flags,
                                 const char *regtype, uint32_t cnt) {
    plog("bonjour: filtered %s (if=%u flags=0x%x reg=%s drops=%u) to prevent OEM bcm1 race",
         ifname, if_idx, flags, regtype, cnt);
}
static cl_bonjour_filter_t g_bonjour_filter = CL_BONJOUR_FILTER_INIT(if_indextoname, on_bonjour_bcm1_drop);

EXPORT cl_dnssd_err_t DNSServiceBrowse(
    cl_dnssd_ref_t          *sdRef,
    cl_dnssd_flags_t         flags,
    uint32_t                 interfaceIndex,
    const char              *regtype,
    const char              *domain,
    cl_dnssd_browse_reply_t  callBack,
    void                    *context)
{
    INIT();
    static cl_dnssd_browse_fn real;
    if (!real) real = (cl_dnssd_browse_fn)resolve("DNSServiceBrowse");
    int enabled = (!g_safe_mode && !g_shutting_down &&
                   access("/mnt/app/eso/bin/apps/cluster/bcm1_filter_off", F_OK) != 0);
    return cl_bonjour_wrap_browse(&g_bonjour_filter, real, enabled,
                                  sdRef, flags, interfaceIndex, regtype, domain, callBack, context);
}

EXPORT void DNSServiceRefDeallocate(cl_dnssd_ref_t sdRef) {
    static cl_dnssd_dealloc_fn real;
    if (!real) real = (cl_dnssd_dealloc_fn)resolve("DNSServiceRefDeallocate");
    cl_bonjour_wrap_deallocate(&g_bonjour_filter, real, sdRef);
}

EXPORT void *AirPlayCopyServerInfo(void *a, void *b, void *c, void *d) {
    INIT();
    static fn4_t real; if (!real) real = (fn4_t)resolve("AirPlayCopyServerInfo");
    if (shm_init_early) { shm_init_early = 0; shm_init(); }
    void *info = real ? real(a, b, c, d) : NULL;
    if (info && g_alt && cf_init() && is_dict(info)) {
        read_conf();
        st_info++;
        int night = (int)get_i64(info, "nightMode");
        g_night = night ? 1 : 0;
        void *ext = get_obj(info, "extendedFeatures");
        void *ext2 = is_arr(ext) ? cf_arrmcopy(0, 0, ext) : cf_arrm(0, 2, arr_cb);
        arr_add_str(ext2, "altScreen"); arr_add_str(ext2, "viewAreas");
        void *disp = get_obj(info, "displays");
        if (is_arr(disp) && cf_arrcount(disp) >= 1 && is_dict(cf_arrget(disp, 0))) {
            void *main0 = cf_dictmcopy(0, 0, cf_arrget(disp, 0));
            if (modernize_main(main0, night) == 0) {
                void *nd = cf_arrm(0, 2, arr_cb);
                arr_add_obj(nd, main0);
                arr_add_obj(nd, build_cluster(night));
                set_obj(info, "displays", nd);
                set_obj(info, "displayPanels", nd);
                cf_rel(nd);
                set_obj(info, "extendedFeatures", ext2);
                plog("/info: injected cluster display + extendedFeatures");
            } else { cf_rel(main0); plog("/info: main uuid missing, no inject"); }
        } else plog("/info: no displays array, no inject");
        cf_rel(ext2);
    }
    if (g_log) {
        plog("CopyServerInfo session=%p", a);
        if (info && cf_init() && is_dict(info)) { void *dd = get_obj(info, "displays"); plog_cf("  displays", dd, 8000); plog_cf("  extendedFeatures", get_obj(info, "extendedFeatures"), 2000); }
    }
    return info;
}

EXPORT int AirPlayReceiverSessionSetup(void *session, void *req, void **resp, void *d) {
    INIT();
    static fn4_t real; if (!real) real = (fn4_t)resolve("AirPlayReceiverSessionSetup");
    int want111 = 0; int64_t connID = 0; int isControl = 0;
    if (g_log || g_alt) { cf_init(); plog("SessionSetup session=%p", session); plog_cf("  request", req, 4000); }
    if (cf_ready > 0 && is_dict(req)) {
        void *st = get_obj(req, "streams");
        if (!st) isControl = 1;
        else if (is_arr(st)) {
            for (long i = 0; i < cf_arrcount(st); i++) {
                void *s = cf_arrget(st, i);
                if (is_dict(s) && get_i64(s, "type") == 111) { want111 = 1; connID = get_i64(s, "streamConnectionID"); }
            }
        }
    }
    int r = real ? (int)(long)real(session, req, (void *)resp, d) : -6700;
    if (g_alt && cf_ready > 0 && r == 0 && resp) {
        if (isControl) {
            void *rd = *resp ? cf_dictmcopy(0, 0, *resp) : cf_dictm(0, 0, dkey_cb, dval_cb);
            void *ef = get_obj(rd, "enabledFeatures");
            void *ef2 = is_arr(ef) ? cf_arrmcopy(0, 0, ef) : cf_arrm(0, 2, arr_cb);
            arr_add_str(ef2, "altScreen"); arr_add_str(ef2, "viewAreas");
            set_obj(rd, "enabledFeatures", ef2); cf_rel(ef2);
            if (*resp) cf_rel(*resp);
            *resp = rd;
            plog("control SETUP: enabledFeatures += altScreen, viewAreas");
            clear_rg_state("new session");
            st_ctl++; st_s111 = 0; st_rx = 0; write_status("control_setup");
        } else if (want111) {
            pthread_mutex_lock(&g_sess_lk);
            g_session = session;
            pthread_mutex_unlock(&g_sess_lk);
            st_s111++; write_status("setup111");
            int port = -1;
            if (derive_keys(session, connID) == 0) {
                port = rx_start();
            }
            plog("media SETUP: stream 111 requested connID=%lld -> listener port %d", (long long)connID, port);
            if (port > 0) {
                void *rd = *resp ? cf_dictmcopy(0, 0, *resp) : cf_dictm(0, 0, dkey_cb, dval_cb);
                void *st = get_obj(rd, "streams");
                void *st2 = is_arr(st) ? cf_arrmcopy(0, 0, st) : cf_arrm(0, 1, arr_cb);
                void *sd = cf_dictm(0, 0, dkey_cb, dval_cb);
                set_i64(sd, "type", 111); set_i64(sd, "dataPort", port);
                arr_add_obj(st2, sd);
                set_obj(rd, "streams", st2); cf_rel(st2);
                if (*resp) cf_rel(*resp);
                *resp = rd;
            }
        }
    }
    if (g_log || g_alt) { plog("  -> result %d", r); plog_cf("  response", resp ? *resp : NULL, 4000); }
    return r;
}

typedef int (*fn6_t)(void *, uint32_t, void *, void *, void *, void **);
typedef int (*fn_cfgetcstr_t)(const void *, char *, long, unsigned);
EXPORT int AirPlayReceiverSessionPlatformControl(void *session, uint32_t flags, void *command, void *qualifier, void *params, void **outParams) {
    INIT();
    static fn6_t real; if (!real) real = (fn6_t)resolve("AirPlayReceiverSessionPlatformControl");
    static fn_cfgetcstr_t gcs; if (!gcs) gcs = (fn_cfgetcstr_t)dlsym(RTLD_DEFAULT, "CFStringGetCString");
    char cmd[64] = "";
    if (command && gcs) gcs(command, cmd, sizeof cmd, CFENC_UTF8);
    if ((g_log || g_alt) && strcmp(cmd, "setUpStreams") && strcmp(cmd, "tearDownStreams")) {
        plog("PlatformControl '%s' flags=%u", cmd, flags);
        if (params) plog_cf("  params", params, 3000);
    }
    if (g_alt && !strcmp(cmd, "suggestUI") && params && cf_init() && is_dict(params)) {
        /* find the first string URL anywhere in params["urls"] (array) or params["url"] */
        void *u = get_obj(params, "urls"), *first = NULL;
        if (is_arr(u) && cf_arrcount(u) > 0) first = cf_arrget(u, 0);
        if (!first) first = get_obj(params, "url");
        char tmp_url[sizeof g_cluster_url];
        int got_url = (first && gcs && gcs(first, tmp_url, sizeof tmp_url, CFENC_UTF8)) ? 1 : 0;
        pthread_mutex_lock(&g_url_lk);
        if (got_url) snprintf(g_cluster_url, sizeof g_cluster_url, "%s", tmp_url);
        else g_cluster_url[0] = 0;
        pthread_mutex_unlock(&g_url_lk);
        if (got_url) plog("suggestUI: will showUI url=%s", tmp_url);
        else plog("suggestUI: no url found (will re-assert cluster showUI)");
        g_suggest_ui_seq++;
    }
    return real ? real(session, flags, command, qualifier, params, outParams) : -6714;
}

typedef int (*fn_setnight_t)(void *, int, void *, void *);
EXPORT int AirPlayReceiverSessionSetNightMode(void *session, int night, void *cb, void *ctx) {
    INIT();
    static fn_setnight_t real; if (!real) real = (fn_setnight_t)resolve("AirPlayReceiverSessionSetNightMode");
    int rc = real ? real(session, night, cb, ctx) : -6714;
    g_night = (night & 0xff) ? 1 : 0;
    plog("HU setNightMode %d rc=%d", g_night, rc);
    if (g_alt) send_cluster_night(g_night);
    return rc;
}

EXPORT int AirPlayReceiverSessionSetHomeKitSecurityContext(void *session, void *pairing) {
    INIT();
    static fn_sethk_t real; if (!real) real = (fn_sethk_t)resolve("AirPlayReceiverSessionSetHomeKitSecurityContext");
    int rc = real ? real(session, pairing) : -6714;
    if (rc == 0) {
        g_pairing_sess = session;
        g_pairing_obj = pairing;
        if (g_log || g_alt) plog("SetHomeKitSecurityContext session=%p pairing=%p", session, pairing);
    }
    return rc;
}

EXPORT int AirPlayReceiverSessionTearDown(void *session, void *req, void *c, void *d) {
    INIT();
    static fn4_t real; if (!real) real = (fn4_t)resolve("AirPlayReceiverSessionTearDown");
    if (g_log || g_alt) { plog("TearDown session=%p", session); plog_cf("  request", req, 2000); }
    if (g_alt && cf_ready > 0) {
        int full = 1, has111 = 0;
        if (is_dict(req)) {
            void *st = get_obj(req, "streams");
            if (is_arr(st) && cf_arrcount(st) > 0) {
                full = 0;
                for (long i = 0; i < cf_arrcount(st); i++) { void *s = cf_arrget(st, i); if (is_dict(s) && get_i64(s, "type") == 111) has111 = 1; }
            }
        }
        if (full || has111) rx_stop(full ? "full teardown" : "111 teardown");
        if (full) {
            session_clear_and_drain(500);
            cl_wired_on_teardown();
            pthread_mutex_lock(&g_url_lk);
            g_cluster_url[0] = 0;
            pthread_mutex_unlock(&g_url_lk);
            if (g_pairing_sess == session) { g_pairing_sess = NULL; g_pairing_obj = NULL; }
            clear_rg_state("teardown");
        }
    }
    return real ? (int)(long)real(session, req, c, d) : 0;
}

/* 进程正常退出/dlclose 析构保护：立即拦截新命令、置停 rx_thread 并短暂排空在途调用，
 * 防止熄火/重启间隙后台 detached 线程访问正在销毁的 libairplay / CFLite 状态产 dio_manager core */
__attribute__((destructor)) static void cl_probe_dtor(void) {
    g_shutting_down = 1;
    rx_stop("dtor");
    session_clear_and_drain(300);
    for (int i = 0; i < 40 && g_rx_running; i++) usleep(10000);
    if (g_shm) g_shm->flags = 0u;
}
