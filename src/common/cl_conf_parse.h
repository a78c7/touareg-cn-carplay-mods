/*
 * cl_conf_parse.h — 途锐 CarPlay 仪表配置文件（cl.conf / dash.conf）零截断流式解析器（纯可移植 C99）
 *
 * 根治 Issue #44：
 *   旧版 clusterd.c / cl_probe.c 使用固定 2048 B / 8192 B 栈缓冲整文件读入，
 *   默认 cl.conf（2089 B）与 dash.conf（8576 B）末尾规则（百度/Apple/通用 rule= 与 amap_turn=3）
 *   被直接截断丢弃。本头统一改为逐行 fgets 流式读取，对整文件体积零上限，
 *   遇超长行自动排空至行尾（杜绝超长注释半行误匹配有效键）并可上报非注释行截断告警。
 *
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0 OR CC-BY-NC-SA-4.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Dual-licensed:
 *   - PolyForm Noncommercial License 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (standalone / original components)
 *   - CC BY-NC-SA 4.0 without Additional Terms (when compiled into src/cl_render / cl_render)
 * FREE & OPEN SOURCE — STRICTLY PROHIBITED FOR COMMERCIAL SALE.
 */
#ifndef CL_CONF_PARSE_H
#define CL_CONF_PARSE_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CL_CONF_LINE_MAX 512
#define CL_CONF_VA_MAX   32

/* 逐行读取并自动剥离尾部 \r\n；若单行超出 buf 容量，自动排空本行剩余字符至 \n 或 EOF，
 * 避免超长注释的后半段被下一次 fgets 误判为新配置行；仅当非空非注释行超长时置 *trunc_noncomment=1。 */
static inline int cl_conf_fgets_line(FILE *f, char *buf, size_t cap, int *trunc_noncomment) {
    if (!f || !buf || cap < 2) return 0;
    if (!fgets(buf, (int)cap, f)) return 0;
    size_t len = strlen(buf);
    int truncated = 0;
    if (len > 0 && buf[len - 1] != '\n' && !feof(f)) {
        int ch;
        while ((ch = fgetc(f)) != EOF && ch != '\n') truncated = 1;
    }
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) {
        buf[--len] = '\0';
    }
    if (truncated && trunc_noncomment) {
        const char *p = buf;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '\0' && *p != '#') *trunc_noncomment = 1;
    }
    return 1;
}

