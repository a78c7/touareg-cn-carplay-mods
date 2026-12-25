// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
package vwvc;

import java.io.File;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.lang.reflect.Proxy;
import java.util.Hashtable;
import org.dsi.ifc.base.DSIListener;
import org.osgi.framework.BundleContext;
import org.osgi.framework.ServiceReference;

/**
 * 途锐 CR7 / MH2p 全车扩展控车与遥测汇聚控制器 v2.1（纯 Java 1.4 / IBM J9 foun11 兼容）。
 *
 * 严格故障隔离设计：
 *   - 6 个独立控车 DSI 服务（氛围灯、座椅按摩、驾驶模式/空悬、自动启停、W-HUD、丹拿音响）
 *     + 1 个只读后备箱未关监测服务（DSICarParkingSystem 的 ATTR_VPSVIDEOINFO / ATTR_PDCINFO），
 *     各自独立 try/catch 反射绑定与退避重试，任一缺失或异常绝不影响 ClimateController 原有空调功能；
 *   - 汇聚 /tmp/dash.state 全车遥测、车窗/天窗/车门/后备箱未关监测与全部 DSI 实时状态，供 GET /snapshot 与多意图语音查询秒读。
 */
final class VehicleExtController {
    private static final String FACTORY_NAME = "de.vw.mib.asl.framework.api.dsiproxy.DSIProxyFactory";

    static final int SERVICE_COUNT = 9;
    private VehicleHealth health = new VehicleHealth();
    private volatile DsiAllVoProbe.SharedBinding tires, oil;

    // 可被离线单测覆盖的文件路径（实车默认路径）
    static String dashStatePath = "/tmp/dash.state";
    static String clusterJarPath = "/mnt/app/eso/hmi/lsd/jars/VWClusterNav_v6.jar";
    private volatile boolean dashSourceSeen;
    static String autoSsOffFlagPath = "/mnt/persist_new/vw_homekit/auto_ss_off";
    static String clusterTogglePath = "/tmp/vwcn_toggle";
    private static final Object TOGGLE_LOCK = new Object();
    private static int toggleSeq = 0;

    // 30 色途锐标准氛围灯色盘（1..30）：{ 中文名, R, G, B }
    static final String[] AMBIENT_NAMES = new String[] {
        "冷白", "暖白", "冰晶蓝", "天空蓝", "海洋蓝", "深海蓝",
        "湖水青", "极光青", "薄荷绿", "翡翠绿", "森林绿", "青柠绿",
        "阳光黄", "香槟金", "琥珀金", "暖橙色", "日落橙", "熔岩橙",
        "珊瑚红", "火焰红", "酒红色", "玫瑰红", "樱花粉", "桃红色",
        "品红色", "兰花紫", "紫罗兰", "魅惑紫", "薰衣草", "星夜蓝"
    };
    static final int[][] AMBIENT_RGB = new int[][] {
        { 235, 244, 255 }, { 255, 238, 210 }, {  90, 200, 255 }, {  30, 144, 255 }, {   0, 102, 235 }, {  15,  55, 180 },
        {   0, 205, 220 }, {  20, 235, 205 }, {  72, 240, 170 }, {  16, 185, 129 }, {  22, 140,  75 }, { 145, 230,  45 },
        { 255, 225,  40 }, { 245, 195,  85 }, { 245, 158,  11 }, { 255, 120,  20 }, { 255,  88,  25 }, { 245,  62,  15 },
        { 255,  95,  95 }, { 239,  35,  35 }, { 165,  20,  45 }, { 244,  63,  94 }, { 255, 145, 185 }, { 255,  70, 150 },
        { 225,  35, 195 }, { 185,  85, 235 }, { 139,  92, 246 }, { 105,  45, 220 }, { 165, 140, 255 }, {  65,  85, 225 }
    };

    private final Object stateLock = new Object();
    private final Object writeLock = new Object();

    // 7 个独立 DSI 句柄（每个独立隔离）
    private Object lightSvc = null;
    private Class lightCls = null;
    private DSIListener lightLsn = null;
    private int[] lightAttrs = null;

    private Object seatSvc = null;
    private Class seatCls = null;
    private DSIListener seatLsn = null;
    private int[] seatAttrs = null;
    private int seatPos1RL = 1;
    private int seatPos1RR = 2;

    private Object driveSvc = null;
    private Class driveCls = null;
    private DSIListener driveLsn = null;
    private int[] driveAttrs = null;
    private int profEco = 5;
    private int profComfort = 1;
    private int profNormal = 2;
    private int profSport = 3;
    private int profOffroad = 4;
    private int profSnow = 10;
    private int profIndividual = 7;

    private Object ecoSvc = null;
    private Class ecoCls = null;
    private DSIListener ecoLsn = null;
    private int[] ecoAttrs = null;
    private boolean autoSsBootApplied = false;

    private Object kombiSvc = null;
    private Class kombiCls = null;
    private DSIListener kombiLsn = null;
    private int[] kombiAttrs = null;
    private int hudColDefault = 0;
    private int hudColAlt = 1;
    private int hudDesignAuto = 0;

    private Object soundSvc = null;
    private Class soundCls = null;
    private DSIListener soundLsn = null;
    private int[] soundAttrs = null;
    private int soundConnId = 1;

    private Object parkingSvc = null;
    private Class parkingCls = null;
    private DSIListener parkingLsn = null;
    private int[] parkingAttrs = null;

    // 实时状态缓存
    private boolean ambientOn = true;
    private int ambientBrightness = 70;     // 0..100
    private int ambientColorIndex = 3;      // 1..30 (默认冰晶蓝)
    private int ambientR = 90;
    private int ambientG = 200;
    private int ambientB = 255;
    private int ambientHue = 200;           // 0..360
    private int ambientSat = 65;            // 0..100
    private int ambientProfile = 1;

    private boolean drvMassageOn = false;
    private int drvMassageProgram = 1;      // 1..8
    private int drvMassageIntensity = 2;    // 1..3
    private boolean psgMassageOn = false;
    private int psgMassageProgram = 1;
    private int psgMassageIntensity = 2;

    private String driveMode = "normal";    // eco/comfort/normal/sport/offroad/snow/individual
    private int driveProfileId = 2;
    private boolean suspensionLiftOn = false;
    private boolean suspensionLoadingOn = false;
    private int suspensionLevel = 0;

    private boolean startStopEnabled = true;

    private boolean hudOn = true;
    private int hudBrightness = 60;         // 0..100 (step 5)
    private int hudHeight = 50;             // 0..100 (step 5, stock HUDSettingsController)
    private boolean hudSnowMode = false;

    private int soundEq = 0;                // 0=标准 1=动感 2=人声 3=纯净
    private int soundPosition = 0;          // 0=全车 1=主驾 2=前排 3=后排

    private boolean vpsTrunkValid = false;
    private boolean vpsTrunkOpen = false;
    private boolean pdcTrunkValid = false;
    private boolean pdcTrunkOpen = false;
    private long vpsTrunkTimestamp, pdcTrunkTimestamp;
    private int trunkGeneration;
    private final long[] lastQuery = new long[3];
    private final boolean[] queryBusy = new boolean[3], queryFault = new boolean[3];
    private final long createdAt = MonoTick.ms();

    // 硬件选装自适应探测（基于原厂各模块 ViewOptions / 预设列表掩码；未收到 ViewOptions 前对已绑定服务暂保持兼容，收到后严格按硬件真实选装过滤）
    private boolean lightVoSeen = false;
    private boolean seatVoSeen = false;
    private boolean charismaVoSeen = false;
    private boolean suspVoSeen = false;
    private boolean eaVoSeen = false;
    private boolean ssVoSeen = false;
    private boolean hudVoSeen = false;
    private boolean soundListSeen = false;
    private volatile boolean initialBindPassDone = false;



    private boolean hasAmbient = true;
    private boolean hasLightContour = false;
    private boolean hasLightProfile1 = false;
    private boolean hasLightProfile8 = false;
    private boolean hasLightRgbList = false;
    private int[][] factoryRgbList = null;  // 实车原厂 30 色 RGB 列表（从 DSICarLight 动态拉取，确保中控屏与仪表盘同步匹配）
    private boolean[] factoryRgbFilled = null;
    private int factoryRgbCount = 0;
    private int factoryRgbTotal = 0;
    private int factoryRgbExpectedStart = 0;
    private int factoryRgbTxId = 1;
    private int factoryRgbExpectedTxId = -1;
    private int factoryRgbPagesSent = 0;
    private boolean factoryRgbInFlight = false;
    private static final int FACTORY_RGB_MAX_PAGES = 8;
    private boolean hasDrvMassage = true;
    private boolean hasPsgMassage = true;
    private boolean hasDriveMode = true;
    private boolean hasEcoMode = true;
    private boolean hasComfortMode = true;
    private boolean hasNormalMode = true;
    private boolean hasSportMode = true;
    private boolean hasOffroadMode = true;
    private boolean hasSnowMode = true;
    private boolean hasIndividualMode = true;
    private boolean hasAirSuspension = true;
    private boolean hasStartStop = true;
    private boolean eaStartStopAvail = false;
    private boolean ssStateAvail = false;
    private boolean hasHud = true;
    private boolean hasHudSnow = true;
    private boolean hasDynaudio = true;
    private int soundEqMask = 0;
    private int soundPosMask = 0;

    private boolean isAmbientSupported() {
        synchronized (stateLock) { return lightSvc != null && hasAmbient; }
    }
    private boolean isDrvMassageSupported() {
        synchronized (stateLock) { return seatSvc != null && hasDrvMassage; }
    }
    private boolean isPsgMassageSupported() {
        synchronized (stateLock) { return seatSvc != null && hasPsgMassage; }
    }
    private boolean isDriveModeSupported() {
        synchronized (stateLock) { return driveSvc != null && hasDriveMode; }
    }
    private boolean isSportModeSupported() {
        synchronized (stateLock) { return driveSvc != null && hasDriveMode && hasSportMode; }
    }
    private boolean isOffroadModeSupported() {
        synchronized (stateLock) { return driveSvc != null && hasDriveMode && hasOffroadMode; }
    }
    private boolean isAirSuspensionSupported() {
        synchronized (stateLock) { return driveSvc != null && hasAirSuspension; }
    }
    private boolean isStartStopSupported() {
        synchronized (stateLock) { return ecoSvc != null && hasStartStop; }
    }
    private boolean isHudSupported() {
        synchronized (stateLock) { return kombiSvc != null && hasHud; }
    }
    private boolean isHudSnowSupported() {
        synchronized (stateLock) { return kombiSvc != null && hasHud && hasHudSnow; }
    }
    private boolean isDynaudioSupported() {
        synchronized (stateLock) { return soundSvc != null && hasDynaudio; }
    }

    /**
     * 判断已绑定的核心扩展控车模块是否均已收到原厂 ViewOptions 硬件配置回报。
     * 必须等首轮 tryBindMissing() 扫描完成后才允许返回 true，避免刚绑前几个就抢跑导致 HomeKit c# 连跳；
     * 只读后备箱检测服务 DSICarParkingSystem 不阻塞 extViewOptsReady，保证 34 个 HomeKit 配件零波动。
     */
    boolean isExtViewOptsReady() {
        if (!initialBindPassDone) return false;
        synchronized (stateLock) {
            if (lightSvc == null && seatSvc == null && driveSvc == null
                && ecoSvc == null && kombiSvc == null && soundSvc == null) {
                return false;
            }
            if (lightSvc != null && !lightVoSeen) return false;
            if (seatSvc != null && !seatVoSeen) return false;
            if (driveSvc != null && (!charismaVoSeen || !suspVoSeen)) return false;
            if (ecoSvc != null && !eaVoSeen && !ssVoSeen) return false;
            if (kombiSvc != null && !hudVoSeen) return false;
            return true;
        }
    }

    private void tryAutoDisableStartStopOnBoot() {
        if (autoSsBootApplied || ecoSvc == null || !isStartStopSupported()) return;
        if (autoSsOffFlagPath != null && new File(autoSsOffFlagPath).exists()) {
            autoSsBootApplied = true;
            try {
                callOn(ecoSvc, ecoCls, "setEAStartStop", new Class[] { Boolean.TYPE }, new Object[] { Boolean.FALSE });
                synchronized (stateLock) { startStopEnabled = false; }
                VoiceLog.log("EXT Auto-disabled Start/Stop on boot (" + autoSsOffFlagPath + ")");
            } catch (Throwable e2) {
                VoiceLog.log("EXT Auto-disable Start/Stop err: " + e2);
            }
        }
    }

    /* ======================== 生命周期：逐服务隔离绑定 ======================== */

    void tryBindMissing(int attempt) {
        Object proxy = getDsiProxyQuiet();
        if (proxy == null) return;
        if (lightSvc == null) bindLight(proxy, attempt);
        if (seatSvc == null) bindSeat(proxy, attempt);
        if (driveSvc == null) bindDrive(proxy, attempt);
        if (ecoSvc == null) bindEco(proxy, attempt);
        if (kombiSvc == null) bindKombi(proxy, attempt);
        if (soundSvc == null) bindSound(proxy, attempt);
        if (parkingSvc == null) bindParking(proxy, attempt);
        // These two optional, read-only services do not affect HomeKit readiness.
        if (tires == null) {
            tires = bindReadOnly(proxy, "de.vw.mib.dsi.carcomfort.", "DSICarComfort", "ATTR_RDKTIREDISPLAY");
            if (tires == null) tires = bindReadOnly(proxy, "org.dsi.ifc.carcomfort.", "DSICarComfort", "ATTR_RDKTIREDISPLAY");
        }
        if (oil == null) oil = bindReadOnly(proxy, "org.dsi.ifc.carvehiclestates.", "DSICarVehicleStates", "ATTR_OILLEVELDATA");
        initialBindPassDone = true;
    }

    private DsiAllVoProbe.SharedBinding bindReadOnly(Object proxy, String pkg, String key, String attr) {
        try {
            Class sc = Class.forName(pkg + key);
            Class lc = Class.forName(pkg + key + "Listener");
            int id = getStaticInt(sc, attr, -1);
            Method set = findNotifMethod(sc, "setNotification");
            if (id < 0 || set == null) return null;
            Object svc = invokeGetService(proxy, sc);
            if (svc == null) return null;
            DSIListener listener = makeListener(lc, key);
            int[] attrs = new int[] { id };
            set.invoke(svc, new Object[] { attrs, listener });
            return new DsiAllVoProbe.SharedBinding(key, svc, sc, listener, attrs);
        } catch (Throwable ignored) { return null; }
    }

    int countBoundServices() {
        int n = 0;
        if (lightSvc != null) n++;
        if (seatSvc != null) n++;
        if (driveSvc != null) n++;
        if (ecoSvc != null) n++;
        if (kombiSvc != null) n++;
        if (soundSvc != null) n++;
        if (parkingSvc != null) n++;
        if (tires != null) n++;
        if (oil != null) n++;
        return n;
    }

    DsiAllVoProbe.SharedBinding[] getExtBindingSnapshots() {
        return new DsiAllVoProbe.SharedBinding[] {
            new DsiAllVoProbe.SharedBinding("DSICarLight", lightSvc, lightCls, lightLsn, lightAttrs),
            new DsiAllVoProbe.SharedBinding("DSICarSeat", seatSvc, seatCls, seatLsn, seatAttrs),
            new DsiAllVoProbe.SharedBinding("DSICarDrivingCharacteristics", driveSvc, driveCls, driveLsn, driveAttrs),
            new DsiAllVoProbe.SharedBinding("DSICarEco", ecoSvc, ecoCls, ecoLsn, ecoAttrs),
            new DsiAllVoProbe.SharedBinding("DSICarKombi", kombiSvc, kombiCls, kombiLsn, kombiAttrs),
            new DsiAllVoProbe.SharedBinding("DSISound", soundSvc, soundCls, soundLsn, soundAttrs),
            new DsiAllVoProbe.SharedBinding("DSICarParkingSystem", parkingSvc, parkingCls, parkingLsn, parkingAttrs),
            tires, oil
        };
    }

    private static String svcKeyForTag(String tag) {
        if ("light".equals(tag)) return "DSICarLight";
        if ("seat".equals(tag)) return "DSICarSeat";
        if ("drive".equals(tag)) return "DSICarDrivingCharacteristics";
        if ("eco".equals(tag)) return "DSICarEco";
        if ("kombi".equals(tag)) return "DSICarKombi";
        if ("sound".equals(tag)) return "DSISound";
        if ("parking".equals(tag)) return "DSICarParkingSystem";
        return tag;
    }

