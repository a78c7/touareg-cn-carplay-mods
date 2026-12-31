/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import de.vw.mib.asl.framework.api.dsiproxy.DSIProxy;
import de.vw.mib.asl.framework.api.dsiproxy.DSIProxyFactory;
import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import org.dsi.ifc.base.DSIListener;

/**
 * 途锐仪表遥测采集与分发器（纯 Java 1.4 / class 48.0，动态 Proxy + 首帧 Field 缓存零 DTO 桩）。
 *
 * 1. 订阅 DSICarVehicleStates (14/15) 与 DSICarKombi (13 项行车电脑属性 + 独立机油温度) 及 ExtraDSI；
 * 2. 中频回调新增读取 blinkingState / highwayBlinkingState，实时驱动 TurnAssist360；
 * 3. 输出 n=<seq> ... 完整遥测行，追加 hdg / hdgs / incok / ssok / p360ok；
 * 4. 当 /dev/shmem/touareg_dash_shm 存在时经 UdpBridge 发送 D 包（单写者避免双写竞态），
 *    SHM 不存在时自动向后兼容回退原地写 /tmp/dash.state；
 * 5. 订阅管理由 vwcn-svc 负责，100ms 发送与 DriveLog 刷盘由 vwcn-io 负责（0 独立线程）。
 */
public final class Dash {
    static final String STATE = "/tmp/dash.state";
    static final String OFF = "/tmp/vwcn_dash_off";
    static final String LOG_ON = "/tmp/vwcn_log_on";
    static File bc2ResetReqFile = new File("/tmp/vwcn_bc2_reset");
    static File bc2ResetResFile = new File("/tmp/vwcn_bc2_res");
    static final int[] VS_ATTRS = new int[] { 14, 15 };
    // 机油单独订阅，补订时不打断其余行车电脑数据。
    static final int[] KO_ATTRS = new int[] { 4, 6, 8, 10, 11, 13, 14, 16, 17, 19, 23, 63, 65 };
    private static final long OIL_SLOW_MS = 180000L;
    private static final long[] OIL_RETRY_MS = { 15000L, 60000L, OIL_SLOW_MS };
    static final String[][] BK = new String[][] {
        { " ca=", " au=", " td=", " ts=", " tt=" },
        { " cr=", " cru=", " rd=", " rs=", " rt=" },
        { " cl=", " clu=", " ld=", " ls=", " lt=" }
    };

    private static final Dash INSTANCE = new Dash();

    // DSI 订阅句柄
    private Class vsCls, koCls;
    private Object vsSvc, koSvc;
    private Method mVsSet, mVsClear, mKoSet, mKoClear;
    private DSIListener vsl, kol;
    private volatile boolean subscribed;
    private volatile boolean logging;

    private boolean serviceInited;
    private boolean hasCluster;
    private boolean hasNetd;
    private long lastExtraRetryMs;

    private long n;
    private String lastLine = "";
    private long lastWriteMono;
    final Accel acc = new Accel();

    // 高频 DynamicVehicleInfoHighFrequent 首帧缓存 Field
    private boolean hfBound;
    private Field fPower, fTorque, fRpm, fVehSpd, fPedal, fBrake, fSteer, fAx, fAy;
    private Field fReal, fYaw;
    private Field[] fWheel = new Field[0];
    private Field fSpeedVal, fSpeedState;

    // R3 属性 14 实测行车 8–10 Hz，但 P 挡怠速/通电未打火(KL15=1)时原厂按变化节流，静默间隔常超过 2s。
    // 严格遵守 MonoTick 单调时钟原则（绝不用墙钟否决，免疫 GPS/NTP 跳变或回拨）：
    //   - TurnAssist360 (currentSpeed) 与非 P 挡/行车态始终严格 2s 过期；
    //   - 仅在已确认挂 P 挡(gm=1) + 表显/真速/四轮速全为 0 且订阅正常时，允许写遥测保持 0.0，
    //     一旦切出 P 挡、任意轮速 >0、收到 valid!=1 或 Java 假死(SHM 5s 单调时钟兜底)立即回退严格锁定。
    static final long SPEED_TTL_MS = 2000L;
    private static final long SPEED_DROP_LOG_COOLDOWN_MS = 60000L;
    private static final class SpeedSample {
        final float displayed, real;
        final long tick;
        SpeedSample(float displayed, float real, long tick) {
            this.displayed = displayed;
            this.real = real;
            this.tick = tick;
        }
    }
    private volatile SpeedSample speedSample;
    private volatile boolean gearProtected;
    private volatile boolean hadValidSpeed;
    private volatile int lastVehSpdState = Integer.MIN_VALUE;
    private volatile int lastRealSpdState = Integer.MIN_VALUE;
    private long lastSpdDropLogMono;

    private boolean isParkedStandstill(SpeedSample v) {
        if (!subscribed || lever != 1 || v == null) return false;
        if (Float.isNaN(v.displayed) || v.displayed != 0f) return false;
        if (!Float.isNaN(v.real) && v.real > 0f) return false;
        if (!Float.isNaN(wFL) && wFL > 0f) return false;
        if (!Float.isNaN(wFR) && wFR > 0f) return false;
        if (!Float.isNaN(wRL) && wRL > 0f) return false;
        if (!Float.isNaN(wRR) && wRR > 0f) return false;
        return true;
    }

    private void logSpeedDropped(String reason, long ageMs) {
        if (!hadValidSpeed) return;
        hadValidSpeed = false;
        long now = MonoTick.nowMs();
        if (lastSpdDropLogMono == 0L || (now - lastSpdDropLogMono) >= SPEED_DROP_LOG_COOLDOWN_MS) {
            lastSpdDropLogMono = now;
            Log.log("dash: speed dropped reason=" + reason + " age=" + ageMs
                + " vsSt=" + i0(lastVehSpdState) + " rsSt=" + i0(lastRealSpdState)
                + " gm=" + i0(lever) + " rpm=" + i0(rpm));
        }
    }

    private SpeedSample freshSpeed(boolean allowParkedHold) {
        SpeedSample v = speedSample;
        if (v == null) return null;
        long age = MonoTick.nowMs() - v.tick;
        if (age >= 0L && age < SPEED_TTL_MS) return v;
        if (allowParkedHold && age >= 0L && isParkedStandstill(v)) return v;
        if (allowParkedHold) logSpeedDropped("ttl", age);
        return null;
    }

    static float currentSpeed() {
        SpeedSample v = INSTANCE.freshSpeed(false);
        // TurnAssist360 consumes this limit check. Keep raw readings separate on the wire.
        if (v == null || Float.isNaN(v.displayed)) return Float.NaN;
        return v.real > v.displayed ? v.real : v.displayed;
    }

    // 中频 DynamicVehicleInfoMidFrequent 首帧缓存 Field
    private boolean mfBound;
    private Field fCurGear, fLever, fGbt;
    private Field fAcc, fAcTemp, fKickDown, fCoasting, fBraking;
    private Field fEspLight, fEdsDisp, fHdcColor;
    private Field fBrkHot1, fBrkHot2, fCoolWarn, fTransWarn;
    private Field fBlink, fHwyBlink;

    // 实时遥测状态（由 DSI 回调写，vwcn-io 读）
    volatile int accOn = Integer.MIN_VALUE;
    volatile float realSpeed = Float.NaN, yaw = Float.NaN, axRaw = Float.NaN, ayRaw = Float.NaN;
    volatile float wFL = Float.NaN, wFR = Float.NaN, wRL = Float.NaN, wRR = Float.NaN;
    volatile float cabinTemp = Float.NaN;
    volatile int cidFlags = Integer.MIN_VALUE;
    private volatile boolean seenPwr, seenTq;
    private int pwrZeroTrips, tqZeroTrips;

    volatile float power = Float.NaN, gxS = Float.NaN, gyS = Float.NaN, consumption = Float.NaN;
    volatile int rpm = Integer.MIN_VALUE, pedal = Integer.MIN_VALUE, steer = Integer.MIN_VALUE, range = Integer.MIN_VALUE;
    volatile float speed = Float.NaN, brake = Float.NaN, outside = Float.NaN;
    volatile int torque = Integer.MIN_VALUE, lever = Integer.MIN_VALUE, gear = Integer.MIN_VALUE;
    volatile int estGear = 0;
    private int candGear = 0, candHits = 0;
    // 2023 途锐 3.0T (ZF 8HP65A + 3.076 主减速比) 实车路测校准的 D1..D8 锁止态 rpm/spd 中心比值
    private static final float[] GEAR_RATIOS = new float[] {
        103.0f, 68.5f, 46.0f, 36.8f, 28.3f, 21.7f, 17.9f, 14.1f
    };
    volatile int gbt = Integer.MIN_VALUE, consUnit = Integer.MIN_VALUE, tank = Integer.MIN_VALUE;
    volatile float oil = Float.NaN, coolant = Float.NaN;
    volatile double odo = Double.NaN;
    private boolean odoLogged;

