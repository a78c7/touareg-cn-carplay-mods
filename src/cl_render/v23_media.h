/*
 * SPDX-License-Identifier: CC-BY-NC-SA-4.0
 * Derived from fifthBro/mh2p-cluster; licensed under CC BY-NC-SA 4.0
 * (https://creativecommons.org/licenses/by-nc-sa/4.0/).
 *
 * v23_media.h — 途锐 MH2p v24/v25 苹果 CarPlay 原生毛玻璃音乐模式 C 渲染扩展
 *
 * 能力：
 *   1. 优先无锁读取 /touareg_dash_shm 媒体快照（回退 10Hz 轮询 /tmp/media.state，带 END=1 防半写哨兵），
 *      按单调时钟 30fps 平滑插值播放进度（ms），通过 bus.media.* 暴露给 QuickJS 皮肤。
 *   2. 切歌时使用单头文件 stb_image.h（纯整数 JPEG/PNG 内存解码，零新增系统符号依赖）解码
 *      /ramdisks/sys/si/carplay_cover_art_*.jpg，生成两张 GPU 纹理：
 *        - cover_tex (384x384 RGBA): 居中裁方高清专辑封面（供 SDF 圆角矩形绘制）
 *        - blur_tex / blur_prev_tex (128x64 RGBA): 3 遍可分离高斯近似大半径模糊 +
 *          苹果光学鲜艳度增强 + 自适应明暗均衡 + 0.65 秒切歌平滑叠化（Crossfade）
 *   3. 独立 2 槽动态 UTF-8 歌词纹理缓存（1024x96 GL_ALPHA，复用车机原厂 ZYHei + VWTextCarUI），
 *      彻底绕开共享 512 槽字形图集，杜绝歌词高频变动引起 V4.4 驾驶舱字形驱逐与卡顿，
 *      内置自动微缩字号、超长省略号截断与苹果原生柔和暗色投影。
 */
#ifndef V23_MEDIA_H
#define V23_MEDIA_H

#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define V23_MEDIA_STATE_PATH     "/tmp/media.state"
#define V23_MEDIA_STATE_BUF_SZ   4096u
#define V23_COVER_LOG_PATH       "/tmp/v23_cover.log"
#define V23_COVER_LOG_MAX_BYTES  16384u
#define V23_COVER_LOG_KEEP_BYTES 8192u

/* 封面单次解码失败延迟重试状态机（纯可移植 C，宿主机单测可定义 V23_MEDIA_RETRY_ONLY 直测）：
 * 首次失败后延迟 300ms 允许重试最多 2 次（合计最多 3 次尝试），超过后锁死当前指纹直到 path/seq/mtime/size 任一变化。 */
#define V23_COVER_MAX_RETRIES    2u
#define V23_COVER_RETRY_DELAY_MS 300ULL

typedef struct {
    char     tried_cover_path[256];
    int      tried_cover_seq;
    time_t   tried_cover_mt;
    off_t    tried_cover_sz;
    int      inflight;
    int      succeeded;
    uint32_t retry_fail_cnt;
    uint64_t retry_after_ms;
} v23_cover_retry_t;

static inline void v23_cover_retry_reset(v23_cover_retry_t *r) {
    if (!r) return;
    memset(r, 0, sizeof(*r));
}

static inline int v23_cover_retry_same_fp(const v23_cover_retry_t *r,
                                          const char *path, int seq, time_t mt, off_t sz) {
    if (!r || !path || !path[0] || !r->tried_cover_path[0]) return 0;
    return (r->tried_cover_seq == seq &&
            r->tried_cover_mt == mt &&
            r->tried_cover_sz == sz &&
            strcmp(r->tried_cover_path, path) == 0) ? 1 : 0;
}

static inline int v23_cover_retry_begin(v23_cover_retry_t *r,
                                        const char *path, int seq, time_t mt, off_t sz,
                                        uint64_t now_ms, uint32_t *out_retry_no) {
    if (!r || !path || !path[0]) return 0;
    if (v23_cover_retry_same_fp(r, path, seq, mt, sz)) {
        if (r->inflight || r->succeeded) return 0;
        if (r->retry_fail_cnt == 0u || r->retry_fail_cnt > V23_COVER_MAX_RETRIES) return 0;
        if (now_ms < r->retry_after_ms) return 0;
        r->inflight = 1;
        if (out_retry_no) *out_retry_no = r->retry_fail_cnt;
        return 1;
    }
    snprintf(r->tried_cover_path, sizeof(r->tried_cover_path), "%s", path);
    r->tried_cover_seq = seq;
    r->tried_cover_mt  = mt;
    r->tried_cover_sz  = sz;
    r->inflight        = 1;
    r->succeeded       = 0;
    r->retry_fail_cnt  = 0u;
    r->retry_after_ms  = 0ULL;
    if (out_retry_no) *out_retry_no = 0u;
    return 1;
}

static inline void v23_cover_retry_finish(v23_cover_retry_t *r,
                                          const char *path, int seq, time_t mt, off_t sz,
                                          int ok, uint64_t now_ms) {
    if (!r || !v23_cover_retry_same_fp(r, path, seq, mt, sz)) return;
    r->inflight = 0;
    if (ok) {
        r->succeeded      = 1;
        r->retry_fail_cnt = 0u;
        r->retry_after_ms = 0ULL;
    } else {
        r->retry_fail_cnt++;
        if (r->retry_fail_cnt <= V23_COVER_MAX_RETRIES) {
            r->retry_after_ms = now_ms + V23_COVER_RETRY_DELAY_MS;
        } else {
            r->retry_after_ms = 0ULL;
        }
    }
}

/* 安全定长字符串拷贝（零 snprintf 截断告警，保证 NUL 结尾） */
static inline void v23_media_copy_str(char *dst, size_t dsz, const char *src) {
    if (!dst || dsz == 0u) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t n = strlen(src);
    if (n >= dsz) n = dsz - 1u;
    if (n > 0u) memcpy(dst, src, n);
    dst[n] = '\0';
}

static inline int64_t v23_parse_i64(const char *s) {
    if (!s) return 0;
    while (*s == ' ' || *s == '\t') s++;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; }
    int64_t v = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return neg ? -v : v;
}

/* 封面路径脱敏哈希（32-bit FNV-1a）：与 media_state 脱敏摘要一致，日志绝不落盘原始路径或歌名明文 */
static inline uint32_t v23_media_path_hash(const char *path) {
    if (!path || !path[0]) return 0u;
    uint32_t h = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)path; *p; p++) {
        h ^= (uint32_t)(*p);
        h *= 16777619u;
    }
    return h;
}

/* 脱敏封面解码有界滚动日志写入（默认 /tmp/v23_cover.log，上限 16KB、满时保留尾部 8KB 并原地 O_TRUNC，
 * 严禁在 QNX /tmp RAMFS 调用 rename()，供 touareg_netd 诊断包采集） */
