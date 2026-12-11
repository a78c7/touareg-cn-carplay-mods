/*
 * v23_gles.c — 途锐 MH2p v23 统一单画布 60fps OpenGL ES 2.0 + QuickJS 零编译皮肤渲染引擎
 *
 * 由 cluster.c 在 #ifdef USE_DASH 下包含，提供两种运行模式：
 *   1. capture=v23      : CarPlay 实时地图（NVDEC 硬解 -> screen_blit 进三缓冲离屏 pixmap
 *                         -> EGL_KHR_image_pixmap 零拷贝纹理，不兼容自动回退 glTexSubImage2D）
 *                         与上层 QuickJS 60fps 仪表/动效/字体/导航卡在同一窗口 58 ([58, 33]) 合成。
 *   2. capture=v23_idle : 断开 CarPlay 且开启 gles60_mode 时的全屏 60fps 自绘仪表模式。
 *
 * 车机硬件安全红线：
 *   - 所有 GLES2 / EGLImage 函数一律动态解析，绝不直链 libGLESv2 桩符号；
 *   - 绝不调用 glTexImage2D(NULL)（Tegra K1 驱动会崩溃），一律传入零填充 CPU 缓冲；
 *   - /tmp 下绝不调用 rename()（MH2p QNX RAMFS 不支持），一律原地覆写；
 *   - 自定义 JS 与 GLSL 均受独立保险丝保护：JS 异常/超 80ms/爆 4MB 当帧无缝切回内置 default_classic
 *     并弹出顶部红条提示，坏 Shader 仅关光效层，绝不黑屏。
 *
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under CC BY-NC-SA 4.0 (see LICENSES/CC-BY-NC-SA-4.0.md and LICENSES/THIRD_PARTY_NOTICES.md)
 * FREE & OPEN SOURCE — STRICTLY PROHIBITED FOR COMMERCIAL SALE.
 */

#ifdef USE_DASH

#include "v23_sandbox.h"
#include "v23_theme_watch.h"
#include "v23_white_streak.h"

static void v23_lower_thread_priority(int delta) {
    nav_lower_thread_prio(delta);
}