    final float[] bcAvg = new float[] { Float.NaN, Float.NaN, Float.NaN };
    final int[] bcUnit = new int[] { Integer.MIN_VALUE, Integer.MIN_VALUE, Integer.MIN_VALUE };
    final float[] bcDist = new float[] { Float.NaN, Float.NaN, Float.NaN };
    final float[] bcSpeed = new float[] { Float.NaN, Float.NaN, Float.NaN };
    final int[] bcMin = new int[] { Integer.MIN_VALUE, Integer.MIN_VALUE, Integer.MIN_VALUE };
    private final int[] loggedBcUnit = new int[] { Integer.MIN_VALUE, Integer.MIN_VALUE, Integer.MIN_VALUE };
    private final boolean[] loggedBcGeneral = new boolean[3];
    private int loggedConsUnit = Integer.MIN_VALUE;
    final OilSubscription oilSubscription = new OilSubscription();

    private Dash() {}

    /** 中频只在变化时推送；明确失效或挂 R 后，等新的有效非 R 挡再恢复仪表。 */
    static boolean isGearProtected() {
        return INSTANCE.gearProtected;
    }

    /** 探测无线控制台 touareg_netd 是否运行（不依赖 0700 权限的 wifi_dev 目录，Issue #32）。 */
    static boolean detectNetd() {
        String alivePath = "/tmp/netd_alive";
        try {
            String ov = System.getProperty("vwcn.netd_alive.path");
            if (ov != null && ov.length() > 0) alivePath = ov;
        } catch (Throwable ig) {}
        return new File(alivePath).exists()
            || new File("/tmp/touareg_netd.log").exists()
            || new File("/mnt/app/eso/bin/apps/wifi_dev/touareg_netd").exists();
    }

    /** 由 vwcn-svc 在开机 >= 8s 后每秒调用：管理订阅生命周期与 ExtraDSI 延迟重连。 */
    static void pollService(long now) {
        Altitude.poll(now);
        INSTANCE.stepService(now);
    }

    /** 仅用于主机单测注入模拟 DSICarKombi 服务。 */
    static void setTestKombi(Class cls, Object svc) {
        INSTANCE.koCls = cls;
        INSTANCE.koSvc = svc;
    }

    /** 由 vwcn-svc 每 250ms 轮询：响应 8080「我保养了」一键清零原车累计（BC2）临时请求，零常驻线程、零闪存写入。 */
    static void pollResetRequest() {
        File req = bc2ResetReqFile;
        if (req == null || !req.exists()) return;
        String token = "0";
        BufferedReader br = null;
        try {
            br = new BufferedReader(new FileReader(req));
            String line = br.readLine();
            if (line != null) {
                line = line.trim();
                if (line.length() > 0) token = line;
            }
        } catch (Throwable ig) {
        } finally {
            if (br != null) {
                try { br.close(); } catch (Throwable ig) {}
            }
            try { req.delete(); } catch (Throwable ig) {}
        }
        INSTANCE.executeBc2Reset(token);
    }

    private void executeBc2Reset(String token) {
        Class cls = koCls;
        Object svc = koSvc;
        try {
            if (cls == null) cls = Class.forName("org.dsi.ifc.carkombi.DSICarKombi");
            if (svc == null) {
                DSIProxy p = DSIProxyFactory.getDSIProxyAPI().getDSIProxy();
                if (p != null) svc = p.getService(null, cls);
            }
        } catch (Throwable t) {
            Log.log("dash: resetBCMenue bind err: " + t);
        }
        if (cls == null || svc == null) {
            Log.log("dash: resetBCMenue failed: DSICarKombi not ready");
            writeBc2ResetResult(token, false, "原车仪表服务尚未就绪，请点火几秒后再试");
            return;
        }
        int bc2Val;
        try {
            Field f = cls.getField("BCMENUE_TWO");
            bc2Val = f.getInt(null);
        } catch (Throwable tf) {
            String found = listBcMenueFields(cls);
            Log.log("dash: resetBCMenue aborted: missing BCMENUE_TWO (" + tf + ") fields=[" + found + "]");
            writeBc2ResetResult(token, false, "未找到原车 BCMENUE_TWO 常量（已记日志，未猜测调用）");
            return;
        }
        try {
            Method m = cls.getMethod("resetBCMenue", new Class[] { Integer.TYPE });
            m.invoke(svc, new Object[] { new Integer(bc2Val) });
            Log.log("dash: resetBCMenue(BCMENUE_TWO=" + bc2Val + ") invoked ok");
            writeBc2ResetResult(token, true, "已发送原车累计（BC2）清零指令（BCMENUE_TWO=" + bc2Val + "）");
        } catch (InvocationTargetException ite) {
            Throwable cause = ite.getTargetException();
            if (cause == null) cause = ite;
            Log.log("dash: resetBCMenue(BCMENUE_TWO=" + bc2Val + ") target err: " + cause);
            String cmsg = cause.getMessage();
            writeBc2ResetResult(token, false, "原车清零调用异常：" + (cmsg != null && cmsg.length() > 0 ? cmsg : cause.getClass().getName()));
        } catch (Throwable t) {
            Log.log("dash: resetBCMenue(BCMENUE_TWO=" + bc2Val + ") err: " + t);
            writeBc2ResetResult(token, false, "发送清零指令失败：" + t);
        }
    }

    private static String listBcMenueFields(Class cls) {
        StringBuffer sb = new StringBuffer();
        try {
            Field[] fs = cls.getFields();
            for (int i = 0; i < fs.length; i++) {
                String n = fs[i].getName();
                if (n != null && n.indexOf("BCMENUE") >= 0) {
                    if (sb.length() > 0) sb.append(',');
                    sb.append(n);
                    try {
                        sb.append('=').append(fs[i].getInt(null));
                    } catch (Throwable ig) {}
                }
            }
        } catch (Throwable ig) {}
        return sb.toString();
    }

    private static boolean writeUtf8File(File target, String content) {
        FileOutputStream fos = null;
        try {
            fos = new FileOutputStream(target, false);
            fos.write(content.getBytes("UTF-8"));
            fos.flush();
            return true;
        } catch (Throwable t) {
            return false;
        } finally {
            if (fos != null) {
                try { fos.close(); } catch (Throwable ig) {}
            }
        }
    }

    private static void writeBc2ResetResult(String token, boolean ok, String msg) {
        File res = bc2ResetResFile;
        if (res == null) return;
        String clean = (msg == null) ? "" : msg.replace('\r', ' ').replace('\n', ' ');
        String payload = token + "|" + (ok ? "1" : "0") + "|" + clean + "\n";
        File tmp = new File(res.getPath() + ".tmp");
        if (writeUtf8File(tmp, payload)) {
            if (!tmp.renameTo(res)) {
                writeUtf8File(res, payload);
                try { tmp.delete(); } catch (Throwable ig) {}
            }
        } else {
            writeUtf8File(res, payload);
        }
    }

    /** 由 vwcn-io 每 100ms 调用：发送最新遥测并刷新 DriveLog。 */
    static void tick100ms(long now) {
        if (!INSTANCE.subscribed) return;
        INSTANCE.write(now);
        if (INSTANCE.logging) {
            DriveLog.flush(now);
        }
    }

    static void shutdown() {
        if (INSTANCE.subscribed) {
            INSTANCE.unsubscribe();
        }
        if (INSTANCE.logging) {
            INSTANCE.logging = false;
            DriveLog.stop();
        }
    }

    private void stepService(long now) {
        if (!serviceInited) {
            serviceInited = true;
            hasCluster = new File("/mnt/app/eso/bin/apps/cluster/cl_render").exists();
            hasNetd = detectNetd();
            Log.log("dash: ready (cluster=" + hasCluster + " netd=" + hasNetd + ")");
        }
        if (!hasNetd && detectNetd()) {
            hasNetd = true;
            Log.log("dash: netd detected late -> keeping telemetry alive");
        }
        boolean log = new File(LOG_ON).exists();
        if (log != logging) {
            logging = log;
            if (!log) DriveLog.stop();
            Log.log("dash: drive log " + (log ? "on" : "off"));
        }
        boolean overlayOn = hasCluster
            && (new File("/mnt/app/eso/bin/apps/cluster/dash_overlay").exists()
                || new File("/tmp/dash_overlay").exists());
        boolean offroadOn = hasCluster
            && (new File("/mnt/app/eso/bin/apps/cluster/offroad_auto").exists()
                || new File("/tmp/offroad_auto").exists()
                || new File("/tmp/offroad_force").exists());
        boolean showing = hasCluster && (Rebind.hold != null || Rebind.streamHold != null);
        boolean want = (showing || Rebind.hasDeferredDisplay() || overlayOn || offroadOn || hasNetd || logging
            || TurnAssist360.isEnabled() || new File("/tmp/dash_on").exists())
            && !new File(OFF).exists();
        if (want && !subscribed) {
            subscribe(now);
            lastExtraRetryMs = now;
        } else if (!want && subscribed) {
            unsubscribe();
        } else if (subscribed && (now - lastExtraRetryMs) >= 5000L) {
            lastExtraRetryMs = now;
            oilSubscription.poll(now);
            ExtraDSI.retryPending();
        }
    }

