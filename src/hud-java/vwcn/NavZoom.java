/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import java.io.File;
import java.io.FileWriter;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;

/**
 * 动态代理包装 BAP NavigationService：方向盘按键极简交互（零开关、零三击等待、零地图缩放抢键）。
 *
 * 唯一默认交互规则：
 * 1. 方向盘上下键（▲/▼，increment/decrementZoomIndex）：
 *    - CarPlay 仪表/待机皮肤在位（Rebind.hold != null && !Rebind.overlayMode）：
 *      只要 v23 引擎在位（无论是否安装 my_theme.js，均内置常驻「越野仪表」皮肤槽），
 *      300ms 防抖直接切下/上一套皮肤（next / prev），并吞掉伴随的 deactivateAutozoom；
 *      未启 v23 时静默吞掉防干扰原车地图，不再做无用的 CarPlay 地图缩放；
 *    - 切回原车地图或原车地图透明叠加（overlayMode）时 100% 透传给原车地图缩放。
 * 2. 方向盘右侧 OK 键（activateAutozoom / deactivateAutozoom）：
 *    - 自动弹出的越野仪表显示中（/tmp/v23_offroad_shown 存在）：双击 OK 0 延迟退出越野仪表；
 *    - 其余 CarPlay 仪表在位（含手动上下键切入的「越野仪表」皮肤）：双击 OK 0 延迟直接在 CarPlay ↔ 原车地图间切换；
 *    - 完整保留 200ms 伴随过滤与 600ms 同向 BAP 重试过滤，全部计时走 MonoTick.nowMs()。
 */
final class NavZoom implements InvocationHandler {
    static final String V23_SELECT = "/tmp/v23_theme_select";
    static final String OFFROAD_SHOWN = "/tmp/v23_offroad_shown";
    static final String OFFROAD_DISMISS = "/tmp/offroad_dismiss";
    static final File V23_MODE = new File("/mnt/app/eso/bin/apps/cluster/v23_mode");
    static final File V23_MODE_TMP = new File("/tmp/v23_mode");
    static final File V23_FALLBACK = new File("/tmp/v23_fallback_v22");

    // 100ms MonoTick 步进下的安全时序窗口：
    // DEACT_DELAY_MS=200ms 确保跨越 1 个完整 100ms 周期，彻底过滤紧跟上下键到来的 deactivateAutozoom
    static final long DEACT_DELAY_MS = 200L;
    static final long DOUBLE_TAP_MAX_MS = 2000L;
    static final long MAP_COOLDOWN_MS = 2500L;
    static final long THEME_COOLDOWN_MS = 800L;
    static final long UD_THEME_DEBOUNCE_MS = 300L;

    static volatile NavZoom activeInstance;

    // 由 vwcn-svc 每 2s 刷新的 Flash 状态缓存，避免回调线程执行 Flash stat()
    private static volatile boolean cfgV23Flash;

    final Object delegate;
    private long lastUdThemeAt;
    static volatile boolean zoomPreferred;
    private static final File ZOOM_PREF = new File("/mnt/app/eso/bin/apps/cluster/keys_zoom");
    private int themeSeq;
    private int offroadDismissSeq;

    // 方向盘右侧 OK 键 0 延迟双击状态（受 this 锁保护）
    private long pendingDeactAt;
    private long lastOkTapAt;
    private int lastOkAct;
    private int okTapCount;
    private long cooldownUntil;

    private NavZoom(Object delegate) {
        this.delegate = delegate;
    }

    static Object wrap(Object delegate, Class navServiceIface) {
        NavZoom handler = new NavZoom(delegate);
        activeInstance = handler;
        refreshConfig();
        return Reflect.newProxy(navServiceIface, handler);
    }

    static void clearInstance() {
        activeInstance = null;
    }

    /** 由 vwcn-svc 周期刷新 /mnt/app 下的 Flash 状态缓存。 */
    static void refreshConfig() {
        cfgV23Flash = V23_MODE.exists();
        zoomPreferred = ZOOM_PREF.exists();
    }