/* ---- 动态解析补充 GLES2 & EGLImage 函数 ---- */
typedef void  (*V23_PFN_Uniform1f)(GLint, GLfloat);
typedef void  (*V23_PFN_Uniform2f)(GLint, GLfloat, GLfloat);
typedef void  (*V23_PFN_Uniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
typedef void  (*V23_PFN_Enable)(GLenum);
typedef void  (*V23_PFN_Disable)(GLenum);
typedef void  (*V23_PFN_BlendFunc)(GLenum, GLenum);
typedef void  (*V23_PFN_GetShaderiv)(GLuint, GLenum, GLint *);
typedef void  (*V23_PFN_GetShaderInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
typedef void  (*V23_PFN_GetProgramiv)(GLuint, GLenum, GLint *);
typedef void  (*V23_PFN_GetProgramInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
typedef void  (*V23_PFN_DeleteShader)(GLuint);
typedef void  (*V23_PFN_DeleteProgram)(GLuint);
typedef void  (*V23_PFN_DeleteTextures)(GLsizei, const GLuint *);
typedef void  (*V23_PFN_DisableVertexAttribArray)(GLuint);
typedef void  (*V23_PFN_PixelStorei)(GLenum, GLint);
typedef void  (*V23_PFN_Finish)(void);
typedef void *(*V23_PFN_EglCreateImageKHR)(EGLDisplay, EGLContext, EGLenum, EGLClientBuffer, const EGLint *);
typedef EGLBoolean (*V23_PFN_EglDestroyImageKHR)(EGLDisplay, void *);
typedef void  (*V23_PFN_GlEGLImageTargetTex2D)(GLenum, void *);

#ifndef EGL_NATIVE_PIXMAP_KHR
#define EGL_NATIVE_PIXMAP_KHR 0x30B0
#endif
#ifndef GL_UNPACK_ALIGNMENT
#define GL_UNPACK_ALIGNMENT 0x0CF5
#endif
#ifndef GL_ALPHA
#define GL_ALPHA 0x1906
#endif
#ifndef GL_RGB
#define GL_RGB 0x1907
#endif
#ifndef GL_UNSIGNED_SHORT_5_6_5
#define GL_UNSIGNED_SHORT_5_6_5 0x8363
#endif
#ifndef SCREEN_FORMAT_RGB565
#define SCREEN_FORMAT_RGB565 6
#endif

static struct {
    V23_PFN_Uniform1f          Uniform1f;
    V23_PFN_Uniform2f          Uniform2f;
    V23_PFN_Uniform4f          Uniform4f;
    V23_PFN_Enable             Enable;
    V23_PFN_Disable            Disable;
    V23_PFN_BlendFunc          BlendFunc;
    V23_PFN_GetShaderiv        GetShaderiv;
    V23_PFN_GetShaderInfoLog   GetShaderInfoLog;
    V23_PFN_GetProgramiv       GetProgramiv;
    V23_PFN_GetProgramInfoLog  GetProgramInfoLog;
    V23_PFN_DeleteShader       DeleteShader;
    V23_PFN_DeleteProgram      DeleteProgram;
    V23_PFN_DeleteTextures     DeleteTextures;
    V23_PFN_DisableVertexAttribArray DisableVertexAttribArray;
    V23_PFN_PixelStorei        PixelStorei;
    V23_PFN_Finish             Finish;
    V23_PFN_EglCreateImageKHR  EglCreateImageKHR;
    V23_PFN_EglDestroyImageKHR EglDestroyImageKHR;
    V23_PFN_GlEGLImageTargetTex2D GlEGLImageTargetTex2D;
} v23gl;

static void *v23_sym(const char *name) {
    return cl_gl_sym(name);
}

/* 直写 /tmp/v23_diag.log（每步立刻落盘，不依赖 stderr 重定向，方便实车排障） */
static void v23_diag_reset(void) {
    int fd = open("/tmp/v23_diag.log", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) close(fd);
}

static void v23_diag(const char *fmt, ...) {
    char buf[416];
    unsigned long long ms = (unsigned long long)(v23_now_us() / 1000ULL);
    int pfx = snprintf(buf, sizeof(buf) - 2, "[%llu] ", ms);
    if (pfx < 0) pfx = 0;
    if (pfx >= (int)sizeof(buf) - 2) pfx = (int)sizeof(buf) - 2;
    va_list ap;
    va_start(ap, fmt);
    /* 传入 sizeof(buf) - 1 - pfx 确保截断时 vsnprintf 写满 buf[0..sizeof-3] 并在 buf[sizeof-2] 写 NUL，
     * 随后 buf[total++] = '\n' 恰好覆写该 NUL，绝不向日志写入嵌入 '\0' */
    int n = vsnprintf(buf + pfx, sizeof(buf) - 1 - (size_t)pfx, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    int total = pfx + n;
    if (total >= (int)sizeof(buf) - 2) total = (int)sizeof(buf) - 2;
    buf[total++] = '\n';
    buf[total] = '\0';
    int fd = open("/tmp/v23_diag.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd >= 0) {
        (void)write(fd, buf, (size_t)total);
        close(fd);
    }
    LOG("%s", buf);
}

static int v23_load_extra_gl(void) {
    memset(&v23gl, 0, sizeof(v23gl));
    v23gl.Uniform1f          = (V23_PFN_Uniform1f)v23_sym("glUniform1f");
    v23gl.Uniform2f          = (V23_PFN_Uniform2f)v23_sym("glUniform2f");
    v23gl.Uniform4f          = (V23_PFN_Uniform4f)v23_sym("glUniform4f");
    v23gl.Enable             = (V23_PFN_Enable)v23_sym("glEnable");
    v23gl.Disable            = (V23_PFN_Disable)v23_sym("glDisable");
    v23gl.BlendFunc          = (V23_PFN_BlendFunc)v23_sym("glBlendFunc");
    v23gl.GetShaderiv        = (V23_PFN_GetShaderiv)v23_sym("glGetShaderiv");
    v23gl.GetShaderInfoLog   = (V23_PFN_GetShaderInfoLog)v23_sym("glGetShaderInfoLog");
    v23gl.GetProgramiv       = (V23_PFN_GetProgramiv)v23_sym("glGetProgramiv");
    v23gl.GetProgramInfoLog  = (V23_PFN_GetProgramInfoLog)v23_sym("glGetProgramInfoLog");
    v23gl.DeleteShader       = (V23_PFN_DeleteShader)v23_sym("glDeleteShader");
    v23gl.DeleteProgram      = (V23_PFN_DeleteProgram)v23_sym("glDeleteProgram");
    v23gl.DeleteTextures     = (V23_PFN_DeleteTextures)v23_sym("glDeleteTextures");
    v23gl.DisableVertexAttribArray = (V23_PFN_DisableVertexAttribArray)v23_sym("glDisableVertexAttribArray");
    v23gl.PixelStorei        = (V23_PFN_PixelStorei)v23_sym("glPixelStorei");
    v23gl.Finish             = (V23_PFN_Finish)v23_sym("glFinish");
    v23gl.EglCreateImageKHR  = (V23_PFN_EglCreateImageKHR)v23_sym("eglCreateImageKHR");
    v23gl.EglDestroyImageKHR = (V23_PFN_EglDestroyImageKHR)v23_sym("eglDestroyImageKHR");
    v23gl.GlEGLImageTargetTex2D = (V23_PFN_GlEGLImageTargetTex2D)v23_sym("glEGLImageTargetTexture2DOES");
    return (gl_CreateShader && gl_DrawArrays && v23gl.Uniform1f && v23gl.Uniform2f && v23gl.Uniform4f) ? 0 : -1;
}

/* ---- 与 cluster.c 共享的 v23 开关（g_v23_mode 已在 cluster.c 顶部定义）与五缓冲零拷贝离屏桥 + 160x64 像素黑匣子 ----
 * v23.7 根治零驱动报错 + 5% CPU 满血 60fps 硬件零拷贝 + 两级退役隔离：
 *   - 反汇编 libqnx-nvutil.so.1 (0x0c1c: tst r2, #0x0E) 与 libWFDnvidia.so (0xb590) 证实：
 *     主地图 pixmap 仅设纯 SCREEN_USAGE_OPENGL_ES2 (0x20，不挂 READ/WRITE/NATIVE) 时，
 *     VIC screen_blit 与 EGL_KHR_image_pixmap 均 100% 原生硬件直通，sloginfo 驱动报错 0 条，CPU 仅 ~5%；
 *   - 槽位扩至 5（V23_MAP_SLOTS = 5）：free / ready / front / retired1 / retired2 两级退役冷却，
 *     每次晋升要求 >= 2 次完整 eglSwapBuffers 且满 30ms，旧纹理至少经历 4~6 次 VSync 排空才回到写入池；
 *   - 同上下文伴生 160x64 (40 KB) 纯 Pitch-Linear (READ|WRITE|NATIVE) 微型画板 g_v23_probe，
 *     共用同一次 cl_flush_blits_idle() 完成零开销昼夜测光与每帧三帧脉冲像素黑匣子 (/tmp/glitch_0..2.ppm)。 */
#define V23_MAP_SLOTS   5
#define V23_CPU_SLOTS   3
#define V23_MAP_FB_BUFS 3
#define V23_WIN_BUFFERS 4
#define V23_PROBE_W     160
#define V23_PROBE_H     64
#define V23_PROBE_RING  16

/* g_v23_stop 定义在 cluster.c 顶部以便 SIGTERM/分辨率变更处理器同步通知 GL 线程即时退出 */
static void v23_on_sig(int sig) { (void)sig; g_v23_stop = 1; }

static inline void v23_disable_attr(GLint loc) {
    if (loc >= 0 && v23gl.DisableVertexAttribArray) {
        v23gl.DisableVertexAttribArray((GLuint)loc);
    }
}

typedef struct {
    pthread_mutex_t mx;
    int initialized;
    int zc_alloc;
    int is_rgb565;    /* 1=16-bit SCREEN_FORMAT_RGB565 (2B/px), 0=32-bit SCREEN_FORMAT_RGBX8888 (4B/px) */
    int width, height;
    screen_pixmap_t pix[V23_MAP_SLOTS];
    screen_buffer_t buf[V23_MAP_SLOTS];
    uint8_t        *ptr[V23_MAP_SLOTS];
    int             stride[V23_MAP_SLOTS];
    /* 非零拷贝模式（zc_alloc==0）采用 1 块 nvmap 暂存 pix[0] + 3 槽常规缓存内存 cpu_buf[3]：
     * 解码线程完成 uncached VRAM -> cached RAM 预拷贝，节省 ~15MB 连续显存并彻底卸载 GL 线程非缓存读阻塞 */
    uint8_t        *cpu_buf[V23_CPU_SLOTS];
    int             cpu_free;
    int             cpu_ready;
    int             cpu_front;
    float           copy_ms_ema;
    uint64_t        last_copy_end_us;
    int             free_idx;     /* 零拷贝模式下解码线程独占写入槽 */
    int             ready_idx;    /* 最新已完成待取槽 */
    int             front_idx;    /* GL 线程当前显示槽 */
    int             retired1_idx; /* 一级退役冷却槽 */
    int             retired2_idx; /* 二级退役冷却槽（排空 >= 2 轮晋升后才归还 ready 池） */
    int             has_fresh;    /* ready 槽是否存有尚未晋升的新帧 */
    uint32_t        seq;          /* 每次新帧 +1 */
    uint32_t        frames_in;
    int             auto_night;   /* 亮度滞回自动昼夜 (0=昼, 1=夜) */
    pthread_t       gl_tid;
    int             gl_started;
} v23_map_bridge_t;

static v23_map_bridge_t g_v23_map = {
    .mx = PTHREAD_MUTEX_INITIALIZER,
    .initialized = 0, .zc_alloc = 0,
    .cpu_free = 0, .cpu_ready = 1, .cpu_front = 2,
    .free_idx = 0, .ready_idx = 1, .front_idx = 2, .retired1_idx = 3, .retired2_idx = 4, .has_fresh = 0,
    .auto_night = 1
};

#ifndef SCREEN_PROPERTY_COLOR
#define SCREEN_PROPERTY_COLOR 93
#endif

typedef struct {
    screen_pixmap_t pix;
    screen_buffer_t buf;
    uint8_t        *ptr;
    int             stride;
    int             ready;
    uint8_t         ring[V23_PROBE_RING][V23_PROBE_W * V23_PROBE_H * 4];
    uint64_t        ts_ms[V23_PROBE_RING];
    int             didx_hist[V23_PROBE_RING];
    uint8_t         luma_hist[V23_PROBE_RING];
    uint8_t         white_pct[V23_PROBE_RING];
    uint8_t         nbright_pct[V23_PROBE_RING];
    uint16_t        edge_hist[V23_PROBE_RING];
    uint8_t         blk_hist[V23_PROBE_RING];
    uint32_t        count;
    volatile uint32_t traps;
    uint64_t        last_trap_ms;
    time_t          last_dump_mt;
    /* 650ms 瞬态白底空帧 / 高德纯白瓦片重绘护盾状态（经典 v22 与 v23 GLES 共用）：
     * 实车 glitch_0.ppm 实证：高德白天瓦片重绘时全屏突变为 99% 纯白 (mean_l=254, nbright=99%)，
     * 残留淡灰路名与蓝车标分布在 4~5/8 分区 (edges=24~55)，且驻车 4fps 下 2 帧持续 ~500ms；
     * 最多稳住上一帧干净画面 20 帧 / 650ms，彻底吞掉上游瞬态白闪且绝不永久卡死正常浅白界面。 */
    int             last_valid_slot;
    uint16_t        last_valid_edges;
    uint8_t         last_valid_blks;
    uint8_t         last_valid_nbright;
    uint8_t         shield_hold_frames;
    uint64_t        shield_start_ms;
    volatile uint32_t shield_blocked;
    volatile uint32_t shield_events;
    uint64_t        last_shield_dump_ms;
} v23_probe_t;

static v23_probe_t g_v23_probe;

static void *v23_render_thread_entry(void *arg);

/* 将缓存环中指定槽位序列纵向拼接写出为紧凑 RGB P6 PPM（严禁在 /tmp 调用 rename 或 mkdir） */
static void v23_probe_write_ppm(const char *path, const int *slots, int nslots) {
    if (!path || !slots || nslots <= 0 || nslots > 8) return;
    int total_h = V23_PROBE_H * nslots;
    size_t body_sz = (size_t)V23_PROBE_W * (size_t)total_h * 3u;
    uint8_t *out = (uint8_t *)malloc(64u + body_sz);
    if (!out) return;
    int hlen = snprintf((char *)out, 64, "P6\n%d %d\n255\n", V23_PROBE_W, total_h);
    if (hlen <= 0 || hlen >= 64) { free(out); return; }
    uint8_t *dst = out + hlen;
    for (int s = 0; s < nslots; s++) {
        const uint8_t *src = g_v23_probe.ring[slots[s] & (V23_PROBE_RING - 1)];
        for (int i = 0; i < V23_PROBE_W * V23_PROBE_H; i++) {
            /* QNX Tegra RGBX8888 内存小端字节序为 [B, G, R, X]，转换为标准 PPM [R, G, B] */
            dst[0] = src[2];
            dst[1] = src[1];
            dst[2] = src[0];
            dst += 3;
            src += 4;
        }
    }
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) {
        (void)write(fd, out, (size_t)hlen + body_sz);
        close(fd);
    }
    free(out);
}

static inline int v23_is_hot_chroma(uint8_t r, uint8_t g, uint8_t b) {
    return ((r > 210u && g < 48u && b < 48u) ||
            (g > 210u && r < 45u && b < 45u) ||
            (r > 200u && b > 200u && g < 48u));
}

/* 拷贝 40KB 小画板至缓存环，执行自动昼夜滞回测光 + 250ms 瞬态白底空帧主动护盾 + 全天候脉冲/白闪黑匣子检测 */
static int v23_probe_scan_and_luma(int didx, int prev_night, int *out_shield_hold) {
    if (out_shield_hold) *out_shield_hold = 0;
    if (!g_v23_probe.ready || !g_v23_probe.ptr || g_v23_probe.stride < V23_PROBE_W * 4) return prev_night;
    uint32_t idx = g_v23_probe.count;
    int cur_slot = (int)(idx & (V23_PROBE_RING - 1u));
    uint8_t *cur = g_v23_probe.ring[cur_slot];
    const int row_bytes = V23_PROBE_W * 4;
    if (g_v23_probe.stride == row_bytes) {
        memcpy(cur, g_v23_probe.ptr, (size_t)row_bytes * V23_PROBE_H);
    } else {
        for (int y = 0; y < V23_PROBE_H; y++) {
            memcpy(cur + (size_t)y * row_bytes,
                   g_v23_probe.ptr + (size_t)y * (size_t)g_v23_probe.stride,
                   (size_t)row_bytes);
        }
    }
    uint64_t now_ms = v23_now_us() / 1000ULL;
    g_v23_probe.ts_ms[cur_slot] = now_ms;
    g_v23_probe.didx_hist[cur_slot] = didx;

    int roi_mean_l = 0, roi_nbright_pct = 0, roi_edges = 0, roi_active_blks = 0;
    {
        uint32_t flsum = 0, fwcnt = 0, fpcnt = 0;
        for (int y = 0; y < V23_PROBE_H; y += 2) {
            const uint8_t *row = cur + (size_t)y * row_bytes;
            for (int x = 0; x < V23_PROBE_W; x += 2) {
                const uint8_t *p = row + (size_t)x * 4u;
                uint8_t b = p[0], g = p[1], r = p[2];
                flsum += ((uint32_t)r * 77u + (uint32_t)g * 150u + (uint32_t)b * 29u) >> 8;
                if (r >= 240u && g >= 240u && b >= 240u) fwcnt++;
                fpcnt++;
            }
        }
        g_v23_probe.luma_hist[cur_slot] = fpcnt ? (uint8_t)(flsum / fpcnt) : 0u;
        g_v23_probe.white_pct[cur_slot] = fpcnt ? (uint8_t)((fwcnt * 100u) / fpcnt) : 0u;

        /* 中央地图有效视口（x=24..136, y=8..56，共 1344 采样点，划分 4x2=8 个子分区）：
         * 实车 58 张全场景地图截图实测：真实地图 edges = 87..660、active_blks = 4..8；
         * 纯白/高德暖白底 #F5F3EE/BT.709 235/QNX #CFCFCF 空帧或瓦片重绘清空（仅剩中心车标）时 edges = 0..11、blks <= 2。 */
        uint32_t rlsum = 0, rnbcnt = 0, recnt = 0, rpcnt = 0;
        uint32_t blk_edges[8] = { 0 };
        for (int y = 8; y < 56; y += 2) {
            int by = (y - 8) / 24;
            for (int x = 24; x < 136; x += 2) {
                int bx = (x - 24) / 28;
                const uint8_t *p  = cur + ((size_t)y * V23_PROBE_W + (size_t)x) * 4u;
                const uint8_t *px = cur + ((size_t)y * V23_PROBE_W + (size_t)(x + 2)) * 4u;
                const uint8_t *py = cur + ((size_t)(y + 2) * V23_PROBE_W + (size_t)x) * 4u;
                int b = p[0], g = p[1], r = p[2];
                int l  = (r * 77 + g * 150 + b * 29) >> 8;
                int lx = ((int)px[2] * 77 + (int)px[1] * 150 + (int)px[0] * 29) >> 8;
                int ly = ((int)py[2] * 77 + (int)py[1] * 150 + (int)py[0] * 29) >> 8;
                int mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
                int mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
                rlsum += (uint32_t)l;
                if (l >= 200 && (mx - mn) <= 26) rnbcnt++;
                if (abs(l - lx) >= 12 || abs(l - ly) >= 12) recnt++;
                if (abs(l - lx) >= 10 || abs(l - ly) >= 10) blk_edges[by * 4 + bx]++;
                rpcnt++;
            }
        }
        int ab = 0;
        for (int k = 0; k < 8; k++) {
            if (blk_edges[k] >= 2u) ab++;
        }
        roi_mean_l      = rpcnt ? (int)(rlsum / rpcnt) : 0;
        roi_nbright_pct = rpcnt ? (int)((rnbcnt * 100u) / rpcnt) : 0;
        roi_edges       = (int)recnt;
        roi_active_blks = ab;
        g_v23_probe.luma_hist[cur_slot]   = (uint8_t)roi_mean_l;
        g_v23_probe.nbright_pct[cur_slot] = (uint8_t)roi_nbright_pct;
        g_v23_probe.edge_hist[cur_slot]   = (uint16_t)(roi_edges > 65535 ? 65535 : roi_edges);
        g_v23_probe.blk_hist[cur_slot]    = (uint8_t)roi_active_blks;
    }
    /* 防线①：650ms 瞬态浅白空帧 / 高德 95%+ 纯白瓦片重绘主动护盾（建 v23_no_white_shield 可关闭）
     * 注意：必须在递增 g_v23_probe.count 之前判定，避免被拦截空帧写入并污染脉冲历史环；
     * 默认严禁在解码主线程同步写 PPM 阻塞消费（仅显式存在 /tmp/v23_dump_shield 调试开关时落盘）。 */
    int shield_disabled = (access("/mnt/app/eso/bin/apps/cluster/v23_no_white_shield", F_OK) == 0 ||
                           access("/tmp/v23_no_white_shield", F_OK) == 0);
    int is_blank_classic = (roi_mean_l >= 202 && roi_nbright_pct >= 94 &&
                            roi_edges <= 24 && roi_active_blks <= 2);
    int is_tile_whiteout = (roi_mean_l >= 240 && roi_nbright_pct >= 94 &&
                            roi_edges <= 60 &&
                            (uint32_t)roi_edges * 3u <= (uint32_t)g_v23_probe.last_valid_edges &&
                            roi_nbright_pct >= (int)g_v23_probe.last_valid_nbright + 15);
    int had_valid_map    = (g_v23_probe.last_valid_edges >= 45u && g_v23_probe.last_valid_blks >= 4u);
    /* 正常清晰白天地图（含出隧道/冷启暗→亮合法切换）拥有完整路网边缘与分区，绝不误判为白横条撕裂（Issue #14） */
    int is_crisp_day_map = (roi_nbright_pct >= 45 && roi_edges >= 120 && roi_active_blks >= 6);
    int streak_rows      = (had_valid_map && !is_crisp_day_map && g_v23_probe.last_valid_slot != cur_slot)
        ? v23_detect_white_streak_row(cur,
                                      g_v23_probe.ring[g_v23_probe.last_valid_slot & (V23_PROBE_RING - 1)],
                                      V23_PROBE_W, V23_PROBE_H,
                                      (int)g_v23_probe.last_valid_nbright)
        : 0;
    int is_white_streak  = (streak_rows >= 1);
    int is_blank_bright  = (is_blank_classic || is_tile_whiteout || is_white_streak);
    const char *shield_kind = is_blank_classic ? "blank" : (is_tile_whiteout ? "tile_whiteout" : "white_streak");
    if (!shield_disabled && had_valid_map && is_blank_bright) {
        if (g_v23_probe.shield_hold_frames == 0u) {
            g_v23_probe.shield_start_ms = now_ms;
        }
        if (g_v23_probe.shield_hold_frames < 20u &&
            (now_ms - g_v23_probe.shield_start_ms) <= 650ULL) {
            if (g_v23_probe.shield_hold_frames == 0u) {
                uint32_t eid = g_v23_probe.shield_events++;
                if (eid < 3u || now_ms - g_v23_probe.last_shield_dump_ms >= 10000ULL) {
                    g_v23_probe.last_shield_dump_ms = now_ms;
                    if (access("/tmp/v23_dump_shield", F_OK) == 0) {
                        char spath[48];
                        snprintf(spath, sizeof(spath), "/tmp/shielded_flash_%u.ppm", (unsigned)(eid % 3u));
                        if (g_v23_probe.last_valid_slot != cur_slot) {
                            int s2[2] = { g_v23_probe.last_valid_slot, cur_slot };
                            v23_probe_write_ppm(spath, s2, 2);
                        }
                        v23_diag("WHITE_SHIELD #%u held %s -> %s: didx=%d luma=%d nbright=%d%%(prev=%u%%) edges=%d(prev=%u) blks=%d/8 wrows=%d",
                                 (unsigned)eid, shield_kind, spath, didx,
                                 roi_mean_l, roi_nbright_pct, (unsigned)g_v23_probe.last_valid_nbright,
                                 roi_edges, (unsigned)g_v23_probe.last_valid_edges, roi_active_blks, streak_rows);
                    } else {
                        v23_diag("WHITE_SHIELD #%u held %s: didx=%d luma=%d nbright=%d%%(prev=%u%%) edges=%d(prev=%u) blks=%d/8 wrows=%d",
                                 (unsigned)eid, shield_kind, didx,
                                 roi_mean_l, roi_nbright_pct, (unsigned)g_v23_probe.last_valid_nbright,
                                 roi_edges, (unsigned)g_v23_probe.last_valid_edges, roi_active_blks, streak_rows);
                    }
                }
            }
            g_v23_probe.shield_hold_frames++;
            g_v23_probe.shield_blocked++;
            if (out_shield_hold) *out_shield_hold = 1;
            return prev_night;
        }
        /* 持续超过 20 帧或 650ms 的真实浅白界面：自动放行并同步推进基准槽位，彻底杜绝再次锁死死循环（Issue #14） */
        g_v23_probe.shield_hold_frames = 0u;
        g_v23_probe.last_valid_slot    = cur_slot;
        g_v23_probe.last_valid_edges   = (uint16_t)roi_edges;
        g_v23_probe.last_valid_blks    = (uint8_t)roi_active_blks;
        g_v23_probe.last_valid_nbright = (uint8_t)roi_nbright_pct;
    } else {
        g_v23_probe.shield_hold_frames = 0u;
        if (roi_edges >= 45 && roi_active_blks >= 4) {
            g_v23_probe.last_valid_slot    = cur_slot;
            g_v23_probe.last_valid_edges   = (uint16_t)roi_edges;
            g_v23_probe.last_valid_blks    = (uint8_t)roi_active_blks;
            g_v23_probe.last_valid_nbright = (uint8_t)roi_nbright_pct;
        }
    }
    g_v23_probe.count = idx + 1u;

    int night = prev_night;
    if ((idx % 10u) == 0u) {
        uint32_t lsum = 0, lcnt = 0;
        for (int y = V23_PROBE_H / 4; y < (V23_PROBE_H * 3) / 4; y += 2) {
            const uint8_t *row = cur + (size_t)y * row_bytes;
            for (int x = V23_PROBE_W / 5; x < (V23_PROBE_W * 4) / 5; x += 4) {
                const uint8_t *p = row + (size_t)x * 4u;
                lsum += ((uint32_t)p[0] * 54u + (uint32_t)p[1] * 183u + (uint32_t)p[2] * 19u) >> 8;
                lcnt++;
            }
        }
        if (lcnt > 0) {
            int avg = (int)(lsum / lcnt);
            night = prev_night ? ((avg > 135) ? 0 : 1) : ((avg < 95) ? 1 : 0);
        }
    }

    /* 手动抽检触发：touch /tmp/dump_probe_ring 立即导出最近 4 帧拼接图 /tmp/probe_ring.ppm */
    struct stat st_dump;
    if (g_v23_probe.count >= 4u && stat("/tmp/dump_probe_ring", &st_dump) == 0 &&
        st_dump.st_mtime != g_v23_probe.last_dump_mt) {
        g_v23_probe.last_dump_mt = st_dump.st_mtime;
        int s4[4] = {
            (int)((g_v23_probe.count - 4u) & (V23_PROBE_RING - 1u)),
            (int)((g_v23_probe.count - 3u) & (V23_PROBE_RING - 1u)),
            (int)((g_v23_probe.count - 2u) & (V23_PROBE_RING - 1u)),
            cur_slot
        };
        v23_probe_write_ppm("/tmp/probe_ring.ppm", s4, 4);
        v23_diag("probe: manual 4-frame ring dumped to /tmp/probe_ring.ppm (count=%u)", g_v23_probe.count);
    }

    /* 自动脉冲异常捕获：
     * 1) 单帧孤立剧变 / 红绿爆色块 / 暗底白横条；
     * 2) 全天候（兼容白天浅白高德 #F5F3EE 底图与驻车低帧率）连续 1~5 帧结构坍塌型瞬态白闪回落捕获。 */
    if (g_v23_probe.count >= 3u && g_v23_probe.traps < 3u &&
        (g_v23_probe.last_trap_ms == 0ULL || now_ms - g_v23_probe.last_trap_ms >= 5000ULL)) {
        int trapped = 0;
        int s_prev = (int)((g_v23_probe.count - 3u) & (V23_PROBE_RING - 1u));
        int s_mid  = (int)((g_v23_probe.count - 2u) & (V23_PROBE_RING - 1u));
        int s_next = cur_slot;
        if (now_ms - g_v23_probe.ts_ms[s_prev] <= 12000ULL) {
            const uint8_t *bp = g_v23_probe.ring[s_prev];
            const uint8_t *bm = g_v23_probe.ring[s_mid];
            const uint8_t *bn = g_v23_probe.ring[s_next];
            uint32_t sum_pm = 0, sum_mn = 0, sum_pn = 0, scnt = 0;
            uint32_t chroma_spike = 0, white_rows = 0;
            for (int y = 0; y < V23_PROBE_H; y += 2) {
                uint32_t w_m = 0, w_p = 0, w_n = 0;
                for (int x = 0; x < V23_PROBE_W; x += 2) {
                    size_t off = ((size_t)y * V23_PROBE_W + (size_t)x) * 4u;
                    uint8_t pb = bp[off], pg = bp[off + 1], pr = bp[off + 2];
                    uint8_t mb = bm[off], mg = bm[off + 1], mr = bm[off + 2];
                    uint8_t nb = bn[off], ng = bn[off + 1], nr = bn[off + 2];
                    uint32_t dpm = (uint32_t)( abs((int)mr - (int)pr) + abs((int)mg - (int)pg) + abs((int)mb - (int)pb) );
                    uint32_t dmn = (uint32_t)( abs((int)mr - (int)nr) + abs((int)mg - (int)ng) + abs((int)mb - (int)nb) );
                    uint32_t dpn = (uint32_t)( abs((int)pr - (int)nr) + abs((int)pg - (int)ng) + abs((int)pb - (int)nb) );
                    sum_pm += dpm; sum_mn += dmn; sum_pn += dpn; scnt++;
                    if (v23_is_hot_chroma(mr, mg, mb) &&
                        !v23_is_hot_chroma(pr, pg, pb) &&
                        !v23_is_hot_chroma(nr, ng, nb)) {
                        chroma_spike++;
                    }
                    if (mr > 235u && mg > 235u && mb > 235u) w_m++;
                    if (pr > 235u && pg > 235u && pb > 235u) w_p++;
                    if (nr > 235u && ng > 235u && nb > 235u) w_n++;
                }
                if (w_m >= 60u && w_p < 20u && w_n < 20u) white_rows++;
            }
            if (scnt > 0) {
                uint32_t avg_pm = sum_pm / (scnt * 3u);
                uint32_t avg_mn = sum_mn / (scnt * 3u);
                uint32_t avg_pn = sum_pn / (scnt * 3u);
                int hit_impulse = (avg_pm >= 18u && avg_mn >= 18u && avg_pn <= 7u && avg_pm > avg_pn * 3u);
                int hit_chroma  = (chroma_spike >= 24u && avg_pn <= 10u);
                int hit_streak  = (white_rows >= 1u && avg_pn <= 10u);
                if (hit_impulse || hit_chroma || hit_streak) {
                    uint32_t tid = g_v23_probe.traps++;
                    g_v23_probe.last_trap_ms = now_ms;
                    char gpath[48];
                    snprintf(gpath, sizeof(gpath), "/tmp/glitch_%u.ppm", (unsigned)tid);
                    int s3[3] = { s_prev, s_mid, s_next };
                    v23_probe_write_ppm(gpath, s3, 3);
                    v23_diag("GLITCH_TRAP #%u saved %s: mid_didx=%d pm=%u mn=%u pn=%u chroma=%u wrows=%u",
                             (unsigned)tid, gpath, g_v23_probe.didx_hist[s_mid],
                             (unsigned)avg_pm, (unsigned)avg_mn, (unsigned)avg_pn,
                             (unsigned)chroma_spike, (unsigned)white_rows);
                    trapped = 1;
                }
            }
        }
        /* 多帧瞬态白闪检测（1~5 帧，基于纹理边缘坍塌 + 中性高亮占比，彻底修复白天 base_l>=243 恒为 0 的数学死区）： */
        if (!trapped && g_v23_probe.count >= 7u) {
            int cur_e = (int)g_v23_probe.edge_hist[cur_slot];
            int cur_l = (int)g_v23_probe.luma_hist[cur_slot];
            if (cur_e >= 45) {
                for (uint32_t span = 2u; span <= 6u; span++) {
                    int s_base = (int)((g_v23_probe.count - 1u - span) & (V23_PROBE_RING - 1u));
                    if (now_ms - g_v23_probe.ts_ms[s_base] > 15000ULL) break;
                    int base_e = (int)g_v23_probe.edge_hist[s_base];
                    int base_l = (int)g_v23_probe.luma_hist[s_base];
                    if (base_e >= 45 && abs(base_l - cur_l) <= 16) {
                        int peak_slot = -1, min_e = 65535, all_blank = 1;
                        for (uint32_t k = 1u; k < span; k++) {
                            int sk = (int)((g_v23_probe.count - 1u - k) & (V23_PROBE_RING - 1u));
                            int nbk = (int)g_v23_probe.nbright_pct[sk];
                            int lk  = (int)g_v23_probe.luma_hist[sk];
                            int ek  = (int)g_v23_probe.edge_hist[sk];
                            if (lk < 202 || nbk < 92 || ek > 55 || ek * 3 > base_e) {
                                all_blank = 0;
                                break;
                            }
                            if (ek < min_e) { min_e = ek; peak_slot = sk; }
                        }
                        if (all_blank && peak_slot >= 0) {
                            uint32_t tid = g_v23_probe.traps++;
                            g_v23_probe.last_trap_ms = now_ms;
                            char gpath[48];
                            snprintf(gpath, sizeof(gpath), "/tmp/glitch_%u.ppm", (unsigned)tid);
                            int s_last_flash = (int)((g_v23_probe.count - 2u) & (V23_PROBE_RING - 1u));
                            int s4[4] = { s_base, peak_slot, s_last_flash, cur_slot };
                            v23_probe_write_ppm(gpath, s4, 4);
                            v23_diag("WHITE_FLASH_TRAP #%u saved %s: span=%uframes base_e=%d min_e=%d cur_e=%d",
                                     (unsigned)tid, gpath, (unsigned)(span - 1u), base_e, min_e, cur_e);
                            break;
                        }
                    }
                }
            }
        }
    }
    return night;
}

/* 初始化 160x64 (40 KB) 纯 Pitch-Linear 伴生探针画板（零 OPENGL_ES2 标志，经典 v22 与 v23 GLES 模式共用） */
static void v23_probe_init_classic(void) {
    if (g_v23_probe.ready && g_v23_probe.pix) return;
    memset(&g_v23_probe, 0, sizeof(g_v23_probe));
    if (!g_dec.scr_ctx) return;
    if (screen_create_pixmap(&g_v23_probe.pix, g_dec.scr_ctx) == 0) {
        int fmt = SCREEN_FORMAT_RGBX8888;
        int p_usage = SCREEN_USAGE_READ | SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE;
        int p_sz[2] = { V23_PROBE_W, V23_PROBE_H };
        screen_set_pixmap_property_iv(g_v23_probe.pix, SCREEN_PROPERTY_FORMAT, &fmt);
        screen_set_pixmap_property_iv(g_v23_probe.pix, SCREEN_PROPERTY_USAGE, &p_usage);
        screen_set_pixmap_property_iv(g_v23_probe.pix, SCREEN_PROPERTY_BUFFER_SIZE, p_sz);
        int prc;
        do { prc = screen_create_pixmap_buffer(g_v23_probe.pix); } while (prc < 0 && errno == EINTR);
        if (prc == 0) {
            screen_get_pixmap_property_pv(g_v23_probe.pix, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)&g_v23_probe.buf);
            void *pp = NULL; int pst = 0;
            screen_get_buffer_property_pv(g_v23_probe.buf, SCREEN_PROPERTY_POINTER, &pp);
            screen_get_buffer_property_iv(g_v23_probe.buf, SCREEN_PROPERTY_STRIDE, &pst);
            if (pp && pst >= V23_PROBE_W * 4) {
                g_v23_probe.ptr = (uint8_t *)pp;
                g_v23_probe.stride = pst;
                g_v23_probe.ready = 1;
            }
        }
        if (!g_v23_probe.ready) {
            screen_destroy_pixmap(g_v23_probe.pix);
            g_v23_probe.pix = NULL;
        }
    }
}

static void v23_probe_enqueue_blit(int didx, const int *blit_attribs) {
    if (!g_v23_probe.ready || !g_v23_probe.buf || !blit_attribs || didx < 0 || didx >= MAX_SURFACES) return;
    int probe_attribs[] = {
        SCREEN_BLIT_SOURCE_X,           blit_attribs[1],
        SCREEN_BLIT_SOURCE_Y,           blit_attribs[3],
        SCREEN_BLIT_SOURCE_WIDTH,       blit_attribs[5],
        SCREEN_BLIT_SOURCE_HEIGHT,      blit_attribs[7],
        SCREEN_BLIT_DESTINATION_X,      0,
        SCREEN_BLIT_DESTINATION_Y,      0,
        SCREEN_BLIT_DESTINATION_WIDTH,  V23_PROBE_W,
        SCREEN_BLIT_DESTINATION_HEIGHT, V23_PROBE_H,
        SCREEN_BLIT_END
    };
    (void)screen_blit(g_dec.scr_ctx, g_v23_probe.buf, g_dec.decode_bufs[didx], probe_attribs);
}

static int v23_classic_should_shield(int didx, int have_clean_frame) {
    if (!g_v23_probe.ready) return 0;
    int hold = 0;
    g_v23_map.auto_night = v23_probe_scan_and_luma(didx, g_v23_map.auto_night, &hold);
    return (have_clean_frame && hold) ? 1 : 0;
}

/* 由 setup_screen() 在 g_v23_mode==1 末尾调用：创建离屏 pixmap（非零拷贝 1 块+3 槽 cpu_buf；零拷贝 5 块）+ 伴生探针画板，启动 GL 线程 */
static int v23_map_setup(int w, int h) {
    if (g_v23_map.initialized) return 0;
    if (g_term_req) return -1;
    v23_diag_reset();
    if (w <= 0) w = V23_CANVAS_W;
    if (h <= 0) h = V23_CANVAS_H;
    g_v23_map.width = w;
    g_v23_map.height = h;
    for (int i = 0; i < V23_MAP_SLOTS; i++) {
        g_v23_map.pix[i] = NULL;
        g_v23_map.buf[i] = NULL;
        g_v23_map.ptr[i] = NULL;
        g_v23_map.stride[i] = 0;
    }
    for (int i = 0; i < V23_CPU_SLOTS; i++) g_v23_map.cpu_buf[i] = NULL;
    g_v23_map.cpu_free = 0;
    g_v23_map.cpu_ready = 1;
    g_v23_map.cpu_front = 2;
    g_v23_map.copy_ms_ema = 0.0f;
    g_v23_map.last_copy_end_us = 0ULL;
    g_v23_map.free_idx = 0;
    g_v23_map.ready_idx = 1;
    g_v23_map.front_idx = 2;
    g_v23_map.retired1_idx = 3;
    g_v23_map.retired2_idx = 4;
    g_v23_map.has_fresh = 0;
    g_v23_map.seq = 0;
    g_v23_map.frames_in = 0;
    g_v23_map.auto_night = 1;
    g_v23_map.initialized = 0;
    g_v23_map.gl_started = 0;
    g_v23_stop = 0;

    /* 零闪屏提帧通道：
     * 1) 非零拷贝下默认仅建 1 块 nvmap 暂存 pix[0] + 3 槽常规缓存内存 cpu_buf[3]（解码线程预拷贝，
     *    省 ~15MB 连续显存并彻底卸载 GL 线程 uncached 读阻塞）；默认优先 16-bit RGB565 并严格核验
     *    screen_blit + cl_flush_blits_idle() 返回码，失败自动回退 RGBX8888；建 v23_map_rgba32 强制 32 位；
     * 2) 仅显式创建 v23_force_zerocopy（且无 v23_no_zerocopy）时才启用实验性 5 槽 EGLImage 零拷贝。 */
    int want_zc = ((access("/mnt/app/eso/bin/apps/cluster/v23_force_zerocopy", F_OK) == 0 ||
                    access("/tmp/v23_force_zerocopy", F_OK) == 0) &&
                   access("/mnt/app/eso/bin/apps/cluster/v23_no_zerocopy", F_OK) != 0 &&
                   access("/tmp/v23_no_zerocopy", F_OK) != 0);
    int force_rgba32 = (access("/mnt/app/eso/bin/apps/cluster/v23_map_rgba32", F_OK) == 0 ||
                        access("/tmp/v23_map_rgba32", F_OK) == 0);
    int use_565 = (!want_zc && !force_rgba32) ? 1 : 0;
    int fmt = use_565 ? SCREEN_FORMAT_RGB565 : SCREEN_FORMAT_RGBX8888;
    int sz[2] = { w, h };
    g_v23_map.zc_alloc = want_zc ? 1 : 0;
    g_v23_map.is_rgb565 = use_565;
    int n_pix = g_v23_map.zc_alloc ? V23_MAP_SLOTS : 1;
    v23_diag("v24.3.3 map_setup start %dx%d n_pix=%d cpu_slots=%d want_zc=%d try_rgb565=%d",
             w, h, n_pix, V23_CPU_SLOTS, want_zc, use_565);

    for (int i = 0; i < n_pix; i++) {
        if (screen_create_pixmap(&g_v23_map.pix[i], g_dec.scr_ctx) != 0) {
            v23_diag("v23: screen_create_pixmap[%d] failed errno=%d", i, errno);
            goto fail;
        }
        /* 纯 SCREEN_USAGE_OPENGL_ES2 (0x20)：绝不混入 READ/WRITE/NATIVE (0x0E)，驱动零报错且 GPU 零拷贝满帧 60fps */
        int usage = g_v23_map.zc_alloc ? SCREEN_USAGE_OPENGL_ES2
                                       : (SCREEN_USAGE_NATIVE | SCREEN_USAGE_WRITE | SCREEN_USAGE_READ);
        screen_set_pixmap_property_iv(g_v23_map.pix[i], SCREEN_PROPERTY_FORMAT, &fmt);
        screen_set_pixmap_property_iv(g_v23_map.pix[i], SCREEN_PROPERTY_USAGE, &usage);
        screen_set_pixmap_property_iv(g_v23_map.pix[i], SCREEN_PROPERTY_BUFFER_SIZE, sz);
        int rc;
        do { rc = screen_create_pixmap_buffer(g_v23_map.pix[i]); } while (rc < 0 && errno == EINTR);
        if (rc != 0 && g_v23_map.zc_alloc && i == 0) {
            g_v23_map.zc_alloc = 0;
            n_pix = 1;
            int fb_usage = SCREEN_USAGE_NATIVE | SCREEN_USAGE_WRITE | SCREEN_USAGE_READ;
            screen_set_pixmap_property_iv(g_v23_map.pix[i], SCREEN_PROPERTY_USAGE, &fb_usage);
            do { rc = screen_create_pixmap_buffer(g_v23_map.pix[i]); } while (rc < 0 && errno == EINTR);
        }
        if (rc == 0 && g_v23_map.is_rgb565 && i == 0) {
            /* 实机硬件自检：核验 RGB565 缓冲指针/步幅以及 VIC YV12->RGB565 screen_blit + flush 返回码，失败无感降级 RGBX8888 */
            screen_buffer_t tb = NULL;
            void *tp = NULL; int tst = 0;
            screen_get_pixmap_property_pv(g_v23_map.pix[0], SCREEN_PROPERTY_RENDER_BUFFERS, (void **)&tb);
            if (tb) {
                screen_get_buffer_property_pv(tb, SCREEN_PROPERTY_POINTER, &tp);
                screen_get_buffer_property_iv(tb, SCREEN_PROPERTY_STRIDE, &tst);
            }
            int blit_ok = (tb && tp && tst >= w * 2) ? 1 : 0;
            if (blit_ok && g_dec.decode_bufs[0]) {
                int probe_blit[] = {
                    SCREEN_BLIT_SOURCE_X, 0, SCREEN_BLIT_SOURCE_Y, 0,
                    SCREEN_BLIT_SOURCE_WIDTH, 16, SCREEN_BLIT_SOURCE_HEIGHT, 16,
                    SCREEN_BLIT_DESTINATION_X, 0, SCREEN_BLIT_DESTINATION_Y, 0,
                    SCREEN_BLIT_DESTINATION_WIDTH, 16, SCREEN_BLIT_DESTINATION_HEIGHT, 16,
                    SCREEN_BLIT_END
                };
                int brc = screen_blit(g_dec.scr_ctx, tb, g_dec.decode_bufs[0], probe_blit);
                int frc = cl_flush_blits_idle();
                if (brc != 0 || frc != 0) {
                    v23_diag("v24.3.2: YV12->RGB565 probe failed brc=%d frc=%d errno=%d -> fallback RGBX8888", brc, frc, errno);
                    blit_ok = 0;
                }
            }
            if (!blit_ok) {
                screen_destroy_pixmap(g_v23_map.pix[0]);
                g_v23_map.pix[0] = NULL;
                g_v23_map.is_rgb565 = 0;
                fmt = SCREEN_FORMAT_RGBX8888;
                if (screen_create_pixmap(&g_v23_map.pix[0], g_dec.scr_ctx) != 0) {
                    v23_diag("v23: fallback RGBX8888 create_pixmap[0] failed errno=%d", errno);
                    goto fail;
                }
                screen_set_pixmap_property_iv(g_v23_map.pix[0], SCREEN_PROPERTY_FORMAT, &fmt);
                screen_set_pixmap_property_iv(g_v23_map.pix[0], SCREEN_PROPERTY_USAGE, &usage);
                screen_set_pixmap_property_iv(g_v23_map.pix[0], SCREEN_PROPERTY_BUFFER_SIZE, sz);
                do { rc = screen_create_pixmap_buffer(g_v23_map.pix[0]); } while (rc < 0 && errno == EINTR);
            } else {
                v23_diag("v24.3.2: YV12->RGB565 hardware probe ok (stride=%d)", tst);
            }
        } else if (rc != 0 && g_v23_map.is_rgb565 && i == 0) {
            v23_diag("v24.3.2: RGB565 pixmap alloc failed rc=%d errno=%d -> fallback RGBX8888", rc, errno);
            screen_destroy_pixmap(g_v23_map.pix[0]);
            g_v23_map.pix[0] = NULL;
            g_v23_map.is_rgb565 = 0;
            fmt = SCREEN_FORMAT_RGBX8888;
            if (screen_create_pixmap(&g_v23_map.pix[0], g_dec.scr_ctx) != 0) goto fail;
            screen_set_pixmap_property_iv(g_v23_map.pix[0], SCREEN_PROPERTY_FORMAT, &fmt);
            screen_set_pixmap_property_iv(g_v23_map.pix[0], SCREEN_PROPERTY_USAGE, &usage);
            screen_set_pixmap_property_iv(g_v23_map.pix[0], SCREEN_PROPERTY_BUFFER_SIZE, sz);
            do { rc = screen_create_pixmap_buffer(g_v23_map.pix[0]); } while (rc < 0 && errno == EINTR);
        }
        if (rc != 0) {
            v23_diag("v23: pixmap_buffer[%d] failed rc=%d errno=%d", i, rc, errno);
            goto fail;
        }
        g_v23_map.buf[i] = NULL;
        screen_get_pixmap_property_pv(g_v23_map.pix[i], SCREEN_PROPERTY_RENDER_BUFFERS, (void **)&g_v23_map.buf[i]);
        if (!g_v23_map.buf[i]) {
            v23_diag("v23: pixmap[%d] RENDER_BUFFERS NULL", i);
            goto fail;
        }
        if (!g_v23_map.zc_alloc) {
            void *p = NULL; int st = 0;
            int min_st = w * (g_v23_map.is_rgb565 ? 2 : 4);
            screen_get_buffer_property_pv(g_v23_map.buf[i], SCREEN_PROPERTY_POINTER, &p);
            screen_get_buffer_property_iv(g_v23_map.buf[i], SCREEN_PROPERTY_STRIDE, &st);
            if (!p || st < min_st) {
                v23_diag("v23: pixmap[%d] CPU mapping invalid (ptr=%p stride=%d min=%d)", i, p, st, min_st);
                goto fail;
            }
            g_v23_map.ptr[i] = (uint8_t *)p;
            g_v23_map.stride[i] = st;
            memset(p, 0, (size_t)st * (size_t)h);
        } else {
            g_v23_map.ptr[i] = NULL;
            g_v23_map.stride[i] = 0;
        }
    }

    /* 非零拷贝路径分配 3 槽常规 cached RAM 缓冲环，供解码线程预拷贝、GL 线程直传 glTexSubImage2D */
    if (!g_v23_map.zc_alloc) {
        size_t bpp = g_v23_map.is_rgb565 ? 2u : 4u;
        size_t csz = (size_t)w * (size_t)h * bpp;
        for (int c = 0; c < V23_CPU_SLOTS; c++) {
            g_v23_map.cpu_buf[c] = (uint8_t *)calloc(1, csz);
            if (!g_v23_map.cpu_buf[c]) {
                v23_diag("v23: cpu_buf[%d] alloc failed (%u bytes)", c, (unsigned)csz);
                goto fail;
            }
        }
    }

    v23_probe_init_classic();

    /* 在启动独立 GL 线程跨上下文执行 eglCreateImageKHR 前，强制将 g_dec.scr_ctx 上的 pixmap 提交到服务端就绪 */
    screen_flush_context(g_dec.scr_ctx, SCREEN_WAIT_IDLE);
    v23_diag("v23: %d pixmap(s) + %d cpu_buf(s) ready (zc_alloc=%d rgb565=%d stride0=%d ptr0=%p) probe=%d (%dx%d stride=%d)",
             n_pix, g_v23_map.zc_alloc ? 0 : V23_CPU_SLOTS,
             g_v23_map.zc_alloc, g_v23_map.is_rgb565, g_v23_map.stride[0], (void *)g_v23_map.ptr[0],
             g_v23_probe.ready, V23_PROBE_W, V23_PROBE_H, g_v23_probe.stride);

    g_v23_map.initialized = 1;
    pthread_attr_t pattr;
    pthread_attr_init(&pattr);
    pthread_attr_setstacksize(&pattr, 1024u * 1024u); /* 显式 1 MB 栈，防 QNX 默认子线程小栈溢出 */
    int pt_rc = pthread_create(&g_v23_map.gl_tid, &pattr, v23_render_thread_entry, (void *)(intptr_t)1);
    pthread_attr_destroy(&pattr);
    if (pt_rc != 0) {
        v23_diag("v23: pthread_create render thread failed rc=%d", pt_rc);
        goto fail;
    }
    g_v23_map.gl_started = 1;
    /* 解码+拷帧主线程礼貌降 1 级优先级，把 CPU/总线绝对通道让给 dio_manager 无线音频与 ChaCha20 解密（#19） */
    v23_lower_thread_priority(1);
    v23_diag("v23: gl render thread spawned (stack=1MB, isolated own_ctx)");
    return 0;

fail:
    if (g_v23_probe.pix) {
        screen_destroy_pixmap(g_v23_probe.pix);
        g_v23_probe.pix = NULL;
        g_v23_probe.buf = NULL;
        g_v23_probe.ptr = NULL;
        g_v23_probe.ready = 0;
    }
    for (int k = 0; k < V23_MAP_SLOTS; k++) {
        if (g_v23_map.pix[k]) {
            screen_destroy_pixmap(g_v23_map.pix[k]);
            g_v23_map.pix[k] = NULL;
            g_v23_map.buf[k] = NULL;
            g_v23_map.ptr[k] = NULL;
            g_v23_map.stride[k] = 0;
        }
    }
    for (int k = 0; k < V23_CPU_SLOTS; k++) {
        if (g_v23_map.cpu_buf[k]) {
            free(g_v23_map.cpu_buf[k]);
            g_v23_map.cpu_buf[k] = NULL;
        }
    }
    g_v23_map.initialized = 0;
    g_v23_map.gl_started = 0;
    return -1;
}

static void v23_map_shutdown(void) {
    g_v23_stop = 1;
    if (g_v23_map.gl_started) {
        pthread_join(g_v23_map.gl_tid, NULL);
        g_v23_map.gl_started = 0;
    }
    if (g_v23_probe.pix) {
        screen_destroy_pixmap(g_v23_probe.pix);
        g_v23_probe.pix = NULL;
        g_v23_probe.buf = NULL;
        g_v23_probe.ptr = NULL;
        g_v23_probe.ready = 0;
    }
    if (g_v23_map.initialized) {
        for (int i = 0; i < V23_MAP_SLOTS; i++) {
            if (g_v23_map.pix[i]) {
                screen_destroy_pixmap(g_v23_map.pix[i]);
                g_v23_map.pix[i] = NULL;
                g_v23_map.buf[i] = NULL;
                g_v23_map.ptr[i] = NULL;
            }
        }
        for (int c = 0; c < V23_CPU_SLOTS; c++) {
            if (g_v23_map.cpu_buf[c]) {
                free(g_v23_map.cpu_buf[c]);
                g_v23_map.cpu_buf[c] = NULL;
            }
        }
        g_v23_map.initialized = 0;
    }
}

/* 由 cb_display_picture() 在 g_v23_mode==1 时调用（仅运行在解码主线程，独占 g_dec.scr_ctx）：
 * - 非零拷贝（zc_alloc==0）：带两级防 SHM 堆积背压护栏；固定 blit 至唯一暂存槽 pix[0] 并严格校验
 *   cl_flush_blits_idle() 返回码，通过白帧护盾后把 uncached VRAM 预拷贝进 cached cpu_buf[cpu_free] 交换给 GL 线程；
 * - 零拷贝（zc_alloc==1）：沿用 5 槽纯 OPENGL_ES2 两级退役池并严格校验 VIC flush 返回码。 */
static int v23_map_on_decoded_frame(int didx, const int *blit_attribs) {
    if (!g_v23_map.initialized || didx < 0 || didx >= MAX_SURFACES) return 0;

    if (!g_v23_map.zc_alloc) {
        /* 背压护栏①：每次回调实时读取 SHM 当前积压字节，超过 256 KB 立即跳过 blit+拷贝，优先排空 H.264 环防撑爆 2MB 环 */
        if (g_v23_map.frames_in > 0u && cl_shm_live_backlog() > 262144u) {
            return 0;
        }
        if (!g_v23_map.buf[0] || !g_v23_map.ptr[0]) return 0;
        int rc = screen_blit(g_dec.scr_ctx, g_v23_map.buf[0], g_dec.decode_bufs[didx], blit_attribs);
        if (rc == 0) {
            v23_probe_enqueue_blit(didx, blit_attribs);
        }
        int frc = cl_flush_blits_idle();
        if (rc != 0 || frc != 0) {
            rdbg_err("v23_map_on_decoded_frame: VIC blit/flush failed rc=%d frc=%d errno=%d didx=%d\n", rc, frc, errno, didx);
            return 0;
        }

        int night = g_v23_map.auto_night;
        int shield_hold = 0;
        if (g_v23_probe.ready) {
            night = v23_probe_scan_and_luma(didx, night, &shield_hold);
            if (shield_hold && g_v23_map.frames_in > 0u) {
                return 0;
            }
        } else if (!g_v23_map.is_rgb565 && (g_v23_map.frames_in % 10u) == 0u &&
                   g_v23_map.ptr[0] && g_v23_map.stride[0] >= g_v23_map.width * 4) {
            night = v23_detect_night_rgbx(g_v23_map.ptr[0], g_v23_map.width, g_v23_map.height,
                                          g_v23_map.stride[0], night);
        }

        /* 背压护栏②：GL 线程尚未取走上一帧就绪图（has_fresh==1）时，跳过本次 uncached VRAM 拷贝 */
        pthread_mutex_lock(&g_v23_map.mx);
        int skip_copy = (g_v23_map.frames_in > 0u && g_v23_map.has_fresh);
        int cslot = g_v23_map.cpu_free;
        float cur_copy_ema = g_v23_map.copy_ms_ema;
        uint64_t prev_copy_end = g_v23_map.last_copy_end_us;
        g_v23_map.auto_night = night;
        pthread_mutex_unlock(&g_v23_map.mx);
        if (skip_copy) return 1;

        /* 背压护栏③（#19 高码率突发保护）：当 uncached 拷贝均值 >= 32ms 说明总线/CPU 已进入高码率拥堵态，
         * 按 copy_ms_ema * 1.5（45~120ms）拉开拷帧冷却间隔并让出时间片给 dio_manager 无线音乐；常规工况 (<32ms) 零限流。 */
        uint64_t tc0 = v23_now_us();
        if (g_v23_map.frames_in > 0u && cur_copy_ema >= 32.0f && prev_copy_end > 0ULL) {
            uint64_t min_gap_us = (uint64_t)(cur_copy_ema * 1500.0f);
            if (min_gap_us < 45000ULL)  min_gap_us = 45000ULL;
            if (min_gap_us > 120000ULL) min_gap_us = 120000ULL;
            if (tc0 >= prev_copy_end && (tc0 - prev_copy_end) < min_gap_us) {
                sched_yield();
                return 1;
            }
        }

        uint8_t *dst = g_v23_map.cpu_buf[cslot];
        const uint8_t *src = g_v23_map.ptr[0];
        int st = g_v23_map.stride[0];
        int bpp = g_v23_map.is_rgb565 ? 2 : 4;
        size_t row_bytes = (size_t)g_v23_map.width * (size_t)bpp;
        if (!dst || !src || st < (int)row_bytes) return 0;

        if (st == (int)row_bytes) {
            memcpy(dst, src, row_bytes * (size_t)g_v23_map.height);
        } else {
            for (int y = 0; y < g_v23_map.height; y++) {
                memcpy(dst + (size_t)y * row_bytes, src + (size_t)y * (size_t)st, row_bytes);
            }
        }
        uint64_t tc1 = v23_now_us();
        float c_ms = (float)(tc1 - tc0) * 0.001f;

        pthread_mutex_lock(&g_v23_map.mx);
        int old_ready = g_v23_map.cpu_ready;
        g_v23_map.cpu_ready = cslot;
        g_v23_map.cpu_free = old_ready;
        g_v23_map.has_fresh = 1;
        g_v23_map.seq++;
        g_v23_map.frames_in++;
        g_v23_map.auto_night = night;
        g_v23_map.copy_ms_ema = (g_v23_map.copy_ms_ema <= 0.01f) ? c_ms : (g_v23_map.copy_ms_ema * 0.8f + c_ms * 0.2f);
        g_v23_map.last_copy_end_us = tc1;
        pthread_mutex_unlock(&g_v23_map.mx);
        return 1;
    }

    int slot = g_v23_map.free_idx;
    int rc = screen_blit(g_dec.scr_ctx, g_v23_map.buf[slot], g_dec.decode_bufs[didx], blit_attribs);
    if (rc == 0) {
        v23_probe_enqueue_blit(didx, blit_attribs);
    }
    int frc = cl_flush_blits_idle();
    if (rc != 0 || frc != 0) {
        rdbg_err("v23_map_on_decoded_frame: zc VIC blit/flush failed rc=%d frc=%d errno=%d slot=%d didx=%d\n",
                 rc, frc, errno, slot, didx);
        return 0;
    }

    int night = g_v23_map.auto_night;
    int shield_hold = 0;
    if (g_v23_probe.ready) {
        night = v23_probe_scan_and_luma(didx, night, &shield_hold);
        if (shield_hold && g_v23_map.frames_in > 0u) {
            return 0;
        }
    }

    pthread_mutex_lock(&g_v23_map.mx);
    int old_ready = g_v23_map.ready_idx;
    g_v23_map.ready_idx = slot;
    g_v23_map.free_idx = old_ready;
    g_v23_map.has_fresh = 1;
    g_v23_map.seq++;
    g_v23_map.frames_in++;
    g_v23_map.auto_night = night;
    pthread_mutex_unlock(&g_v23_map.mx);
    return 1;
}

/* ---- GLSL ES 1.00 硬件着色器源码 ---- */
static const char *v23_vs_solid =
    "attribute vec2 a_pos;\n"
    "attribute vec4 a_col;\n"
    "varying vec4 v_col;\n"
    "void main() { gl_Position = vec4(a_pos, 0.0, 1.0); v_col = a_col; }\n";

static const char *v23_fs_solid =
    "precision mediump float;\n"
    "varying vec4 v_col;\n"
    "void main() { gl_FragColor = v_col; }\n";

static const char *v23_vs_quad =
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_uv;\n"
    "varying vec2 v_uv;\n"
    "void main() { gl_Position = vec4(a_pos, 0.0, 1.0); v_uv = a_uv; }\n";

/* SDF 圆角矩形 + 渐变 + 描边 + 外发光 */
static const char *v23_fs_rrect =
    "precision mediump float;\n"
    "varying vec2 v_uv;\n"
    "uniform vec2  u_size;\n"
    "uniform float u_rad;\n"
    "uniform float u_stroke_w;\n"
    "uniform float u_glow;\n"
    "uniform float u_grad_h;\n"
    "uniform vec4  u_fill1;\n"
    "uniform vec4  u_fill2;\n"
    "uniform vec4  u_stroke;\n"
    "uniform vec4  u_glow_col;\n"
    "void main() {\n"
    "  vec2 half_s = u_size * 0.5;\n"
    "  vec2 p = (v_uv - 0.5) * (u_size + vec2(u_glow * 2.0));\n"
    "  float r = min(u_rad, min(half_s.x, half_s.y));\n"
    "  vec2 q = abs(p) - (half_s - vec2(r));\n"
    "  float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;\n"
    "  vec4 outc = vec4(0.0);\n"
    "  if (u_glow > 0.5 && d > 0.0 && u_glow_col.a > 0.001) {\n"
    "    float ga = exp(-d * 3.0 / u_glow) * u_glow_col.a * 0.55;\n"
    "    outc = vec4(u_glow_col.rgb, ga);\n"
    "  }\n"
    "  float fill_m = 1.0 - smoothstep(-0.75, 0.75, d);\n"
    "  if (u_fill1.a > 0.001 && fill_m > 0.001) {\n"
    "    float gt = clamp((u_grad_h > 0.5 ? (p.x / max(1.0, u_size.x)) : (p.y / max(1.0, u_size.y))) + 0.5, 0.0, 1.0);\n"
    "    vec4 fc = mix(u_fill1, u_fill2, gt);\n"
    "    outc = mix(outc, fc, fill_m);\n"
    "  }\n"
    "  if (u_stroke.a > 0.001 && u_stroke_w > 0.1) {\n"
    "    float sm = (1.0 - smoothstep(-0.75, 0.75, abs(d + u_stroke_w * 0.5) - u_stroke_w * 0.5));\n"
    "    outc = mix(outc, u_stroke, sm * u_stroke.a);\n"
    "  }\n"
    "  if (outc.a < 0.002) discard;\n"
    "  gl_FragColor = outc;\n"
    "}\n";

/* SDF 抗锯齿圆/圆环 + 外发光 */
static const char *v23_fs_circle =
    "precision mediump float;\n"
    "varying vec2 v_uv;\n"
    "uniform float u_r;\n"
    "uniform float u_stroke_w;\n"
    "uniform float u_glow;\n"
    "uniform vec4  u_fill;\n"
    "uniform vec4  u_stroke;\n"
    "uniform vec4  u_glow_col;\n"
    "void main() {\n"
    "  float pad = u_r + u_stroke_w + u_glow + 2.0;\n"
    "  vec2 p = (v_uv - 0.5) * (pad * 2.0);\n"
    "  float d = length(p) - u_r;\n"
    "  vec4 outc = vec4(0.0);\n"
    "  if (u_glow > 0.5 && d > 0.0 && u_glow_col.a > 0.001) {\n"
    "    float ga = exp(-d * 3.0 / u_glow) * u_glow_col.a * 0.55;\n"
    "    outc = vec4(u_glow_col.rgb, ga);\n"
    "  }\n"
    "  if (u_fill.a > 0.001) {\n"
    "    float fm = 1.0 - smoothstep(-0.75, 0.75, d);\n"
    "    outc = mix(outc, u_fill, fm);\n"
    "  }\n"
    "  if (u_stroke.a > 0.001 && u_stroke_w > 0.1) {\n"
    "    float sm = 1.0 - smoothstep(-0.75, 0.75, abs(d) - u_stroke_w * 0.5);\n"
    "    outc = mix(outc, u_stroke, sm * u_stroke.a);\n"
    "  }\n"
    "  if (outc.a < 0.002) discard;\n"
    "  gl_FragColor = outc;\n"
    "}\n";

/* CarPlay 地图纹理着色器（居中保比例裁剪 + 圆角/圆形蒙版 + 暗角 + 描边 + BGRA/RGBA 通道纠正） */
static const char *v23_fs_map =
    "precision mediump float;\n"
    "varying vec2 v_uv;\n"
    "uniform sampler2D u_tex;\n"
    "uniform vec2  u_size;\n"
    "uniform vec4  u_crop;      /* (u0, v0, du, dv) */\n"
    "uniform float u_rad;\n"
    "uniform float u_is_circle;\n"
    "uniform float u_alpha;\n"
    "uniform float u_vignette;\n"
    "uniform float u_border_w;\n"
    "uniform vec4  u_border_col;\n"
    "uniform float u_swap_rb;\n"
    "void main() {\n"
    "  vec2 half_s = u_size * 0.5;\n"
    "  vec2 p = (v_uv - 0.5) * u_size;\n"
    "  float d;\n"
    "  if (u_is_circle > 0.5) {\n"
    "    d = length(p) - min(half_s.x, half_s.y);\n"
    "  } else {\n"
    "    float r = min(u_rad, min(half_s.x, half_s.y));\n"
    "    vec2 q = abs(p) - (half_s - vec2(r));\n"
    "    d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;\n"
    "  }\n"
    "  float mask = 1.0 - smoothstep(-0.75, 0.75, d);\n"
    "  if (mask < 0.002) discard;\n"
    "  vec2 muv = u_crop.xy + v_uv * u_crop.zw;\n"
    "  vec4 tc = texture2D(u_tex, muv);\n"
    "  vec3 rgb = (u_swap_rb > 0.5) ? vec3(tc.b, tc.g, tc.r) : tc.rgb;\n"
    "  if (u_vignette > 0.001) {\n"
    "    float vd = length((v_uv - 0.5) * 2.0);\n"
    "    float vf = clamp((vd - 0.5) / 0.85, 0.0, 1.0) * min(0.95, u_vignette);\n"
    "    rgb = mix(rgb, vec3(0.024, 0.035, 0.059), vf);\n"
    "  }\n"
    "  vec4 outc = vec4(rgb, mask * u_alpha);\n"
    "  if (u_border_w > 0.1 && u_border_col.a > 0.001) {\n"
    "    float bm = 1.0 - smoothstep(-0.75, 0.75, abs(d + u_border_w * 0.5) - u_border_w * 0.5);\n"
    "    outc = mix(outc, vec4(u_border_col.rgb, u_border_col.a * mask), bm);\n"
    "  }\n"
    "  gl_FragColor = outc;\n"
    "}\n";

/* RGBA 信息框/导航卡贴图（dash.c / navbox.c 写小端 0xAARRGGBB = BGRA 字节序，需互换 R/B） */
static const char *v23_fs_bgra =
    "precision mediump float;\n"
    "varying vec2 v_uv;\n"
    "uniform sampler2D u_tex;\n"
    "uniform float u_alpha;\n"
    "void main() {\n"
    "  vec4 c = texture2D(u_tex, v_uv);\n"
    "  gl_FragColor = vec4(c.b, c.g, c.r, c.a * u_alpha);\n"
    "}\n";

/* GL_ALPHA 动态 TTF 字体图集着色器 */
static const char *v23_fs_alpha_text =
    "precision mediump float;\n"
    "varying vec2 v_uv;\n"
    "uniform sampler2D u_tex;\n"
    "uniform vec4 u_col;\n"
    "void main() {\n"
    "  float a = texture2D(u_tex, v_uv).a;\n"
    "  if (a < 0.005) discard;\n"
    "  gl_FragColor = vec4(u_col.rgb, u_col.a * a);\n"
    "}\n";

/* ---- 编译与校验 GLES2 Shader（带完整错误捕获，绝不让坏皮肤搞崩驱动） ---- */
static GLuint v23_compile_prog(const char *vs_s, const char *fs_s, char *err_out, size_t err_cap) {
    if (err_out && err_cap) err_out[0] = '\0';
    GLuint vs = gl_CreateShader(GL_VERTEX_SHADER);
    gl_ShaderSource(vs, 1, &vs_s, NULL);
    gl_CompileShader(vs);
    GLint ok = 1;
    if (v23gl.GetShaderiv) v23gl.GetShaderiv(vs, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        if (err_out && err_cap && v23gl.GetShaderInfoLog)
            v23gl.GetShaderInfoLog(vs, (GLsizei)err_cap - 1, NULL, err_out);
        if (v23gl.DeleteShader) v23gl.DeleteShader(vs);
        return 0;
    }

    GLuint fs = gl_CreateShader(GL_FRAGMENT_SHADER);
    gl_ShaderSource(fs, 1, &fs_s, NULL);
    gl_CompileShader(fs);
    ok = 1;
    if (v23gl.GetShaderiv) v23gl.GetShaderiv(fs, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        if (err_out && err_cap && v23gl.GetShaderInfoLog)
            v23gl.GetShaderInfoLog(fs, (GLsizei)err_cap - 1, NULL, err_out);
        if (v23gl.DeleteShader) { v23gl.DeleteShader(vs); v23gl.DeleteShader(fs); }
        return 0;
    }

    GLuint prog = gl_CreateProgram();
    gl_AttachShader(prog, vs);
    gl_AttachShader(prog, fs);
    gl_LinkProgram(prog);
    ok = 1;
    if (v23gl.GetProgramiv) v23gl.GetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (v23gl.DeleteShader) { v23gl.DeleteShader(vs); v23gl.DeleteShader(fs); }
    if (!ok) {
        if (err_out && err_cap && v23gl.GetProgramInfoLog)
            v23gl.GetProgramInfoLog(prog, (GLsizei)err_cap - 1, NULL, err_out);
        if (v23gl.DeleteProgram) v23gl.DeleteProgram(prog);
        return 0;
    }
    return prog;
}

/* ---- 共享 GLES2 TTF 动态字形图集 (1024x1024 GL_ALPHA，512 槽 + O(1) 哈希表，复用 navbox.c 原厂 TTF) ---- */
#define V23_ATLAS_SZ     1024
#define V23_ATLAS_MAX    512
#define V23_ATLAS_HSZ    1024
#define V23_ATLAS_HMASK  (V23_ATLAS_HSZ - 1)

typedef struct {
    uint32_t cp;
    uint16_t px;
    uint8_t  bold;
    uint8_t  used;
    int      w, h, xoff, yoff, adv;
    float    u0, v0, u1, v1;
} v23_aglyph_t;

typedef struct {
    GLuint       tex;
    int          cur_x, cur_y, row_h;
    v23_aglyph_t slots[V23_ATLAS_MAX];
    uint16_t     htab[V23_ATLAS_HSZ]; /* 存 slot_index + 1，0 表示空槽 */
    int          count;
    int          inited;
} v23_atlas_t;

static inline uint32_t v23_atlas_hash(uint32_t cp, uint16_t px, uint8_t bold) {
    return ((cp * 2654435761u) ^ ((uint32_t)px * 40503u) ^ ((uint32_t)bold * 97u)) & V23_ATLAS_HMASK;
}

static void v23_atlas_reset(v23_atlas_t *at) {
    at->cur_x = 2; at->cur_y = 2; at->row_h = 0;
    at->count = 0;
    memset(at->slots, 0, sizeof(at->slots));
    memset(at->htab, 0, sizeof(at->htab));
}

static void v23_atlas_init(v23_atlas_t *at) {
    memset(at, 0, sizeof(*at));
    /* 首帧前仅加载轻量的拉丁/数字字体；十几 MB 的 ZYHei 中文字库推迟到 cl_render_ready 写出后异步加载（#19） */
    nav_fonts_init_latin_once();
    gl_GenTextures(1, &at->tex);
    gl_BindTexture(GL_TEXTURE_2D, at->tex);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    /* 严禁 glTexImage2D(NULL)：分配全零 1MB 缓冲安全初始化 Tegra K1 纹理 */
    uint8_t *zeros = (uint8_t *)calloc((size_t)V23_ATLAS_SZ * (size_t)V23_ATLAS_SZ, 1);
    if (zeros) {
        if (v23gl.PixelStorei) v23gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
        gl_TexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, V23_ATLAS_SZ, V23_ATLAS_SZ, 0, GL_ALPHA, GL_UNSIGNED_BYTE, zeros);
        free(zeros);
    }
    v23_atlas_reset(at);
    at->inited = 1;
}

#include "v23_media.h"

/* ---- 预缓存全部内置与用户 Shader 的 Attrib / Uniform 句柄（渲染循环零字符串查询） ---- */
typedef struct {
    GLint solid_pos, solid_col;
    GLint rrect_pos, rrect_uv, rrect_size, rrect_rad, rrect_sw, rrect_glow, rrect_gradh, rrect_f1, rrect_f2, rrect_st, rrect_gc;
    GLint circ_pos, circ_uv, circ_r, circ_sw, circ_glow, circ_fill, circ_st, circ_gc;
    GLint map_pos, map_uv, map_tex, map_size, map_crop, map_rad, map_circ, map_alpha, map_vig, map_bw, map_bc, map_swap;
    GLint bgra_pos, bgra_uv, bgra_tex, bgra_alpha;
    GLint text_pos, text_uv, text_tex, text_col;
    GLint usr_pos, usr_uv, usr_res, usr_time, usr_rpm, usr_spd, usr_pwr, usr_ped, usr_brk, usr_g, usr_map, usr_night;
} v23_locs_t;

/* ---- 渲染器总上下文（持有全部 GL 程序、纹理、当前帧总线与沙盒状态） ---- */
typedef struct {
    EGLDisplay edpy;
    int win_w, win_h;

    GLuint prog_solid, prog_rrect, prog_circle, prog_map, prog_bgra, prog_text;
    GLuint prog_user;
    v23_locs_t loc;
    GLuint cur_prog;
    GLuint cur_tex0;
    int    user_shader_ok;
    char   shader_err[256];

    /* CarPlay 地图纹理（v24.3.2：默认全图上传 + 解码线程 cached 预拷贝 + 3 槽私有纹理池，建 v23_map_roi 才启实验局部 ROI） */
    int      map_has_stream;
    int      map_zero_copy;
    int      map_rgb565;
    int      use_roi;
    GLuint   map_tex[V23_MAP_SLOTS];
    void    *map_egl_img[V23_MAP_SLOTS];
    GLuint   map_tex_fb[V23_MAP_FB_BUFS];
    int      map_fb_idx;
    uint8_t *map_tight_buf;
    uint32_t map_last_seq;
    int      map_active_slot;
    int      map_ever_flipped;
    int      map_w, map_h;
    int      map_roi_valid, map_roi_x0, map_roi_y0, map_roi_x1, map_roi_y1;
    int      frame_roi_valid, frame_roi_x0, frame_roi_y0, frame_roi_x1, frame_roi_y1;
    int      fb_cov_x0[V23_MAP_FB_BUFS], fb_cov_y0[V23_MAP_FB_BUFS];
    int      fb_cov_x1[V23_MAP_FB_BUFS], fb_cov_y1[V23_MAP_FB_BUFS];
    int      map_full_upload_rem;
    int      map_last_up_w, map_last_up_h;
    float    map_up_ms_ema;
    float    map_copy_ms;
    int      map_skip_budget;
    int      win_bufs;
    int      gl_finish;       /* 0=默认关闭, 2=建 v23_gl_finish 强制每帧执行 */
    int      always_clear;    /* 1=建 v23_always_clear 关闭 pending_clear 跳过优化，恢复每帧显式 glClear（#14） */
    int      pending_clear;
    int      force_clear_next;/* skip_swap 后强制下一帧清屏，杜绝超时半成品残留 */
    int      did_clear;
    float    clear_r, clear_g, clear_b, clear_a;
    double   last_gl_finish_ms;

    /* dash.c 信息框纹理[0..1]（按皮肤实际调用 drawDashBox 惰性上传，#32）+ navbox.c 导航卡纹理 */
    GLuint dash_tex[2];
    int    dash_en[2], dash_w[2], dash_h[2], dash_dirty[2];
    GLuint nav_tex;
    int    nav_w, nav_h;

    v23_atlas_t     atlas;
    v23_media_ctx_t media;
    v23_bus_t       cur_bus;

    /* 顶部安全提示横幅 */
    char     banner_text[320];
    int      banner_level; /* 0=info, 1=warn, 2=err */
    uint64_t banner_until_us;
} v23_gl_ctx_t;

/* 孤立旧图集纹理存储（glTexImage2D 全零缓冲）并同步 gc->cur_tex0，防帧中覆写或纹理状态错位 */
static void v23_atlas_orphan_and_reset(v23_gl_ctx_t *gc, int mid_frame) {
    if (!gc || !gc->atlas.inited || !gc->atlas.tex) return;
    if (mid_frame && v23gl.Finish) {
        v23gl.Finish();
    }
    v23_atlas_reset(&gc->atlas);
    gl_ActiveTexture(GL_TEXTURE0);
    gl_BindTexture(GL_TEXTURE_2D, gc->atlas.tex);
    gc->cur_tex0 = gc->atlas.tex;
    uint8_t *zeros = (uint8_t *)calloc((size_t)V23_ATLAS_SZ * (size_t)V23_ATLAS_SZ, 1);
    if (zeros) {
        if (v23gl.PixelStorei) v23gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
        gl_TexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, V23_ATLAS_SZ, V23_ATLAS_SZ, 0, GL_ALPHA, GL_UNSIGNED_BYTE, zeros);
        free(zeros);
    }
}