    private void subscribe(long now) {
        try {
            DSIProxy p = DSIProxyFactory.getDSIProxyAPI().getDSIProxy();
            if (p == null) return;
            if (vsCls == null) vsCls = Class.forName("org.dsi.ifc.carvehiclestates.DSICarVehicleStates");
            if (koCls == null) koCls = Class.forName("org.dsi.ifc.carkombi.DSICarKombi");
            Class vslCls = Class.forName("org.dsi.ifc.carvehiclestates.DSICarVehicleStatesListener");
            Class kolCls = Class.forName("org.dsi.ifc.carkombi.DSICarKombiListener");

            if (vsSvc == null) vsSvc = p.getService(null, vsCls);
            if (koSvc == null) koSvc = p.getService(null, koCls);
            if (vsSvc == null || koSvc == null) return;

            if (mVsSet == null) mVsSet = Reflect.findNotifMethod(vsCls, "setNotification");
            if (mVsClear == null) mVsClear = Reflect.findNotifMethod(vsCls, "clearNotification");
            if (mKoSet == null) mKoSet = Reflect.findNotifMethod(koCls, "setNotification");
            if (mKoClear == null) mKoClear = Reflect.findNotifMethod(koCls, "clearNotification");

            if (vsl == null) vsl = (DSIListener) Reflect.newProxy(vslCls, new VsHandler());
            if (kol == null) kol = (DSIListener) Reflect.newProxy(kolCls, new KoHandler());

            mVsSet.invoke(vsSvc, new Object[] { VS_ATTRS, vsl });
            mKoSet.invoke(koSvc, new Object[] { KO_ATTRS, kol });
            ExtraDSI.subscribeAll();
            subscribed = true;
            oilSubscription.start(kolCls, now);
            Log.log("dash: subscribed");
        } catch (Throwable t) {
            Log.log("dash subscribe failed: " + t);
        }
    }

    private void unsubscribe() {
        oilSubscription.stop();
        try {
            if (vsSvc != null && vsl != null && mVsClear != null) {
                mVsClear.invoke(vsSvc, new Object[] { VS_ATTRS, vsl });
            }
        } catch (Throwable t) { Log.log("dash clear vs: " + t); }
        try {
            if (koSvc != null && kol != null && mKoClear != null) {
                mKoClear.invoke(koSvc, new Object[] { KO_ATTRS, kol });
            }
        } catch (Throwable t) { Log.log("dash clear kombi: " + t); }
        try { ExtraDSI.unsubscribeAll(); } catch (Throwable t) { Log.log("dash clear extradsi: " + t); }
        withdrawTelemetry();
        Log.log("dash: unsubscribed");
    }

    // 与 vwcn-io 串行，防止退订前已排队的旧帧覆盖撤回帧。
    private synchronized void withdrawTelemetry() {
        subscribed = false;
        lastLine = "";
        invalidateSpeed();
        invalidateGear();
        // SHM 路径主动撤回上一帧的速度/挡位，文件兼容路径直接撤下。
        if (UdpBridge.isShmPresent()) {
            long seq = ++n;
            UdpBridge.sendDash(seq, "n=" + seq);
        } else {
            new File(STATE).delete();
        }
    }

    private void updateEstGear() {
        if (lever < 4 || lever > 13) {
            estGear = 0;
            candGear = 0;
            candHits = 0;
            return;
        }
        if (gear >= 1 && gear <= 8) {
            estGear = gear;
            return;
        }
        if (Float.isNaN(speed) || speed < 2.5f) {
            estGear = 1;
            candGear = 1;
            candHits = 0;
            return;
        }
        if (rpm == Integer.MIN_VALUE || rpm < 750 || speed < 6.5f) {
            if (estGear == 0) estGear = 1;
            return;
        }
        if (pedal != Integer.MIN_VALUE && pedal == 0 && rpm < 960 && speed > 42.0f && estGear >= 4) {
            return;
        }
        float r = ((float) rpm) / speed;
        int best = 0;
        float bestErr = 999.0f;
        for (int i = 0; i < GEAR_RATIOS.length; i++) {
            float err = Math.abs(r - GEAR_RATIOS[i]) / GEAR_RATIOS[i];
            if (err < bestErr) {
                bestErr = err;
                best = i + 1;
            }
        }
        if (bestErr <= 0.085f) {
            if (best == candGear) {
                candHits++;
                if (candHits >= 2) estGear = best;
            } else {
                candGear = best;
                candHits = 1;
            }
        } else if (estGear == 0 && best > 0 && bestErr <= 0.22f) {
            estGear = best;
        }
    }

    private int effectiveGear() {
        return (gear >= 1 && gear <= 8) ? gear : estGear;
    }

    private boolean powerAvailable() {
        return seenPwr || (ExtraDSI.pwrOpt != 0 && pwrZeroTrips < 30);
    }

    private boolean torqueAvailable() {
        return seenTq || (ExtraDSI.tqOpt != 0 && tqZeroTrips < 30);
    }

