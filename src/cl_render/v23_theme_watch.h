/*
 * v23_theme_watch.h — v23 皮肤冷启动顺序门控与固化文件变更解锁状态机（纯可移植 C99）
 *
 * 解决 Issue #14 实车双连锁 Bug：
 *   1) 冷启动必须先以内置默认皮肤完成首次 eglSwapBuffers 并写出 /tmp/cl_render_ready 向 clusterd 报平安，
 *      之后再加载用户固化皮肤，杜绝复杂皮肤编译撞上 clusterd 15s 超时被 SIGKILL 强杀并残留假哨兵；
 *   2) 即使因真正崩溃触发 skip_persisted_on_boot=1，也仅跳过启动当时的坏文件指纹（mtime/size/ino），
 *      运行中一旦检测到用户在 8080 重新点击「固化保存」更新了 my_theme.js，立即清零锁死状态并热加载。
 *
 * SPDX-License-Identifier: CC-BY-NC-SA-4.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Derived from fifthBro/mh2p-cluster; licensed under CC BY-NC-SA 4.0
 * (see docs/licenses/CC-BY-NC-SA-4.0.md and docs/licenses/THIRD_PARTY_NOTICES.md)
 * FREE & OPEN SOURCE — STRICTLY PROHIBITED FOR COMMERCIAL SALE.
 */
#ifndef V23_THEME_WATCH_H
#define V23_THEME_WATCH_H

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* 固化皮肤缺失防抖轮数（250ms × 4 ≈ 1 秒连续确认缺失才回退内置版，防 /mnt/app 瞬态抖动闪屏） */
#define V23_SAVED_MISS_DEBOUNCE 4

typedef struct {
    int      exists;
    int64_t  mtime;
    uint64_t size;
    uint64_t ino;
    int      transient_err; /* 非 ENOENT/ENOTDIR 的 stat() 瞬态错误，或 live_seq 0 字节暂态 */
} v23_file_sig_t;

typedef enum {
    V23_WATCH_NONE         = 0,
    V23_WATCH_LOAD_LIVE    = 1,
    V23_WATCH_LOAD_SAVED   = 2,
    V23_WATCH_LOAD_BUILTIN = 3
} v23_watch_action_t;

typedef struct {
    int            skip_persisted_on_boot;
    int            skip_sig_pending;
    v23_file_sig_t skip_saved_sig;
    int            had_live;
    int            had_saved;
    int            saved_miss_streak;
    v23_file_sig_t last_live_sig;
    v23_file_sig_t last_saved_sig;
} v23_theme_watch_t;

