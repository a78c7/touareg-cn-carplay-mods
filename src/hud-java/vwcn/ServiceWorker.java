/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

/**
 * 统一后台服务守护与异步动作执行线程（vwcn-svc）。
 *
 * 将原分散的多个独立线程收敛为 1 条清晰守护线程，同时承接所有需避免阻塞
 * DSI 回调与 vwcn-io 节拍的异步动作与 Flash 配置缓存刷新：
 *   - PopupFilter（开机即刻挂接，挂上后每 2s 刷新开关并复查）
 *   - 统一 2s Flash 配置缓存刷新（NavZoom / SiriShort / AutoStartStop / TurnAssist360）
 *   - Dash 订阅管理（开机 >= 8s，每 1s）
 *   - AutoStartStop / TurnAssist360 / SiriShort 生命周期与异步执行（开机 >= 9s）
 *   - MediaBridge 生命周期看门狗（开机 >= 15s，每 1s）
 *   - RGGate 动态代理挂载（开机 >= 30s，每 5s 直至挂妥）
 *
 * 支持 notifyNow() 立即唤醒执行 SiriShort / TurnAssist360 动作，绝不再动态 new Thread。
 */
final class ServiceWorker implements Runnable {
    private static final Object WAKE_LOCK = new Object();
    private static volatile boolean stop;
    private static volatile boolean woke;
    private static Thread workerThread;

    private ServiceWorker() {}

    static synchronized void start() {
        if (workerThread != null && workerThread.isAlive()) return;
        stop = false;
        woke = false;
        workerThread = new Thread(new ServiceWorker(), "vwcn-svc");
        workerThread.setDaemon(true);
        workerThread.start();
    }

    static synchronized void stopThread() {
        stop = true;
        notifyNow();
        Thread t = workerThread;
        if (t != null) t.interrupt();
        workerThread = null;
    }

    /** 由 SiriShort / TurnAssist360 在入队异步动作时调用，立即唤醒工作线程执行。 */
    static void notifyNow() {
        synchronized (WAKE_LOCK) {
            woke = true;
            WAKE_LOCK.notifyAll();
        }
    }

    public void run() {
        boolean popupHooked = false;
        long lastPopupMs = 0L;
        long lastCfgMs = 0L;
        long last1sMs = 0L;
        long last500msMs = 0L;

        // 启动初期立刻先刷新一次开关缓存并尝试首轮挂接弹窗过滤
        try { refreshAllConfigs(); } catch (Throwable ig) {}

        while (!stop) {
            long now = MonoTick.nowMs();

            // 1. 最高优先级：立即响应异步动作（Siri 触发 / 360 泊车拉起或关闭 / 8080 清零原车累计 BC2 / CarPlay 音频 BAP）
            try { SiriShort.executePendingAction(); } catch (Throwable t) { Log.log("svc siri act err: " + t); }
            try { TurnAssist360.executePendingAction(); } catch (Throwable t) { Log.log("svc turn360 act err: " + t); }
            try { Dash.pollResetRequest(); } catch (Throwable t) { Log.log("svc bc2 reset err: " + t); }
            try { AudioBapBridge.poll(); } catch (Throwable t) { Log.log("svc audiobap err: " + t); }

            // 2. 弹窗过滤挂接守护（未挂接前每 500ms，挂接后每 2s 巡检）
            long popupInterval = popupHooked ? 2000L : 500L;
            if (lastPopupMs == 0L || (now - lastPopupMs) >= popupInterval) {
                lastPopupMs = now;
                try {
                    popupHooked = PopupFilter.poll();
                } catch (Throwable t) {
                    Log.log("svc popup err: " + t);
                }
            }

            // 3. 每 2s 统一刷新各模块 Flash 配置开关缓存（隔离 Flash stat 远离回调与 vwcn-io）
            if (lastCfgMs == 0L || (now - lastCfgMs) >= 2000L) {
                lastCfgMs = now;
                try { refreshAllConfigs(); } catch (Throwable t) { Log.log("svc cfg err: " + t); }
            }

            // 4. 每 500ms 推进对时序敏感的新能力服务（AutoStartStop 1.5s/2.0s 与 TurnAssist360 泊车态轮询）
            if (now >= 9000L && (last500msMs == 0L || (now - last500msMs) >= 500L)) {
                last500msMs = now;
                try { AutoStartStop.poll(now); } catch (Throwable t) { Log.log("svc autoss err: " + t); }
                try { TurnAssist360.pollService(now); } catch (Throwable t) { Log.log("svc turn360 err: " + t); }
            }

            // 5. 每 1s 推进常规 DSI 生命周期
            if (last1sMs == 0L || (now - last1sMs) >= 1000L) {
                last1sMs = now;
                try { Bridge.reportHealth(now); } catch (Throwable t) { Log.log("svc hud health err: " + t); }
                if (now >= 8000L) {
                    try { Dash.pollService(now); } catch (Throwable t) { Log.log("svc dash err: " + t); }
                }
                if (now >= 9000L) {
                    try { SiriShort.pollService(); } catch (Throwable t) { Log.log("svc siri err: " + t); }
                }
                if (now >= 15000L) {
                    try { MediaBridge.poll1s(); } catch (Throwable t) { Log.log("svc media err: " + t); }
                }
                if (now >= 30000L) {
                    try { RGGate.poll(now); } catch (Throwable t) { Log.log("svc rggate err: " + t); }
                }
            }

            long waitMs = popupHooked ? 250L : 200L;
            synchronized (WAKE_LOCK) {
                if (!stop && !woke) {
                    try {
                        WAKE_LOCK.wait(waitMs);
                    } catch (InterruptedException ie) {
                        if (stop) break;
                    }
                }
                woke = false;
            }
        }

        // 优雅收尾：依次还原全部挂钩、退订 DSI 并关闭 UDP Socket
        try { PopupFilter.restore(); } catch (Throwable ig) {}
        try { RGGate.restore(); } catch (Throwable ig) {}
        try { AudioBapBridge.shutdown(); } catch (Throwable ig) {}
        try { AutoStartStop.unsubscribe(); } catch (Throwable ig) {}
        try { TurnAssist360.unsubscribe(); } catch (Throwable ig) {}
        try { SiriShort.shutdown(); } catch (Throwable ig) {}
        try { MediaBridge.shutdown(); } catch (Throwable ig) {}
        try { Dash.shutdown(); } catch (Throwable ig) {}
        try { UdpBridge.close(); } catch (Throwable ig) {}
        Log.log("svc: stopped cleanly");
    }

    private static void refreshAllConfigs() {
        NavZoom.refreshConfig();
        SiriShort.refreshConfig();
        AutoStartStop.refreshConfig();
        TurnAssist360.refreshConfig();
        AudioBapBridge.refreshConfig();
    }
}