static inline void v23_media_log_cover_to(const char *log_path, size_t max_bytes, size_t keep_bytes,
                                          uint64_t ts_ms, int ok, int sw, int sh,
                                          off_t sz, size_t nr, time_t mt, uint64_t dt_us,
                                          int seq, uint32_t retry_no, const char *path) {
    if (!log_path || !log_path[0]) return;
    int path_set = (path && path[0]) ? 1 : 0;
    unsigned int path_len = path_set ? (unsigned int)strlen(path) : 0u;
    uint32_t path_hash = v23_media_path_hash(path);
    unsigned long dt_tenths = (unsigned long)((dt_us + 50ULL) / 100ULL);
    char line[320];
    int n = snprintf(line, sizeof(line),
                     "[%llu] v23_media: cover %s %dx%d size=%lld read=%lu mt=%lld dt=%lu.%lums seq=%d retry=%u path_set=%d path_len=%u path_hash=%08x\n",
                     (unsigned long long)ts_ms, ok ? "ok" : "fail", sw, sh,
                     (long long)sz, (unsigned long)nr, (long long)mt,
                     dt_tenths / 10UL, dt_tenths % 10UL, seq, (unsigned int)retry_no,
                     path_set, path_len, (unsigned int)path_hash);
    if (n <= 0) return;
    size_t llen = ((size_t)n >= sizeof(line)) ? (sizeof(line) - 1u) : (size_t)n;

    struct stat st;
    if (max_bytes > 0u && stat(log_path, &st) == 0 && st.st_size >= 0 &&
        (size_t)st.st_size + llen > max_bytes) {
        size_t want_keep = (keep_bytes < max_bytes) ? keep_bytes : (max_bytes / 2u);
        if (want_keep + llen > max_bytes) {
            want_keep = (max_bytes > llen) ? (max_bytes - llen) : 0u;
        }
        char *tail = (want_keep > 0u) ? (char *)malloc(want_keep) : NULL;
        const char *keep_ptr = NULL;
        size_t keep_len = 0u;
        if (tail) {
            int rfd = open(log_path, O_RDONLY);
            if (rfd >= 0) {
                off_t off = ((size_t)st.st_size > want_keep) ? (st.st_size - (off_t)want_keep) : 0;
                if (lseek(rfd, off, SEEK_SET) == off) {
                    ssize_t rn = read(rfd, tail, want_keep);
                    if (rn > 0) {
                        if (off > 0) {
                            const char *nl = (const char *)memchr(tail, '\n', (size_t)rn);
                            if (nl && (size_t)((nl + 1) - tail) < (size_t)rn) {
                                keep_ptr = nl + 1;
                                keep_len = (size_t)rn - (size_t)(keep_ptr - tail);
                            }
                        } else {
                            keep_ptr = tail;
                            keep_len = (size_t)rn;
                        }
                    }
                }
                close(rfd);
            }
        }
        int wfd = open(log_path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (wfd >= 0) {
            if (keep_ptr && keep_len > 0u) {
                if (write(wfd, keep_ptr, keep_len) < 0) {}
            }
            if (write(wfd, line, llen) < 0) {}
            close(wfd);
        }
        free(tail);
        return;
    }

    int wfd = open(log_path, O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (wfd >= 0) {
        if (write(wfd, line, llen) < 0) {}
        close(wfd);
    }
}

/* 后台异步解码结果有效性校验：
 * 1) 当前封面已清空（raw_cover 为空）或无有效请求（req_path 为空）时一律拒绝置回 cover_valid=1；
 * 2) 结果路径/seq 必须与当前 raw_cover/raw_cseq 一致，且与最新提交请求的 (path, seq, mtime, size) 一致，不一致则丢弃。 */
static inline int v23_cover_result_matches(const char *raw_cover, int raw_cseq,
                                           const char *req_path, int req_seq, time_t req_mt, off_t req_sz,
                                           const char *res_path, int res_seq, time_t res_mt, off_t res_sz) {
    if (!raw_cover || !raw_cover[0] || !req_path || !req_path[0] || !res_path || !res_path[0]) return 0;
    if (res_seq != raw_cseq || strcmp(res_path, raw_cover) != 0) return 0;
    if (res_seq != req_seq || res_mt != req_mt || res_sz != req_sz || strcmp(res_path, req_path) != 0) return 0;
    return 1;
}

typedef struct {
    int    active;
    int    playing;
    int    cseq;
    int    seq;
    double pos_ms;
    double dur_ms;
    char   source[16];
    char   app[64];
    char   title[256];
    char   artist[256];
    char   album[200];
    char   cover[256];
} v23_media_state_parsed_t;

/* 解析 media.state 文本缓冲（要求带独立 END=1 哨兵防半写撕裂）；供 SHM 与文件读端共用 */
static inline int v23_media_parse_state_buf(char *buf, v23_media_state_parsed_t *out) {
    if (!buf || !out) return 0;
    v23_media_state_parsed_t st;
    memset(&st, 0, sizeof(st));
    int seen_end = 0;
    char *p = buf;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        size_t ln = strlen(p);
        if (ln > 0u && p[ln - 1u] == '\r') p[--ln] = '\0';
        char *eq = strchr(p, '=');
        if (eq) {
            *eq = '\0';
            const char *k = p;
            const char *v = eq + 1;
            if (strcmp(k, "active") == 0) st.active = atoi(v);
            else if (strcmp(k, "playing") == 0) st.playing = atoi(v);
            else if (strcmp(k, "source") == 0) v23_media_copy_str(st.source, sizeof(st.source), v);
            else if (strcmp(k, "app") == 0) v23_media_copy_str(st.app, sizeof(st.app), v);
            else if (strcmp(k, "title") == 0) v23_media_copy_str(st.title, sizeof(st.title), v);
            else if (strcmp(k, "artist") == 0) v23_media_copy_str(st.artist, sizeof(st.artist), v);
            else if (strcmp(k, "album") == 0) v23_media_copy_str(st.album, sizeof(st.album), v);
            else if (strcmp(k, "pos") == 0) st.pos_ms = (double)v23_parse_i64(v);
            else if (strcmp(k, "dur") == 0) st.dur_ms = (double)v23_parse_i64(v);
            else if (strcmp(k, "cover") == 0) v23_media_copy_str(st.cover, sizeof(st.cover), v);
            else if (strcmp(k, "cseq") == 0) st.cseq = atoi(v);
            else if (strcmp(k, "seq") == 0) st.seq = atoi(v);
            else if (strcmp(k, "END") == 0 && strcmp(v, "1") == 0) seen_end = 1;
        }
        if (!nl) break;
        p = nl + 1;
    }
    if (!seen_end) return 0;
    *out = st;
    return 1;
}

/* 读取并解析 /tmp/media.state（4096B 栈缓冲防全中文超长元数据截断末尾 END=1；半写/截断无独立 END=1 行时返回 0 保持旧态） */
static inline int v23_media_read_state_file(const char *path, v23_media_state_parsed_t *out) {
    if (!path || !path[0] || !out) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char buf[V23_MEDIA_STATE_BUF_SZ];
    size_t n = fread(buf, 1, sizeof(buf) - 1u, f);
    fclose(f);
    buf[n] = '\0';
    if (n <= 8u) return 0;
    return v23_media_parse_state_buf(buf, out);
}

#ifndef V23_MEDIA_RETRY_ONLY

#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_GIF
#define STBI_NO_STDIO
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STB_IMAGE_STATIC
#define STBI_ASSERT(x) ((void)0)
#define STB_IMAGE_IMPLEMENTATION
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#ifdef __clang__
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#endif
#endif
#include "stb_image.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#define V23_COVER_SZ         384
#define V23_BLUR_W           128
#define V23_BLUR_H           64
#define V23_MTEXT_SLOTS      2
#define V23_MTEX_W           1024
#define V23_MTEX_H           96

typedef struct {
    GLuint   tex;
    uint8_t *buf;         /* V23_MTEX_W * V23_MTEX_H */
    char     last_str[256];
    int      last_px;
    int      last_bold;
    int      last_maxw;
    int      last_cjk_ready;
    int      draw_w;
    int      draw_h;
    int      valid;
} v23_mtext_slot_t;

typedef struct {
    int      inited;
    GLuint   prog_blur;
    GLint    blur_pos, blur_uv, loc_blur_tex, blur_alpha, blur_darken, blur_vig;

    GLuint   cover_tex;
    GLuint   blur_tex;
    GLuint   blur_prev_tex;
    int      cover_valid;
    int      blur_valid;
    int      blur_has_prev;
    float    blur_fade;

    /* 封面脏检查与失败延迟重试状态（同指纹首次失败后延迟 300ms 最多重试 2 次，超过锁死防 10Hz 死循环） */
    char              loaded_cover_path[256];
    int               loaded_cover_seq;
    time_t            loaded_cover_mt;
    off_t             loaded_cover_sz;
    v23_cover_retry_t retry;
    int               last_cover_sw;
    int               last_cover_sh;
    int               allow_cover_decode; /* 仅在用户皮肤激活或调用封面原语时启用异步解码，默认经典皮肤 0 开销 */

    /* 异步封面解码与毛玻璃工作线程（彻底移出 GL 渲染主线程，杜绝切歌 80~300ms 冻结） */
    pthread_t       worker_tid;
    pthread_mutex_t wmx;
    pthread_cond_t  wcv;
    int             worker_started;
    int             worker_stop;
    int             req_pending;
    char            req_path[256];
    int             req_seq;
    time_t          req_mt;
    off_t           req_sz;
    uint32_t        req_retry;
    int             res_ready;
    int             res_ok;
    char            res_path[256];
    int             res_seq;
    time_t          res_mt;
    off_t           res_sz;
    int             res_sw;
    int             res_sh;
    uint64_t        res_done_ms;
    uint8_t        *stage_cov;
    uint8_t        *stage_blur;
    uint64_t        last_decode_us;
    uint32_t        decode_cnt;
    uint32_t        decode_fail_cnt;

    /* /tmp/media.state 状态缓存与进度平滑插值 */
    uint64_t last_poll_ms;
    int      raw_active;
    int      raw_playing;
    int      raw_cseq;
    int      raw_seq;
    int      has_pos_stamp;
    double   raw_pos_ms;
    double   raw_dur_ms;
    uint64_t pos_stamp_us;
    char     raw_source[16];
    char     raw_app[64];
    char     raw_title[256];
    char     raw_artist[256];
    char     raw_album[200];
    char     raw_cover[256];

    /* 独立 2 槽歌词纹理（slot 0 = 主行歌词/歌名, slot 1 = 副行歌名·歌手） */
    v23_mtext_slot_t tslot[V23_MTEXT_SLOTS];
} v23_media_ctx_t;

/* 苹果原生毛玻璃全屏背景着色器：硬件双线性采样模糊封面 + 左侧歌词区柔暗护目蒙版 + 轻微边缘暗角 */
static const char *v23_fs_mblur =
    "precision mediump float;\n"
    "varying vec2 v_uv;\n"
    "uniform sampler2D u_tex;\n"
    "uniform float u_alpha;\n"
    "uniform float u_darken;\n"
    "uniform float u_vig;\n"
    "void main() {\n"
    "  vec3 rgb = texture2D(u_tex, v_uv).rgb;\n"
    "  float left_bias = (1.0 - smoothstep(0.18, 0.78, v_uv.x)) * 0.10;\n"
    "  float scrim = clamp(u_darken + left_bias, 0.0, 0.85);\n"
    "  rgb *= (1.0 - scrim);\n"
    "  if (u_vig > 0.001) {\n"
    "    vec2 d = (v_uv - vec2(0.54, 0.50)) * vec2(1.45, 1.35);\n"
    "    float vf = clamp((dot(d, d) - 0.25) * 0.75, 0.0, 1.0) * u_vig;\n"
    "    rgb = mix(rgb, vec3(0.03, 0.035, 0.05), vf);\n"
    "  }\n"
    "  gl_FragColor = vec4(rgb, u_alpha);\n"
    "}\n";

static void *v23_media_worker_entry(void *arg);

static void v23_media_init(v23_media_ctx_t *mc) {
    /* 惰性初始化保留此前轻量轮询已缓存的 raw_* 元数据，避免首次 drawCover 丢失当前歌曲路径 */
    v23_media_ctx_t saved = *mc;
    memset(mc, 0, sizeof(*mc));
    mc->last_poll_ms  = saved.last_poll_ms;
    mc->raw_active    = saved.raw_active;
    mc->raw_playing   = saved.raw_playing;
    mc->raw_cseq      = saved.raw_cseq;
    mc->raw_seq       = saved.raw_seq;
    mc->has_pos_stamp = saved.has_pos_stamp;
    mc->raw_pos_ms    = saved.raw_pos_ms;
    mc->raw_dur_ms    = saved.raw_dur_ms;
    mc->pos_stamp_us  = saved.pos_stamp_us;
    v23_media_copy_str(mc->raw_source, sizeof(mc->raw_source), saved.raw_source);
    v23_media_copy_str(mc->raw_app,    sizeof(mc->raw_app),    saved.raw_app);
    v23_media_copy_str(mc->raw_title,  sizeof(mc->raw_title),  saved.raw_title);
    v23_media_copy_str(mc->raw_artist, sizeof(mc->raw_artist), saved.raw_artist);
    v23_media_copy_str(mc->raw_album,  sizeof(mc->raw_album),  saved.raw_album);
    v23_media_copy_str(mc->raw_cover,  sizeof(mc->raw_cover),  saved.raw_cover);

    pthread_mutex_init(&mc->wmx, NULL);
    pthread_cond_init(&mc->wcv, NULL);
    mc->stage_cov  = (uint8_t *)malloc((size_t)V23_COVER_SZ * (size_t)V23_COVER_SZ * 4u);
    mc->stage_blur = (uint8_t *)malloc((size_t)V23_BLUR_W * (size_t)V23_BLUR_H * 4u);
    char err[256];
    mc->prog_blur = v23_compile_prog(v23_vs_quad, v23_fs_mblur, err, sizeof(err));
    if (mc->prog_blur) {
        mc->blur_pos     = gl_GetAttribLocation(mc->prog_blur, "a_pos");
        mc->blur_uv      = gl_GetAttribLocation(mc->prog_blur, "a_uv");
        mc->loc_blur_tex = gl_GetUniformLocation(mc->prog_blur, "u_tex");
        mc->blur_alpha  = gl_GetUniformLocation(mc->prog_blur, "u_alpha");
        mc->blur_darken = gl_GetUniformLocation(mc->prog_blur, "u_darken");
        mc->blur_vig    = gl_GetUniformLocation(mc->prog_blur, "u_vig");
    }

    /* 严禁 glTexImage2D(NULL)：全零 CPU 缓冲安全初始化 3 张封面/毛玻璃纹理 */
    uint8_t *zcover = (uint8_t *)calloc((size_t)V23_COVER_SZ * (size_t)V23_COVER_SZ, 4);
    if (zcover) {
        gl_GenTextures(1, &mc->cover_tex);
        gl_BindTexture(GL_TEXTURE_2D, mc->cover_tex);
        gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (v23gl.PixelStorei) v23gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
        gl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, V23_COVER_SZ, V23_COVER_SZ, 0, GL_RGBA, GL_UNSIGNED_BYTE, zcover);
        free(zcover);
    }

    uint8_t *zblur = (uint8_t *)calloc((size_t)V23_BLUR_W * (size_t)V23_BLUR_H, 4);
    if (zblur) {
        GLuint bts[2] = { 0, 0 };
        gl_GenTextures(2, bts);
        mc->blur_tex = bts[0];
        mc->blur_prev_tex = bts[1];
        for (int i = 0; i < 2; i++) {
            gl_BindTexture(GL_TEXTURE_2D, bts[i]);
            gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            if (v23gl.PixelStorei) v23gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
            gl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, V23_BLUR_W, V23_BLUR_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, zblur);
        }
        free(zblur);
    }

    for (int i = 0; i < V23_MTEXT_SLOTS; i++) {
        v23_mtext_slot_t *ts = &mc->tslot[i];
        ts->buf = (uint8_t *)calloc((size_t)V23_MTEX_W * (size_t)V23_MTEX_H, 1);
        if (ts->buf) {
            gl_GenTextures(1, &ts->tex);
            gl_BindTexture(GL_TEXTURE_2D, ts->tex);
            gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            if (v23gl.PixelStorei) v23gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
            gl_TexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, V23_MTEX_W, V23_MTEX_H, 0, GL_ALPHA, GL_UNSIGNED_BYTE, ts->buf);
        }
    }

    mc->blur_fade = 1.0f;
    if (mc->stage_cov && mc->stage_blur) {
        pthread_attr_t pattr;
        pthread_attr_init(&pattr);
        pthread_attr_setstacksize(&pattr, 1024u * 1024u);
        if (pthread_create(&mc->worker_tid, &pattr, v23_media_worker_entry, mc) == 0) {
            mc->worker_started = 1;
        }
        pthread_attr_destroy(&pattr);
    }
    mc->inited = 1;
}

