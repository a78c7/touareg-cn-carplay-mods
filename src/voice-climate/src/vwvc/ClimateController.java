// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
package vwvc;

import java.io.File;
import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.lang.reflect.Proxy;
import org.dsi.ifc.base.DSIListener;

/**
 * 途锐 MH2p 硬件自适应空调 DSI 控制器（纯自研 Java 1.4 / IBM J9 foun11 兼容）。
 *
 * 特点：
 *   - 全部通过反射绑定 org.dsi.ifc.caraircondition.DSICarAirCondition，通吃 P9832~P2878 各固件；
 *   - 启动时自动解析实车 ViewOptions（双区/四区、座椅通风、方向盘加热、Air Care、ECO、吹风方向），
 *     低配车遇到未配备功能时礼貌语音提示，不盲发报错；
 *   - 维护实时真车空调状态，原生支持「调高两度」「风小一档」「座椅加热低一档」等相对调节；
 *   - 严格安全护栏：硬限幅 16.0~28.0 度 / 风量 0~max / 座椅 0~3 档，全异常隔离，绝不阻塞原车 HMI。
 */
final class ClimateController implements Runnable {
    private static final String SVC_NAME = "org.dsi.ifc.caraircondition.DSICarAirCondition";
    private static final String LSN_NAME = "org.dsi.ifc.caraircondition.DSICarAirConditionListener";
    private static final String FACTORY_NAME = "de.vw.mib.asl.framework.api.dsiproxy.DSIProxyFactory";

    private static final String[] WATCH_ATTRS = new String[] {
        "ATTR_AIRCONVIEWOPTIONSMASTER",
        "ATTR_AIRCONVIEWOPTIONSROW1",
        "ATTR_AIRCONVIEWOPTIONSROW2",
        "ATTR_AIRCONSYSTEMONOFFROW1",
        "ATTR_AIRCONSYSTEMONOFFROW2",
        "ATTR_AIRCONTEMPZONE1",
        "ATTR_AIRCONTEMPZONE2",
        "ATTR_AIRCONTEMPZONE3",
        "ATTR_AIRCONTEMPZONE4",
        "ATTR_AIRCONAIRVOLUMEZONE1",
        "ATTR_AIRCONAIRVOLUMEZONE2",
        "ATTR_AIRCONAIRDISTRIBUTIONZONE1",
        "ATTR_AIRCONAIRDISTRIBUTIONZONE2",
        "ATTR_AIRCONAC",
        "ATTR_AIRCONMAXAC",
        "ATTR_AIRCONECOAC",
        "ATTR_AIRCONAUTOMODE1",
        "ATTR_AIRCONAUTOMODE2",
        "ATTR_AIRCONSYNCHRONISATION",
        "ATTR_AIRCONAIRCIRCULATIONMAN",
        "ATTR_AIRCONDEFROST",
        "ATTR_AIRCONMAXDEFROST",
        "ATTR_AIRCONREARWINDOWHEATER",
        "ATTR_AIRCONSEATHEATERZONE1",
        "ATTR_AIRCONSEATHEATERZONE2",
        "ATTR_AIRCONSEATHEATERZONE3",
        "ATTR_AIRCONSEATHEATERZONE4",
        "ATTR_AIRCONSEATVENTILATIONZONE1",
        "ATTR_AIRCONSEATVENTILATIONZONE2",
        "ATTR_AIRCONSTEERINGWHEELHEATER",
        "ATTR_AIRCONPUREAIREXTENDED",
        "ATTR_AIRCONPUREAIR",
        "ATTR_AIRCONCLIMATESTYLEZONE1",
        "ATTR_AIRCONCLIMATESTYLEZONE2"
    };

    private static volatile boolean stopFlag = false;
    private static Thread worker = null;
    private static ClimateController instance = null;

    // DSI 绑定句柄
    private Object dsiSvc = null;
    private Class svcCls = null;
    private Method mClearNotif = null;
    private DSIListener listenerProxy = null;
    private int[] subscribedAttrs = null;

    // 反射解析的实车枚举常量
    private int row1Id = 1;
    private int row2Id = 2;
    private int zone1Id = 1;
    private int zone2Id = 2;
    private int zone3Id = 3;
    private int zone4Id = 4;
    private int seatOffId = 0;
    private int seatOnId = 1;
    private int styleWeakId = 1;
    private int styleMediumId = 2;
    private int styleStrongId = 3;
    private int climateStyle = 2;   // 1=柔和 2=标准 3=强劲
    private boolean pureAirIonisator = false;
    private boolean pureAirFragrance = false;

    // 独立隔离的全车扩展控制器（氛围灯/按摩/驾驶模式/空悬/启停/HUD/丹拿/后备箱只读监测/遥测）
    private final VehicleExtController extCtrl = new VehicleExtController();

    // 实时硬件配置（由 ViewOptions 自动更新）
    private final Object stateLock = new Object();
    private boolean viewOptsMasterSeen = false;
    private boolean viewOptsRow1Seen = false;
    private boolean hasRow2 = false;
    private boolean hasDrvSeatHeat = true;
    private boolean hasPsgSeatHeat = true;
    private boolean hasDrvSeatVent = true;
    private boolean hasPsgSeatVent = true;
    private boolean hasSteeringWheelHeat = false;
    private boolean hasAirCare = true;
    private boolean hasEcoAc = true;
    private boolean hasAirDist = true;
    private int fanMaxSteps = 4;
    private int distMaxSteps = 12;

    // 实时空调状态（由 DSI 回调更新）
    private boolean hvacOn = false;
    private boolean row2On = false;
    private boolean acOn = false;
    private boolean maxAcOn = false;
    private boolean ecoAcOn = false;
    private boolean airCareOn = false;
    private boolean defrostOn = false;
    private boolean rearDefrostOn = false;
    private boolean autoOn = false;
    private boolean syncOn = false;
    private boolean recircOn = false;
    private int drvTempRaw = 120;   // 22.0 C (10.0 + raw*0.1)
    private int psgTempRaw = 120;
    private int rearLTempRaw = 120;
    private int rearRTempRaw = 120;
    private int fanLevel = 2;       // 0..fanMaxSteps
    private boolean fanAuto = true;
    private boolean ventUp = false;
    private boolean ventMid = true;
    private boolean ventLo = false;
    private boolean ventAuto = true;
    private int drvSeatHeat = 0;    // 0..3
    private int psgSeatHeat = 0;
    private int drvSeatVent = 0;    // 0..3
    private int psgSeatVent = 0;
    private boolean swhOn = false;
    private int swhLevel = 0;
    private int lastValidSwhLevel = 3;
    private long lastSwhCmdAtMs = 0L;
    private int swhCbLoggedSinceCmd = 0;

    // 实车 updateAirconPureAirExtended 第 3 参 AirconPureAirMessages 提供的车窗/车门/天窗只读状态（忘关提醒用）
    private boolean pureAirOpeningsValid = false;
    private long openingsTimestamp;
    private boolean windowsOpen = false;
    private boolean doorsOpen = false;
    private boolean roofOpen = false;

    // 缓存的复杂结构体原型（从实车回调获取，避免盲猜字段）
    private Object lastPureAirObj = null;
    private Object lastSwhObj = null;
    private boolean loggedPureAirSchema = false;
    private boolean loggedSwhSchema = false;

    private final Object writeLock = new Object();
    private MdnsResponder mdns = null;
    private VoiceHttpServer httpServer = null;
    private Process homekitProc = null;
    private int homekitWaitTicks = 0;
    private int homekitRestartCount = 0;
    private int homekitAliveTicks = 0;
    private PttSiriInterceptor pttInterceptor = null;

    static boolean isBypassed() {
        return new File("/tmp/vw_hmi_safe_mode").exists()
            || new File("/tmp/vw_voice_off").exists()
            || new File("/mnt/app/eso/bin/apps/voice/safe_mode").exists();
    }

    static synchronized void startService() {
        if (worker != null) return;
        stopFlag = false;
        instance = new ClimateController();
        worker = new Thread(instance, "vwvc-climate");
        worker.setDaemon(true);
        worker.start();
    }

    static synchronized void stopService() {
        stopFlag = true;
        if (worker != null) {
            try { worker.interrupt(); } catch (Throwable ignored) {}
            worker = null;
        }
    }

