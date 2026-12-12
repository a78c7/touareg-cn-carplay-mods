/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import java.io.File;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;

/**
 * 纯反射将 APIFactory.carPlayService / navigationService 替换为动态 Proxy（NoRGCarPlay / NavZoom）。
 *
 * 由 vwcn-svc 统一调度（开机 >= 30s 后每 5s 轮询，最多 120 次），不再单独创建线程；
 * Activator.stop() 时还原原厂对象，零残留。
 */
final class RGGate {
    private static final String API_FACTORY_CLASS = "de.vw.mib.bap.mqbab2.common.api.APIFactory";
    private static final String CP_IFACE_CLASS = "de.vw.mib.bap.mqbab2.common.api.carplay.CarPlayService";
    private static final String NAV_IFACE_CLASS = "de.vw.mib.bap.mqbab2.common.api.navigation.NavigationService";
    private static final String ZOOM_OFF_FLAG = "/mnt/app/eso/bin/apps/cluster/zoom_off";

    private static boolean done;
    private static int attempts;
    private static long lastTryMs;

    private static Field fCarPlay;
    private static Field fNav;
    private static Object origCarPlay;
    private static Object wrapCarPlay;
    private static Object origNav;
    private static Object wrapNav;

    private RGGate() {}

    /** 由 vwcn-svc 在开机 >= 30s 后周期调用。 */
    static void poll(long now) {
        if (done) return;
        if (lastTryMs != 0L && (now - lastTryMs) < 5000L) return;
        lastTryMs = now;
        attempts++;
        try {
            Class apiCls = Class.forName(API_FACTORY_CLASS);
            Class cpIface = Class.forName(CP_IFACE_CLASS);
            if (fCarPlay == null) {
                fCarPlay = apiCls.getDeclaredField("carPlayService");
                fCarPlay.setAccessible(true);
            }
            Object cur = fCarPlay.get(null);
            if (cur != null && Proxy.isProxyClass(cur.getClass())
                && Proxy.getInvocationHandler(cur) instanceof NoRGCarPlay) {
                Log.log("rggate: already installed");
                installZoom(apiCls);
                done = true;
                return;
            }
            if (cur != null && cpIface.isInstance(cur)) {
                Object wrapped = NoRGCarPlay.wrap(cur, cpIface);
                origCarPlay = cur;
                wrapCarPlay = wrapped;
                fCarPlay.set(null, wrapped);
                Log.log("rggate: installed NoRGCarPlay proxy around " + cur.getClass().getName());
                installZoom(apiCls);
                done = true;
                return;
            }
            if (attempts >= 120) {
                Log.log("rggate: carPlayService never created after 120 attempts, giving up");
                done = true;
            }
        } catch (Throwable t) {
            Log.log("rggate error: " + t);
            done = true;
        }
    }

    private static void installZoom(Class apiCls) {
        try {
            if (new File(ZOOM_OFF_FLAG).exists()) {
                Log.log("rggate: zoom wrapper off");
                return;
            }
            Class navIface = Class.forName(NAV_IFACE_CLASS);
            Field fn = apiCls.getDeclaredField("navigationService");
            fn.setAccessible(true);
            fNav = fn;

            // 触发原厂懒创建 navigationService
            Method mGetFac = apiCls.getMethod("getAPIFactory", new Class[0]);
            Object fac = mGetFac.invoke(null, new Object[0]);
            Object cur = null;
            if (fac != null) {
                Method mGetNav = Reflect.findPublicMethod(fac.getClass(), "getNavigationService", new Class[0]);
                if (mGetNav != null) {
                    cur = mGetNav.invoke(fac, new Object[0]);
                }
            }
            if (cur == null) cur = fn.get(null);
            if (cur != null && Proxy.isProxyClass(cur.getClass())
                && Proxy.getInvocationHandler(cur) instanceof NavZoom) {
                return;
            }
            if (cur != null && navIface.isInstance(cur) && fn.get(null) == cur) {
                Object wrapped = NavZoom.wrap(cur, navIface);
                origNav = cur;
                wrapNav = wrapped;
                fn.set(null, wrapped);
                Log.log("rggate: installed NavZoom proxy around " + cur.getClass().getName());
            } else {
                Log.log("rggate: navigationService not replaceable: " + cur);
            }
        } catch (Throwable t) {
            Log.log("rggate zoom error: " + t);
        }
    }

    /** Activator.stop() 时还原被包装的 BAP 服务，避免热卸载悬空。 */
    static void restore() {
        try {
            if (fCarPlay != null && origCarPlay != null && wrapCarPlay != null
                && fCarPlay.get(null) == wrapCarPlay) {
                fCarPlay.set(null, origCarPlay);
            }
        } catch (Throwable ig) {}
        try {
            if (fNav != null && origNav != null && wrapNav != null
                && fNav.get(null) == wrapNav) {
                fNav.set(null, origNav);
            }
        } catch (Throwable ig) {}
        NavZoom.clearInstance();
    }
}