static void v23_media_destroy(v23_media_ctx_t *mc) {
    if (!mc || !mc->inited) return;
    if (mc->worker_started) {
        pthread_mutex_lock(&mc->wmx);
        mc->worker_stop = 1;
        pthread_cond_signal(&mc->wcv);
        pthread_mutex_unlock(&mc->wmx);
        pthread_join(mc->worker_tid, NULL);
        mc->worker_started = 0;
    }
    pthread_cond_destroy(&mc->wcv);
    pthread_mutex_destroy(&mc->wmx);
    free(mc->stage_cov);  mc->stage_cov  = NULL;
    free(mc->stage_blur); mc->stage_blur = NULL;
    if (mc->prog_blur && v23gl.DeleteProgram) v23gl.DeleteProgram(mc->prog_blur);
    mc->prog_blur = 0;
    if (v23gl.DeleteTextures) {
        if (mc->cover_tex) v23gl.DeleteTextures(1, &mc->cover_tex);
        if (mc->blur_tex) v23gl.DeleteTextures(1, &mc->blur_tex);
        if (mc->blur_prev_tex) v23gl.DeleteTextures(1, &mc->blur_prev_tex);
    }
    mc->cover_tex = mc->blur_tex = mc->blur_prev_tex = 0;
    mc->cover_valid = mc->blur_valid = mc->blur_has_prev = 0;
    mc->allow_cover_decode = 0;
    mc->loaded_cover_path[0] = '\0';
    v23_cover_retry_reset(&mc->retry);
    for (int i = 0; i < V23_MTEXT_SLOTS; i++) {
        if (mc->tslot[i].tex && v23gl.DeleteTextures) v23gl.DeleteTextures(1, &mc->tslot[i].tex);
        mc->tslot[i].tex = 0;
        mc->tslot[i].valid = 0;
        free(mc->tslot[i].buf);
        mc->tslot[i].buf = NULL;
    }
    mc->inited = 0;
}

