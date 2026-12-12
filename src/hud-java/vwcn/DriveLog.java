/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import java.io.File;
import java.io.FileWriter;
import java.util.Calendar;

/**
 * 行车遥测 CSV 分片记录器（当 /tmp/vwcn_log_on 存在时工作）。
 *
 * 切片周期基于 MonoTick.nowMs()（抗 GPS 校时跳变），版本号从 BuildInfo.VERSION 动态读取。
 */
final class DriveLog {
    static final String CUR = "/tmp/drv_cur";
    static final long CHUNK_MS = 10000L;
    static final int MAX_PENDING = 60;
    static final String COLUMNS = "t_ms,spd_kmh,real_spd_kmh,rpm,power_kw,torque_nm,pedal_pct,brake_bar,steer_deg,yaw_dps,"
        + "ax_ms2,ay_g,lever,gear,gearbox_c,oil_c,coolant_c,cons,cons_unit,tank_pct,outside_c,range_km,"
        + "wheel1_kmh,wheel2_kmh,wheel3_kmh,wheel4_kmh,acc,"
        + "pitch_deg,roll_deg,alt_m,tp_fl,tp_fr,tp_rl,tp_rr";

    private static final StringBuffer buf = new StringBuffer(8192);
    private static String session, chunk;
    private static long chunkStartMono;
    private static int seq;
    private static boolean droppedLogged;

    private DriveLog() {}

    static void add(String line) {
        synchronized (buf) {
            if (buf.length() < 200000) buf.append(line).append('\n');
        }
    }

    /** 由 vwcn-io 周期调用，传入单调时钟 monoMs。 */
    static void flush(long monoMs) {
        String data;
        synchronized (buf) {
            if (buf.length() == 0) return;
            data = buf.toString();
            buf.setLength(0);
        }
        if (chunk == null || (monoMs - chunkStartMono) >= CHUNK_MS) {
            if (pending() >= MAX_PENDING) {
                if (!droppedLogged) {
                    droppedLogged = true;
                    Log.log("drivelog: " + MAX_PENDING + " chunks waiting, dropping data");
                }
                return;
            }
            droppedLogged = false;
            newChunk(monoMs);
        }
        append(chunk, data);
    }

    static void stop() {
        synchronized (buf) { buf.setLength(0); }
        if (session != null) Log.log("drivelog: stop " + session + " after " + seq + " chunks");
        session = null;
        chunk = null;
        seq = 0;
    }

    private static void newChunk(long monoMs) {
        boolean first = (session == null);
        if (first) {
            session = stamp();
            seq = 0;
            Log.log("drivelog: start " + session);
        }
        seq++;
        String s = String.valueOf(seq);
        while (s.length() < 5) s = "0" + s;
        chunk = "/tmp/drv_" + session + "_" + s + ".csv";
        chunkStartMono = monoMs;
        write(CUR, chunk + "\n", false);
        if (first) {
            append(chunk, "# VWClusterNav " + BuildInfo.VERSION + " drive log, session " + session
                + " (head-unit clock), start t_ms=" + System.currentTimeMillis()
                + "; empty = not available; ay in g, ax in m/s2; cons_unit 0=L/100km 1=km/L 2=L/h\n"
                + COLUMNS + "\n");
        }
    }

    private static int pending() {
        String[] l = new File("/tmp").list();
        int n = 0;
        if (l != null) {
            for (int i = 0; i < l.length; i++) {
                if (l[i].startsWith("drv_") && l[i].endsWith(".csv")) n++;
            }
        }
        return n;
    }

    private static String stamp() {
        Calendar c = Calendar.getInstance();
        return c.get(Calendar.YEAR) + two(c.get(Calendar.MONTH) + 1) + two(c.get(Calendar.DAY_OF_MONTH)) + "-"
            + two(c.get(Calendar.HOUR_OF_DAY)) + two(c.get(Calendar.MINUTE)) + two(c.get(Calendar.SECOND));
    }

    private static String two(int v) {
        return v < 10 ? "0" + v : String.valueOf(v);
    }

    private static void append(String f, String data) {
        write(f, data, true);
    }

    private static void write(String f, String data, boolean append) {
        FileWriter w = null;
        try {
            w = new FileWriter(f, append);
            w.write(data);
        } catch (Throwable t) {
        } finally {
            if (w != null) try { w.close(); } catch (Throwable ig) {}
        }
    }
}
