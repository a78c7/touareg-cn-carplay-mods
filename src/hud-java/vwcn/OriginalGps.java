/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import java.lang.reflect.InvocationHandler;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;

/**
 * P2878 ASI client. Only configure our own reply subscription. No navigation,
 * vehicle settings, shared client handles, simulation or persistent changes.
 * The struct elevation has no verified vertical datum. Only use GGA field 9
 * (sPosition.elevation is logged once for diagnostics only, never published).
 */
final class OriginalGps implements InvocationHandler {
    private static final String PKG = "de.esolutions.fw.comm.asi.navigation.esoposproviderfull.";
    private static final Object[] NO_ARGS = new Object[0];
    private static volatile OriginalGps active;
    private static long retryAt;
    private static volatile int failures;
    private static volatile String status = "waiting";
    private static String lastLogMsg = "";
    private static long lastLogMono;
    private Object session, channel, config;
    private Method alive, error, disconnect, configure, subscribe, activate;
    private long opened;
    private boolean requested;
    private boolean elevDiagLogged;
    private String failStatus;
    private volatile int providerState = -1;
    // 初始状态未知(-1)不阻塞 GGA 消费，仅明确收到 NOT_AVAILABLE(0)/SUSPENDED(3)/ERROR(4) 才暂停
    private volatile boolean closed, suspended;
    private int last = -1;
    private volatile String detail = "connecting";

    static String reason() {
        OriginalGps gps = active;
        return gps == null ? status : gps.detail;
    }

    static long retryBackoffMs(int fails) {
        if (fails <= 1) return 15000L;
        if (fails == 2) return 30000L;
        if (fails == 3) return 60000L;
        return 120000L;
    }

    private static Method method(Class c, String name) throws Exception {
        return c.getMethod(name, new Class[0]);
    }

    private static String simpleName(Throwable t) {
        if (t == null) return "Throwable";
        if (t instanceof InvocationTargetException) {
            Throwable cause = ((InvocationTargetException) t).getTargetException();
            if (cause != null) t = cause;
        }
        String n = t.getClass().getName();
        int dot = n.lastIndexOf('.');
        return dot >= 0 ? n.substring(dot + 1) : n;
    }

    private static int readErrorCode(Object ch) {
        if (ch == null) return Integer.MIN_VALUE;
        try {
            Object lc = Reflect.invokeZero(ch, "getLifecycle");
            if (lc != null) {
                Object ec = Reflect.invokeZero(lc, "getErrorCode");
                if (ec instanceof Number) return ((Number) ec).intValue();
            }
        } catch (Throwable ig) {}
        return Integer.MIN_VALUE;
    }

    private static synchronized void logDiag(long now, String msg) {
        if (msg == null) return;
        if (msg.equals(lastLogMsg) && lastLogMono > 0L && now >= lastLogMono && (now - lastLogMono) < 60000L) {
            return;
        }
        lastLogMsg = msg;
        lastLogMono = now;
        Log.log(msg);
    }

    private void open(long now) throws Exception {
        Class service = Class.forName(PKG + "EsoPosProviderFull");
        Object ik = service.getField("IPL_COMM_INTERFACE_KEY").get(null);
        if (!"6515b400-6a8d-5908-a771-2093d72ca350".equals(ik))
            throw new ClassNotFoundException("ik=" + ik);
        Class reply = Class.forName(PKG + "EsoPosProviderFullReply");
        Class proxy = Class.forName(PKG + "impl.EsoPosProviderFullProxy");
        Class cfg = Class.forName(PKG + "sConfig");
        Class i = Integer.TYPE, z = Boolean.TYPE;
        Integer zero = new Integer(0);
        // 1 Hz, no prediction, WGS84, POSITIONING_GPS, struct + NMEA, no zFAS.
        config = cfg.getConstructor(new Class[] { i, i, i, i, z, z, z }).newInstance(
            new Object[] { new Integer(1000), zero, zero, zero, Boolean.TRUE, Boolean.TRUE, Boolean.FALSE });
        session = proxy.getConstructor(new Class[] { i, reply }).newInstance(new Object[] { zero, Reflect.newProxy(reply, this) });
        Method getter = method(proxy, "getProxy");
        Class core = getter.getReturnType();
        channel = getter.invoke(session, NO_ARGS);
        alive = method(core, "isAlive");
        error = method(core, "isError");
        disconnect = method(core, "disconnectAsync");
        configure = proxy.getMethod("setConfig", new Class[] { cfg });
        activate = proxy.getMethod("setActive", new Class[] { z });
        subscribe = method(proxy, "setNotification");
        opened = now;
        if (!Boolean.TRUE.equals(method(core, "connectAsync").invoke(channel, NO_ARGS)))
            throw new IllegalStateException("connectAsync=false");
    }