/* 区域盒式降采样 / 低清封面双线性放大（RGBA -> RGBA，抗锯齿且零额外数学库符号依赖，Issue #32） */
static void v23_media_box_resize(const uint8_t *src, int sw, int sh,
                                 int sx0, int sy0, int scw, int sch,
                                 uint8_t *dst, int dw, int dh) {
    v23_resize_rgba_box_or_bilinear(src, sw, sh, sx0, sy0, scw, sch, dst, dw, dh);
}

/* 3 遍可分离水平+垂直盒式模糊（等价于大半径高斯模糊，零色带） */
static void v23_media_blur_pass(const float *in, float *tmp, float *out, int w, int h, int rx, int ry) {
    float inv_x = 1.0f / (float)(rx * 2 + 1);
    for (int y = 0; y < h; y++) {
        const float *row = in + (size_t)y * (size_t)w * 3u;
        float *trow = tmp + (size_t)y * (size_t)w * 3u;
        float sr = 0.0f, sg = 0.0f, sb = 0.0f;
        for (int k = -rx; k <= rx; k++) {
            int cx = k < 0 ? 0 : (k >= w ? w - 1 : k);
            sr += row[cx * 3 + 0];
            sg += row[cx * 3 + 1];
            sb += row[cx * 3 + 2];
        }
        for (int x = 0; x < w; x++) {
            trow[x * 3 + 0] = sr * inv_x;
            trow[x * 3 + 1] = sg * inv_x;
            trow[x * 3 + 2] = sb * inv_x;
            int xl = x - rx;     if (xl < 0) xl = 0;
            int xr = x + rx + 1; if (xr >= w) xr = w - 1;
            sr += row[xr * 3 + 0] - row[xl * 3 + 0];
            sg += row[xr * 3 + 1] - row[xl * 3 + 1];
            sb += row[xr * 3 + 2] - row[xl * 3 + 2];
        }
    }
    float inv_y = 1.0f / (float)(ry * 2 + 1);
    for (int x = 0; x < w; x++) {
        float sr = 0.0f, sg = 0.0f, sb = 0.0f;
        for (int k = -ry; k <= ry; k++) {
            int cy = k < 0 ? 0 : (k >= h ? h - 1 : k);
            const float *p = tmp + ((size_t)cy * (size_t)w + (size_t)x) * 3u;
            sr += p[0]; sg += p[1]; sb += p[2];
        }
        for (int y = 0; y < h; y++) {
            float *op = out + ((size_t)y * (size_t)w + (size_t)x) * 3u;
            op[0] = sr * inv_y;
            op[1] = sg * inv_y;
            op[2] = sb * inv_y;
            int yt = y - ry;     if (yt < 0) yt = 0;
            int yb = y + ry + 1; if (yb >= h) yb = h - 1;
            const float *pt = tmp + ((size_t)yt * (size_t)w + (size_t)x) * 3u;
            const float *pb = tmp + ((size_t)yb * (size_t)w + (size_t)x) * 3u;
            sr += pb[0] - pt[0];
            sg += pb[1] - pt[1];
            sb += pb[2] - pt[2];
        }
    }
}

