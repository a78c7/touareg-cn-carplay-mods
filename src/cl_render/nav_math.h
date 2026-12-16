/*
 * nav_math.h — 纯 C99 / IEEE-754 O(1) 数学原语（零 libm 私有符号、零 while 死循环、零 UB）
 *
 * 供 navbox.c / dash.c / v23_gles.c / v23_offroad.h 与宿主机 ASan+UBSan 单测共同直接包含：
 *   - 避免 QNX 6.5/6.6 libm 引入 _FSin / _LDclass / __assert 等缺失符号；
 *   - 彻底消除 nav_sinf / nav_cosf / nav_fmod / 环岛圆弧 / 车道角归一化中的浮点或整型 while 死循环；
 *   - 对 NaN / ±Inf / 超大比值输入安全返回有限值，杜绝渲染线程卡死与 float-cast-overflow UB。
 *
 * SPDX-License-Identifier: CC-BY-NC-SA-4.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Derived from fifthBro/mh2p-cluster; licensed under CC BY-NC-SA 4.0
 * (see docs/licenses/CC-BY-NC-SA-4.0.md and docs/licenses/THIRD_PARTY_NOTICES.md)
 * FREE & OPEN SOURCE — STRICTLY PROHIBITED FOR COMMERCIAL SALE.
 */
#ifndef NAV_MATH_H
#define NAV_MATH_H

#include <stdint.h>

static inline int nav_isfinite_d(double x) {
    union { double d; uint64_t u; } v;
    v.d = x;
    return ((v.u & 0x7ff0000000000000ULL) != 0x7ff0000000000000ULL);
}

static inline int nav_isfinite_f(float x) {
    union { float f; uint32_t u; } v;
    v.f = x;
    return ((v.u & 0x7f800000U) != 0x7f800000U);
}

static inline double nav_fabs(double x) { return x < 0.0 ? -x : x; }
static inline float nav_fabsf(float x)  { return x < 0.0f ? -x : x; }

/* 纯 IEEE-754 位截断向零取整（零 libm 依赖、零 int64 溢出 UB） */
static inline double nav_trunc_d(double x) {
    union { double d; uint64_t u; } v;
    v.d = x;
    int exp = (int)((v.u >> 52) & 0x7FFU) - 1023;
    if (exp < 0) {
        v.u &= 0x8000000000000000ULL;
        return v.d;
    }
    if (exp >= 52) {
        return x;
    }
    uint64_t frac_mask = (1ULL << (52 - exp)) - 1ULL;
    v.u &= ~frac_mask;
    return v.d;
}

static inline double nav_floor_d(double x) {
    if (!nav_isfinite_d(x)) return x;
    double t = nav_trunc_d(x);
    return (x < t) ? (t - 1.0) : t;
}

static inline int nav_ifloor(double x) {
    if (!nav_isfinite_d(x)) return 0;
    if (x >= 2147483647.0) return 2147483647;
    if (x <= -2147483648.0) return -2147483647 - 1;
    int i = (int)x;
    return (x < (double)i) ? (i - 1) : i;
}

static inline int nav_iceil(double x) {
    if (!nav_isfinite_d(x)) return 0;
    if (x >= 2147483647.0) return 2147483647;
    if (x <= -2147483648.0) return -2147483647 - 1;
    int i = (int)x;
    return (x > (double)i) ? (i + 1) : i;
}

static inline double nav_sqrt(double x) {
    if (!nav_isfinite_d(x) || x <= 0.0) return 0.0;
    double scale = 1.0;
    if (x < 2.2250738585072014e-308) {
        x *= 1.0e100;
        scale = 1.0e-50;
    }
    /* 初始估计 + 6 次牛顿迭代，双精度全位精确 */
    union { double d; uint64_t u; } v;
    v.d = x;
    v.u = (v.u >> 1) + 0x1ff8000000000000ULL;
    double g = v.d;
    for (int i = 0; i < 6; i++) g = 0.5 * (g + x / g);
    return nav_isfinite_d(g) ? (g * scale) : 0.0;
}

static inline float nav_sqrtf(float x) {
    if (!nav_isfinite_f(x) || x <= 0.0f) return 0.0f;
    float scale = 1.0f;
    if (x < 1.17549435e-38f) {
        x *= 1.0e20f;
        scale = 1.0e-10f;
    }
    union { float f; uint32_t u; } v;
    v.f = x;
    v.u = (v.u >> 1) + 0x1fc00000U;
    float g = v.f;
    for (int i = 0; i < 4; i++) g = 0.5f * (g + x / g);
    return nav_isfinite_f(g) ? (g * scale) : 0.0f;
}

