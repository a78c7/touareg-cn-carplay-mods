/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;

/**
 * P2878 ASI client. Only configure our own reply subscription. No navigation,
 * vehicle settings, shared client handles, simulation or persistent changes.
 * The struct elevation has no verified vertical datum. Only use GGA field 9.
 */
final class OriginalGps implements InvocationHandler {
    private static final String PKG="de.esolutions.fw.comm.asi.navigation.esoposproviderfull.";
    private static final Object[] NO_ARGS=new Object[0];
    private static volatile OriginalGps active;
    private static long retryAt;
    private static int failures;
    private static volatile String status="waiting";
    private Object session, channel, config;
    private Method alive, error, disconnect, configure, subscribe, activate;
    private long opened;
    private boolean requested;
    private volatile boolean closed, suspended=true;
    private int last=-1;
    private volatile String detail="connecting";

    static String reason() {
        OriginalGps gps=active;
        return gps==null?status:gps.detail;
    }

    private static Method method(Class c, String name) throws Exception {
        return c.getMethod(name,new Class[0]);
    }

    private void open(long now) throws Exception {
        Class service=Class.forName(PKG+"EsoPosProviderFull");
        if (!"6515b400-6a8d-5908-a771-2093d72ca350".equals(service.getField("IPL_COMM_INTERFACE_KEY").get(null)))
            throw new ClassNotFoundException();
        Class reply=Class.forName(PKG+"EsoPosProviderFullReply");
        Class proxy=Class.forName(PKG+"impl.EsoPosProviderFullProxy");
        Class cfg=Class.forName(PKG+"sConfig");
        Class i=Integer.TYPE, z=Boolean.TYPE;
        Integer zero=new Integer(0);
        // 1 Hz, no prediction, WGS84, POSITIONING_GPS, struct + NMEA, no zFAS.
        config=cfg.getConstructor(new Class[]{i,i,i,i,z,z,z}).newInstance(
            new Object[]{new Integer(1000),zero,zero,zero,Boolean.TRUE,Boolean.TRUE,Boolean.FALSE});
        session=proxy.getConstructor(new Class[]{i,reply}).newInstance(new Object[]{zero,Reflect.newProxy(reply,this)});
        Method getter=method(proxy,"getProxy");
        Class core=getter.getReturnType();
        channel=getter.invoke(session,NO_ARGS);
        alive=method(core,"isAlive");
        error=method(core,"isError");
        disconnect=method(core,"disconnectAsync");
        configure=proxy.getMethod("setConfig",new Class[]{cfg});
        activate=proxy.getMethod("setActive",new Class[]{z});
        subscribe=method(proxy,"setNotification");
        opened=now;
        if (!Boolean.TRUE.equals(method(core,"connectAsync").invoke(channel,NO_ARGS)))
            throw new IllegalStateException();
    }

    private boolean step(long now) throws Exception {
        if (Boolean.TRUE.equals(error.invoke(channel,NO_ARGS))) return false;
        if (!Boolean.TRUE.equals(alive.invoke(channel,NO_ARGS)))
            return !requested && now>=opened && now-opened<15000;
        if (!requested) {
            detail="subscribing";
            subscribe.invoke(session,NO_ARGS);
            configure.invoke(session,new Object[]{config});
            activate.invoke(session,new Object[]{Boolean.TRUE});
            requested=true;
        }
        return true;
    }

    static synchronized void poll(long now) {
        if (now<15000L || now<retryAt) return;
        try {
            if (active==null) {
                active=new OriginalGps();
                active.open(now);
            }
            if (active.step(now)) return;
            status="offline";
        } catch (ClassNotFoundException unsupported) {
            status="unsupported";
            retryAt=Long.MAX_VALUE;
        } catch (Throwable unavailable) {
            status="connection";
        }
        stop();
        if (retryAt!=Long.MAX_VALUE) retryAt=now+(++failures<3?30000L:300000L);
    }

    static synchronized void stop() {
        OriginalGps gps=active;
        active=null;
        if (gps!=null) {
            synchronized (gps) { gps.closed=true; Altitude.gps(Gga.NONE); }
            if (gps.disconnect!=null) try { gps.disconnect.invoke(gps.channel,NO_ARGS); }
            catch (Throwable ignored) {}
        }
    }

    public synchronized Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
        String name=m.getName();
        if (Reflect.isObjectMethod(name)) return Reflect.handleObjectMethod(proxy,name,args,"vwcn.GPS");
        if (closed || active!=this) return Reflect.defaultReturn(m);
        try {
            if ("updateState".equals(name)) {
                int state=((Integer)args[0]).intValue();
                suspended=state!=2;
                if (suspended) { detail="inactive"; Altitude.gps(Gga.NONE); }
                else detail="running";
            } else if ("updatePosition".equals(name) && !suspended) {
                Gga g=new Gga((String[])args[1]);
                detail=g.reason;
                if (g.metres==Gga.NONE) Altitude.gps(Gga.NONE);
                else if (!Gga.forward(g.utc,last)) detail="repeat";
                else {
                    boolean first=last<0;
                    last=g.utc;
                    if (first) detail="priming";
                    else Altitude.gps(g.metres);
                }
            }
        } catch (Throwable invalid) { detail="reply"; Altitude.gps(Gga.NONE); }
        return Reflect.defaultReturn(m);
    }
}