    /** 仅当 CarPlay 仪表/待机皮肤在位时接管上下键；原车地图及透明叠加（overlayMode）必须原样透传给原车地图。 */
    private static boolean isCarPlayHeld() {
        return Rebind.hold != null && !Rebind.overlayMode;
    }

    private static boolean isV23Active() {
        return isCarPlayHeld()
            && (cfgV23Flash || V23_MODE_TMP.exists())
            && !V23_FALLBACK.exists();
    }

    private synchronized void onZoomKeyNative() {
        pendingDeactAt = 0L;
    }

    private void resetOkState() {
        okTapCount = 0;
        lastOkTapAt = 0L;
        lastOkAct = 0;
    }

    private void fireOffroadDismiss(String reason) {
        int curSeq;
        synchronized (this) {
            curSeq = ++offroadDismissSeq;
        }
        FileWriter fw = null;
        try {
            fw = new FileWriter(OFFROAD_DISMISS, false);
            fw.write("1 #" + curSeq + "\n");
            fw.close();
            fw = null;
            Log.log("switch: " + reason + " -> dismiss offroad dashboard #" + curSeq);
        } catch (Throwable t) {
            Log.log("switch: write " + OFFROAD_DISMISS + " failed: " + t);
        } finally {
            if (fw != null) {
                try { fw.close(); } catch (Throwable ig) {}
            }
        }
    }

    private void fireV23ThemeStep(String dir, String reason) {
        int curSeq;
        synchronized (this) {
            curSeq = ++themeSeq;
        }
        FileWriter fw = null;
        try {
            fw = new FileWriter(V23_SELECT, false);
            fw.write(dir + " #" + curSeq + "\n");
            fw.close();
            fw = null;
            Log.log("switch: " + reason + " -> v23 " + dir + " theme #" + curSeq);
        } catch (Throwable t) {
            Log.log("switch: write " + V23_SELECT + " failed: " + t);
        } finally {
            if (fw != null) {
                try { fw.close(); } catch (Throwable ig) {}
            }
        }
    }

    /** 方向盘上下键（▲/▼）直接切皮肤（默认切皮肤，可选缩放地图；300ms 防抖并吞掉伴随的 deactivateAutozoom）。 */
    private void handleClusterUpDownKey(int step) {
        long now = MonoTick.nowMs();
        boolean fire = false;
        synchronized (this) {
            pendingDeactAt = 0L; // 吞掉按完上下键后原车紧跟的 deactivateAutozoom，绝不误计 OK 按键
            if ((isV23Active() || zoomPreferred)
                && (lastUdThemeAt == 0L || (now - lastUdThemeAt) >= UD_THEME_DEBOUNCE_MS)) {
                lastUdThemeAt = now;
                fire = true;
            }
        }
        if (fire) {
            if (zoomPreferred && !Rebind.idleMode && !new File(OFFROAD_SHOWN).exists()) {
                // 仅在倒车/挡位失效时屏蔽缩放；D 挡低速弹出 360 时中控被遮挡，允许继续盲按缩放仪表 CarPlay 地图
                if (isCarPlayHeld() && !Dash.isGearProtected())
                    UdpBridge.sendCmd(step > 0 ? "zoomout 1" : "zoomin 1");
                return;
            }
            String dir = (step > 0) ? "next" : "prev";
            String src = (step > 0) ? "inc" : "dec";
            fireV23ThemeStep(dir, "theme-ud: " + src);
        }
    }