/* 帧头高水位检查（槽位 >= 75% 或行高 cur_y >= 75%），在任何文字绘制前安全重置并孤立旧存储 */
static void v23_atlas_maybe_reset_frame_start(v23_gl_ctx_t *gc) {
    if (!gc || !gc->atlas.inited) return;
    if (gc->atlas.count >= (V23_ATLAS_MAX * 3) / 4 ||
        gc->atlas.cur_y >= (V23_ATLAS_SZ * 3) / 4) {
        v23_atlas_orphan_and_reset(gc, 0);
    }
}

static const v23_aglyph_t *v23_atlas_get(v23_gl_ctx_t *gc, uint32_t cp, int px, int bold) {
    if (!gc || !gc->atlas.inited) return NULL;
    v23_atlas_t *at = &gc->atlas;
    if (px < 10) px = 10;
    if (px > 180) px = 180;
    uint16_t upx = (uint16_t)px;
    uint8_t  ubd = (uint8_t)(bold ? 1 : 0);

    uint32_t h = v23_atlas_hash(cp, upx, ubd);
    for (int step = 0; step < V23_ATLAS_HSZ; step++) {
        uint16_t e = at->htab[(h + (uint32_t)step) & V23_ATLAS_HMASK];
        if (e == 0) break;
        v23_aglyph_t *g = &at->slots[e - 1u];
        if (g->used && g->cp == cp && g->px == upx && g->bold == ubd) return g;
    }

    int prefer_lat = (cp < 0x2000u) ? 1 : 0;
    const nav_glyph_ent_t *ng = nav_get_glyph(cp, px, ubd, prefer_lat);
    if (!ng) return NULL;

    if (at->count >= V23_ATLAS_MAX) v23_atlas_orphan_and_reset(gc, 1);
    int gw = ng->w, gh = ng->h;
    if (gw > 0 && gh > 0 && ng->bm) {
        if (at->cur_x + gw + 2 >= V23_ATLAS_SZ) {
            at->cur_x = 2;
            at->cur_y += at->row_h + 2;
            at->row_h = 0;
        }
        if (at->cur_y + gh + 2 >= V23_ATLAS_SZ) {
            v23_atlas_orphan_and_reset(gc, 1);
        }
    }
    int idx = at->count++;
    v23_aglyph_t *g = &at->slots[idx];
    g->cp = cp; g->px = upx; g->bold = ubd; g->used = 1;
    g->w = gw; g->h = gh; g->xoff = ng->xoff; g->yoff = ng->yoff; g->adv = ng->adv;
    if (gw > 0 && gh > 0 && ng->bm) {
        gl_ActiveTexture(GL_TEXTURE0);
        gl_BindTexture(GL_TEXTURE_2D, at->tex);
        gc->cur_tex0 = at->tex;
        if (v23gl.PixelStorei) v23gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
        gl_TexSubImage2D(GL_TEXTURE_2D, 0, at->cur_x, at->cur_y, gw, gh, GL_ALPHA, GL_UNSIGNED_BYTE, ng->bm);
        g->u0 = (float)at->cur_x / (float)V23_ATLAS_SZ;
        g->v0 = (float)at->cur_y / (float)V23_ATLAS_SZ;
        g->u1 = (float)(at->cur_x + gw) / (float)V23_ATLAS_SZ;
        g->v1 = (float)(at->cur_y + gh) / (float)V23_ATLAS_SZ;
        at->cur_x += gw + 2;
        if (gh > at->row_h) at->row_h = gh;
    } else {
        g->u0 = g->v0 = g->u1 = g->v1 = 0.0f;
    }
    uint32_t ih = v23_atlas_hash(cp, upx, ubd);
    for (int step = 0; step < V23_ATLAS_HSZ; step++) {
        uint32_t slot = (ih + (uint32_t)step) & V23_ATLAS_HMASK;
        if (at->htab[slot] == 0) {
            at->htab[slot] = (uint16_t)(idx + 1);
            break;
        }
    }
    return g;
}