/* 64 位 FNV-1a 内容哈希（用于热试跑→固化保存、重复点击保存时 0 闪屏跳过重建沙箱） */
static inline uint64_t v23_fnv1a64(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static inline int v23_theme_content_unchanged(int using_user, int fallback_active,
                                              size_t loaded_len, uint64_t loaded_hash,
                                              const char *new_code, size_t new_len,
                                              uint64_t *out_hash) {
    uint64_t h = (new_code && new_len > 0) ? v23_fnv1a64(new_code, new_len) : 0ULL;
    if (out_hash) *out_hash = h;
    return (using_user && !fallback_active && new_code && new_len > 0 &&
            new_len == loaded_len && h == loaded_hash) ? 1 : 0;
}

/* 归类 stat() 返回值：区分真实缺失（ENOENT/ENOTDIR 或 0 字节）与瞬态错误（EINTR/EBUSY/EAGAIN/EIO 等） */
static inline v23_file_sig_t v23_classify_stat_sig(int stat_rc, int err_no,
                                                   int64_t mtime, uint64_t size, uint64_t ino) {
    v23_file_sig_t sig;
    memset(&sig, 0, sizeof(sig));
    if (stat_rc == 0) {
        if (size > 0u) {
            sig.exists = 1;
            sig.mtime  = mtime;
            sig.size   = size;
            sig.ino    = ino;
        }
        return sig;
    }
    if (err_no != ENOENT && err_no != ENOTDIR) {
        sig.transient_err = 1;
    }
    return sig;
}

static inline v23_file_sig_t v23_stat_theme_sig_path(const char *path) {
    struct stat st;
    if (stat(path, &st) == 0) {
        return v23_classify_stat_sig(0, 0, (int64_t)st.st_mtime,
                                     st.st_size > 0 ? (uint64_t)st.st_size : 0u,
                                     (uint64_t)st.st_ino);
    }
    return v23_classify_stat_sig(-1, errno, 0, 0u, 0u);
}

/* /tmp 位于 QNX /dev/shmem（严禁 rename）：优先以 seq_path 的递增序号作为新版本提交完成信号；
 * 若 live_path 正处于二次覆写 O_TRUNC 0 字节暂态且 seq_path 仍在位，或 seq_path 处于 0 字节截断暂态/瞬态读错，
 * 均标 transient_err=1 沿用上次有效状态跳过本轮，消除微秒窗误退回闪屏。 */
static inline v23_file_sig_t v23_stat_live_sig_paths(const char *live_path, const char *seq_path) {
    struct stat lst;
    v23_file_sig_t sig;
    memset(&sig, 0, sizeof(sig));
    if (stat(live_path, &lst) != 0) {
        return v23_classify_stat_sig(-1, errno, 0, 0u, 0u);
    }
    if (lst.st_size <= 0) {
        if (seq_path && seq_path[0]) {
            struct stat sst;
            if (stat(seq_path, &sst) == 0 || (errno != ENOENT && errno != ENOTDIR)) {
                sig.transient_err = 1;
            }
        }
        return sig;
    }
    sig = v23_classify_stat_sig(0, 0, (int64_t)lst.st_mtime, (uint64_t)lst.st_size, (uint64_t)lst.st_ino);
    if (!seq_path || !seq_path[0]) {
        return sig;
    }
    struct stat sst;
    if (stat(seq_path, &sst) != 0) {
        if (errno != ENOENT && errno != ENOTDIR) {
            sig.transient_err = 1;
        }
        return sig;
    }
    if (sst.st_size <= 0) {
        sig.transient_err = 1;
        return sig;
    }
    FILE *sf = fopen(seq_path, "r");
    if (!sf) {
        if (errno != ENOENT && errno != ENOTDIR) {
            sig.transient_err = 1;
        }
        return sig;
    }
    unsigned long long seq = 0;
    int got = fscanf(sf, "%llu", &seq);
    fclose(sf);
    if (got != 1 || seq == 0ULL) {
        sig.transient_err = 1;
        return sig;
    }
    /* 以 seq 作为提交完成版本号：在 live_js 刚写完、seq 尚未递增前不提前触发重复读取 */
    sig.mtime = 0;
    sig.size  = 0;
    sig.ino   = (uint64_t)seq;
    return sig;
}

static inline int v23_file_sig_diff(const v23_file_sig_t *a, const v23_file_sig_t *b) {
    if (a->exists != b->exists) return 1;
    if (!a->exists) return 0;
    return (a->mtime != b->mtime || a->size != b->size || a->ino != b->ino);
}

static inline void v23_theme_watch_init(v23_theme_watch_t *w,
                                        int boot_sentinel_present,
                                        v23_file_sig_t boot_saved_sig) {
    memset(w, 0, sizeof(*w));
    w->skip_persisted_on_boot = boot_sentinel_present ? 1 : 0;
    if (boot_saved_sig.transient_err) {
        if (w->skip_persisted_on_boot) w->skip_sig_pending = 1;
    } else {
        w->skip_saved_sig = boot_saved_sig;
    }
}

static inline v23_watch_action_t v23_theme_watch_poll(v23_theme_watch_t *w,
                                                      int ready_written,
                                                      v23_file_sig_t live_sig,
                                                      v23_file_sig_t saved_sig,
                                                      int *out_cleared_boot_skip) {
    if (out_cleared_boot_skip) *out_cleared_boot_skip = 0;
    /* 第一刀：首帧未完成 eglSwapBuffers / 未写 cl_render_ready 前，绝不加载用户皮肤 */
    if (!ready_written) {
        return V23_WATCH_NONE;
    }

    /* 瞬态错误处理：沿用上一轮有效指纹，绝不推进缺失计数或误判文件被删除 */
    int live_transient  = live_sig.transient_err ? 1 : 0;
    int saved_transient = saved_sig.transient_err ? 1 : 0;
    if (live_transient) {
        if (w->had_live) {
            live_sig = w->last_live_sig;
        } else {
            memset(&live_sig, 0, sizeof(live_sig));
        }
    }
    if (saved_transient) {
        if (w->had_saved) {
            saved_sig = w->last_saved_sig;
        } else {
            memset(&saved_sig, 0, sizeof(saved_sig));
        }
    }

    /* 第二刀：若冷启动曾因哨兵跳过旧固化皮肤，一旦检测 my_theme.js 指纹变化（重新固化保存），立即解除锁定 */
    if (w->skip_persisted_on_boot && !saved_transient) {
        if (w->skip_sig_pending) {
            w->skip_saved_sig = saved_sig;
            w->skip_sig_pending = 0;
        } else if (!saved_sig.exists) {
            /* 原坏文件已被删除：更新基线，确保随后新建文件必定触发解锁 */
            w->skip_saved_sig.exists = 0;
            w->skip_saved_sig.mtime = 0;
            w->skip_saved_sig.size = 0;
            w->skip_saved_sig.ino = 0;
            w->skip_saved_sig.transient_err = 0;
        } else if (v23_file_sig_diff(&saved_sig, &w->skip_saved_sig)) {
            w->skip_persisted_on_boot = 0;
            if (out_cleared_boot_skip) *out_cleared_boot_skip = 1;
        }
    }

    int has_live  = live_sig.exists ? 1 : 0;
    int has_saved = (!w->skip_persisted_on_boot && saved_sig.exists) ? 1 : 0;
    if (has_saved && !saved_transient) {
        w->saved_miss_streak = 0;
    }

    if (has_live && !live_transient && (!w->had_live || v23_file_sig_diff(&live_sig, &w->last_live_sig))) {
        w->last_live_sig = live_sig;
        w->had_live = 1;
        return V23_WATCH_LOAD_LIVE;
    }
    if (!has_live && !live_transient && !saved_transient && w->had_live) {
        w->had_live = 0;
        if (has_saved) {
            w->last_saved_sig = saved_sig;
            w->had_saved = 1;
            w->saved_miss_streak = 0;
            return V23_WATCH_LOAD_SAVED;
        }
        w->had_saved = 0;
        w->saved_miss_streak = 0;
        return V23_WATCH_LOAD_BUILTIN;
    }
    if (!has_live && has_saved && !saved_transient &&
        (!w->had_saved || v23_file_sig_diff(&saved_sig, &w->last_saved_sig))) {
        w->last_saved_sig = saved_sig;
        w->had_saved = 1;
        w->saved_miss_streak = 0;
        return V23_WATCH_LOAD_SAVED;
    }
    if (!has_live && !has_saved && !saved_transient && w->had_saved) {
        if (w->saved_miss_streak < V23_SAVED_MISS_DEBOUNCE) {
            w->saved_miss_streak++;
        }
        if (w->saved_miss_streak >= V23_SAVED_MISS_DEBOUNCE) {
            w->had_saved = 0;
            w->saved_miss_streak = 0;
            return V23_WATCH_LOAD_BUILTIN;
        }
    }
    return V23_WATCH_NONE;
}

/* ---- /tmp/v23_theme_select 轮询与启动基线同步状态机（防残留 next/prev 幽灵切皮肤） ---- */
typedef struct {
    int     inited;
    int64_t last_mt;
    char    last_txt[64];
} v23_sel_watch_t;

typedef enum {
    V23_SEL_NONE        = 0,
    V23_SEL_NEXT        = 1,
    V23_SEL_PREV        = 2,
    V23_SEL_ABS         = 3,
    V23_SEL_SYNCED_SKIP = 4  /* 首轮遇到残留 next/prev：仅同步基线指纹、绝不执行切皮肤 */
} v23_sel_action_t;

static inline void v23_sel_watch_init(v23_sel_watch_t *sw) {
    memset(sw, 0, sizeof(*sw));
}

static inline int v23_sel_is_rel_kw(const char *p, const char *kw, size_t kwlen) {
    if (strncmp(p, kw, kwlen) != 0) return 0;
    char c = p[kwlen];
    return (c == '\0' || c == ' ' || c == '\t' || c == '#' || c == '\r' || c == '\n');
}

/* 启动首轮（inited==0）读取 /tmp/v23_theme_select：
 *   - 若内容为相对指令 next/prev（含 next#N / prev #N 后缀），仅记录指纹同步基线，返回 V23_SEL_SYNCED_SKIP；
 *   - 若为绝对序号或主题名/ID，则返回 V23_SEL_ABS 正常恢复；
 *   - 若文件不存在，标记 inited=1 后返回 V23_SEL_NONE，后续新写入的 next/prev 正常生效。 */
static inline v23_sel_action_t v23_sel_watch_poll(v23_sel_watch_t *sw,
                                                  int exists,
                                                  int64_t mtime,
                                                  const char *txt,
                                                  int *abs_idx_out,
                                                  int *is_num_out) {
    int first = !sw->inited;
    sw->inited = 1;
    if (abs_idx_out) *abs_idx_out = 0;
    if (is_num_out)  *is_num_out  = 0;
    if (!exists || !txt || !txt[0]) {
        return V23_SEL_NONE;
    }
    if (mtime == sw->last_mt && strcmp(txt, sw->last_txt) == 0) {
        return V23_SEL_NONE;
    }
    sw->last_mt = mtime;
    snprintf(sw->last_txt, sizeof(sw->last_txt), "%s", txt);

    const char *p = txt;
    while (*p == ' ' || *p == '\t') p++;
    if (v23_sel_is_rel_kw(p, "next", 4)) {
        return first ? V23_SEL_SYNCED_SKIP : V23_SEL_NEXT;
    }
    if (v23_sel_is_rel_kw(p, "prev", 4)) {
        return first ? V23_SEL_SYNCED_SKIP : V23_SEL_PREV;
    }
    char *endp = NULL;
    long v = strtol(p, &endp, 10);
    if (endp && endp != p &&
        (*endp == '\0' || *endp == ' ' || *endp == '\t' ||
         *endp == '#' || *endp == '\r' || *endp == '\n')) {
        if (abs_idx_out) *abs_idx_out = (int)v;
        if (is_num_out)  *is_num_out  = 1;
    }
    return V23_SEL_ABS;
}

/* ---- /tmp/theme_status.json 防撕裂单次覆写 + 变更/低频心跳门控（QNX /tmp 禁 rename） ---- */
typedef struct {
    int      written;
    uint64_t last_write_ms;
    uint64_t last_core_hash;
    uint64_t last_full_hash;
    size_t   last_full_len;
} v23_status_cache_t;

static inline int v23_write_tmp_no_trunc(const char *path, const char *buf, size_t len) {
    if (!path || !buf || len == 0u) return -1;
    /* QNX /tmp (/dev/shmem) 不支持 rename()；避免 O_TRUNC 先清零，单次整块写满后再 ftruncate 裁尾 */
    int fd = open(path, O_WRONLY | O_CREAT, 0666);
    if (fd < 0) return -1;
    (void)fchmod(fd, 0666);
    size_t off = 0u;
    while (off < len) {
        ssize_t wn = write(fd, buf + off, len - off);
        if (wn < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return -1;
        }
        if (wn == 0) {
            close(fd);
            return -1;
        }
        off += (size_t)wn;
    }
    if (ftruncate(fd, (off_t)len) < 0) {
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

static inline int v23_status_write_if_needed(v23_status_cache_t *c,
                                             const char *path,
                                             const char *buf,
                                             size_t len,
                                             uint64_t core_hash,
                                             uint64_t now_ms,
                                             uint64_t heartbeat_ms,
                                             int force) {
    if (!c || !path || !buf || len == 0u) return 0;
    uint64_t full_hash = v23_fnv1a64(buf, len);
    int core_changed = (!c->written || core_hash != c->last_core_hash);
    int full_changed = (!c->written || len != c->last_full_len || full_hash != c->last_full_hash);
    int hb_due = (c->written && heartbeat_ms > 0ULL && now_ms >= c->last_write_ms &&
                  (now_ms - c->last_write_ms) >= heartbeat_ms);
    if (!force && !core_changed && !(hb_due && full_changed)) {
        if (hb_due) c->last_write_ms = now_ms;
        return 0;
    }
    if (v23_write_tmp_no_trunc(path, buf, len) != 0) return -1;
    c->written = 1;
    c->last_write_ms = now_ms;
    c->last_core_hash = core_hash;
    c->last_full_hash = full_hash;
    c->last_full_len = len;
    return 1;
}

#endif /* V23_THEME_WATCH_H */