    /**
     * 记录一次已确认的独立 OK 键按下（act: 1=activate, -1=deactivate），调用方必须持有 this 锁。
     * 唯一极简规则：
     * - 越野仪表在位时：0 延迟双击 OK 退出越野仪表；
     * - 其余 CarPlay 在位时：0 延迟双击 OK 直接在 CarPlay 仪表 ↔ 原车地图间切换。
     */
    private void recordOkTap(long ts, int act, boolean[] fireDismissOffroadOut) {
        boolean offroadShown = new File(OFFROAD_SHOWN).exists();
        if (!offroadShown && Rebind.streamHold == null) {
            resetOkState();
            return;
        }
        if (ts < cooldownUntil) {
            Log.log("switch: ok tap ignored (cooldown) act=" + act);
            return;
        }
        long dt = ts - lastOkTapAt;
        // 过滤同方向 600ms BAP 重试帧（兼容 100ms MonoTick 量化误差：500..700ms）
        if (lastOkTapAt > 0L && act == lastOkAct && dt >= 500L && dt <= 700L) {
            Log.log("switch: ignored possible 600ms BAP retry dt=" + dt + "ms act=" + act);
            return;
        }
        if (okTapCount == 1 && lastOkTapAt > 0L && dt >= 100L && dt <= DOUBLE_TAP_MAX_MS) {
            resetOkState();
            if (offroadShown) {
                cooldownUntil = ts + THEME_COOLDOWN_MS;
                fireDismissOffroadOut[0] = true;
            } else {
                cooldownUntil = ts + MAP_COOLDOWN_MS;
                Log.log("switch: OK double-tap detected dt=" + dt + "ms (" + act + ") -> toggle map");
                Rebind.requestToggle("ok-double-tap");
            }
        } else {
            okTapCount = 1;
            lastOkTapAt = ts;
            lastOkAct = act;
            Log.log("switch: OK tap #1 act=" + act + " cpHold=" + (Rebind.hold != null ? 1 : 0)
                + " offroad=" + (offroadShown ? 1 : 0));
        }
    }

    /** 由 vwcn-io 每 100ms 调用：结算待确认 OK 键手势。 */
    static void tick100ms(long now) {
        NavZoom inst = activeInstance;
        if (inst == null) return;
        inst.step(now);
    }

    private void step(long now) {
        boolean[] fireDismissOffroad = new boolean[] { false };
        synchronized (this) {
            if (pendingDeactAt > 0L && (now - pendingDeactAt) >= DEACT_DELAY_MS) {
                long fireDeact = pendingDeactAt;
                pendingDeactAt = 0L;
                recordOkTap(fireDeact, -1, fireDismissOffroad);
            }
        }
        if (fireDismissOffroad[0]) {
            fireOffroadDismiss("OK double-tap");
        }
    }

    public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
        String name = method.getName();
        if (Reflect.isObjectMethod(name)) {
            return Reflect.handleObjectMethod(proxy, name, args, "vwcn.NavZoom[" + delegate + "]");
        }
        if ("activateAutozoom".equals(name)) {
            // 放行给原车服务以返回 BAP Status ACK，消除仪表 600ms×5 超时重传
            try {
                Reflect.invokeForward(delegate, method, args);
            } catch (Throwable t) {
                Log.log("activateAutozoom delegate err: " + t);
            }
            boolean[] fireDismissOffroad = new boolean[] { false };
            synchronized (this) {
                pendingDeactAt = 0L;
                recordOkTap(MonoTick.nowMs(), 1, fireDismissOffroad);
            }
            if (fireDismissOffroad[0]) {
                fireOffroadDismiss("OK double-tap");
            }
            return null;
        }
        if ("deactivateAutozoom".equals(name)) {
            try {
                Reflect.invokeForward(delegate, method, args);
            } catch (Throwable t) {
                Log.log("deactivateAutozoom delegate err: " + t);
            }
            synchronized (this) {
                pendingDeactAt = MonoTick.nowMs();
            }
            return null;
        }
        if ("incrementZoomIndex".equals(name)) {
            if (isCarPlayHeld()) {
                handleClusterUpDownKey(+1);
                return null;
            }
            onZoomKeyNative();
            return Reflect.invokeForward(delegate, method, args);
        }
        if ("decrementZoomIndex".equals(name)) {
            if (isCarPlayHeld()) {
                handleClusterUpDownKey(-1);
                return null;
            }
            onZoomKeyNative();
            return Reflect.invokeForward(delegate, method, args);
        }
        if ("isMaximumZoomLevelReached".equals(name) || "isMinimumZoomLevelReached".equals(name)) {
            if (isCarPlayHeld()) {
                return Boolean.FALSE;
            }
            return Reflect.invokeForward(delegate, method, args);
        }
        return Reflect.invokeForward(delegate, method, args);
    }
}
