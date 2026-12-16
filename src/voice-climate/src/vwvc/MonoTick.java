// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
package vwvc;

/**
 * 途锐语音控车单调时钟（纯 Java 1.4 / IBM J9 Foundation Profile 1.1 兼容，零 System.nanoTime() 依赖）。
 *
 * 免疫车机冷启动 1970-01-01 -> GPS/4G 授时 2026（+56 年）墙钟前跳，以及 NTP/RTC 校时回拨：
 *   1. 起始基线为 INITIAL_MS (86,400,000 ms)，确保有效时间戳恒 > 0，保留 0 作为“未记录”哨兵；
 *   2. 后台轻量 100ms 守护节拍线程周期采样墙钟增量，正常区间按真实毫秒推进，遇回拨 (<0) 或异常大跳变 (>5000ms)
 *      时按节拍步长/钳位平滑过渡，保证单调不回退且不因 +56 年跳时误判数据过期；
 *   3. 外部直接调用 ms() 时即时采样墙钟差值（回拨钳 0、大跳变钳 100ms），兼顾毫秒分辨率与全链路单调性。
 */
final class MonoTick implements Runnable {
    static final long INITIAL_MS = 86400000L;
    private static final long TICK_INTERVAL_MS = 100L;
    private static final long MAX_NORMAL_STEP_MS = 5000L;
    private static final long JUMP_CLAMP_MS = 100L;

    private static final Object LOCK = new Object();
    private static long lastWall = System.currentTimeMillis();
    private static long lastTickWall = lastWall;
    private static long monoMs = INITIAL_MS;
    private static volatile boolean stop = false;
    private static volatile Thread tickerThread = null;

    // 仅供离线单测确定性注入虚拟墙钟（生产环境恒为 null）
    static volatile long[] testWallClock = null;

    private MonoTick() {}

    private static long currentWall() {
        long[] hook = testWallClock;
        if (hook != null && hook.length > 0) return hook[0];
        return System.currentTimeMillis();
    }

    /** 返回单调递增毫秒值（恒 >= INITIAL_MS，绝不回退，免疫 1970->2026 跳时）。 */
    static long ms() {
        if (testWallClock == null && !stop && tickerThread == null) {
            start();
        }
        return sampleWall(currentWall(), 0L, false);
    }

    /** 与 vwcn.MonoTick.nowMs() 保持一致的别名。 */
    static long nowMs() {
        return ms();
    }

    /**
     * 核心单调采样逻辑：
     * - 正常推进 [0, MAX_NORMAL_STEP_MS]：按真实墙钟增量推进；
     * - 墙钟回拨 (delta < 0)：绝不回退，外部采样增 0，100ms 节拍线程按 TICK_INTERVAL_MS 推进防死锁；
     * - 异常前跳 (delta > MAX_NORMAL_STEP_MS，如 1970->2026)：钳位至 JUMP_CLAMP_MS，并重置墙钟基线。
     */
    static long sampleWall(long wallNow, long fallbackOnAnomalyMs, boolean fromTicker) {
        synchronized (LOCK) {
            long delta = wallNow - lastWall;
            lastWall = wallNow;
            if (delta < 0L) {
                monoMs += fallbackOnAnomalyMs;
            } else if (delta > MAX_NORMAL_STEP_MS) {
                monoMs += (fallbackOnAnomalyMs > 0L ? fallbackOnAnomalyMs : JUMP_CLAMP_MS);
            } else if (fromTicker && delta == 0L && wallNow == lastTickWall) {
                // 极端情况：系统墙钟彻底停走，仍按节拍推进 100ms 避免冷却/超时死锁
                monoMs += TICK_INTERVAL_MS;
            } else {
                monoMs += delta;
            }
            if (fromTicker) {
                lastTickWall = wallNow;
            }
            return monoMs;
        }
    }

    /** 仅供离线单测初始化确定性基线（需先设置 testWallClock）。 */
    static void resetForTest(long wallBase, long monoBase) {
        synchronized (LOCK) {
            lastWall = wallBase;
            lastTickWall = wallBase;
            monoMs = (monoBase > 0L) ? monoBase : INITIAL_MS;
        }
    }

    /** 仅供离线单测推进单调与虚拟墙钟（不触发大跳变钳位）。 */
    static void advanceForTest(long deltaMs) {
        if (deltaMs <= 0L) return;
        synchronized (LOCK) {
            long[] hook = testWallClock;
            if (hook != null && hook.length > 0) {
                hook[0] += deltaMs;
                lastWall = hook[0];
                lastTickWall = hook[0];
            }
            monoMs += deltaMs;
        }
    }

    /** 仅供离线单测退出虚拟墙钟模式后同步真实墙钟基线。 */
    static void clearTestWallClock() {
        synchronized (LOCK) {
            testWallClock = null;
            long now = System.currentTimeMillis();
            lastWall = now;
            lastTickWall = now;
        }
    }

    static synchronized void start() {
        if (tickerThread != null && tickerThread.isAlive()) return;
        stop = false;
        synchronized (LOCK) {
            long now = currentWall();
            lastWall = now;
            lastTickWall = now;
        }
        tickerThread = new Thread(new MonoTick(), "vwvc-mono");
        tickerThread.setDaemon(true);
        tickerThread.start();
    }

    static synchronized void stopThread() {
        stop = true;
        Thread t = tickerThread;
        if (t != null) t.interrupt();
        tickerThread = null;
    }

    public void run() {
        while (!stop) {
            try {
                Thread.sleep(TICK_INTERVAL_MS);
            } catch (InterruptedException e) {
                if (stop) break;
            }
            if (stop) break;
            if (testWallClock != null) continue;
            sampleWall(System.currentTimeMillis(), TICK_INTERVAL_MS, true);
        }
    }
}