static inline float v23_fclamp(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

/* 纯 CPU 侧封面解码 + 384x384 裁方 + 128x64 3 遍毛玻璃计算（运行在后台工作线程，零 GL 调用，零主线程阻塞） */
static int v23_media_decode_cover_cpu(const char *path, off_t expected_sz,
                                      uint8_t *cov_out, uint8_t *blur_out,
                                      int *out_sw, int *out_sh, size_t *out_nr) {
    if (out_sw) *out_sw = 0;
    if (out_sh) *out_sh = 0;
    if (out_nr) *out_nr = 0;
    if (!path || !path[0] || !cov_out || !blur_out || expected_sz < 64 || expected_sz > 2 * 1024 * 1024) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    uint8_t *fbuf = (uint8_t *)malloc((size_t)expected_sz);
    if (!fbuf) { fclose(f); return 0; }
    size_t nr = fread(fbuf, 1, (size_t)expected_sz, f);
    fclose(f);
    if (out_nr) *out_nr = nr;
    if (nr < 64) { free(fbuf); return 0; }

    int sw = 0, sh = 0, comp = 0;
    unsigned char *pix = stbi_load_from_memory(fbuf, (int)nr, &sw, &sh, &comp, 4);
    free(fbuf);
    if (out_sw) *out_sw = sw;
    if (out_sh) *out_sh = sh;
    if (!pix || sw < 16 || sh < 16 || sw > 4096 || sh > 4096) {
        if (pix) stbi_image_free(pix);
        return 0;
    }

    /* 1. 生成居中裁方 384x384 高清专辑封面像素 */
    int side = sw < sh ? sw : sh;
    int sx0 = (sw - side) / 2;
    int sy0 = (sh - side) / 2;
    v23_media_box_resize(pix, sw, sh, sx0, sy0, side, side, cov_out, V23_COVER_SZ, V23_COVER_SZ);

    /* 2. 生成 128x64 苹果毛玻璃大半径高斯模糊底图（含饱和度增强 + 明暗自适应均衡） */
    int b_crop_w = (sw * 92) / 100;
    int b_crop_h = (sh * 62) / 100;
    if (b_crop_w < 16) b_crop_w = sw;
    if (b_crop_h < 16) b_crop_h = sh;
    int bx0 = (sw - b_crop_w) / 2;
    int by0 = (sh - b_crop_h) / 2;

    float *f_a = (float *)malloc((size_t)V23_BLUR_W * (size_t)V23_BLUR_H * 3u * sizeof(float));
    float *f_b = (float *)malloc((size_t)V23_BLUR_W * (size_t)V23_BLUR_H * 3u * sizeof(float));
    int ok = 0;
    if (f_a && f_b) {
        v23_media_box_resize(pix, sw, sh, bx0, by0, b_crop_w, b_crop_h, blur_out, V23_BLUR_W, V23_BLUR_H);
        const int np = V23_BLUR_W * V23_BLUR_H;
        for (int i = 0; i < np; i++) {
            f_a[i * 3 + 0] = (float)blur_out[i * 4 + 0] * (1.0f / 255.0f);
            f_a[i * 3 + 1] = (float)blur_out[i * 4 + 1] * (1.0f / 255.0f);
            f_a[i * 3 + 2] = (float)blur_out[i * 4 + 2] * (1.0f / 255.0f);
        }
        /* 3 遍大半径模糊，等价于 1920x639 画布上 sigma ~140px 的柔润光学毛玻璃 */
        v23_media_blur_pass(f_a, f_b, f_a, V23_BLUR_W, V23_BLUR_H, 13, 9);
        v23_media_blur_pass(f_a, f_b, f_a, V23_BLUR_W, V23_BLUR_H, 13, 9);
        v23_media_blur_pass(f_a, f_b, f_a, V23_BLUR_W, V23_BLUR_H, 11, 7);

        /* 计算均值亮度用于苹果风格防过曝/防死黑自适应曲线 */
        float sum_y = 0.0f;
        for (int i = 0; i < np; i++) {
            sum_y += f_a[i * 3 + 0] * 0.299f + f_a[i * 3 + 1] * 0.587f + f_a[i * 3 + 2] * 0.114f;
        }
        float avg_y = sum_y / (float)np;
        float gain = 1.0f;
        if (avg_y > 0.55f) gain = 0.55f / avg_y * 0.96f;
        else if (avg_y < 0.14f) gain = 1.18f;
        float floor_lift = (avg_y < 0.16f) ? 0.045f : 0.015f;

        for (int i = 0; i < np; i++) {
            float r = f_a[i * 3 + 0];
            float g = f_a[i * 3 + 1];
            float b = f_a[i * 3 + 2];
            float y = r * 0.299f + g * 0.587f + b * 0.114f;
            r = y + (r - y) * 1.32f;
            g = y + (g - y) * 1.32f;
            b = y + (b - y) * 1.32f;
            r = v23_fclamp(r * gain + floor_lift, 0.0f, 1.0f);
            g = v23_fclamp(g * gain + floor_lift, 0.0f, 1.0f);
            b = v23_fclamp(b * gain + floor_lift, 0.0f, 1.0f);
            blur_out[i * 4 + 0] = (uint8_t)(r * 255.0f + 0.5f);
            blur_out[i * 4 + 1] = (uint8_t)(g * 255.0f + 0.5f);
            blur_out[i * 4 + 2] = (uint8_t)(b * 255.0f + 0.5f);
            blur_out[i * 4 + 3] = 255;
        }
        ok = 1;
    }
    free(f_a);
    free(f_b);
    stbi_image_free(pix);
    return ok;
}

static void *v23_media_worker_entry(void *arg) {
    v23_media_ctx_t *mc = (v23_media_ctx_t *)arg;
    nav_lower_thread_prio(2);
    sigset_t sm;
    sigemptyset(&sm);
    sigaddset(&sm, SIGUSR1);
    sigaddset(&sm, SIGUSR2);
    sigaddset(&sm, SIGTERM);
    sigaddset(&sm, SIGINT);
    pthread_sigmask(SIG_BLOCK, &sm, NULL);

    uint8_t *local_cov  = (uint8_t *)malloc((size_t)V23_COVER_SZ * (size_t)V23_COVER_SZ * 4u);
    uint8_t *local_blur = (uint8_t *)malloc((size_t)V23_BLUR_W * (size_t)V23_BLUR_H * 4u);
    if (!local_cov || !local_blur) {
        free(local_cov);
        free(local_blur);
        return NULL;
    }

    for (;;) {
        char path[256];
        int seq = 0;
        time_t mt = 0;
        off_t sz = 0;
        uint32_t retry_no = 0u;

        pthread_mutex_lock(&mc->wmx);
        while (!mc->req_pending && !mc->worker_stop) {
            pthread_cond_wait(&mc->wcv, &mc->wmx);
        }
        if (mc->worker_stop) {
            pthread_mutex_unlock(&mc->wmx);
            break;
        }
        snprintf(path, sizeof(path), "%s", mc->req_path);
        seq      = mc->req_seq;
        mt       = mc->req_mt;
        sz       = mc->req_sz;
        retry_no = mc->req_retry;
        mc->req_pending = 0;
        pthread_mutex_unlock(&mc->wmx);

        int sw = 0, sh = 0;
        size_t nr = 0u;
        uint64_t t0 = v23_now_us();
        int ok = v23_media_decode_cover_cpu(path, sz, local_cov, local_blur, &sw, &sh, &nr);
        uint64_t t1 = v23_now_us();
        uint64_t dt_us = t1 - t0;
        uint64_t done_ms = t1 / 1000ULL;

        pthread_mutex_lock(&mc->wmx);
        mc->last_decode_us = dt_us;
        mc->last_cover_sw  = sw;
        mc->last_cover_sh  = sh;
        snprintf(mc->res_path, sizeof(mc->res_path), "%s", path);
        mc->res_seq     = seq;
        mc->res_mt      = mt;
        mc->res_sz      = sz;
        mc->res_sw      = sw;
        mc->res_sh      = sh;
        mc->res_done_ms = done_ms;
        if (ok) {
            memcpy(mc->stage_cov,  local_cov,  (size_t)V23_COVER_SZ * (size_t)V23_COVER_SZ * 4u);
            memcpy(mc->stage_blur, local_blur, (size_t)V23_BLUR_W * (size_t)V23_BLUR_H * 4u);
            mc->res_ok = 1;
            mc->decode_cnt++;
        } else {
            mc->res_ok = 0;
            mc->decode_fail_cnt++;
        }
        mc->res_ready = 1;
        pthread_mutex_unlock(&mc->wmx);

        v23_media_log_cover_to(V23_COVER_LOG_PATH, V23_COVER_LOG_MAX_BYTES, V23_COVER_LOG_KEEP_BYTES,
                               done_ms, ok, sw, sh, sz, nr, mt, dt_us, seq, retry_no, path);
    }

    free(local_cov);
    free(local_blur);
    return NULL;
}

/* GL 线程侧：仅把后台已算好的小纹理上传 GPU（<1ms），不阻塞渲染循环 */
static void v23_media_consume_async_cover(v23_media_ctx_t *mc, GLuint *cur_tex0_ptr) {
    if (!mc || !mc->inited || !mc->worker_started) return;
    pthread_mutex_lock(&mc->wmx);
    if (!mc->res_ready) {
        pthread_mutex_unlock(&mc->wmx);
        return;
    }
    int ok = mc->res_ok;
    char rpath[256];
    v23_media_copy_str(rpath, sizeof(rpath), mc->res_path);
    int rseq = mc->res_seq;
    time_t rmt = mc->res_mt;
    off_t rsz = mc->res_sz;
    uint64_t done_ms = mc->res_done_ms;
    int matched = v23_cover_result_matches(mc->raw_cover, mc->raw_cseq,
                                           mc->req_path, mc->req_seq, mc->req_mt, mc->req_sz,
                                           rpath, rseq, rmt, rsz);
    if (matched) {
        mc->last_cover_sw = mc->res_sw;
        mc->last_cover_sh = mc->res_sh;
        if (ok && mc->cover_tex && mc->blur_tex && mc->blur_prev_tex && mc->stage_cov && mc->stage_blur) {
            gl_ActiveTexture(GL_TEXTURE0);
            gl_BindTexture(GL_TEXTURE_2D, mc->cover_tex);
            if (cur_tex0_ptr) *cur_tex0_ptr = mc->cover_tex;
            if (v23gl.PixelStorei) v23gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
            gl_TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, V23_COVER_SZ, V23_COVER_SZ, GL_RGBA, GL_UNSIGNED_BYTE, mc->stage_cov);
            mc->cover_valid = 1;

            if (mc->blur_valid) {
                GLuint tmp_t = mc->blur_prev_tex;
                mc->blur_prev_tex = mc->blur_tex;
                mc->blur_tex = tmp_t;
                mc->blur_has_prev = 1;
                mc->blur_fade = 0.0f;
            } else {
                mc->blur_has_prev = 0;
                mc->blur_fade = 1.0f;
            }
            gl_BindTexture(GL_TEXTURE_2D, mc->blur_tex);
            if (cur_tex0_ptr) *cur_tex0_ptr = mc->blur_tex;
            gl_TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, V23_BLUR_W, V23_BLUR_H, GL_RGBA, GL_UNSIGNED_BYTE, mc->stage_blur);
            mc->blur_valid = 1;

            v23_media_copy_str(mc->loaded_cover_path, sizeof(mc->loaded_cover_path), rpath);
            mc->loaded_cover_seq = rseq;
            mc->loaded_cover_mt  = rmt;
            mc->loaded_cover_sz  = rsz;
        }
    }
    mc->res_ready = 0;
    pthread_mutex_unlock(&mc->wmx);

    if (matched) {
        v23_cover_retry_finish(&mc->retry, rpath, rseq, rmt, rsz, ok,
                               done_ms ? done_ms : (v23_now_us() / 1000ULL));
    }
}

