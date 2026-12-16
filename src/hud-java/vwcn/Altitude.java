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
    static final long GPS_TTL_MS = 3000L;
    // 有线端写 time(NULL) 整秒截断（天生少 0..999ms）叠加 1s 轮询，5s 窗消除 1~2s 闪烁
    static final long WIRED_TTL_MS = 5000L;
    // DSIPositionInformation 属变化驱动回调，放宽至 30s 避免驻车/平路 3 秒过期归空
    static final long DSI_TTL_MS = 30000L;
    static File wiredFile = new File("/tmp/vwcn_gga_alt.state");

    private static final class Fix {
        final int metres;
        final long mono, wall, ttl;
        Fix(int value, long tick, long time, long ttlMs) {
            metres = value; mono = tick; wall = time; ttl = ttlMs;
        }
        boolean fresh(long tick, long time) {
            return tick >= mono && tick - mono < ttl && time >= wall && time - wall < ttl;
        }
    }

    private static volatile Fix gga, dsi, gps;
    private static final String[] ERR = { "unknown", "legacy", "format", "checksum", "unit", "time",
        "coordinate", "quality", "estimated", "satellites", "precision", "height", "packet", "multiple" };
    private static volatile String wired = "absent", navReason = "absent";
    private static String previous = "";
    private static long nextReport;

    /** 原厂 GGA（含合格 0m 与负海拔）。 */
    static void gps(int metres) {
        gps = metres > -500 && metres < 9000
            ? new Fix(metres, MonoTick.nowMs(), System.currentTimeMillis(), GPS_TTL_MS) : null;
    }

    private static long lastStamp = -1;
    private static boolean started;

    static void position(int metres, int state, int sats) {
        // P2878 returns zero when its native altitude filter has no result.
        if (state != 2) {
            navReason = "state=" + state;
            dsi = null;
            return;
        }
        if (sats < 4) {
            navReason = "sats=" + sats;
            dsi = null;
            return;
        }
        if (metres == 0) {
            navReason = "zero";
            dsi = null;
            return;
        }
        if (metres <= -500 || metres >= 9000) {
            navReason = "range";
            dsi = null;
            return;
        }
        navReason = "valid";
        dsi = new Fix(metres, MonoTick.nowMs(), System.currentTimeMillis(), DSI_TTL_MS);
    }

    static void poll(long now) {
        OriginalGps.poll(now);
        readWired(now);
        if (now < nextReport) return;
        nextReport = now + 5000L;
        long wall = System.currentTimeMillis();
        Fix a = gps, b = gga, c = dsi;
        String source = a != null && a.fresh(now, wall) ? "gps" :
            b != null && b.fresh(now, wall) ? "wired" : c != null && c.fresh(now, wall) ? "nav" : "none";
        String msg = "alt source=" + source + " gps=" + OriginalGps.reason()
            + " wired=" + wired + " nav=" + navReason;
        if (!msg.equals(previous)) { Log.log(msg); previous = msg; }
    }

    static void readWired(long now) {
        wired = "malformed";
        FileInputStream in = null;
        try {
            File f = wiredFile;
            if (f == null || !f.exists()) { wired = "absent"; gga = null; return; }
            in = new FileInputStream(f);
            byte[] b = new byte[17];
            if (in.read(b) != 16 || b[10] != ' ' || b[15] != '\n') { gga = null; return; }
            long seconds = 0;
            int val = 0;
            for (int i = 0; i < 15; i++) {
                if (i == 10) continue;
                if (b[i] < '0' || b[i] > '9') { gga = null; return; }
                if (i < 10) seconds = seconds * 10 + (b[i] - '0');
                else val = val * 10 + (b[i] - '0');
            }
            int metres = val - 1000;
            long wall = seconds * 1000L, age = System.currentTimeMillis() - wall;
            wired = age < 0 || age >= WIRED_TTL_MS ? "expired" : val < ERR.length ? ERR[val] :
                metres <= -500 || metres >= 9000 ? "range" : started ? "valid" : "priming";
            // On first read wait for a new record so an abandoned file cannot start a fix.
            if (!started || age < 0 || age >= WIRED_TTL_MS || metres <= -500 || metres >= 9000) {
                started = true; lastStamp = wall; gga = null; return;
            }
            if (lastStamp == wall) return;
            lastStamp = wall;
            gga = new Fix(metres, now, wall, WIRED_TTL_MS);
        } catch (Exception ex) { gga = null; }
        finally { if (in != null) try { in.close(); } catch (Exception ignored) {} }
    }

    static int current() {
        long now = MonoTick.nowMs(), wall = System.currentTimeMillis();
        Fix direct = gps, a = gga, b = dsi;
        if (direct != null && direct.fresh(now, wall)) return direct.metres;
        if (a != null && a.fresh(now, wall)) return a.metres;
        if (b != null && b.fresh(now, wall)) return b.metres;
        return NONE;
    }
}