    private synchronized void write(long nowMono) {
        if (!subscribed) return;
        boolean pOk = powerAvailable();
        boolean tOk = torqueAvailable();
        StringBuffer b = new StringBuffer(680);
        b.append(" pok=").append(pOk ? 1 : 0).append(" tqok=").append(tOk ? 1 : 0);
        if (pOk && !Float.isNaN(power)) b.append(" p=").append(round1(power));
        if (tOk && torque != Integer.MIN_VALUE) b.append(" tq=").append(torque);
        if (rpm != Integer.MIN_VALUE) b.append(" rpm=").append(rpm);
        SpeedSample sample = freshSpeed(true);
        if (sample != null) {
            if (!Float.isNaN(sample.displayed)) b.append(" spd=").append(round1(sample.displayed));
            if (!Float.isNaN(sample.real)) b.append(" rspd=").append(round1(sample.real));
        }
        if (!Float.isNaN(yaw) && yaw >= -360f && yaw <= 360f) b.append(" yaw=").append(round1(yaw));
        if (pedal != Integer.MIN_VALUE) b.append(" ped=").append(pedal);
        if (!Float.isNaN(brake)) b.append(" brk=").append(round1(brake));
        if (steer != Integer.MIN_VALUE) b.append(" str=").append(steer);
        if (!Float.isNaN(gxS)) b.append(" gx=").append(round2(gxS));
        if (!Float.isNaN(gyS)) b.append(" gy=").append(round2(gyS));
        int gm = lever;
        if (gm != Integer.MIN_VALUE) {
            b.append(" gm=").append(gm);
            if ((sample != null && !Float.isNaN(sample.displayed)) || (gear >= 1 && gear <= 8))
                b.append(" gc=").append(effectiveGear());
        }
        if (gbt != Integer.MIN_VALUE) b.append(" gbt=").append(gbt);
        float oilC = oil; // 回调可能同时撤回读数，避免第二次读取 NaN 被舍入为 0。
        if (!Float.isNaN(oilC)) b.append(" oil=").append(Math.round(oilC));
        if (!Float.isNaN(coolant)) b.append(" cool=").append(Math.round(coolant));
        if (!Float.isNaN(cabinTemp)) b.append(" cab=").append(round1(cabinTemp));
        if (!Float.isNaN(consumption)) b.append(" cv=").append(round1(consumption)).append(" cu=").append(consUnit);
        if (tank != Integer.MIN_VALUE) b.append(" tank=").append(tank);
        if (!Float.isNaN(outside)) b.append(" out=").append(Math.round(outside));
        if (range != Integer.MIN_VALUE) b.append(" rng=").append(range);
        if (accOn != Integer.MIN_VALUE) b.append(" acc=").append(accOn);
        if (cidFlags != Integer.MIN_VALUE) b.append(" cf=").append(cidFlags);
        if (!Float.isNaN(wFL)) b.append(" wfl=").append(round1(wFL));
        if (!Float.isNaN(wFR)) b.append(" wfr=").append(round1(wFR));
        if (!Float.isNaN(wRL)) b.append(" wrl=").append(round1(wRL));
        if (!Float.isNaN(wRR)) b.append(" wrr=").append(round1(wRR));
        if (!Double.isNaN(odo)) b.append(" odo=").append(Math.floor(odo * 10.0 + 0.5) / 10.0);
        if (!Float.isNaN(acc.last)) b.append(" t1=").append(round2(acc.last));
        if (!Float.isNaN(acc.best)) b.append(" t1b=").append(round2(acc.best));
        if (!Float.isNaN(acc.running)) b.append(" t1r=").append(round1(acc.running));
        if (pOk && !Float.isNaN(acc.pMax)) b.append(" pmx=").append(round1(acc.pMax));
        if (tOk && acc.tqMax != Integer.MIN_VALUE) b.append(" tqx=").append(acc.tqMax);
        if (!Float.isNaN(acc.gMax)) b.append(" gmx=").append(round2(acc.gMax));
        for (int m = 0; m < 3; m++) {
            if (!Float.isNaN(bcAvg[m])) b.append(BK[m][0]).append(round1(bcAvg[m])).append(BK[m][1]).append(bcUnit[m]);
            if (!Float.isNaN(bcDist[m])) b.append(BK[m][2]).append(round1(bcDist[m]));
            if (!Float.isNaN(bcSpeed[m])) b.append(BK[m][3]).append(round1(bcSpeed[m]));
            if (bcMin[m] != Integer.MIN_VALUE) b.append(BK[m][4]).append(bcMin[m]);
        }
        // 原厂真实传感器扩展项（四轮胎压、俯仰/侧倾角、海拔）
        if (!Float.isNaN(ExtraDSI.tpFL)) b.append(" tpfl=").append(round1(ExtraDSI.tpFL));
        if (!Float.isNaN(ExtraDSI.tpFR)) b.append(" tpfr=").append(round1(ExtraDSI.tpFR));
        if (!Float.isNaN(ExtraDSI.tpRL)) b.append(" tprl=").append(round1(ExtraDSI.tpRL));
        if (!Float.isNaN(ExtraDSI.tpRR)) b.append(" tprr=").append(round1(ExtraDSI.tpRR));
        if (ExtraDSI.tpWarn != 0) b.append(" tpst=").append(ExtraDSI.tpWarn);
        if (ExtraDSI.inclineOk != 0 && !Float.isNaN(ExtraDSI.pitchDeg)) b.append(" pitch=").append(round1(ExtraDSI.pitchDeg));
        if (ExtraDSI.inclineOk != 0 && !Float.isNaN(ExtraDSI.rollDeg)) b.append(" roll=").append(round1(ExtraDSI.rollDeg));
        int height = Altitude.current();
        if (height != Integer.MIN_VALUE) b.append(" alt=").append(height);
        // v25.0 追加：越野罗盘真航向角、无空悬倾角能力、自动启停能力、360 泊车能力
        if (ExtraDSI.headingDeg >= 0 && ExtraDSI.headingDeg < 360) b.append(" hdg=").append(ExtraDSI.headingDeg);
        if (ExtraDSI.headingSym != Integer.MIN_VALUE) b.append(" hdgs=").append(ExtraDSI.headingSym);
        if (ExtraDSI.inclineOk >= 0) b.append(" incok=").append(ExtraDSI.inclineOk);
        if (AutoStartStop.ssOk >= 0) b.append(" ssok=").append(AutoStartStop.ssOk);
        if (TurnAssist360.p360Ok >= 0) b.append(" p360ok=").append(TurnAssist360.p360Ok);
        // 越野全屏仪表真实 DSI 遥测字段（驾驶模式、空悬 5 档/四角高度、侧倾阈值、原车昼夜）
        if (ExtraDSI.driveProfileId >= 0) b.append(" dmode=").append(ExtraDSI.driveProfileId);
        b.append(" offr=").append(ExtraDSI.offroadActive);
        if (ExtraDSI.suspOk >= 0) b.append(" sok=").append(ExtraDSI.suspOk);
        int slvl = ExtraDSI.suspCur;
        if (slvl == 0) {
            if (ExtraDSI.suspLoading) slvl = 1;
            else if (ExtraDSI.suspLift) slvl = 5;
        }
        if (slvl > 0) b.append(" slvl=").append(slvl);
        if (ExtraDSI.suspTgt > 0) b.append(" stgt=").append(ExtraDSI.suspTgt);
        if (ExtraDSI.suspMove > 0) b.append(" smov=").append(ExtraDSI.suspMove);
        if (ExtraDSI.shFL >= 0 && ExtraDSI.shFR >= 0 && ExtraDSI.shRL >= 0 && ExtraDSI.shRR >= 0) {
            b.append(" sh=").append(ExtraDSI.shFL).append(',').append(ExtraDSI.shFR)
                .append(',').append(ExtraDSI.shRL).append(',').append(ExtraDSI.shRR);
        }
        if (ExtraDSI.rollSoftWarn > 0) b.append(" rsw=").append(ExtraDSI.rollSoftWarn);
        if (ExtraDSI.rollHardWarn > 0) b.append(" rhw=").append(ExtraDSI.rollHardWarn);
        if (ExtraDSI.carNight >= 0) b.append(" dng=").append(ExtraDSI.carNight);

        String body = b.toString();
        if (body.equals(lastLine) && (nowMono - lastWriteMono) < 1000L) return;
        lastLine = body;
        lastWriteMono = nowMono;

        long seq = ++n;
        String line = "n=" + seq + body;
        if (UdpBridge.isShmPresent()) {
            if (UdpBridge.sendDash(seq, line)) return;
        }
        UdpBridge.writeFallbackFile(STATE, line + "\n");
    }

    private static String round1(float f) {
        long v = Math.round(f * 10f);
        StringBuffer s = new StringBuffer();
        if (v < 0) { s.append('-'); v = -v; }
        return s.append(v / 10).append('.').append(v % 10).toString();
    }

    private static String round2(float f) {
        long v = Math.round(f * 100f);
        StringBuffer s = new StringBuffer();
        if (v < 0) { s.append('-'); v = -v; }
        s.append(v / 100).append('.');
        long r = v % 100;
        if (r < 10) s.append('0');
        return s.append(r).toString();
    }

    private static float getFloatF(Field f, Object o) {
        if (f == null || o == null) return Float.NaN;
        try {
            Class t = f.getType();
            if (t == Float.TYPE) return f.getFloat(o);
            if (t == Double.TYPE) return (float) f.getDouble(o);
            if (t == Integer.TYPE) return (float) f.getInt(o);
            if (t == Short.TYPE) return (float) f.getShort(o);
            if (t == Byte.TYPE) return (float) f.getByte(o);
            Object v = f.get(o);
            if (v instanceof Number) return ((Number) v).floatValue();
            if (v != null) {
                try {
                    Object sv = v.getClass().getField("speedValue").get(v);
                    if (sv instanceof Number) return ((Number) sv).floatValue();
                } catch (Throwable ig) {}
                try {
                    Object tv = v.getClass().getField("temperatureValue").get(v);
                    if (tv instanceof Number) return ((Number) tv).floatValue();
                } catch (Throwable ig) {}
            }
        } catch (Throwable ig) {}
        return Float.NaN;
    }

    private static int getIntF(Field f, Object o, int defVal) {
        if (f == null || o == null) return defVal;
        try {
            Class t = f.getType();
            if (t == Integer.TYPE) return f.getInt(o);
            if (t == Byte.TYPE) return (int) f.getByte(o);
            if (t == Short.TYPE) return (int) f.getShort(o);
            Object v = f.get(o);
            if (v instanceof Number) return ((Number) v).intValue();
        } catch (Throwable ig) {}
        return defVal;
    }

    private static int getFlagF(Field f, Object o) {
        if (f == null || o == null) return Integer.MIN_VALUE;
        try {
            Class t = f.getType();
            if (t == Boolean.TYPE) return f.getBoolean(o) ? 1 : 0;
            if (t == Integer.TYPE) return f.getInt(o) != 0 ? 1 : 0;
            if (t == Byte.TYPE) return f.getByte(o) != 0 ? 1 : 0;
            Object v = f.get(o);
            if (v instanceof Boolean) return ((Boolean) v).booleanValue() ? 1 : 0;
            if (v instanceof Number) return ((Number) v).intValue() != 0 ? 1 : 0;
        } catch (Throwable ig) {}
        return Integer.MIN_VALUE;
    }

    private float readSpeed(Field source, Object d, boolean isReal) {
        if (source == null) return Float.NaN;
        try {
            Object obj = source.get(d);
            if (obj == null) return Float.NaN;
            float value;
            if (obj instanceof Number) {
                if (isReal) lastRealSpdState = 1; else lastVehSpdState = 1;
                value = ((Number) obj).floatValue();
            } else {
                if (fSpeedVal == null || fSpeedVal.getDeclaringClass() != obj.getClass()) {
                    fSpeedVal = obj.getClass().getField("speedValue");
                    fSpeedState = Reflect.findField(obj.getClass(), "speedValueState");
                }
                // MH2p CarBCSpeed 的 speedValueState=1 有效；兼容旧接口仅提供数值。
                if (fSpeedState != null) {
                    int st = fSpeedState.getInt(obj);
                    if (isReal) lastRealSpdState = st; else lastVehSpdState = st;
                    if (st != 1) return Float.NaN;
                } else {
                    if (isReal) lastRealSpdState = 1; else lastVehSpdState = 1;
                }
                value = fSpeedVal.getFloat(obj);
            }
            return value >= 0f && value <= 400f ? value : Float.NaN;
        } catch (Throwable t) {
            return Float.NaN;
        }
    }