static void v23_media_reload_cover(v23_media_ctx_t *mc, GLuint *cur_tex0_ptr) {
    (void)cur_tex0_ptr;
    if (!mc || !mc->inited) return;
    if (!mc->raw_cover[0]) {
        mc->cover_valid = 0;
        mc->blur_valid = 0;
        mc->blur_has_prev = 0;
        mc->blur_fade = 1.0f;
        mc->loaded_cover_path[0] = '\0';
        v23_cover_retry_reset(&mc->retry);
        if (mc->worker_started) {
            pthread_mutex_lock(&mc->wmx);
            mc->req_pending = 0;
            mc->req_path[0] = '\0';
            mc->req_seq = 0;
            mc->req_mt = 0;
            mc->req_sz = 0;
            mc->res_ready = 0;
            pthread_mutex_unlock(&mc->wmx);
        }
        return;
    }
    if (!mc->allow_cover_decode || !mc->worker_started) return;

    struct stat st;
    if (stat(mc->raw_cover, &st) != 0 || st.st_size < 64 || st.st_size > 2 * 1024 * 1024) return;
    uint32_t retry_no = 0u;
    if (!v23_cover_retry_begin(&mc->retry, mc->raw_cover, mc->raw_cseq, st.st_mtime, st.st_size,
                               v23_now_us() / 1000ULL, &retry_no)) {
        return;
    }

    pthread_mutex_lock(&mc->wmx);
    v23_media_copy_str(mc->req_path, sizeof(mc->req_path), mc->raw_cover);
    mc->req_seq     = mc->raw_cseq;
    mc->req_mt      = st.st_mtime;
    mc->req_sz      = st.st_size;
    mc->req_retry   = retry_no;
    mc->req_pending = 1;
    pthread_cond_signal(&mc->wcv);
    pthread_mutex_unlock(&mc->wmx);
}

