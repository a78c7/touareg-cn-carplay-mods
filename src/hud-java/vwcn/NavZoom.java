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
 * 动态代理包装 BAP NavigationService（消除 66 个原厂方法与 20+ 数据类型桩依赖）。
 *
 * 功能：
 * 1. CarPlay 仪表地图在位时（Rebind.hold != null），将方向盘缩放键（increment/decrementZoomIndex）
 *    截获并合并后经 UdpBridge 发送给手机端 CarPlay 地图，同时令 isMaximum/MinimumZoomLevelReached 返回 false；
 * 2. 完整保留 v24.3.3 方向盘右侧 OK 键智能二态手势逻辑（默认智能切换 / 专注切皮肤模式）；
 * 3. 全部消抖/双击/三击/冷却时间改用 MonoTick.nowMs()，免疫 1970 -> GPS 跳变；
 * 4. 彻底移除独立 while(true) 死循环线程，改由 vwcn-io 线程每 100ms 驱动 tick100ms()，
 *    配置开关由 vwcn-svc 每 2s 刷新缓存（回调线程零 Flash stat()）。
 */
final class NavZoom implements InvocationHandler {
    static final String V23_SELECT = "/tmp/v23_theme_select";
    static final File FLIP = new File("/mnt/app/eso/bin/apps/cluster/zoom_flip");
    static final File SWITCH_OFF = new File("/mnt/app/eso/bin/apps/cluster/switch_off");
    static final File UD_THEME = new File("/mnt/app/eso/bin/apps/cluster/ud_theme");
    static final File UD_THEME_TMP = new File("/tmp/vwcn_ud_theme");
    static final File V23_MODE = new File("/mnt/app/eso/bin/apps/cluster/v23_mode");
    static final File V23_MODE_TMP = new File("/tmp/v23_mode");
    static final File V23_FALLBACK = new File("/tmp/v23_fallback_v22");
    static final File CUSTOM_THEME_PERSIST = new File("/mnt/app/eso/bin/apps/cluster/themes_user/my_theme.js");
    static final File CUSTOM_THEME_LIVE = new File("/tmp/theme_live.js");
    static final File CUSTOM_THEME_LIVE_ALT = new File("/tmp/v23_theme_live.js");

    // 100ms MonoTick 步进下的安全时序窗口：
    // DEACT_DELAY_MS=200ms 确保至少跨越 1 个完整 100ms 周期，彻底过滤 1~20ms 内紧跟缩放键到来的 deactivateAutozoom
    static final long DEACT_DELAY_MS = 200L;
    static final long DOUBLE_TAP_MAX_MS = 2000L;
    static final long TRIPLE_WAIT_MS = 500L;
    static final long MAP_COOLDOWN_MS = 2500L;
    static final long THEME_COOLDOWN_MS = 800L;
    static final long UD_THEME_DEBOUNCE_MS = 300L;
    static final long ZOOM_MERGE_MS = 150L;

    static volatile NavZoom activeInstance;

    // 由 vwcn-svc 每 2s 刷新的 Flash 开关缓存，避免回调线程执行 Flash stat()
    private static volatile boolean cfgZoomFlip;
    private static volatile boolean cfgFocusTheme;
    private static volatile boolean cfgUdTheme;
    private static volatile boolean cfgV23Flash;
    private static volatile boolean cfgCustomPersist;

    final Object delegate;
    private int pendingZoom;
    private long lastZoomSentAt;
    private long lastUdThemeAt;
    private int zoomSeq;
    private int themeSeq;
    private boolean firstZoomLogged;

    // 方向盘右侧 OK 键极简二态手势状态（受 this 锁保护）
    private long pendingDeactAt;
    private long lastOkTapAt;
    private int lastOkAct;
    private int okTapCount;
    private long pendingDoubleAt;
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

    /** 由 vwcn-svc 周期刷新 /mnt/app 下的 Flash 开关缓存。 */
    static void refreshConfig() {
        cfgZoomFlip = FLIP.exists();
        cfgFocusTheme = SWITCH_OFF.exists();
        cfgUdTheme = UD_THEME.exists() || UD_THEME_TMP.exists();
        cfgV23Flash = V23_MODE.exists();
        cfgCustomPersist = CUSTOM_THEME_PERSIST.exists() && CUSTOM_THEME_PERSIST.length() > 0L;
    }

    private static boolean isV23Active() {
        return Rebind.hold != null
            && (cfgV23Flash || V23_MODE_TMP.exists())
            && !V23_FALLBACK.exists();
    }