/* 常数时间 O(1) 浮点取模：先拦截 NaN/Inf/零除数，避免 (int)q 溢出 UB 与 |r|>=|y| */
static inline double nav_fmod(double x, double y) {
    if (!nav_isfinite_d(x) || !nav_isfinite_d(y) || y == 0.0) return 0.0;
    double ay = nav_fabs(y);
    double ax = nav_fabs(x);
    if (ax < ay) return x;
    double q = x / y;
    if (!nav_isfinite_d(q) || nav_fabs(q) >= 4503599627370496.0) return 0.0;
    double r = x - nav_trunc_d(q) * y;
    if (nav_fabs(r) >= ay) {
        double q2 = r / y;
        if (nav_isfinite_d(q2) && nav_fabs(q2) < 4503599627370496.0) {
            r -= nav_trunc_d(q2) * y;
        }
        if (nav_fabs(r) >= ay) r = 0.0;
    }
    return nav_isfinite_d(r) ? r : 0.0;
}

static inline float nav_sin_reduce_d(double xd) {
    const double PI      = 3.14159265358979323846;
    const double TWO_PI  = 6.28318530717958647692;
    const double HALF_PI = 1.57079632679489661923;
    if (!nav_isfinite_d(xd)) return 0.0f;
    double k = nav_floor_d((xd + PI) / TWO_PI);
    if (!nav_isfinite_d(k) || nav_fabs(k) >= 4503599627370496.0) return 0.0f;
    xd -= k * TWO_PI;
    if (xd > PI)       xd -= TWO_PI;
    else if (xd < -PI) xd += TWO_PI;
    if (xd > PI || xd < -PI) xd = 0.0;
    if (xd > HALF_PI)       xd = PI - xd;
    else if (xd < -HALF_PI) xd = -PI - xd;
    double x2 = xd * xd;
    double res = xd * (1.0 - x2 * ((1.0 / 6.0) - x2 * ((1.0 / 120.0) - x2 * ((1.0 / 5040.0)
                 - x2 * ((1.0 / 362880.0) - x2 * (1.0 / 39916800.0))))));
    return nav_isfinite_d(res) ? (float)res : 0.0f;
}

static inline float nav_sinf(float x) {
    if (!nav_isfinite_f(x)) return 0.0f;
    return nav_sin_reduce_d((double)x);
}

static inline float nav_cosf(float x) {
    if (!nav_isfinite_f(x)) return 0.0f;
    return nav_sin_reduce_d((double)x + 1.57079632679489661923);
}

static inline float nav_atan2f(float y, float x) {
    if (!nav_isfinite_f(y) || !nav_isfinite_f(x)) return 0.0f;
    const float PI = 3.14159265f, HALF_PI = 1.57079633f;
    if (x == 0.0f) return y > 0.0f ? HALF_PI : (y < 0.0f ? -HALF_PI : 0.0f);
    float ax = nav_fabsf(x), ay = nav_fabsf(y);
    float z, r;
    if (ax >= ay) {
        z = ay / ax;
        r = z / (1.0f + 0.28125f * z * z);
    } else {
        z = ax / ay;
        r = HALF_PI - z / (1.0f + 0.28125f * z * z);
    }
    if (x < 0.0f) r = PI - r;
    return y < 0.0f ? -r : r;
}

/* 环岛圆弧起止角 O(1) 归一化（零 while 循环，防异常 exit_angle 卡死） */
static inline void nav_roundabout_arc_bounds(float ex_ang, int driving_side, float *a0_out, float *a1_out) {
    const double PI     = 3.14159265358979323846;
    const double TWO_PI = 6.28318530717958647692;
    const double ent    = PI * 0.5;
    double ex = nav_isfinite_f(ex_ang) ? (double)ex_ang : -ent;
    if (!driving_side) {
        double diff = nav_fmod(ent - ex, TWO_PI);
        if (diff <= 0.0) diff += TWO_PI;
        if (diff < 0.35) diff = 0.8;
        *a0_out = (float)(ent - diff);
        *a1_out = (float)ent;
    } else {
        double diff = nav_fmod(ex - ent, TWO_PI);
        if (diff <= 0.0) diff += TWO_PI;
        if (diff < 0.35) diff = 0.8;
        *a0_out = (float)ent;
        *a1_out = (float)(ent + diff);
    }
}

/* 车道指引（0x5204）单条车道箭头角度 O(1) 归桶（零 while 循环，兼容 INT_MIN/INT_MAX） */
static inline int nav_snap_lane_bucket(int deg) {
    /* 返回 0:直行, 1:左前(-45), 2:左(-90), 3:左急(-135), 4:左掉头(-180),
     *      5:右前(+45), 6:右(+90), 7:右急(+135), 8:右掉头(+180) */
    int d = deg % 360;
    if (d > 180) d -= 360;
    else if (d < -180) d += 360;
    if (d >= -22 && d <= 22)   return 0;
    if (d >= -67 && d < -22)   return 1;
    if (d >= -112 && d < -67)  return 2;
    if (d >= -157 && d < -112) return 3;
    if (d < -157)              return 4;
    if (d > 22 && d <= 67)     return 5;
    if (d > 67 && d <= 112)    return 6;
    if (d > 112 && d <= 157)   return 7;
    return 4; /* 中国右行默认左掉头 */
}

#endif /* NAV_MATH_H */