static void v23_media_ensure_init(v23_media_ctx_t *mc, GLuint *cur_tex0_ptr) {
    if (!mc) return;
    if (!mc->inited) {
        v23_media_init(mc);
        if (cur_tex0_ptr) *cur_tex0_ptr = 0;
    }
    if (!mc->allow_cover_decode) {
        mc->allow_cover_decode = 1;
        v23_media_reload_cover(mc, cur_tex0_ptr);
    }
}

static void v23_media_poll_and_update(v23_media_ctx_t *mc, v23_bus_t *bus, float dt, uint64_t now_us, GLuint *cur_tex0_ptr) {
    if (!mc || !bus) return;
    uint64_t now_ms = now_us / 1000ULL;

    int did_poll = 0;
    if (now_ms - mc->last_poll_ms >= 100ULL) {
        mc->last_poll_ms = now_ms;
        did_poll = 1;
        v23_media_state_parsed_t st;
        int got = 0;
        if (g_dash_shm) {
            char mbuf[TOUAREG_MEDIA_LINE_CAP];
            if (touareg_shm_read_media(g_dash_shm, mbuf, sizeof(mbuf), NULL, NULL)) {
                got = v23_media_parse_state_buf(mbuf, &st);
            }
        }
        if (!got) got = v23_media_read_state_file(V23_MEDIA_STATE_PATH, &st);
        if (got) {
            /* 仅在进度值真正变动或刚恢复播放时刷新插值锚点，避免歌词/封面触发 seq++ 时进度条往回回弹 */
            double new_pos = st.pos_ms >= 0.0 ? st.pos_ms : 0.0;
            int new_act = st.active ? 1 : 0;
            int new_pl  = st.playing ? 1 : 0;
            if (!mc->has_pos_stamp || new_pos != mc->raw_pos_ms ||
                (new_act && !mc->raw_active) || (new_pl && !mc->raw_playing)) {
                mc->raw_pos_ms = new_pos;
                mc->pos_stamp_us = now_us;
                mc->has_pos_stamp = 1;
            }
            mc->raw_active = new_act;
            mc->raw_playing = new_pl;
            mc->raw_dur_ms = st.dur_ms >= 0.0 ? st.dur_ms : 0.0;
            mc->raw_cseq = st.cseq;
            mc->raw_seq = st.seq;
            v23_media_copy_str(mc->raw_source, sizeof(mc->raw_source), st.source);
            v23_media_copy_str(mc->raw_app, sizeof(mc->raw_app), st.app);
            v23_media_copy_str(mc->raw_title, sizeof(mc->raw_title), st.title);
            v23_media_copy_str(mc->raw_artist, sizeof(mc->raw_artist), st.artist);
            v23_media_copy_str(mc->raw_album, sizeof(mc->raw_album), st.album);
            v23_media_copy_str(mc->raw_cover, sizeof(mc->raw_cover), st.cover);
        }
    }

    /* 消费后台工作线程已解码好的封面像素（<1ms 轻量纹理上传；先于 reload_cover 便于立即可用并即时丢弃切歌/清空后的陈旧结果） */
    v23_media_consume_async_cover(mc, cur_tex0_ptr);

    if (did_poll) {
        v23_media_reload_cover(mc, cur_tex0_ptr);
    }

    if (mc->blur_has_prev && mc->blur_fade < 1.0f) {
        mc->blur_fade += dt * 1.55f; /* ~0.65 秒平滑叠化 */
        if (mc->blur_fade >= 1.0f) {
            mc->blur_fade = 1.0f;
            mc->blur_has_prev = 0;
        }
    }

    double interp_pos = mc->raw_pos_ms;
    if (mc->raw_playing && mc->raw_dur_ms > 0.0 && mc->pos_stamp_us > 0 && now_us >= mc->pos_stamp_us) {
        double delta_ms = (double)(now_us - mc->pos_stamp_us) * 0.001;
        if (delta_ms > 2500.0) delta_ms = 2500.0; /* 无新回调超 2.5s 自动止步防飘走 */
        interp_pos += delta_ms;
        if (interp_pos > mc->raw_dur_ms) interp_pos = mc->raw_dur_ms;
    }

    bus->media_active = mc->raw_active;
    bus->media_playing = mc->raw_playing;
    bus->media_has_cover = mc->cover_valid ? 1 : 0;
    bus->media_cover_seq = mc->raw_cseq;
    bus->media_pos_ms = interp_pos;
    bus->media_dur_ms = mc->raw_dur_ms;
    snprintf(bus->media_source, sizeof(bus->media_source), "%s", mc->raw_source);
    snprintf(bus->media_app, sizeof(bus->media_app), "%s", mc->raw_app);
    snprintf(bus->media_title, sizeof(bus->media_title), "%s", mc->raw_title);
    snprintf(bus->media_artist, sizeof(bus->media_artist), "%s", mc->raw_artist);
    snprintf(bus->media_album, sizeof(bus->media_album), "%s", mc->raw_album);
}