    private boolean step(long now) throws Exception {
        if (Boolean.TRUE.equals(error.invoke(channel, NO_ARGS))) {
            int ec = readErrorCode(channel);
            failStatus = (ec != Integer.MIN_VALUE) ? ("offline:err=" + ec) : "offline";
            detail = failStatus;
            logDiag(now, "alt gps error: " + failStatus);
            return false;
        }
        if (!Boolean.TRUE.equals(alive.invoke(channel, NO_ARGS))) {
            if (!requested && now >= opened && now - opened < 15000L) return true;
            int ec = readErrorCode(channel);
            failStatus = (ec != Integer.MIN_VALUE && ec != 0)
                ? ("offline:err=" + ec)
                : (requested ? "disconnected" : "timeout");
            detail = failStatus;
            logDiag(now, "alt gps not alive: " + failStatus);
            return false;
        }
        if (!requested) {
            detail = "subscribing";
            subscribe.invoke(session, NO_ARGS);
            configure.invoke(session, new Object[] { config });
            activate.invoke(session, new Object[] { Boolean.TRUE });
            requested = true;
        }
        return true;
    }

    static synchronized void poll(long now) {
        if (now < 15000L || now < retryAt) return;
        try {
            if (active == null) {
                active = new OriginalGps();
                active.open(now);
            }
            if (active.step(now)) return;
            status = active.failStatus != null ? active.failStatus : "offline";
        } catch (ClassNotFoundException unsupported) {
            status = "unsupported";
            retryAt = Long.MAX_VALUE;
            logDiag(now, "alt gps unsupported: " + simpleName(unsupported)
                + (unsupported.getMessage() != null ? " " + unsupported.getMessage() : ""));
        } catch (Throwable unavailable) {
            String ex = simpleName(unavailable);
            int ec = (active != null) ? readErrorCode(active.channel) : Integer.MIN_VALUE;
            status = "connection:" + ex + (ec != Integer.MIN_VALUE && ec != 0 ? ":err=" + ec : "");
            logDiag(now, "alt gps failed: " + status
                + (unavailable.getMessage() != null ? " (" + unavailable.getMessage() + ")" : ""));
        }
        stop();
        if (retryAt != Long.MAX_VALUE) {
            int f = failures + 1;
            failures = f;
            retryAt = now + retryBackoffMs(f);
        }
    }

    static synchronized void stop() {
        OriginalGps gps = active;
        active = null;
        if (gps != null) {
            synchronized (gps) { gps.closed = true; Altitude.gps(Gga.NONE); }
            if (gps.disconnect != null) try { gps.disconnect.invoke(gps.channel, NO_ARGS); }
            catch (Throwable ignored) {}
        }
    }

    public synchronized Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
        String name = m.getName();
        if (Reflect.isObjectMethod(name)) return Reflect.handleObjectMethod(proxy, name, args, "vwcn.GPS");
        if (closed || active != this) return Reflect.defaultReturn(m);
        try {
            if ("updateState".equals(name)) {
                int state = ((Number) args[0]).intValue();
                providerState = state;
                if (state == 0 || state == 3 || state == 4) {
                    suspended = true;
                    detail = "inactive:" + state;
                    Altitude.gps(Gga.NONE);
                } else {
                    suspended = false;
                    detail = (state == 2) ? "running" : (state == 1 ? "ready" : ("state:" + state));
                }
                logDiag(MonoTick.nowMs(), "alt gps state=" + state + " suspended=" + suspended);
            } else if ("updatePosition".equals(name)) {
                if (!elevDiagLogged && args != null && args.length >= 1 && args[0] != null) {
                    Object elev = Reflect.readMember(args[0], "elevation");
                    if (elev != null) {
                        elevDiagLogged = true;
                        Object std = Reflect.readMember(args[0], "elevationStdDev");
                        Log.log("alt gps diag sPosition.elevation=" + elev
                            + (std != null ? (" std=" + std) : "")
                            + " state=" + providerState);
                    }
                }
                if (!suspended) {
                    String[] lines = (args != null && args.length >= 2 && args[1] instanceof String[])
                        ? (String[]) args[1] : null;
                    Gga g = new Gga(lines);
                    detail = g.reason;
                    if (g.metres == Gga.NONE) {
                        Altitude.gps(Gga.NONE);
                    } else if (!Gga.forward(g.utc, last)) {
                        detail = "repeat";
                    } else {
                        last = g.utc;
                        failures = 0;
                        Altitude.gps(g.metres);
                    }
                }
            }
        } catch (Throwable invalid) {
            String ex = simpleName(invalid);
            detail = "reply:" + ex;
            logDiag(MonoTick.nowMs(), "alt gps reply error (" + name + "): " + ex);
            Altitude.gps(Gga.NONE);
        }
        return Reflect.defaultReturn(m);
    }
}