static void v23_ndc_quad(float v[24], float x, float y, float w, float h, float ww, float wh) {
    float x0 = (x / ww) * 2.0f - 1.0f;
    float x1 = ((x + w) / ww) * 2.0f - 1.0f;
    float y0 = 1.0f - (y / wh) * 2.0f;
    float y1 = 1.0f - ((y + h) / wh) * 2.0f;
    float q[24] = {
        x0, y0, 0.0f, 0.0f,  x1, y0, 1.0f, 0.0f,  x0, y1, 0.0f, 1.0f,
        x1, y0, 1.0f, 0.0f,  x1, y1, 1.0f, 1.0f,  x0, y1, 0.0f, 1.0f
    };
    memcpy(v, q, sizeof(q));
}

static inline float v23_px_nx(float x, float ww) { return (x / ww) * 2.0f - 1.0f; }
static inline float v23_px_ny(float y, float wh) { return 1.0f - (y / wh) * 2.0f; }

static void v23_cache_core_locs(v23_gl_ctx_t *gc) {
    v23_locs_t *L = &gc->loc;
    L->solid_pos   = gl_GetAttribLocation(gc->prog_solid,  "a_pos");
    L->solid_col   = gl_GetAttribLocation(gc->prog_solid,  "a_col");

    L->rrect_pos   = gl_GetAttribLocation(gc->prog_rrect,  "a_pos");
    L->rrect_uv    = gl_GetAttribLocation(gc->prog_rrect,  "a_uv");
    L->rrect_size  = gl_GetUniformLocation(gc->prog_rrect, "u_size");
    L->rrect_rad   = gl_GetUniformLocation(gc->prog_rrect, "u_rad");
    L->rrect_sw    = gl_GetUniformLocation(gc->prog_rrect, "u_stroke_w");
    L->rrect_glow  = gl_GetUniformLocation(gc->prog_rrect, "u_glow");
    L->rrect_gradh = gl_GetUniformLocation(gc->prog_rrect, "u_grad_h");
    L->rrect_f1    = gl_GetUniformLocation(gc->prog_rrect, "u_fill1");
    L->rrect_f2    = gl_GetUniformLocation(gc->prog_rrect, "u_fill2");
    L->rrect_st    = gl_GetUniformLocation(gc->prog_rrect, "u_stroke");
    L->rrect_gc    = gl_GetUniformLocation(gc->prog_rrect, "u_glow_col");

    L->circ_pos    = gl_GetAttribLocation(gc->prog_circle,  "a_pos");
    L->circ_uv     = gl_GetAttribLocation(gc->prog_circle,  "a_uv");
    L->circ_r      = gl_GetUniformLocation(gc->prog_circle, "u_r");
    L->circ_sw     = gl_GetUniformLocation(gc->prog_circle, "u_stroke_w");
    L->circ_glow   = gl_GetUniformLocation(gc->prog_circle, "u_glow");
    L->circ_fill   = gl_GetUniformLocation(gc->prog_circle, "u_fill");
    L->circ_st     = gl_GetUniformLocation(gc->prog_circle, "u_stroke");
    L->circ_gc     = gl_GetUniformLocation(gc->prog_circle, "u_glow_col");

    L->map_pos     = gl_GetAttribLocation(gc->prog_map,  "a_pos");
    L->map_uv      = gl_GetAttribLocation(gc->prog_map,  "a_uv");
    L->map_tex     = gl_GetUniformLocation(gc->prog_map, "u_tex");
    L->map_size    = gl_GetUniformLocation(gc->prog_map, "u_size");
    L->map_crop    = gl_GetUniformLocation(gc->prog_map, "u_crop");
    L->map_rad     = gl_GetUniformLocation(gc->prog_map, "u_rad");
    L->map_circ    = gl_GetUniformLocation(gc->prog_map, "u_is_circle");
    L->map_alpha   = gl_GetUniformLocation(gc->prog_map, "u_alpha");
    L->map_vig     = gl_GetUniformLocation(gc->prog_map, "u_vignette");
    L->map_bw      = gl_GetUniformLocation(gc->prog_map, "u_border_w");
    L->map_bc      = gl_GetUniformLocation(gc->prog_map, "u_border_col");
    L->map_swap    = gl_GetUniformLocation(gc->prog_map, "u_swap_rb");

    L->bgra_pos    = gl_GetAttribLocation(gc->prog_bgra,  "a_pos");
    L->bgra_uv     = gl_GetAttribLocation(gc->prog_bgra,  "a_uv");
    L->bgra_tex    = gl_GetUniformLocation(gc->prog_bgra, "u_tex");
    L->bgra_alpha  = gl_GetUniformLocation(gc->prog_bgra, "u_alpha");

    L->text_pos    = gl_GetAttribLocation(gc->prog_text,  "a_pos");
    L->text_uv     = gl_GetAttribLocation(gc->prog_text,  "a_uv");
    L->text_tex    = gl_GetUniformLocation(gc->prog_text, "u_tex");
    L->text_col    = gl_GetUniformLocation(gc->prog_text, "u_col");
}

static void v23_cache_user_locs(v23_gl_ctx_t *gc) {
    v23_locs_t *L = &gc->loc;
    GLuint p = gc->prog_user;
    L->usr_pos   = p ? gl_GetAttribLocation(p,  "a_pos")      : -1;
    L->usr_uv    = p ? gl_GetAttribLocation(p,  "a_uv")       : -1;
    L->usr_res   = p ? gl_GetUniformLocation(p, "u_res")      : -1;
    L->usr_time  = p ? gl_GetUniformLocation(p, "u_time")     : -1;
    L->usr_rpm   = p ? gl_GetUniformLocation(p, "u_rpm")      : -1;
    L->usr_spd   = p ? gl_GetUniformLocation(p, "u_speed")    : -1;
    L->usr_pwr   = p ? gl_GetUniformLocation(p, "u_power")    : -1;
    L->usr_ped   = p ? gl_GetUniformLocation(p, "u_pedal")    : -1;
    L->usr_brk   = p ? gl_GetUniformLocation(p, "u_brake")    : -1;
    L->usr_g     = p ? gl_GetUniformLocation(p, "u_g")        : -1;
    L->usr_map   = p ? gl_GetUniformLocation(p, "u_map_live") : -1;
    L->usr_night = p ? gl_GetUniformLocation(p, "u_night")    : -1;
}

static inline void v23_flush_pending_clear(v23_gl_ctx_t *gc) {
    if (gc->pending_clear || gc->force_clear_next) {
        float cr = gc->pending_clear ? gc->clear_r : 0.0f;
        float cg = gc->pending_clear ? gc->clear_g : 0.0f;
        float cb = gc->pending_clear ? gc->clear_b : 0.0f;
        float ca = gc->pending_clear ? gc->clear_a : 1.0f;
        gc->pending_clear = 0;
        gc->force_clear_next = 0;
        gc->did_clear = 1;
        gl_ClearColor(cr, cg, cb, ca);
        gl_Clear(GL_COLOR_BUFFER_BIT);
    }
}

static inline void v23_use_prog(v23_gl_ctx_t *gc, GLuint prog) {
    v23_flush_pending_clear(gc);
    if (gc->cur_prog != prog) {
        gl_UseProgram(prog);
        gc->cur_prog = prog;
    }
}

static inline void v23_bind_tex0(v23_gl_ctx_t *gc, GLuint tex) {
    if (gc->cur_tex0 != tex) {
        gl_ActiveTexture(GL_TEXTURE0);
        gl_BindTexture(GL_TEXTURE_2D, tex);
        gc->cur_tex0 = tex;
    }
}

static void v23_draw_solid_tris(v23_gl_ctx_t *gc, const float *verts, int nverts) {
    /* verts: [x_ndc, y_ndc, r, g, b, a] * nverts */
    if (!gc->prog_solid || nverts < 3) return;
    v23_use_prog(gc, gc->prog_solid);
    GLint loc_p = gc->loc.solid_pos;
    GLint loc_c = gc->loc.solid_col;
    gl_EnableVertexAttribArray(loc_p);
    gl_EnableVertexAttribArray(loc_c);
    gl_VertexAttribPointer(loc_p, 2, GL_FLOAT, GL_FALSE, 6 * (GLsizei)sizeof(float), verts);
    gl_VertexAttribPointer(loc_c, 4, GL_FLOAT, GL_FALSE, 6 * (GLsizei)sizeof(float), verts + 2);
    gl_DrawArrays(GL_TRIANGLES, 0, nverts);
    v23_disable_attr(loc_p);
    v23_disable_attr(loc_c);
}

static void v23_push_v(float *out, int *cnt, float x, float y, float ww, float wh, v23_rgba_t c) {
    float *p = out + (*cnt) * 6;
    p[0] = v23_px_nx(x, ww);
    p[1] = v23_px_ny(y, wh);
    p[2] = c.r; p[3] = c.g; p[4] = c.b; p[5] = c.a;
    (*cnt)++;
}

static inline void v23_push_quad(float *out, int *cnt, float x0, float y0, float x1, float y1,
                                 float x2, float y2, float x3, float y3, float ww, float wh, v23_rgba_t c) {
    v23_push_v(out, cnt, x0, y0, ww, wh, c);
    v23_push_v(out, cnt, x1, y1, ww, wh, c);
    v23_push_v(out, cnt, x2, y2, ww, wh, c);
    v23_push_v(out, cnt, x0, y0, ww, wh, c);
    v23_push_v(out, cnt, x2, y2, ww, wh, c);
    v23_push_v(out, cnt, x3, y3, ww, wh, c);
}

static void v23_draw_quad_solid(v23_gl_ctx_t *gc, float x0, float y0, float x1, float y1,
                                float x2, float y2, float x3, float y3, v23_rgba_t c) {
    float v[36]; int n = 0;
    v23_push_quad(v, &n, x0, y0, x1, y1, x2, y2, x3, y3, (float)gc->win_w, (float)gc->win_h, c);
    v23_draw_solid_tris(gc, v, n);
}

/* ---- 17 个 GLES2 硬件画笔回调 ---- */
static void v23_op_clear(void *u, float r, float g, float b, float a) {
    /* 延迟清屏：若紧接着执行全屏不透明 drawMap 且地图首帧已就绪且无需强清，直接整屏覆盖跳过 glClear，
     * 使显存缓冲全程不经过全黑过渡态并省去 4.9MB/帧写带宽；其余任何绘制或空帧则由 v23_flush_pending_clear 正常清屏。 */
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    gc->pending_clear = 1;
    gc->clear_r = r;
    gc->clear_g = g;
    gc->clear_b = b;
    gc->clear_a = a;
}

static void v23_op_draw_map(void *u, float x, float y, float w, float h, const v23_map_opts_t *o) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    /* 首帧未晋升前绝不采样未初始化的纯 OPENGL_ES2 纹理，保持暗色干净底衬 */
    if (!gc->map_has_stream || !gc->map_ever_flipped || !gc->prog_map || w <= 1.0f || h <= 1.0f) return;

    GLuint tex = gc->map_zero_copy ? gc->map_tex[gc->map_active_slot] : gc->map_tex_fb[gc->map_fb_idx % V23_MAP_FB_BUFS];
    if (!tex) return;

    int is_fullscreen_opaque = (!gc->force_clear_next &&
                                x <= 0.0f && y <= 0.0f &&
                                (x + w) >= (float)gc->win_w && (y + h) >= (float)gc->win_h &&
                                o->alpha >= 0.999f && o->radius <= 0.01f && !o->is_circle &&
                                o->border_width <= 0.01f);
    if (is_fullscreen_opaque && !gc->always_clear) {
        gc->pending_clear = 0;
    }

    /* 按目标窗宽高比居中裁剪，保持高德车标居中不变形 */
    float dst_ar = w / h;
    float src_ar = (float)gc->map_w / (float)(gc->map_h > 0 ? gc->map_h : 1);
    float u0 = 0.0f, v0 = 0.0f, du = 1.0f, dv = 1.0f;
    if (dst_ar < src_ar) {
        du = dst_ar / src_ar;
        u0 = (1.0f - du) * 0.5f;
    } else if (dst_ar > src_ar) {
        dv = src_ar / dst_ar;
        v0 = (1.0f - dv) * 0.5f;
    }

    /* 仅在显式启用实验性局部 ROI（v23_map_roi）时累计可见源采样区域 */
    if (!gc->map_zero_copy && gc->use_roi && gc->map_w > 0 && gc->map_h > 0) {
        int sx0 = (int)(u0 * (float)gc->map_w) - 4;
        int sx1 = (int)((u0 + du) * (float)gc->map_w + 0.999f) + 4;
        int sy0 = (int)(v0 * (float)gc->map_h) - 4;
        int sy1 = (int)((v0 + dv) * (float)gc->map_h + 0.999f) + 4;
        if (sx0 < 0) sx0 = 0;
        if (sy0 < 0) sy0 = 0;
        if (sx1 > gc->map_w) sx1 = gc->map_w;
        if (sy1 > gc->map_h) sy1 = gc->map_h;
        sx0 &= ~3;
        sx1 = (sx1 + 3) & ~3;
        if (sx1 > gc->map_w) sx1 = gc->map_w;
        if (sx1 > sx0 && sy1 > sy0) {
            if (!gc->frame_roi_valid) {
                gc->frame_roi_valid = 1;
                gc->frame_roi_x0 = sx0; gc->frame_roi_y0 = sy0;
                gc->frame_roi_x1 = sx1; gc->frame_roi_y1 = sy1;
            } else {
                if (sx0 < gc->frame_roi_x0) gc->frame_roi_x0 = sx0;
                if (sy0 < gc->frame_roi_y0) gc->frame_roi_y0 = sy0;
                if (sx1 > gc->frame_roi_x1) gc->frame_roi_x1 = sx1;
                if (sy1 > gc->frame_roi_y1) gc->frame_roi_y1 = sy1;
            }
        }
    }

    float q[24];
    v23_ndc_quad(q, x, y, w, h, (float)gc->win_w, (float)gc->win_h);
    v23_use_prog(gc, gc->prog_map);
    v23_bind_tex0(gc, tex);
    gl_Uniform1i(gc->loc.map_tex, 0);
    v23gl.Uniform2f(gc->loc.map_size, w, h);
    v23gl.Uniform4f(gc->loc.map_crop, u0, v0, du, dv);
    v23gl.Uniform1f(gc->loc.map_rad, o->radius);
    v23gl.Uniform1f(gc->loc.map_circ, o->is_circle ? 1.0f : 0.0f);
    v23gl.Uniform1f(gc->loc.map_alpha, o->alpha);
    v23gl.Uniform1f(gc->loc.map_vig, o->vignette);
    v23gl.Uniform1f(gc->loc.map_bw, o->border_width);
    v23gl.Uniform4f(gc->loc.map_bc,
                    o->border_col.r, o->border_col.g, o->border_col.b, o->border_col.valid ? o->border_col.a : 0.0f);
    /* 零拷贝 EGLImage 与 16-bit RGB565 均原生按 R-G-B 采样无需互换；仅 32-bit RGBX8888 (小端 BGRA) 需互换 R/B */
    v23gl.Uniform1f(gc->loc.map_swap, (gc->map_zero_copy || gc->map_rgb565) ? 0.0f : 1.0f);

    GLint lp = gc->loc.map_pos;
    GLint lu = gc->loc.map_uv;
    gl_EnableVertexAttribArray(lp);
    gl_EnableVertexAttribArray(lu);
    gl_VertexAttribPointer(lp, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), q);
    gl_VertexAttribPointer(lu, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), q + 2);
    if (is_fullscreen_opaque && v23gl.Disable) v23gl.Disable(GL_BLEND);
    gl_DrawArrays(GL_TRIANGLES, 0, 6);
    if (is_fullscreen_opaque && v23gl.Enable) v23gl.Enable(GL_BLEND);
    v23_disable_attr(lp);
    v23_disable_attr(lu);
}

static void v23_op_draw_shader(void *u, const v23_shader_opts_t *o) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    if (!gc->user_shader_ok || !gc->prog_user) return;
    if (o->blend_add && v23gl.BlendFunc) v23gl.BlendFunc(GL_SRC_ALPHA, GL_ONE);

    float q[24];
    v23_ndc_quad(q, 0.0f, 0.0f, (float)gc->win_w, (float)gc->win_h, (float)gc->win_w, (float)gc->win_h);
    v23_use_prog(gc, gc->prog_user);
    if (gc->loc.usr_res   >= 0) v23gl.Uniform2f(gc->loc.usr_res,   (float)gc->win_w, (float)gc->win_h);
    if (gc->loc.usr_time  >= 0) v23gl.Uniform1f(gc->loc.usr_time,  (float)gc->cur_bus.sys_time);
    if (gc->loc.usr_rpm   >= 0) v23gl.Uniform1f(gc->loc.usr_rpm,   (float)(gc->cur_bus.rpm / 7000.0));
    if (gc->loc.usr_spd   >= 0) v23gl.Uniform1f(gc->loc.usr_spd,   (float)(gc->cur_bus.speed / 240.0));
    if (gc->loc.usr_pwr   >= 0) v23gl.Uniform1f(gc->loc.usr_pwr,   (float)(gc->cur_bus.power / 265.0));
    if (gc->loc.usr_ped   >= 0) v23gl.Uniform1f(gc->loc.usr_ped,   (float)(gc->cur_bus.pedal / 100.0));
    if (gc->loc.usr_brk   >= 0) v23gl.Uniform1f(gc->loc.usr_brk,   (float)(gc->cur_bus.brake / 80.0));
    if (gc->loc.usr_g     >= 0) v23gl.Uniform2f(gc->loc.usr_g,     (float)gc->cur_bus.glat, (float)gc->cur_bus.glong);
    if (gc->loc.usr_map   >= 0) v23gl.Uniform1f(gc->loc.usr_map,   gc->cur_bus.sys_map_live ? 1.0f : 0.0f);
    if (gc->loc.usr_night >= 0) v23gl.Uniform1f(gc->loc.usr_night, gc->cur_bus.sys_night ? 1.0f : 0.0f);

    if (gc->loc.usr_pos >= 0) { gl_EnableVertexAttribArray(gc->loc.usr_pos); gl_VertexAttribPointer(gc->loc.usr_pos, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), q); }
    if (gc->loc.usr_uv  >= 0) { gl_EnableVertexAttribArray(gc->loc.usr_uv);  gl_VertexAttribPointer(gc->loc.usr_uv,  2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), q + 2); }
    gl_DrawArrays(GL_TRIANGLES, 0, 6);
    v23_disable_attr(gc->loc.usr_pos);
    v23_disable_attr(gc->loc.usr_uv);

    if (o->blend_add && v23gl.BlendFunc) v23gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

static void v23_op_rect(void *u, float x, float y, float w, float h, const v23_rect_opts_t *o) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    if (!gc->prog_rrect || w <= 0.5f || h <= 0.5f) return;
    float g = o->glow > 0.0f ? o->glow : 0.0f;
    float q[24];
    v23_ndc_quad(q, x - g, y - g, w + g * 2.0f, h + g * 2.0f, (float)gc->win_w, (float)gc->win_h);
    v23_use_prog(gc, gc->prog_rrect);
    v23gl.Uniform2f(gc->loc.rrect_size, w, h);
    v23gl.Uniform1f(gc->loc.rrect_rad, o->radius);
    v23gl.Uniform1f(gc->loc.rrect_sw, o->stroke.valid ? o->line_width : 0.0f);
    v23gl.Uniform1f(gc->loc.rrect_glow, g);
    v23gl.Uniform1f(gc->loc.rrect_gradh, o->grad_h ? 1.0f : 0.0f);
    v23gl.Uniform4f(gc->loc.rrect_f1, o->fill.r, o->fill.g, o->fill.b, o->fill.valid ? o->fill.a : 0.0f);
    v23_rgba_t f2 = o->fill2.valid ? o->fill2 : o->fill;
    v23gl.Uniform4f(gc->loc.rrect_f2, f2.r, f2.g, f2.b, o->fill.valid ? f2.a : 0.0f);
    v23gl.Uniform4f(gc->loc.rrect_st, o->stroke.r, o->stroke.g, o->stroke.b, o->stroke.valid ? o->stroke.a : 0.0f);
    v23gl.Uniform4f(gc->loc.rrect_gc, o->glow_col.r, o->glow_col.g, o->glow_col.b, o->glow_col.valid ? o->glow_col.a : 0.0f);
    GLint lp = gc->loc.rrect_pos;
    GLint lu = gc->loc.rrect_uv;
    gl_EnableVertexAttribArray(lp);
    gl_EnableVertexAttribArray(lu);
    gl_VertexAttribPointer(lp, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), q);
    gl_VertexAttribPointer(lu, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), q + 2);
    gl_DrawArrays(GL_TRIANGLES, 0, 6);
    v23_disable_attr(lp);
    v23_disable_attr(lu);
}

static void v23_op_circle(void *u, float cx, float cy, float r, const v23_circle_opts_t *o) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    if (!gc->prog_circle || r <= 0.5f) return;
    float sw = o->stroke.valid ? o->line_width : 0.0f;
    float g = o->glow > 0.0f ? o->glow : 0.0f;
    float pad = r + sw + g + 2.0f;
    float q[24];
    v23_ndc_quad(q, cx - pad, cy - pad, pad * 2.0f, pad * 2.0f, (float)gc->win_w, (float)gc->win_h);
    v23_use_prog(gc, gc->prog_circle);
    v23gl.Uniform1f(gc->loc.circ_r, r);
    v23gl.Uniform1f(gc->loc.circ_sw, sw);
    v23gl.Uniform1f(gc->loc.circ_glow, g);
    v23gl.Uniform4f(gc->loc.circ_fill, o->fill.r, o->fill.g, o->fill.b, o->fill.valid ? o->fill.a : 0.0f);
    v23gl.Uniform4f(gc->loc.circ_st, o->stroke.r, o->stroke.g, o->stroke.b, o->stroke.valid ? o->stroke.a : 0.0f);
    v23gl.Uniform4f(gc->loc.circ_gc, o->glow_col.r, o->glow_col.g, o->glow_col.b, o->glow_col.valid ? o->glow_col.a : 0.0f);
    GLint lp = gc->loc.circ_pos;
    GLint lu = gc->loc.circ_uv;
    gl_EnableVertexAttribArray(lp);
    gl_EnableVertexAttribArray(lu);
    gl_VertexAttribPointer(lp, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), q);
    gl_VertexAttribPointer(lu, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), q + 2);
    gl_DrawArrays(GL_TRIANGLES, 0, 6);
    v23_disable_attr(lp);
    v23_disable_attr(lu);
}

static void v23_op_line(void *u, float x1, float y1, float x2, float y2, const v23_line_opts_t *o) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    float dx = x2 - x1, dy = y2 - y1;
    float len = nav_sqrtf(dx * dx + dy * dy);
    if (len < 0.2f) return;
    float hw = (o->line_width > 0.5f ? o->line_width : 1.0f) * 0.5f;
    float nx = -dy / len * hw, ny = dx / len * hw;
    if (o->glow > 0.5f) {
        v23_rgba_t gc2 = o->glow_col;
        gc2.a *= 0.25f;
        float gnx = -dy / len * (hw + o->glow * 0.35f), gny = dx / len * (hw + o->glow * 0.35f);
        v23_draw_quad_solid(gc, x1 + gnx, y1 + gny, x2 + gnx, y2 + gny, x2 - gnx, y2 - gny, x1 - gnx, y1 - gny, gc2);
    }
    v23_draw_quad_solid(gc, x1 + nx, y1 + ny, x2 + nx, y2 + ny, x2 - nx, y2 - ny, x1 - nx, y1 - ny, o->color);
}

static void v23_op_poly(void *u, const float *xy, int npts, const v23_circle_opts_t *o) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    if (npts < 2) return;
    if (o->fill.valid && npts >= 3) {
        float verts[(V23_MAX_POLY_PTS - 2) * 3 * 6];
        int nv = 0;
        float ww = (float)gc->win_w, wh = (float)gc->win_h;
        for (int i = 1; i + 1 < npts; i++) {
            v23_push_v(verts, &nv, xy[0], xy[1], ww, wh, o->fill);
            v23_push_v(verts, &nv, xy[i * 2], xy[i * 2 + 1], ww, wh, o->fill);
            v23_push_v(verts, &nv, xy[(i + 1) * 2], xy[(i + 1) * 2 + 1], ww, wh, o->fill);
        }
        v23_draw_solid_tris(gc, verts, nv);
    }
    if (o->stroke.valid) {
        float hw = (o->line_width > 0.5f ? o->line_width : 1.0f) * 0.5f;
        float ww = (float)gc->win_w, wh = (float)gc->win_h;
        float verts[32 * 6 * 6];
        int nv = 0;
        for (int i = 0; i < npts; i++) {
            int j = (i + 1) % npts;
            float x1 = xy[i * 2], y1 = xy[i * 2 + 1], x2 = xy[j * 2], y2 = xy[j * 2 + 1];
            float dx = x2 - x1, dy = y2 - y1;
            float len = nav_sqrtf(dx * dx + dy * dy);
            if (len < 0.2f) continue;
            float nx = -dy / len * hw, ny = dx / len * hw;
            if (o->glow > 0.5f) {
                v23_rgba_t gc2 = o->glow_col;
                gc2.a *= 0.25f;
                float gnx = -dy / len * (hw + o->glow * 0.35f), gny = dx / len * (hw + o->glow * 0.35f);
                if (nv + 12 > 32 * 6) { v23_draw_solid_tris(gc, verts, nv); nv = 0; }
                v23_push_quad(verts, &nv, x1 + gnx, y1 + gny, x2 + gnx, y2 + gny, x2 - gnx, y2 - gny, x1 - gnx, y1 - gny, ww, wh, gc2);
            }
            if (nv + 6 > 32 * 6) { v23_draw_solid_tris(gc, verts, nv); nv = 0; }
            v23_push_quad(verts, &nv, x1 + nx, y1 + ny, x2 + nx, y2 + ny, x2 - nx, y2 - ny, x1 - nx, y1 - ny, ww, wh, o->stroke);
        }
        if (nv > 0) v23_draw_solid_tris(gc, verts, nv);
    }
}

