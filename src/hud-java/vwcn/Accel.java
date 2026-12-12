/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

/**
 * 0-100 km/h 加速计时与单趟行程峰值统计（功率、扭矩、合成 G 值）。
 *
 * 由车速高频回调（8~10 Hz）驱动；为了兼顾毫秒级插值精度与免疫冷启动 1970->GPS 墙钟跳变，
 * 当相邻两帧时间间隔为负或超过 2 秒时自动重置计时与保持窗口。
 */
final class Accel {
    static final float START = 0.5f, TARGET = 100f, GIVE_UP_DROP = 3f;
    static final long GIVE_UP_MS = 30000L;
    static final long MAX_STEP_MS = 2000L;

    volatile float last = Float.NaN;      // 最近一次 0-100 成绩（秒）
    volatile float best = Float.NaN;      // 本趟最佳 0-100 成绩（秒）
    volatile float running = Float.NaN;   // 正在计时的已用秒数
    volatile float pMax = Float.NaN, gMax = Float.NaN;
    volatile int tqMax = Integer.MIN_VALUE;

    private boolean armed, run;
    private long tStart, tPrev = -1L, tStill, tFirst;
    private float vPrev, vPeak, vFirst;
    private int nMoving;

    void speed(long t, float v) {
        if (Float.isNaN(v) || v < 0f) return;
        // 检测墙钟跳变（如 1970 -> GPS 校时），防止插值溢出或负耗时
        if (tPrev >= 0L && (t < tPrev || (t - tPrev) > MAX_STEP_MS)) {
            run = false;
            running = Float.NaN;
            armed = (v < START);
            tPrev = t;
            vPrev = v;
            pN = 0;
            qN = 0;
            return;
        }
        if (v < START) {
            armed = true;
            if (run) { run = false; running = Float.NaN; }
        } else if (armed && !run && tPrev >= 0L && vPrev < START && v > vPrev) {
            tStart = tPrev + (long) ((START - vPrev) / (v - vPrev) * (t - tPrev));
            tStill = tPrev;
            tFirst = t;
            vFirst = v;
            nMoving = 1;
            run = true;
            armed = false;
            vPeak = v;
        }
        if (run) {
            if (v >= TARGET && vPrev < TARGET && v > vPrev) {
                long tc = tPrev + (long) ((TARGET - vPrev) / (v - vPrev) * (t - tPrev));
                float r = (tc - tStart) / 1000f;
                if (r > 1.0f && r <= 35.0f) {
                    last = r;
                    if (Float.isNaN(best) || r < best) best = r;
                    Log.log("dash: 0-100 " + r + " s (best " + best + ")");
                }
                run = false;
                running = Float.NaN;
            } else if (v < vPeak - GIVE_UP_DROP || t - tStart > GIVE_UP_MS) {
                run = false;
                running = Float.NaN;
            } else {
                if (t > tFirst && nMoving++ == 1 && v > vFirst) {
                    long est = tFirst - (long) (vFirst * (t - tFirst) / (v - vFirst));
                    tStart = est < tStill - 1000L ? tStill - 1000L : (est > tFirst ? tFirst : est);
                }
                if (v > vPeak) vPeak = v;
                running = (t - tStart) / 1000f;
            }
        }
        tPrev = t;
        vPrev = v;
    }

    static final long HOLD_MS = 300L;
    private final long[] pT = new long[16], qT = new long[16];
    private final float[] pV = new float[16], qV = new float[16];
    private int pN, qN;

    void power(long t, float kw) {
        if (Float.isNaN(kw) || kw < 0f || kw >= 600f) return;
        pN = push(pT, pV, pN, t, kw);
        float h = held(pT, pV, pN, t);
        if (!Float.isNaN(h) && (Float.isNaN(pMax) || h > pMax)) pMax = h;
    }

    void torque(long t, int nm) {
        if (nm <= 0 || nm >= 1500) return;
        qN = push(qT, qV, qN, t, nm);
        float h = held(qT, qV, qN, t);
        if (!Float.isNaN(h) && (int) h > tqMax) tqMax = (int) h;
    }

    private static int push(long[] ts, float[] vs, int n, long t, float v) {
        if (n > 0 && (t < ts[n - 1] || (t - ts[n - 1]) > MAX_STEP_MS)) {
            n = 0;
        }
        if (n == ts.length) {
            System.arraycopy(ts, 1, ts, 0, n - 1);
            System.arraycopy(vs, 1, vs, 0, n - 1);
            n--;
        }
        ts[n] = t;
        vs[n] = v;
        return n + 1;
    }

    private static float held(long[] ts, float[] vs, int n, long now) {
        float m = Float.NaN;
        for (int i = n - 1; i >= 0; i--) {
            if (Float.isNaN(m) || vs[i] < m) m = vs[i];
            if (now - ts[i] >= HOLD_MS) return m;
        }
        return Float.NaN;
    }

    void g(float gx, float gy) {
        if (Float.isNaN(gx) || Float.isNaN(gy)) return;
        float g = (float) Math.sqrt(gx * gx + gy * gy);
        if (g < 2.5f && (Float.isNaN(gMax) || g > gMax)) gMax = g;
    }
}
