/*
 * v23_theme_watch.h — v23 皮肤冷启动顺序门控与固化文件变更解锁状态机（纯可移植 C99）
 *
 * 解决 Issue #14 实车双连锁 Bug：
 *   1) 冷启动必须先以内置默认皮肤完成首次 eglSwapBuffers 并写出 /tmp/cl_render_ready 向 clusterd 报平安，
 *      之后再加载用户固化皮肤，杜绝复杂皮肤编译撞上 clusterd 15s 超时被 SIGKILL 强杀并残留假哨兵；
 *   2) 即使因真正崩溃触发 skip_persisted_on_boot=1，也仅跳过启动当时的坏文件指纹（mtime/size/ino），
 *      运行中一旦检测到用户在 8080 重新点击「固化保存」更新了 my_theme.js，立即清零锁死状态并热加载。
 *
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under CC BY-NC-SA 4.0 (see LICENSES/CC-BY-NC-SA-4.0.md and LICENSES/THIRD_PARTY_NOTICES.md)
 * FREE & OPEN SOURCE — STRICTLY PROHIBITED FOR COMMERCIAL SALE.
 */
#ifndef V23_THEME_WATCH_H
#define V23_THEME_WATCH_H

#include <stdint.h>
#include <string.h>

typedef struct {
    int      exists;
    int64_t  mtime;
    uint64_t size;
    uint64_t ino;
} v23_file_sig_t;

typedef enum {
    V23_WATCH_NONE         = 0,
    V23_WATCH_LOAD_LIVE    = 1,
    V23_WATCH_LOAD_SAVED   = 2,
    V23_WATCH_LOAD_BUILTIN = 3
} v23_watch_action_t;

typedef struct {
    int            skip_persisted_on_boot;
    v23_file_sig_t skip_saved_sig;
    int            had_live;
    int            had_saved;
    v23_file_sig_t last_live_sig;
    v23_file_sig_t last_saved_sig;
} v23_theme_watch_t;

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
    w->skip_saved_sig = boot_saved_sig;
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

    /* 第二刀：若冷启动曾因哨兵跳过旧固化皮肤，一旦检测 my_theme.js 指纹变化（重新固化保存），立即解除锁定 */
    if (w->skip_persisted_on_boot) {
        if (!saved_sig.exists) {
            /* 原坏文件已被删除：更新基线，确保随后新建文件必定触发解锁 */
            w->skip_saved_sig.exists = 0;
            w->skip_saved_sig.mtime = 0;
            w->skip_saved_sig.size = 0;
            w->skip_saved_sig.ino = 0;
        } else if (v23_file_sig_diff(&saved_sig, &w->skip_saved_sig)) {
            w->skip_persisted_on_boot = 0;
            if (out_cleared_boot_skip) *out_cleared_boot_skip = 1;
        }
    }

    int has_live  = live_sig.exists ? 1 : 0;
    int has_saved = (!w->skip_persisted_on_boot && saved_sig.exists) ? 1 : 0;

    if (has_live && (!w->had_live || v23_file_sig_diff(&live_sig, &w->last_live_sig))) {
        w->last_live_sig = live_sig;
        w->had_live = 1;
        return V23_WATCH_LOAD_LIVE;
    }
    if (!has_live && w->had_live) {
        w->had_live = 0;
        if (has_saved) {
            w->last_saved_sig = saved_sig;
            w->had_saved = 1;
            return V23_WATCH_LOAD_SAVED;
        }
        w->had_saved = 0;
        return V23_WATCH_LOAD_BUILTIN;
    }
    if (!has_live && has_saved && (!w->had_saved || v23_file_sig_diff(&saved_sig, &w->last_saved_sig))) {
        w->last_saved_sig = saved_sig;
        w->had_saved = 1;
        return V23_WATCH_LOAD_SAVED;
    }
    if (!has_live && !has_saved && w->had_saved) {
        w->had_saved = 0;
        return V23_WATCH_LOAD_BUILTIN;
    }
    return V23_WATCH_NONE;
}

#endif /* V23_THEME_WATCH_H */