static void v23_op_arc(void *u, float cx, float cy, float r, float start_deg, float end_deg, const v23_arc_opts_t *o) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    float span = end_deg - start_deg;
    if (nav_fabsf(span) < 0.05f || r < 1.0f) return;
    int segs = (int)(nav_fabsf(span) / 4.5f) + 4;
    if (segs > 96) segs = 96;
    float hw = (o->line_width > 0.5f ? o->line_width : 4.0f) * 0.5f;
    float ww = (float)gc->win_w, wh = (float)gc->win_h;
    const float D2R = 0.0174532925f;

    /* 若带 glow，先绘一层柔和外晕 */
    int passes = (o->glow > 0.5f) ? 2 : 1;
    for (int pass = 0; pass < passes; pass++) {
        float w_use = (passes == 2 && pass == 0) ? (hw + o->glow * 0.45f) : hw;
        v23_rgba_t col = (passes == 2 && pass == 0) ? o->glow_col : o->color;
        if (passes == 2 && pass == 0) col.a *= 0.24f;
        float verts[96 * 6 * 6];
        int nv = 0;
        for (int i = 0; i < segs; i++) {
            float a0 = (start_deg + span * ((float)i / (float)segs)) * D2R;
            float a1 = (start_deg + span * ((float)(i + 1) / (float)segs)) * D2R;
            float c0 = nav_cosf(a0), s0 = nav_sinf(a0);
            float c1 = nav_cosf(a1), s1 = nav_sinf(a1);
            float ri = r - w_use; if (ri < 0.5f) ri = 0.5f;
            float ro = r + w_use;
            v23_push_v(verts, &nv, cx + c0 * ri, cy + s0 * ri, ww, wh, col);
            v23_push_v(verts, &nv, cx + c0 * ro, cy + s0 * ro, ww, wh, col);
            v23_push_v(verts, &nv, cx + c1 * ro, cy + s1 * ro, ww, wh, col);
            v23_push_v(verts, &nv, cx + c0 * ri, cy + s0 * ri, ww, wh, col);
            v23_push_v(verts, &nv, cx + c1 * ro, cy + s1 * ro, ww, wh, col);
            v23_push_v(verts, &nv, cx + c1 * ri, cy + s1 * ri, ww, wh, col);
        }
        v23_draw_solid_tris(gc, verts, nv);
    }
    if (o->cap_round) {
        v23_rgba_t none = { 0, 0, 0, 0, 0 };
        v23_circle_opts_t co = { o->color, none, o->glow_col, 0.0f, 0.0f };
        float a0 = start_deg * D2R, a1 = end_deg * D2R;
        v23_op_circle(u, cx + nav_cosf(a0) * r, cy + nav_sinf(a0) * r, hw, &co);
        v23_op_circle(u, cx + nav_cosf(a1) * r, cy + nav_sinf(a1) * r, hw, &co);
    }
}

static void v23_op_ticks(void *u, float cx, float cy, float r_in, float r_out, float start_deg, float end_deg, int count, const v23_ticks_opts_t *o) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    const float D2R = 0.0174532925f;
    float ww = (float)gc->win_w, wh = (float)gc->win_h;
    float verts[32 * 6 * 6];
    int nv = 0;
    for (int i = 0; i <= count; i++) {
        float f = (float)i / (float)count;
        float ang = (start_deg + (end_deg - start_deg) * f) * D2R;
        int is_maj = (i % o->major_every) == 0;
        int is_red = o->has_red && (f >= o->red_from_frac);
        float r0 = is_maj ? (r_in - o->major_len) : r_in;
        float ca = nav_cosf(ang), sa = nav_sinf(ang);
        float x1 = cx + ca * r0, y1 = cy + sa * r0;
        float x2 = cx + ca * r_out, y2 = cy + sa * r_out;
        float lw = is_maj ? o->major_width : o->line_width;
        float hw = (lw > 0.5f ? lw : 1.0f) * 0.5f;
        float nx = -sa * hw, ny = ca * hw;
        v23_rgba_t col = is_red ? o->red_col : o->color;
        if (nv + 6 > 32 * 6) { v23_draw_solid_tris(gc, verts, nv); nv = 0; }
        v23_push_quad(verts, &nv, x1 + nx, y1 + ny, x2 + nx, y2 + ny, x2 - nx, y2 - ny, x1 - nx, y1 - ny, ww, wh, col);
    }
    if (nv > 0) v23_draw_solid_tris(gc, verts, nv);
}

static void v23_op_needle(void *u, float cx, float cy, float len, float tail, float angle_deg, const v23_needle_opts_t *o) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    float a = angle_deg * 0.0174532925f;
    float ca = nav_cosf(a), sa = nav_sinf(a);
    float px = -sa, py = ca;
    float w = o->width > 1.0f ? o->width : 5.0f;

    float tip_x = cx + ca * len, tip_y = cy + sa * len;
    float m1_x = cx + px * (w * 0.55f), m1_y = cy + py * (w * 0.55f);
    float m2_x = cx - px * (w * 0.55f), m2_y = cy - py * (w * 0.55f);
    float t1_x = cx - ca * tail + px * (w * 0.32f), t1_y = cy - sa * tail + py * (w * 0.32f);
    float t2_x = cx - ca * tail - px * (w * 0.32f), t2_y = cy - sa * tail - py * (w * 0.32f);

    float ww = (float)gc->win_w, wh = (float)gc->win_h;
    float verts[9 * 6]; int nv = 0;
    /* 针尖三角形（色渐变至 tip_col） */
    v23_push_v(verts, &nv, tip_x, tip_y, ww, wh, o->tip_col);
    v23_push_v(verts, &nv, m1_x, m1_y, ww, wh, o->color);
    v23_push_v(verts, &nv, m2_x, m2_y, ww, wh, o->color);
    /* 尾部梯形 */
    v23_push_v(verts, &nv, m1_x, m1_y, ww, wh, o->color);
    v23_push_v(verts, &nv, t1_x, t1_y, ww, wh, o->color);
    v23_push_v(verts, &nv, t2_x, t2_y, ww, wh, o->color);
    v23_push_v(verts, &nv, m1_x, m1_y, ww, wh, o->color);
    v23_push_v(verts, &nv, t2_x, t2_y, ww, wh, o->color);
    v23_push_v(verts, &nv, m2_x, m2_y, ww, wh, o->color);
    v23_draw_solid_tris(gc, verts, nv);

    if (o->hub_radius > 0.5f) {
        v23_rgba_t st = { 1.0f, 1.0f, 1.0f, 0.28f, 1 };
        v23_circle_opts_t co = { o->hub_col, st, st, 2.0f, 0.0f };
        v23_op_circle(u, cx, cy, o->hub_radius, &co);
    }
}

static void v23_op_seg_bar(void *u, float x, float y, float w, float h, float frac, const v23_segbar_opts_t *o) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    float slant = h * 0.42f, gap = 3.0f;
    float sw = (w - slant - gap * (float)(o->segs - 1)) / (float)o->segs;
    if (sw < 1.0f) sw = 1.0f;
    float lit_pos = frac * (float)o->segs;
    float pulse = o->pulse ? (0.72f + 0.28f * nav_sinf((float)gc->cur_bus.sys_time * 20.0f)) : 1.0f;
    float ww = (float)gc->win_w, wh = (float)gc->win_h;

    v23_rgba_t bg_norm = { 42.0f/255.0f, 56.0f/255.0f, 70.0f/255.0f, 0.62f, 1 };
    v23_rgba_t bg_red  = { 138.0f/255.0f, 32.0f/255.0f, 48.0f/255.0f, 0.75f, 1 };

    float verts[32 * 6 * 6];
    int nv = 0;
    for (int s = 0; s < o->segs; s++) {
        int is_red = (s >= o->segs - o->red_segs);
        int is_warn = (!is_red && o->red_segs >= 3 && s >= o->segs - o->red_segs - 2);
        float fill = lit_pos - (float)s;
        if (fill < 0.0f) fill = 0.0f;
        if (fill > 1.0f) fill = 1.0f;
        float sx = x + (float)s * (sw + gap);
        if (nv + 12 > 32 * 6) { v23_draw_solid_tris(gc, verts, nv); nv = 0; }
        v23_push_quad(verts, &nv, sx + slant, y, sx + slant + sw, y, sx + sw, y + h, sx, y + h, ww, wh, is_red ? bg_red : bg_norm);
        if (fill > 0.02f) {
            v23_rgba_t c = is_red ? o->red_col : (is_warn ? o->warn_col : o->color);
            c.a *= fill * pulse;
            v23_push_quad(verts, &nv, sx + slant, y, sx + slant + sw, y, sx + sw, y + h, sx, y + h, ww, wh, c);
        }
    }
    if (nv > 0) v23_draw_solid_tris(gc, verts, nv);
}

static void v23_op_bi_bar(void *u, float x, float y, float w, float h, float sf, const v23_bibar_opts_t *o) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    if (sf < -1.0f) sf = -1.0f;
    if (sf > 1.0f) sf = 1.0f;
    float mid = x + w * 0.5f, ww = (float)gc->win_w, wh = (float)gc->win_h;
    float verts[4 * 6 * 6];
    int nv = 0;
    v23_rgba_t bg = { 42.0f/255.0f, 56.0f/255.0f, 70.0f/255.0f, 0.65f, 1 };
    v23_push_quad(verts, &nv, x, y + 1, x + w, y + 1, x + w, y + h - 1, x, y + h - 1, ww, wh, bg);
    float cur = mid + sf * (w * 0.5f - 4.0f);
    float lx = cur < mid ? cur : mid, rx = cur > mid ? cur : mid;
    v23_push_quad(verts, &nv, lx, y + 1, rx, y + 1, rx, y + h - 1, lx, y + h - 1, ww, wh, sf >= 0.0f ? o->pos_col : o->neg_col);
    v23_rgba_t mk = { 0.92f, 0.96f, 1.0f, 1.0f, 1 };
    v23_push_quad(verts, &nv, cur - 2, y - 1, cur + 2, y - 1, cur + 2, y + h + 1, cur - 2, y + h + 1, ww, wh, mk);
    v23_rgba_t ct = { 0.86f, 0.91f, 0.96f, 0.85f, 1 };
    v23_push_quad(verts, &nv, mid - 1, y - 2, mid + 1, y - 2, mid + 1, y + h + 2, mid - 1, y + h + 2, ww, wh, ct);
    v23_draw_solid_tris(gc, verts, nv);
}

static void v23_op_range_bar(void *u, float x, float y, float w, float h, float f, const v23_rangebar_opts_t *o) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    if (f < 0.0f) f = 0.0f;
    if (f > 1.0f) f = 1.0f;
    float ww = (float)gc->win_w, wh = (float)gc->win_h;
    float verts[4 * 6 * 6];
    int nv = 0;
    v23_rgba_t bg = { 42.0f/255.0f, 56.0f/255.0f, 70.0f/255.0f, 0.65f, 1 };
    v23_push_quad(verts, &nv, x, y + 1, x + w, y + 1, x + w, y + h - 1, x, y + h - 1, ww, wh, bg);
    if (f > 0.005f) v23_push_quad(verts, &nv, x, y + 1, x + w * f, y + 1, x + w * f, y + h - 1, x, y + h - 1, ww, wh, o->color);
    if (o->tick_lo > 0.0f && o->tick_lo < 1.0f) {
        v23_rgba_t tk = { 0.76f, 0.82f, 0.88f, 0.75f, 1 };
        float tx = x + w * o->tick_lo;
        v23_push_quad(verts, &nv, tx, y - 1, tx + 2, y - 1, tx + 2, y + h + 1, tx, y + h + 1, ww, wh, tk);
    }
    if (o->tick_hi > 0.0f && o->tick_hi < 1.0f) {
        v23_rgba_t tk = { 1.0f, 0.43f, 0.43f, 0.8f, 1 };
        float tx = x + w * o->tick_hi;
        v23_push_quad(verts, &nv, tx, y - 1, tx + 2, y - 1, tx + 2, y + h + 1, tx, y + h + 1, ww, wh, tk);
    }
    v23_draw_solid_tris(gc, verts, nv);
}

static void v23_op_text(void *u, const char *str, float x, float y, const v23_text_opts_t *o) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    if (!str || !str[0] || !gc->prog_text || !gc->atlas.inited) return;
    int px = (int)(o->size + 0.5f);

    /* 第一遍量总宽并预热字形（O(1) 哈希查找；新字形上传或孤立重置均自动同步 gc->cur_tex0） */
    float total_w = 0.0f;
    const char *p = str;
    uint32_t cp;
    while ((cp = nav_utf8_next(&p)) != 0) {
        const v23_aglyph_t *g = v23_atlas_get(gc, cp, px, o->bold);
        if (g) total_w += (float)g->adv;
    }

    float scale_x = 1.0f;
    if (o->max_width > 4.0f && total_w > o->max_width) scale_x = o->max_width / total_w;
    float draw_w = total_w * scale_x;

    float pen_x = x;
    if (o->align == 1) pen_x -= draw_w * 0.5f;
    else if (o->align == 2) pen_x -= draw_w;

    float base_y = y;
    if (o->baseline == 1) base_y += (float)px * 0.35f;
    else if (o->baseline == 2) base_y += (float)px * 0.85f;

    v23_use_prog(gc, gc->prog_text);
    v23_bind_tex0(gc, gc->atlas.tex);
    gl_Uniform1i(gc->loc.text_tex, 0);
    v23gl.Uniform4f(gc->loc.text_col, o->color.r, o->color.g, o->color.b, o->color.a);
    GLint lp = gc->loc.text_pos;
    GLint lu = gc->loc.text_uv;
    gl_EnableVertexAttribArray(lp);
    gl_EnableVertexAttribArray(lu);

    /* 整串合批绘制（最多 64 字符一次 glDrawArrays，大幅降低 Tegra K1 Draw Call 负载） */
    float batch[64 * 24];
    int nq = 0;
    float ww = (float)gc->win_w, wh = (float)gc->win_h;
    p = str;
    while ((cp = nav_utf8_next(&p)) != 0) {
        /* 若下一次查槽可能触发帧中孤立重置（按保守 2*px+16 覆盖所有粗体/中文标点高度），先提交当前批次使旧 UV 全部画完 */
        if (nq > 0 && (gc->atlas.count >= V23_ATLAS_MAX - 1 ||
                       gc->atlas.cur_y + gc->atlas.row_h + px * 2 + 16 >= V23_ATLAS_SZ)) {
            gl_VertexAttribPointer(lp, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), batch);
            gl_VertexAttribPointer(lu, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), batch + 2);
            gl_DrawArrays(GL_TRIANGLES, 0, nq * 6);
            nq = 0;
        }
        const v23_aglyph_t *g = v23_atlas_get(gc, cp, px, o->bold);
        if (!g) continue;
        if (g->w > 0 && g->h > 0) {
            if (nq >= 64) {
                gl_VertexAttribPointer(lp, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), batch);
                gl_VertexAttribPointer(lu, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), batch + 2);
                gl_DrawArrays(GL_TRIANGLES, 0, nq * 6);
                nq = 0;
            }
            float gx0 = pen_x + (float)g->xoff * scale_x;
            float gy0 = base_y + (float)g->yoff;
            float gx1 = gx0 + (float)g->w * scale_x;
            float gy1 = gy0 + (float)g->h;
            float x0 = v23_px_nx(gx0, ww), x1 = v23_px_nx(gx1, ww);
            float y0 = v23_px_ny(gy0, wh), y1 = v23_px_ny(gy1, wh);
            float *q = batch + nq * 24;
            q[0]  = x0; q[1]  = y0; q[2]  = g->u0; q[3]  = g->v0;
            q[4]  = x1; q[5]  = y0; q[6]  = g->u1; q[7]  = g->v0;
            q[8]  = x0; q[9]  = y1; q[10] = g->u0; q[11] = g->v1;
            q[12] = x1; q[13] = y0; q[14] = g->u1; q[15] = g->v0;
            q[16] = x1; q[17] = y1; q[18] = g->u1; q[19] = g->v1;
            q[20] = x0; q[21] = y1; q[22] = g->u0; q[23] = g->v1;
            nq++;
        }
        pen_x += (float)g->adv * scale_x;
    }
    if (nq > 0) {
        gl_VertexAttribPointer(lp, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), batch);
        gl_VertexAttribPointer(lu, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), batch + 2);
        gl_DrawArrays(GL_TRIANGLES, 0, nq * 6);
    }
    v23_disable_attr(lp);
    v23_disable_attr(lu);
}

static void v23_draw_bgra_quad(v23_gl_ctx_t *gc, GLuint tex, float x, float y, float w, float h, float alpha) {
    if (!tex || !gc->prog_bgra || w <= 1.0f || h <= 1.0f) return;
    float q[24];
    v23_ndc_quad(q, x, y, w, h, (float)gc->win_w, (float)gc->win_h);
    v23_use_prog(gc, gc->prog_bgra);
    v23_bind_tex0(gc, tex);
    gl_Uniform1i(gc->loc.bgra_tex, 0);
    v23gl.Uniform1f(gc->loc.bgra_alpha, alpha);
    GLint lp = gc->loc.bgra_pos;
    GLint lu = gc->loc.bgra_uv;
    gl_EnableVertexAttribArray(lp);
    gl_EnableVertexAttribArray(lu);
    gl_VertexAttribPointer(lp, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), q);
    gl_VertexAttribPointer(lu, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), q + 2);
    gl_DrawArrays(GL_TRIANGLES, 0, 6);
    v23_disable_attr(lp);
    v23_disable_attr(lu);
}

static void v23_op_dash_box(void *u, float x, float y, float w, int side) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    int b = (side != 0) ? 1 : 0;
    if (!g_dash_have || !gc->dash_en[b] || gc->dash_w[b] <= 0 || gc->dash_h[b] <= 0) return;
    /* 惰性上传：仅在当前皮肤真实绘制该信息框且像素脏时才执行 glTexSubImage2D，纯音乐皮肤零上传开销（#32） */
    if (gc->dash_dirty[b]) {
        gl_ActiveTexture(GL_TEXTURE0);
        gl_BindTexture(GL_TEXTURE_2D, gc->dash_tex[b]);
        gc->cur_tex0 = gc->dash_tex[b];
        if (v23gl.PixelStorei) v23gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
        gl_TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, gc->dash_w[b], gc->dash_h[b],
                         GL_RGBA, GL_UNSIGNED_BYTE, g_dash_pxbuf[b]);
        gc->dash_dirty[b] = 0;
    }
    float dh = (float)gc->dash_h[b] * (w / (float)gc->dash_w[b]);
    v23_draw_bgra_quad(gc, gc->dash_tex[b], x, y, w, dh, 1.0f);
}

static void v23_op_nav_card(void *u, float x, float y, float w, float h, int alpha) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    (void)alpha;
    if (!g_nav_active || gc->nav_w <= 0 || gc->nav_h <= 0) return;
    v23_draw_bgra_quad(gc, gc->nav_tex, x, y, w, h, 1.0f);
}

static void v23_op_turn_arrow(void *u, float x, float y, float sz, const char *tp, v23_rgba_t col) {
    if (!tp) tp = "straight";
    float cx = x + sz * 0.5f, cy = y + sz * 0.5f, s = sz / 64.0f;
    v23_line_opts_t lo = { col, col, 7.0f * s, 0.0f, 1 };
    v23_rgba_t none = {0,0,0,0,0};
    v23_circle_opts_t co = { col, none, col, 0.0f, 0.0f };
    if (strcmp(tp, "right") == 0) {
        v23_op_line(u, cx - 10 * s, cy + 22 * s, cx - 10 * s, cy - 4 * s, &lo);
        v23_op_line(u, cx - 10 * s, cy - 4 * s, cx + 10 * s, cy - 4 * s, &lo);
        float tri[6] = { cx + 24*s, cy - 4*s, cx + 8*s, cy - 16*s, cx + 8*s, cy + 8*s };
        v23_op_poly(u, tri, 3, &co);
    } else if (strcmp(tp, "left") == 0) {
        v23_op_line(u, cx + 10 * s, cy + 22 * s, cx + 10 * s, cy - 4 * s, &lo);
        v23_op_line(u, cx + 10 * s, cy - 4 * s, cx - 10 * s, cy - 4 * s, &lo);
        float tri[6] = { cx - 24*s, cy - 4*s, cx - 8*s, cy - 16*s, cx - 8*s, cy + 8*s };
        v23_op_poly(u, tri, 3, &co);
    } else if (strcmp(tp, "slight_right") == 0) {
        v23_op_line(u, cx - 8 * s, cy + 22 * s, cx - 8 * s, cy + 2 * s, &lo);
        v23_op_line(u, cx - 8 * s, cy + 2 * s, cx + 8 * s, cy - 14 * s, &lo);
        float tri[6] = { cx + 18*s, cy - 24*s, cx + 1*s, cy - 19*s, cx + 13*s, cy - 7*s };
        v23_op_poly(u, tri, 3, &co);
    } else if (strcmp(tp, "slight_left") == 0) {
        v23_op_line(u, cx + 8 * s, cy + 22 * s, cx + 8 * s, cy + 2 * s, &lo);
        v23_op_line(u, cx + 8 * s, cy + 2 * s, cx - 8 * s, cy - 14 * s, &lo);
        float tri[6] = { cx - 18*s, cy - 24*s, cx - 1*s, cy - 19*s, cx - 13*s, cy - 7*s };
        v23_op_poly(u, tri, 3, &co);
    } else if (strcmp(tp, "uturn") == 0) {
        /* 中国右行默认左掉头：右侧直行上升 -> 顶部半圆弧 -> 左侧下行箭头 */
        v23_arc_opts_t ao = { col, col, 7.0f * s, 0.0f, 1 };
        v23_op_line(u, cx + 12 * s, cy + 22 * s, cx + 12 * s, cy - 8 * s, &lo);
        v23_op_arc(u, cx, cy - 8 * s, 12.0f * s, 180.0f, 360.0f, &ao);
        v23_op_line(u, cx - 12 * s, cy - 8 * s, cx - 12 * s, cy + 8 * s, &lo);
        float tri[6] = { cx - 12*s, cy + 22*s, cx - 22*s, cy + 6*s, cx - 2*s, cy + 6*s };
        v23_op_poly(u, tri, 3, &co);
    } else if (strcmp(tp, "roundabout") == 0) {
        /* 环岛：淡色完整圆环 + 底部入口 + 右行逆时针高亮弧 + 右上出口箭头 */
        v23_rgba_t dim = col;
        dim.a *= 0.35f;
        v23_arc_opts_t ao_dim = { dim, dim, 5.5f * s, 0.0f, 0 };
        v23_arc_opts_t ao_hi  = { col, col, 6.5f * s, 0.0f, 1 };
        v23_line_opts_t lo_rb = { col, col, 6.5f * s, 0.0f, 1 };
        float rcy = cy - 2.0f * s, rr = 13.0f * s;
        v23_op_arc(u, cx, rcy, rr, 0.0f, 360.0f, &ao_dim);
        v23_op_line(u, cx, cy + 24 * s, cx, rcy + rr, &lo_rb);
        v23_op_arc(u, cx, rcy, rr, -30.0f, 90.0f, &ao_hi);
        v23_op_line(u, cx + 11.3f * s, rcy - 6.5f * s, cx + 18.2f * s, rcy - 10.5f * s, &lo_rb);
        float tri[6] = { cx + 25.0f*s, rcy - 14.5f*s, cx + 13.5f*s, rcy - 14.7f*s, cx + 19.5f*s, rcy - 4.3f*s };
        v23_op_poly(u, tri, 3, &co);
    } else {
        v23_op_line(u, cx, cy + 22 * s, cx, cy - 10 * s, &lo);
        float tri[6] = { cx, cy - 24*s, cx + 12*s, cy - 6*s, cx - 12*s, cy - 6*s };
        v23_op_poly(u, tri, 3, &co);
    }
}

static void v23_draw_mblur_pass(v23_gl_ctx_t *gc, GLuint tex, float alpha, float darken, float vig) {
    v23_media_ctx_t *mc = &gc->media;
    if (!tex || !mc->prog_blur || alpha <= 0.002f) return;
    float q[24];
    v23_ndc_quad(q, 0.0f, 0.0f, (float)gc->win_w, (float)gc->win_h, (float)gc->win_w, (float)gc->win_h);
    v23_use_prog(gc, mc->prog_blur);
    v23_bind_tex0(gc, tex);
    gl_Uniform1i(mc->loc_blur_tex, 0);
    v23gl.Uniform1f(mc->blur_alpha, alpha);
    v23gl.Uniform1f(mc->blur_darken, darken);
    v23gl.Uniform1f(mc->blur_vig, vig);
    gl_EnableVertexAttribArray(mc->blur_pos);
    gl_EnableVertexAttribArray(mc->blur_uv);
    gl_VertexAttribPointer(mc->blur_pos, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), q);
    gl_VertexAttribPointer(mc->blur_uv,  2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), q + 2);
    gl_DrawArrays(GL_TRIANGLES, 0, 6);
    v23_disable_attr(mc->blur_pos);
    v23_disable_attr(mc->blur_uv);
}

static void v23_op_draw_cover_blur(void *u, const v23_cover_blur_opts_t *o) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    v23_media_ctx_t *mc = &gc->media;
    if (mc->inited && !mc->allow_cover_decode) {
        mc->allow_cover_decode = 1;
        v23_media_reload_cover(mc, &gc->cur_tex0);
    }
    if (!mc->inited || !mc->blur_valid || !mc->prog_blur) {
        /* 无封面待机态：优雅深空苹果渐变底 */
        v23_rect_opts_t ro;
        memset(&ro, 0, sizeof(ro));
        ro.fill  = (v23_rgba_t){ 0.11f, 0.13f, 0.17f, o->alpha, 1 };
        ro.fill2 = (v23_rgba_t){ 0.05f, 0.06f, 0.09f, o->alpha, 1 };
        ro.grad_h = 0;
        v23_op_rect(u, 0.0f, 0.0f, (float)gc->win_w, (float)gc->win_h, &ro);
        return;
    }
    if (mc->blur_has_prev && mc->blur_fade < 0.999f) {
        float t = v23_fclamp(mc->blur_fade, 0.0f, 1.0f);
        float ease = t * t * (3.0f - 2.0f * t);
        v23_draw_mblur_pass(gc, mc->blur_prev_tex, o->alpha, o->darken, o->vignette);
        v23_draw_mblur_pass(gc, mc->blur_tex, o->alpha * ease, o->darken, o->vignette);
    } else {
        v23_draw_mblur_pass(gc, mc->blur_tex, o->alpha, o->darken, o->vignette);
    }
}