static inline char *cl_conf_ltrim(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

/* 匹配 "key=" 或 "key = "（精确键名，不误匹配带前缀/后缀的其它键），命中时返回 '=' 后的首个非空白字符 */
static inline const char *cl_conf_match_kv(const char *line, const char *key) {
    size_t klen = strlen(key);
    if (strncmp(line, key, klen) != 0) return NULL;
    const char *q = line + klen;
    while (*q == ' ' || *q == '\t') q++;
    if (*q != '=') return NULL;
    q++;
    while (*q == ' ' || *q == '\t') q++;
    return q;
}

/* 按优先级打开首个可读且非空的配置文件（跳过 0 字节空文件以便回退至默认路径）；若全部为空则回退首个可打开文件 */
static inline FILE *cl_conf_open_first(const char *const *paths, int npaths,
                                       int skip_empty, const char **used_path) {
    if (used_path) *used_path = NULL;
    for (int i = 0; i < npaths; i++) {
        if (!paths || !paths[i]) continue;
        FILE *f = fopen(paths[i], "r");
        if (!f) continue;
        if (skip_empty) {
            int ch = fgetc(f);
            if (ch == EOF) {
                fclose(f);
                continue;
            }
            ungetc(ch, f);
        }
        if (used_path) *used_path = paths[i];
        return f;
    }
    return NULL;
}

/* 流式解析 dash.conf 中的 amap_turn=<N>（无文件体积上限；支持首行、任意缩进、空格与 CRLF） */
static inline int cl_conf_read_amap_turn(const char *dash_conf_path, int *mode_out, int *trunc_out) {
    if (!dash_conf_path || !mode_out) return 0;
    FILE *f = fopen(dash_conf_path, "r");
    if (!f) return 0;
    char line[CL_CONF_LINE_MAX];
    int found = 0;
    while (cl_conf_fgets_line(f, line, sizeof(line), trunc_out)) {
        char *l = cl_conf_ltrim(line);
        if (*l == '\0' || *l == '#') continue;
        const char *v = cl_conf_match_kv(l, "amap_turn");
        if (v) {
            *mode_out = atoi(v);
            found = 1;
        }
    }
    fclose(f);
    return found;
}

/* 从已打开的 cl.conf 流中按规则匹配目标 viewArea 索引（先匹配 turn= / rule=，兜底 va=） */
static inline int cl_conf_pick_va_fp(FILE *f, const char *app, int nav, int side,
                                     int turn_on, int *trunc_out) {
    if (!f) return -1;
    char line[CL_CONF_LINE_MAX];
    int def = -1;
    while (cl_conf_fgets_line(f, line, sizeof(line), trunc_out)) {
        char *l = cl_conf_ltrim(line);
        if (*l == '\0' || *l == '#') continue;
        const char *v = cl_conf_match_kv(l, "va");
        if (v) {
            def = atoi(v);
            continue;
        }
        if (strncmp(l, "turn=", 5) == 0 && nav && side && turn_on) {
            char *a = l + 5, *c1 = strchr(a, ',');
            if (!c1) continue;
            char *c2 = strchr(c1 + 1, ',');
            if (!c2) continue;
            *c1 = '\0';
            if (app && app[0] && strstr(app, a)) {
                return side < 0 ? atoi(c1 + 1) : atoi(c2 + 1);
            }
            continue;
        }
        if (strncmp(l, "rule=", 5) != 0) continue;
        char *a = l + 5, *c1 = strchr(a, ',');
        if (!c1) continue;
        char *c2 = strchr(c1 + 1, ',');
        if (!c2) continue;
        *c1 = '\0';
        int nv = (c1[1] == '*') ? -1 : atoi(c1 + 1);
        int ok_app = (strcmp(a, "*") == 0) || (app && app[0] && strstr(app, a));
        if (ok_app && (nv < 0 || nv == nav)) {
            return atoi(c2 + 1);
        }
    }
    return def;
}

/* 便捷封装：按路径优先级打开 cl.conf 并执行 va/turn/rule 匹配 */
static inline int cl_conf_pick_va(const char *const *paths, int npaths, const char *app,
                                  int nav, int side, int turn_on, int *trunc_out) {
    FILE *f = cl_conf_open_first(paths, npaths, 1, NULL);
    if (!f) return -1;
    int r = cl_conf_pick_va_fp(f, app, nav, side, turn_on, trunc_out);
    fclose(f);
    return r;
}

/* 流式解析 cl.conf 中第 idx 个 area=x,y,w,h 的水平中心 x + w/2 */
static inline int cl_conf_area_centre(const char *const *paths, int npaths, int idx, int *trunc_out) {
    if (idx < 0) return -1;
    FILE *f = cl_conf_open_first(paths, npaths, 1, NULL);
    if (!f) return -1;
    char line[CL_CONF_LINE_MAX];
    int i = 0, res = -1;
    while (cl_conf_fgets_line(f, line, sizeof(line), trunc_out)) {
        char *l = cl_conf_ltrim(line);
        if (*l == '\0' || *l == '#') continue;
        const char *v = cl_conf_match_kv(l, "area");
        if (!v) continue;
        if (i++ == idx) {
            int x, y, w, h;
            if (sscanf(v, "%d , %d , %d , %d", &x, &y, &w, &h) == 4) res = x + w / 2;
            break;
        }
    }
    fclose(f);
    return res;
}

/* 流式解析 cl.conf 中匹配 app 的 turn=<app>,<left>,<right> 补偿区域索引 */
static inline int cl_conf_turn_areas(const char *const *paths, int npaths, const char *app,
                                     int *left, int *right, int *trunc_out) {
    if (!app || !app[0] || !left || !right) return 0;
    FILE *f = cl_conf_open_first(paths, npaths, 1, NULL);
    if (!f) return 0;
    char line[CL_CONF_LINE_MAX];
    int ok = 0;
    while (cl_conf_fgets_line(f, line, sizeof(line), trunc_out)) {
        char *l = cl_conf_ltrim(line);
        if (*l == '\0' || *l == '#') continue;
        if (strncmp(l, "turn=", 5) != 0) continue;
        char *a = l + 5, *c1 = strchr(a, ',');
        if (!c1) continue;
        *c1 = '\0';
        if (strstr(app, a) && sscanf(c1 + 1, "%d,%d", left, right) == 2) {
            ok = 1;
            break;
        }
    }
    fclose(f);
    return ok;
}

typedef struct {
    int va;
    int tall;
    int ui;
    int wide;
    int va_rects[CL_CONF_VA_MAX][4];
    int va_n;
    int line_truncated;
    const char *loaded_path;
} cl_probe_conf_t;

/* 流式解析 cl_probe 所需的 cl.conf 参数（va / tall / ui / wide / area[]），严格对齐历史钳位规则 */
static inline int cl_conf_read_probe(const char *const *paths, int npaths,
                                     const int builtin_va[][4], int builtin_n,
                                     int ui_n, cl_probe_conf_t *out) {
    if (!out) return 0;
    out->va = 0;
    out->tall = 640;
    out->ui = -1;
    out->wide = 1920;
    out->va_n = 0;
    out->line_truncated = 0;
    out->loaded_path = NULL;
    if (builtin_va && builtin_n > 0) {
        int cp = builtin_n > CL_CONF_VA_MAX ? CL_CONF_VA_MAX : builtin_n;
        memcpy(out->va_rects, builtin_va, (size_t)cp * sizeof(out->va_rects[0]));
        out->va_n = cp;
    }

    const char *used = NULL;
    FILE *f = cl_conf_open_first(paths, npaths, 1, &used);
    if (!f) return 0;

    char line[CL_CONF_LINE_MAX];
    int own = 0;
    while (cl_conf_fgets_line(f, line, sizeof(line), &out->line_truncated)) {
        char *l = cl_conf_ltrim(line);
        if (*l == '\0' || *l == '#') continue;
        const char *v;
        int iv;
        if ((v = cl_conf_match_kv(l, "va")) != NULL && sscanf(v, "%d", &iv) == 1) {
            out->va = iv;
        } else if ((v = cl_conf_match_kv(l, "tall")) != NULL && sscanf(v, "%d", &iv) == 1) {
            out->tall = iv;
        } else if ((v = cl_conf_match_kv(l, "ui")) != NULL && sscanf(v, "%d", &iv) == 1) {
            out->ui = iv;
        } else if ((v = cl_conf_match_kv(l, "wide")) != NULL && sscanf(v, "%d", &iv) == 1) {
            out->wide = iv;
        } else if ((v = cl_conf_match_kv(l, "area")) != NULL) {
            int a[4];
            if (sscanf(v, "%d , %d , %d , %d", &a[0], &a[1], &a[2], &a[3]) == 4) {
                if (!own) { own = 1; out->va_n = 0; }
                if (out->va_n < CL_CONF_VA_MAX) {
                    memcpy(out->va_rects[out->va_n], a, sizeof(a));
                    out->va_n++;
                }
            }
        }
    }
    fclose(f);

    if (out->va < 0 || out->va >= out->va_n) out->va = 0;
    if (out->tall < 640 || out->tall > 1080) out->tall = 640;
    out->tall &= ~15;
    if (out->wide < 1920 || out->wide > 2880) out->wide = 1920;
    out->wide &= ~15;
    if (out->ui >= ui_n) out->ui = -1;
    out->loaded_path = used;
    return 1;
}

#endif /* CL_CONF_PARSE_H */
