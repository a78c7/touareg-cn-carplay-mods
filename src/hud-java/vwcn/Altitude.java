/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import java.io.File;
import java.io.FileInputStream;

/** P2878 trial. Poll RAM on the service thread only. No retained coordinates. */
final class Altitude {
    private static final int NONE = Integer.MIN_VALUE;
    private static final File FILE = new File("/tmp/vwcn_gga_alt.state");
    private static final class Fix {
        final int metres;
        final long mono, wall;
        Fix(int value, long tick, long time) { metres=value; mono=tick; wall=time; }
        boolean fresh(long tick, long time) {
            return tick >= mono && tick-mono < 3000L && time >= wall && time-wall < 3000L;
        }
    }
    private static volatile Fix gga, dsi, gps;
    private static final String[] ERR={"unknown","legacy","format","checksum","unit","time",
        "coordinate","quality","estimated","satellites","precision","height","packet","multiple"};
    private static String wired="absent", previous="";
    private static long nextReport;
    static void gps(int metres) {
        gps=metres > -500 && metres < 9000
            ? new Fix(metres,MonoTick.nowMs(),System.currentTimeMillis()) : null;
    }
    private static long lastStamp = -1;
    private static boolean started;

    static void position(int metres, int state, int sats) {
        // P2878 returns zero when its native altitude filter has no result.
        dsi = state==2 && sats>=4 && metres!=0 && metres > -500 && metres < 9000
            ? new Fix(metres, MonoTick.nowMs(), System.currentTimeMillis()) : null;
    }

    static void poll(long now) {
        OriginalGps.poll(now);
        readWired(now);
        if (now<nextReport) return;
        nextReport=now+5000L;
        long wall=System.currentTimeMillis();
        Fix a=gps,b=gga,c=dsi;
        String source=a!=null && a.fresh(now,wall)?"gps":
            b!=null && b.fresh(now,wall)?"wired":c!=null && c.fresh(now,wall)?"nav":"none";
        String msg="alt source="+source+" gps="+OriginalGps.reason()+" wired="+wired;
        if (!msg.equals(previous)) { Log.log(msg); previous=msg; }
    }

    private static void readWired(long now) {
        wired="malformed";
        FileInputStream in=null;
        try {
            if (!FILE.exists()) { wired="absent"; gga=null; return; }
            in=new FileInputStream(FILE);
            byte[] b=new byte[17];
            if (in.read(b)!=16 || b[10]!=' ' || b[15]!='\n') { gga=null; return; }
            long seconds=0;
            int val=0;
            for (int i=0;i<15;i++) {
                if (i==10) continue;
                if (b[i]<'0' || b[i]>'9') { gga=null; return; }
                if (i<10) seconds=seconds*10+(b[i]-'0');
                else val=val*10+(b[i]-'0');
            }
            int metres=val-1000;
            long wall=seconds*1000L, age=System.currentTimeMillis()-wall;
            wired=age<0 || age>=3000L?"expired":val<ERR.length?ERR[val]:
                metres<=-500 || metres>=9000?"range":started?"valid":"priming";
            // On first read wait for a new record so an abandoned file cannot start a fix.
            if (!started || age<0 || age>=3000L || metres<=-500 || metres>=9000) {
                started=true; lastStamp=wall; gga=null; return;
            }
            if (lastStamp==wall) return;
            lastStamp=wall;
            gga=new Fix(metres,now,wall);
        } catch (Exception ex) { gga=null; }
        finally { if (in!=null) try { in.close(); } catch (Exception ignored) {} }
    }
    static int current() {
        long now=MonoTick.nowMs(), wall=System.currentTimeMillis();
        Fix direct=gps, a=gga, b=dsi;
        if (direct!=null && direct.fresh(now,wall)) return direct.metres;
        if (a!=null && a.fresh(now,wall)) return a.metres;
        if (b!=null && b.fresh(now,wall)) return b.metres;
        return NONE;
    }
}