static void v23_op_draw_cover(void *u, float x, float y, float w, float h, const v23_cover_opts_t *o) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    v23_media_ctx_t *mc = &gc->media;
    if (mc->inited && !mc->allow_cover_decode) {
        mc->allow_cover_decode = 1;
        v23_media_reload_cover(mc, &gc->cur_tex0);
    }
    if (!mc->inited || !mc->cover_valid || !mc->cover_tex || !gc->prog_map || w <= 1.0f || h <= 1.0f) return;
    float q[24];
    float ww = (float)gc->win_w, wh = (float)gc->win_h;
    v23_ndc_quad(q, x, y, w, h, ww, wh);
    float degrees = v23_normalize_rotation_deg(o->rotation_deg);
    if (degrees != 0.0f && ww > 0.0f && wh > 0.0f) {
        float angle = degrees * 0.017453292519943295f;
        float c = nav_cosf(angle), s = nav_sinf(angle);
        float cx = x + w * 0.5f, cy = y + h * 0.5f;
        /* 在屏幕像素空间围绕中心刚体旋转 quad 顶点，保持 v_uv 不变，避免宽屏拉伸形变 */
        for (int i = 0; i < 24; i += 4) {
            float dx = (q[i + 2] - 0.5f) * w;
            float dy = (q[i + 3] - 0.5f) * h;
            q[i]     = (cx + c * dx - s * dy) / ww * 2.0f - 1.0f;
            q[i + 1] = 1.0f - (cy + s * dx + c * dy) / wh * 2.0f;
        }
    }
    v23_use_prog(gc, gc->prog_map);
    v23_bind_tex0(gc, mc->cover_tex);
    gl_Uniform1i(gc->loc.map_tex, 0);
    v23gl.Uniform2f(gc->loc.map_size, w, h);
    v23gl.Uniform4f(gc->loc.map_crop, 0.0f, 0.0f, 1.0f, 1.0f);
    v23gl.Uniform1f(gc->loc.map_rad, o->radius);
    v23gl.Uniform1f(gc->loc.map_circ, 0.0f);
    v23gl.Uniform1f(gc->loc.map_alpha, o->alpha);
    v23gl.Uniform1f(gc->loc.map_vig, 0.0f);
    v23gl.Uniform1f(gc->loc.map_bw, o->border_width);
    v23gl.Uniform4f(gc->loc.map_bc,
                    o->border_col.r, o->border_col.g, o->border_col.b, o->border_col.valid ? o->border_col.a : 0.0f);
    v23gl.Uniform1f(gc->loc.map_swap, 0.0f);
    GLint lp = gc->loc.map_pos;
    GLint lu = gc->loc.map_uv;
    gl_EnableVertexAttribArray(lp);
    gl_EnableVertexAttribArray(lu);
    gl_VertexAttribPointer(lp, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), q);
    gl_VertexAttribPointer(lu, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), q + 2);
    gl_DrawArrays(GL_TRIANGLES, 0, 6);
    v23_disable_attr(lp);
    v23_disable_attr(lu);
}

static void v23_draw_mtex_quad(v23_gl_ctx_t *gc, GLuint tex, float dx, float dy, float dw, float dh,
                               float u1, float v1, v23_rgba_t col) {
    float ww = (float)gc->win_w, wh = (float)gc->win_h;
    float x0 = v23_px_nx(dx, ww),      x1 = v23_px_nx(dx + dw, ww);
    float y0 = v23_px_ny(dy, wh),      y1 = v23_px_ny(dy + dh, wh);
    float q[24] = {
        x0, y0, 0.0f, 0.0f,  x1, y0, u1, 0.0f,  x0, y1, 0.0f, v1,
        x1, y0, u1,   0.0f,  x1, y1, u1, v1,    x0, y1, 0.0f, v1
    };
    v23_use_prog(gc, gc->prog_text);
    v23_bind_tex0(gc, tex);
    gl_Uniform1i(gc->loc.text_tex, 0);
    v23gl.Uniform4f(gc->loc.text_col, col.r, col.g, col.b, col.a);
    GLint lp = gc->loc.text_pos;
    GLint lu = gc->loc.text_uv;
    gl_EnableVertexAttribArray(lp);
    gl_EnableVertexAttribArray(lu);
    gl_VertexAttribPointer(lp, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), q);
    gl_VertexAttribPointer(lu, 2, GL_FLOAT, GL_FALSE, 4 * (GLsizei)sizeof(float), q + 2);
    gl_DrawArrays(GL_TRIANGLES, 0, 6);
    v23_disable_attr(lp);
    v23_disable_attr(lu);
}

static void v23_op_draw_media_text(void *u, int slot, const char *str, float x, float y, const v23_media_text_opts_t *o) {
    v23_gl_ctx_t *gc = (v23_gl_ctx_t *)u;
    if (!str || !str[0] || !gc->prog_text || !gc->media.inited) return;
    if (slot < 0 || slot >= V23_MTEXT_SLOTS) slot = 0;
    v23_mtext_slot_t *ts = &gc->media.tslot[slot];
    int px = (int)(o->size + 0.5f);
    int mw = (int)(o->max_width + 0.5f);
    v23_media_raster_slot(ts, str, px, o->bold, mw, &gc->cur_tex0);
    if (!ts->valid || ts->draw_w <= 0 || ts->draw_h <= 0) return;

    float dw = (float)ts->draw_w;
    float dh = (float)ts->draw_h;
    float dx = x - 8.0f;
    if (o->align == 1) dx = x - dw * 0.5f;
    else if (o->align == 2) dx = x - dw + 8.0f;
    float dy = y - dh * 0.5f;
    if (o->baseline == 2) dy = y;
    else if (o->baseline == 0) dy = y - dh * 0.72f;

    float u1 = dw / (float)V23_MTEX_W;
    float v1 = dh / (float)V23_MTEX_H;

    if (o->shadow > 0.01f) {
        v23_rgba_t shc = { 0.0f, 0.0f, 0.0f, v23_fclamp(o->shadow * o->color.a, 0.0f, 0.85f), 1 };
        v23_draw_mtex_quad(gc, ts->tex, dx, dy + 2.5f, dw, dh, u1, v1, shc);
    }
    v23_draw_mtex_quad(gc, ts->tex, dx, dy, dw, dh, u1, v1, o->color);
}

/* ---- 顶部安全提示横幅（报错时明确展示出错行号，0 黑屏） ---- */
static void v23_set_banner(v23_gl_ctx_t *gc, const char *msg, int level, uint64_t dur_sec) {
    snprintf(gc->banner_text, sizeof(gc->banner_text), "%s", msg ? msg : "");
    gc->banner_level = level;
    gc->banner_until_us = v23_now_us() + dur_sec * 1000000ULL;
}

static void v23_draw_banner(v23_gl_ctx_t *gc, uint64_t now_u) {
    if (!gc->banner_text[0] || now_u > gc->banner_until_us) return;
    v23_rgba_t bg_err  = { 185.0f/255.0f, 28.0f/255.0f, 28.0f/255.0f, 0.94f, 1 };
    v23_rgba_t bg_warn = { 180.0f/255.0f, 83.0f/255.0f, 9.0f/255.0f, 0.94f, 1 };
    v23_rgba_t bg_info = { 14.0f/255.0f, 116.0f/255.0f, 144.0f/255.0f, 0.92f, 1 };
    v23_rgba_t bd = { 1.0f, 1.0f, 1.0f, 0.65f, 1 };
    v23_rect_opts_t ro;
    memset(&ro, 0, sizeof(ro));
    ro.fill = (gc->banner_level == 2) ? bg_err : (gc->banner_level == 1 ? bg_warn : bg_info);
    ro.stroke = bd; ro.line_width = 2.0f; ro.radius = 14.0f;
    /* 避开原车顶部信息栏/路名区与车道指引扩展栏（y = 0..190），固定画在全天候安全区顶边 y = 200 */
    v23_op_rect(gc, 320.0f, 200.0f, 1280.0f, 52.0f, &ro);
    v23_text_opts_t to;
    memset(&to, 0, sizeof(to));
    to.size = 22.0f; to.bold = 1; to.align = 1; to.baseline = 1; to.max_width = 1240.0f;
    to.color = (v23_rgba_t){ 1.0f, 1.0f, 1.0f, 1.0f, 1 };
    v23_op_text(gc, gc->banner_text, 960.0f, 226.0f, &to);
}

/* ---- 编译用户可选 GLSL 光效（仅影响 drawShader，失败不拖垮主皮肤） ---- */
static void v23_compile_user_shader(v23_gl_ctx_t *gc, const v23_theme_meta_t *meta) {
    if (gc->prog_user && v23gl.DeleteProgram) {
        if (gc->cur_prog == gc->prog_user) gc->cur_prog = 0;
        v23gl.DeleteProgram(gc->prog_user);
        gc->prog_user = 0;
    }
    gc->user_shader_ok = 0;
    gc->shader_err[0] = '\0';
    v23_cache_user_locs(gc);
    if (!meta || !meta->has_shader || !meta->shader[0]) return;
    if (strlen(meta->shader) > V23_MAX_SHADER_BYTES) {
        snprintf(gc->shader_err, sizeof(gc->shader_err), "Shader 超 8KB 上限");
        return;
    }
    char err[256];
    GLuint p = v23_compile_prog(v23_vs_quad, meta->shader, err, sizeof(err));
    if (!p) {
        snprintf(gc->shader_err, sizeof(gc->shader_err), "GLSL 光效编译失败: %.180s", err[0] ? err : "unknown");
        v23_set_banner(gc, "光效 Shader 编译失败，已自动仅关闭光效层（主皮肤 60fps 正常）", 1, 6);
        return;
    }
    gc->prog_user = p;
    v23_cache_user_locs(gc);
    gc->user_shader_ok = 1;
}

/* ---- 读取 /tmp/theme_status.json 原地写出（严禁 /tmp rename） ---- */
static void v23_write_status_json(const v23_sandbox_t *cur_sb, const v23_gl_ctx_t *gc,
                                  const char *source, int fallback, const char *err_msg,
                                  int fps, int map_fps) {
    char id_e[128], name_e[192], err_e[512], sh_e[384], src_e[64];
    int idx = fallback ? -1 : ((cur_sb && cur_sb->entry_count > 0) ? cur_sb->active_idx : 0);
    const char *tid = (!fallback && cur_sb && cur_sb->entry_count > 0) ? cur_sb->metas[idx].id : "default_classic";
    const char *tnm = (!fallback && cur_sb && cur_sb->entry_count > 0) ? cur_sb->metas[idx].name : "内置默认经典版";
    v23_json_escape(tid, id_e, sizeof(id_e));
    v23_json_escape(tnm, name_e, sizeof(name_e));
    v23_json_escape(err_msg ? err_msg : "", err_e, sizeof(err_e));
    v23_json_escape(gc->shader_err, sh_e, sizeof(sh_e));
    v23_json_escape(source ? source : "builtin", src_e, sizeof(src_e));

    int target_fps = (access("/mnt/app/eso/bin/apps/cluster/v23_rate60", F_OK) == 0 ||
                      access("/tmp/v23_rate60", F_OK) == 0) ? 60
                   : ((access("/mnt/app/eso/bin/apps/cluster/v23_fps20", F_OK) == 0 ||
                       access("/tmp/v23_fps20", F_OK) == 0) ? 20 : 30);
    const char *nvwsi_env = getenv("NVWSI_ENABLE_BUFFER_SYNC_OPTS");
    int nvwsi_on = (nvwsi_env && strcmp(nvwsi_env, "1") == 0) ? 1 : 0;

    const char *mfmt = gc->map_zero_copy ? "egl_zc" : (gc->map_rgb565 ? "rgb565" : "rgbx8888");
    int roiw = gc->map_last_up_w > 0 ? gc->map_last_up_w : gc->map_w;
    int roih = gc->map_last_up_h > 0 ? gc->map_last_up_h : gc->map_h;

    char buf[4096];
    int o = snprintf(buf, sizeof(buf),
        "{\"ok\":%s,\"mode\":\"v23_gles60\",\"engine_ver\":\"v24.3.3\",\"target_fps\":%d,\"always_clear\":%s,\"nvwsi_fifo\":%s,\"gl_finish\":%s,\"gl_finish_ms\":%.2f,\"map_slots\":%d,\"map_fb_bufs\":%d,\"win_bufs\":%d,"
        "\"map_fmt\":\"%s\",\"map_roi\":\"%dx%d\",\"map_roi_mode\":%s,\"map_copy_ms\":%.1f,\"map_up_ms\":%.1f,\"shm_overruns\":%u,"
        "\"glitch_traps\":%u,\"shield_blocked\":%u,\"shield_events\":%u,"
        "\"media_cover\":%d,\"media_dec_ok\":%u,\"media_dec_fail\":%u,"
        "\"source\":\"%s\",\"theme_id\":\"%s\",\"theme_name\":\"%s\","
        "\"active_idx\":%d,\"theme_count\":%d,\"compile_ms\":%.2f,\"fps\":%d,\"map_fps\":%d,"
        "\"map_zero_copy\":%s,\"night\":%s,\"fallback\":%s,\"error\":%s%s%s,\"shader_error\":%s%s%s,\"themes\":[",
        (!fallback && (!err_msg || !err_msg[0])) ? "true" : "false",
        target_fps, gc->always_clear ? "true" : "false", nvwsi_on ? "true" : "false",
        (gc->gl_finish == 2) ? "true" : "false", gc->last_gl_finish_ms,
        gc->map_zero_copy ? V23_MAP_SLOTS : V23_CPU_SLOTS, gc->map_zero_copy ? 0 : V23_MAP_FB_BUFS, gc->win_bufs,
        mfmt, roiw, roih, gc->use_roi ? "true" : "false", (double)gc->map_copy_ms, (double)gc->map_up_ms_ema, (unsigned)g_shm_overrun_cnt,
        (unsigned)g_v23_probe.traps, (unsigned)g_v23_probe.shield_blocked, (unsigned)g_v23_probe.shield_events,
        gc->media.cover_valid ? 1 : 0, (unsigned)gc->media.decode_cnt, (unsigned)gc->media.decode_fail_cnt,
        src_e, id_e, name_e, idx, cur_sb ? cur_sb->entry_count : 1,
        cur_sb ? cur_sb->last_compile_ms : 0.0, fps, map_fps,
        gc->map_zero_copy ? "true" : "false",
        gc->cur_bus.sys_night ? "true" : "false",
        fallback ? "true" : "false",
        (err_msg && err_msg[0]) ? "\"" : "", (err_msg && err_msg[0]) ? err_e : "null", (err_msg && err_msg[0]) ? "\"" : "",
        gc->shader_err[0] ? "\"" : "", gc->shader_err[0] ? sh_e : "null", gc->shader_err[0] ? "\"" : "");
    if (cur_sb) {
        for (int i = 0; i < cur_sb->entry_count && o < (int)sizeof(buf) - 180; i++) {
            char ei[96], en[144];
            v23_json_escape(cur_sb->metas[i].id, ei, sizeof(ei));
            v23_json_escape(cur_sb->metas[i].name, en, sizeof(en));
            o += snprintf(buf + o, sizeof(buf) - (size_t)o, "%s{\"id\":\"%s\",\"name\":\"%s\"}",
                          i > 0 ? "," : "", ei, en);
        }
    }
    o += snprintf(buf + o, sizeof(buf) - (size_t)o, "]}\n");
    int fd = open("/tmp/theme_status.json", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) {
        (void)write(fd, buf, (size_t)o);
        close(fd);
    }
}

/* ---- 读取外部皮肤文件（最大 128 KB） ---- */
static v23_file_sig_t v23_stat_theme_sig(const char *path) {
    return v23_stat_theme_sig_path(path);
}

/* /tmp 位于 QNX /dev/shmem（严禁 rename），以 /tmp/v23_theme_live_seq 为新版本提交完成信号 */
static v23_file_sig_t v23_stat_live_sig(const char *path) {
    return v23_stat_live_sig_paths(path, "/tmp/v23_theme_live_seq");
}

static char *v23_read_theme_file(const char *path, size_t *len_out) {
    if (len_out) *len_out = 0;
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size <= 0 || (size_t)st.st_size > V23_MAX_THEME_BYTES) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *buf = (char *)malloc((size_t)st.st_size + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t n = fread(buf, 1, (size_t)st.st_size, f);
    fclose(f);
    buf[n] = '\0';
    if (len_out) *len_out = n;
    return buf;
}

/* ---- 从 dash.c + navbox.c 刷新 60fps 车辆与导航总线 ---- */
static void v23_update_telemetry(v23_bus_t *bus, float dt, int map_live, int auto_night, int fps, int map_fps, double sim_t) {
    static uint64_t last_poll_ms = 0;
    static dash_vals_t raw_v;
    static int raw_inited = 0;
    static double rpm_peak = 0.0, rpm_hold = 0.0;
    static double sm_rpm = 0, sm_spd = 0, sm_rspd = 0, sm_pwr = 0, sm_tq = 0, sm_ped = 0, sm_brk = 0, sm_str = 0, sm_yaw = 0;
    static double sm_g = 0, sm_glong = 0, sm_glat = 0, sm_pitch = 0, sm_roll = 0, sm_oil = 0, sm_gb = 0, sm_alt = 0;

    uint64_t now_ms = v23_now_us() / 1000ULL;
    if (!raw_inited || now_ms - last_poll_ms >= 33ULL) {
        last_poll_ms = now_ms;
        raw_inited = 1;
        FILE *sf = fopen(DASH_STATE, "r");
        if (sf) {
            char l[2048];
            if (fgets(l, sizeof(l), sf) && strchr(l, '\n')) dash_parse(l, &raw_v);
            fclose(sf);
        }
        /* 解析导航快照供 bus.nav.* 使用 */
        FILE *nf = fopen(NAV_STATE_PATH, "r");
        if (nf) {
            char nb[8192];
            size_t nn = fread(nb, 1, sizeof(nb) - 1, nf);
            fclose(nf);
            nb[nn] = '\0';
            if (nn > 0 && strstr(nb, "current_slot:")) {
                nav_state_t ns;
                nav_parse_state(nb, &ns);
                bus->nav_live = ns.live ? 1 : 0;
                bus->nav_dist_m = ns.dist_to_maneuver >= 0 ? ns.dist_to_maneuver : 0;
                bus->nav_rem_dist_km = ns.dist_remaining >= 0 ? (double)ns.dist_remaining / 1000.0 : 0.0;
                bus->nav_rem_min = v23_calc_rem_min(ns.time_remaining);
                snprintf(bus->nav_road, sizeof(bus->nav_road), "%s", ns.s0_road[0] ? ns.s0_road : ns.cur_road);
                snprintf(bus->nav_next_road, sizeof(bus->nav_next_road), "%s", ns.s1_road);
                snprintf(bus->nav_action, sizeof(bus->nav_action), "%s", ns.s0_desc);
                snprintf(bus->nav_turn_type, sizeof(bus->nav_turn_type), "%s",
                         v23_map_turn_type(ns.s0_type, ns.s0_junction, ns.s0_driving_side));
                v23_format_eta(ns.eta, ns.time_remaining, g_nav_conf.tz_offset,
                               time(NULL), bus->nav_eta, sizeof(bus->nav_eta));
            }
        }
    }

    int dummy = 0, p_has = 0, tq_has = 0, w_has = 0;
    double r_rpm  = v23_sanitize_num((double)raw_v.rpm, &dummy);
    double r_spd  = v23_sanitize_num((double)raw_v.spd, &dummy);
    double r_rspd = v23_sanitize_num((double)raw_v.rspd, &dummy);
    if (DASH_NAN(raw_v.rspd)) r_rspd = r_spd;
    double r_pwr  = v23_sanitize_num((double)raw_v.p, &p_has);
    double r_tq   = v23_sanitize_num((double)raw_v.tq, &tq_has);
    bus->ready_power  = (p_has  && raw_v.pok  != 0) ? 1 : 0;
    bus->ready_torque = (tq_has && raw_v.tqok != 0) ? 1 : 0;
    if (!bus->ready_power)  r_pwr = 0.0;
    if (!bus->ready_torque) r_tq  = 0.0;
    double r_ped = v23_sanitize_num((double)raw_v.ped, &dummy);
    double r_brk = v23_sanitize_num((double)raw_v.brk, &dummy);
    double r_str = v23_sanitize_num((double)raw_v.str, &dummy);
    double r_yaw = v23_sanitize_num((double)raw_v.yaw, &dummy);
    double r_gx  = v23_sanitize_num((double)raw_v.gx, &dummy);
    double r_gy  = v23_sanitize_num(g_dash_conf.lat_flip ? -(double)raw_v.gy : (double)raw_v.gy, &dummy);
    double r_g   = nav_sqrt(r_gx * r_gx + r_gy * r_gy);
    if (r_gx < -0.02) r_g = -r_g;
    double r_oil = v23_sanitize_num((double)raw_v.oil, &bus->ready_oil);
    double r_gb  = v23_sanitize_num((double)raw_v.gbt, &bus->ready_gearbox);
    double r_alt = v23_sanitize_num((double)raw_v.alt, &bus->ready_alt);
    double r_cab = v23_sanitize_num((double)raw_v.cab, &bus->ready_cabin);
    double r_tpfl = v23_sanitize_num((double)raw_v.tpfl, &dummy);
    double r_tpfr = v23_sanitize_num((double)raw_v.tpfr, &dummy);
    double r_tprl = v23_sanitize_num((double)raw_v.tprl, &dummy);
    double r_tprr = v23_sanitize_num((double)raw_v.tprr, &dummy);
    int w0 = 0, w1 = 0, w2 = 0, w3 = 0;
    double r_wfl = v23_sanitize_num((double)raw_v.wfl, &w0);
    double r_wfr = v23_sanitize_num((double)raw_v.wfr, &w1);
    double r_wrl = v23_sanitize_num((double)raw_v.wrl, &w2);
    double r_wrr = v23_sanitize_num((double)raw_v.wrr, &w3);
    w_has = (w0 || w1 || w2 || w3) ? 1 : 0;
    double r_pit = v23_sanitize_num((double)raw_v.pitch, &dummy);
    double r_rol = v23_sanitize_num((double)raw_v.roll, &dummy);

    double a = 1.0 - (double)v23_exp_negf(15.0f * dt);
    sm_rpm  += (r_rpm  - sm_rpm)  * a;
    sm_spd  += (r_spd  - sm_spd)  * a;
    sm_rspd += (r_rspd - sm_rspd) * a;
    sm_pwr  += (r_pwr  - sm_pwr)  * a;
    sm_tq   += (r_tq   - sm_tq)   * a;
    sm_ped  += (r_ped  - sm_ped)  * a;
    sm_brk  += (r_brk  - sm_brk)  * a;
    sm_str  += (r_str  - sm_str)  * a;
    sm_yaw  += (r_yaw  - sm_yaw)  * a;
    sm_g    += (r_g    - sm_g)    * a;
    sm_glong += (r_gx - sm_glong) * a;
    sm_glat  += (r_gy - sm_glat)  * a;
    sm_pitch += (r_pit - sm_pitch) * a;
    sm_roll  += (r_rol - sm_roll)  * a;
    sm_oil  += (r_oil  - sm_oil)  * a;
    sm_gb   += (r_gb   - sm_gb)   * a;
    sm_alt  += (r_alt  - sm_alt)  * a;

    if (sm_rpm >= rpm_peak) { rpm_peak = sm_rpm; rpm_hold = 0.45; }
    else if (rpm_hold > 0.0) { rpm_hold -= dt; }
    else { rpm_peak += (sm_rpm - rpm_peak) * (dt * 4.5 < 1.0 ? dt * 4.5 : 1.0); }

    bus->rpm = sm_rpm; bus->rpm_raw = r_rpm; bus->rpm_peak = rpm_peak;
    bus->speed = sm_spd; bus->speed_raw = r_spd;
    bus->real_speed = sm_rspd; bus->real_speed_raw = r_rspd;
    bus->power = sm_pwr; bus->torque = sm_tq; bus->pedal = sm_ped; bus->brake = sm_brk; bus->steer = sm_str; bus->yaw = sm_yaw;
    bus->g = sm_g; bus->glong = sm_glong; bus->glat = sm_glat;
    bus->oil = sm_oil; bus->gearbox = sm_gb; bus->alt = sm_alt; bus->cabin = r_cab;
    bus->coolant = v23_sanitize_num((double)raw_v.cool, &dummy);
    bus->outside = v23_sanitize_num((double)raw_v.out, &dummy);
    bus->cons    = v23_sanitize_num((double)raw_v.cv, &dummy);
    bus->fuel    = v23_calc_fuel(raw_v.tank, g_dash_conf.tank_l, &dummy);
    bus->range   = v23_sanitize_num((double)raw_v.rng, &dummy);
    bus->pitch = sm_pitch; bus->roll = sm_roll;
    bus->tpfl = r_tpfl; bus->tpfr = r_tpfr; bus->tprl = r_tprl; bus->tprr = r_tprr;
    bus->wfl = r_wfl; bus->wfr = r_wfr; bus->wrl = r_wrl; bus->wrr = r_wrr;
    bus->ready_wheels = w_has;
    bus->cond_flags = (raw_v.cf >= 0) ? raw_v.cf : 0;
    v23_calc_tires((double)raw_v.tpfl, (double)raw_v.tpfr, (double)raw_v.tprl, (double)raw_v.tprr,
                   &bus->ready_tires, bus->tires, sizeof(bus->tires));
    bus->t100 = v23_sanitize_num((double)raw_v.t1, &bus->ready_t100);
    bus->t100_running = (!DASH_NAN(raw_v.t1r) && raw_v.t1r > 0.0f) ? 1 : 0;
    bus->pmax = bus->ready_power ? v23_sanitize_num((double)raw_v.pmx, &dummy) : 0.0;
    bus->tqmax = bus->ready_torque ? v23_sanitize_num((double)raw_v.tqx, &dummy) : 0.0;
    bus->gmax = v23_sanitize_num((double)raw_v.gmx, &dummy);
    v23_fill_board_computer(bus, raw_v.avg, raw_v.dist, raw_v.bspd, raw_v.btime,
                            raw_v.odo, g_dash_conf.trip_base);
    bus->gear_num = (raw_v.gc >= 1 && raw_v.gc <= 10) ? raw_v.gc : 0;
    v23_format_gear(raw_v.gm, bus->gear_num, bus->gear, sizeof(bus->gear));

    bus->sys_map_live = map_live;
    bus->sys_night = auto_night;
    bus->sys_acc = (raw_v.acc == 1) ? 1 : 0;
    bus->sys_time = sim_t;
    bus->sys_dt = dt;
    bus->sys_fps = fps;
    bus->sys_map_fps = map_fps;

    bus->conf_show = g_box[0].conf.enabled ? 1 : 0;
    bus->conf_r_show = g_box[1].conf.enabled ? 1 : 0;
    bus->conf_bars = g_dash_conf.bars;
    bus->conf_alpha = g_dash_conf.alpha;
    bus->conf_nav_box = g_nav_conf.enabled;
    bus->conf_tank_l = g_dash_conf.tank_l;
    snprintf(bus->conf_nav_side, sizeof(bus->conf_nav_side), "%s", g_nav_conf.side == 0 ? "left" : "right");
    snprintf(bus->conf_accent, sizeof(bus->conf_accent), "%s", g_dash_conf.accent[0] ? g_dash_conf.accent : "#22d3ee");
}