    private void invalidateSpeed() {
        speedSample = null;
        speed = realSpeed = Float.NaN;
        hadValidSpeed = false;
        estGear = candGear = candHits = 0;
    }

    private void invalidateGear() {
        gearProtected = true;
        lever = gear = Integer.MIN_VALUE;
        estGear = candGear = candHits = 0;
        TurnAssist360.onMidFrequent(-1, false, Integer.MIN_VALUE);
    }

    private void bindHf(Object d) {
        hfBound = true;
        try {
            Field[] fs = d.getClass().getFields();
            StringBuffer b = new StringBuffer("dash: HF fields");
            Field[] w = new Field[4];
            int nw = 0;
            String[] order = new String[] { "frontleft", "frontright", "rearleft", "rearright" };
            for (int i = 0; i < fs.length; i++) {
                String fn = fs[i].getName(), low = fn.toLowerCase();
                Object v = null;
                try { v = fs[i].get(d); } catch (Throwable ig) {}
                b.append(' ').append(fn).append('=').append(v);
                if (fn.equals("currentOutputPower")) fPower = fs[i];
                else if (fn.equals("currentTorque")) fTorque = fs[i];
                else if (fn.equals("engineSpeed")) fRpm = fs[i];
                else if (fn.equals("vehicleSpeed")) fVehSpd = fs[i];
                else if (fn.equals("acceleratorPosition")) fPedal = fs[i];
                else if (fn.equals("brakePressure")) fBrake = fs[i];
                else if (fn.equals("wheelAngle")) fSteer = fs[i];
                else if (fn.equals("longitudinalAcceleration")) fAx = fs[i];
                else if (fn.equals("lateralAcceleration")) fAy = fs[i];
                else if (fn.equals("realVehicleSpeed")) fReal = fs[i];
                else if (fn.equals("yawRate")) fYaw = fs[i];
                else if (low.indexOf("wheel") >= 0 && (low.indexOf("velocity") >= 0 || low.indexOf("speed") >= 0)) {
                    for (int k = 0; k < 4; k++) {
                        if (low.endsWith(order[k]) && w[k] == null) { w[k] = fs[i]; nw++; }
                    }
                }
            }
            Log.log(b.toString());
            if (nw == 4) fWheel = w;
            Log.log("dash: real speed " + (fReal != null) + ", yaw " + (fYaw != null) + ", wheel speeds " + nw);
        } catch (Throwable t) {
            Log.log("dash: HF reflect failed " + t);
        }
    }

    private void bindMf(Object d) {
        mfBound = true;
        try {
            Field[] fs = d.getClass().getFields();
            StringBuffer b = new StringBuffer("dash: MF fields");
            for (int i = 0; i < fs.length; i++) {
                String fn = fs[i].getName();
                Object v = null;
                try { v = fs[i].get(d); } catch (Throwable ig) {}
                b.append(' ').append(fn).append('=').append(v);
                if (fn.equals("currentGear")) fCurGear = fs[i];
                else if (fn.equals("automaticGearShiftTransMode")) fLever = fs[i];
                else if (fn.equals("gearboxOilTemperature")) fGbt = fs[i];
                else if (fn.equalsIgnoreCase("aCCIsActive")) fAcc = fs[i];
                else if (fn.equals("acInteriorTemperature")) fAcTemp = fs[i];
                else if (fn.equals("acceleratorKickDown")) fKickDown = fs[i];
                else if (fn.equals("coastingIsActive")) fCoasting = fs[i];
                else if (fn.equals("driverIsBraking")) fBraking = fs[i];
                else if (fn.equals("espLight")) fEspLight = fs[i];
                else if (fn.equals("edsDisplay")) fEdsDisp = fs[i];
                else if (fn.equals("hdcColor")) fHdcColor = fs[i];
                else if (fn.equals("espStatusBrakeTemperature01")) fBrkHot1 = fs[i];
                else if (fn.equals("espStatusBrakeTemperature02")) fBrkHot2 = fs[i];
                else if (fn.equals("coolantFluidWarningLamp")) fCoolWarn = fs[i];
                else if (fn.equals("transmissionAdditionalWarnings")) fTransWarn = fs[i];
                else if (fn.equals("blinkingState")) fBlink = fs[i];
                else if (fn.equals("highwayBlinkingState")) fHwyBlink = fs[i];
            }
            Log.log(b.toString());
            Log.log("dash: acc=" + (fAcc != null) + " cab=" + (fAcTemp != null)
                + " blink=" + (fBlink != null) + " hwyBlink=" + (fHwyBlink != null));
        } catch (Throwable t) {
            Log.log("dash: MF reflect failed " + t);
        }
    }

    private static String f1(float v) { return Float.isNaN(v) ? "" : round1(v); }
    private static String f2(float v) { return Float.isNaN(v) ? "" : round2(v); }
    private static String i0(int v) { return v == Integer.MIN_VALUE ? "" : String.valueOf(v); }

    private void logLine(long nowWall, Object d) {
        float oilC = oil;
        StringBuffer b = new StringBuffer(260);
        b.append(nowWall).append(',').append(f1(speed)).append(',').append(f1(realSpeed)).append(',').append(i0(rpm))
         .append(',').append(f1(power)).append(',').append(i0(torque)).append(',').append(i0(pedal))
         .append(',').append(f1(brake)).append(',').append(i0(steer)).append(',').append(f1(yaw))
         .append(',').append(f2(axRaw)).append(',').append(f2(ayRaw)).append(',').append(i0(lever))
         .append(',').append(i0(effectiveGear())).append(',').append(i0(gbt)).append(',').append(Float.isNaN(oilC) ? "" : String.valueOf(Math.round(oilC)))
         .append(',').append(Float.isNaN(coolant) ? "" : String.valueOf(Math.round(coolant)))
         .append(',').append(f1(consumption)).append(',').append(i0(consUnit)).append(',').append(i0(tank))
         .append(',').append(Float.isNaN(outside) ? "" : String.valueOf(Math.round(outside))).append(',').append(i0(range));
        for (int k = 0; k < 4; k++) b.append(',').append(k < fWheel.length ? f1(getFloatF(fWheel[k], d)) : "");
        b.append(',').append(i0(accOn))
         .append(',').append(f1(ExtraDSI.pitchDeg)).append(',').append(f1(ExtraDSI.rollDeg)).append(',').append(i0(Altitude.current()))
         .append(',').append(f2(ExtraDSI.tpFL)).append(',').append(f2(ExtraDSI.tpFR))
         .append(',').append(f2(ExtraDSI.tpRL)).append(',').append(f2(ExtraDSI.tpRR));
        DriveLog.add(b.toString());
    }

    private void onHf(Object d, int valid) {
        if (d == null || valid != 1) {
            logSpeedDropped("valid", 0L);
            invalidateSpeed();
            return;
        }
        long nowTick = MonoTick.nowMs();
        long nowWall = System.currentTimeMillis();
        if (!hfBound) bindHf(d);
        power = getFloatF(fPower, d);
        torque = getIntF(fTorque, d, Integer.MIN_VALUE);
        rpm = getIntF(fRpm, d, Integer.MIN_VALUE);
        speed = readSpeed(fVehSpd, d, false);
        realSpeed = readSpeed(fReal, d, true);
        if (!Float.isNaN(speed)) {
            hadValidSpeed = true;
        } else {
            logSpeedDropped("state", 0L);
        }
        speedSample = new SpeedSample(speed, realSpeed, nowTick);
        pedal = getIntF(fPedal, d, Integer.MIN_VALUE);
        brake = getFloatF(fBrake, d);
        steer = getIntF(fSteer, d, Integer.MIN_VALUE);
        updateEstGear();

        float ax = getFloatF(fAx, d);
        float ay = getFloatF(fAy, d);
        if (!Float.isNaN(ax) && !Float.isNaN(ay)) {
            float gx = ax / 9.81f, gy = ay;
            float px = gxS, py = gyS;
            gxS = Float.isNaN(px) ? gx : px + 0.5f * (gx - px);
            gyS = Float.isNaN(py) ? gy : py + 0.5f * (gy - py);
            axRaw = ax;
            ayRaw = ay;
        }
        yaw = getFloatF(fYaw, d);
        if (fWheel != null && fWheel.length == 4) {
            float v0 = getFloatF(fWheel[0], d), v1 = getFloatF(fWheel[1], d),
                  v2 = getFloatF(fWheel[2], d), v3 = getFloatF(fWheel[3], d);
            wFL = (!Float.isNaN(v0) && v0 >= 0f && v0 <= 400f) ? v0 : Float.NaN;
            wFR = (!Float.isNaN(v1) && v1 >= 0f && v1 <= 400f) ? v1 : Float.NaN;
            wRL = (!Float.isNaN(v2) && v2 >= 0f && v2 <= 400f) ? v2 : Float.NaN;
            wRR = (!Float.isNaN(v3) && v3 >= 0f && v3 <= 400f) ? v3 : Float.NaN;
        }
        if (!Float.isNaN(power) && (power > 0.5f || power < -0.5f)) {
            seenPwr = true;
            pwrZeroTrips = 0;
        } else if (!seenPwr && rpm >= 1300 && !Float.isNaN(speed) && speed >= 12.0f && pwrZeroTrips < 100) {
            pwrZeroTrips++;
        }
        if (torque != Integer.MIN_VALUE && (torque > 2 || torque < -2)) {
            seenTq = true;
            tqZeroTrips = 0;
        } else if (!seenTq && rpm >= 1300 && !Float.isNaN(speed) && speed >= 12.0f && tqZeroTrips < 100) {
            tqZeroTrips++;
        }
        acc.speed(nowWall, Float.isNaN(realSpeed) ? speed : realSpeed);
        if (powerAvailable()) acc.power(nowWall, power);
        if (torqueAvailable()) acc.torque(nowWall, torque);
        acc.g(gxS, gyS);
        if (logging) logLine(nowWall, d);
    }