    void cleanup() {
        initialBindPassDone = false;
        clearSub(lightSvc, lightCls, lightAttrs, lightLsn); lightSvc = null;
        clearSub(seatSvc, seatCls, seatAttrs, seatLsn); seatSvc = null;
        clearSub(driveSvc, driveCls, driveAttrs, driveLsn); driveSvc = null;
        clearSub(ecoSvc, ecoCls, ecoAttrs, ecoLsn); ecoSvc = null;
        clearSub(kombiSvc, kombiCls, kombiAttrs, kombiLsn); kombiSvc = null;
        clearSub(soundSvc, soundCls, soundAttrs, soundLsn); soundSvc = null;
        clearSub(parkingSvc, parkingCls, parkingAttrs, parkingLsn); parkingSvc = null;
        clearReadOnly(tires); tires = null;
        clearReadOnly(oil); oil = null;
        synchronized (stateLock) {
            health = new VehicleHealth();
            vpsTrunkTimestamp = pdcTrunkTimestamp = 0L;
            vpsTrunkOpen = pdcTrunkOpen = vpsTrunkValid = pdcTrunkValid = false;
            trunkGeneration = 0;
        }
    }

    private static void clearReadOnly(DsiAllVoProbe.SharedBinding b) {
        if (b != null) clearSub(b.svc, b.svcCls, b.coreAttrs, b.listener);
    }

    private void bindLight(Object proxy, int attempt) {
        try {
            Class sc = Class.forName("org.dsi.ifc.carlight.DSICarLight");
            Class lc = Class.forName("org.dsi.ifc.carlight.DSICarLightListener");
            Object svc = invokeGetService(proxy, sc);
            if (svc == null) return;
            int[] attrs = collectAttrs(sc, new String[] {
                "ATTR_INTLIGHTVIEWOPTIONS",
                "ATTR_INTLIGHTACTIVEPROFILE", "ATTR_INTLIGHTAMBIENTLIGHTCOLOR",
                "ATTR_INTLIGHTCONTOURLIGHTCOLOR", "ATTR_INTLIGHTBRIGHTNESS",
                "ATTR_INTLIGHTCOLOUR", "ATTR_INTLIGHTSTATE",
                "ATTR_INTLIGHTILLUMINATIONPROFILE1", "ATTR_INTLIGHTILLUMINATIONPROFILE8",
                "ATTR_INTLIGHTRGBCOLORLISTTOTALNUMBEROFELEMENTS",
                "ATTR_INTLIGHTRGBCOLORLISTUPDATEINFO"
            });
            DSIListener lsn = makeListener(lc, "light");
            /* 先赋值句柄再订阅：MH2p 上 setNotification 会同步回调，避免同步拉原厂 30 色表时 lightSvc 仍为 null */
            lightCls = sc; lightSvc = svc; lightLsn = lsn; lightAttrs = attrs;
            subscribeAttrs(svc, sc, attrs, lsn);
            VoiceLog.log("EXT bound DSICarLight (" + attrs.length + " attrs)");
        } catch (Throwable t) {
            lightCls = null; lightSvc = null; lightLsn = null; lightAttrs = null;
            if (attempt == 1) VoiceLog.log("EXT DSICarLight skip: " + t);
        }
    }

    private void bindSeat(Object proxy, int attempt) {
        try {
            Class sc = Class.forName("org.dsi.ifc.carseat.DSICarSeat");
            Class lc = Class.forName("org.dsi.ifc.carseat.DSICarSeatListener");
            Object svc = invokeGetService(proxy, sc);
            if (svc == null) return;
            seatPos1RL = getStaticInt(sc, "SEATPOSITION_SEAT_1RL", 1);
            seatPos1RR = getStaticInt(sc, "SEATPOSITION_SEAT_1RR", 2);
            int[] attrs = collectAttrs(sc, new String[] {
                "ATTR_SEATVIEWOPTIONS",
                "ATTR_SEATMASSAGEDATA1RL", "ATTR_SEATMASSAGEDATA1RR",
                "ATTR_SEATMASSAGESWITCHER1RL", "ATTR_SEATMASSAGESWITCHER1RR",
                "ATTR_SEATPREMIUMMASSAGEDATA1RL", "ATTR_SEATPREMIUMMASSAGEDATA1RR"
            });
            DSIListener lsn = makeListener(lc, "seat");
            seatCls = sc; seatSvc = svc; seatLsn = lsn; seatAttrs = attrs;
            subscribeAttrs(svc, sc, attrs, lsn);
            VoiceLog.log("EXT bound DSICarSeat (1RL=" + seatPos1RL + " 1RR=" + seatPos1RR + ")");
        } catch (Throwable t) {
            seatCls = null; seatSvc = null; seatLsn = null; seatAttrs = null;
            if (attempt == 1) VoiceLog.log("EXT DSICarSeat skip: " + t);
        }
    }

    private void bindDrive(Object proxy, int attempt) {
        try {
            Class sc = Class.forName("org.dsi.ifc.cardrivingcharacteristics.DSICarDrivingCharacteristics");
            Class lc = Class.forName("org.dsi.ifc.cardrivingcharacteristics.DSICarDrivingCharacteristicsListener");
            Object svc = invokeGetService(proxy, sc);
            if (svc == null) return;
            profComfort = getStaticInt(sc, "CHARISMAPROFILES_COMFORT", 1);
            profNormal = getStaticInt(sc, "CHARISMAPROFILES_AUTO_NORMAL", 2);
            profEco = getStaticInt(sc, "CHARISMAPROFILES_EFFICIENCY", 5);
            profSport = getStaticInt(sc, "CHARISMAPROFILES_DYNAMIC",
                getStaticInt(sc, "CHARISMAPROFILES_SPORT_RACE", 3));
            profIndividual = getStaticInt(sc, "CHARISMAPROFILES_INDIVIDUAL", 7);
            profOffroad = getStaticInt(sc, "CHARISMAPROFILES_OFFROAD_ALLROAD", 4);
            profSnow = getStaticInt(sc, "CHARISMAPROFILES_OFFROADLEVEL2", 10);
            int[] attrs = collectAttrs(sc, new String[] {
                "ATTR_CHARISMAVIEWOPTIONS",
                "ATTR_SUSPENSIONCONTROLVIEWOPTIONS",
                "ATTR_CHARISMAACTIVEPROFILE",
                "ATTR_SUSPENSIONCONTROLLIFTMODE",
                "ATTR_SUSPENSIONCONTROLLOADINGMODE",
                "ATTR_SUSPENSIONCONTROLACTIVEMODE",
                "ATTR_SUSPENSIONCONTROLCURRENTLEVEL",
                "ATTR_SUSPENSIONCONTROLTARGETLEVEL",
                "ATTR_SUSPENSIONCONTROLOPERATIONMESSAGES"
            });
            DSIListener lsn = makeListener(lc, "drive");
            driveCls = sc; driveSvc = svc; driveLsn = lsn; driveAttrs = attrs;
            subscribeAttrs(svc, sc, attrs, lsn);
            VoiceLog.log("EXT bound DSICarDrivingCharacteristics");
        } catch (Throwable t) {
            driveCls = null; driveSvc = null; driveLsn = null; driveAttrs = null;
            if (attempt == 1) VoiceLog.log("EXT DSICarDrivingCharacteristics skip: " + t);
        }
    }

    private void bindEco(Object proxy, int attempt) {
        try {
            Class sc = Class.forName("org.dsi.ifc.careco.DSICarEco");
            Class lc = Class.forName("org.dsi.ifc.careco.DSICarEcoListener");
            Object svc = invokeGetService(proxy, sc);
            if (svc == null) return;
            int[] attrs = collectAttrs(sc, new String[] {
                "ATTR_EAVIEWOPTIONS", "ATTR_STARTSTOPVIEWOPTIONS",
                "ATTR_EASTARTSTOP", "ATTR_STARTSTOPSTATE"
            });
            DSIListener lsn = makeListener(lc, "eco");
            ecoCls = sc; ecoSvc = svc; ecoLsn = lsn; ecoAttrs = attrs;
            subscribeAttrs(svc, sc, attrs, lsn);
            VoiceLog.log("EXT bound DSICarEco");
            // 若持久化标志 /mnt/persist_new/vw_homekit/auto_ss_off 存在，且当前未判定缺失启停，启动就绪后静默关闭一次
            tryAutoDisableStartStopOnBoot();
        } catch (Throwable t) {
            ecoCls = null; ecoSvc = null; ecoLsn = null; ecoAttrs = null;
            if (attempt == 1) VoiceLog.log("EXT DSICarEco skip: " + t);
        }
    }

    private void bindKombi(Object proxy, int attempt) {
        try {
            Class sc = Class.forName("org.dsi.ifc.carkombi.DSICarKombi");
            Class lc = Class.forName("org.dsi.ifc.carkombi.DSICarKombiListener");
            Object svc = invokeGetService(proxy, sc);
            if (svc == null) return;
            hudColDefault = getStaticInt(sc, "HUDCOLOUR_DEFAULT", 0);
            hudColAlt = getStaticInt(sc, "HUDCOLOUR_ALTERNATIVE", 1);
            hudDesignAuto = getStaticInt(sc, "HUDCOLOURDESIGN_AUTO", 0);
            int[] attrs = collectAttrs(sc, new String[] {
                "ATTR_HUDVIEWOPTIONS",
                "ATTR_HUDSYSTEMONOFF", "ATTR_HUDBRIGHTNESS",
                "ATTR_HUDHEIGHTADJUSTMENT", "ATTR_HUDCOLOUR",
                "ATTR_SIAOILINSPECTION", "ATTR_SIASERVICEDATA"
            });
            DSIListener lsn = makeListener(lc, "kombi");
            kombiCls = sc; kombiSvc = svc; kombiLsn = lsn; kombiAttrs = attrs;
            subscribeAttrs(svc, sc, attrs, lsn);
            VoiceLog.log("EXT bound DSICarKombi (W-HUD)");
        } catch (Throwable t) {
            kombiCls = null; kombiSvc = null; kombiLsn = null; kombiAttrs = null;
            if (attempt == 1) VoiceLog.log("EXT DSICarKombi skip: " + t);
        }
    }

    private void bindSound(Object proxy, int attempt) {
        try {
            Class sc = Class.forName("org.dsi.ifc.audio.DSISound");
            Class lc = Class.forName("org.dsi.ifc.audio.DSISoundListener");
            Object svc = invokeGetService(proxy, sc);
            if (svc == null) return;
            int[] attrs = collectAttrs(sc, new String[] {
                "ATTR_PRESETEQLIST", "ATTR_PRESETPOSITIONLIST",
                "ATTR_PRESETEQ", "ATTR_PRESETPOSITION"
            });
            DSIListener lsn = makeListener(lc, "sound");
            soundCls = sc; soundSvc = svc; soundLsn = lsn; soundAttrs = attrs;
            subscribeAttrs(svc, sc, attrs, lsn);
            VoiceLog.log("EXT bound DSISound");
        } catch (Throwable t) {
            soundCls = null; soundSvc = null; soundLsn = null; soundAttrs = null;
            if (attempt == 1) VoiceLog.log("EXT DSISound skip: " + t);
        }
    }

    private void bindParking(Object proxy, int attempt) {
        /* 仅订阅低频只读后备箱未关信号（实车探针证实 VPSVideoInfo.trunkOpen + PDCInfo.trunkOpen 有效） */
        try {
            Class sc = Class.forName("org.dsi.ifc.carparkingsystem.DSICarParkingSystem");
            Class lc = Class.forName("org.dsi.ifc.carparkingsystem.DSICarParkingSystemListener");
            Object svc = invokeGetService(proxy, sc);
            if (svc == null) return;
            int[] attrs = collectAttrs(sc, new String[] {
                "ATTR_VPSVIDEOINFO",
                "ATTR_PDCINFO"
            });
            DSIListener lsn = makeListener(lc, "parking");
            parkingCls = sc; parkingSvc = svc; parkingLsn = lsn; parkingAttrs = attrs;
            subscribeAttrs(svc, sc, attrs, lsn);
            VoiceLog.log("EXT bound DSICarParkingSystem read-only (" + attrs.length + " attrs)");
        } catch (Throwable t) {
            parkingCls = null; parkingSvc = null; parkingLsn = null; parkingAttrs = null;
            if (attempt == 1) VoiceLog.log("EXT DSICarParkingSystem skip: " + t);
        }
    }

    /* ======================== DSI 回调分发 ======================== */

    private final class ExtListenerHandler implements InvocationHandler {
        private final String tag;
        ExtListenerHandler(String tag) { this.tag = tag; }