    public void run() {
        VoiceLog.log("ClimateController v1.0 started");
        mdns = new MdnsResponder();
        mdns.start();
        httpServer = new VoiceHttpServer(this, mdns);
        httpServer.start();
        startHomeKitDaemonIfInstalled();
        pttInterceptor = new PttSiriInterceptor();
        pttInterceptor.start();

        try {
            int attempt = 0;
            int extAttempt = 0;
            while (!stopFlag) {
                if (isBypassed()) {
                    VoiceLog.log("Bypass flag detected; exiting ClimateController");
                    break;
                }
                checkHomeKitDaemon();
                if (dsiSvc == null) {
                    attempt++;
                    if (tryBindAndSubscribe(attempt)) {
                        VoiceLog.log("DSI bound! row1=" + row1Id + " row2=" + row2Id
                            + " z1=" + zone1Id + " z2=" + zone2Id + " z3=" + zone3Id + " z4=" + zone4Id);
                    } else {
                        sleepQuiet(1500L);
                        continue;
                    }
                }
                // 故障隔离绑定全车扩展 DSI 服务（每 5 秒检查一次未绑定项，失败绝不影响空调）
                if (extCtrl.countBoundServices() < VehicleExtController.SERVICE_COUNT && (extAttempt == 0 || extAttempt % 5 == 0)) {
                    try {
                        extCtrl.tryBindMissing(extAttempt + 1);
                    } catch (Throwable ignored) {}
                }
                extAttempt++;
                sleepQuiet(1000L);
            }
        } catch (Throwable t) {
            VoiceLog.log("ClimateController fatal: " + t);
        } finally {
            if (pttInterceptor != null) { pttInterceptor.stop(); pttInterceptor = null; }
            stopHomeKitDaemon();
            if (httpServer != null) { httpServer.stop(); httpServer = null; }
            if (mdns != null) { mdns.stop(); mdns = null; }
            cleanup();
            VoiceLog.log("ClimateController stopped");
        }
    }

    static String[] buildHomeKitCommand() {
        return new String[] {
            "/mnt/app/eso/bin/vw_homekit",
            "--iface", "auto",
            "--bind", "0.0.0.0",
            "--port", "7100",
            "--backend-port", "6001",
            "--state", "/mnt/persist_new/vw_homekit/state.dat",
            "--pin", "202-61-129",
            "--log", "/tmp/vw_homekit.log"
        };
    }

    static int computeHomeKitBackoffTicks(int restartCount) {
        if (restartCount <= 3) return 5;
        if (restartCount <= 6) return 15;
        return 30;
    }

    private void startHomeKitDaemonIfInstalled() {
        try {
            File bin = new File("/mnt/app/eso/bin/vw_homekit");
            if (!bin.exists()) return;
            String[] cmd = buildHomeKitCommand();
            Process p = Runtime.getRuntime().exec(cmd);
            try { p.getOutputStream().close(); } catch (Throwable ignored) {}
            drainStreamAsync(p.getInputStream(), "vwvc-hk-out");
            drainStreamAsync(p.getErrorStream(), "vwvc-hk-err");
            homekitProc = p;
            homekitAliveTicks = 0;
            VoiceLog.log("Launched HomeKit bridge daemon /mnt/app/eso/bin/vw_homekit (--iface auto, restarts="
                + homekitRestartCount + ")");
        } catch (Throwable t) {
            homekitRestartCount++;
            homekitWaitTicks = computeHomeKitBackoffTicks(homekitRestartCount);
            VoiceLog.log("HomeKit launch failed (retry in " + homekitWaitTicks + "s): " + t);
        }
    }

    private void checkHomeKitDaemon() {
        if (homekitProc != null) {
            try {
                int rc = homekitProc.exitValue();
                homekitProc = null;
                homekitRestartCount++;
                homekitAliveTicks = 0;
                homekitWaitTicks = computeHomeKitBackoffTicks(homekitRestartCount);
                VoiceLog.log("HomeKit daemon exited rc=" + rc + " (restarts=" + homekitRestartCount
                    + "), scheduling restart in " + homekitWaitTicks + "s");
            } catch (IllegalThreadStateException stillRunning) {
                homekitAliveTicks++;
                if (homekitAliveTicks >= 60 && homekitRestartCount > 0) {
                    homekitRestartCount = 0;
                }
            } catch (Throwable t) {
                VoiceLog.log("HomeKit watchdog check err: " + t);
            }
            return;
        }
        File bin = new File("/mnt/app/eso/bin/vw_homekit");
        if (!bin.exists()) return;
        if (homekitWaitTicks > 0) {
            homekitWaitTicks--;
            return;
        }
        startHomeKitDaemonIfInstalled();
    }

    private static void drainStreamAsync(final java.io.InputStream is, String name) {
        if (is == null) return;
        Thread t = new Thread(new Runnable() {
            public void run() {
                byte[] buf = new byte[256];
                try {
                    while (is.read(buf) >= 0) {
                        // vw_homekit 启动后会立刻 freopen 到日志文件，此处仅防异常时管道写满阻塞
                    }
                } catch (Throwable ignored) {
                } finally {
                    try { is.close(); } catch (Throwable ignored2) {}
                }
            }
        }, name);
        t.setDaemon(true);
        t.start();
    }

    private void stopHomeKitDaemon() {
        if (homekitProc != null) {
            try { homekitProc.destroy(); } catch (Throwable ignored) {}
            homekitProc = null;
        }
    }

    // 仅供离线单测直接注入 Mock DSI（跳过轮询线程）
    boolean bindForTest() {
        boolean ok = tryBindAndSubscribe(1);
        try { extCtrl.tryBindMissing(1); } catch (Throwable ignored) {}
        return ok;
    }

    VehicleExtController getExtController() {
        return extCtrl;
    }

    DsiAllVoProbe.SharedBinding getAirconBindingSnapshot() {
        Object s = dsiSvc;
        Class sc = svcCls;
        DSIListener l = listenerProxy;
        int[] attrs = subscribedAttrs;
        if (s == null || sc == null || l == null) return null;
        return new DsiAllVoProbe.SharedBinding("DSICarAirCondition", s, sc, l, attrs);
    }

    String getDrvTempString() {
        synchronized (stateLock) { return formatTempC(100 + drvTempRaw); }
    }

    /**
     * 返回 [valid, windowsOpen, doorsOpen, roofOpen] 只读快照（供 VehicleExtController 防锁顺序冲突读取）。
     */
    boolean[] getOpeningsSnapshot() {
        synchronized (stateLock) {
            boolean fresh = VehicleExtController.openingsFresh(openingsTimestamp);
            // 失效帧不证明已经关好，保留短期未关提示，直至有效新帧或超时。
            return new boolean[] { fresh && pureAirOpeningsValid, fresh && windowsOpen, fresh && doorsOpen, fresh && roofOpen };
        }
    }

    boolean isReady() {
        return dsiSvc != null;
    }

    int getFanMaxSteps() {
        synchronized (stateLock) { return fanMaxSteps; }
    }

    private static void sleepQuiet(long ms) {
        try { Thread.sleep(ms); } catch (InterruptedException ignored) {}
    }

    private boolean tryBindAndSubscribe(int attempt) {
        try {
            Class factoryCls = Class.forName(FACTORY_NAME);
            Object api = factoryCls.getMethod("getDSIProxyAPI", new Class[0]).invoke(null, new Object[0]);
            if (api == null) return false;
            Object proxy = api.getClass().getMethod("getDSIProxy", new Class[0]).invoke(api, new Object[0]);
            if (proxy == null) return false;

            Class sc = Class.forName(SVC_NAME);
            Class lc = Class.forName(LSN_NAME);
            Object svc = invokeGetService(proxy, sc);
            if (svc == null) {
                if (attempt <= 5 || attempt % 20 == 0) {
                    VoiceLog.log("Waiting for DSICarAirCondition (attempt " + attempt + ")");
                }
                return false;
            }

            row1Id = getStaticInt(sc, "ROWS_ROW1", 1);
            row2Id = getStaticInt(sc, "ROWS_ROW2", 2);
            zone1Id = getStaticInt(sc, "ZONES_ZONE1", 1);
            zone2Id = getStaticInt(sc, "ZONES_ZONE2", 2);
            zone3Id = getStaticInt(sc, "ZONES_ZONE3", 3);
            zone4Id = getStaticInt(sc, "ZONES_ZONE4", 4);
            seatOffId = getStaticInt(sc, "SEATCLIMATESTATE_OFF", 0);
            seatOnId = getStaticInt(sc, "SEATCLIMATESTATE_ON", 1);
            styleWeakId = getStaticInt(sc, "STYLE_WEAK", 1);
            styleMediumId = getStaticInt(sc, "STYLE_MEDIUM", 2);
            styleStrongId = getStaticInt(sc, "STYLE_STRONG", 3);

            int[] attrs = collectWatchAttrs(sc);
            if (attrs.length == 0) {
                VoiceLog.log("ERROR: no WATCH_ATTRS found");
                return false;
            }
            Method mSet = findNotifMethod(sc, "setNotification");
            Method mClear = findNotifMethod(sc, "clearNotification");
            if (mSet == null) {
                VoiceLog.log("ERROR: setNotification not found");
                return false;
            }

            ClassLoader cl = lc.getClassLoader();
            if (cl == null) cl = Thread.currentThread().getContextClassLoader();
            if (cl == null) cl = ClassLoader.getSystemClassLoader();
            DSIListener lsn = (DSIListener) Proxy.newProxyInstance(
                cl, new Class[] { lc }, new ClimateHandler()
            );

            try {
                mSet.invoke(svc, new Object[] { attrs, lsn });
                VoiceLog.log("Subscribed " + attrs.length + " attrs (batch)");
            } catch (Throwable batchErr) {
                int ok = 0;
                for (int i = 0; i < attrs.length; i++) {
                    try {
                        mSet.invoke(svc, new Object[] { new int[] { attrs[i] }, lsn });
                        ok++;
                    } catch (Throwable ignored) {}
                }
                VoiceLog.log("Subscribed " + ok + "/" + attrs.length + " attrs (per-attr)");
            }

            this.svcCls = sc;
            this.dsiSvc = svc;
            this.mClearNotif = mClear;
            this.listenerProxy = lsn;
            this.subscribedAttrs = attrs;
            return true;
        } catch (Throwable t) {
            if (attempt <= 5 || attempt % 20 == 0) {
                VoiceLog.log("Bind attempt " + attempt + " failed: " + t);
            }
            return false;
        }
    }

