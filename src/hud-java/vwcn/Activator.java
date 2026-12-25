/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import java.io.File;
import org.osgi.framework.BundleActivator;
import org.osgi.framework.BundleContext;

/**
 * Bundle 97（VWClusterNav_v6.jar）OSGi 入口激活器。
 *
 * v25.0 单 Bundle 收敛为 4 条清晰守护线程：
 *   1. vwcn-io     (MonoTick):      100ms 单调时钟 + 异步日志落盘 + UDP/SHM 遥测与媒体推送 + 按键/360 状态机
 *   2. vwcn-rebind (Rebind):        Display 4 切屏与 R 挡/360 保护守卫 + 共享 Display 0/4 监听器
 *   3. vwcn-bridge (Bridge):        CarPlay 导航 HUD/BAP 300ms 桥接
 *   4. vwcn-svc    (ServiceWorker): PopupFilter / RGGate / Dash / MediaBridge / SiriShort / AutoStartStop / TurnAssist360 统一守护与异步工作线程
 */
public class Activator implements BundleActivator {
    private static boolean isSafeMode() {
        return new File("/mnt/app/eso/bin/apps/cluster/safe_mode").exists()
            || new File("/tmp/vw_hmi_safe_mode").exists();
    }

    public void start(BundleContext ctx) throws Exception {
        if (isSafeMode()) {
            Log.log("VWClusterNav " + BuildInfo.VERSION + ": safe_mode active, bypassing all HMI hooks");
            Log.flushNow();
            return;
        }
        Log.log("VWClusterNav " + BuildInfo.VERSION + " Activator.start called");
        try {
            MonoTick.start();
            Bridge.startThread();
            Rebind.start(ctx);
            try { AudioBapBridge.init(ctx); } catch (Throwable t) { Log.log("audiobap init err: " + t); }
            ServiceWorker.start();
            Log.log("VWClusterNav " + BuildInfo.VERSION + " started (4 daemon threads: vwcn-io, vwcn-bridge, vwcn-rebind, vwcn-svc)");
        } catch (Throwable t) {
            Log.log("Activator.start error: " + t);
            Log.flushNow();
        }
    }

    public void stop(BundleContext ctx) throws Exception {
        try {
            Log.log("VWClusterNav " + BuildInfo.VERSION + " Activator.stop called");
            Bridge.stopThread();
            Rebind.stopThread();
            ServiceWorker.stopThread();
            try { AudioBapBridge.shutdown(); } catch (Throwable t) { Log.log("audiobap stop err: " + t); }
            OriginalGps.stop();
            MonoTick.stopThread();
            Log.flushNow();
        } catch (Throwable t) {
            Log.log("Activator.stop error: " + t);
            Log.flushNow();
        }
    }
}