/* 将解码线程已预拷贝至 cached RAM (cpu_buf[sl]) 的地图帧上传到下一张 3 槽私有纹理
 * （默认全图零二次拷贝直传 GPU，仅显式启用 v23_map_roi 时打包子矩形） */
static void v23_upload_map_slot(v23_gl_ctx_t *gc, int sl, int force_full) {
    if (!gc || gc->map_zero_copy || sl < 0 || sl >= V23_CPU_SLOTS || !g_v23_map.cpu_buf[sl]) return;
    int bpp = gc->map_rgb565 ? 2 : 4;
    int st  = gc->map_w * bpp;
    if (st <= 0 || gc->map_h <= 0) return;

    int rx0 = 0, ry0 = 0, rx1 = gc->map_w, ry1 = gc->map_h;
    int do_full = (!gc->use_roi || force_full || gc->map_full_upload_rem > 0 || !gc->map_roi_valid) ? 1 : 0;
    if (!do_full) {
        int cw = gc->map_roi_x1 - gc->map_roi_x0;
        int ch = gc->map_roi_y1 - gc->map_roi_y0;
        if (cw > 0 && ch > 0 && (cw < gc->map_w - 32 || ch < gc->map_h - 16)) {
            rx0 = gc->map_roi_x0; ry0 = gc->map_roi_y0;
            rx1 = gc->map_roi_x1; ry1 = gc->map_roi_y1;
        } else {
            do_full = 1;
        }
    }
    if (!force_full && do_full && gc->map_full_upload_rem > 0) gc->map_full_upload_rem--;

    int rw = rx1 - rx0;
    int rh = ry1 - ry0;
    size_t row_bytes = (size_t)rw * (size_t)bpp;
    const uint8_t *src_px = g_v23_map.cpu_buf[sl];
    const uint8_t *up_ptr = NULL;

    uint64_t t0 = v23_now_us();
    if (rx0 == 0 && rw == gc->map_w) {
        /* 全图或整行子区：cpu_buf[sl] 已紧密排布于 cached RAM，零二次拷贝直接提交 */
        up_ptr = src_px + (size_t)ry0 * (size_t)st;
    } else if (gc->map_tight_buf) {
        size_t xoff = (size_t)rx0 * (size_t)bpp;
        for (int ry = 0; ry < rh; ry++) {
            memcpy(gc->map_tight_buf + (size_t)ry * row_bytes,
                   src_px + (size_t)(ry0 + ry) * (size_t)st + xoff, row_bytes);
        }
        up_ptr = gc->map_tight_buf;
    } else {
        /* 未分配 ROI 临时缓冲时安全退回整幅直传，绝不静默丢帧 */
        rx0 = 0; ry0 = 0; rx1 = gc->map_w; ry1 = gc->map_h;
        rw = gc->map_w; rh = gc->map_h;
        row_bytes = (size_t)rw * (size_t)bpp;
        up_ptr = src_px;
    }

    int next_fb = (gc->map_fb_idx + 1) % V23_MAP_FB_BUFS;
    GLenum gl_fmt  = gc->map_rgb565 ? GL_RGB : GL_RGBA;
    GLenum gl_type = gc->map_rgb565 ? GL_UNSIGNED_SHORT_5_6_5 : GL_UNSIGNED_BYTE;
    gl_ActiveTexture(GL_TEXTURE0);
    gl_BindTexture(GL_TEXTURE_2D, gc->map_tex_fb[next_fb]);
    gc->cur_tex0 = gc->map_tex_fb[next_fb];
    if (v23gl.PixelStorei) v23gl.PixelStorei(GL_UNPACK_ALIGNMENT, ((row_bytes & 3u) == 0u) ? 4 : 2);
    gl_TexSubImage2D(GL_TEXTURE_2D, 0, rx0, ry0, rw, rh, gl_fmt, gl_type, up_ptr);

    uint64_t up_us = v23_now_us() - t0;
    float up_ms = (float)up_us * 0.001f;
    gc->map_up_ms_ema = (gc->map_up_ms_ema <= 0.01f) ? up_ms : (gc->map_up_ms_ema * 0.8f + up_ms * 0.2f);
    gc->map_fb_idx = next_fb;
    gc->fb_cov_x0[next_fb] = rx0; gc->fb_cov_y0[next_fb] = ry0;
    gc->fb_cov_x1[next_fb] = rx1; gc->fb_cov_y1[next_fb] = ry1;
    gc->map_last_up_w = rw;
    gc->map_last_up_h = rh;
}