    /**
     * DSICarVehicleStates EDSDISPLAY 枚举：
     * 0=NODISPLAY, 1=EDSNOTACTIVE（非激活！）, 2=FRONTAXLE, 3=REARAXLE, 4=FRONTREARAXLE, 5=OVERTEMP, 6=ERROR。
     */
    static boolean isEdsActive(int eds) {
        return eds >= 2 && eds <= 5;
    }

    /**
     * DSICarVehicleStates 刹车高温判定：
     * espStatusBrakeTemperature01 为布尔/0-1 标志；
     * espStatusBrakeTemperature02：0=INIT, 1=COLD, 2=WARM, 3=HOT, 4=OVERHEATED, 5=WET, 7=ERROR。
     */
    static boolean isBrakeOverheat(int brkHot1, int brkHot2) {
        return brkHot1 == 1 || brkHot2 == 3 || brkHot2 == 4;
    }

    /**
     * 读取 CarBC* 结构体状态位：字段存在时仅接受 state == 1，缺该字段时向后兼容放行。
     */
    private static boolean isBcStateValid(Object obj, String stateField) {
        if (obj == null) return false;
        int st = Reflect.readInt(obj, stateField, Integer.MIN_VALUE);
        if (st == Integer.MIN_VALUE && !"state".equals(stateField)) {
            st = Reflect.readInt(obj, "state", Integer.MIN_VALUE);
        }
        return st == Integer.MIN_VALUE || st == 1;
    }

    private void onMf(Object d, int valid) {
        if (d == null || valid != 1) {
            invalidateGear();
            return;
        }
        if (!mfBound) bindMf(d);
        accOn = getFlagF(fAcc, d);
        int nextLever = getIntF(fLever, d, Integer.MIN_VALUE);
        if (nextLever < 1 || nextLever > 13) {
            invalidateGear();
        } else {
            gearProtected = nextLever == 2;
            gear = getIntF(fCurGear, d, Integer.MIN_VALUE);
            lever = nextLever;
            int blink = getIntF(fBlink, d, -1);
            int hwy = getFlagF(fHwyBlink, d);
            TurnAssist360.onMidFrequent(blink, hwy == 1, nextLever);
        }
        int rawGbt = getIntF(fGbt, d, Integer.MIN_VALUE);
        gbt = (rawGbt >= -40 && rawGbt < 210) ? rawGbt : Integer.MIN_VALUE;
        float ct = getFloatF(fAcTemp, d);
        if (!Float.isNaN(ct) && ct >= -40f && ct <= 85f) cabinTemp = ct;
        int cf = 0;
        if (getFlagF(fKickDown, d) == 1) cf |= (1 << 0);
        if (getFlagF(fCoasting, d) == 1) cf |= (1 << 1);
        if (getFlagF(fBraking, d)  == 1) cf |= (1 << 2);
        if (getFlagF(fEspLight, d) == 1) cf |= (1 << 3);
        if (isEdsActive(getIntF(fEdsDisp, d, 0))) cf |= (1 << 4);
        if (getFloatF(fHdcColor, d) > 0f) cf |= (1 << 5);
        if (isBrakeOverheat(getFlagF(fBrkHot1, d), getIntF(fBrkHot2, d, 0))) cf |= (1 << 6);
        if (getFlagF(fCoolWarn, d) == 1) cf |= (1 << 7);
        if (getFloatF(fTransWarn, d) > 0f) cf |= (1 << 8);
        cidFlags = cf;
    }

    private static float validTempNum(Object v) {
        if (!(v instanceof Number)) return Float.NaN;
        float fv = ((Number) v).floatValue();
        return (Float.isNaN(fv) || Float.isInfinite(fv) || fv < -100f || fv > 300f) ? Float.NaN : fv;
    }

    private static float readTempVal(Object t) {
        if (t == null) return Float.NaN;
        if (Reflect.readInt(t, "state", 0) != 1) return Float.NaN;
        return validTempNum(Reflect.readMember(t, "temperatureValue"));
    }

    /** vwcn-svc 管理订阅。DSI 回调只更新读数和重试时间，不在回调里发起订阅。 */
    final class OilSubscription implements InvocationHandler {
        private Class listenerType;
        private Object service;
        private int[] attrs;
        private DSIListener listener;
        private boolean setFailed, registeredSeen, confirmed, rebindRetryUsed;
        private boolean clearing, clearingValid, clearingCold;
        private long retryAt, carryExpireAt, lastRejectLog, lastSuccessLog, lastErrorLog;
        private int retries, gen;
        private String reason;

        void start(Class type, long now) {
            int myGen;
            synchronized (this) {
                myGen = ++gen;
                listenerType = type;
                int id = Reflect.resolveIntConst(koCls, "ATTR_BCOILTEMPERATUREVALUE", 64);
                attrs = new int[] { id > 0 ? id : 64 };
                service = koSvc;
                listener = null;
                setFailed = registeredSeen = confirmed = rebindRetryUsed = false;
                clearing = clearingValid = clearingCold = false;
                retries = 0;
                carryExpireAt = lastRejectLog = lastSuccessLog = lastErrorLog = 0L;
                reason = "no callback";
                oil = Float.NaN;
                retryAt = now + OIL_RETRY_MS[0];
            }
            bind(null, now, myGen);
        }

        private void bind(DSIListener reuse, long now, int myGen) {
            DSIListener next;
            Object svc;
            int[] ids;
            synchronized (this) {
                if (gen != myGen) return;
                svc = service;
                ids = attrs;
            }
            try {
                next = reuse != null ? reuse : (DSIListener)Reflect.newProxy(listenerType, this);
            } catch (Throwable t) {
                synchronized (this) {
                    if (gen != myGen) return;
                    setFailed = true;
                    confirmed = false;
                    carryExpireAt = 0L;
                    oil = Float.NaN;
                    reason = "subscribe failed";
                    if (retryAt == 0L) retryAt = now + OIL_SLOW_MS;
                }
                Log.log("dash: oil subscribe failed attr=" + ids[0] + " " + t);
                return;
            }
            synchronized (this) {
                if (gen != myGen) return;
                listener = next;
                confirmed = false;
                registeredSeen = false;
                if (reason == null || "cold".equals(reason)) reason = "no callback";
                // 连续注册失败耗尽重试后，首次恢复仍可能漏掉首帧。再留一次低频补订。
                if (setFailed && retryAt == 0L && !confirmed) retryAt = now + OIL_SLOW_MS;
            }
            try {
                // setNotification 可能同步回调，不持锁调用，也不在返回后覆盖首帧。
                Reflect.invokeForward(svc, mKoSet, new Object[] { ids, next });
                boolean stale = false;
                synchronized (this) {
                    if (gen != myGen) {
                        stale = true;
                    } else {
                        setFailed = false;
                        if (confirmed) carryExpireAt = 0L;
                    }
                }
                if (stale) clearOn(svc, ids, next);
            } catch (Throwable t) {
                boolean stale = false;
                synchronized (this) {
                    if (gen != myGen) {
                        stale = true;
                    } else {
                        setFailed = true;
                        confirmed = false;
                        carryExpireAt = 0L;
                        reason = "subscribe failed";
                        // 注册结果不确定（可能部分注册或未挂载），撤回读数并按当前退避档位重试。
                        oil = Float.NaN;
                        if (retryAt == 0L) {
                            retryAt = now + (retries < OIL_RETRY_MS.length ? OIL_RETRY_MS[retries] : OIL_SLOW_MS);
                        }
                    }
                }
                if (stale) clearOn(svc, ids, next);
                else Log.log("dash: oil subscribe failed attr=" + ids[0] + " " + t);
            }
        }