    private static boolean hasCustomTheme() {
        return cfgCustomPersist
            || (CUSTOM_THEME_LIVE.exists() && CUSTOM_THEME_LIVE.length() > 0L)
            || (CUSTOM_THEME_LIVE_ALT.exists() && CUSTOM_THEME_LIVE_ALT.length() > 0L);
    }

    private synchronized void pressZoom(int step) {
        pendingDeactAt = 0L; // 收到缩放键，取消刚伴随到来的 deactivateAutozoom
        pendingZoom += step;
        if (!firstZoomLogged) {
            firstZoomLogged = true;
            Log.log("zoom: first cluster zoom key while CarPlay is on the cluster, step " + step);
        }
    }

    private synchronized void onZoomKeyNative() {
        pendingDeactAt = 0L;
    }

    private void resetOkState() {
        okTapCount = 0;
        lastOkTapAt = 0L;
        lastOkAct = 0;
        pendingDoubleAt = 0L;
    }

    private void fireV23NextTheme(String reason) {
        fireV23ThemeStep("next", reason);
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

    /** 方向盘上下键直接切皮肤（仅 ud_theme 开启且 v23 自定义皮肤在位时接管，300ms 防抖并吞掉伴随的 deactivateAutozoom）。 */
    private boolean tryHandleUdThemeKey(int step) {
        if (!cfgUdTheme || !isV23Active() || !hasCustomTheme()) {
            return false;
        }
        long now = MonoTick.nowMs();
        boolean fire = false;
        synchronized (this) {
            pendingDeactAt = 0L; // 吞掉按完上下键后原车紧跟的 deactivateAutozoom，绝不误计 OK 按键
            if (lastUdThemeAt == 0L || (now - lastUdThemeAt) >= UD_THEME_DEBOUNCE_MS) {
                lastUdThemeAt = now;
                fire = true;
            }
        }
        if (fire) {
            boolean goNext = step > 0;
            if (cfgZoomFlip) goNext = !goNext;
            String dir = goNext ? "next" : "prev";
            String src = (step > 0) ? "inc" : "dec";
            fireV23ThemeStep(dir, "theme-ud: " + src);
        }
        return true;
    }

    /**
     * 记录一次已确认的独立 OK 键按下（act: 1=activate, -1=deactivate），调用方必须持有 this 锁。
     * 极简二态手势规则（v24.3.3）：
     * - focusTheme == false（默认智能切换）：
     *     * v23On && hasCustomTheme()：双击（等 500ms 判窗）= 切下一套皮肤，三击 = 切原车地图；
     *     * !v23On || !hasCustomTheme()：0 延迟双击 = 立刻切换 CarPlay <-> 原车地图；
     * - focusTheme == true（专注切皮肤模式）：
     *     * v23On && hasCustomTheme()：0 延迟双击 = 立刻切下一套皮肤（不等待三击，不切原车地图）；
     *     * !v23On || !hasCustomTheme()：不响应 OK 切原车地图。
     */
    private void recordOkTap(long ts, int act, boolean[] fireImmediateThemeOut) {
        boolean focusTheme = cfgFocusTheme;
        boolean udTheme = cfgUdTheme;
        boolean v23On = isV23Active();
        boolean customTheme = v23On && hasCustomTheme();
        // 开启 ud_theme 时由上下键直接切皮肤，不再占用 OK 双击切皮肤：
        // 若同时开启 switch_off（focusTheme）则 OK 不切原车地图；否则双击 OK 0 延迟直接切原车地图
        boolean okThemeMode = customTheme && !udTheme;
        if (focusTheme && !okThemeMode) {
            resetOkState();
            return;
        }
        if (Rebind.streamHold == null) {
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
        // 已累计 2 击且处于三连击判定窗口内 -> 三击切原车地图
        if (okTapCount == 2 && pendingDoubleAt > 0L && lastOkTapAt > 0L) {
            if (dt >= 0L && dt < 100L) {
                return;
            }
            if (!focusTheme && dt >= 100L && dt <= TRIPLE_WAIT_MS) {
                resetOkState();
                cooldownUntil = ts + MAP_COOLDOWN_MS;
                Log.log("switch: OK triple-tap detected dt=" + dt + "ms (" + act + ") -> toggle map");
                Rebind.requestToggle("ok-triple-tap");
                return;
            }
        }
        if (okTapCount == 1 && lastOkTapAt > 0L && dt >= 100L && dt <= DOUBLE_TAP_MAX_MS) {
            if (okThemeMode) {
                if (focusTheme) {
                    resetOkState();
                    cooldownUntil = ts + THEME_COOLDOWN_MS;
                    fireImmediateThemeOut[0] = true;
                } else {
                    okTapCount = 2;
                    lastOkTapAt = ts;
                    lastOkAct = act;
                    pendingDoubleAt = ts;
                    Log.log("switch: OK tap #2 dt=" + dt + "ms (custom theme active, waiting "
                        + TRIPLE_WAIT_MS + "ms for triple-tap to toggle map)");
                }
            } else {
                resetOkState();
                cooldownUntil = ts + MAP_COOLDOWN_MS;
                Log.log("switch: OK double-tap detected dt=" + dt + "ms (" + act + ") -> toggle map");
                Rebind.requestToggle("ok-double-tap");
            }
        } else {
            okTapCount = 1;
            lastOkTapAt = ts;
            lastOkAct = act;
            pendingDoubleAt = 0L;
            Log.log("switch: OK tap #1 act=" + act + " cpHold=" + (Rebind.hold != null ? 1 : 0)
                + " customTheme=" + (customTheme ? 1 : 0) + " focusTheme=" + (focusTheme ? 1 : 0)
                + " udTheme=" + (udTheme ? 1 : 0));
        }
    }

    /** 由 vwcn-io 每 100ms 调用：结算待确认 OK 键手势并合并发送缩放命令。 */
    static void tick100ms(long now) {
        NavZoom inst = activeInstance;
        if (inst == null) return;
        inst.step(now);
    }

    private void step(long now) {
        int zoomSteps = 0;
        boolean firePendingDouble = false;
        boolean[] fireImmediate = new boolean[] { false };
        synchronized (this) {
            if (pendingDeactAt > 0L && (now - pendingDeactAt) >= DEACT_DELAY_MS) {
                long fireDeact = pendingDeactAt;
                pendingDeactAt = 0L;
                // 先结算到期的独立 deactivateAutozoom，防止恰好作为第 3 击到达时被下方超时分支抢跑
                recordOkTap(fireDeact, -1, fireImmediate);
            }
            if (okTapCount == 2 && pendingDeactAt == 0L && lastOkTapAt > 0L
                && (now - lastOkTapAt) >= TRIPLE_WAIT_MS) {
                if (pendingDoubleAt > 0L) {
                    firePendingDouble = true;
                    cooldownUntil = now + THEME_COOLDOWN_MS;
                }
                resetOkState();
            }
            if (pendingZoom != 0 && (now - lastZoomSentAt) >= ZOOM_MERGE_MS) {
                zoomSteps = pendingZoom;
                pendingZoom = 0;
                lastZoomSentAt = now;
            }
        }
        if (fireImmediate[0]) {
            fireV23NextTheme("OK double-tap (focus)");
        }
        if (firePendingDouble) {
            if (isV23Active() && hasCustomTheme()) {
                fireV23NextTheme("OK double-tap");
            } else {
                Log.log("switch: OK double-tap expired (custom theme no longer active)");
            }
        }
        if (zoomSteps != 0 && Rebind.hold != null) {
            boolean out = zoomSteps > 0;
            if (cfgZoomFlip) out = !out;
            int n = Math.min(Math.abs(zoomSteps), 3);
            int s;
            synchronized (this) {
                s = ++zoomSeq;
            }
            String cmd = (out ? "zoomout " : "zoomin ") + n + " #" + s;
            UdpBridge.sendCmd(cmd);
            Log.log("zoom: " + (out ? "out " : "in ") + n);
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
            boolean[] fireImmediate = new boolean[] { false };
            synchronized (this) {
                pendingDeactAt = 0L;
                recordOkTap(MonoTick.nowMs(), 1, fireImmediate);
            }
            if (fireImmediate[0]) {
                fireV23NextTheme("OK double-tap (focus)");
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
            if (Rebind.hold != null) {
                if (!tryHandleUdThemeKey(+1)) {
                    pressZoom(+1);
                }
                return null;
            }
            onZoomKeyNative();
            return Reflect.invokeForward(delegate, method, args);
        }
        if ("decrementZoomIndex".equals(name)) {
            if (Rebind.hold != null) {
                if (!tryHandleUdThemeKey(-1)) {
                    pressZoom(-1);
                }
                return null;
            }
            onZoomKeyNative();
            return Reflect.invokeForward(delegate, method, args);
        }
        if ("isMaximumZoomLevelReached".equals(name) || "isMinimumZoomLevelReached".equals(name)) {
            if (Rebind.hold != null) {
                return Boolean.FALSE;
            }
            return Reflect.invokeForward(delegate, method, args);
        }
        return Reflect.invokeForward(delegate, method, args);
    }
}
