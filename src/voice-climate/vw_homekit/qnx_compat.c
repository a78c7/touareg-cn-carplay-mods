/* SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0 */
/*
 * qnx_compat.c - QNX 6.6 ARMv7 clang 交叉编译所需的 __aeabi_* 辅助函数
 * 使用逐字节循环，禁止调用 memcpy/memset，防止 clang 尾调用自递归死循环。
 */
#include <stddef.h>
#include <stdint.h>

void __aeabi_memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
}

void __aeabi_memcpy4(void *dst, const void *src, size_t n) {
    __aeabi_memcpy(dst, src, n);
}

void __aeabi_memcpy8(void *dst, const void *src, size_t n) {
    __aeabi_memcpy(dst, src, n);
}

void __aeabi_memmove(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else if (d > s) {
        d += n;
        s += n;
        while (n--) *--d = *--s;
    }
}

void __aeabi_memmove4(void *dst, const void *src, size_t n) {
    __aeabi_memmove(dst, src, n);
}

void __aeabi_memset(void *dst, size_t n, int c) {
    uint8_t *d = (uint8_t *)dst;
    uint8_t v = (uint8_t)c;
    while (n--) *d++ = v;
}

void __aeabi_memset4(void *dst, size_t n, int c) {
    __aeabi_memset(dst, n, c);
}

void __aeabi_memset8(void *dst, size_t n, int c) {
    __aeabi_memset(dst, n, c);
}

void __aeabi_memclr(void *dst, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    while (n--) *d++ = 0;
}

void __aeabi_memclr4(void *dst, size_t n) {
    __aeabi_memclr(dst, n);
}

void __aeabi_memclr8(void *dst, size_t n) {
    __aeabi_memclr(dst, n);
}