        private boolean clearOn(Object svc, int[] ids, DSIListener old) {
            if (old == null) return true;
            if (svc == null || mKoClear == null) return false;
            try {
                Reflect.invokeForward(svc, mKoClear, new Object[] { ids, old });
                return true;
            } catch (Throwable t) {
                Log.log("dash: oil clear failed " + t);
                return false;
            }
        }

        private boolean isSameService(Object fresh, Object current) {
            if (fresh == null || fresh == current) return true;
            if (current == null) return false;
            try {
                return fresh.equals(current);
            } catch (Throwable t) {
                return true; // 异常时保守视为同一服务，避免叠加监听。
            }
        }

        void poll(long now) {
            DSIListener old;
            Object curSvc;
            int[] ids;
            int myGen, nextRetries;
            long nextRetryAt;
            String logReason;
            boolean slow;
            synchronized (this) {
                // 清理窗口期暂留的旧有效读数在观察期满仍未获新监听确认时撤回，防止永久残留。
                if (carryExpireAt != 0L && now >= carryExpireAt) {
                    carryExpireAt = 0L;
                    if (!confirmed) oil = Float.NaN;
                }
                if (retryAt == 0L || now < retryAt) return;
                myGen = gen;
                curSvc = service;
                ids = attrs;
                old = listener;
                slow = retries >= OIL_RETRY_MS.length;
                nextRetries = slow ? retries : retries + 1;
                nextRetryAt = nextRetries < OIL_RETRY_MS.length ? now + OIL_RETRY_MS[nextRetries] : 0L;
                logReason = reason != null ? reason : "no callback";
            }
            Object fresh = null;
            try {
                DSIProxy p = DSIProxyFactory.getDSIProxyAPI().getDSIProxy();
                if (p != null) fresh = p.getService(null, koCls);
            } catch (Throwable ignored) {} // 服务暂不可取时仍可复用原句柄。
            boolean sameSvc = isSameService(fresh, curSvc);
            // 取回服务后、真正清理前再次检查，已恢复或已停用时直接退出，不再拆装。
            synchronized (this) {
                if (gen != myGen || confirmed || retryAt == 0L || now < retryAt) return;
                retries = nextRetries;
                retryAt = nextRetryAt;
                clearing = true;
                clearingValid = false;
                clearingCold = false;
            }
            if (slow) {
                Log.log("dash: oil slow retry attr=" + ids[0] + " reason=" + logReason);
            } else {
                Log.log("dash: oil retry #" + nextRetries + " attr=" + ids[0] + " reason=" + logReason);
            }
            // clear 也可能同步回调。在它返回前保留监听，避免丢掉首个有效温度。
            boolean cleared = clearOn(curSvc, ids, old);
            DSIListener reuse = null;
            synchronized (this) {
                boolean gotValid = clearingValid;
                boolean gotCold = clearingCold;
                clearing = clearingValid = clearingCold = false;
                if (gen != myGen) return;
                if (!cleared) {
                    if (gotValid && !Float.isNaN(oil)) {
                        // 旧监听未摘除且刚推来有效帧，直接确认为存活。
                        confirmed = true;
                        rebindRetryUsed = false;
                        carryExpireAt = 0L;
                        retries = 0;
                        retryAt = 0L;
                        reason = null;
                        return;
                    }
                    if (gotCold) {
                        confirmed = true;
                        rebindRetryUsed = false;
                        retries = 0;
                        retryAt = 0L;
                        reason = "cold";
                        return;
                    }
                    if (mKoClear == null || sameSvc) {
                        // 已订阅（或曾确认回调注册成功）但清理失败时不叠加监听；明确首订被拒则用原代理再试。
                        if (!setFailed || registeredSeen) {
                            if (retryAt == 0L) retryAt = now + OIL_SLOW_MS;
                            return;
                        }
                        reuse = old;
                    } else {
                        listener = null;
                        registeredSeen = false;
                        service = fresh;
                    }
                } else {
                    listener = null;
                    registeredSeen = false;
                    if (!sameSvc && fresh != null) service = fresh;
                    // 旧监听已摘除：清理窗口期收到的帧不能重置 retries（防无限重订）。
                    // 有效读数允许暂留至新监听首个 15 秒观察期结束，届时未确认则撤回；
                    // 若预算恰好归零，仅补一次 15 秒观察重订，防止误拆后丢机会也防止循环。
                    if (gotValid && !Float.isNaN(oil)) {
                        carryExpireAt = now + OIL_RETRY_MS[0];
                    } else {
                        carryExpireAt = 0L;
                    }
                    if ((gotValid || gotCold) && retryAt == 0L && !rebindRetryUsed) {
                        rebindRetryUsed = true;
                        retryAt = now + OIL_RETRY_MS[0];
                    }
                }
            }
            bind(reuse, now, myGen);
        }

        void stop() {
            DSIListener old;
            Object curSvc;
            int[] ids;
            synchronized (this) {
                gen++;
                old = listener;
                curSvc = service;
                ids = attrs;
                listener = null;
                service = null;
                confirmed = registeredSeen = rebindRetryUsed = false;
                clearing = clearingValid = clearingCold = false;
                retryAt = carryExpireAt = 0L;
                oil = Float.NaN;
            }
            clearOn(curSvc, ids, old);
        }

        public Object invoke(Object proxy, Method m, Object[] args) {
            String name = m.getName();
            if (Reflect.isObjectMethod(name)) return Reflect.handleObjectMethod(proxy, name, args, "vwcn.Dash.Oil");
            boolean error = "asyncException".equals(name);
            if (!error && !"updateBCOilTemperatureValue".equals(name)) return Reflect.defaultReturn(m);
            try {
                onFrame(proxy, error, args);
            } catch (Throwable ignored) {} // 不向 DSI 分发线程反抛。
            return Reflect.defaultReturn(m);
        }

        private synchronized void onFrame(Object proxy, boolean error, Object[] args) {
            if (proxy != listener) return; // 已退订的迟到帧
            registeredSeen = true;
            Object o = !error && args != null && args.length > 0 ? args[0] : null;
            int valid = !error && args != null && args.length > 1 && args[1] instanceof Number
                ? ((Number)args[1]).intValue() : 0;
            boolean hadValid = !Float.isNaN(oil) && confirmed;
            boolean wasCold = "cold".equals(reason) && confirmed;
            long now = MonoTick.nowMs();
            Object stateObj = (!error && o != null) ? Reflect.readMember(o, "state") : null;
            boolean hasState = stateObj instanceof Number;
            int state = hasState ? ((Number)stateObj).intValue() : -1;
            Object raw = (!error && o != null) ? Reflect.readMember(o, "temperatureValue") : null;
            float parsed = (valid == 1 && state == 1) ? validTempNum(raw) : Float.NaN;
            if (!Float.isNaN(parsed)) {
                boolean wasMissing = Float.isNaN(oil);
                oil = parsed;
                if (clearing) {
                    // clear 窗口期回放帧：暂留读数，不提前清零重试预算。
                    clearingValid = true;
                    clearingCold = false;
                } else {
                    confirmed = true;
                    rebindRetryUsed = false;
                    carryExpireAt = 0L;
                    retries = 0;
                    retryAt = 0L;
                    reason = null;
                }
                if (wasMissing && (lastSuccessLog == 0L || now - lastSuccessLog >= 60000L)) {
                    lastSuccessLog = now;
                    Log.log("dash: oil " + oil + " unit=" + Reflect.readInt(o, "temperatureUnit", -1) + " attr=" + attrs[0]);
                }
                return;
            }
            oil = Float.NaN;
            carryExpireAt = 0L;
            if (clearing) clearingValid = false;
            if (error) {
                confirmed = false;
                if (clearing) {
                    clearingCold = false;
                } else {
                    if (hadValid || wasCold) retryAt = now + OIL_RETRY_MS[0];
                    else if (retryAt == 0L) retryAt = now + OIL_SLOW_MS;
                }
                reason = "asyncException";
                if (lastErrorLog == 0L || now - lastErrorLog >= 60000L) {
                    lastErrorLog = now;
                    Log.log("dash: oil asyncException attr=" + attrs[0]
                        + " code=" + (args != null && args.length > 0 ? args[0] : "?")
                        + " rt=" + (args != null && args.length > 2 ? args[2] : "?")
                        + " msg=" + (args != null && args.length > 1 ? args[1] : ""));
                }
                return;
            }
            // 原车冷车哨兵（valid==1、state 存在且 !=1、值 == -3276.5f）说明监听存活，清零重订静待热车。
            boolean cold = valid == 1 && hasState && state != 1 && raw instanceof Number
                && ((Number)raw).floatValue() == -3276.5f;
            if (cold) {
                if (clearing) {
                    clearingCold = true;
                } else {
                    confirmed = true;
                    rebindRetryUsed = false;
                    retries = 0;
                    retryAt = 0L;
                    reason = "cold";
                }
                if (lastRejectLog == 0L || now - lastRejectLog >= 60000L) {
                    lastRejectLog = now;
                    Log.log("dash: oil cold attr=" + attrs[0] + " state=" + state + " value=-3276.5");
                }
                return;
            }
            confirmed = false;
            if (clearing) {
                clearingCold = false;
            } else if (hadValid || wasCold) {
                retryAt = now + OIL_RETRY_MS[0];
            }
            reason = "invalid";
            if (lastRejectLog == 0L || now - lastRejectLog >= 60000L) {
                lastRejectLog = now;
                Log.log("dash: oil invalid attr=" + attrs[0] + " valid=" + valid
                    + " state=" + state + " value=" + (raw instanceof Number ? raw : "missing"));
            }
        }
    }