    private void cleanup() {
        try { extCtrl.cleanup(); } catch (Throwable ignored) {}
        try {
            if (dsiSvc != null && mClearNotif != null && listenerProxy != null && subscribedAttrs != null) {
                mClearNotif.invoke(dsiSvc, new Object[] { subscribedAttrs, listenerProxy });
            }
        } catch (Throwable ignored) {}
        dsiSvc = null;
        listenerProxy = null;
        subscribedAttrs = null;
    }

    /* ======================== DSI 回调处理 ======================== */

    private final class ClimateHandler implements InvocationHandler {
        public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
            String name = m.getName();
            if ("equals".equals(name)) return (args != null && args.length == 1 && proxy == args[0]) ? Boolean.TRUE : Boolean.FALSE;
            if ("hashCode".equals(name)) return new Integer(System.identityHashCode(proxy));
            if ("toString".equals(name)) return "vwvc.ClimateListener";
            if (args == null || args.length == 0) return null;
            try {
                handleCallback(name, args);
            } catch (Throwable t) {
                VoiceLog.log("CB " + name + " err: " + t);
            }
            DsiAllVoProbe.onSharedCallback("DSICarAirCondition", name, args);
            return null;
        }
    }

    private void handleCallback(String name, Object[] args) {
        if ("asyncException".equals(name)) {
            StringBuffer sb = new StringBuffer("DSI asyncException:");
            for (int i = 0; i < args.length; i++) sb.append(' ').append(String.valueOf(args[i]));
            VoiceLog.log(sb.toString());
            return;
        }
        boolean valid = isValidFlag(args);
        synchronized (stateLock) {
            if ("updateAirconPureAirExtended".equals(name)) {
                if (valid && args[0] != null) {
                    lastPureAirObj = args[0];
                    airCareOn = detectFirstBooleanField(args[0], new String[] { "systemOnOff", "pureAir", "active", "state" }, airCareOn);
                    pureAirIonisator = detectFirstBooleanField(args[0], new String[] { "ionisator" }, pureAirIonisator);
                    pureAirFragrance = detectFirstBooleanField(args[0], new String[] { "fragrance" }, pureAirFragrance);
                    if (!loggedPureAirSchema) {
                        loggedPureAirSchema = true;
                        VoiceLog.log("SCHEMA AirconPureAirSetup: " + describeObjectFields(args[0]));
                    }
                }
                // 实车 4 参签名：updateAirconPureAirExtended(AirconPureAirSetup, int, AirconPureAirMessages, int validFlag)
                Object msg = args.length >= 3 ? args[2] : null;
                Object win = readObjField(msg, "windowsOpen");
                Object door = readObjField(msg, "doorsOpen");
                Object roof = readObjField(msg, "roofOpen");
                pureAirOpeningsValid = valid && args.length >= 4
                    && win instanceof Boolean && door instanceof Boolean && roof instanceof Boolean;
                if (pureAirOpeningsValid) {
                    windowsOpen = asBool(win);
                    doorsOpen = asBool(door);
                    roofOpen = asBool(roof);
                    openingsTimestamp = MonoTick.ms();
                }
                return;
            }
            // 所有其余 DSI update* 回调必须校验末位 validFlag == 1，避免冷启全零无效帧覆写硬件能力位或状态
            if (name.startsWith("update") && !valid) {
                return;
            }
            if ("updateAirconViewOptionsMaster".equals(name)) {
                parseMasterViewOptions(args[0]);
            } else if ("updateAirconViewOptionsRow1".equals(name)) {
                parseRow1ViewOptions(args[0]);
            } else if ("updateAirconSystemOnOffRow1".equals(name)) {
                hvacOn = asBool(args[0]);
            } else if ("updateAirconSystemOnOffRow2".equals(name)) {
                row2On = asBool(args[0]);
            } else if ("updateAirconAC".equals(name)) {
                acOn = asBool(args[0]);
            } else if ("updateAirconMaxAC".equals(name)) {
                maxAcOn = asBool(args[0]);
            } else if ("updateAirconEcoAC".equals(name)) {
                ecoAcOn = asBool(args[0]);
            } else if ("updateAirconDefrost".equals(name)) {
                defrostOn = asBool(args[0]);
            } else if ("updateAirconRearWindowHeater".equals(name)) {
                rearDefrostOn = asBool(args[0]);
            } else if ("updateAirconAirCirculationMan".equals(name)) {
                recircOn = asBool(args[0]);
            } else if ("updateAirconTempZone1".equals(name)) {
                int tv = readIntField(args[0], "tempValue", -1);
                if (tv >= 50 && tv <= 200) drvTempRaw = tv;
            } else if ("updateAirconTempZone2".equals(name)) {
                int tv = readIntField(args[0], "tempValue", -1);
                if (tv >= 50 && tv <= 200) psgTempRaw = tv;
            } else if ("updateAirconTempZone3".equals(name)) {
                int tv = readIntField(args[0], "tempValue", -1);
                if (tv >= 50 && tv <= 200) rearLTempRaw = tv;
            } else if ("updateAirconTempZone4".equals(name)) {
                int tv = readIntField(args[0], "tempValue", -1);
                if (tv >= 50 && tv <= 200) rearRTempRaw = tv;
            } else if ("updateAirconAirVolumeZone1".equals(name)) {
                int av = readIntField(args[0], "airVolume", 0);
                int avr = readIntField(args[0], "airVolumeRegulated", 0);
                int ava = readIntField(args[0], "airVolumeAuto", 0);
                fanAuto = (ava != 0);
                fanLevel = clamp(fanAuto ? avr : av, 0, fanMaxSteps);
            } else if ("updateAirconAirDistributionZone1".equals(name)) {
                ventUp = readIntField(args[0], "up", 0) > 0;
                ventMid = readIntField(args[0], "body", 0) > 0;
                ventLo = readIntField(args[0], "footwell", 0) > 0;
                ventAuto = readBoolField(args[0], "automode", false);
            } else if ("updateAirconAutoMode1".equals(name)) {
                autoOn = readBoolField(args[0], "normalAuto", false)
                    || readBoolField(args[0], "comfortAuto", false);
            } else if ("updateAirconSynchronisation".equals(name)) {
                int master = readIntField(args[0], "master", 0);
                boolean zr = readBoolField(args[0], "slaveZR1R", false);
                syncOn = (master != 0) && zr;
            } else if ("updateAirconSeatHeaterZone1".equals(name) && args.length >= 3) {
                drvSeatHeat = rawSeatToLevel(asInt(args[0]), asInt(args[1]));
            } else if ("updateAirconSeatHeaterZone2".equals(name) && args.length >= 3) {
                psgSeatHeat = rawSeatToLevel(asInt(args[0]), asInt(args[1]));
            } else if ("updateAirconSeatVentilationZone1".equals(name) && args.length >= 3) {
                drvSeatVent = rawSeatToLevel(asInt(args[0]), asInt(args[1]));
            } else if ("updateAirconSeatVentilationZone2".equals(name) && args.length >= 3) {
                psgSeatVent = rawSeatToLevel(asInt(args[0]), asInt(args[1]));
            } else if ("updateAirconPureAir".equals(name)) {
                if (args[0] != null) {
                    lastPureAirObj = args[0];
                    airCareOn = detectFirstBooleanField(args[0], new String[] { "systemOnOff", "pureAir", "active", "state" }, airCareOn);
                    pureAirIonisator = detectFirstBooleanField(args[0], new String[] { "ionisator" }, pureAirIonisator);
                    pureAirFragrance = detectFirstBooleanField(args[0], new String[] { "fragrance" }, pureAirFragrance);
                    if (!loggedPureAirSchema) {
                        loggedPureAirSchema = true;
                        VoiceLog.log("SCHEMA AirconPureAirSetup: " + describeObjectFields(args[0]));
                    }
                }
            } else if ("updateAirconClimateStyleZone1".equals(name)) {
                climateStyle = asInt(args[0]);
            } else if ("updateAirconSteeringWheelHeater".equals(name) && args[0] != null) {
                lastSwhObj = args[0];
                boolean cbOn = detectFirstBooleanField(args[0], new String[] { "heating", "state", "active", "systemOnOff" }, swhOn);
                int cbStep = detectFirstIntField(args[0], new String[] { "heatingStep", "step", "level" }, -1);
                swhOn = cbOn;
                if (cbStep >= 1 && cbStep <= 3) {
                    lastValidSwhLevel = cbStep;
                }
                if (cbOn) {
                    swhLevel = (cbStep >= 1 && cbStep <= 3) ? cbStep : lastValidSwhLevel;
                } else {
                    swhLevel = 0;
                }
                if (!loggedSwhSchema) {
                    loggedSwhSchema = true;
                    VoiceLog.log("SCHEMA AirconSteeringWheelHeater: " + describeObjectFields(args[0]));
                } else {
                    long dt = MonoTick.ms() - lastSwhCmdAtMs;
                    if (lastSwhCmdAtMs > 0L && dt >= 0L && dt <= 5000L && swhCbLoggedSinceCmd < 6) {
                        swhCbLoggedSinceCmd++;
                        VoiceLog.log("SWH CB: " + describeObjectFields(args[0])
                            + " -> on=" + swhOn + " lvl=" + swhLevel + " keep=" + lastValidSwhLevel);
                    }
                }
            }
        }
    }

    private void parseMasterViewOptions(Object vo) {
        if (vo == null) return;
        viewOptsMasterSeen = true;
        hasEcoAc = isVoAvailable(readObjField(vo, "airconEcoAC"));
        hasAirCare = isVoAvailable(readObjField(vo, "airconPureAirExtended"));

        Object swhVo = readObjField(vo, "airconSteeringWheelHeaterViewOptions");
        hasSteeringWheelHeat = isAnyVoSubFieldAvailable(swhVo);
        int swhStepVo = readIntField(readObjField(swhVo, "heatingStep"), "state", -1);
        int swhAutoVo = readIntField(readObjField(swhVo, "autoHeating"), "state", -1);

        Object cfg = readObjField(vo, "configuration");
        if (cfg != null) {
            boolean zl2 = readBoolField(cfg, "zl2r", false);
            boolean zr2 = readBoolField(cfg, "zr2r", false);
            int zones = readIntField(cfg, "numberOfZones", 2);
            hasRow2 = zl2 || zr2 || (zones >= 3);
        }
        VoiceLog.log("CAPS Master: row2=" + hasRow2 + " swh=" + hasSteeringWheelHeat
            + "(step=" + swhStepVo + ",auto=" + swhAutoVo + ")"
            + " airCare=" + hasAirCare + " ecoAc=" + hasEcoAc);
    }

    private void parseRow1ViewOptions(Object vo) {
        if (vo == null) return;
        viewOptsRow1Seen = true;
        Object zl = readObjField(vo, "zoneLeftViewOptions");
        Object zr = readObjField(vo, "zoneRightViewOptions");
        if (zl != null) {
            hasDrvSeatHeat = isVoAvailable(readObjField(zl, "airconSeatHeater"));
            hasDrvSeatVent = isVoAvailable(readObjField(zl, "airconSeatVentilation"));
            hasAirDist = isVoAvailable(readObjField(zl, "airconAirDistribution"));
        }
        if (zr != null) {
            hasPsgSeatHeat = isVoAvailable(readObjField(zr, "airconSeatHeater"));
            hasPsgSeatVent = isVoAvailable(readObjField(zr, "airconSeatVentilation"));
        }
        Object cfg = readObjField(vo, "configuration");
        if (cfg != null) {
            int vs = readIntField(cfg, "airVolumeSteps", 4);
            if (vs >= 2 && vs <= 12) fanMaxSteps = vs;
            int ds = readIntField(cfg, "airDistributionSteps", 12);
            if (ds >= 1 && ds <= 100) distMaxSteps = ds;
        }
        VoiceLog.log("CAPS Row1: seatHeat=" + hasDrvSeatHeat + "/" + hasPsgSeatHeat
            + " seatVent=" + hasDrvSeatVent + "/" + hasPsgSeatVent
            + " fanSteps=" + fanMaxSteps + " distSteps=" + distMaxSteps);
    }

    /* ======================== 对外控制接口（返回中文播报文本） ======================== */

    String setHvacOn(boolean on) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        synchronized (writeLock) {
            try {
                callMethod("setAirconSystemOnOffRow",
                    new Class[] { Integer.TYPE, Boolean.TYPE },
                    new Object[] { new Integer(row1Id), on ? Boolean.TRUE : Boolean.FALSE });
                synchronized (stateLock) { hvacOn = on; }
                if (on) sleepQuiet(80L);
                return on ? "空调已打开" : "空调已关闭";
            } catch (Throwable t) {
                VoiceLog.log("setHvacOn err: " + t);
                return "空调控制失败";
            }
        }
    }

    String setRow2On(boolean on) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        if (!hasRow2) return "本车未配备后排独立空调";
        synchronized (writeLock) {
            try {
                callMethod("setAirconSystemOnOffRow",
                    new Class[] { Integer.TYPE, Boolean.TYPE },
                    new Object[] { new Integer(row2Id), on ? Boolean.TRUE : Boolean.FALSE });
                synchronized (stateLock) { row2On = on; }
                if (on) sleepQuiet(80L);
                return on ? "后排空调已打开" : "后排空调已关闭";
            } catch (Throwable t) {
                VoiceLog.log("setRow2On err: " + t);
                return "后排空调控制失败";
            }
        }
    }

    String setTempAbsolute(int zone, int tx10) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        if ((zone == 3 || zone == 4) && !hasRow2) return "本车未配备后排独立温区";
        tx10 = normalizeTempX10(tx10);
        int raw = tx10 - 100;
        synchronized (writeLock) {
            try {
                if (zone <= 2 && !hvacOn) ensureRowOn(row1Id);
                if (zone >= 3 && !row2On) ensureRowOn(row2Id);
                Class tempCls = Class.forName("org.dsi.ifc.caraircondition.AirconTemp");
                Object tObj = newStruct(tempCls);
                setIntField(tObj, "tempValue", raw);
                setIntField(tObj, "tempUnit", 0);
                int zid = zoneIdFor(zone);
                callMethod("setAirconTempZone",
                    new Class[] { Integer.TYPE, tempCls },
                    new Object[] { new Integer(zid), tObj });
                synchronized (stateLock) {
                    if (zone == 1) drvTempRaw = raw;
                    else if (zone == 2) psgTempRaw = raw;
                    else if (zone == 3) rearLTempRaw = raw;
                    else if (zone == 4) rearRTempRaw = raw;
                }
                return zoneLabel(zone) + "温度已设为" + formatTempC(tx10) + "度";
            } catch (Throwable t) {
                VoiceLog.log("setTemp err zone=" + zone + ": " + t);
                return zoneLabel(zone) + "温度设置失败";
            }
        }
    }

    String adjustTempRelative(int zone, int deltaX10) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        if ((zone == 3 || zone == 4) && !hasRow2) return "本车未配备后排独立温区";
        int curX10;
        synchronized (stateLock) {
            int raw = (zone == 2) ? psgTempRaw : (zone == 3 ? rearLTempRaw : (zone == 4 ? rearRTempRaw : drvTempRaw));
            curX10 = 100 + raw;
        }
        int targetX10 = normalizeTempX10(curX10 + deltaX10);
        if (targetX10 == curX10) {
            return zoneLabel(zone) + "温度已经是" + (deltaX10 > 0 ? "最高" : "最低") + formatTempC(targetX10) + "度";
        }
        String res = setTempAbsolute(zone, targetX10);
        if (res.indexOf("失败") >= 0) return res;
        int absDelta = deltaX10 >= 0 ? deltaX10 : -deltaX10;
        String dir = deltaX10 >= 0 ? "调高" : "调低";
        return zoneLabel(zone) + "温度已" + dir + formatTempC(absDelta) + "度，现在" + formatTempC(targetX10) + "度";
    }

    String setFanAbsolute(int level) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        int lvl = clamp(level, 0, fanMaxSteps);
        synchronized (writeLock) {
            try {
                if (lvl == 0) {
                    callMethod("setAirconSystemOnOffRow",
                        new Class[] { Integer.TYPE, Boolean.TYPE },
                        new Object[] { new Integer(row1Id), Boolean.FALSE });
                    synchronized (stateLock) { hvacOn = false; fanLevel = 0; fanAuto = false; }
                    return "空调已关闭";
                }
                if (!hvacOn) ensureRowOn(row1Id);
                Class volCls = Class.forName("org.dsi.ifc.caraircondition.AirconAirVolume");
                Object vObj = newStruct(volCls);
                setIntField(vObj, "airVolume", lvl);
                setIntField(vObj, "airVolumeRegulated", 0);
                setIntField(vObj, "airVolumeAuto", 0);
                callMethod("setAirconAirVolume",
                    new Class[] { Integer.TYPE, volCls },
                    new Object[] { new Integer(zone1Id), vObj });
                synchronized (stateLock) { fanLevel = lvl; fanAuto = false; }
                return "空调风量已调到" + lvl + "档";
            } catch (Throwable t) {
                VoiceLog.log("setFan err: " + t);
                return "风量调节失败";
            }
        }
    }

    String adjustFanRelative(int delta) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        int cur;
        boolean on;
        synchronized (stateLock) {
            cur = fanLevel;
            on = hvacOn;
        }
        if (!on && delta > 0) cur = 0;
        int target = clamp(cur + delta, 1, fanMaxSteps);
        if (on && target == cur) {
            return "空调风量已经是" + (delta > 0 ? "最大" : "最小") + target + "档";
        }
        return setFanAbsolute(target);
    }

    String setSeatHeat(int zone, int level) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        if (zone == 1 && !hasDrvSeatHeat) return "本车未配备主驾座椅加热";
        if (zone == 2 && !hasPsgSeatHeat) return "本车未配备副驾座椅加热";
        int lvl = clamp(level, 0, 3);
        synchronized (writeLock) {
            try {
                int z = (zone == 2) ? zone2Id : zone1Id;
                int st = (lvl > 0) ? seatOnId : seatOffId;
                int raw = levelToRawSeat(lvl);
                callMethod("setAirconSeatHeater",
                    new Class[] { Integer.TYPE, Integer.TYPE, Integer.TYPE },
                    new Object[] { new Integer(z), new Integer(st), new Integer(raw) });
                synchronized (stateLock) {
                    if (zone == 2) psgSeatHeat = lvl; else drvSeatHeat = lvl;
                }
                String who = (zone == 2) ? "副驾座椅加热" : "主驾座椅加热";
                return (lvl == 0) ? (who + "已关闭") : (who + "已调到" + lvl + "档");
            } catch (Throwable t) {
                VoiceLog.log("setSeatHeat err: " + t);
                return "座椅加热控制失败";
            }
        }
    }

    String adjustSeatHeatRelative(int zone, int delta) {
        int cur;
        synchronized (stateLock) { cur = (zone == 2) ? psgSeatHeat : drvSeatHeat; }
        boolean equipped = (zone == 2) ? hasPsgSeatHeat : hasDrvSeatHeat;
        if (dsiSvc != null && equipped) {
            String who = (zone == 2) ? "副驾座椅加热" : "主驾座椅加热";
            if (delta > 0 && cur >= 3) return who + "已经是最高3档";
            if (delta < 0 && cur <= 0) return who + "已经关闭";
        }
        int target = clamp(cur + delta, 0, 3);
        return setSeatHeat(zone, target);
    }

    String setSeatVent(int zone, int level) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        if (zone == 1 && !hasDrvSeatVent) return "本车未配备主驾座椅通风";
        if (zone == 2 && !hasPsgSeatVent) return "本车未配备副驾座椅通风";
        int lvl = clamp(level, 0, 3);
        synchronized (writeLock) {
            try {
                int z = (zone == 2) ? zone2Id : zone1Id;
                int st = (lvl > 0) ? seatOnId : seatOffId;
                int raw = levelToRawSeat(lvl);
                callMethod("setAirconSeatVentilation",
                    new Class[] { Integer.TYPE, Integer.TYPE, Integer.TYPE },
                    new Object[] { new Integer(z), new Integer(st), new Integer(raw) });
                synchronized (stateLock) {
                    if (zone == 2) psgSeatVent = lvl; else drvSeatVent = lvl;
                }
                String who = (zone == 2) ? "副驾座椅通风" : "主驾座椅通风";
                return (lvl == 0) ? (who + "已关闭") : (who + "已调到" + lvl + "档");
            } catch (Throwable t) {
                VoiceLog.log("setSeatVent err: " + t);
                return "座椅通风控制失败";
            }
        }
    }

    String adjustSeatVentRelative(int zone, int delta) {
        int cur;
        synchronized (stateLock) { cur = (zone == 2) ? psgSeatVent : drvSeatVent; }
        boolean equipped = (zone == 2) ? hasPsgSeatVent : hasDrvSeatVent;
        if (dsiSvc != null && equipped) {
            String who = (zone == 2) ? "副驾座椅通风" : "主驾座椅通风";
            if (delta > 0 && cur >= 3) return who + "已经是最高3档";
            if (delta < 0 && cur <= 0) return who + "已经关闭";
        }
        int target = clamp(cur + delta, 0, 3);
        return setSeatVent(zone, target);
    }

    String setSteeringWheelHeat(boolean on, int level) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        if (!hasSteeringWheelHeat) return "本车未配备方向盘加热";
        synchronized (writeLock) {
            try {
                Class swhCls = Class.forName("org.dsi.ifc.caraircondition.AirconSteeringWheelHeater");
                Object proto;
                int keepLvl;
                synchronized (stateLock) {
                    proto = lastSwhObj;
                    keepLvl = clamp(lastValidSwhLevel, 1, 3);
                }
                Object obj = (proto != null && swhCls.isInstance(proto)) ? cloneStruct(proto) : newStruct(swhCls);
                int sendStep;
                if (on) {
                    sendStep = clamp(level <= 0 ? 3 : level, 1, 3);
                } else {
                    // 关方向盘加热时严禁将 heatingStep 写成 0（部分途锐空调 ECU 仅接受 1..3，写 0 会整帧拒收导致关不掉）：
                    // 仅置 heating=false 并保留有效的 1..3 档位（兜底 1）
                    int objStep = (proto != null) ? detectFirstIntField(proto, new String[] { "heatingStep", "step", "level" }, -1) : -1;
                    sendStep = (objStep >= 1 && objStep <= 3) ? objStep : keepLvl;
                    if (sendStep < 1 || sendStep > 3) sendStep = 1;
                }
                boolean setBool = trySetAnyBoolField(obj, new String[] { "heating", "state", "active", "systemOnOff" }, on);
                trySetAnyIntField(obj, new String[] { "heatingStep", "step", "level" }, sendStep);
                if (!setBool) {
                    return "方向盘加热接口不兼容";
                }
                synchronized (stateLock) {
                    lastSwhCmdAtMs = MonoTick.ms();
                    swhCbLoggedSinceCmd = 0;
                }
                VoiceLog.log("SWH SET: on=" + on + " step=" + sendStep + " obj={" + describeObjectFields(obj) + "}");
                callMethod("setAirconSteeringWheelHeater", new Class[] { swhCls }, new Object[] { obj });
                synchronized (stateLock) {
                    swhOn = on;
                    swhLevel = on ? sendStep : 0;
                    if (on) lastValidSwhLevel = sendStep;
                }
                return on ? ("方向盘加热已调到" + sendStep + "档") : "方向盘加热已关闭";
            } catch (Throwable t) {
                VoiceLog.log("setSwh err: " + t);
                return "方向盘加热控制失败";
            }
        }
    }

    String adjustSteeringWheelHeatRelative(int delta) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        if (!hasSteeringWheelHeat) return "本车未配备方向盘加热";
        int cur;
        synchronized (stateLock) {
            cur = swhOn ? clamp(swhLevel <= 0 ? lastValidSwhLevel : swhLevel, 1, 3) : 0;
        }
        if (delta > 0 && cur >= 3) {
            return "方向盘加热已经是最高3档";
        }
        if (delta < 0 && cur <= 0) {
            return "方向盘加热已经关闭";
        }
        int target = clamp(cur + delta, 0, 3);
        return setSteeringWheelHeat(target > 0, target);
    }

    String setFrontDefrost(boolean on) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        synchronized (writeLock) {
            try {
                if (on && !hvacOn) ensureRowOn(row1Id);
                callMethod("setAirconDefrost",
                    new Class[] { Boolean.TYPE },
                    new Object[] { on ? Boolean.TRUE : Boolean.FALSE });
                synchronized (stateLock) { defrostOn = on; }
                return on ? "前挡除雾已打开" : "前挡除雾已关闭";
            } catch (Throwable t) {
                VoiceLog.log("setFrontDefrost err: " + t);
                return "前挡除雾控制失败";
            }
        }
    }

    String setRearDefrost(boolean on) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        synchronized (writeLock) {
            try {
                callMethod("setAirconRearWindowHeater",
                    new Class[] { Boolean.TYPE },
                    new Object[] { on ? Boolean.TRUE : Boolean.FALSE });
                synchronized (stateLock) { rearDefrostOn = on; }
                return on ? "后挡加热已打开" : "后挡加热已关闭";
            } catch (Throwable t) {
                VoiceLog.log("setRearDefrost err: " + t);
                return "后挡加热控制失败";
            }
        }
    }

    String setRecirc(boolean on) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        synchronized (writeLock) {
            try {
                callMethod("setAirconAirCirculationMan",
                    new Class[] { Boolean.TYPE },
                    new Object[] { on ? Boolean.TRUE : Boolean.FALSE });
                synchronized (stateLock) { recircOn = on; }
                return on ? "内循环已打开" : "外循环已打开";
            } catch (Throwable t) {
                VoiceLog.log("setRecirc err: " + t);
                return "内外循环控制失败";
            }
        }
    }

    String setAutoClimate(boolean on) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        synchronized (writeLock) {
            try {
                if (on && !hvacOn) ensureRowOn(row1Id);
                Class autoCls = Class.forName("org.dsi.ifc.caraircondition.AirconAuto");
                Object aObj = newStruct(autoCls);
                setBoolField(aObj, "normalAuto", on);
                setBoolField(aObj, "comfortAuto", false);
                callMethod("setAirconAutoMode",
                    new Class[] { Integer.TYPE, autoCls },
                    new Object[] { new Integer(zone1Id), aObj });
                callMethod("setAirconAutoMode",
                    new Class[] { Integer.TYPE, autoCls },
                    new Object[] { new Integer(zone2Id), aObj });
                synchronized (stateLock) { autoOn = on; }
                return on ? "自动空调已打开" : "自动空调已关闭";
            } catch (Throwable t) {
                VoiceLog.log("setAuto err: " + t);
                return "自动空调控制失败";
            }
        }
    }

    String setSync(boolean on) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        synchronized (writeLock) {
            try {
                Class syncCls = Class.forName("org.dsi.ifc.caraircondition.AirconSynchronisation");
                Object sObj = newStruct(syncCls);
                setIntField(sObj, "master", on ? 1 : 0);
                setBoolField(sObj, "slaveZL1R", on);
                setBoolField(sObj, "slaveZR1R", on);
                setBoolField(sObj, "slaveZL2R", on && hasRow2);
                setBoolField(sObj, "slaveZR2R", on && hasRow2);
                setBoolField(sObj, "slaveZL3R", false);
                setBoolField(sObj, "slaveZR3R", false);
                callMethod("setAirconSynchronisation", new Class[] { syncCls }, new Object[] { sObj });
                synchronized (stateLock) { syncOn = on; }
                return on ? "温区同步已打开" : "温区同步已关闭";
            } catch (Throwable t) {
                VoiceLog.log("setSync err: " + t);
                return "温区同步控制失败";
            }
        }
    }

    String setAc(boolean on) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        synchronized (writeLock) {
            try {
                if (on && !hvacOn) ensureRowOn(row1Id);
                callMethod("setAirconAC",
                    new Class[] { Boolean.TYPE },
                    new Object[] { on ? Boolean.TRUE : Boolean.FALSE });
                synchronized (stateLock) { acOn = on; }
                return on ? "制冷已打开" : "制冷已关闭";
            } catch (Throwable t) {
                VoiceLog.log("setAc err: " + t);
                return "制冷开关控制失败";
            }
        }
    }

    String setMaxAc(boolean on) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        synchronized (writeLock) {
            try {
                if (on && !hvacOn) ensureRowOn(row1Id);
                callMethod("setAirconMaxAC",
                    new Class[] { Boolean.TYPE },
                    new Object[] { on ? Boolean.TRUE : Boolean.FALSE });
                synchronized (stateLock) { maxAcOn = on; }
                return on ? "最大制冷已打开" : "最大制冷已关闭";
            } catch (Throwable t) {
                VoiceLog.log("setMaxAc err: " + t);
                return "最大制冷控制失败";
            }
        }
    }

    String setEcoAc(boolean on) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        if (!hasEcoAc) return "本车未配备节能空调模式";
        synchronized (writeLock) {
            try {
                if (on && !hvacOn) ensureRowOn(row1Id);
                callMethod("setAirconEcoAC",
                    new Class[] { Boolean.TYPE },
                    new Object[] { on ? Boolean.TRUE : Boolean.FALSE });
                synchronized (stateLock) { ecoAcOn = on; }
                return on ? "节能空调已打开" : "节能空调已关闭";
            } catch (Throwable t) {
                VoiceLog.log("setEcoAc err: " + t);
                return "节能空调控制失败";
            }
        }
    }

    String setAirCare(boolean on) {
        return setPureAirExtended(on, on, false);
    }

    String setPureAirExtended(boolean on, boolean ionisator, boolean fragrance) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        if (!hasAirCare) return "本车未配备空气净化功能";
        synchronized (writeLock) {
            try {
                if (on && !hvacOn) ensureRowOn(row1Id);
                Class paCls = Class.forName("org.dsi.ifc.caraircondition.AirconPureAirSetup");
                Object obj = (lastPureAirObj != null && paCls.isInstance(lastPureAirObj))
                    ? cloneStruct(lastPureAirObj) : newStruct(paCls);
                boolean ok = trySetAnyBoolField(obj, new String[] { "systemOnOff", "pureAir", "active", "state" }, on);
                trySetAnyBoolField(obj, new String[] { "ionisator" }, on && ionisator);
                trySetAnyBoolField(obj, new String[] { "fragrance" }, on && fragrance);
                if (!ok) {
                    VoiceLog.log("setAirCare unknown fields: " + describeObjectFields(obj));
                    return "空气净化字段未适配，请查看日志";
                }
                try {
                    callMethod("setAirconPureAirExtended", new Class[] { paCls }, new Object[] { obj });
                } catch (NoSuchMethodException fallback) {
                    callMethod("setAirconPureAir", new Class[] { paCls }, new Object[] { obj });
                }
                synchronized (stateLock) {
                    airCareOn = on;
                    pureAirIonisator = on && ionisator;
                    pureAirFragrance = on && fragrance;
                }
                return on ? "空气净化已打开" : "空气净化已关闭";
            } catch (Throwable t) {
                VoiceLog.log("setAirCare err: " + t);
                return "空气净化控制失败";
            }
        }
    }

    /**
     * 设置自动空调吹风风格：weak(柔和) / medium(标准) / strong(强劲)
     */
    String setClimateStyle(int zone, String style) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        String s = (style != null) ? style.trim().toLowerCase() : "medium";
        int val;
        String label;
        if ("weak".equals(s) || "soft".equals(s) || "0".equals(s) || "1".equals(s) || s.indexOf("柔") >= 0 || s.indexOf("轻") >= 0) {
            val = styleWeakId; label = "柔和";
        } else if ("strong".equals(s) || "3".equals(s) || s.indexOf("强") >= 0 || s.indexOf("劲") >= 0) {
            val = styleStrongId; label = "强劲";
        } else {
            val = styleMediumId; label = "标准";
        }
        synchronized (writeLock) {
            try {
                if (!hvacOn) ensureRowOn(row1Id);
                if (zone == 0) {
                    callMethod("setAirconClimateStyle",
                        new Class[] { Integer.TYPE, Integer.TYPE },
                        new Object[] { new Integer(zone1Id), new Integer(val) });
                    callMethod("setAirconClimateStyle",
                        new Class[] { Integer.TYPE, Integer.TYPE },
                        new Object[] { new Integer(zone2Id), new Integer(val) });
                } else {
                    callMethod("setAirconClimateStyle",
                        new Class[] { Integer.TYPE, Integer.TYPE },
                        new Object[] { new Integer(zoneIdFor(zone)), new Integer(val) });
                }
                synchronized (stateLock) { climateStyle = val; }
                return "空调吹风风格已设为" + label + "模式";
            } catch (Throwable t) {
                VoiceLog.log("setClimateStyle err: " + t);
                return "空调风格控制失败";
            }
        }
    }

    /**
     * 设置吹风方向：mode = "face" / "foot" / "window" / "face_foot" / "auto"
     */
    String setAirDistribution(int zone, String mode) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        if (!hasAirDist) return "本车不支持吹风方向调节";
        synchronized (writeLock) {
            try {
                if (!hvacOn) ensureRowOn(row1Id);
                Class distCls = Class.forName("org.dsi.ifc.caraircondition.AirconAirDistribution");
                Object dObj = newStruct(distCls);
                boolean isAuto = "auto".equals(mode);
                int upVal = ("window".equals(mode)) ? distMaxSteps : 0;
                int bodyVal = ("face".equals(mode) || "face_foot".equals(mode)) ? distMaxSteps : 0;
                int footVal = ("foot".equals(mode) || "face_foot".equals(mode)) ? distMaxSteps : 0;

                setIntField(dObj, "up", upVal);
                setIntField(dObj, "body", bodyVal);
                setIntField(dObj, "footwell", footVal);
                trySetAnyIntField(dObj, new String[] { "indirect" }, 0);
                trySetAnyIntField(dObj, new String[] { "side" }, 0);
                setBoolField(dObj, "automode", isAuto);
                trySetAnyBoolField(dObj, new String[] { "autoDemandOriented" }, false);

                if (zone == 0) {
                    callMethod("setAirconAirDistribution", new Class[] { Integer.TYPE, distCls }, new Object[] { new Integer(zone1Id), dObj });
                    callMethod("setAirconAirDistribution", new Class[] { Integer.TYPE, distCls }, new Object[] { new Integer(zone2Id), dObj });
                } else {
                    int zid = (zone == 2) ? zone2Id : zone1Id;
                    callMethod("setAirconAirDistribution", new Class[] { Integer.TYPE, distCls }, new Object[] { new Integer(zid), dObj });
                }
                synchronized (stateLock) {
                    ventUp = upVal > 0;
                    ventMid = bodyVal > 0;
                    ventLo = footVal > 0;
                    ventAuto = isAuto;
                }
                String prefix = (zone == 2) ? "副驾" : (zone == 1 ? "主驾" : "");
                if (isAuto) return prefix + "吹风方向已设为自动";
                if ("face".equals(mode)) return prefix + "已调为吹脸";
                if ("foot".equals(mode)) return prefix + "已调为吹脚";
                if ("window".equals(mode)) return prefix + "已调为吹挡风玻璃";
                return prefix + "已调为吹脸和吹脚";
            } catch (Throwable t) {
                VoiceLog.log("setAirDistribution err: " + t);
                return "吹风方向控制失败";
            }
        }
    }

    /**
     * 结构化直控入口（供 /ac?k=...&v=... 和手机测通页使用）。
     */
    String executeDirectKey(String key, String val) {
        if (dsiSvc == null) return "车机空调服务尚未就绪";
        if ("hvac_on".equals(key)) return setHvacOn(parseIntSafe(val, 0) != 0);
        if ("row2_on".equals(key)) return setRow2On(parseIntSafe(val, 0) != 0);
        if ("drv_temp_c".equals(key)) return setTempAbsolute(1, parseCelsiusToX10(val, 220));
        if ("psg_temp_c".equals(key)) return setTempAbsolute(2, parseCelsiusToX10(val, 220));
        if ("rear_temp_c".equals(key)) {
            int tx = parseCelsiusToX10(val, 220);
            String r1 = setTempAbsolute(3, tx);
            if (r1.indexOf("未配备") >= 0) return r1;
            setTempAbsolute(4, tx);
            return "后排温度已设为" + formatTempC(normalizeTempX10(tx)) + "度";
        }
        if ("drv_temp_delta".equals(key)) return adjustTempRelative(1, parseSignedDeltaX10(val, 10));
        if ("psg_temp_delta".equals(key)) return adjustTempRelative(2, parseSignedDeltaX10(val, 10));
        if ("fan_level".equals(key)) return setFanAbsolute(parseIntSafe(val, 2));
        if ("fan_delta".equals(key)) return adjustFanRelative(parseIntSafe(val, 1));
        if ("drv_seat_heat".equals(key)) return setSeatHeat(1, parseIntSafe(val, 0));
        if ("psg_seat_heat".equals(key)) return setSeatHeat(2, parseIntSafe(val, 0));
        if ("drv_seat_vent".equals(key)) return setSeatVent(1, parseIntSafe(val, 0));
        if ("psg_seat_vent".equals(key)) return setSeatVent(2, parseIntSafe(val, 0));
        if ("swh".equals(key)) {
            int v = parseIntSafe(val, 0);
            return setSteeringWheelHeat(v > 0, v);
        }
        if ("defrost".equals(key)) return setFrontDefrost(parseIntSafe(val, 0) != 0);
        if ("rear_defrost".equals(key)) return setRearDefrost(parseIntSafe(val, 0) != 0);
        if ("recirc".equals(key)) return setRecirc(parseIntSafe(val, 0) != 0);
        if ("auto_climate".equals(key)) return setAutoClimate(parseIntSafe(val, 1) != 0);
        if ("sync".equals(key)) return setSync(parseIntSafe(val, 1) != 0);
        if ("ac".equals(key)) return setAc(parseIntSafe(val, 1) != 0);
        if ("max_ac".equals(key)) return setMaxAc(parseIntSafe(val, 0) != 0);
        if ("eco_ac".equals(key)) return setEcoAc(parseIntSafe(val, 0) != 0);
        if ("aircare".equals(key)) return setAirCare(parseIntSafe(val, 0) != 0);
        if ("pure_air".equals(key)) return setPureAirExtended(parseIntSafe(val, 0) != 0, true, false);
        if ("climate_style".equals(key)) return setClimateStyle(0, val != null ? val : "medium");
        if ("vent".equals(key)) return setAirDistribution(0, val != null ? val : "auto");
        return "不支持的控制项";
    }

    String formatStatusSummary() {
        synchronized (stateLock) {
            StringBuffer sb = new StringBuffer(160);
            sb.append("空调").append(hvacOn ? "已开" : "已关");
            sb.append("，主驾").append(formatTempC(100 + drvTempRaw)).append("度");
            sb.append("，副驾").append(formatTempC(100 + psgTempRaw)).append("度");
            if (hasRow2) {
                sb.append("，后排").append(row2On ? (formatTempC(100 + rearLTempRaw) + "度") : "已关");
            }
            sb.append("，风量").append(fanAuto ? "自动" : (fanLevel + "档"));
            if (drvSeatHeat > 0 || psgSeatHeat > 0) {
                sb.append("，座椅加热主驾").append(drvSeatHeat).append("档副驾").append(psgSeatHeat).append("档");
            }
            if (drvSeatVent > 0 || psgSeatVent > 0) {
                sb.append("，座椅通风主驾").append(drvSeatVent).append("档副驾").append(psgSeatVent).append("档");
            }
            if (defrostOn) sb.append("，前挡除雾已开");
            if (rearDefrostOn) sb.append("，后挡加热已开");
            sb.append("，").append(recircOn ? "内循环" : "外循环");
            return sb.toString();
        }
    }

    String formatCapabilitiesJson(String ifDesc) {
        synchronized (stateLock) {
            StringBuffer sb = new StringBuffer(256);
            sb.append("{");
            sb.append("\"ready\":").append(dsiSvc != null);
            sb.append(",\"viewOptsReady\":").append(viewOptsMasterSeen && viewOptsRow1Seen);
            sb.append(",\"hasRow2\":").append(hasRow2);
            sb.append(",\"hasDrvSeatHeat\":").append(hasDrvSeatHeat);
            sb.append(",\"hasPsgSeatHeat\":").append(hasPsgSeatHeat);
            sb.append(",\"hasDrvSeatVent\":").append(hasDrvSeatVent);
            sb.append(",\"hasPsgSeatVent\":").append(hasPsgSeatVent);
            sb.append(",\"hasSteeringWheelHeat\":").append(hasSteeringWheelHeat);
            sb.append(",\"hasAirCare\":").append(hasAirCare);
            sb.append(",\"hasEcoAc\":").append(hasEcoAc);
            sb.append(",\"hasAirDist\":").append(hasAirDist);
            sb.append(",\"fanMaxSteps\":").append(fanMaxSteps);
            sb.append(",\"distMaxSteps\":").append(distMaxSteps);
            sb.append(",\"hvacOn\":").append(hvacOn);
            sb.append(",\"row2On\":").append(row2On);
            sb.append(",\"drvTempC\":").append(formatTempC(100 + drvTempRaw));
            sb.append(",\"psgTempC\":").append(formatTempC(100 + psgTempRaw));
            sb.append(",\"rearTempC\":").append(formatTempC(100 + rearLTempRaw));
            sb.append(",\"fanLevel\":").append(fanLevel);
            sb.append(",\"fanAuto\":").append(fanAuto);
            sb.append(",\"drvSeatHeat\":").append(drvSeatHeat);
            sb.append(",\"psgSeatHeat\":").append(psgSeatHeat);
            sb.append(",\"drvSeatVent\":").append(drvSeatVent);
            sb.append(",\"psgSeatVent\":").append(psgSeatVent);
            sb.append(",\"swhLevel\":").append(swhOn ? swhLevel : 0);
            sb.append(",\"defrostOn\":").append(defrostOn);
            sb.append(",\"rearDefrostOn\":").append(rearDefrostOn);
            sb.append(",\"recircOn\":").append(recircOn);
            sb.append(",\"autoOn\":").append(autoOn);
            sb.append(",\"syncOn\":").append(syncOn);
            sb.append(",\"acOn\":").append(acOn);
            sb.append(",\"maxAcOn\":").append(maxAcOn);
            sb.append(",\"ecoAcOn\":").append(ecoAcOn);
            sb.append(",\"airCareOn\":").append(airCareOn);
            sb.append(",\"climateStyle\":").append(climateStyle);
            sb.append(",\"pureAirIon\":").append(pureAirIonisator);
            sb.append(",\"carplayIfs\":\"").append(escapeJson(ifDesc)).append("\"");
            extCtrl.appendExtFieldsToCaps(sb);
            sb.append("}");
            return sb.toString();
        }
    }

    /* ======================== 内部工具函数 ======================== */

    private void ensureRowOn(int rowId) {
        try {
            callMethod("setAirconSystemOnOffRow",
                new Class[] { Integer.TYPE, Boolean.TYPE },
                new Object[] { new Integer(rowId), Boolean.TRUE });
            synchronized (stateLock) {
                if (rowId == row1Id) hvacOn = true;
                else if (rowId == row2Id) row2On = true;
            }
            sleepQuiet(80L);
        } catch (Throwable t) {
            VoiceLog.log("ensureRowOn err: " + t);
        }
    }

    private int zoneIdFor(int zone) {
        if (zone == 2) return zone2Id;
        if (zone == 3) return zone3Id;
        if (zone == 4) return zone4Id;
        return zone1Id;
    }

    private static String zoneLabel(int zone) {
        if (zone == 2) return "副驾";
        if (zone == 3) return "后排左侧";
        if (zone == 4) return "后排右侧";
        return "主驾";
    }

    static int normalizeTempX10(int tx10) {
        if (tx10 < 160) tx10 = 160;
        if (tx10 > 280) tx10 = 280;
        return ((tx10 + 2) / 5) * 5;
    }

    static String formatTempC(int tx10) {
        int whole = tx10 / 10;
        int frac = tx10 % 10;
        if (frac == 0) return String.valueOf(whole);
        return whole + "." + frac;
    }

    private static int rawSeatToLevel(int st, int val) {
        if (st == 0 || val <= 0) return 0;
        if (val >= 5) return 3;
        if (val >= 3) return 2;
        return 1;
    }

    private static int levelToRawSeat(int lvl) {
        if (lvl <= 0) return 0;
        if (lvl == 1) return 2;
        if (lvl == 2) return 4;
        return 6;
    }

    private static int clamp(int v, int lo, int hi) {
        if (v < lo) return lo;
        if (v > hi) return hi;
        return v;
    }

    private static int parseIntSafe(String s, int defVal) {
        if (s == null) return defVal;
        try { return Integer.parseInt(s.trim()); } catch (Throwable ignored) { return defVal; }
    }

    private static int parseCelsiusToX10(String s, int defX10) {
        if (s == null) return defX10;
        try {
            double d = Double.parseDouble(s.trim());
            return normalizeTempX10((int) Math.round(d * 10.0));
        } catch (Throwable ignored) {
            return defX10;
        }
    }

    private static int parseSignedDeltaX10(String s, int defX10) {
        if (s == null) return defX10;
        try {
            double d = Double.parseDouble(s.trim());
            int x = (int) Math.round(d * 10.0);
            if (x > 80) x = 80;
            if (x < -80) x = -80;
            return x;
        } catch (Throwable ignored) {
            return defX10;
        }
    }

    private void callMethod(String name, Class[] paramTypes, Object[] args) throws Exception {
        Method m = svcCls.getMethod(name, paramTypes);
        m.invoke(dsiSvc, args);
    }

    private static Object invokeGetService(Object dsiProxy, Class svcCls) throws Exception {
        Method[] ms = dsiProxy.getClass().getMethods();
        for (int i = 0; i < ms.length; i++) {
            if ("getService".equals(ms[i].getName())) {
                Class[] pt = ms[i].getParameterTypes();
                if (pt.length == 2 && !pt[0].isPrimitive() && pt[1] == Class.class) {
                    return ms[i].invoke(dsiProxy, new Object[] { null, svcCls });
                }
            }
        }
        throw new NoSuchMethodException("DSIProxy.getService(*, Class) not found");
    }

    private static Method findNotifMethod(Class cls, String name) {
        Method[] ms = cls.getMethods();
        for (int i = 0; i < ms.length; i++) {
            if (name.equals(ms[i].getName())) {
                Class[] pt = ms[i].getParameterTypes();
                if (pt.length == 2 && pt[0] == int[].class && DSIListener.class.isAssignableFrom(pt[1])) {
                    return ms[i];
                }
            }
        }
        return null;
    }

    private static int getStaticInt(Class cls, String fieldName, int defVal) {
        try {
            Field f = cls.getField(fieldName);
            if (Modifier.isStatic(f.getModifiers()) && f.getType() == Integer.TYPE) {
                return f.getInt(null);
            }
        } catch (Throwable ignored) {}
        return defVal;
    }

    private static int[] collectWatchAttrs(Class sc) {
        int[] tmp = new int[WATCH_ATTRS.length];
        int n = 0;
        for (int i = 0; i < WATCH_ATTRS.length; i++) {
            int id = getStaticInt(sc, WATCH_ATTRS[i], -1);
            if (id > 0) {
                boolean dup = false;
                for (int k = 0; k < n; k++) {
                    if (tmp[k] == id) { dup = true; break; }
                }
                if (!dup) tmp[n++] = id;
            }
        }
        int[] out = new int[n];
        System.arraycopy(tmp, 0, out, 0, n);
        return out;
    }

    private static boolean isValidFlag(Object[] args) {
        if (args == null || args.length < 2) return false;
        Object last = args[args.length - 1];
        return (last instanceof Integer) && ((Integer) last).intValue() == 1;
    }

    /**
     * 与 VehicleExtController.isVoEquipped() 对齐：
     * 放行 state == 1 (NOT_ACCESSIBLE，未点火/关空调时暂不可操作但已装硬件) 与 state == 2 (NORMAL_OPERATION)。
     */
    private static boolean isVoAvailable(Object vo) {
        if (vo == null) return false;
        int st = readIntField(vo, "state", -1);
        return st == 1 || st == 2;
    }

    private static boolean isAnyVoSubFieldAvailable(Object container) {
        if (container == null) return false;
        try {
            Field[] fs = container.getClass().getFields();
            for (int i = 0; i < fs.length; i++) {
                if (Modifier.isStatic(fs[i].getModifiers())) continue;
                Object sub = fs[i].get(container);
                if (sub != null && isVoAvailable(sub)) return true;
            }
        } catch (Throwable ignored) {}
        return false;
    }

    private static Object newStruct(Class cls) throws Exception {
        try {
            return cls.newInstance();
        } catch (Throwable ignored) {
            Constructor[] cs = cls.getConstructors();
            for (int i = 0; i < cs.length; i++) {
                Class[] pt = cs[i].getParameterTypes();
                Object[] a = new Object[pt.length];
                for (int j = 0; j < pt.length; j++) {
                    if (pt[j] == Integer.TYPE) a[j] = new Integer(0);
                    else if (pt[j] == Boolean.TYPE) a[j] = Boolean.FALSE;
                    else if (pt[j] == Float.TYPE) a[j] = new Float(0.0f);
                    else a[j] = null;
                }
                return cs[i].newInstance(a);
            }
            throw new InstantiationException("No usable constructor on " + cls.getName());
        }
    }

    private static Object cloneStruct(Object src) throws Exception {
        Class cls = src.getClass();
        Object dst = newStruct(cls);
        Field[] fs = cls.getDeclaredFields();
        for (int i = 0; i < fs.length; i++) {
            int mod = fs[i].getModifiers();
            if (Modifier.isStatic(mod) || Modifier.isFinal(mod)) continue;
            try {
                fs[i].setAccessible(true);
                fs[i].set(dst, fs[i].get(src));
            } catch (Throwable ignored) {}
        }
        return dst;
    }

    private static Field findField(Class cls, String name) throws Exception {
        try {
            return cls.getField(name);
        } catch (NoSuchFieldException e) {
            Field f = cls.getDeclaredField(name);
            f.setAccessible(true);
            return f;
        }
    }

    private static void setIntField(Object obj, String field, int val) throws Exception {
        findField(obj.getClass(), field).setInt(obj, val);
    }

    private static void setBoolField(Object obj, String field, boolean val) throws Exception {
        findField(obj.getClass(), field).setBoolean(obj, val);
    }

    private static boolean trySetAnyBoolField(Object obj, String[] names, boolean val) {
        for (int i = 0; i < names.length; i++) {
            try {
                Field f = findField(obj.getClass(), names[i]);
                if (f.getType() == Boolean.TYPE) {
                    f.setBoolean(obj, val);
                    return true;
                }
            } catch (Throwable ignored) {}
        }
        return false;
    }

    private static boolean trySetAnyIntField(Object obj, String[] names, int val) {
        for (int i = 0; i < names.length; i++) {
            try {
                Field f = findField(obj.getClass(), names[i]);
                if (f.getType() == Integer.TYPE) {
                    f.setInt(obj, val);
                    return true;
                }
            } catch (Throwable ignored) {}
        }
        return false;
    }

    private static boolean detectFirstBooleanField(Object obj, String[] names, boolean defVal) {
        for (int i = 0; i < names.length; i++) {
            try {
                Field f = findField(obj.getClass(), names[i]);
                if (f.getType() == Boolean.TYPE) return f.getBoolean(obj);
            } catch (Throwable ignored) {}
        }
        return defVal;
    }

    private static int detectFirstIntField(Object obj, String[] names, int defVal) {
        for (int i = 0; i < names.length; i++) {
            try {
                Field f = findField(obj.getClass(), names[i]);
                if (f.getType() == Integer.TYPE) return f.getInt(obj);
            } catch (Throwable ignored) {}
        }
        return defVal;
    }

    private static Object readObjField(Object obj, String field) {
        if (obj == null) return null;
        try { return findField(obj.getClass(), field).get(obj); } catch (Throwable ignored) { return null; }
    }

    private static int readIntField(Object obj, String field, int defVal) {
        if (obj == null) return defVal;
        try {
            Object v = findField(obj.getClass(), field).get(obj);
            if (v instanceof Number) return ((Number) v).intValue();
        } catch (Throwable ignored) {}
        return defVal;
    }

    private static boolean readBoolField(Object obj, String field, boolean defVal) {
        if (obj == null) return defVal;
        try {
            Object v = findField(obj.getClass(), field).get(obj);
            if (v instanceof Boolean) return ((Boolean) v).booleanValue();
        } catch (Throwable ignored) {}
        return defVal;
    }

    private static String describeObjectFields(Object obj) {
        if (obj == null) return "null";
        StringBuffer sb = new StringBuffer();
        Field[] fs = obj.getClass().getDeclaredFields();
        for (int i = 0; i < fs.length; i++) {
            if (Modifier.isStatic(fs[i].getModifiers())) continue;
            if (sb.length() > 0) sb.append(", ");
            sb.append(fs[i].getType().getName()).append(' ').append(fs[i].getName());
            try {
                fs[i].setAccessible(true);
                sb.append('=').append(String.valueOf(fs[i].get(obj)));
            } catch (Throwable ignored) {}
        }
        return sb.toString();
    }

    private static boolean asBool(Object o) {
        return (o instanceof Boolean) && ((Boolean) o).booleanValue();
    }

    private static int asInt(Object o) {
        return (o instanceof Number) ? ((Number) o).intValue() : 0;
    }

    private static String escapeJson(String s) {
        if (s == null) return "";
        StringBuffer sb = new StringBuffer(s.length());
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '"' || c == '\\') sb.append('\\').append(c);
            else if (c >= 32) sb.append(c);
        }
        return sb.toString();
    }
}