/* 光栅化单行动态歌词到独立槽位 CPU 缓冲并上传至专属 GL_ALPHA 纹理（0% 触碰主 512 槽字形图集） */
static void v23_media_raster_slot(v23_mtext_slot_t *ts, const char *str, int req_px, int bold, int max_w, GLuint *cur_tex0_ptr) {
    if (!ts || !ts->buf || !ts->tex) return;
    if (req_px < 14) req_px = 14;
    if (req_px > 64) req_px = 64;
    if (max_w < 80 || max_w > V23_MTEX_W - 16) max_w = V23_MTEX_W - 16;

    int cjk_ready = nav_cjk_is_ready();
    if (ts->valid &&
        ts->last_px == req_px &&
        ts->last_bold == bold &&
        ts->last_maxw == max_w &&
        ts->last_cjk_ready == cjk_ready &&
        strcmp(ts->last_str, str) == 0) {
        return;
    }

    nav_fonts_init_latin_once();

    /* 计算字符序列并支持自动微缩字号 + 超长优雅省略号截断 */
    uint32_t cps[128];
    int ncp = 0;
    const char *p = str;
    uint32_t cp;
    while (ncp < 126 && (cp = nav_utf8_next(&p)) != 0) {
        cps[ncp++] = cp;
    }

    int use_px = req_px;
    int total_w = 0;
    for (int i = 0; i < ncp; i++) {
        int pref_lat = (cps[i] < 0x2000u) ? 1 : 0;
        const nav_glyph_ent_t *g = nav_get_glyph(cps[i], use_px, bold, pref_lat);
        if (g) total_w += g->adv;
    }

    if (total_w > max_w && total_w > 0) {
        int min_px = (req_px * 72) / 100;
        if (min_px < 22) min_px = 22;
        int scaled = (req_px * max_w) / total_w;
        if (scaled < min_px) scaled = min_px;
        if (scaled < use_px) {
            use_px = scaled;
            total_w = 0;
            for (int i = 0; i < ncp; i++) {
                int pref_lat = (cps[i] < 0x2000u) ? 1 : 0;
                const nav_glyph_ent_t *g = nav_get_glyph(cps[i], use_px, bold, pref_lat);
                if (g) total_w += g->adv;
            }
        }
    }

    int render_n = ncp;
    int add_ell = 0;
    if (total_w > max_w) {
        const nav_glyph_ent_t *ge = nav_get_glyph(0x2026u, use_px, bold, 0);
        int ell_w = ge ? ge->adv : use_px;
        int acc = 0;
        render_n = 0;
        for (int i = 0; i < ncp; i++) {
            int pref_lat = (cps[i] < 0x2000u) ? 1 : 0;
            const nav_glyph_ent_t *g = nav_get_glyph(cps[i], use_px, bold, pref_lat);
            int adv = g ? g->adv : 0;
            if (acc + adv + ell_w > max_w) { add_ell = 1; break; }
            acc += adv;
            render_n++;
        }
        total_w = acc + (add_ell ? ell_w : 0);
    }

    int pad_x = 8;
    int tex_w = total_w + pad_x * 2;
    if (tex_w < 16) tex_w = 16;
    if (tex_w > V23_MTEX_W) tex_w = V23_MTEX_W;
    int tex_h = use_px + 28;
    if (tex_h > V23_MTEX_H) tex_h = V23_MTEX_H;

    /* 清空整段活动行并多清 1 行底边保护带，彻底避免缩字后 GL_LINEAR 采样到上一句大字的右侧或底边残留 */
    int clear_h = (tex_h < V23_MTEX_H) ? (tex_h + 1) : V23_MTEX_H;
    memset(ts->buf, 0, (size_t)clear_h * (size_t)V23_MTEX_W);

    int pen_x = pad_x;
    int base_y = (tex_h + (use_px * 72) / 100) / 2;
    if (base_y > tex_h - 8) base_y = tex_h - 8;

    int total_items = render_n + (add_ell ? 1 : 0);
    for (int i = 0; i < total_items; i++) {
        uint32_t c = (i < render_n) ? cps[i] : 0x2026u;
        int pref_lat = (c < 0x2000u) ? 1 : 0;
        const nav_glyph_ent_t *g = nav_get_glyph(c, use_px, bold, pref_lat);
        if (!g) continue;
        if (g->w > 0 && g->h > 0 && g->bm) {
            int gx0 = pen_x + g->xoff;
            int gy0 = base_y + g->yoff;
            for (int row = 0; row < g->h; row++) {
                int dy = gy0 + row;
                if (dy < 0 || dy >= tex_h) continue;
                uint8_t *dst_row = ts->buf + (size_t)dy * (size_t)V23_MTEX_W;
                const uint8_t *src_row = g->bm + (size_t)row * (size_t)g->w;
                for (int col = 0; col < g->w; col++) {
                    int dx = gx0 + col;
                    if (dx < 0 || dx >= tex_w) continue;
                    int v = (int)dst_row[dx] + (int)src_row[col];
                    dst_row[dx] = (uint8_t)(v > 255 ? 255 : v);
                }
            }
        }
        pen_x += g->adv;
    }

    gl_ActiveTexture(GL_TEXTURE0);
    gl_BindTexture(GL_TEXTURE_2D, ts->tex);
    if (cur_tex0_ptr) *cur_tex0_ptr = ts->tex;
    if (v23gl.PixelStorei) v23gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    /* 按行宽 V23_MTEX_W 整体上传前 clear_h 行（含底边 1px 保护带，一次提交 ~50KB 仅耗时 <0.2ms） */
    gl_TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, V23_MTEX_W, clear_h, GL_ALPHA, GL_UNSIGNED_BYTE, ts->buf);

    snprintf(ts->last_str, sizeof(ts->last_str), "%s", str);
    ts->last_px = req_px;
    ts->last_bold = bold;
    ts->last_maxw = max_w;
    ts->last_cjk_ready = cjk_ready;
    ts->draw_w = tex_w;
    ts->draw_h = tex_h;
    ts->valid = 1;
}

#endif /* !V23_MEDIA_RETRY_ONLY */

#endif /* V23_MEDIA_H */
