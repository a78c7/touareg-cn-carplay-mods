/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

/**
 * 单调 100ms 时钟与统一高频 I/O 节拍线程（vwcn-io）。
 *
 * 免疫车机冷启动 1970 -> GPS 授时 +56 年墙钟跳变：
 * 所有业务消抖、冷却、超时均基于 ticks * 100L，绝不依赖 System.currentTimeMillis()。
 * 同时承载非阻塞、微秒级的 100ms 周期任务（日志批量落盘、Dash/Media UDP 推送、
 * NavZoom 按键结算、TurnAssist360 状态机评估），严禁在本线程执行阻塞 sleep 或 Flash stat()。
 */
final class MonoTick implements Runnable {
    static volatile long ticks = 1L; // 从 1 起步，确保 nowMs() 恒大于 0，便于 0 表示“未记录”
    static volatile boolean stop;
    private static Thread ioThread;

    private MonoTick() {}

    /** 返回单调递增毫秒值（步进 100ms，恒 >= 100L）。 */
    static long nowMs() {
        return ticks * 100L;
    }

    static synchronized void start() {
        if (ioThread != null && ioThread.isAlive()) return;
        stop = false;
        Log.setAsyncMode(true);
        ioThread = new Thread(new MonoTick(), "vwcn-io");
        ioThread.setDaemon(true);
        ioThread.start();
    }

    static synchronized void stopThread() {
        stop = true;
        Thread t = ioThread;
        if (t != null) t.interrupt();
        ioThread = null;
    }

    public void run() {
        while (!stop) {
            try {
                Thread.sleep(100L);
            } catch (InterruptedException e) {
                if (stop) break;
            }
            ticks++;
            long now = ticks * 100L;

            try { Dash.tick100ms(now); } catch (Throwable t) { Log.log("io dash err: " + t); }
            try { MediaBridge.flushIfDirty(now); } catch (Throwable t) { Log.log("io media err: " + t); }
            try { NavZoom.tick100ms(now); } catch (Throwable t) { Log.log("io zoom err: " + t); }
            try { TurnAssist360.tick100ms(now); } catch (Throwable t) { Log.log("io turn360 err: " + t); }
            try { Log.flushBatch(); } catch (Throwable t) { }
        }
        try { MediaBridge.flushIfDirty(nowMs()); } catch (Throwable t) { }
        Log.setAsyncMode(false);
        Log.flushNow();
    }
}
