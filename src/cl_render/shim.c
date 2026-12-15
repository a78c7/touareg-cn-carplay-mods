/*
 * SPDX-License-Identifier: CC-BY-NC-SA-4.0
 * Derived from fifthBro/mh2p-cluster; licensed under CC BY-NC-SA 4.0
 * (https://creativecommons.org/licenses/by-nc-sa/4.0/).
 */

/* cl_render 公共 ARM EABI 辅助函数与 QuickJS 桩：直接复用 src/common/aeabi_shim.h */
#define AEABI_SHIM_WITH_FLOAT 1
#define AEABI_SHIM_WITH_MALLOC_USABLE 1
#include "aeabi_shim.h"

/* Apple clang may lower variable 64-bit shifts in QuickJS to these calls.
 * Use 32-bit halves to avoid recursively calling the same helper on ARM. */
typedef union { uint64_t u; struct { uint32_t lo, hi; } w; } shift64le;
__attribute__((visibility("hidden")))
uint64_t __aeabi_llsl(uint64_t v, unsigned n) {
    shift64le x = {v}, y = {0};
    if (!n) return v;
    if (n < 32) {
        y.w.lo = x.w.lo << n;
        y.w.hi = (x.w.hi << n) | (x.w.lo >> (32 - n));
    } else if (n < 64) y.w.hi = x.w.lo << (n - 32);
    return y.u;
}
__attribute__((visibility("hidden")))
uint64_t __aeabi_llsr(uint64_t v, unsigned n) {
    shift64le x = {v}, y = {0};
    if (!n) return v;
    if (n < 32) {
        y.w.hi = x.w.hi >> n;
        y.w.lo = (x.w.lo >> n) | (x.w.hi << (32 - n));
    } else if (n < 64) y.w.lo = x.w.hi >> (n - 32);
    return y.u;
}