/* ---- 统一 60fps GLES2 + QuickJS 主循环（v23.4：with_carplay_map=1 与 =0 一律自建独立 own_ctx + 4 缓冲 own_win） ---- */
static int v23_run_gl_loop(int with_carplay_map) {
    /* GL 渲染线程保持礼貌降 1 级（base-1），守住 dio_manager（base）无线音频/ChaCha20 解密零卡顿底线（#19）；
     * #14 长途高德 80~258ms 跳帧已核实系 carpos_worker 同级抢占（已降 2 级至 base-3 与封面线程同级），
     * 且纯经典直贴通道（v23_mode=0）实测仍约 9~10 分钟闪一次，故绝不冒险抬高 GL 线程优先级。 */
    v23_lower_thread_priority(1);
    screen_context_t own_ctx = NULL;
    screen_window_t  own_win = NULL;
    screen_window_t  target_win = NULL;
    int ww = V23_CANVAS_W, wh = V23_CANVAS_H;
    int alloc_win_bufs = 0;

    if (with_carplay_map) {
        /* 屏蔽 GL 子线程的 SIGUSR1/SIGUSR2/SIGTERM/SIGINT，确保全部信号确定性投递给解码主线程，绝不打断 libscreen/libEGL */
        sigset_t gl_sig_mask;
        sigemptyset(&gl_sig_mask);
        sigaddset(&gl_sig_mask, SIGUSR1);
        sigaddset(&gl_sig_mask, SIGUSR2);
        sigaddset(&gl_sig_mask, SIGTERM);
        sigaddset(&gl_sig_mask, SIGINT);
        pthread_sigmask(SIG_BLOCK, &gl_sig_mask, NULL);
        ww = (g_post_w > 0) ? g_post_w : V23_CANVAS_W;
        wh = (g_post_h > 0) ? g_post_h : V23_CANVAS_H;
    } else {
        v23_diag_reset();
        signal(SIGTERM, v23_on_sig);
        signal(SIGINT,  v23_on_sig);
        ww = DISP_W;
        wh = DISP_H;
    }

    /* v23.4 核心隔离：无论是否带 CarPlay 地图流，GL 渲染线程一律创建专属 screen_context_t 与独立窗口，
     * 彻底杜绝 eglSwapBuffers 与解码线程 screen_blit 并发重入同一个 g_dec.scr_ctx 命令队列。 */
    if (screen_create_context(&own_ctx, SCREEN_APPLICATION_CONTEXT) != 0) {
        v23_diag("v23: screen_create_context(own_ctx) failed errno=%d", errno);
        return 10;
    }
    {
        typedef int (*fn_cwt_t)(screen_window_t *, screen_context_t, int);
        fn_cwt_t cwt = (fn_cwt_t)dlsym(RTLD_DEFAULT, "screen_create_window_type");
        int wrc = cwt ? cwt(&own_win, own_ctx, 0) : screen_create_window(&own_win, own_ctx);
        if (wrc != 0) {
            v23_diag("v23: screen_create_window(own_win) failed rc=%d errno=%d", wrc, errno);
            screen_destroy_context(own_ctx);
            return 11;
        }
    }
    {
        const char *did = cl_disp_id();
        int sz[2] = { ww, wh };
        int fmt = SCREEN_FORMAT_RGBX8888;
        int usage = SCREEN_USAGE_OPENGL_ES2;
        int transp = SCREEN_TRANSPARENCY_NONE;
        int bg_col = (int)0xff000000u;
        int vis = 1;
        int swap_iv = 1;
        screen_set_window_property_iv(own_win, SCREEN_PROPERTY_SIZE, sz);
        screen_set_window_property_iv(own_win, SCREEN_PROPERTY_BUFFER_SIZE, sz);
        screen_set_window_property_iv(own_win, SCREEN_PROPERTY_FORMAT, &fmt);
        screen_set_window_property_iv(own_win, SCREEN_PROPERTY_USAGE, &usage);
        screen_set_window_property_iv(own_win, SCREEN_PROPERTY_TRANSPARENCY, &transp);
        screen_set_window_property_iv(own_win, SCREEN_PROPERTY_COLOR, &bg_col);
        screen_set_window_property_cv(own_win, SCREEN_PROPERTY_ID_STRING, (int)strlen(did), did);
        screen_set_window_property_iv(own_win, SCREEN_PROPERTY_VISIBLE, &vis);
        screen_set_window_property_iv(own_win, SCREEN_PROPERTY_SWAP_INTERVAL, &swap_iv);
        screen_flush_context(own_ctx, 0);

        /* 优先分配 4 个窗口渲染缓冲（V23_WIN_BUFFERS=4），避免双缓冲下 displaymanager 异步扫描 LVDS2 时被 glClear 追尾产生白横条纹 */
        for (int want_nb = V23_WIN_BUFFERS; want_nb >= 2; want_nb--) {
            int brc;
            do { brc = screen_create_window_buffers(own_win, want_nb); } while (brc < 0 && errno == EINTR);
            if (brc == 0) { alloc_win_bufs = want_nb; break; }
        }
        if (alloc_win_bufs < 2) {
            v23_diag("v23: screen_create_window_buffers failed errno=%d", errno);
            screen_destroy_window(own_win);
            screen_destroy_context(own_ctx);
            return 12;
        }
    }
    target_win = own_win;

    v23_diag("[1] eglInit start own_ctx=%p own_win=%p %dx%d win_bufs=%d map=%d",
             (void *)own_ctx, (void *)target_win, ww, wh, alloc_win_bufs, with_carplay_map);
    EGLDisplay edpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (edpy == EGL_NO_DISPLAY || !eglInitialize(edpy, NULL, NULL)) {
        v23_diag("[1] eglInitialize failed err=0x%x", eglGetError());
        screen_destroy_window(own_win); screen_destroy_context(own_ctx);
        return 13;
    }
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLint cfg_attr[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_NONE
    };
    EGLConfig ecfg; EGLint ncfg = 0;
    if (!eglChooseConfig(edpy, cfg_attr, &ecfg, 1, &ncfg) || ncfg < 1) {
        v23_diag("[2] eglChooseConfig failed ncfg=%d err=0x%x", (int)ncfg, eglGetError());
        eglTerminate(edpy); screen_destroy_window(own_win); screen_destroy_context(own_ctx);
        return 14;
    }
    v23_diag("[2] eglChooseConfig ok ncfg=%d", (int)ncfg);
    EGLSurface esurf = eglCreateWindowSurface(edpy, ecfg, (EGLNativeWindowType)target_win, NULL);
    if (esurf == EGL_NO_SURFACE) {
        v23_diag("[3] eglCreateWindowSurface failed err=0x%x", eglGetError());
        eglTerminate(edpy); screen_destroy_window(own_win); screen_destroy_context(own_ctx);
        return 15;
    }
    v23_diag("[3] eglCreateWindowSurface ok");
    EGLint ctx_attr[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLContext ectx = eglCreateContext(edpy, ecfg, EGL_NO_CONTEXT, ctx_attr);
    if (ectx == EGL_NO_CONTEXT || !eglMakeCurrent(edpy, esurf, esurf, ectx)) {
        v23_diag("[4] eglMakeCurrent failed ctx=%p err=0x%x", (void *)ectx, eglGetError());
        if (ectx != EGL_NO_CONTEXT) eglDestroyContext(edpy, ectx);
        eglDestroySurface(edpy, esurf); eglTerminate(edpy);
        screen_destroy_window(own_win); screen_destroy_context(own_ctx);
        return 16;
    }
    eglSwapInterval(edpy, 1); /* 锁 60fps 垂直同步 */
    while (eglGetError() != EGL_SUCCESS) {}
    v23_diag("[4] eglMakeCurrent + swapInterval=1 ok");

    load_gl();
    if (v23_load_extra_gl() != 0) {
        v23_diag("[5] missing GLES2 symbols (CreateShader=%p DrawArrays=%p U1f=%p U2f=%p U4f=%p)",
                 (void *)gl_CreateShader, (void *)gl_DrawArrays,
                 (void *)v23gl.Uniform1f, (void *)v23gl.Uniform2f, (void *)v23gl.Uniform4f);
        return 18;
    }
    v23_diag("[5] load_gl + extra_gl ok");

    /* 堆分配渲染上下文与双 QuickJS 沙盒（合计 ~150 KB），严禁压在 QNX 子线程栈上 */
    v23_gl_ctx_t  *gc      = (v23_gl_ctx_t *)calloc(1, sizeof(v23_gl_ctx_t));
    v23_sandbox_t *fb_sb   = (v23_sandbox_t *)calloc(1, sizeof(v23_sandbox_t));
    v23_sandbox_t *user_sb = (v23_sandbox_t *)calloc(1, sizeof(v23_sandbox_t));
    if (!gc || !fb_sb || !user_sb) {
        v23_diag("[5] heap alloc failed");
        free(user_sb); free(fb_sb); free(gc);
        return 17;
    }
    gc->edpy = edpy;
    gc->win_w = ww;
    gc->win_h = wh;
    gc->win_bufs = alloc_win_bufs;
    gc->gl_finish = 0;
    gc->map_has_stream = with_carplay_map;
    gc->map_w = with_carplay_map ? g_v23_map.width : ww;
    gc->map_h = with_carplay_map ? g_v23_map.height : wh;
    /* 初始绑定在显槽 front（非零拷贝用 cpu_front=2，零拷贝用 front_idx=2），绝不落在解码线程写入槽 0 */
    gc->map_active_slot = (with_carplay_map && !g_v23_map.zc_alloc) ? g_v23_map.cpu_front : g_v23_map.front_idx;
    gc->map_ever_flipped = 0;
    gc->use_roi = (access("/mnt/app/eso/bin/apps/cluster/v23_map_roi", F_OK) == 0 ||
                   access("/tmp/v23_map_roi", F_OK) == 0) ? 1 : 0;

    char sh_err[256];
    gc->prog_solid  = v23_compile_prog(v23_vs_solid, v23_fs_solid, sh_err, sizeof(sh_err));
    gc->prog_rrect  = v23_compile_prog(v23_vs_quad,  v23_fs_rrect, sh_err, sizeof(sh_err));
    gc->prog_circle = v23_compile_prog(v23_vs_quad,  v23_fs_circle, sh_err, sizeof(sh_err));
    gc->prog_map    = v23_compile_prog(v23_vs_quad,  v23_fs_map, sh_err, sizeof(sh_err));
    gc->prog_bgra   = v23_compile_prog(v23_vs_quad,  v23_fs_bgra, sh_err, sizeof(sh_err));
    gc->prog_text   = v23_compile_prog(v23_vs_quad,  v23_fs_alpha_text, sh_err, sizeof(sh_err));
    if (!gc->prog_solid || !gc->prog_rrect || !gc->prog_map || !gc->prog_bgra || !gc->prog_text) {
        v23_diag("[6] core shader compile failed: %s", sh_err);
        free(user_sb); free(fb_sb); free(gc);
        return 19;
    }
    v23_cache_core_locs(gc);
    v23_cache_user_locs(gc);
    v23_diag("[6] core shaders ok (solid=%u rrect=%u circle=%u map=%u bgra=%u text=%u)",
             gc->prog_solid, gc->prog_rrect, gc->prog_circle, gc->prog_map, gc->prog_bgra, gc->prog_text);

    /* 初始化共享 TTF 字形图集与苹果毛玻璃音乐模式扩展纹理 */
    v23_atlas_init(&gc->atlas);
    v23_media_init(&gc->media);
    v23_diag("[7] atlas ok tex=%u media_blur_prog=%u", gc->atlas.tex, gc->media.prog_blur);

    /* 初始化 CarPlay 地图纹理：v24.3.2 默认走零闪屏 3 槽私有纹理池 + 解码线程预拷贝全图直传，
     * 仅显式建 v23_force_zerocopy 时才启用实验性 EGLImage 零拷贝 */
    if (with_carplay_map && g_v23_map.initialized) {
        int zc_ok = 0;
        int want_zc = g_v23_map.zc_alloc;
        if (want_zc && v23gl.EglCreateImageKHR && v23gl.GlEGLImageTargetTex2D) {
            zc_ok = 1;
            gl_GenTextures(V23_MAP_SLOTS, gc->map_tex);
            for (int i = 0; i < V23_MAP_SLOTS; i++) {
                gc->map_egl_img[i] = v23gl.EglCreateImageKHR(edpy, EGL_NO_CONTEXT, EGL_NATIVE_PIXMAP_KHR,
                                                             (EGLClientBuffer)g_v23_map.pix[i], NULL);
                if (!gc->map_egl_img[i]) { zc_ok = 0; break; }
                gl_BindTexture(GL_TEXTURE_2D, gc->map_tex[i]);
                gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                v23gl.GlEGLImageTargetTex2D(GL_TEXTURE_2D, gc->map_egl_img[i]);
            }
            gc->cur_tex0 = 0;
        }
        if (zc_ok) {
            gc->map_zero_copy = 1;
            v23_diag("[8] map_tex EGL_KHR_image_pixmap ZERO-COPY active (experimental, slots=%d)", V23_MAP_SLOTS);
        } else if (g_v23_map.zc_alloc && !g_v23_map.ptr[0]) {
            v23_diag("[8] eglCreateImageKHR failed on pure OPENGL_ES2 pixmap -> aborting for fallback");
            free(user_sb); free(fb_sb); free(gc);
            return 21;
        } else {
            gc->map_zero_copy = 0;
            gc->map_rgb565 = g_v23_map.is_rgb565 ? 1 : 0;
            for (int i = 0; i < V23_MAP_SLOTS; i++) {
                if (gc->map_egl_img[i] && v23gl.EglDestroyImageKHR) {
                    v23gl.EglDestroyImageKHR(edpy, gc->map_egl_img[i]);
                    gc->map_egl_img[i] = NULL;
                }
            }
            gl_GenTextures(V23_MAP_FB_BUFS, gc->map_tex_fb);
            /* 安全零初始化，绝不传 NULL；3 槽私有纹理池确保上传目标槽距 GPU 在读槽至少隔 2 帧 */
            size_t bpp = gc->map_rgb565 ? 2u : 4u;
            GLenum gl_fmt  = gc->map_rgb565 ? GL_RGB : GL_RGBA;
            GLenum gl_type = gc->map_rgb565 ? GL_UNSIGNED_SHORT_5_6_5 : GL_UNSIGNED_BYTE;
            uint8_t *zbuf = (uint8_t *)calloc((size_t)gc->map_w * (size_t)gc->map_h, bpp);
            if (v23gl.PixelStorei) v23gl.PixelStorei(GL_UNPACK_ALIGNMENT, ((((size_t)gc->map_w * bpp) & 3u) == 0u) ? 4 : 2);
            for (int b = 0; b < V23_MAP_FB_BUFS; b++) {
                gl_BindTexture(GL_TEXTURE_2D, gc->map_tex_fb[b]);
                gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                if (zbuf) {
                    gl_TexImage2D(GL_TEXTURE_2D, 0, (GLint)gl_fmt, gc->map_w, gc->map_h, 0, gl_fmt, gl_type, zbuf);
                }
                gc->fb_cov_x0[b] = 0; gc->fb_cov_y0[b] = 0;
                gc->fb_cov_x1[b] = gc->map_w; gc->fb_cov_y1[b] = gc->map_h;
            }
            free(zbuf);
            gc->map_fb_idx = 0;
            gc->cur_tex0 = 0;
            gc->map_full_upload_rem = V23_MAP_FB_BUFS;
            /* 默认全图模式直接从解码线程预拷贝的 cached cpu_buf[sl] 上传（零二次拷贝）；仅显式启 v23_map_roi 才分配打包缓冲 */
            gc->map_tight_buf = gc->use_roi ? (uint8_t *)malloc((size_t)gc->map_w * (size_t)gc->map_h * bpp) : NULL;
            v23_diag("[8] map_tex glTexSubImage2D pool x%d ready (%dx%d fmt=%s stride=%d roi=%d tight_buf=%d)",
                     V23_MAP_FB_BUFS, gc->map_w, gc->map_h, gc->map_rgb565 ? "RGB565" : "RGBX8888",
                     g_v23_map.stride[0], gc->use_roi, gc->map_tight_buf ? 1 : 0);
        }
    }
    /* pre-swap glFinish 策略：默认关闭（消除 auto_on_clear 自相矛盾并对齐 v24.1 2h 0 撕裂基线），
     * 显式建 v23_gl_finish 时强制每帧执行（供实车非全屏 A/B 验收对比）。 */
    {
        int force_fin = (access("/mnt/app/eso/bin/apps/cluster/v23_gl_finish", F_OK) == 0 ||
                         access("/tmp/v23_gl_finish", F_OK) == 0);
        int force_clr = (access("/mnt/app/eso/bin/apps/cluster/v23_always_clear", F_OK) == 0 ||
                         access("/tmp/v23_always_clear", F_OK) == 0);
        gc->gl_finish = force_fin ? 2 : 0;
        gc->always_clear = force_clr ? 1 : 0;
        v23_diag("[8b] pre-swap glFinish=%d always_clear=%d (zc=%d roi=%d force_fin=%d)",
                 gc->gl_finish, gc->always_clear, gc->map_zero_copy, gc->use_roi, force_fin);
    }

    /* 读取 dash.conf 并初始化左右信息框与导航卡 GL 纹理（复用 dash.c + navbox.c） */
    {
        static const char *cl[] = { "/tmp/cl.conf", "/mnt/app/eso/bin/apps/cluster/cl.conf" };
        static const char *dc[] = { "/tmp/dash.conf", "/mnt/app/eso/bin/apps/cluster/dash.conf" };
        dash_read_conf_file(cl);
        dash_read_conf_file(dc);
        dash_layout_all();
    }
    if (v23gl.PixelStorei) v23gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gl_GenTextures(2, gc->dash_tex);
    for (int b = 0; b < 2; b++) {
        dash_use(b);
        if (g_dash_conf.enabled && g_nrows > 0 && g_dash_w > 0 && g_dash_h > 0) {
            gc->dash_en[b] = 1; gc->dash_w[b] = g_dash_w; gc->dash_h[b] = g_dash_h;
            gl_BindTexture(GL_TEXTURE_2D, gc->dash_tex[b]);
            gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            gl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, g_dash_w, g_dash_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, g_dash_pxbuf[b]);
        }
    }
    dash_use(0);

    gl_GenTextures(1, &gc->nav_tex);
    gc->nav_w = g_nav_w > 0 ? g_nav_w : 295;
    gc->nav_h = g_nav_h > 0 ? g_nav_h : 308;
    gl_BindTexture(GL_TEXTURE_2D, gc->nav_tex);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, gc->nav_w, gc->nav_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, g_nav_px);
    gc->cur_tex0 = 0;
    v23_diag("[9] dash/nav tex ok (dash0=%dx%d nav=%dx%d)", gc->dash_w[0], gc->dash_h[0], gc->nav_w, gc->nav_h);

    /* 初始化双沙盒：fb_sb 永久持有内置默认皮肤保底；user_sb 运行用户/热重载皮肤 */
    v23_draw_ops_t ops = {
        gc, v23_op_clear, v23_op_draw_map, v23_op_draw_shader, v23_op_rect, v23_op_circle,
        v23_op_line, v23_op_poly, v23_op_arc, v23_op_ticks, v23_op_needle, v23_op_seg_bar,
        v23_op_bi_bar, v23_op_range_bar, v23_op_text, v23_op_dash_box, v23_op_nav_card, v23_op_turn_arrow,
        v23_op_draw_cover_blur, v23_op_draw_cover, v23_op_draw_media_text
    };
    if (v23_sandbox_init(fb_sb, &ops) != 0 ||
        v23_sandbox_load_code(fb_sb, "default_classic.js", V23_DEFAULT_CLASSIC_JS, strlen(V23_DEFAULT_CLASSIC_JS)) != 0) {
        v23_diag("[10] fallback sandbox init failed: %s", fb_sb->last_err);
        v23_sandbox_destroy(fb_sb);
        v23_media_destroy(&gc->media);
        free(gc->map_tight_buf); free(user_sb); free(fb_sb); free(gc);
        return 20;
    }
    v23_diag("[10] fb_sb default_classic ok");

    int using_user = 0;
    int fallback_active = 0;
    size_t loaded_user_len = 0;
    uint64_t loaded_user_hash = 0;
    int slow_frames = 0;
    int timeout_streak = 0;
    int clean_boot_frames = 0;
    int boot_sentinel_active = 0;
    int ready_written = 0;
    char cur_source[32] = "builtin";
    char cur_err[512] = "";
    time_t last_sel_mt = 0;
    char last_sel_txt[64] = "";

    static const char *V23_LIVE_THEME_PATH  = "/tmp/theme_live.js";
    static const char *V23_SAVED_THEME_PATH = "/mnt/app/eso/bin/apps/cluster/themes_user/my_theme.js";

    /* 冷启动死循环哨兵检测：若上次加载固化皮肤直接进程崩溃，本次跳过该旧版本固化皮肤保底进默认经典版，
     * 并记录其文件指纹（mtime/size/ino）；运行中一旦在 8080 重新固化保存新皮肤即自动解锁热加载（#14）。 */
    v23_theme_watch_t theme_watch;
    {
        int boot_sentinel = (access("/tmp/v23_theme_loading", F_OK) == 0);
        v23_file_sig_t boot_saved_sig = v23_stat_theme_sig(V23_SAVED_THEME_PATH);
        v23_theme_watch_init(&theme_watch, boot_sentinel, boot_saved_sig);
        if (boot_sentinel) {
            unlink("/tmp/v23_theme_loading");
            snprintf(cur_err, sizeof(cur_err), "检测到上次启动用户皮肤异常崩溃，已自动降级为内置默认经典版");
            v23_set_banner(gc, cur_err, 2, 8);
            fallback_active = 1;
            v23_diag("boot sentinel detected -> skipping persisted my_theme.js (exists=%d sz=%llu mt=%lld) until updated",
                     boot_saved_sig.exists, (unsigned long long)boot_saved_sig.size, (long long)boot_saved_sig.mtime);
        }
    }

    /* v23.8/v24.3.3 帧率网格对齐：默认 30fps (33,333us)；建 v23_fps20 降为 20fps (50,000us) 供 #14 撞帧对照；
     * 建 v23_rate60 时同步切换至 60fps (16,667us)。 */
    int target_fps = (access("/mnt/app/eso/bin/apps/cluster/v23_rate60", F_OK) == 0 ||
                      access("/tmp/v23_rate60", F_OK) == 0) ? 60
                   : ((access("/mnt/app/eso/bin/apps/cluster/v23_fps20", F_OK) == 0 ||
                       access("/tmp/v23_fps20", F_OK) == 0) ? 20 : 30);
    uint64_t frame_us = (target_fps > 35) ? 16667ULL : ((target_fps < 25) ? 50000ULL : 33333ULL);
    uint32_t flip_min_swaps = (target_fps > 35) ? 2u : 1u;
    uint64_t flip_min_us = (target_fps > 35) ? 30000ULL : 28000ULL;

    v23_write_status_json(fb_sb, gc, cur_source, fallback_active, cur_err, target_fps, with_carplay_map ? 20 : 0);

    uint64_t t_start = v23_now_us(), t_prev = t_start;
    uint64_t last_hot_ms = 0, last_dash_ms = 0, last_fps_us = t_start, last_stat_ms = 0;
    int fps_frames = 0, fps_map_frames = 0, meas_fps = target_fps, meas_map_fps = with_carplay_map ? 20 : 0;
    uint32_t swaps_since_flip = 0;
    uint64_t last_flip_us = 0;
    uint64_t next_frame_us = t_start + frame_us;

    while (!g_v23_stop) {
        if (access("/tmp/vwcn_user_native", F_OK) == 0) {
            usleep(200000);
            t_prev = v23_now_us();
            continue;
        }
        uint64_t t_now = v23_now_us();
        float dt = (float)(t_now - t_prev) * 1e-6f;
        if (dt < 0.001f) dt = 0.001f;
        if (dt > 0.1f) dt = 0.1f;
        t_prev = t_now;
        uint64_t now_ms = t_now / 1000ULL;

        /* 1. 首帧先以内置默认经典版完成 eglSwapBuffers 并写出 cl_render_ready 向 clusterd 报平安，
         *    随后立即（第 2 帧，last_hot_ms==0）及每 250ms 轮询加载热试跑 / 固化皮肤与皮肤切换索引（#14）。 */
        if (ready_written && (last_hot_ms == 0 || now_ms - last_hot_ms >= 250ULL)) {
            last_hot_ms = now_ms;
            struct stat st_sel;
            v23_file_sig_t live_sig  = v23_stat_live_sig(V23_LIVE_THEME_PATH);
            v23_file_sig_t saved_sig = v23_stat_theme_sig(V23_SAVED_THEME_PATH);
            int prev_had_live  = theme_watch.had_live;
            int prev_had_saved = theme_watch.had_saved;
            int cleared_boot_skip = 0;
            v23_watch_action_t act = v23_theme_watch_poll(&theme_watch, ready_written, live_sig, saved_sig, &cleared_boot_skip);
            if (cleared_boot_skip) {
                v23_diag("saved my_theme.js updated after boot skip (sz=%llu mt=%lld) -> unlocked persisted load",
                         (unsigned long long)saved_sig.size, (long long)saved_sig.mtime);
            }

            int need_reload = (act != V23_WATCH_NONE);
            const char *load_path = NULL;
            const char *load_src = "builtin";
            if (act == V23_WATCH_LOAD_LIVE) {
                load_path = V23_LIVE_THEME_PATH;
                load_src = "live_ram";
            } else if (act == V23_WATCH_LOAD_SAVED) {
                load_path = V23_SAVED_THEME_PATH;
                load_src = "saved_user";
            }

            if (need_reload) {
                int skipped_same_hash = 0;
                if (load_path) {
                    size_t flen = 0;
                    char *fcode = v23_read_theme_file(load_path, &flen);
                    uint64_t fhash = 0;
                    if (fcode && v23_theme_content_unchanged(using_user, fallback_active,
                                                             loaded_user_len, loaded_user_hash,
                                                             fcode, flen, &fhash)) {
                        /* 内容哈希与运行中皮肤完全一致（如热试跑→固化保存、重复点击保存）：
                         * 仅更新来源与状态 JSON、清哨兵，跳过销毁重建沙箱与全量纹理重传（0 闪屏）。 */
                        snprintf(cur_source, sizeof(cur_source), "%s", load_src);
                        if (boot_sentinel_active) { unlink("/tmp/v23_theme_loading"); boot_sentinel_active = 0; }
                        v23_diag("theme reload skipped (unchanged hash=%016llx sz=%llu src=%s)",
                                 (unsigned long long)fhash, (unsigned long long)flen, load_src);
                        v23_write_status_json(user_sb, gc, cur_source, fallback_active, cur_err, meas_fps, meas_map_fps);
                        free(fcode);
                        skipped_same_hash = 1;
                    } else {
                        if (using_user) { v23_sandbox_destroy(user_sb); using_user = 0; }
                        loaded_user_len = 0; loaded_user_hash = 0;
                        fallback_active = 0; slow_frames = 0; timeout_streak = 0; cur_err[0] = '\0';
                        snprintf(cur_source, sizeof(cur_source), "%s", load_src);
                        /* 写冷启动哨兵（10 帧稳定或受控降级/优雅退出时立即清除） */
                        int sfd = open("/tmp/v23_theme_loading", O_WRONLY | O_CREAT | O_TRUNC, 0666);
                        if (sfd >= 0) close(sfd);
                        boot_sentinel_active = 1; clean_boot_frames = 0;

                        if (!fcode) {
                            fallback_active = 1;
                            if (boot_sentinel_active) { unlink("/tmp/v23_theme_loading"); boot_sentinel_active = 0; }
                            snprintf(cur_err, sizeof(cur_err), "读取皮肤失败或超过 128KB 上限");
                            v23_set_banner(gc, "皮肤读取失败或超 128KB，已自动回退内置默认经典版", 2, 7);
                            v23_diag("theme load failed: read error (%s)", load_path);
                        } else if (v23_sandbox_init(user_sb, &ops) != 0 ||
                                   v23_sandbox_load_code(user_sb, load_path, fcode, flen) != 0) {
                            fallback_active = 1;
                            if (boot_sentinel_active) { unlink("/tmp/v23_theme_loading"); boot_sentinel_active = 0; }
                            snprintf(cur_err, sizeof(cur_err), "%s", user_sb->last_err[0] ? user_sb->last_err : "皮肤加载失败");
                            double load_cpu_ms = (double)user_sb->guard.last_cpu_us / 1000.0;
                            double load_wall_ms = (double)user_sb->guard.last_wall_us / 1000.0;
                            v23_sandbox_destroy(user_sb);
                            char bm[320];
                            snprintf(bm, sizeof(bm), "AI 皮肤加载报错（%.180s）· 已自动回退内置默认皮肤", cur_err);
                            v23_set_banner(gc, bm, 2, 8);
                            v23_diag("theme load error (cpu=%.1fms wall=%.1fms): %s",
                                     load_cpu_ms, load_wall_ms, cur_err);
                        } else {
                            const v23_file_sig_t *lsig = (act == V23_WATCH_LOAD_LIVE) ? &live_sig : &saved_sig;
                            using_user = 1;
                            loaded_user_len = flen;
                            loaded_user_hash = fhash;
                            v23_compile_user_shader(gc, &user_sb->metas[0]);
                            char bm[200];
                            snprintf(bm, sizeof(bm), "已热加载 60fps 皮肤：%s（共 %d 套）", user_sb->metas[0].name, user_sb->entry_count);
                            v23_set_banner(gc, bm, 0, 3);
                            v23_diag("theme loaded ok: %s (%d entries, cpu=%.1fms wall=%.1fms, src=%s mt=%lld sz=%llu ino=%llu)",
                                     user_sb->metas[0].name, user_sb->entry_count,
                                     (double)user_sb->guard.last_cpu_us / 1000.0,
                                     (double)user_sb->guard.last_wall_us / 1000.0, load_src,
                                     (long long)lsig->mtime, (unsigned long long)flen, (unsigned long long)lsig->ino);
                        }
                        if (fcode) free(fcode);
                    }
                } else {
                    if (using_user) { v23_sandbox_destroy(user_sb); using_user = 0; }
                    loaded_user_len = 0; loaded_user_hash = 0;
                    fallback_active = 0; slow_frames = 0; timeout_streak = 0; cur_err[0] = '\0';
                    snprintf(cur_source, sizeof(cur_source), "%s", load_src);
                    if (boot_sentinel_active) { unlink("/tmp/v23_theme_loading"); boot_sentinel_active = 0; }
                    v23_compile_user_shader(gc, NULL);
                    v23_set_banner(gc, "已切回内置默认 60fps 经典版", 0, 3);
                    v23_diag("theme switched to builtin (had_live=%d had_saved=%d saved_exists=%d)",
                             prev_had_live, prev_had_saved, saved_sig.exists);
                }
                if (!skipped_same_hash) {
                    gc->map_roi_valid = 0;
                    gc->map_full_upload_rem = V23_MAP_FB_BUFS;
                    if (with_carplay_map && !gc->map_zero_copy && gc->map_ever_flipped) {
                        v23_upload_map_slot(gc, gc->map_active_slot, 1);
                    }
                    v23_write_status_json(using_user ? user_sb : fb_sb, gc, cur_source, fallback_active, cur_err, meas_fps, meas_map_fps);
                }
            }

            /* 检查多皮肤切换索引 /tmp/v23_theme_select（支持整数 0..7 / -1 及 "next #seq" / "prev #seq"，
             * 同时比对 mtime 与内容，彻底消除 QNX 1 秒 mtime 粒度导致的连续切换漏检） */
            if (using_user && stat("/tmp/v23_theme_select", &st_sel) == 0) {
                FILE *sf = fopen("/tmp/v23_theme_select", "r");
                if (sf) {
                    char sb_txt[64];
                    sb_txt[0] = '\0';
                    if (fgets(sb_txt, sizeof(sb_txt), sf) &&
                        (st_sel.st_mtime != last_sel_mt || strcmp(sb_txt, last_sel_txt) != 0)) {
                        last_sel_mt = st_sel.st_mtime;
                        snprintf(last_sel_txt, sizeof(last_sel_txt), "%s", sb_txt);
                        int want = 0;
                        if (strncmp(sb_txt, "next", 4) == 0) {
                            if (fallback_active) {
                                want = 0;
                            } else if (user_sb->entry_count > 1) {
                                want = (user_sb->active_idx + 1) % user_sb->entry_count;
                            } else {
                                want = -1; /* 单皮肤包时在自定义皮肤 ↔ 内置默认经典间往返 */
                            }
                        } else if (strncmp(sb_txt, "prev", 4) == 0) {
                            if (fallback_active) {
                                want = user_sb->entry_count - 1;
                            } else if (user_sb->entry_count > 1) {
                                want = (user_sb->active_idx + user_sb->entry_count - 1) % user_sb->entry_count;
                            } else {
                                want = -1;
                            }
                        } else {
                            want = atoi(sb_txt);
                        }
                        if (want < 0) {
                            /* -1 表示暂时切回默认经典 */
                            fallback_active = 1;
                            if (boot_sentinel_active) { unlink("/tmp/v23_theme_loading"); boot_sentinel_active = 0; }
                            v23_compile_user_shader(gc, NULL);
                            v23_set_banner(gc, "已切回内置默认经典版", 0, 3);
                        } else if (want < user_sb->entry_count) {
                            fallback_active = 0; slow_frames = 0; timeout_streak = 0; cur_err[0] = '\0';
                            user_sb->active_idx = want;
                            v23_compile_user_shader(gc, &user_sb->metas[want]);
                            char bm[200];
                            snprintf(bm, sizeof(bm), "已切换风格：%s", user_sb->metas[want].name);
                            v23_set_banner(gc, bm, 0, 3);
                        }
                        gc->map_roi_valid = 0;
                        gc->map_full_upload_rem = V23_MAP_FB_BUFS;
                        if (with_carplay_map && !gc->map_zero_copy && gc->map_ever_flipped) {
                            v23_upload_map_slot(gc, gc->map_active_slot, 1);
                        }
                        v23_write_status_json(user_sb, gc, cur_source, fallback_active, cur_err, meas_fps, meas_map_fps);
                    }
                    fclose(sf);
                }
            }
        }

        /* 2. CarPlay 地图帧晋升：
         *    - 默认非零拷贝：3 槽 cached cpu_buf 置换 (cpu_ready <-> cpu_front) + 3 槽私有纹理全图直传 + 安全背压；
         *    - 实验零拷贝：5 槽两级退役轮转 (retired2 <- retired1 <- front <- ready <- old_ret2)。 */
        int cur_night = 1;
        if (with_carplay_map && g_v23_map.initialized) {
            int allow_upload = 0;
            if (!gc->map_ever_flipped || (!gc->map_zero_copy && gc->map_full_upload_rem > 0)) {
                allow_upload = 1;
            } else if (gc->map_zero_copy) {
                allow_upload = (swaps_since_flip >= flip_min_swaps && (t_now - last_flip_us) >= flip_min_us);
            } else if ((t_now - last_flip_us) >= 14000ULL) {
                /* 3 槽 cached cpu_buf + 3 槽私有纹理池已彻底无追尾风险，且单次上传 ~3ms：
                 * 将非零拷贝上传间隔门槛从 28ms 降至 14ms，消除 30fps VSync ±6ms 抖动引发的
                 * 跳过上传 + 丢帧双重拍频（根治 20fps 高德流被拍成 16fps 顿挫感） */
                if (gc->map_skip_budget > 0) {
                    gc->map_skip_budget--;
                    allow_upload = 0;
                } else {
                    allow_upload = 1;
                }
            }

            pthread_mutex_lock(&g_v23_map.mx);
            cur_night = g_v23_map.auto_night;
            gc->map_copy_ms = g_v23_map.copy_ms_ema;
            if (g_v23_map.has_fresh && allow_upload) {
                uint32_t seq = g_v23_map.seq;
                if (gc->map_zero_copy) {
                    int old_ret2           = g_v23_map.retired2_idx;
                    g_v23_map.retired2_idx = g_v23_map.retired1_idx;
                    g_v23_map.retired1_idx = g_v23_map.front_idx;
                    g_v23_map.front_idx    = g_v23_map.ready_idx;
                    g_v23_map.ready_idx    = old_ret2;
                    gc->map_active_slot    = g_v23_map.front_idx;
                } else {
                    int old_front          = g_v23_map.cpu_front;
                    g_v23_map.cpu_front    = g_v23_map.cpu_ready;
                    g_v23_map.cpu_ready    = old_front;
                    gc->map_active_slot    = g_v23_map.cpu_front;
                }
                g_v23_map.has_fresh    = 0;
                gc->map_last_seq       = seq;
                gc->map_ever_flipped   = 1;
                swaps_since_flip       = 0;
                last_flip_us           = t_now;
                fps_map_frames++;
                pthread_mutex_unlock(&g_v23_map.mx);

                int sl = gc->map_active_slot;
                if (gc->map_zero_copy) {
                    /* 通知 Tegra GLES2 驱动外部 EGLImage 已被 VIC 2D 引擎更新，强制失效 GPU L2 纹理缓存 */
                    if (gc->map_tex[sl] && gc->map_egl_img[sl] && v23gl.GlEGLImageTargetTex2D) {
                        gl_ActiveTexture(GL_TEXTURE0);
                        gl_BindTexture(GL_TEXTURE_2D, gc->map_tex[sl]);
                        gc->cur_tex0 = gc->map_tex[sl];
                        v23gl.GlEGLImageTargetTex2D(GL_TEXTURE_2D, gc->map_egl_img[sl]);
                    }
                } else {
                    v23_upload_map_slot(gc, sl, 0);
                    gc->map_skip_budget = (gc->map_up_ms_ema > 22.0f) ? 1 : 0;
                }
            } else {
                pthread_mutex_unlock(&g_v23_map.mx);
            }
        }

        /* 3. 每 33ms 轮询 dash.c / navbox.c：dash_tex 仅置脏标记并在皮肤真实调用 drawDashBox 时惰性上传（#32） */
        if (now_ms - last_dash_ms >= 33ULL) {
            last_dash_ms = now_ms;
            if (dash_poll(now_ms) && g_dash_have) {
                for (int b = 0; b < 2; b++) {
                    if (gc->dash_en[b]) gc->dash_dirty[b] = 1;
                }
            }
            if (nav_poll() && g_nav_active && g_nav_dirty) {
                gl_ActiveTexture(GL_TEXTURE0);
                gl_BindTexture(GL_TEXTURE_2D, gc->nav_tex);
                gc->cur_tex0 = gc->nav_tex;
                if (v23gl.PixelStorei) v23gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
                if (g_nav_w != gc->nav_w || g_nav_h != gc->nav_h) {
                    gc->nav_w = g_nav_w; gc->nav_h = g_nav_h;
                    gl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, gc->nav_w, gc->nav_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, g_nav_px);
                } else {
                    gl_TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, gc->nav_w, gc->nav_h, GL_RGBA, GL_UNSIGNED_BYTE, g_nav_px);
                }
            }
        }

        /* 4. 更新 60fps 平滑总线与实时音乐媒体状态 */
        v23_update_telemetry(&gc->cur_bus, dt, with_carplay_map, cur_night, meas_fps, meas_map_fps,
                             (double)(t_now - t_start) * 1e-6);
        gc->media.allow_cover_decode = (using_user && !fallback_active) ? 1 : 0;
        v23_media_poll_and_update(&gc->media, &gc->cur_bus, dt, t_now, &gc->cur_tex0);

        /* 5. 执行皮肤渲染（帧头图集安全水位重置 + 80ms 硬中断 + 脏 backbuffer 清零 + 故障自动回退默认版保底） */
        v23_atlas_maybe_reset_frame_start(gc);
        gl_Viewport(0, 0, ww, wh);
        if (v23gl.Enable) v23gl.Enable(GL_BLEND);
        if (v23gl.BlendFunc) v23gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        int skip_swap = 0;
        gc->frame_roi_valid = 0;
        gc->did_clear = 0;
        if (gc->always_clear) {
            /* #14 整屏白闪排查：每帧帧头显式执行 glClear，关闭延迟跳过优化 */
            gl_ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            gl_Clear(GL_COLOR_BUFFER_BIT);
            gc->pending_clear = 0;
            gc->force_clear_next = 0;
            gc->did_clear = 1;
        }
        if (using_user && !fallback_active) {
            uint64_t js_us = 0;
            int rrc = v23_sandbox_render_frame(user_sb, &gc->cur_bus, &js_us, NULL);
            if (rrc != 0) {
                if (user_sb->guard.timed_out && ++timeout_streak < 3) {
                    /* 偶发 1~2 帧超 80ms（如 QNX 调度/GC/字形首次光栅化毛刺）：
                     * 首帧已上屏后直接跳过本帧 eglSwapBuffers 保持上一帧用户皮肤不变，并设 force_clear_next=1 强制下帧清黑 */
                    if (ready_written) {
                        v23_diag("theme timeout spike (%d/3, cpu=%.1fms wall=%.1fms), holding previous frame",
                                 timeout_streak, (double)user_sb->guard.last_cpu_us / 1000.0,
                                 (double)user_sb->guard.last_wall_us / 1000.0);
                        gc->pending_clear = 0;
                        gc->force_clear_next = 1;
                        skip_swap = 1;
                    } else {
                        v23_diag("theme timeout spike (%d/3, cpu=%.1fms wall=%.1fms) before first frame, drawing fallback",
                                 timeout_streak, (double)user_sb->guard.last_cpu_us / 1000.0,
                                 (double)user_sb->guard.last_wall_us / 1000.0);
                        gl_ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                        gl_Clear(GL_COLOR_BUFFER_BIT);
                        gc->pending_clear = 0;
                        gc->force_clear_next = 0;
                        gc->did_clear = 1;
                        v23_sandbox_render_frame(fb_sb, &gc->cur_bus, NULL, NULL);
                    }
                } else {
                    fallback_active = 1;
                    if (boot_sentinel_active) { unlink("/tmp/v23_theme_loading"); boot_sentinel_active = 0; }
                    snprintf(cur_err, sizeof(cur_err), "%s", user_sb->last_err);
                    char bm[320];
                    snprintf(bm, sizeof(bm), "AI 皮肤运行异常（%.180s）· 已自动回退内置默认皮肤", cur_err);
                    v23_set_banner(gc, bm, 2, 8);
                    v23_write_status_json(user_sb, gc, cur_source, 1, cur_err, meas_fps, meas_map_fps);
                    v23_diag("theme runtime error: %s", cur_err);
                    /* 同帧先清掉用户脚本可能画了一半的脏 backbuffer，再用内置默认经典版补画，0 黑帧且无重叠残留 */
                    gl_ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                    gl_Clear(GL_COLOR_BUFFER_BIT);
                    gc->pending_clear = 0;
                    gc->force_clear_next = 0;
                    gc->did_clear = 1;
                    v23_sandbox_render_frame(fb_sb, &gc->cur_bus, NULL, NULL);
                }
            } else {
                timeout_streak = 0;
                if (js_us > 32000ULL) {
                    if (++slow_frames >= 60) {
                        fallback_active = 1;
                        if (boot_sentinel_active) { unlink("/tmp/v23_theme_loading"); boot_sentinel_active = 0; }
                        snprintf(cur_err, sizeof(cur_err), "连续 60 帧 JS 耗时超 32ms，掉帧看门狗已熔断回退默认皮肤");
                        v23_set_banner(gc, cur_err, 2, 8);
                        v23_write_status_json(user_sb, gc, cur_source, 1, cur_err, meas_fps, meas_map_fps);
                        v23_diag("theme watchdog fallback (>32ms x 60)");
                    }
                } else {
                    slow_frames = 0;
                }
                if (boot_sentinel_active && ++clean_boot_frames >= 10) {
                    unlink("/tmp/v23_theme_loading");
                    boot_sentinel_active = 0;
                }
            }
        } else {
            v23_sandbox_render_frame(fb_sb, &gc->cur_bus, NULL, NULL);
        }

        if (!skip_swap && with_carplay_map && !gc->map_zero_copy && gc->use_roi && gc->frame_roi_valid) {
            gc->map_roi_valid = 1;
            gc->map_roi_x0 = gc->frame_roi_x0; gc->map_roi_y0 = gc->frame_roi_y0;
            gc->map_roi_x1 = gc->frame_roi_x1; gc->map_roi_y1 = gc->frame_roi_y1;
            for (int b = 0; b < V23_MAP_FB_BUFS; b++) {
                if (gc->frame_roi_x0 < gc->fb_cov_x0[b] || gc->frame_roi_y0 < gc->fb_cov_y0[b] ||
                    gc->frame_roi_x1 > gc->fb_cov_x1[b] || gc->frame_roi_y1 > gc->fb_cov_y1[b]) {
                    if (gc->map_full_upload_rem < V23_MAP_FB_BUFS) gc->map_full_upload_rem = V23_MAP_FB_BUFS;
                    break;
                }
            }
        }

        /* 6. 叠画顶部安全提示横幅并按单调绝对网格（默认 33333us=30fps，建 v23_rate60 为 16667us=60fps）送显
         *    （4 缓冲下 libEGL 不阻塞 VSync，扣除 1000us QNX 1ms 时钟向上取整余量，慢帧自动重对齐不飙帧） */
        if (!skip_swap) {
            v23_flush_pending_clear(gc);
            v23_draw_banner(gc, t_now);
            int do_fin = (gc->gl_finish == 2);
            if (do_fin && v23gl.Finish) {
                uint64_t tf0 = v23_now_us();
                v23gl.Finish();
                gc->last_gl_finish_ms = (double)(v23_now_us() - tf0) * 1e-3;
            } else {
                gc->last_gl_finish_ms = 0.0;
            }
            eglSwapBuffers(edpy, esurf);
            if (swaps_since_flip < 1000000u) swaps_since_flip++;
        }
        {
            uint64_t t_after = v23_now_us();
            if (t_after + 1100ULL < next_frame_us) {
                usleep((useconds_t)(next_frame_us - t_after - 1000ULL));
            }
            next_frame_us += frame_us;
            t_after = v23_now_us();
            if (next_frame_us < t_after || next_frame_us > t_after + frame_us * 2ULL) {
                next_frame_us = t_after + frame_us;
            }
        }

        if (!ready_written) {
            ready_written = 1;
            int rfd = open("/tmp/cl_render_ready", O_WRONLY | O_CREAT | O_TRUNC, 0666);
            if (rfd >= 0) {
                char rb[24];
                int rl = snprintf(rb, sizeof(rb), "%d\n", (int)getpid());
                (void)write(rfd, rb, (size_t)rl);
                close(rfd);
            }
            /* 首帧就绪后关闭常规帧流水日志（仅保留 rdbg_err 异常配额），将稳态 /tmp RAMFS 写入降为 0，
             * 并在此刻启动后台低优先级线程异步加载 ZYHei 大字库（彻底解除冷盘 7.75~12s 阻塞 #19）。 */
            g_rdbg = 0;
            nav_fonts_start_cjk_async();
            v23_diag("[11] first eglSwapBuffers ok -> cl_render_ready written (%dx%d win_bufs=%d fb_bufs=%d map=%d zc=%d roi=%d gl_finish=%d always_clear=%d fps=%d)",
                     ww, wh, alloc_win_bufs, gc->map_zero_copy ? 0 : V23_MAP_FB_BUFS,
                     with_carplay_map, gc->map_zero_copy, gc->use_roi, gc->gl_finish, gc->always_clear, target_fps);
        }

        if (!skip_swap) fps_frames++;
        if (t_now - last_fps_us >= 1000000ULL) {
            double sec = (double)(t_now - last_fps_us) * 1e-6;
            meas_fps = (int)((double)fps_frames / sec + 0.5);
            meas_map_fps = (int)((double)fps_map_frames / sec + 0.5);
            fps_frames = 0; fps_map_frames = 0; last_fps_us = t_now;
        }
        if (now_ms - last_stat_ms >= 2000ULL) {
            last_stat_ms = now_ms;
            v23_write_status_json(using_user ? user_sb : fb_sb, gc,
                                  cur_source, fallback_active, cur_err, meas_fps, meas_map_fps);
        }
    }

    /* 退出循环第一时间删除冷启动哨兵，抢在 EGL/QuickJS 清理及 clusterd 300ms SIGKILL 之前完成 */
    if (boot_sentinel_active) {
        unlink("/tmp/v23_theme_loading");
        boot_sentinel_active = 0;
    }
    if (using_user) v23_sandbox_destroy(user_sb);
    v23_sandbox_destroy(fb_sb);
    for (int i = 0; i < V23_MAP_SLOTS; i++) {
        if (gc->map_egl_img[i] && v23gl.EglDestroyImageKHR) v23gl.EglDestroyImageKHR(edpy, gc->map_egl_img[i]);
    }
    if (v23gl.DeleteTextures) {
        int has_fb_tex = 0;
        for (int b = 0; b < V23_MAP_FB_BUFS; b++) {
            if (gc->map_tex_fb[b]) { has_fb_tex = 1; break; }
        }
        if (has_fb_tex) v23gl.DeleteTextures(V23_MAP_FB_BUFS, gc->map_tex_fb);
    }
    v23_media_destroy(&gc->media);
    free(gc->map_tight_buf);
    free(user_sb);
    free(fb_sb);
    free(gc);
    eglMakeCurrent(edpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(edpy, ectx);
    eglDestroySurface(edpy, esurf);
    eglTerminate(edpy);
    if (own_win) screen_destroy_window(own_win);
    if (own_ctx) screen_destroy_context(own_ctx);
    v23_diag("v23: 60fps JS engine exited cleanly");
    return 0;
}

static void *v23_render_thread_entry(void *arg) {
    int with_map = (int)(intptr_t)arg;
    int rc = v23_run_gl_loop(with_map);
    if (rc != 0 && !g_v23_stop) {
        v23_diag("v23: render thread failed rc=%d -> exiting to trigger Layer-2 fallback", rc);
        _exit(rc);
    }
    return NULL;
}

static int run_v23_idle_mode(int argc, char **argv) {
    (void)argc; (void)argv;
    return v23_run_gl_loop(0);
}

#endif /* USE_DASH */