        public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
            String name = m.getName();
            if ("equals".equals(name)) return (args != null && args.length == 1 && proxy == args[0]) ? Boolean.TRUE : Boolean.FALSE;
            if ("hashCode".equals(name)) return new Integer(System.identityHashCode(proxy));
            if ("toString".equals(name)) return "vwvc.ExtListener[" + tag + "]";
            if (args == null || args.length == 0) return null;
            if ("asyncException".equals(name)) {
                VoiceLog.log("EXT asyncException [" + tag + "] code=" + asInt(args[0])
                    + " msg=" + (args.length >= 2 ? String.valueOf(args[1]) : "")
                    + " rt=" + (args.length >= 3 ? asInt(args[2]) : -1));
                return null;
            }
            try {
                handleExtCallback(name, args);
            } catch (Throwable t) {
                VoiceLog.log("EXT CB " + tag + "." + name + " err: " + t);
            }
            DsiAllVoProbe.onSharedCallback(svcKeyForTag(tag), name, args);
            return null;
        }
    }

    private static boolean isValidFlag(Object[] args) {
        if (args == null || args.length < 2) return false;
        Object last = args[args.length - 1];
        return (last instanceof Integer) && ((Integer) last).intValue() == 1;
    }

    private void handleExtCallback(String name, Object[] args) {
        int rgbReqStart = -1;
        int rgbReqCount = 0;
        int rgbReqTx = -1;
        boolean validFlag = isValidFlag(args);
        synchronized (stateLock) {
            if ("updateRDKTireDisplay".equals(name) || "updateOilLevelData".equals(name)
                || "updateSIAOilInspection".equals(name) || "updateSIAServiceData".equals(name)) {
                health.update(name, args, MonoTick.ms());
            } else if ("updateVPSVideoInfo".equals(name) || "updatePDCInfo".equals(name)) {
                trunkGeneration++;
                Object open = readObjField(args[0], "trunkOpen");
                boolean valid = args.length >= 2 && asInt(args[1]) == 1 && open instanceof Boolean;
                if ("updateVPSVideoInfo".equals(name)) {
                    vpsTrunkValid = valid;
                    if (valid) { vpsTrunkOpen = asBool(open); vpsTrunkTimestamp = MonoTick.ms(); }
                } else {
                    pdcTrunkValid = valid;
                    if (valid) { pdcTrunkOpen = asBool(open); pdcTrunkTimestamp = MonoTick.ms(); }
                }
            } else if (name.startsWith("update") && !validFlag) {
                // 其余全部 DSI update* 回调强制校验末位 validFlag == 1，避免冷启全零无效帧覆写硬件能力位或状态
                return;
            } else if ("updateIntLightViewOptions".equals(name) && args[0] != null) {
                parseIntLightViewOptions(args[0]);
                if (hasLightRgbList && !factoryRgbInFlight && factoryRgbTotal > 0 && factoryRgbCount < factoryRgbTotal) {
                    rgbReqStart = 0;
                    rgbReqCount = factoryRgbTotal > 10 ? 10 : factoryRgbTotal;
                    rgbReqTx = allocFactoryRgbRequestLocked(rgbReqStart, true);
                }
            } else if ("updateSeatViewOptions".equals(name) && args[0] != null) {
                parseSeatViewOptions(args[0]);
            } else if ("updateCharismaViewOptions".equals(name) && args[0] != null) {
                parseCharismaViewOptions(args[0]);
            } else if ("updateSuspensionControlViewOptions".equals(name) && args[0] != null) {
                parseSuspensionViewOptions(args[0]);
            } else if ("updateEAViewOptions".equals(name) && args[0] != null) {
                parseEAViewOptions(args[0]);
            } else if ("updateStartStopViewOptions".equals(name) && args[0] != null) {
                parseStartStopViewOptions(args[0]);
            } else if ("updateHUDViewOptions".equals(name) && args[0] != null) {
                parseHUDViewOptions(args[0]);
            } else if ("updatePresetEQList".equals(name)) {
                soundListSeen = true;
                soundEqMask = asInt(args[0]);
                hasDynaudio = (soundEqMask != 0) || (soundPosMask != 0);
                VoiceLog.log("EXT CAPS Sound EQList: eqMask=" + soundEqMask + " posMask=" + soundPosMask + " hasDynaudio=" + hasDynaudio);
            } else if ("updatePresetPositionList".equals(name)) {
                soundListSeen = true;
                soundPosMask = asInt(args[0]);
                hasDynaudio = (soundEqMask != 0) || (soundPosMask != 0);
                VoiceLog.log("EXT CAPS Sound PosList: eqMask=" + soundEqMask + " posMask=" + soundPosMask + " hasDynaudio=" + hasDynaudio);
            } else if ("updateIntLightRGBColorListTotalNumberOfElements".equals(name)) {
                int tot = clamp(asInt(args[0]), 0, 64);
                factoryRgbTotal = tot;
                if (tot > 0) hasLightRgbList = true;
                if (factoryRgbList != null && factoryRgbFilled != null) {
                    for (int ci = tot; ci < 64; ci++) {
                        factoryRgbList[ci][0] = 0;
                        factoryRgbList[ci][1] = 0;
                        factoryRgbList[ci][2] = 0;
                        factoryRgbFilled[ci] = false;
                    }
                    factoryRgbCount = countFilledFactoryRgbLocked(tot);
                }
                if (tot == 0) {
                    factoryRgbInFlight = false;
                    factoryRgbExpectedTxId = -1;
                } else if (!factoryRgbInFlight && factoryRgbCount < tot) {
                    rgbReqStart = 0;
                    rgbReqCount = tot > 10 ? 10 : tot;
                    rgbReqTx = allocFactoryRgbRequestLocked(rgbReqStart, true);
                }
            } else if ("responseIntLightRGBColorListRA0".equals(name) && args.length >= 2 && args[1] != null) {
                int len = java.lang.reflect.Array.getLength(args[1]);
                int respTx = (args[0] != null) ? readIntField(args[0], "transactionID", -1) : -1;
                int startElem = (args[0] != null) ? readIntField(args[0], "startElement", -1) : -1;
                boolean isOurs = factoryRgbInFlight && (respTx == factoryRgbExpectedTxId);
                int effectiveStart = (startElem >= 0) ? startElem : (isOurs ? factoryRgbExpectedStart : -1);
                if (effectiveStart >= 0 && len > 0) {
                    if (factoryRgbList == null) factoryRgbList = new int[64][3];
                    if (factoryRgbFilled == null) factoryRgbFilled = new boolean[64];
                    for (int i = 0; i < len; i++) {
                        Object elem = java.lang.reflect.Array.get(args[1], i);
                        if (elem == null) continue;
                        Object vals = readObjField(elem, "values");
                        if (vals == null) continue;
                        int idx = effectiveStart + i;
                        if (idx < 0 || idx >= 64) continue;
                        if (factoryRgbTotal > 0 && idx >= factoryRgbTotal) continue;
                        factoryRgbList[idx][0] = clamp(readIntField(vals, "baseColorRed", 0), 0, 255);
                        factoryRgbList[idx][1] = clamp(readIntField(vals, "baseColorGreen", 0), 0, 255);
                        factoryRgbList[idx][2] = clamp(readIntField(vals, "baseColorBlue", 0), 0, 255);
                        factoryRgbFilled[idx] = true;
                    }
                    factoryRgbCount = countFilledFactoryRgbLocked(factoryRgbTotal > 0 ? factoryRgbTotal : 64);
                }
                if (isOurs) {
                    int nextStart = effectiveStart + len;
                    boolean advanced = (len > 0 && effectiveStart == factoryRgbExpectedStart && nextStart > factoryRgbExpectedStart);
                    if (advanced && nextStart < factoryRgbTotal && nextStart < 64
                        && factoryRgbCount < factoryRgbTotal && factoryRgbPagesSent < FACTORY_RGB_MAX_PAGES) {
                        rgbReqStart = nextStart;
                        int rem = factoryRgbTotal - nextStart;
                        rgbReqCount = rem > 10 ? 10 : rem;
                        rgbReqTx = allocFactoryRgbRequestLocked(rgbReqStart, false);
                    } else {
                        factoryRgbInFlight = false;
                        factoryRgbExpectedTxId = -1;
                        if (factoryRgbCount > 0) {
                            VoiceLog.log("EXT IntLight factory RGB list loaded: count=" + factoryRgbCount + "/" + factoryRgbTotal);
                        }
                    }
                } else if (factoryRgbTotal > 0 && factoryRgbCount >= factoryRgbTotal) {
                    factoryRgbInFlight = false;
                    factoryRgbExpectedTxId = -1;
                }
            } else if ("updateIntLightAmbientLightColor".equals(name) && args[0] != null) {
                int r = clamp(readIntField(args[0], "baseColorRed", ambientR), 0, 255);
                int g = clamp(readIntField(args[0], "baseColorGreen", ambientG), 0, 255);
                int b = clamp(readIntField(args[0], "baseColorBlue", ambientB), 0, 255);
                updateAmbientRgbCache(r, g, b);
            } else if ("updateIntLightIlluminationProfile1".equals(name)) {
                int br = clamp(asInt(args[0]), 0, 100);
                if (!lightVoSeen) hasLightProfile1 = true;
                ambientBrightness = br;
                if (hasLightProfile1 || hasLightProfile8) {
                    ambientOn = (ambientProfile != 8) && (br > 0);
                }
            } else if ("updateIntLightIlluminationProfile8".equals(name)) {
                if (!lightVoSeen) hasLightProfile8 = true;
            } else if ("updateIntLightBrightness".equals(name) && args[0] != null) {
                int br = clamp(readIntField(args[0], "brightness", ambientBrightness), 0, 100);
                boolean st = readBoolField(args[0], "state", br > 0);
                if (!hasLightProfile1 && !hasLightProfile8) {
                    ambientBrightness = br;
                    ambientOn = st && (br > 0);
                }
            } else if ("updateIntLightActiveProfile".equals(name)) {
                ambientProfile = asInt(args[0]);
                if (hasLightProfile1 || hasLightProfile8) {
                    ambientOn = (ambientProfile != 8) && (ambientBrightness > 0);
                }
            } else if ("updateIntLightState".equals(name)) {
                if (!hasLightProfile1 && !hasLightProfile8) {
                    ambientOn = asInt(args[0]) != 0;
                }
            } else if ("updateSeatMassageData1RL".equals(name) || "updateSeatPremiumMassageData1RL".equals(name)) {
                int prog = readIntField(args[0], "program", 0);
                int inten = readIntField(args[0], "intensity", 0);
                drvMassageOn = (prog > 0 && inten > 0);
                if (prog > 0) drvMassageProgram = prog;
                if (inten > 0) drvMassageIntensity = inten;
            } else if ("updateSeatMassageData1RR".equals(name) || "updateSeatPremiumMassageData1RR".equals(name)) {
                int prog = readIntField(args[0], "program", 0);
                int inten = readIntField(args[0], "intensity", 0);
                psgMassageOn = (prog > 0 && inten > 0);
                if (prog > 0) psgMassageProgram = prog;
                if (inten > 0) psgMassageIntensity = inten;
            } else if ("updateSeatMassageSwitcher1RL".equals(name)) {
                drvMassageOn = asBool(args[0]);
            } else if ("updateSeatMassageSwitcher1RR".equals(name)) {
                psgMassageOn = asBool(args[0]);
            } else if ("updateCharismaActiveProfile".equals(name)) {
                driveProfileId = asInt(args[0]);
                driveMode = profileIdToMode(driveProfileId);
            } else if ("updateSuspensionControlLiftMode".equals(name)) {
                suspensionLiftOn = asBool(args[0]);
            } else if ("updateSuspensionControlLoadingMode".equals(name)) {
                suspensionLoadingOn = asBool(args[0]);
            } else if ("updateSuspensionControlCurrentLevel".equals(name)) {
                suspensionLevel = asInt(args[0]);
            } else if ("updateEAStartStop".equals(name)) {
                startStopEnabled = asBool(args[0]);
            } else if ("updateHUDSystemOnOff".equals(name)) {
                hudOn = asBool(args[0]);
            } else if ("updateHUDBrightness".equals(name)) {
                hudBrightness = clamp(asInt(args[0]), 0, 100);
            } else if ("updateHUDHeightAdjustment".equals(name)) {
                hudHeight = clamp(asInt(args[0]), 0, 100);
            } else if ("updateHUDColour".equals(name)) {
                /* DSICarKombiListener.updateHUDColour(int colourDesign, int colour, int validFlag) */
                int col = (args.length >= 3) ? asInt(args[1]) : asInt(args[0]);
                hudSnowMode = (col == hudColAlt);
            } else if ("updatePresetEQ".equals(name) && args.length >= 3) {
                int cid = asInt(args[0]);
                if (cid >= 0) soundConnId = cid;
                soundEq = asInt(args[1]);
            } else if ("updatePresetPosition".equals(name) && args.length >= 3) {
                int cid = asInt(args[0]);
                if (cid >= 0) soundConnId = cid;
                soundPosition = asInt(args[1]);
            }
        }
        if (rgbReqStart >= 0 && rgbReqCount > 0 && rgbReqTx > 0) {
            requestFactoryRgbListChunk(rgbReqStart, rgbReqCount, rgbReqTx);
        }
    }

    private int countFilledFactoryRgbLocked(int limit) {
        if (factoryRgbFilled == null) return 0;
        int n = 0;
        int cap = limit > 64 ? 64 : limit;
        for (int i = 0; i < cap; i++) {
            if (factoryRgbFilled[i]) n++;
        }
        return n;
    }

    private int allocFactoryRgbRequestLocked(int startElement, boolean resetPages) {
        if (resetPages) factoryRgbPagesSent = 0;
        int tx = factoryRgbTxId++;
        if (factoryRgbTxId > 15) factoryRgbTxId = 1;
        factoryRgbInFlight = true;
        factoryRgbExpectedTxId = tx;
        factoryRgbExpectedStart = startElement;
        factoryRgbPagesSent++;
        return tx;
    }

    private void requestFactoryRgbListChunk(int startElement, int numElements, int tx) {
        if (lightSvc == null || lightCls == null || numElements <= 0) {
            synchronized (stateLock) { factoryRgbInFlight = false; factoryRgbExpectedTxId = -1; }
            return;
        }
        try {
            Class infoCls = Class.forName("org.dsi.ifc.global.CarArrayListUpdateInfo");
            Object info = newStruct(infoCls);
            setIntField(info, "asgID", 1);
            setIntField(info, "transactionID", tx);
            setIntField(info, "recordContent", 0);  // RA0 = IntLightRGBColorListRA0
            setIntField(info, "arrayContent", 1);   // ALL
            setIntField(info, "startElement", startElement);
            setIntField(info, "numOfElements", numElements > 10 ? 10 : numElements);
            callOn(lightSvc, lightCls, "requestIntLightRGBColorList", new Class[] { infoCls }, new Object[] { info });
        } catch (Throwable t) {
            synchronized (stateLock) { factoryRgbInFlight = false; factoryRgbExpectedTxId = -1; }
            VoiceLog.log("EXT requestFactoryRgbListChunk err: " + t);
        }
    }

    /* ======================== 原厂 ViewOptions 硬件选装解析 ======================== */

    /**
     * VW CarConstants.VIEWOPTIONSTATE_*:
     *   0 = NOT_EXISTING（本车未选装/未编码）
     *   1 = NOT_ACCESSIBLE（本车已装备，因 KL15 未点火/行驶车速/系统关而暂时灰显不可操作）
     *   2 = NORMAL_OPERATION（本车已装备且当前正常可用）
     * 仅 state==0 或字段为空时判定为“未装备”，避免高配车未发动/行车中误杀功能。
     */
    static boolean isVoEquipped(Object vo) {
        if (vo == null) return false;
        int st = readIntField(vo, "state", -1);
        return st == 1 || st == 2;
    }

    private void parseIntLightViewOptions(Object vo) {
        lightVoSeen = true;
        hasLightContour = isVoEquipped(readObjField(vo, "intLightContourLightColor"));
        hasLightProfile1 = isVoEquipped(readObjField(vo, "intLightIlluminationProfile1"));
        hasLightProfile8 = isVoEquipped(readObjField(vo, "intLightIlluminationProfile8"));
        hasLightRgbList = isVoEquipped(readObjField(vo, "intLightRGBColorList"));
        hasAmbient = isVoEquipped(readObjField(vo, "intLightAmbientLightColor"))
            || isVoEquipped(readObjField(vo, "intLightActiveProfile"))
            || isVoEquipped(readObjField(vo, "intLightState"))
            || isVoEquipped(readObjField(vo, "intLightBrightness"))
            || isVoEquipped(readObjField(vo, "intLightColour"))
            || hasLightContour;
        VoiceLog.log("EXT CAPS IntLight: hasAmbient=" + hasAmbient
            + " mlbEvo=" + (hasLightProfile1 || hasLightProfile8)
            + " contour=" + hasLightContour + " rgbList=" + hasLightRgbList);
    }

    private void parseSeatViewOptions(Object vo) {
        seatVoSeen = true;
        Object z1L = readObjField(vo, "seatSettings1RL");
        Object z1R = readObjField(vo, "seatSettings1RR");
        if (z1L != null) {
            hasDrvMassage = isVoEquipped(readObjField(z1L, "seatMassage"))
                || isVoEquipped(readObjField(z1L, "seatPremiumMassage"))
                || isVoEquipped(readObjField(z1L, "seatMassageSwitcher"));
        } else {
            Object cfg1L = readObjField(vo, "massageConfig1RL");
            hasDrvMassage = (cfg1L != null && readIntField(cfg1L, "intensityRange", 0) > 0);
        }
        if (z1R != null) {
            hasPsgMassage = isVoEquipped(readObjField(z1R, "seatMassage"))
                || isVoEquipped(readObjField(z1R, "seatPremiumMassage"))
                || isVoEquipped(readObjField(z1R, "seatMassageSwitcher"));
        } else {
            Object cfg1R = readObjField(vo, "massageConfig1RR");
            hasPsgMassage = (cfg1R != null && readIntField(cfg1R, "intensityRange", 0) > 0);
        }
        VoiceLog.log("EXT CAPS Seat: drvMassage=" + hasDrvMassage + " psgMassage=" + hasPsgMassage);
    }

    private void parseCharismaViewOptions(Object vo) {
        charismaVoSeen = true;
        Object act = readObjField(vo, "activeProfile");
        Object dyn = readObjField(vo, "profileDynamic");
        Object race = readObjField(vo, "profileRaceSport");
        Object offr = readObjField(vo, "profileOffroadAllroad");
        Object comf = readObjField(vo, "profileComfort");
        Object norm = readObjField(vo, "profileAutoNormal");
        Object eff = readObjField(vo, "profileEfficiency");
        Object indiv = readObjField(vo, "profileIndividual");
        Object snow = readObjField(vo, "profileOffroadLevel2");
        hasDriveMode = isVoEquipped(act) || isVoEquipped(dyn) || isVoEquipped(comf)
            || isVoEquipped(norm) || isVoEquipped(offr) || isVoEquipped(eff);
        if (!hasDriveMode) {
            hasEcoMode = false;
            hasComfortMode = false;
            hasNormalMode = false;
            hasSportMode = false;
            hasOffroadMode = false;
            hasSnowMode = false;
            hasIndividualMode = false;
        } else {
            hasEcoMode = (eff == null) || isVoEquipped(eff);
            hasComfortMode = (comf == null) || isVoEquipped(comf);
            hasNormalMode = (norm == null) || isVoEquipped(norm);
            hasSportMode = (dyn == null && race == null) || isVoEquipped(dyn) || isVoEquipped(race);
            hasOffroadMode = (offr == null) || isVoEquipped(offr);
            hasSnowMode = (snow != null) && isVoEquipped(snow);
            hasIndividualMode = (indiv != null) && isVoEquipped(indiv);
        }
        VoiceLog.log("EXT CAPS Charisma: driveMode=" + hasDriveMode + " sport=" + hasSportMode + " offroad=" + hasOffroadMode);
    }

    private void parseSuspensionViewOptions(Object vo) {
        suspVoSeen = true;
        hasAirSuspension = isVoEquipped(readObjField(vo, "liftMode"))
            || isVoEquipped(readObjField(vo, "activeProfile"))
            || isVoEquipped(readObjField(vo, "airsuspActiveMode"));
        VoiceLog.log("EXT CAPS Suspension: airSusp=" + hasAirSuspension);
    }

    private void parseEAViewOptions(Object vo) {
        eaVoSeen = true;
        eaStartStopAvail = isVoEquipped(readObjField(vo, "startStop"));
        recomputeStartStopCap();
        VoiceLog.log("EXT CAPS EA: startStop=" + eaStartStopAvail + " hasStartStop=" + hasStartStop);
    }

    private void parseStartStopViewOptions(Object vo) {
        ssVoSeen = true;
        ssStateAvail = isVoEquipped(readObjField(vo, "state"));
        recomputeStartStopCap();
        VoiceLog.log("EXT CAPS StartStop: state=" + ssStateAvail + " hasStartStop=" + hasStartStop);
    }

    private void recomputeStartStopCap() {
        hasStartStop = (eaVoSeen && eaStartStopAvail) || (ssVoSeen && ssStateAvail);
    }

    private void parseHUDViewOptions(Object vo) {
        hudVoSeen = true;
        hasHud = isVoEquipped(readObjField(vo, "systemOnOff"))
            || isVoEquipped(readObjField(vo, "brightness"))
            || isVoEquipped(readObjField(vo, "heightAdjustment"));
        Object col = readObjField(vo, "colour");
        hasHudSnow = hasHud && (col == null ? false : isVoEquipped(col));
        VoiceLog.log("EXT CAPS HUD: hasHud=" + hasHud + " hasHudSnow=" + hasHudSnow);
    }

    /* ======================== 1. 30 色氛围灯控制 ======================== */

    String setAmbientOn(boolean on) {
        if (lightSvc == null) return "氛围灯服务尚未就绪";
        if (!isAmbientSupported()) return "本车未配备30色氛围灯";
        int br;
        synchronized (stateLock) {
            br = on ? (ambientBrightness > 0 ? ambientBrightness : 70) : 0;
        }
        return setAmbientBrightnessInternal(br, on, on ? "氛围灯已打开" : "氛围灯已关闭");
    }

    String setAmbientBrightness(int pct) {
        if (lightSvc == null) return "氛围灯服务尚未就绪";
        if (!isAmbientSupported()) return "本车未配备30色氛围灯";
        int b = clamp(pct, 0, 100);
        String msg = (b == 0) ? "氛围灯已关闭" : ("氛围灯亮度已调到" + b + "%");
        return setAmbientBrightnessInternal(b, b > 0, msg);
    }

    String adjustAmbientBrightnessRelative(int delta) {
        int cur;
        synchronized (stateLock) {
            cur = ambientBrightness > 0 ? ambientBrightness : 70;
        }
        return setAmbientBrightness(clamp(cur + delta, 10, 100));
    }

    private String setAmbientBrightnessInternal(int br, boolean on, String okReply) {
        boolean isMlbEvo;
        boolean hasP1;
        boolean hasP8;
        boolean voSeen;
        synchronized (stateLock) {
            isMlbEvo = hasLightProfile1 || hasLightProfile8;
            hasP1 = hasLightProfile1;
            hasP8 = hasLightProfile8;
            voSeen = lightVoSeen;
        }
        if (!isMlbEvo && !voSeen) {
            /* 冷启尚未收到 IntLightViewOptions / IlluminationProfile 回调前严禁盲调旧式 setIntLightBrightness(0,false)，
             * 否则在途锐 CR7 (MLB Evo) 上会把仪表和车内实体按键背光一并熄灭。 */
            return "氛围灯配置尚未就绪，请稍后再试";
        }
        if (isMlbEvo && on && br > 0 && !hasP1) {
            return "当前车型不支持氛围灯亮度调节";
        }
        synchronized (writeLock) {
            try {
                if (isMlbEvo) {
                    /* 途锐 CR7 (MLB Evo)：Profile 1 = 手动开启，Profile 8 = 关闭，IlluminationProfile(1, br) 控制灯带总亮度；
                     * 切勿在关闭氛围灯时误调 setIntLightBrightness(0, false) 把车内仪表按键背光也一起灭掉。 */
                    if (!on || br <= 0) {
                        if (hasP8) {
                            callOn(lightSvc, lightCls, "setIntLightActiveProfile",
                                new Class[] { Integer.TYPE }, new Object[] { new Integer(8) });
                        } else if (hasP1) {
                            callOn(lightSvc, lightCls, "setIntLightIlluminationProfile",
                                new Class[] { Integer.TYPE, Integer.TYPE },
                                new Object[] { new Integer(1), new Integer(0) });
                        }
                    } else {
                        callOn(lightSvc, lightCls, "setIntLightActiveProfile",
                            new Class[] { Integer.TYPE }, new Object[] { new Integer(1) });
                        callOn(lightSvc, lightCls, "setIntLightIlluminationProfile",
                            new Class[] { Integer.TYPE, Integer.TYPE },
                            new Object[] { new Integer(1), new Integer(br) });
                    }
                } else {
                    Class brCls = Class.forName("org.dsi.ifc.carlight.IntLightBrightness");
                    Object brObj = newStruct(brCls);
                    setShortField(brObj, "brightness", (short) br);
                    setBoolField(brObj, "state", on);
                    callOn(lightSvc, lightCls, "setIntLightBrightness", new Class[] { brCls }, new Object[] { brObj });
                    try {
                        callOn(lightSvc, lightCls, "setIntLightIlluminationProfile",
                            new Class[] { Integer.TYPE, Integer.TYPE },
                            new Object[] { new Integer(1), new Integer(br) });
                    } catch (Throwable ignored) {}
                }
                synchronized (stateLock) {
                    ambientOn = on && (br > 0);
                    if (br > 0) ambientBrightness = br;
                    if (isMlbEvo) {
                        ambientProfile = (!on || br <= 0) ? 8 : 1;
                    }
                }
                return okReply;
            } catch (Throwable t) {
                VoiceLog.log("EXT setAmbientBrightness err: " + t);
                return "氛围灯亮度控制失败";
            }
        }
    }

    String setAmbientColorIndex(int idx1to30) {
        int idx = clamp(idx1to30, 1, AMBIENT_RGB.length);
        int[] rgb = AMBIENT_RGB[idx - 1];
        return setAmbientRgbInternal(rgb[0], rgb[1], rgb[2], idx, AMBIENT_NAMES[idx - 1]);
    }

    String setAmbientRgb(int r, int g, int b) {
        int rr = clamp(r, 0, 255);
        int gg = clamp(g, 0, 255);
        int bb = clamp(b, 0, 255);
        int idx = nearestAmbientColorIndex(rr, gg, bb);
        return setAmbientRgbInternal(rr, gg, bb, idx, AMBIENT_NAMES[idx - 1]);
    }

    String setAmbientHueSat(double hueDeg, double satPct) {
        int[] rgb = hsvToRgb(hueDeg, satPct, 100.0);
        int idx = nearestAmbientColorIndex(rgb[0], rgb[1], rgb[2]);
        /* 直接传原始 HSV->RGB 做单次原厂色盘最近邻吸附（成功后再更新缓存，失败零脏写） */
        return setAmbientRgbInternal(rgb[0], rgb[1], rgb[2], idx, AMBIENT_NAMES[idx - 1]);
    }

    String setAmbientColorByName(String text) {
        int idx = matchAmbientColorName(text);
        if (idx <= 0) return "未识别氛围灯颜色";
        return setAmbientColorIndex(idx);
    }

    /**
     * 永远按 RGB 最近邻吸附到本车 BAP 实读的 IntLightRGBColorList 原厂色盘，
     * 避免原厂色表下标与内置名表顺序不同导致颜色错位，同时确保命中原厂 15 寸 HMI 皮肤着色白名单。
     */
    private int[] snapToFactoryRgb(int r, int g, int b) {
        synchronized (stateLock) {
            if (factoryRgbList == null || factoryRgbFilled == null || factoryRgbCount <= 0) {
                return new int[] { r, g, b };
            }
            int cap = (factoryRgbTotal > 0 && factoryRgbTotal <= 64) ? factoryRgbTotal : 64;
            int best = -1;
            int bestDist = Integer.MAX_VALUE;
            for (int i = 0; i < cap; i++) {
                if (!factoryRgbFilled[i]) continue;
                int[] e = factoryRgbList[i];
                if ((e[0] | e[1] | e[2]) == 0) continue;
                int dr = r - e[0];
                int dg = g - e[1];
                int db = b - e[2];
                int d = dr * dr + dg * dg + db * db;
                if (d < bestDist) {
                    bestDist = d;
                    best = i;
                }
            }
            if (best >= 0) {
                return new int[] { factoryRgbList[best][0], factoryRgbList[best][1], factoryRgbList[best][2] };
            }
            return new int[] { r, g, b };
        }
    }

    /**
     * 同步通知 MH2p 原厂 15 寸中控屏皮肤着色服务（SkinInformationAsyncValueSetterService），
     * 避免出现“全液晶仪表变色但 15 寸中控屏主题色仍滞留旧色”的问题。
     * 必须通过 public 接口类型调用（实现类 AsyncServiceFactoryImpl$AsyncServiceImpl 非 public），
     * 且在 finally 中释放 OSGi ServiceReference 防止服务计数泄漏。
     */
    private void syncHmiAmbientColor(int r, int g, int b) {
        BundleContext ctx = Activator.getBundleContext();
        if (ctx == null) {
            try {
                Class smCls = Class.forName("de.vw.mib.asl.framework.internal.framework.ServiceManager");
                Object raw = findField(smCls, "bundleContext").get(null);
                if (raw instanceof BundleContext) ctx = (BundleContext) raw;
            } catch (Throwable ignored) {}
        }
        if (ctx == null) return;
        ServiceReference ref = null;
        try {
            String ifaceName = "de.vw.mib.configuration.SkinInformationAsyncValueSetterService";
            ref = ctx.getServiceReference(ifaceName);
            if (ref == null) return;
            Object setter = ctx.getService(ref);
            if (setter == null) return;
            Class ifaceCls = Class.forName(ifaceName);
            Method mSet = ifaceCls.getMethod("setIntLightAmbientLightColor",
                new Class[] { Integer.TYPE, Integer.TYPE, Integer.TYPE });
            mSet.invoke(setter, new Object[] { new Integer(r), new Integer(g), new Integer(b) });
            VoiceLog.log("EXT synced HMI SkinInformation color (" + r + "," + g + "," + b + ")");
        } catch (Throwable t) {
            VoiceLog.log("EXT syncHmiAmbientColor err: " + t);
        } finally {
            if (ref != null) {
                try { ctx.ungetService(ref); } catch (Throwable ignored) {}
            }
        }
    }

    private String setAmbientRgbInternal(int r, int g, int b, int colorIdx, String colorName) {
        if (lightSvc == null) return "氛围灯服务尚未就绪";
        if (!isAmbientSupported()) return "本车未配备30色氛围灯";
        int[] target = snapToFactoryRgb(r, g, b);
        int ur = target[0], ug = target[1], ub = target[2];
        boolean wakeMlbEvo;
        boolean restoreBright;
        boolean callContour;
        synchronized (stateLock) {
            wakeMlbEvo = hasLightProfile1 && (ambientProfile == 8 || !ambientOn);
            restoreBright = wakeMlbEvo && (ambientBrightness <= 0);
            callContour = hasLightContour;
        }
        boolean dsiOk = false;
        synchronized (writeLock) {
            try {
                if (wakeMlbEvo) {
                    /* MLB Evo 上 ActiveProfile=1 是手动开启（绝不可把 1..30 颜色号传给 ActiveProfile） */
                    try {
                        callOn(lightSvc, lightCls, "setIntLightActiveProfile",
                            new Class[] { Integer.TYPE }, new Object[] { new Integer(1) });
                        if (restoreBright) {
                            callOn(lightSvc, lightCls, "setIntLightIlluminationProfile",
                                new Class[] { Integer.TYPE, Integer.TYPE },
                                new Object[] { new Integer(1), new Integer(70) });
                        }
                    } catch (Throwable ignored) {}
                }
                Class rgbCls = Class.forName("org.dsi.ifc.carlight.IntLightRGBValues");
                Object rgbObj = newStruct(rgbCls);
                setIntField(rgbObj, "baseColorRed", ur);
                setIntField(rgbObj, "baseColorGreen", ug);
                setIntField(rgbObj, "baseColorBlue", ub);
                callOn(lightSvc, lightCls, "setIntLightAmbientLightColor", new Class[] { rgbCls }, new Object[] { rgbObj });
                if (callContour) {
                    try {
                        callOn(lightSvc, lightCls, "setIntLightContourLightColor", new Class[] { rgbCls }, new Object[] { rgbObj });
                    } catch (Throwable ignored) {}
                }
                synchronized (stateLock) {
                    updateAmbientRgbCache(ur, ug, ub);
                    if (hasLightProfile1 || hasLightProfile8) ambientProfile = 1;
                    ambientOn = true;
                    if (ambientBrightness <= 0) ambientBrightness = 70;
                }
                dsiOk = true;
            } catch (Throwable t) {
                VoiceLog.log("EXT setAmbientRgb err: " + t);
                return "氛围灯颜色控制失败";
            }
        }
        if (dsiOk) {
            /* 在 writeLock 外异步通知原厂 15 寸 HMI 皮肤着色服务，不阻塞其他控车写入 */
            syncHmiAmbientColor(ur, ug, ub);
        }
        return "氛围灯已切换为" + colorName;
    }

    private void updateAmbientRgbCache(int r, int g, int b) {
        ambientR = r;
        ambientG = g;
        ambientB = b;
        ambientColorIndex = nearestAmbientColorIndex(r, g, b);
        int[] hs = rgbToHueSat(r, g, b);
        ambientHue = hs[0];
        ambientSat = hs[1];
    }

    static int nearestAmbientColorIndex(int r, int g, int b) {
        int bestIdx = 1;
        int bestDist = Integer.MAX_VALUE;
        for (int i = 0; i < AMBIENT_RGB.length; i++) {
            int dr = r - AMBIENT_RGB[i][0];
            int dg = g - AMBIENT_RGB[i][1];
            int db = b - AMBIENT_RGB[i][2];
            int d = dr * dr + dg * dg + db * db;
            if (d < bestDist) {
                bestDist = d;
                bestIdx = i + 1;
            }
        }
        return bestIdx;
    }

    static int matchAmbientColorName(String s) {
        if (s == null) return -1;
        for (int i = 0; i < AMBIENT_NAMES.length; i++) {
            if (s.indexOf(AMBIENT_NAMES[i]) >= 0) return i + 1;
        }
        if (s.indexOf("暖橙") >= 0 || s.indexOf("橙色") >= 0 || s.indexOf("橘色") >= 0 || s.indexOf("橘黄") >= 0) return 16;
        if (s.indexOf("琥珀") >= 0 || s.indexOf("金色") >= 0 || s.indexOf("金黄") >= 0) return 15;
        if (s.indexOf("冰蓝") >= 0 || s.indexOf("浅蓝") >= 0) return 3;
        if (s.indexOf("深蓝") >= 0 || s.indexOf("宝蓝") >= 0) return 6;
        if (s.indexOf("蓝色") >= 0 || s.indexOf("天蓝") >= 0) return 4;
        if (s.indexOf("青色") >= 0 || s.indexOf("湖蓝") >= 0 || s.indexOf("极光") >= 0) return 7;
        if (s.indexOf("绿色") >= 0 || s.indexOf("翡翠") >= 0 || s.indexOf("薄荷") >= 0) return 10;
        if (s.indexOf("黄色") >= 0 || s.indexOf("暖黄") >= 0) return 13;
        if (s.indexOf("红色") >= 0 || s.indexOf("火红") >= 0 || s.indexOf("烈焰") >= 0) return 20;
        if (s.indexOf("粉色") >= 0 || s.indexOf("粉红") >= 0 || s.indexOf("樱花") >= 0) return 23;
        if (s.indexOf("紫色") >= 0 || s.indexOf("紫罗兰") >= 0 || s.indexOf("魅紫") >= 0) return 27;
        if (s.indexOf("暖白") >= 0 || s.indexOf("米白") >= 0) return 2;
        if (s.indexOf("白色") >= 0 || s.indexOf("冷白") >= 0) return 1;
        return -1;
    }

    /* ======================== 2. 座椅按摩控制 ======================== */

    String setSeatMassage(int zone, boolean on, int program, int intensity) {
        if (seatSvc == null) return "座椅按摩服务尚未就绪";
        if (zone == 2) {
            if (!isPsgMassageSupported()) return "本车未配备副驾座椅按摩";
        } else {
            if (!isDrvMassageSupported()) return "本车未配备主驾座椅按摩";
        }
        int pos = (zone == 2) ? seatPos1RR : seatPos1RL;
        int prog = on ? clamp(program <= 0 ? 1 : program, 1, 8) : 0;
        int inten = on ? clamp(intensity <= 0 ? 2 : intensity, 1, 3) : 0;
        synchronized (writeLock) {
            try {
                Class mdCls = Class.forName("org.dsi.ifc.carseat.MassageData");
                Object md = newStruct(mdCls);
                setIntField(md, "program", prog);
                setIntField(md, "intensity", inten);
                trySetIntField(md, "speed", on ? inten : 0);
                callOn(seatSvc, seatCls, "setSeatMassageData",
                    new Class[] { Integer.TYPE, mdCls },
                    new Object[] { new Integer(pos), md });
                try {
                    callOn(seatSvc, seatCls, "setSeatMassageSwitcher",
                        new Class[] { Integer.TYPE, Boolean.TYPE },
                        new Object[] { new Integer(pos), on ? Boolean.TRUE : Boolean.FALSE });
                } catch (Throwable ignored) {}
                synchronized (stateLock) {
                    if (zone == 2) {
                        psgMassageOn = on;
                        if (on) { psgMassageProgram = prog; psgMassageIntensity = inten; }
                    } else {
                        drvMassageOn = on;
                        if (on) { drvMassageProgram = prog; drvMassageIntensity = inten; }
                    }
                }
                String who = (zone == 2) ? "副驾座椅按摩" : "主驾座椅按摩";
                return on ? (who + "已打开（" + massageProgramLabel(prog) + inten + "档）") : (who + "已关闭");
            } catch (Throwable t) {
                VoiceLog.log("EXT setSeatMassage err: " + t);
                return "座椅按摩控制失败";
            }
        }
    }

    private static String massageProgramLabel(int p) {
        if (p == 2) return "敲击";
        if (p == 3) return "舒展";
        if (p == 4) return "腰部";
        if (p == 5) return "肩部";
        return "波浪";
    }

    /* ======================== 3. 驾驶模式 & 空气悬架举升 ======================== */

    String setDriveMode(String mode) {
        if (driveSvc == null) return "驾驶模式服务尚未就绪";
        if (!isDriveModeSupported()) return "本车未配备驾驶模式选择";
        String m = (mode != null) ? mode.trim().toLowerCase() : "normal";
        if ("dynamic".equals(m)) m = "sport";
        int pid;
        String label;
        boolean modeAvail;
        synchronized (stateLock) {
            if ("eco".equals(m)) { pid = profEco; label = "经济模式"; modeAvail = hasEcoMode; }
            else if ("comfort".equals(m)) { pid = profComfort; label = "舒适模式"; modeAvail = hasComfortMode; }
            else if ("sport".equals(m)) { pid = profSport; label = "运动模式"; modeAvail = hasSportMode; }
            else if ("offroad".equals(m)) { pid = profOffroad; label = "越野模式"; modeAvail = hasOffroadMode; }
            else if ("snow".equals(m)) { pid = profSnow; label = "雪地模式"; modeAvail = hasSnowMode; }
            else if ("individual".equals(m)) { pid = profIndividual; label = "个性化模式"; modeAvail = hasIndividualMode; }
            else { m = "normal"; pid = profNormal; label = "标准模式"; modeAvail = hasNormalMode; }
        }
        if (!modeAvail) return "本车未配备" + label;

        synchronized (writeLock) {
            try {
                VoiceLog.log("EXT setDriveMode: mode=" + m + " pid=" + pid);
                callOn(driveSvc, driveCls, "setCharismaActiveProfile",
                    new Class[] { Integer.TYPE }, new Object[] { new Integer(pid) });
                synchronized (stateLock) {
                    driveMode = m;
                    driveProfileId = pid;
                }
                return "驾驶模式已切换为" + label;
            } catch (Throwable t) {
                VoiceLog.log("EXT setDriveMode err: " + t);
                return "驾驶模式切换失败";
            }
        }
    }

    /** 顺序循环切换至本车已配备的下一个驾驶模式（经济→舒适→标准→运动→越野→雪地→个性化） */
    String cycleDriveMode() {
        if (driveSvc == null) return "驾驶模式服务尚未就绪";
        if (!isDriveModeSupported()) return "本车未配备驾驶模式选择";
        String[] order = new String[] { "eco", "comfort", "normal", "sport", "offroad", "snow", "individual" };
        boolean[] avail;
        String cur;
        synchronized (stateLock) {
            cur = driveMode != null ? driveMode : "normal";
            avail = new boolean[] {
                hasEcoMode, hasComfortMode, hasNormalMode,
                hasSportMode, hasOffroadMode, hasSnowMode, hasIndividualMode
            };
        }
        int curIdx = -1;
        for (int i = 0; i < order.length; i++) {
            if (order[i].equals(cur)) { curIdx = i; break; }
        }
        String nextMode = null;
        for (int step = 1; step <= order.length; step++) {
            int idx = (curIdx + step + order.length) % order.length;
            if (avail[idx]) {
                nextMode = order[idx];
                break;
            }
        }
        if (nextMode == null) return "本车未配备可切换的驾驶模式";
        return setDriveMode(nextMode);
    }

    /** 触发仪表盘地图切换（写递增序号+时间戳到 /tmp/vwcn_toggle，由 Rebind.pollToggleFile() 检测内容变化并切换） */
    String toggleClusterMap() {
        String path = clusterTogglePath;
        if (path == null || path.length() == 0) return "切换仪表地图失败";
        int seq;
        synchronized (TOGGLE_LOCK) {
            seq = ++toggleSeq;
            if (seq <= 0) { toggleSeq = 1; seq = 1; }
        }
        String payload = "seq=" + seq + " ts=" + MonoTick.ms() + "\n";
        FileOutputStream fos = null;
        try {
            fos = new FileOutputStream(new File(path), false);
            fos.write(payload.getBytes("ISO-8859-1"));
            fos.flush();
            VoiceLog.log("EXT toggleClusterMap -> " + path + " (" + payload.trim() + ")");
            return "已发送仪表地图切换指令";
        } catch (Throwable t) {
            VoiceLog.log("EXT toggleClusterMap err: " + t);
            return "切换仪表地图失败";
        } finally {
            if (fos != null) { try { fos.close(); } catch (Throwable ignored) {} }
        }
    }

    // 空气悬挂代码侧精准车速护栏阈值与实时遥测有效期
    private static final double SUSP_LIFT_MAX_KMH = 30.0;
    private static final double SUSP_LOADING_MAX_KMH = 5.0;
    private static final long DASH_MAX_AGE_MS = 5000L;

    // 单装 99 且从未有仪表来源时保留原车互锁。其余情况断流不能当作停车。
    private String suspensionGuard(double limit) {
        DashSnapshot ds = readDashSnapshot();
        if (!ds.hasSpeed) {
            if (!dashSourceSeen && !new File(clusterJarPath).exists()) return null;
            return "安全拦截：未获取到实时车速，请等待仪表数据恢复";
        }
        if (ds.speedKmh > limit) {
            return "安全拦截：当前车速" + formatOneDecimal(ds.speedKmh) + "km/h，超过" + (int)limit + "km/h禁止开启空气悬挂"
                + (limit == SUSP_LIFT_MAX_KMH ? "最高（举升模式）" : "最低（装载模式）");
        }
        return null;
    }

    String setSuspensionLift(boolean on) {
        if (driveSvc == null) return "空气悬架服务尚未就绪";
        if (!isAirSuspensionSupported()) return "本车未配备空气悬架";
        synchronized (writeLock) {
            if (on) {
                String reason = suspensionGuard(SUSP_LIFT_MAX_KMH);
                if (reason != null) return reason;
            }
            try {
                VoiceLog.log("EXT setSuspensionLift: on=" + on);
                callOn(driveSvc, driveCls, "setSuspensionControlLiftMode",
                    new Class[] { Boolean.TYPE }, new Object[] { on ? Boolean.TRUE : Boolean.FALSE });
                synchronized (stateLock) { suspensionLiftOn = on; }
                return on ? "空气悬挂举升模式已打开" : "空气悬挂已恢复标准高度";
            } catch (Throwable t) {
                VoiceLog.log("EXT setSuspensionLift err: " + t);
                return "空气悬挂控制失败";
            }
        }
    }

    String setSuspensionLoading(boolean on) {
        if (driveSvc == null) return "空气悬架服务尚未就绪";
        if (!isAirSuspensionSupported()) return "本车未配备空气悬架";
        synchronized (writeLock) {
            if (on) {
                String reason = suspensionGuard(SUSP_LOADING_MAX_KMH);
                if (reason != null) return reason;
            }
            try {
                VoiceLog.log("EXT setSuspensionLoading: on=" + on);
                callOn(driveSvc, driveCls, "setSuspensionControlLoadingMode",
                    new Class[] { Boolean.TYPE }, new Object[] { on ? Boolean.TRUE : Boolean.FALSE });
                synchronized (stateLock) { suspensionLoadingOn = on; }
                return on ? "空气悬挂装卸降低模式已打开" : "空气悬挂已退出装卸模式";
            } catch (Throwable t) {
                VoiceLog.log("EXT setSuspensionLoading err: " + t);
                return "空气悬挂装卸模式控制失败";
            }
        }
    }

    /** 明确恢复空气悬挂标准高度：若处于装卸最低模式一并退出，再关闭举升模式（退出异常高度不受车速拦截）。 */
    String restoreSuspensionStandard() {
        if (driveSvc == null) return "空气悬架服务尚未就绪";
        if (!isAirSuspensionSupported()) return "本车未配备空气悬架";
        synchronized (writeLock) {
            boolean wasLoading;
            synchronized (stateLock) {
                wasLoading = suspensionLoadingOn;
            }
            try {
                if (wasLoading) {
                    VoiceLog.log("EXT restoreSuspensionStandard: clear loading mode");
                    callOn(driveSvc, driveCls, "setSuspensionControlLoadingMode",
                        new Class[] { Boolean.TYPE }, new Object[] { Boolean.FALSE });
                    synchronized (stateLock) { suspensionLoadingOn = false; }
                }
                VoiceLog.log("EXT restoreSuspensionStandard: clear lift mode");
                callOn(driveSvc, driveCls, "setSuspensionControlLiftMode",
                    new Class[] { Boolean.TYPE }, new Object[] { Boolean.FALSE });
                synchronized (stateLock) { suspensionLiftOn = false; }
                return "空气悬挂已恢复标准高度";
            } catch (Throwable t) {
                VoiceLog.log("EXT restoreSuspensionStandard err: " + t);
                return "空气悬挂控制失败";
            }
        }
    }

    /* ======================== 4. 自动启停 ======================== */

    String setStartStopDisabled(boolean disabled) {
        if (ecoSvc == null) return "自动启停服务尚未就绪";
        if (!isStartStopSupported()) return "本车未配备自动启停";
        boolean enabled = !disabled;
        synchronized (writeLock) {
            try {
                callOn(ecoSvc, ecoCls, "setEAStartStop",
                    new Class[] { Boolean.TYPE }, new Object[] { enabled ? Boolean.TRUE : Boolean.FALSE });
                synchronized (stateLock) { startStopEnabled = enabled; }
                return disabled ? "自动启停已关闭" : "自动启停已打开";
            } catch (Throwable t) {
                VoiceLog.log("EXT setStartStop err: " + t);
                return "自动启停控制失败";
            }
        }
    }

    /* ======================== 5. W-HUD 抬头显示 ======================== */

    String setHudOn(boolean on) {
        if (kombiSvc == null) return "抬头显示服务尚未就绪";
        if (!isHudSupported()) return "本车未配备抬头显示";
        synchronized (writeLock) {
            try {
                callOn(kombiSvc, kombiCls, "setHUDSystemOnOff",
                    new Class[] { Boolean.TYPE }, new Object[] { on ? Boolean.TRUE : Boolean.FALSE });
                synchronized (stateLock) { hudOn = on; }
                return on ? "抬头显示已打开" : "抬头显示已关闭";
            } catch (Throwable t) {
                VoiceLog.log("EXT setHudOn err: " + t);
                return "抬头显示控制失败";
            }
        }
    }

    private static int snapStep5(int val, int lo, int hi) {
        int c = clamp(val, lo, hi);
        int snapped = ((c + 2) / 5) * 5;
        return clamp(snapped, lo, hi);
    }

    String setHudBrightness(int pct) {
        if (kombiSvc == null) return "抬头显示服务尚未就绪";
        if (!isHudSupported()) return "本车未配备抬头显示";
        /* 原厂 ASLCarBordComputerHsmTarget.deIncreaseHUDBrightness 步进为 5（0..100） */
        int b = snapStep5(pct, 0, 100);
        synchronized (writeLock) {
            try {
                VoiceLog.log("EXT setHudBrightness: " + b);
                callOn(kombiSvc, kombiCls, "setHUDBrightness",
                    new Class[] { Byte.TYPE }, new Object[] { new Byte((byte) b) });
                synchronized (stateLock) { hudBrightness = b; }
                return "抬头显示亮度已调到" + b + "%";
            } catch (Throwable t) {
                VoiceLog.log("EXT setHudBrightness err: " + t);
                return "抬头显示亮度控制失败";
            }
        }
    }

    String adjustHudBrightnessRelative(int delta) {
        int cur;
        synchronized (stateLock) { cur = hudBrightness; }
        return setHudBrightness(cur + delta);
    }

    String setHudHeight(int h) {
        if (kombiSvc == null) return "抬头显示服务尚未就绪";
        if (!isHudSupported()) return "本车未配备抬头显示";
        /* 原厂 HUDSettingsController.setHUDHeightAdjustment 范围为 0..100、步进为 5 */
        int clamped = snapStep5(h, 0, 100);
        synchronized (writeLock) {
            try {
                VoiceLog.log("EXT setHudHeight: " + clamped);
                callOn(kombiSvc, kombiCls, "setHUDHeightAdjustment",
                    new Class[] { Byte.TYPE }, new Object[] { new Byte((byte) clamped) });
                synchronized (stateLock) { hudHeight = clamped; }
                return "抬头显示高度已调到" + clamped + "%";
            } catch (Throwable t) {
                VoiceLog.log("EXT setHudHeight err: " + t);
                return "抬头显示高度控制失败";
            }
        }
    }

    String adjustHudHeightRelative(int delta) {
        int cur;
        synchronized (stateLock) { cur = hudHeight; }
        return setHudHeight(cur + delta);
    }

    String setHudSnowMode(boolean snow) {
        if (kombiSvc == null) return "抬头显示服务尚未就绪";
        if (!isHudSupported()) return "本车未配备抬头显示";
        if (!isHudSnowSupported()) return "本车抬头显示不支持雪地配色";
        synchronized (writeLock) {
            try {
                int col = snow ? hudColAlt : hudColDefault;
                /* 原厂 ASLCarBordComputerHsmTarget.setColorScheme 实测签名：setHUDColour(colourDesign, colour)
                 * 必须先传 colourDesign=AUTO(0)，再传 colour=DEFAULT(0)/ALTERNATIVE(1)！ */
                VoiceLog.log("EXT setHudSnowMode: snow=" + snow + " -> setHUDColour(" + hudDesignAuto + "," + col + ")");
                callOn(kombiSvc, kombiCls, "setHUDColour",
                    new Class[] { Integer.TYPE, Integer.TYPE },
                    new Object[] { new Integer(hudDesignAuto), new Integer(col) });
                synchronized (stateLock) { hudSnowMode = snow; }
                return snow ? "HUD雪地蓝配色已打开" : "HUD配色已恢复默认";
            } catch (Throwable t) {
                VoiceLog.log("EXT setHudSnowMode err: " + t);
                return "HUD配色切换失败";
            }
        }
    }

    /* ======================== 6. 丹拿音响预设 ======================== */

    String setSoundEq(int preset) {
        if (soundSvc == null) return "丹拿音响服务尚未就绪";
        if (!isDynaudioSupported()) return "本车未配备丹拿音效预设";
        int p = clamp(preset, 0, 5);
        synchronized (writeLock) {
            try {
                callOn(soundSvc, soundCls, "setPresetEQ",
                    new Class[] { Integer.TYPE, Integer.TYPE, Integer.TYPE },
                    new Object[] { new Integer(soundConnId), new Integer(p), new Integer(0) });
                synchronized (stateLock) { soundEq = p; }
                return "丹拿音效已切换为" + soundEqLabel(p);
            } catch (Throwable t) {
                VoiceLog.log("EXT setSoundEq err: " + t);
                return "丹拿音效切换失败";
            }
        }
    }

    String setSoundPosition(int pos) {
        if (soundSvc == null) return "丹拿音响服务尚未就绪";
        if (!isDynaudioSupported()) return "本车未配备丹拿音效预设";
        int p = clamp(pos, 0, 3);
        synchronized (writeLock) {
            try {
                callOn(soundSvc, soundCls, "setPresetPosition",
                    new Class[] { Integer.TYPE, Integer.TYPE, Integer.TYPE },
                    new Object[] { new Integer(soundConnId), new Integer(p), new Integer(0) });
                synchronized (stateLock) { soundPosition = p; }
                return "音响声场焦点已设为" + soundPosLabel(p);
            } catch (Throwable t) {
                VoiceLog.log("EXT setSoundPosition err: " + t);
                return "音响声场切换失败";
            }
        }
    }

    private static String soundEqLabel(int p) {
        if (p == 1) return "动感模式";
        if (p == 2) return "人声模式";
        if (p == 3) return "纯净模式";
        return "原声标准模式";
    }

    private static String soundPosLabel(int p) {
        if (p == 1) return "主驾聚焦";
        if (p == 2) return "前排聚焦";
        if (p == 3) return "后排聚焦";
        return "全车均衡";
    }

    /* ======================== 7. 只读车窗/天窗/车门/后备箱忘关提醒 ======================== */

    // DSI 为事件回调，不能把早期的关闭状态沿用到整次行程。基于 MonoTick 单调时钟，免疫 1970->2026 跳时与回拨。
    static boolean openingsFresh(long stamp) {
        long elapsed = MonoTick.ms() - stamp;
        return stamp > 0L && elapsed >= 0L && elapsed <= 60000L;
    }

    // 在 stateLock 内读取。两路各自失效，任一近期未关信号优先于另一条关闭信号。
    private boolean trunkKnown() {
        return (vpsTrunkValid && openingsFresh(vpsTrunkTimestamp)) || (pdcTrunkValid && openingsFresh(pdcTrunkTimestamp));
    }

    private boolean trunkOpen() {
        return (vpsTrunkOpen && openingsFresh(vpsTrunkTimestamp)) || (pdcTrunkOpen && openingsFresh(pdcTrunkTimestamp));
    }

    static String buildForgetAlert(boolean winOpen, boolean rfOpen, boolean drOpen, boolean trkOpen) {
        StringBuffer sb = new StringBuffer(48);
        if (winOpen) sb.append("车窗");
        if (rfOpen) { if (sb.length() > 0) sb.append("、"); sb.append("天窗"); }
        if (drOpen) { if (sb.length() > 0) sb.append("、"); sb.append("车门"); }
        if (trkOpen) { if (sb.length() > 0) sb.append("、"); sb.append("后备箱"); }
        if (sb.length() == 0) return "";
        return "未关闭提醒：" + sb.toString() + "未关！";
    }

    // DSI can deliver a value once at subscription and then only on changes.
    // Never touch the long-lived notification or extend a cached timestamp.
    private static final int TIRE = 0, OIL = 1, TRUNK = 2;

    private String trunkStatus(long now) {
        if (trunkKnown() || trunkOpen()) return "fresh";
        if (trunkGeneration == 0) return "missing";
        if (!vpsTrunkValid && !pdcTrunkValid) return "invalid";
        if (now < vpsTrunkTimestamp || now < pdcTrunkTimestamp) return "clock";
        return "expired";
    }

    private String trunkUnknown() {
        String state = trunkStatus(MonoTick.ms());
        if ("invalid".equals(state)) return "后备箱状态未知，原车数据无效";
        if ("expired".equals(state)) return "后备箱状态未知，上次记录已过期，暂未收到新数据";
        if ("clock".equals(state)) return "后备箱状态未知，时间异常";
        return "后备箱状态未知，暂未收到原车数据";
    }

    // Read one response into an isolated object. A service can replay its own
    // stored state. This answer must never clear a warning or affect HomeKit.
    private static final class Readback implements InvocationHandler {
        final int kind;
        final VehicleHealth data = new VehicleHealth();
        boolean closed, received, vps, pdc, open, validClosed, invalid;

        Readback(int kind) { this.kind = kind; }

        public synchronized Object invoke(Object proxy, Method m, Object[] a) {
            String name = m.getName();
            if ("equals".equals(name)) return a != null && a.length == 1 && a[0] == proxy ? Boolean.TRUE : Boolean.FALSE;
            if ("hashCode".equals(name)) return new Integer(System.identityHashCode(proxy));
            if ("toString".equals(name)) return "vwvc.Readback";
            if (closed || a == null || a.length == 0) return null;
            if ((kind == TIRE && "updateRDKTireDisplay".equals(name))
                || (kind == OIL && "updateOilLevelData".equals(name))) {
                data.update(name, a, MonoTick.ms());
                received = true;
                notifyAll();
            } else if (kind == TRUNK && ("updateVPSVideoInfo".equals(name) || "updatePDCInfo".equals(name))) {
                Object value = readObjField(a[0], "trunkOpen");
                boolean valid = a.length == 2 && (a[1] instanceof Integer)
                    && ((Integer) a[1]).intValue() == 1 && (value instanceof Boolean);
                if (!valid) {
                    invalid = true;
                } else if (Boolean.TRUE.equals(value)) {
                    open = true;
                } else {
                    validClosed = true;
                }
                if ("updateVPSVideoInfo".equals(name)) vps = true;
                else pdc = true;
                // 与 trunkKnown() 保持一致：任一路返回即有效，不再强制双路齐达；仅在未关或双路均到齐时提前唤醒
                received = open || vps || pdc;
                if (open || (vps && pdc)) notifyAll();
            }
            return null;
        }

        synchronized String finish() throws InterruptedException {
            if (kind == TRUNK) {
                if (!open && !(vps && pdc)) wait(180L);
            } else if (!received) {
                wait(180L);
            }
            closed = true;
            if (!received) return null;
            if (kind == TRUNK) {
                if (open) return "原车反馈后备箱未关，请确认";
                // 单路 invalid 不得覆盖另一路已确认的有效关闭状态
                if (validClosed) return "原车反馈后备箱已关闭";
                return "后备箱状态未知，原车数据无效";
            }
            long now = MonoTick.ms();
            String report = kind == TIRE ? data.tires(now) : data.oil(now);
            return "原车返回的记录，非实时测量。" + report;
        }
    }

    private String queryOnce(int kind) {
        long now = MonoTick.ms();
        DsiAllVoProbe.SharedBinding b;
        VehicleHealth original;
        String state;
        int generation;
        synchronized (stateLock) {
            original = health;
            state = kind == TRUNK ? trunkStatus(now) : health.status(kind == TIRE, now);
            if (!"expired".equals(state) && !("missing".equals(state) && now - createdAt >= 3000L)) return null;
            if (queryBusy[kind] || queryFault[kind]
                || (lastQuery[kind] != 0 && now >= lastQuery[kind] && now - lastQuery[kind] < 5000L)) return null;
            generation = kind == TRUNK ? trunkGeneration : health.generation(kind == TIRE);
            b = kind == TIRE ? tires : kind == OIL ? oil :
                new DsiAllVoProbe.SharedBinding("DSICarParkingSystem", parkingSvc, parkingCls, parkingLsn, parkingAttrs);
            if (b == null || b.svc == null || b.listener == null || b.coreAttrs == null || b.coreAttrs.length == 0) return null;
            queryBusy[kind] = true;
            lastQuery[kind] = now;
        }
        Readback one = new Readback(kind);
        Method clear = null;
        Object[] request = null;
        String result = null;
        boolean fault = false;
        try {
            Method set = findNotifMethod(b.svcCls, "setNotification");
            clear = findNotifMethod(b.svcCls, "clearNotification");
            if (set == null || clear == null) return null;
            Class lc = Class.forName(b.svcCls.getName() + "Listener");
            Object l = Proxy.newProxyInstance(b.listener.getClass().getClassLoader(), new Class[] { lc }, one);
            request = new Object[] { b.coreAttrs, l };
            set.invoke(b.svc, request);
            result = one.finish();
        } catch (InterruptedException interrupted) {
            Thread.currentThread().interrupt();
        } catch (Throwable unavailable) {
            result = null;
        } finally {
            synchronized (one) { one.closed = true; }
            if (request != null) {
                try { clear.invoke(b.svc, request); }
                catch (Throwable failed) { fault = true; }
            }
            synchronized (stateLock) {
                queryBusy[kind] = false;
                queryFault[kind] = fault;
                if (original != health || generation != (kind == TRUNK ? trunkGeneration : health.generation(kind == TIRE))) result = null;
            }
            VoiceLog.log("readback " + b.key + " " + state + (fault ? " cleanup failed" : result == null ? " no answer" : " reply"));
        }
        return result;
    }

    String formatOpeningsReport(ClimateController climate) {
        return formatOpeningsReport(climate, "");
    }

    String formatOpeningsReport(ClimateController climate, String query) {
        boolean[] op = (climate != null) ? climate.getOpeningsSnapshot() : null;
        boolean airValid = (op != null && op.length >= 4 && op[0]);
        boolean winOpen = op != null && op[1];
        boolean drOpen = op != null && op[2];
        boolean rfOpen = op != null && op[3];
        String extra = query.indexOf("后备箱") >= 0 ? queryOnce(TRUNK) : null;
        String missing;
        boolean trkValid;
        boolean trkOpen;
        synchronized (stateLock) {
            trkValid = trunkKnown();
            trkOpen = trunkOpen();
            missing = extra == null ? trunkUnknown() : extra;
        }
        String alert = buildForgetAlert(winOpen, rfOpen, drOpen, trkOpen);
        if (alert.length() > 0) {
            // Answer the named closures as well as reporting any other open item.
            StringBuffer result = new StringBuffer();
            if (!trkOpen && query.indexOf("后备箱") >= 0) result.append(trkValid ? "后备箱已关闭。" : missing + "。");
            if (!winOpen && query.indexOf("车窗") >= 0) result.append(airValid ? "车窗已关闭。" : "车窗状态未知。");
            if (!rfOpen && query.indexOf("天窗") >= 0) result.append(airValid ? "天窗已关闭。" : "天窗状态未知。");
            if (!drOpen && query.indexOf("车门") >= 0) result.append(airValid ? "车门已关闭。" : "车门状态未知。");
            return result.append(alert).toString();
        }
        if (!trkValid && query.indexOf("后备箱") >= 0) {
            boolean combined = query.indexOf("车窗") >= 0 || query.indexOf("天窗") >= 0 || query.indexOf("车门") >= 0;
            return missing + (combined ? (airValid ? "。车窗、天窗和车门均已关闭" : "。车窗、天窗和车门状态未知") : "");
        }
        if (!airValid && !trkValid) {
            return "暂未收到车窗、天窗和后备箱闭锁状态";
        }
        if (airValid && trkValid) return "当前车窗、天窗、车门和后备箱均已关闭";
        if (airValid) return "当前车窗、天窗和车门均已关闭（后备箱状态暂未就绪）";
        return "当前后备箱已关闭（车窗天窗状态暂未就绪）";
    }

    /* ======================== 统一 /ext 结构化执行入口 ======================== */

    /**
     * 执行 /ext 控制指令，支持 k/v 形式。
     */
    String executeExtKey(String key, String val, ClimateController climate) {
        if (key == null) return "缺少控制参数";
        String k = key.trim().toLowerCase();
        String v = (val != null) ? val.trim() : "";

        if ("ambient_on".equals(k)) return setAmbientOn(parseBoolLike(v));
        if ("ambient_brightness".equals(k)) return setAmbientBrightness(parseIntSafe(v, 70));
        if ("ambient_brightness_delta".equals(k)) return adjustAmbientBrightnessRelative(parseIntSafe(v, 20));
        if ("ambient_color".equals(k)) {
            int n = parseIntSafe(v, -1);
            if (n >= 1 && n <= AMBIENT_RGB.length) return setAmbientColorIndex(n);
            return setAmbientColorByName(v);
        }
        if ("ambient_rgb".equals(k)) {
            int[] rgb = parseRgbString(v);
            if (rgb == null) return "RGB 颜色格式无效";
            return setAmbientRgb(rgb[0], rgb[1], rgb[2]);
        }
        if ("ambient_hue".equals(k)) {
            double h = parseDoubleSafe(v, 200.0);
            int s;
            synchronized (stateLock) { s = ambientSat > 0 ? ambientSat : 80; }
            return setAmbientHueSat(h, s);
        }
        if ("ambient_sat".equals(k)) {
            double s = parseDoubleSafe(v, 80.0);
            int h;
            synchronized (stateLock) { h = ambientHue; }
            return setAmbientHueSat(h, s);
        }
        if ("ambient_hs".equals(k)) {
            int comma = v.indexOf(',');
            if (comma <= 0) return "色相饱和度格式无效";
            double h = parseDoubleSafe(v.substring(0, comma), 200.0);
            double s = parseDoubleSafe(v.substring(comma + 1), 80.0);
            return setAmbientHueSat(h, s);
        }
        if ("drv_massage".equals(k) || "psg_massage".equals(k)) {
            int zone = "psg_massage".equals(k) ? 2 : 1;
            if ("0".equals(v) || "false".equalsIgnoreCase(v) || "off".equalsIgnoreCase(v)) {
                return setSeatMassage(zone, false, 0, 0);
            }
            int comma = v.indexOf(',');
            if (comma > 0) {
                int p = parseIntSafe(v.substring(0, comma), 1);
                int inten = parseIntSafe(v.substring(comma + 1), 2);
                return setSeatMassage(zone, p > 0 && inten > 0, p, inten);
            }
            int inten = parseIntSafe(v, 2);
            if (inten <= 0) return setSeatMassage(zone, false, 0, 0);
            return setSeatMassage(zone, true, 1, inten > 3 ? 2 : inten);
        }
        if ("drive_mode".equals(k)) {
            if ("next".equalsIgnoreCase(v) || "cycle".equalsIgnoreCase(v) || "下一个".equals(v)) {
                return cycleDriveMode();
            }
            return setDriveMode(v);
        }
        if ("drive_mode_next".equals(k)) return cycleDriveMode();
        if ("toggle_map".equals(k) || "cluster_map".equals(k)) return toggleClusterMap();
        if ("suspension_lift".equals(k)) return setSuspensionLift(parseBoolLike(v));
        if ("suspension_loading".equals(k)) return setSuspensionLoading(parseBoolLike(v));
        if ("start_stop_off".equals(k)) return setStartStopDisabled(parseBoolLike(v));
        if ("hud_on".equals(k)) return setHudOn(parseBoolLike(v));
        if ("hud_brightness".equals(k)) return setHudBrightness(parseIntSafe(v, 60));
        if ("hud_height".equals(k)) return setHudHeight(parseIntSafe(v, 50));
        if ("hud_snow".equals(k)) return setHudSnowMode(parseBoolLike(v));
        if ("sound_eq".equals(k)) return setSoundEq(parseSoundEqValue(v));
        if ("sound_pos".equals(k)) return setSoundPosition(parseSoundPosValue(v));
        if ("boot_open".equals(k)) return "本车未配备软件遥控弹开后备箱，仅支持下车快照检测未关提醒";
        if ("climate_style".equals(k) && climate != null) return climate.setClimateStyle(0, v);
        if ("pure_air".equals(k) && climate != null) {
            boolean on = parseBoolLike(v);
            return climate.setPureAirExtended(on, on, false);
        }
        return "不支持的扩展控制项: " + k;
    }

    private static int parseSoundEqValue(String v) {
        if (v.indexOf("动感") >= 0 || "dynamic".equalsIgnoreCase(v)) return 1;
        if (v.indexOf("人声") >= 0 || "vocal".equalsIgnoreCase(v) || "soft".equalsIgnoreCase(v)) return 2;
        if (v.indexOf("纯净") >= 0 || "pure".equalsIgnoreCase(v) || "hifi".equalsIgnoreCase(v)) return 3;
        return parseIntSafe(v, 0);
    }

    private static int parseSoundPosValue(String v) {
        if (v.indexOf("主驾") >= 0 || "driver".equalsIgnoreCase(v)) return 1;
        if (v.indexOf("前排") >= 0 || "front".equalsIgnoreCase(v)) return 2;
        if (v.indexOf("后排") >= 0 || "rear".equalsIgnoreCase(v)) return 3;
        return parseIntSafe(v, 0);
    }

    /* ======================== /tmp/dash.state 全车遥测汇聚 ======================== */

    static final class DashSnapshot {
        boolean valid = false;
        boolean hasSpeed = false;
        double speedKmh = 0.0;
        boolean hasGear = false;
        int gearMode = -1;
        int gearNum = 0;
        String gearLabel = "-";
        boolean parked = false;

        boolean hasRpm = false;
        int rpm = 0;
        boolean hasCabin = false;
        double cabinTempC = 22.0;
        boolean hasOutside = false;
        double outsideTempC = 20.0;
        boolean hasOil = false;
        int oilTempC = 0;
        boolean hasCoolant = false;
        int coolantTempC = 0;
        boolean hasGearbox = false;
        int gearboxTempC = 0;
        boolean hasTank = false;
        int tankPct = 0;
        boolean hasRange = false;
        int rangeKm = 0;
        boolean hasOdo = false;
        double odoKm = 0.0;
        boolean hasTpFL = false, hasTpFR = false, hasTpRL = false, hasTpRR = false;
        double tpFL = 0.0, tpFR = 0.0, tpRL = 0.0, tpRR = 0.0;
        int tpWarn = 0;
        boolean hasT100 = false;
        double t100Best = 0.0;
    }

    DashSnapshot readDashSnapshot() {
        DashSnapshot ds = new DashSnapshot();
        String path = dashStatePath;
        if (path == null) return ds;
        File f = new File(path);
        String line = null;
        if (!f.exists()) return ds;
        dashSourceSeen = true;

        // /tmp 只能原地截断覆写。只接收完整换行帧，避免把截断的车速读成低速。
        char[] frame = new char[2048];
        for (int tries = 0; tries < 3; tries++) {
            long mtime = f.lastModified();
            long age = System.currentTimeMillis() - mtime;
            if (mtime <= 0L || age < 0L || age > DASH_MAX_AGE_MS) return ds;
            FileReader reader = null;
            try {
                reader = new FileReader(f);
                int n = reader.read(frame, 0, frame.length);
                if (n > 1 && frame[n - 1] == '\n') {
                    line = new String(frame, 0, n - 1);
                    break;
                }
            } catch (Throwable ignored) {
            } finally {
                if (reader != null) { try { reader.close(); } catch (Throwable ignored) {} }
            }
            if (tries < 2) {
                try { Thread.sleep(15L); } catch (InterruptedException ie) { break; }
            }
        }
        if (line == null || line.indexOf('\n') >= 0) return ds;

        double wheelSpeed = -1.0;
        boolean speedSeen = false;
        int pos = 0;
        int len = line.length();
        while (pos < len) {
            while (pos < len && line.charAt(pos) <= ' ') pos++;
            if (pos >= len) break;
            int end = pos;
            while (end < len && line.charAt(end) > ' ') end++;
            String tok = line.substring(pos, end);
            pos = end;
            int eq = tok.indexOf('=');
            if (eq <= 0 || eq + 1 >= tok.length()) continue;
            String k = tok.substring(0, eq);
            String v = tok.substring(eq + 1);

            if ("spd".equals(k)) {
                double sp = parseDoubleSafe(v, -1.0);
                ds.hasSpeed = !speedSeen && sp >= 0.0 && sp <= 400.0;
                if (ds.hasSpeed) ds.speedKmh = sp;
                speedSeen = true;
            } else if ("rspd".equals(k)) {
                double sp = parseDoubleSafe(v, -1.0);
                if (sp > wheelSpeed && sp <= 400.0) wheelSpeed = sp;
            } else if ("gm".equals(k)) {
                if ("P".equalsIgnoreCase(v)) {
                    ds.gearMode = 1;
                    ds.hasGear = true;
                } else {
                    ds.gearMode = parseIntSafe(v, -1);
                    ds.hasGear = (ds.gearMode >= 1 && ds.gearMode <= 13);
                }
            } else if ("gc".equals(k)) {
                ds.gearNum = parseIntSafe(v, 0);
            } else if ("rpm".equals(k)) {
                ds.rpm = parseIntSafe(v, -999);
                ds.hasRpm = ds.rpm >= 0 && ds.rpm <= 20000;
            } else if ("cab".equals(k)) {
                ds.cabinTempC = parseDoubleSafe(v, -999);
                ds.hasCabin = ds.cabinTempC >= -40 && ds.cabinTempC <= 90;
            } else if ("out".equals(k)) {
                ds.outsideTempC = parseDoubleSafe(v, -999);
                ds.hasOutside = ds.outsideTempC >= -40 && ds.outsideTempC <= 90;
            } else if ("oil".equals(k)) {
                ds.oilTempC = parseIntSafe(v, -999);
                ds.hasOil = ds.oilTempC >= -40 && ds.oilTempC <= 200;
            } else if ("cool".equals(k)) {
                ds.coolantTempC = parseIntSafe(v, -999);
                ds.hasCoolant = ds.coolantTempC >= -40 && ds.coolantTempC <= 200;
            } else if ("gbt".equals(k)) {
                ds.gearboxTempC = parseIntSafe(v, -999);
                ds.hasGearbox = ds.gearboxTempC >= -40 && ds.gearboxTempC <= 200;
            } else if ("tank".equals(k)) {
                ds.tankPct = parseIntSafe(v, -999);
                ds.hasTank = ds.tankPct >= 0 && ds.tankPct <= 100;
            } else if ("rng".equals(k)) {
                ds.rangeKm = parseIntSafe(v, -999);
                ds.hasRange = ds.rangeKm >= 0 && ds.rangeKm <= 10000;
            } else if ("odo".equals(k)) {
                ds.odoKm = parseDoubleSafe(v, -999);
                ds.hasOdo = ds.odoKm >= 0 && ds.odoKm <= 10000000;
            } else if ("tpfl".equals(k)) {
                ds.tpFL = parseDoubleSafe(v, -999);
                ds.hasTpFL = ds.tpFL >= 0.1 && ds.tpFL <= 10;
            } else if ("tpfr".equals(k)) {
                ds.tpFR = parseDoubleSafe(v, -999);
                ds.hasTpFR = ds.tpFR >= 0.1 && ds.tpFR <= 10;
            } else if ("tprl".equals(k)) {
                ds.tpRL = parseDoubleSafe(v, -999);
                ds.hasTpRL = ds.tpRL >= 0.1 && ds.tpRL <= 10;
            } else if ("tprr".equals(k)) {
                ds.tpRR = parseDoubleSafe(v, -999);
                ds.hasTpRR = ds.tpRR >= 0.1 && ds.tpRR <= 10;
            } else if ("tpst".equals(k)) {
                ds.tpWarn = parseIntSafe(v, 0);
            } else if ("t1b".equals(k)) {
                ds.t100Best = parseDoubleSafe(v, 0.0); ds.hasT100 = true;
            }
        }

        ds.gearLabel = formatGearLabel(ds.gearMode, ds.gearNum);
        // A wheel-speed reading can veto a stop, but cannot replace missing display speed.
        if (ds.hasSpeed && wheelSpeed > ds.speedKmh) ds.speedKmh = wheelSpeed;
        ds.parked = ds.hasSpeed && ds.hasGear && (Math.abs(ds.speedKmh) < 0.05) && (ds.gearMode == 1);
        ds.valid = ds.hasSpeed || ds.hasGear || ds.hasRpm || ds.hasCabin || ds.hasOutside || ds.hasTank
            || ds.hasRange || ds.hasOil || ds.hasGearbox || ds.hasCoolant || ds.hasOdo
            || ds.hasTpFL || ds.hasTpFR || ds.hasTpRL || ds.hasTpRR;
        return ds;
    }

    private static String formatGearLabel(int gm, int gc) {
        if (gm == 1) return "P";
        if (gm == 2) return "R";
        if (gm == 3) return "N";
        char m = 0;
        if (gm == 4 || gm == 13) m = 'D';
        else if (gm == 5 || gm == 11) m = 'S';
        else if (gm == 6 || gm == 7 || gm == 10 || gm == 12) m = 'M';
        else if (gm == 8) m = 'E';
        else if (gm == 9) m = 'B';
        else return "-";
        if (gc >= 1 && gc <= 10) return String.valueOf(m) + gc;
        return String.valueOf(m);
    }

    /* ======================== 语音播报：胎压/三温/油量 ======================== */

    String formatOilLevel() {
        String reply = queryOnce(OIL);
        if (reply != null) return reply;
        synchronized (stateLock) { return health.oil(MonoTick.ms()); }
    }

    String formatService(boolean oilChange, boolean inspection) {
        synchronized (stateLock) { return health.service(MonoTick.ms(), oilChange, inspection); }
    }

    String formatTireReport() {
        String reply = queryOnce(TIRE);
        if (reply != null) return reply;
        synchronized (stateLock) {
            String report = health.tires(MonoTick.ms());
            if (report != null) return report;
        }
        // No direct RDK callback yet. The existing dashboard has neither target
        // pressures nor wheel sample timestamps. Never label its values live.
        DashSnapshot ds = readDashSnapshot();
        if (!ds.hasTpFL && !ds.hasTpFR && !ds.hasTpRL && !ds.hasTpRR) {
            return "四轮胎压和原车目标未知";
        }
        StringBuffer sb = new StringBuffer(80);
        sb.append("实时胎压和原车目标未知，仪表记录：左前").append(ds.hasTpFL ? formatOneDecimal(ds.tpFL) : "未知");
        sb.append("，右前").append(ds.hasTpFR ? formatOneDecimal(ds.tpFR) : "未知");
        sb.append("，左后").append(ds.hasTpRL ? formatOneDecimal(ds.tpRL) : "未知");
        sb.append("，右后").append(ds.hasTpRR ? formatOneDecimal(ds.tpRR) : "未知");
        sb.append("巴");
        if (ds.tpWarn != 0) sb.append("（注意胎压异常告警）");
        return sb.toString();
    }

    String formatFuelReport() {
        DashSnapshot ds = readDashSnapshot();
        if (!ds.hasTank && !ds.hasRange) return "暂未收到油量与续航数据";
        StringBuffer sb = new StringBuffer(64);
        sb.append("当前");
        if (ds.hasTank) sb.append("剩余油量").append(ds.tankPct).append("%");
        if (ds.hasRange) {
            if (ds.hasTank) sb.append("，");
            sb.append("续航约").append(ds.rangeKm).append("公里");
        }
        return sb.toString();
    }

    String formatThermalReport() {
        DashSnapshot ds = readDashSnapshot();
        if (!ds.hasOil && !ds.hasCoolant && !ds.hasGearbox) return "暂未收到三温数据";
        StringBuffer sb = new StringBuffer(80);
        sb.append("当前");
        boolean any = false;
        if (ds.hasOil) { sb.append("机油").append(ds.oilTempC).append("度"); any = true; }
        if (ds.hasCoolant) { if (any) sb.append("，"); sb.append("冷却液").append(ds.coolantTempC).append("度"); any = true; }
        if (ds.hasGearbox) { if (any) sb.append("，"); sb.append("变速箱").append(ds.gearboxTempC).append("度"); any = true; }
        if (ds.hasOutside) { if (any) sb.append("，"); sb.append("车外").append(formatOneDecimal(ds.outsideTempC)).append("度"); }
        return sb.toString();
    }

    /* ======================== GET /snapshot 完整全车 JSON ======================== */

    String formatFullSnapshotJson(ClimateController climate, String ifDesc) {
        DashSnapshot ds = readDashSnapshot();
        // 在持有 stateLock 之前先读取 ClimateController 快照，彻底杜绝双向锁序冲突
        boolean[] op = (climate != null) ? climate.getOpeningsSnapshot() : null;
        boolean airOpeningsValid = (op != null && op.length >= 4 && op[0]);
        boolean winOpen = op != null && op[1];
        boolean drOpen = op != null && op[2];
        boolean rfOpen = op != null && op[3];
        String climateJson = (climate != null) ? climate.formatCapabilitiesJson(ifDesc) : null;

        StringBuffer sb = new StringBuffer(1024);
        synchronized (stateLock) {
            boolean trkValid = trunkKnown();
            boolean trkOpen = trunkOpen();
            boolean openingsKnown = airOpeningsValid && trkValid;
            String forgetAlert = buildForgetAlert(winOpen, rfOpen, drOpen, trkOpen);

            sb.append("{");
            sb.append("\"ts\":").append(System.currentTimeMillis());
            sb.append(",\"ready\":").append(climate != null && climate.isReady());
            sb.append(",\"extBoundCount\":").append(countBoundServices());
            sb.append(",\"dashValid\":").append(ds.valid);
            sb.append(",\"hasCabinSensor\":").append(ds.hasCabin);
            sb.append(",\"hasOutsideSensor\":").append(ds.hasOutside);
            sb.append(",\"parked\":").append(ds.parked);
            sb.append(",\"speedKmh\":").append(ds.hasSpeed ? formatOneDecimal(ds.speedKmh) : "null");
            sb.append(",\"gear\":\"").append(escapeJson(ds.gearLabel)).append("\"");
            sb.append(",\"rpm\":").append(ds.hasRpm ? ds.rpm : 0);
            sb.append(",\"odoKm\":").append(ds.hasOdo ? formatOneDecimal(ds.odoKm) : "null");
            sb.append(",\"fuelPct\":").append(ds.hasTank ? ds.tankPct : -1);
            sb.append(",\"rangeKm\":").append(ds.hasRange ? ds.rangeKm : -1);
            sb.append(",\"cabinTempC\":").append(ds.hasCabin ? formatOneDecimal(ds.cabinTempC) : "null");
            sb.append(",\"outsideTempC\":").append(ds.hasOutside ? formatOneDecimal(ds.outsideTempC) : "null");
            sb.append(",\"oilTempC\":").append(ds.hasOil ? ds.oilTempC : -999);
            sb.append(",\"coolantTempC\":").append(ds.hasCoolant ? ds.coolantTempC : -999);
            sb.append(",\"gearboxTempC\":").append(ds.hasGearbox ? ds.gearboxTempC : -999);
            sb.append(",\"tires\":{");
            sb.append("\"fl\":").append(ds.hasTpFL ? formatOneDecimal(ds.tpFL) : "-1");
            sb.append(",\"fr\":").append(ds.hasTpFR ? formatOneDecimal(ds.tpFR) : "-1");
            sb.append(",\"rl\":").append(ds.hasTpRL ? formatOneDecimal(ds.tpRL) : "-1");
            sb.append(",\"rr\":").append(ds.hasTpRR ? formatOneDecimal(ds.tpRR) : "-1");
            sb.append(",\"warn\":").append(ds.tpWarn);
            sb.append("}");

            // 扁平字段（便于原生 C / 快捷指令字典直接读取，无嵌套同名键冲突）
            sb.append(",\"ambientOn\":").append(ambientOn);
            sb.append(",\"ambientBrightness\":").append(ambientBrightness);
            sb.append(",\"ambientColorIndex\":").append(ambientColorIndex);
            sb.append(",\"ambientColorName\":\"").append(escapeJson(AMBIENT_NAMES[clamp(ambientColorIndex, 1, AMBIENT_NAMES.length) - 1])).append("\"");
            sb.append(",\"ambientHex\":\"").append(toHexColor(ambientR, ambientG, ambientB)).append("\"");
            sb.append(",\"ambientHue\":").append(ambientHue);
            sb.append(",\"ambientSat\":").append(ambientSat);
            sb.append(",\"drvMassageOn\":").append(drvMassageOn);
            sb.append(",\"drvMassageProgram\":").append(drvMassageProgram);
            sb.append(",\"drvMassageIntensity\":").append(drvMassageIntensity);
            sb.append(",\"psgMassageOn\":").append(psgMassageOn);
            sb.append(",\"psgMassageProgram\":").append(psgMassageProgram);
            sb.append(",\"psgMassageIntensity\":").append(psgMassageIntensity);
            sb.append(",\"driveMode\":\"").append(escapeJson(driveMode)).append("\"");
            sb.append(",\"driveModeLabel\":\"").append(escapeJson(driveModeLabel(driveMode))).append("\"");
            sb.append(",\"suspensionLiftOn\":").append(suspensionLiftOn);
            sb.append(",\"suspensionLevel\":").append(suspensionLevel);
            sb.append(",\"startStopOff\":").append(!startStopEnabled);
            sb.append(",\"hudOn\":").append(hudOn);
            sb.append(",\"hudBrightness\":").append(hudBrightness);
            sb.append(",\"hudHeight\":").append(hudHeight);
            sb.append(",\"hudSnowMode\":").append(hudSnowMode);
            sb.append(",\"soundEq\":").append(soundEq);
            sb.append(",\"soundPosition\":").append(soundPosition);
            sb.append(",\"windowsOpen\":").append(winOpen);
            sb.append(",\"roofOpen\":").append(rfOpen);
            sb.append(",\"doorsOpen\":").append(drOpen);
            sb.append(",\"trunkOpen\":").append(trkOpen);
            sb.append(",\"airOpeningsKnown\":").append(airOpeningsValid);
            sb.append(",\"trunkKnown\":").append(trkValid);
            sb.append(",\"openingsKnown\":").append(openingsKnown);
            sb.append(",\"forgetAlert\":\"").append(escapeJson(forgetAlert)).append("\"");

            // 结构化子对象（供快捷指令字典读取）
            sb.append(",\"ambient\":{\"on\":").append(ambientOn)
              .append(",\"brightness\":").append(ambientBrightness)
              .append(",\"colorIndex\":").append(ambientColorIndex)
              .append(",\"colorName\":\"").append(escapeJson(AMBIENT_NAMES[clamp(ambientColorIndex, 1, AMBIENT_NAMES.length) - 1])).append("\"")
              .append(",\"r\":").append(ambientR).append(",\"g\":").append(ambientG).append(",\"b\":").append(ambientB)
              .append(",\"hex\":\"").append(toHexColor(ambientR, ambientG, ambientB)).append("\"")
              .append(",\"hue\":").append(ambientHue).append(",\"sat\":").append(ambientSat).append("}");

            sb.append(",\"massage\":{\"drvOn\":").append(drvMassageOn)
              .append(",\"drvProgram\":").append(drvMassageProgram).append(",\"drvIntensity\":").append(drvMassageIntensity)
              .append(",\"psgOn\":").append(psgMassageOn)
              .append(",\"psgProgram\":").append(psgMassageProgram).append(",\"psgIntensity\":").append(psgMassageIntensity).append("}");

            sb.append(",\"drive\":{\"mode\":\"").append(escapeJson(driveMode))
              .append("\",\"label\":\"").append(escapeJson(driveModeLabel(driveMode)))
              .append("\",\"profileId\":").append(driveProfileId)
              .append(",\"suspensionLift\":").append(suspensionLiftOn)
              .append(",\"suspensionLevel\":").append(suspensionLevel).append("}");

            sb.append(",\"startStop\":{\"enabled\":").append(startStopEnabled)
              .append(",\"disabled\":").append(!startStopEnabled).append("}");

            sb.append(",\"hud\":{\"on\":").append(hudOn)
              .append(",\"brightness\":").append(hudBrightness)
              .append(",\"height\":").append(hudHeight)
              .append(",\"snowMode\":").append(hudSnowMode).append("}");

            sb.append(",\"sound\":{\"eq\":").append(soundEq)
              .append(",\"eqLabel\":\"").append(escapeJson(soundEqLabel(soundEq)))
              .append("\",\"position\":").append(soundPosition)
              .append(",\"positionLabel\":\"").append(escapeJson(soundPosLabel(soundPosition))).append("\"}");

            long healthNow = MonoTick.ms();
            health.appendSnapshotJson(sb, healthNow);

            // 供「途锐下车查车快照」薄壳快捷指令直接展示的格式化摘要（忘关告警置顶，后续增减字段只改车机端，免重装快捷指令）
            StringBuffer sum = new StringBuffer(320);
            if (forgetAlert.length() > 0) {
                sum.append("⚠️ ").append(forgetAlert).append("\n");
            }
            sum.append("油量：").append(ds.hasTank ? (ds.tankPct + "%") : "未知");
            if (ds.hasRange) sum.append(" · 续航 ").append(ds.rangeKm).append(" km");
            if (ds.hasOdo && ds.odoKm > 0.1) sum.append(" · 总里程 ").append(formatOneDecimal(ds.odoKm)).append(" km");
            if (ds.hasTpFL || ds.hasTpFR || ds.hasTpRL || ds.hasTpRR) {
                sum.append("\n胎压：左前 ").append(ds.hasTpFL ? formatOneDecimal(ds.tpFL) : "-")
                   .append(" / 右前 ").append(ds.hasTpFR ? formatOneDecimal(ds.tpFR) : "-")
                   .append(" / 左后 ").append(ds.hasTpRL ? formatOneDecimal(ds.tpRL) : "-")
                   .append(" / 右后 ").append(ds.hasTpRR ? formatOneDecimal(ds.tpRR) : "-")
                   .append(" bar");
                if (ds.tpWarn != 0) sum.append("（⚠️胎压告警）");
            }
            if (ds.hasOil || ds.hasCoolant || ds.hasGearbox) {
                sum.append("\n三温：");
                boolean firstT = true;
                if (ds.hasOil) { sum.append("机油 ").append(ds.oilTempC).append("°C"); firstT = false; }
                if (ds.hasCoolant) { if (!firstT) sum.append(" · "); sum.append("水温 ").append(ds.coolantTempC).append("°C"); firstT = false; }
                if (ds.hasGearbox) { if (!firstT) sum.append(" · "); sum.append("波箱 ").append(ds.gearboxTempC).append("°C"); }
            }
            String oilSum = health.oilSummary(healthNow);
            if (oilSum != null) sum.append("\n机油液位：").append(oilSum);
            String svcSum = health.serviceSummary(healthNow);
            if (svcSum != null) sum.append("\n保养：").append(svcSum);
            sum.append("\n车内外：车内 ")
               .append(ds.hasCabin ? formatOneDecimal(ds.cabinTempC) + "°C" : "未知")
               .append(" / 车外 ")
               .append(ds.hasOutside ? formatOneDecimal(ds.outsideTempC) : "未知")
               .append(ds.hasOutside ? "°C" : "");
            sum.append("\n状态：").append(ds.parked ? "已挂P挡驻车" : ("挡位 " + ds.gearLabel))
               .append(" · 模式 ").append(driveModeLabel(driveMode));
            if (!openingsKnown) {
                sum.append("\n闭锁检查不完整，请手动确认");
                if (!airOpeningsValid) sum.append("车窗/天窗/车门");
                if (!trkValid) sum.append(airOpeningsValid ? "后备箱" : "/后备箱");
            } else if (forgetAlert.length() == 0) {
                sum.append("\n闭锁检查：车窗/天窗/车门/后备箱已关闭");
            }
            sb.append(",\"summary\":\"").append(escapeJson(sum.toString())).append("\"");

            if (climateJson != null) {
                sb.append(",\"climate\":").append(climateJson);
            }
            sb.append("}");
        }
        return sb.toString();
    }

    String appendExtFieldsToCaps(StringBuffer sb) {
        DashSnapshot ds = readDashSnapshot();
        synchronized (stateLock) {
            sb.append(",\"extBoundCount\":").append(countBoundServices());
            sb.append(",\"extViewOptsReady\":").append(isExtViewOptsReady());
            sb.append(",\"hasAmbient\":").append(lightSvc != null && hasAmbient);
            sb.append(",\"hasDrvMassage\":").append(seatSvc != null && hasDrvMassage);
            sb.append(",\"hasPsgMassage\":").append(seatSvc != null && hasPsgMassage);
            sb.append(",\"hasDriveMode\":").append(driveSvc != null && hasDriveMode);
            sb.append(",\"hasSportMode\":").append(driveSvc != null && hasDriveMode && hasSportMode);
            sb.append(",\"hasOffroadMode\":").append(driveSvc != null && hasDriveMode && hasOffroadMode);
            sb.append(",\"hasEcoMode\":").append(driveSvc != null && hasDriveMode && hasEcoMode);
            sb.append(",\"hasComfortMode\":").append(driveSvc != null && hasDriveMode && hasComfortMode);
            sb.append(",\"hasNormalMode\":").append(driveSvc != null && hasDriveMode && hasNormalMode);
            sb.append(",\"hasSnowMode\":").append(driveSvc != null && hasDriveMode && hasSnowMode);
            sb.append(",\"hasIndividualMode\":").append(driveSvc != null && hasDriveMode && hasIndividualMode);
            sb.append(",\"hasAirSuspension\":").append(driveSvc != null && hasAirSuspension);
            sb.append(",\"hasStartStop\":").append(ecoSvc != null && hasStartStop);
            sb.append(",\"hasHud\":").append(kombiSvc != null && hasHud);
            sb.append(",\"hasHudSnow\":").append(kombiSvc != null && hasHud && hasHudSnow);
            sb.append(",\"hasDynaudio\":").append(soundSvc != null && hasDynaudio);
            sb.append(",\"hasBoot\":false");
            sb.append(",\"hasCabinSensor\":").append(ds.hasCabin);
            sb.append(",\"hasOutsideSensor\":").append(ds.hasOutside);
            sb.append(",\"hasOilSensor\":").append(ds.hasOil);
            sb.append(",\"hasFuelSensor\":").append(ds.hasTank);
            sb.append(",\"hasParkedSensor\":").append(ds.valid && ds.hasSpeed && ds.hasGear);
            sb.append(",\"parked\":").append(ds.parked);
            sb.append(",\"speedKmh\":").append(ds.hasSpeed ? formatOneDecimal(ds.speedKmh) : "null");
            sb.append(",\"gear\":\"").append(escapeJson(ds.gearLabel)).append("\"");
            sb.append(",\"fuelPct\":").append(ds.hasTank ? ds.tankPct : -1);
            sb.append(",\"rangeKm\":").append(ds.hasRange ? ds.rangeKm : -1);
            sb.append(",\"cabinTempC\":").append(ds.hasCabin ? formatOneDecimal(ds.cabinTempC) : "null");
            sb.append(",\"outsideTempC\":").append(ds.hasOutside ? formatOneDecimal(ds.outsideTempC) : "null");
            sb.append(",\"oilTempC\":").append(ds.hasOil ? ds.oilTempC : -999);
            sb.append(",\"ambientOn\":").append(ambientOn);
            sb.append(",\"ambientBrightness\":").append(ambientBrightness);
            sb.append(",\"ambientColorIndex\":").append(ambientColorIndex);
            sb.append(",\"ambientHue\":").append(ambientHue);
            sb.append(",\"ambientSat\":").append(ambientSat);
            sb.append(",\"drvMassageOn\":").append(drvMassageOn);
            sb.append(",\"psgMassageOn\":").append(psgMassageOn);
            sb.append(",\"driveMode\":\"").append(escapeJson(driveMode)).append("\"");
            sb.append(",\"suspensionLiftOn\":").append(suspensionLiftOn);
            sb.append(",\"suspensionLoadingOn\":").append(suspensionLoadingOn);
            sb.append(",\"startStopOff\":").append(!startStopEnabled);
            sb.append(",\"hudOn\":").append(hudOn);
            sb.append(",\"hudBrightness\":").append(hudBrightness);
            sb.append(",\"hudSnowMode\":").append(hudSnowMode);
        }
        return sb.toString();
    }

    /* ======================== 颜色与反射底层工具 ======================== */

    private String profileIdToMode(int pid) {
        if (pid == profEco) return "eco";
        if (pid == profComfort) return "comfort";
        if (pid == profSport) return "sport";
        if (pid == profOffroad) return "offroad";
        if (pid == profSnow) return "snow";
        if (pid == profIndividual) return "individual";
        return "normal";
    }

    private static String driveModeLabel(String m) {
        if ("eco".equals(m)) return "经济";
        if ("comfort".equals(m)) return "舒适";
        if ("sport".equals(m)) return "运动";
        if ("offroad".equals(m)) return "越野";
        if ("snow".equals(m)) return "雪地";
        if ("individual".equals(m)) return "个性化";
        return "标准";
    }

    static int[] hsvToRgb(double hDeg, double sPct, double vPct) {
        double h = hDeg % 360.0;
        if (h < 0) h += 360.0;
        double s = clampDouble(sPct, 0.0, 100.0) / 100.0;
        double v = clampDouble(vPct, 0.0, 100.0) / 100.0;
        double c = v * s;
        double x = c * (1.0 - Math.abs((h / 60.0) % 2.0 - 1.0));
        double m = v - c;
        double r1 = 0, g1 = 0, b1 = 0;
        if (h < 60) { r1 = c; g1 = x; }
        else if (h < 120) { r1 = x; g1 = c; }
        else if (h < 180) { g1 = c; b1 = x; }
        else if (h < 240) { g1 = x; b1 = c; }
        else if (h < 300) { r1 = x; b1 = c; }
        else { r1 = c; b1 = x; }
        return new int[] {
            clamp((int) Math.round((r1 + m) * 255.0), 0, 255),
            clamp((int) Math.round((g1 + m) * 255.0), 0, 255),
            clamp((int) Math.round((b1 + m) * 255.0), 0, 255)
        };
    }

    static int[] rgbToHueSat(int r, int g, int b) {
        double rf = r / 255.0, gf = g / 255.0, bf = b / 255.0;
        double mx = Math.max(rf, Math.max(gf, bf));
        double mn = Math.min(rf, Math.min(gf, bf));
        double d = mx - mn;
        double h = 0.0;
        if (d > 0.0001) {
            if (mx == rf) h = 60.0 * (((gf - bf) / d) % 6.0);
            else if (mx == gf) h = 60.0 * (((bf - rf) / d) + 2.0);
            else h = 60.0 * (((rf - gf) / d) + 4.0);
            if (h < 0) h += 360.0;
        }
        double s = (mx <= 0.0001) ? 0.0 : (d / mx) * 100.0;
        return new int[] { (int) Math.round(h), clamp((int) Math.round(s), 0, 100) };
    }

    static String toHexColor(int r, int g, int b) {
        StringBuffer sb = new StringBuffer(7);
        sb.append('#');
        appendHex2(sb, clamp(r, 0, 255));
        appendHex2(sb, clamp(g, 0, 255));
        appendHex2(sb, clamp(b, 0, 255));
        return sb.toString();
    }

    private static void appendHex2(StringBuffer sb, int v) {
        final char[] hex = "0123456789ABCDEF".toCharArray();
        sb.append(hex[(v >> 4) & 0xF]);
        sb.append(hex[v & 0xF]);
    }

    private static int[] parseRgbString(String s) {
        if (s == null || s.length() == 0) return null;
        if (s.startsWith("#") && s.length() == 7) {
            try {
                int r = Integer.parseInt(s.substring(1, 3), 16);
                int g = Integer.parseInt(s.substring(3, 5), 16);
                int b = Integer.parseInt(s.substring(5, 7), 16);
                return new int[] { r, g, b };
            } catch (Throwable ignored) { return null; }
        }
        int c1 = s.indexOf(',');
        int c2 = (c1 > 0) ? s.indexOf(',', c1 + 1) : -1;
        if (c1 > 0 && c2 > c1) {
            int r = parseIntSafe(s.substring(0, c1), -1);
            int g = parseIntSafe(s.substring(c1 + 1, c2), -1);
            int b = parseIntSafe(s.substring(c2 + 1), -1);
            if (r >= 0 && g >= 0 && b >= 0) return new int[] { r, g, b };
        }
        return null;
    }

    private DSIListener makeListener(Class lc, String tag) {
        ClassLoader cl = lc.getClassLoader();
        if (cl == null) cl = Thread.currentThread().getContextClassLoader();
        if (cl == null) cl = ClassLoader.getSystemClassLoader();
        return (DSIListener) Proxy.newProxyInstance(cl, new Class[] { lc }, new ExtListenerHandler(tag));
    }

    private static Object getDsiProxyQuiet() {
        try {
            Class factoryCls = Class.forName(FACTORY_NAME);
            Object api = factoryCls.getMethod("getDSIProxyAPI", new Class[0]).invoke(null, new Object[0]);
            if (api == null) return null;
            return api.getClass().getMethod("getDSIProxy", new Class[0]).invoke(api, new Object[0]);
        } catch (Throwable ignored) {
            return null;
        }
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
        return null;
    }

    private static void subscribeAttrs(Object svc, Class sc, int[] attrs, DSIListener lsn) {
        if (attrs == null || attrs.length == 0) return;
        Method mSet = findNotifMethod(sc, "setNotification");
        if (mSet == null) return;
        try {
            mSet.invoke(svc, new Object[] { attrs, lsn });
        } catch (Throwable batchErr) {
            for (int i = 0; i < attrs.length; i++) {
                try { mSet.invoke(svc, new Object[] { new int[] { attrs[i] }, lsn }); } catch (Throwable ignored) {}
            }
        }
    }

    private static void clearSub(Object svc, Class sc, int[] attrs, DSIListener lsn) {
        try {
            if (svc != null && sc != null && attrs != null && lsn != null) {
                Method m = findNotifMethod(sc, "clearNotification");
                if (m != null) m.invoke(svc, new Object[] { attrs, lsn });
            }
        } catch (Throwable ignored) {}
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

    private static void callOn(Object svc, Class sc, String name, Class[] pt, Object[] args) throws Exception {
        Method m = sc.getMethod(name, pt);
        m.invoke(svc, args);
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

    private static int[] collectAttrs(Class sc, String[] names) {
        int[] tmp = new int[names.length];
        int n = 0;
        for (int i = 0; i < names.length; i++) {
            int id = getStaticInt(sc, names[i], -1);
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
                    else if (pt[j] == Short.TYPE) a[j] = new Short((short) 0);
                    else if (pt[j] == Byte.TYPE) a[j] = new Byte((byte) 0);
                    else if (pt[j] == Boolean.TYPE) a[j] = Boolean.FALSE;
                    else if (pt[j] == Float.TYPE) a[j] = new Float(0.0f);
                    else a[j] = null;
                }
                return cs[i].newInstance(a);
            }
            throw new InstantiationException("No constructor on " + cls.getName());
        }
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

    private static void trySetIntField(Object obj, String field, int val) {
        try { setIntField(obj, field, val); } catch (Throwable ignored) {}
    }

    private static void setShortField(Object obj, String field, short val) throws Exception {
        Field f = findField(obj.getClass(), field);
        if (f.getType() == Short.TYPE) f.setShort(obj, val);
        else f.setInt(obj, val);
    }

    private static void setBoolField(Object obj, String field, boolean val) throws Exception {
        findField(obj.getClass(), field).setBoolean(obj, val);
    }

    static Object readObjField(Object obj, String field) {
        if (obj == null) return null;
        try {
            return findField(obj.getClass(), field).get(obj);
        } catch (Throwable ignored) {}
        return null;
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

    private static boolean asBool(Object o) {
        return (o instanceof Boolean) && ((Boolean) o).booleanValue();
    }

    private static int asInt(Object o) {
        return (o instanceof Number) ? ((Number) o).intValue() : 0;
    }

    private static int clamp(int v, int lo, int hi) {
        if (v < lo) return lo;
        if (v > hi) return hi;
        return v;
    }

    private static double clampDouble(double v, double lo, double hi) {
        if (v < lo) return lo;
        if (v > hi) return hi;
        return v;
    }

    private static int parseIntSafe(String s, int defVal) {
        if (s == null) return defVal;
        try { return Integer.parseInt(s.trim()); } catch (Throwable ignored) { return defVal; }
    }

    private static double parseDoubleSafe(String s, double defVal) {
        if (s == null) return defVal;
        try { return Double.parseDouble(s.trim()); } catch (Throwable ignored) { return defVal; }
    }

    private static boolean parseBoolLike(String v) {
        if (v == null) return false;
        String s = v.trim().toLowerCase();
        return "1".equals(s) || "true".equals(s) || "on".equals(s) || "yes".equals(s);
    }

    static String formatOneDecimal(double v) {
        long scaled = Math.round(v * 10.0);
        StringBuffer sb = new StringBuffer(12);
        if (scaled < 0) { sb.append('-'); scaled = -scaled; }
        sb.append(scaled / 10).append('.').append(scaled % 10);
        return sb.toString();
    }

    static String escapeJson(String s) {
        if (s == null) return "";
        StringBuffer sb = new StringBuffer(s.length());
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '"' || c == '\\') sb.append('\\').append(c);
            else if (c == '\n') sb.append("\\n");
            else if (c == '\r') sb.append("\\r");
            else if (c == '\t') sb.append("\\t");
            else if (c >= 32) sb.append(c);
        }
        return sb.toString();
    }
}
