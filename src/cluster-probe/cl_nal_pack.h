/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 *
 * cl_nal_pack.h — cl_probe.c 共享安全动态扩容与 AVCC -> Annex-B 拆包拼装核心
 *
 * 独立为纯 C 内联头文件，同时被生产代码 (src/cluster-probe/cl_probe.c) 与
 * 宿主 ASan+UBSan 回归单测 (tools/tests/test_glitch_fixes.c) 直接编译执行，杜绝测试与生产逻辑脱节。
 */
#ifndef CL_NAL_PACK_H
#define CL_NAL_PACK_H

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define CL_NAL_MAX_BUF (16u << 20)

/* 安全动态扩容缓冲：realloc 失败时保留原指针不覆写，绝不空指针崩掉宿主进程 dio_manager */
static inline int cl_buf_grow(uint8_t **ptr, size_t *cap, size_t need) {
    if (need == 0u) return 0;
    if (need > CL_NAL_MAX_BUF) return -1;
    if (need <= *cap && *ptr) return 0;
    size_t ncap = (*cap > 0u) ? *cap : 4096u;
    while (ncap < need) {
        if (ncap >= CL_NAL_MAX_BUF) {
            ncap = need;
            break;
        }
        ncap = (ncap < (1u << 20)) ? (ncap * 2u) : (ncap + (512u << 10));
        if (ncap > CL_NAL_MAX_BUF) ncap = CL_NAL_MAX_BUF;
    }
    uint8_t *np = (uint8_t *)realloc(*ptr, ncap);
    if (!np) return -1;
    *ptr = np;
    *cap = ncap;
    return 0;
}

/* 将 AVCC 长度前缀明文载荷安全转换为 Annex-B：
 * - 头部预留 psn 字节供 IDR 帧原地填入 SPS/PPS 单次原子写入 SHM；
 * - 所有边界均使用无溢出减法（n - p 及剩余上限），彻底杜绝 32 位 ARM 上 L=0xFFFFFFFC 等畸形长度加法回绕堆越界；
 * - 循环内逐 NAL 动态扩容，防 lensz < 4 起始码膨胀越界；尾部自动追加 au_tail。 */
static inline int cl_avcc_to_annexb(const uint8_t *pt, size_t n, int lensz,
                                    size_t psn, const uint8_t *au_tail, size_t au_tail_len,
                                    uint8_t **ab, size_t *abcap,
                                    size_t *out_w, int *out_isidr, size_t *out_pos) {
    static const uint8_t sc[4] = { 0, 0, 0, 1 };
    size_t p = 0u;
    size_t w = psn;
    int isidr = 0;
    int good = (pt != NULL && ab != NULL && abcap != NULL &&
                lensz >= 1 && lensz <= 4 &&
                n >= (size_t)lensz &&
                psn <= CL_NAL_MAX_BUF &&
                au_tail_len <= 64u) ? 1 : 0;

    if (good) {
        size_t init_need = (psn + au_tail_len + 64u <= CL_NAL_MAX_BUF &&
                            n <= CL_NAL_MAX_BUF - psn - au_tail_len - 64u)
                               ? (psn + n + au_tail_len + 64u)
                               : CL_NAL_MAX_BUF;
        if (cl_buf_grow(ab, abcap, init_need) != 0) good = 0;
    }

    while (good && p <= n && (n - p) >= (size_t)lensz) {
        uint32_t L = 0u;
        for (int i = 0; i < lensz; i++) {
            L = (L << 8) | (uint32_t)pt[p + (size_t)i];
        }
        p += (size_t)lensz;
        /* 必须使用无溢出减法判界，杜绝 32 位 ARM 上 p + L 回绕绕过检查 */
        if (L == 0u || (size_t)L > (n - p)) {
            good = 0;
            break;
        }
        if ((pt[p] & 0x1fu) == 5u) isidr = 1;
        /* 同步防止 w + 4 + L + au_tail_len 发生 32 位无符号加法回绕 */
        if ((size_t)L > CL_NAL_MAX_BUF - 4u - au_tail_len ||
            w > CL_NAL_MAX_BUF - 4u - au_tail_len - (size_t)L) {
            good = 0;
            break;
        }
        size_t need = w + 4u + (size_t)L + au_tail_len;
        if (cl_buf_grow(ab, abcap, need) != 0) {
            good = 0;
            break;
        }
        memcpy(*ab + w, sc, 4u);
        memcpy(*ab + w + 4u, pt + p, (size_t)L);
        w += 4u + (size_t)L;
        p += (size_t)L;
    }

    if (good && (p != n || w == psn)) good = 0;

    if (good && au_tail && au_tail_len > 0u) {
        if (w > CL_NAL_MAX_BUF - au_tail_len || cl_buf_grow(ab, abcap, w + au_tail_len) != 0) {
            good = 0;
        } else {
            memcpy(*ab + w, au_tail, au_tail_len);
            w += au_tail_len;
        }
    }

    if (out_w) *out_w = w;
    if (out_isidr) *out_isidr = isidr;
    if (out_pos) *out_pos = p;
    return good;
}

#endif /* CL_NAL_PACK_H */