    private void onAvgCons(int m, Object c, int s) {
        if (c == null || s != 1 || !isBcStateValid(c, "state")) { bcAvg[m] = Float.NaN; return; }
        Object v = Reflect.readMember(c, "consumptionValue");
        if (!(v instanceof Number)) { bcAvg[m] = Float.NaN; return; }
        float val = ((Number) v).floatValue();
        if (Float.isNaN(val) || Float.isInfinite(val) || val < 0f || val >= 3276.0f) {
            bcAvg[m] = Float.NaN;
            return;
        }
        int unit = Reflect.readInt(c, "consumptionUnit", 0);
        int st = Reflect.readInt(c, "state", 1);
        bcAvg[m] = val;
        bcUnit[m] = unit;
        if (unit != loggedBcUnit[m]) {
            loggedBcUnit[m] = unit;
            Log.log("dash: bc" + m + " avg " + val + " unit=" + unit + " state=" + st);
        }
    }

    private void onGeneral(int m, Object g, int s) {
        if (s != 1 || g == null) {
            bcDist[m] = Float.NaN; bcSpeed[m] = Float.NaN; bcMin[m] = Integer.MIN_VALUE;
            return;
        }
        Object d = Reflect.readMember(g, "distance");
        Object sp = Reflect.readMember(g, "speed");
        Object tm = Reflect.readMember(g, "timeValue");
        if (d != null && isBcStateValid(d, "distanceValueState")) {
            Object dv = Reflect.readMember(d, "distanceValue");
            double dval = (dv instanceof Number) ? ((Number) dv).doubleValue() : Double.NaN;
            bcDist[m] = (!Double.isNaN(dval) && !Double.isInfinite(dval) && dval >= 0.0 && dval < 4.29e8)
                ? (float) dval : Float.NaN;
        } else {
            bcDist[m] = Float.NaN;
        }
        if (sp != null && isBcStateValid(sp, "speedValueState")) {
            Object sv = Reflect.readMember(sp, "speedValue");
            float sval = (sv instanceof Number) ? ((Number) sv).floatValue() : Float.NaN;
            bcSpeed[m] = (!Float.isNaN(sval) && !Float.isInfinite(sval) && sval >= 0f && sval < 6553.4f)
                ? sval : Float.NaN;
        } else {
            bcSpeed[m] = Float.NaN;
        }
        if (tm != null && isBcStateValid(tm, "state")) {
            int tval = Reflect.readInt(tm, "timeValue", Integer.MIN_VALUE);
            bcMin[m] = (tval >= 0 && tval < 65532) ? tval : Integer.MIN_VALUE;
        } else {
            bcMin[m] = Integer.MIN_VALUE;
        }
        if (!loggedBcGeneral[m]) {
            loggedBcGeneral[m] = true;
            Log.log("dash: bc" + m + " general dist=" + bcDist[m] + " speed=" + bcSpeed[m] + " time=" + bcMin[m]);
        }
    }

    private final class VsHandler implements InvocationHandler {
        public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
            String name = m.getName();
            if (Reflect.isObjectMethod(name)) {
                return Reflect.handleObjectMethod(proxy, name, args, "vwcn.Dash.Vs");
            }
            try {
                if (args != null && args.length >= 2) {
                    int valid = (args[1] instanceof Number) ? ((Number) args[1]).intValue() : 0;
                    if ("updateDynamicVehicleInfoHighFrequent".equals(name)) {
                        onHf(args[0], valid);
                    } else if ("updateDynamicVehicleInfoMidFrequent".equals(name)) {
                        onMf(args[0], valid);
                    }
                }
            } catch (Throwable ig) {}
            return Reflect.defaultReturn(m);
        }
    }

    private final class KoHandler implements InvocationHandler {
        public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
            String name = m.getName();
            if (Reflect.isObjectMethod(name)) {
                return Reflect.handleObjectMethod(proxy, name, args, "vwcn.Dash.Ko");
            }
            if ("asyncException".equals(name)) {
                String code = (args != null && args.length >= 1) ? String.valueOf(args[0]) : "?";
                String msg = (args != null && args.length >= 2) ? String.valueOf(args[1]) : "";
                String rt = (args != null && args.length >= 3) ? String.valueOf(args[2]) : "?";
                Log.log("dash: ko asyncException code=" + code + " rt=" + rt + " msg=" + msg);
                return Reflect.defaultReturn(m);
            }
            try {
                if (args != null && args.length >= 2) {
                    int valid = (args[1] instanceof Number) ? ((Number) args[1]).intValue() : 0;
                    Object o = args[0];
                    if ("updateBCCoolantTemperature".equals(name)) {
                        coolant = (valid == 1) ? readTempVal(o) : Float.NaN;
                    } else if ("updateBCOutsideTemperature".equals(name)) {
                        outside = (valid == 1) ? readTempVal(o) : Float.NaN;
                    } else if ("updateBCCurrentConsumption1".equals(name)) {
                        if (o == null || valid != 1 || !isBcStateValid(o, "state")) {
                            consumption = Float.NaN;
                        } else {
                            Object cv = Reflect.readMember(o, "consumptionValue");
                            float val = (cv instanceof Number) ? ((Number) cv).floatValue() : Float.NaN;
                            if (Float.isNaN(val) || Float.isInfinite(val) || val < 0f || val > 1000f) {
                                consumption = Float.NaN;
                            } else {
                                consumption = val;
                                consUnit = Reflect.readInt(o, "consumptionUnit", 0);
                                if (consUnit != loggedConsUnit) {
                                    loggedConsUnit = consUnit;
                                    Log.log("dash: consumption " + val + " unit=" + consUnit);
                                }
                            }
                        }
                    } else if ("updateBCShortTermAverageConsumption1".equals(name)) {
                        onAvgCons(0, o, valid);
                    } else if ("updateBCCycleAverageConsumption1".equals(name)) {
                        onAvgCons(1, o, valid);
                    } else if ("updateBCLongTermAverageConsumption1".equals(name)) {
                        onAvgCons(2, o, valid);
                    } else if ("updateBCShortTermGeneral".equals(name)) {
                        onGeneral(0, o, valid);
                    } else if ("updateBCCycleGeneral".equals(name)) {
                        onGeneral(1, o, valid);
                    } else if ("updateBCLongTermGeneral".equals(name)) {
                        onGeneral(2, o, valid);
                    } else if ("updateBCCurrentRange1".equals(name)) {
                        if (o != null && valid == 1 && isBcStateValid(o, "state")) {
                            int rv = Reflect.readInt(o, "currentRangeValue", Integer.MIN_VALUE);
                            range = (rv >= 0 && rv < 65532) ? rv : Integer.MIN_VALUE;
                        } else {
                            range = Integer.MIN_VALUE;
                        }
                    } else if ("updateBCTotalDistance".equals(name)) {
                        if (o == null || valid != 1 || !isBcStateValid(o, "distanceValueState")) {
                            odo = Double.NaN;
                        } else {
                            Object dv = Reflect.readMember(o, "distanceValue");
                            double dval = (dv instanceof Number) ? ((Number) dv).doubleValue() : -1.0;
                            if (Double.isNaN(dval) || Double.isInfinite(dval) || dval <= 0.0 || dval >= 4.29e8) {
                                odo = Double.NaN;
                            } else {
                                odo = dval;
                                if (!odoLogged) {
                                    odoLogged = true;
                                    Log.log("dash: odometer " + dval);
                                }
                            }
                        }
                    } else if ("updateBCTankLevel1".equals(name)) {
                        if (o != null && valid == 1 && isBcStateValid(o, "state")) {
                            int tv = Reflect.readInt(o, "tankLevelValue", Integer.MIN_VALUE);
                            tank = (tv >= 0 && tv <= 100) ? tv : Integer.MIN_VALUE;
                        } else {
                            tank = Integer.MIN_VALUE;
                        }
                    }
                }
            } catch (Throwable ig) {}
            return Reflect.defaultReturn(m);
        }
    }
}
