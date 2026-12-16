/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import de.vw.mib.asl.framework.api.dsiproxy.DSIProxy;
import de.vw.mib.asl.framework.api.dsiproxy.DSIProxyFactory;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import org.dsi.ifc.base.DSIListener;

/**
 * 途锐原厂真实传感器扩展只读订阅（纯 Java 1.4 / class 48.0）：
 * 1) DSICarComfort (ATTR_RDKTIREDISPLAY)：四轮直接式胎压（bar）与低压告警位；
 * 2) DSICarDrivingCharacteristics (ATTR_TADVIEWOPTIONS + ROLL/PITCH)：
 *    越野侧倾角/俯仰角，并在无空悬/未安装车型上自动优雅降级（inclineOk=0 且强置 NaN，不报误导性 0.0°）；
 * 3) DSIPositionInformation (ATTR_SOPOSPOSITION)：
 *    首帧缓存 PosPosition 字段，导出 GNSS 海拔（Altitude）与越野罗盘真航向角（headingDeg 0..359, headingSym）；
 *    同时根治 MH2p 存在 DSIPositionInformation 类时冷启动早期跌落绑定空壳桩 DSINavigation 的 Bug；
 * 4) DSICarVehicleStates (ATTR_DYNAMICVEHICLEINFOHIGHFREQUENTVIEWOPTIONS)：
 *    高频 ViewOptions 功率/扭矩可用性探测。
 */
final class ExtraDSI {
    // 四轮胎压（统一换算为 bar）与告警位掩码（bit0=FL, bit1=FR, bit2=RL, bit3=RR）
    static volatile float tpFL = Float.NaN, tpFR = Float.NaN, tpRL = Float.NaN, tpRR = Float.NaN;
    static volatile int tpWarn = 0;

    // 车身俯仰角、侧倾角（度）及硬件可用性（-1=未知, 0=无空悬/未安装, 1=支持）
    static volatile float rollDeg = Float.NaN;
    static volatile float pitchDeg = Float.NaN;
    static volatile int inclineOk = -1;

    // GNSS 海拔（整米）与越野罗盘真航向角（0..359°）及符号方向
    static volatile int headingDeg = Integer.MIN_VALUE;
    static volatile int headingSym = Integer.MIN_VALUE;

    // 高频 ViewOptions 功率/扭矩可用性探测（-1=未知, 0=网关明确不下发, 1=可用）
    static volatile int pwrOpt = -1;
    static volatile int tqOpt = -1;

    // 越野全屏仪表真实 DSI 遥测：驾驶模式、空悬 5 档高度与四角行程、侧倾告警阈值、原车昼夜状态
    // canonical driveProfileId: 1=舒适, 2=标准, 3=运动, 4=越野, 5=经济, 7=个性化, 10=雪地, 11=沙地/越野专家
    static volatile int driveProfileId = -1;
    static volatile int offroadActive = 0;
    static volatile int suspOk = -1;
    static volatile int suspCur = 0;   // 1=装载, 2=运动, 3=标准, 4=越野, 5=举升 (0=未知)
    static volatile int suspTgt = 0;   // 升降目标档 1..5 (0=稳态)
    static volatile int suspMove = 0;  // 0=静, 1=升, 2=降, 3=保持
    static volatile boolean suspLift = false;
    static volatile boolean suspLoading = false;
    static volatile int shFL = -1, shFR = -1, shRL = -1, shRR = -1;
    static volatile int rollSoftWarn = 20;
    static volatile int rollHardWarn = 35;
    static volatile int pitchSoftWarn = 20;
    static volatile int pitchHardWarn = 35;
    static volatile int carNight = -1; // -1=未知, 0=白天, 1=夜间

    // 动态解析的 Charisma / SuspensionControl 枚举常量（防不同固件枚举值漂移）
    private static volatile int cProfComfort = 1, cProfNormal = 2, cProfSport = 3, cProfOffroad = 4;
    private static volatile int cProfEco = 5, cProfRace = 6, cProfIndiv = 7, cProfNoInit = 255;
    private static volatile int cProfOffL2 = 10, cProfOffL3 = 11, cProfOffL4 = -1, cProfOffL5 = -1, cProfOffL6 = -1;
    private static volatile int cSuspLvl1 = 1, cSuspLvl2 = 2, cSuspLvl3 = 3, cSuspLvl4 = 4, cSuspLvl5 = 5;
    private static volatile int cSuspNoLvl = 0;
    // 原厂 DSICarDrivingCharacteristics：SINK_VEHICLE=1, LIFT_VEHICLE=2, HOLD_LEVEL=3
    private static volatile int cSuspStInactive = 0, cSuspStSink = 1, cSuspStLift = 2, cSuspStHold = 3;

    private static Slot sDrv, sComf, sNav, sVsOpt, sGen;
    private static boolean rdkLogged, drvLogged, tadVoLogged, navLogged, vsOptLogged, suspVoLogged, genLogged;
    private static volatile boolean navGotData;
    private static long lastNavResubMono;
    private static int navResubAttempts;
    private static final long NAV_RESUB_START_MS = 25000L;
    private static final long NAV_RESUB_INTERVAL_MS = 10000L;
    private static final int NAV_RESUB_MAX_ATTEMPTS = 12;

    // PosPosition 首帧反射缓存
    private static boolean posFieldsBound;
    private static Field fPosHeight, fPosState, fPosSats, fPosDirAng, fPosDirSym;
    private static Method mPosHeight, mPosState, mPosSats, mPosDirAng, mPosDirSym;

    private ExtraDSI() {}

    static synchronized void subscribeAll() {
        ensureSlots();
        sDrv.subscribe();
        sComf.subscribe();
        sNav.subscribe();
        sVsOpt.subscribe();
        sGen.subscribe();
    }

    /** 温和重试开机早期尚未就绪的通道，并对冷启早订被原厂导航吞掉的 DSIPositionInformation 自动补订。 */
    static synchronized void retryPending() {
        if (sDrv != null && !sDrv.on) sDrv.subscribe();
        if (sComf != null && !sComf.on) sComf.subscribe();
        if (sNav != null) {
            if (!sNav.on) {
                sNav.subscribe();
            } else if (!navGotData && navResubAttempts < NAV_RESUB_MAX_ATTEMPTS) {
                long now = MonoTick.nowMs();
                if (now >= NAV_RESUB_START_MS
                    && (lastNavResubMono == 0L || (now - lastNavResubMono) >= NAV_RESUB_INTERVAL_MS)) {
                    lastNavResubMono = now;
                    navResubAttempts++;
                    Log.log("extradsi: nav no callback yet -> resubscribe #" + navResubAttempts);
                    sNav.resubscribe();
                }
            }
        }
        if (sVsOpt != null && !sVsOpt.on) sVsOpt.subscribe();
        if (sGen != null && !sGen.on) sGen.subscribe();
    }

    static synchronized void unsubscribeAll() {
        if (sDrv != null) sDrv.unsubscribe();
        if (sComf != null) sComf.unsubscribe();
        if (sNav != null) sNav.unsubscribe();
        if (sVsOpt != null) sVsOpt.unsubscribe();
        if (sGen != null) sGen.unsubscribe();
        navGotData = false;
        lastNavResubMono = 0L;
        navResubAttempts = 0;
    }

    private static void resolveDriveConsts(Class sc) {
        if (sc == null) return;
        cProfComfort = Reflect.resolveIntConst(sc, "CHARISMAPROFILES_COMFORT", 1);
        cProfNormal  = Reflect.resolveIntConst(sc, "CHARISMAPROFILES_AUTO_NORMAL", 2);
        int sp = Reflect.resolveIntConst(sc, "CHARISMAPROFILES_DYNAMIC", -1);
        if (sp < 0) sp = Reflect.resolveIntConst(sc, "CHARISMAPROFILES_SPORT_RACE", 3);
        cProfSport   = sp;
        cProfRace    = Reflect.resolveIntConst(sc, "CHARISMAPROFILES_SPORT_RACE", 6);
        cProfNoInit  = Reflect.resolveIntConst(sc, "CHARISMAPROFILES_NOPROFILE_INIT", 255);
        cProfOffroad = Reflect.resolveIntConst(sc, "CHARISMAPROFILES_OFFROAD_ALLROAD", 4);
        cProfEco     = Reflect.resolveIntConst(sc, "CHARISMAPROFILES_EFFICIENCY", 5);
        cProfIndiv   = Reflect.resolveIntConst(sc, "CHARISMAPROFILES_INDIVIDUAL", 7);
        cProfOffL2   = Reflect.resolveIntConst(sc, "CHARISMAPROFILES_OFFROADLEVEL2", 10);
        cProfOffL3   = Reflect.resolveIntConst(sc, "CHARISMAPROFILES_OFFROADLEVEL3", 11);
        cProfOffL4   = Reflect.resolveIntConst(sc, "CHARISMAPROFILES_OFFROADLEVEL4", -1);
        cProfOffL5   = Reflect.resolveIntConst(sc, "CHARISMAPROFILES_OFFROADLEVEL5", -1);
        cProfOffL6   = Reflect.resolveIntConst(sc, "CHARISMAPROFILES_OFFROADLEVEL6", -1);
        cSuspNoLvl   = Reflect.resolveIntConst(sc, "SUSPENSIONCONTROLLEVEL_NOLEVEL", 0);
        cSuspLvl1    = Reflect.resolveIntConst(sc, "SUSPENSIONCONTROLLEVEL_LEVEL1", 1);
        cSuspLvl2    = Reflect.resolveIntConst(sc, "SUSPENSIONCONTROLLEVEL_LEVEL2", 2);
        cSuspLvl3    = Reflect.resolveIntConst(sc, "SUSPENSIONCONTROLLEVEL_LEVEL3", 3);
        cSuspLvl4    = Reflect.resolveIntConst(sc, "SUSPENSIONCONTROLLEVEL_LEVEL4", 4);
        cSuspLvl5    = Reflect.resolveIntConst(sc, "SUSPENSIONCONTROLLEVEL_LEVEL5", 5);
        cSuspStInactive = Reflect.resolveIntConst(sc, "SUSPENSIONCONTROLVEHICLESTATUS_INACTIVE", 0);
        cSuspStLift     = Reflect.resolveIntConst(sc, "SUSPENSIONCONTROLVEHICLESTATUS_LIFT_VEHICLE", 2);
        cSuspStSink     = Reflect.resolveIntConst(sc, "SUSPENSIONCONTROLVEHICLESTATUS_SINK_VEHICLE", 1);
        cSuspStHold     = Reflect.resolveIntConst(sc, "SUSPENSIONCONTROLVEHICLESTATUS_HOLD_LEVEL", 3);
    }

    static int normalizeDriveProfile(int raw) {
        if (raw < 0 || raw == 255 || raw == cProfNoInit) return -1;
        if (raw == cProfComfort) return 1;
        if (raw == cProfNormal) return 2;
        if (raw == cProfSport || raw == cProfRace || raw == 6) return 3;
        if (raw == cProfOffroad) return 4;
        if (raw == cProfEco) return 5;
        if (raw == cProfIndiv) return 7;
        if (raw == cProfOffL2) return 10;
        if (raw == cProfOffL3) return 11;
        if ((cProfOffL4 >= 0 && raw == cProfOffL4)
            || (cProfOffL5 >= 0 && raw == cProfOffL5)
            || (cProfOffL6 >= 0 && raw == cProfOffL6)) {
            return 11;
        }
        return raw;
    }

    private static int normalizeSuspLevel(int raw) {
        if (raw == cSuspNoLvl || raw <= 0) return 0;
        if (raw == cSuspLvl1) return 1;
        if (raw == cSuspLvl2) return 2;
        if (raw == cSuspLvl3) return 3;
        if (raw == cSuspLvl4) return 4;
        if (raw == cSuspLvl5) return 5;
        return (raw >= 1 && raw <= 5) ? raw : 0;
    }

    static int normalizeSuspMove(int raw) {
        if (raw == cSuspStLift) return 1;
        if (raw == cSuspStSink) return 2;
        if (raw == cSuspStHold) return 3;
        if (raw == cSuspStInactive) return 0;
        return 0;
    }

    /**
     * 对照原厂 OffroadDisplayPitchAngleController.convertCurrentPitchAngle：
     * CAN/DSI TADCurrentPitchAngle 遵循 ISO 8855（下坡为正、上坡为负），
     * 入口统一取反为车头上仰/上坡为正，且规避 -0.0f。
     */
    static float normalizePitch(float rawDeg) {
        if (Float.isNaN(rawDeg) || rawDeg < -60f || rawDeg > 60f) return Float.NaN;
        return (rawDeg == 0f) ? 0f : -rawDeg;
    }

    /** RDK 胎压状态告警判定：2/3/4=低压/漏气/爆胎，21=高温(OVER_TEMPERATURE)，22=过高(OVER_PRESSURE)。 */
    static boolean isTireStateWarning(int st) {
        return (st >= 2 && st <= 4) || st == 21 || st == 22;
    }

    private static void ensureSlots() {
        if (sDrv == null) {
            sDrv = new Slot(
                new String[] { "org.dsi.ifc.cardrivingcharacteristics.DSICarDrivingCharacteristics" },
                new String[] { "org.dsi.ifc.cardrivingcharacteristics.DSICarDrivingCharacteristicsListener" },
                new String[] {
                    "ATTR_TADVIEWOPTIONS", "ATTR_TADCURRENTROLLANGLE", "ATTR_TADCURRENTPITCHANGLE",
                    "ATTR_CHARISMAVIEWOPTIONS", "ATTR_CHARISMAACTIVEPROFILE",
                    "ATTR_SUSPENSIONCONTROLVIEWOPTIONS", "ATTR_SUSPENSIONCONTROLCURRENTLEVEL",
                    "ATTR_SUSPENSIONCONTROLTARGETLEVEL", "ATTR_SUSPENSIONCONTROLVEHICLESTATUS",
                    "ATTR_SUSPENSIONCONTROLLIFTMODE", "ATTR_SUSPENSIONCONTROLLOADINGMODE",
                    "ATTR_SUSPENSIONCONTROLHEIGHTINFO"
                },
                new int[] { -1, 22, 23, -1, -1, -1, -1, -1, -1, -1, -1, -1 },
                new DrvHandler(),
                false
            );
        }
        if (sComf == null) {
            sComf = new Slot(
                new String[] {
                    "de.vw.mib.dsi.carcomfort.DSICarComfort",
                    "org.dsi.ifc.carcomfort.DSICarComfort"
                },
                new String[] {
                    "de.vw.mib.dsi.carcomfort.DSICarComfortListener",
                    "org.dsi.ifc.carcomfort.DSICarComfortListener"
                },
                new String[] { "ATTR_RDKTIREDISPLAY" },
                new int[] { 37 },
                new ComfHandler(),
                false
            );
        }
        if (sNav == null) {
            // MH2p 存在 de.vw.mib.dsi.nav.DSIPositionInformation 时，严禁回退到空壳桩 org.dsi.ifc.navigation.DSINavigation
            sNav = new Slot(
                new String[] {
                    "de.vw.mib.dsi.nav.DSIPositionInformation",
                    "org.dsi.ifc.nav.DSIPositionInformation",
                    "org.dsi.ifc.navigation.DSINavigation"
                },
                new String[] {
                    "de.vw.mib.dsi.nav.DSIPositionInformationListener",
                    "org.dsi.ifc.nav.DSIPositionInformationListener",
                    "org.dsi.ifc.navigation.DSINavigationListener"
                },
                new String[] { "ATTR_SOPOSPOSITION" },
                new int[] { 1 },
                new NavHandler(),
                true
            );
        }
        if (sVsOpt == null) {
            sVsOpt = new Slot(
                new String[] { "org.dsi.ifc.carvehiclestates.DSICarVehicleStates" },
                new String[] { "org.dsi.ifc.carvehiclestates.DSICarVehicleStatesListener" },
                new String[] { "ATTR_DYNAMICVEHICLEINFOHIGHFREQUENTVIEWOPTIONS" },
                new int[] { 12 },
                new VsOptHandler(),
                false
            );
        }
        if (sGen == null) {
            sGen = new Slot(
                new String[] { "org.dsi.ifc.generalvehiclestates.DSIGeneralVehicleStates" },
                new String[] { "org.dsi.ifc.generalvehiclestates.DSIGeneralVehicleStatesListener" },
                new String[] { "ATTR_DISPLAYDAYNIGHTDESIGN" },
                new int[] { -1 },
                new GenHandler(),
                false
            );
        }
    }

    /** 将大众 RDK 原始整数压力值按 DSI CarConstants 单位换算为 bar（过滤哨兵无效值 0/254/255/65535）。 */
    static float toBar(int raw, int unit) {
        if (raw <= 0 || raw == 254 || raw == 255 || raw >= 6000) return Float.NaN;
        float bar;
        if (unit == 1) {
            float psi = raw * 0.5f;
            bar = psi * 0.0689476f;
        } else if (unit == 2) {
            if (raw > 800) bar = raw / 1000.0f;
            else if (raw >= 80) bar = raw / 100.0f;
            else bar = raw / 10.0f;
        } else {
            bar = raw >= 80 ? (raw / 100.0f) : (raw / 10.0f);
        }
        if (Float.isNaN(bar) || bar < 0.5f || bar > 5.5f) return Float.NaN;
        return bar;
    }

    private static final class Slot {
        final String[] svcNames, lsnNames;
        final String[] attrNames;
        final int[] fallbackAttrs;
        final InvocationHandler handler;
        final boolean lockPrimaryIfClassExists;
        String activeSvcName;
        Class svcCls;
        Object svc;
        Method mSet, mClear;
        DSIListener proxy;
        int[] attrs;
        boolean on;
        boolean failLogged;

        Slot(String[] svcNames, String[] lsnNames, String[] attrNames, int[] fallbackAttrs,
             InvocationHandler handler, boolean lockPrimaryIfClassExists) {
            this.svcNames = svcNames;
            this.lsnNames = lsnNames;
            this.attrNames = attrNames;
            this.fallbackAttrs = fallbackAttrs;
            this.handler = handler;
            this.lockPrimaryIfClassExists = lockPrimaryIfClassExists;
        }

        private boolean hasMh2pPosInfoClass() {
            try {
                Class.forName("de.vw.mib.dsi.nav.DSIPositionInformation");
                return true;
            } catch (Throwable t) {
                return false;
            }
        }

        void subscribe() {
            if (on) return;
            Throwable lastErr = null;
            DSIProxy p = null;
            try {
                p = DSIProxyFactory.getDSIProxyAPI().getDSIProxy();
            } catch (Throwable t) {
                return;
            }
            if (p == null) return;

            boolean blockNavFallback = lockPrimaryIfClassExists && hasMh2pPosInfoClass();

            for (int k = 0; k < svcNames.length; k++) {
                String sName = svcNames[k];
                String lName = lsnNames[k];
                // 根治 MH2p 存在 de.vw.mib.dsi.nav.DSIPositionInformation 时跌落绑定空壳桩 DSINavigation
                if (blockNavFallback && sName.indexOf(".navigation.") >= 0) {
                    continue;
                }
                try {
                    Class sc = (svc != null && svcCls != null) ? svcCls : Class.forName(sName);
                    Class lc = Class.forName(lName);
                    Object s = svc;
                    if (s == null) s = p.getService(null, sc);
                    if (s == null) continue;
                    int[] a = attrs;
                    if (a == null) {
                        int[] tmp = new int[attrNames.length];
                        int n = 0;
                        for (int i = 0; i < attrNames.length; i++) {
                            int id = Reflect.resolveIntConst(sc, attrNames[i], -1);
                            if (id <= 0 && "ATTR_SOPOSPOSITION".equals(attrNames[i])) {
                                id = (sName.indexOf(".navigation.") >= 0) ? 28 : 1;
                            }
                            for (int j = 0; j < svcNames.length && id <= 0; j++) {
                                if (j == k) continue;
                                if (blockNavFallback && svcNames[j].indexOf(".navigation.") >= 0) continue;
                                try {
                                    id = Reflect.resolveIntConst(Class.forName(svcNames[j]), attrNames[i], -1);
                                } catch (Throwable t2) {}
                            }
                            if (id <= 0 && i < fallbackAttrs.length && fallbackAttrs[i] > 0) {
                                id = fallbackAttrs[i];
                            }
                            if (id > 0) tmp[n++] = id;
                        }
                        if (n == 0) {
                            if (!failLogged) {
                                failLogged = true;
                                Log.log("extradsi: no attrs for " + sName);
                            }
                            return;
                        }
                        a = new int[n];
                        System.arraycopy(tmp, 0, a, 0, n);
                    }
                    Method ms = mSet != null ? mSet : Reflect.findNotifMethod(sc, "setNotification");
                    Method mc = mClear != null ? mClear : Reflect.findNotifMethod(sc, "clearNotification");
                    if (ms == null) throw new NoSuchMethodException("setNotification on " + sName);
                    DSIListener prx = proxy;
                    if (prx == null) {
                        prx = (DSIListener) Reflect.newProxy(lc, handler);
                    }
                    if (handler instanceof DrvHandler) {
                        resolveDriveConsts(sc);
                    }
                    ms.invoke(s, new Object[] { a, prx });
                    activeSvcName = sName;
                    svcCls = sc;
                    svc = s;
                    attrs = a;
                    mSet = ms;
                    mClear = mc;
                    proxy = prx;
                    on = true;
                    failLogged = false;
                    StringBuffer ab = new StringBuffer();
                    for (int i = 0; i < a.length; i++) {
                        if (i > 0) ab.append(',');
                        ab.append(a[i]);
                    }
                    Log.log("extradsi: subscribed " + sName + " (" + a.length + " attrs: " + ab.toString() + ")");
                    return;
                } catch (Throwable t) {
                    lastErr = t;
                }
            }
            if (lastErr != null && !failLogged) {
                failLogged = true;
                Log.log("extradsi: sub " + svcNames[0] + " waiting/failed: " + lastErr);
            }
        }

        void unsubscribe() {
            if (!on) return;
            try {
                if (svc != null && proxy != null && attrs != null && mClear != null) {
                    mClear.invoke(svc, new Object[] { attrs, proxy });
                }
            } catch (Throwable t) {
                Log.log("extradsi: unsub " + (activeSvcName != null ? activeSvcName : svcNames[0]) + ": " + t);
            }
            on = false;
        }

        /** 先退订并释放旧代理引用，再向 DSIProxy 重新获取服务句柄并补订（解决冷启导航晚就绪吞掉首订）。 */
        void resubscribe() {
            unsubscribe();
            svc = null;
            subscribe();
        }
    }

    private static final class DrvHandler implements InvocationHandler {
        public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
            String name = m.getName();
            if (Reflect.isObjectMethod(name)) {
                return Reflect.handleObjectMethod(proxy, name, args, "vwcn.ExtraDSI.Drv");
            }
            try {
                if (args == null || args.length < 2) return Reflect.defaultReturn(m);
                int valid = (args[args.length - 1] instanceof Number)
                    ? ((Number) args[args.length - 1]).intValue() : 0;
                if (valid != 1) return Reflect.defaultReturn(m);

                if ("updateTADViewOptions".equals(name)) {
                    Object vo = args[0];
                    if (vo != null) {
                        int angleSt = Reflect.readViewOptState(vo, "angleDisplay");
                        Object cfg = Reflect.readMember(vo, "configuration");
                        int rollInst = cfg != null ? Reflect.readFlag(cfg, "rollAngleInstallation") : -1;
                        int pitchInst = cfg != null ? Reflect.readFlag(cfg, "pitchAngleInstallation") : -1;
                        if (cfg != null) {
                            int sw = Reflect.readInt(cfg, "rollAngleStartSoftWarning", -1);
                            int hw = Reflect.readInt(cfg, "rollAngleStartHardWarning", -1);
                            if (sw >= 5 && sw <= 40) rollSoftWarn = sw;
                            if (hw >= 15 && hw <= 55 && hw > rollSoftWarn) rollHardWarn = hw;
                            int psw = Reflect.readInt(cfg, "pitchAngleStartSoftWarning", -1);
                            int phw = Reflect.readInt(cfg, "pitchAngleStartHardWarning", -1);
                            if (psw >= 5 && psw <= 40) pitchSoftWarn = psw;
                            else pitchSoftWarn = rollSoftWarn;
                            if (phw >= 15 && phw <= 55 && phw > pitchSoftWarn) pitchHardWarn = phw;
                            else pitchHardWarn = rollHardWarn;
                        }
                        if (angleSt == 0 || (cfg != null && rollInst == 0 && pitchInst == 0)) {
                            inclineOk = 0;
                            rollDeg = Float.NaN;
                            pitchDeg = Float.NaN;
                        } else if (angleSt == 2 || rollInst == 1 || pitchInst == 1) {
                            inclineOk = 1;
                        }
                        if (!tadVoLogged) {
                            tadVoLogged = true;
                            Log.log("extradsi: tadViewOptions angleDisplay=" + angleSt
                                + " rollInst=" + rollInst + " pitchInst=" + pitchInst
                                + " warn=" + rollSoftWarn + "/" + rollHardWarn
                                + " pwarn=" + pitchSoftWarn + "/" + pitchHardWarn
                                + " -> incok=" + inclineOk);
                        }
                    }
                } else if ("updateTADCurrentRollAngle".equals(name) && args[0] instanceof Number) {
                    if (inclineOk == 0) {
                        rollDeg = Float.NaN;
                    } else {
                        float v = ((Number) args[0]).floatValue();
                        if (!Float.isNaN(v) && v >= -60f && v <= 60f) rollDeg = v;
                        if (!drvLogged) { drvLogged = true; Log.log("extradsi: roll=" + v); }
                    }
                } else if ("updateTADCurrentPitchAngle".equals(name) && args[0] instanceof Number) {
                    if (inclineOk == 0) {
                        pitchDeg = Float.NaN;
                    } else {
                        // 对照原厂 OffroadDisplayPitchAngleController：ISO 8855 下坡为正/上坡为负，入口取反防 -0.0f
                        float v = normalizePitch(((Number) args[0]).floatValue());
                        if (!Float.isNaN(v)) pitchDeg = v;
                    }
                } else if ("updateCharismaActiveProfile".equals(name) && args[0] instanceof Number) {
                    int raw = ((Number) args[0]).intValue();
                    int norm = normalizeDriveProfile(raw);
                    if (norm >= 0) {
                        driveProfileId = norm;
                        offroadActive = (norm == 4 || norm == 10 || norm == 11) ? 1 : 0;
                    }
                } else if ("updateSuspensionControlViewOptions".equals(name)) {
                    Object vo = args[0];
                    if (vo != null) {
                        int stLift = Reflect.readViewOptState(vo, "liftMode");
                        int stAir = Reflect.readViewOptState(vo, "airsuspActiveMode");
                        int stH = Reflect.readViewOptState(vo, "heightInfo");
                        int stLvl = Reflect.readViewOptState(vo, "currentLevel");
                        boolean eq = (stLift == 1 || stLift == 2 || stAir == 1 || stAir == 2
                            || stH == 1 || stH == 2 || stLvl == 1 || stLvl == 2);
                        suspOk = eq ? 1 : 0;
                        if (!suspVoLogged) {
                            suspVoLogged = true;
                            Log.log("extradsi: suspVO lift=" + stLift + " air=" + stAir
                                + " height=" + stH + " lvl=" + stLvl + " -> sok=" + suspOk);
                        }
                    }
                } else if ("updateSuspensionControlCurrentLevel".equals(name) && args[0] instanceof Number) {
                    suspCur = normalizeSuspLevel(((Number) args[0]).intValue());
                } else if ("updateSuspensionControlTargetLevel".equals(name) && args[0] instanceof Number) {
                    suspTgt = normalizeSuspLevel(((Number) args[0]).intValue());
                } else if ("updateSuspensionControlVehicleStatus".equals(name) && args[0] instanceof Number) {
                    suspMove = normalizeSuspMove(((Number) args[0]).intValue());
                } else if ("updateSuspensionControlLiftMode".equals(name)) {
                    suspLift = (args[0] instanceof Boolean)
                        ? ((Boolean) args[0]).booleanValue()
                        : (args[0] instanceof Number && ((Number) args[0]).intValue() != 0);
                } else if ("updateSuspensionControlLoadingMode".equals(name)) {
                    suspLoading = (args[0] instanceof Boolean)
                        ? ((Boolean) args[0]).booleanValue()
                        : (args[0] instanceof Number && ((Number) args[0]).intValue() != 0);
                } else if ("updateSuspensionControlHeightInfo".equals(name) && args[0] != null) {
                    Object hi = args[0];
                    int fl = Reflect.readInt(hi, "frontLeft", -1);
                    int fr = Reflect.readInt(hi, "frontRight", -1);
                    int rl = Reflect.readInt(hi, "rearLeft", -1);
                    int rr = Reflect.readInt(hi, "rearRight", -1);
                    if (fl < 0 && fr < 0 && rl < 0 && rr < 0) {
                        int fa = Reflect.readInt(hi, "frontAxle", -1);
                        int ra = Reflect.readInt(hi, "rearAxle", -1);
                        if (fa >= 0 && fa <= 100 && ra >= 0 && ra <= 100) {
                            fl = fa; fr = fa; rl = ra; rr = ra;
                        }
                    }
                    if (fl >= 0 && fl <= 100 && fr >= 0 && fr <= 100 && rl >= 0 && rl <= 100 && rr >= 0 && rr <= 100) {
                        shFL = fl; shFR = fr; shRL = rl; shRR = rr;
                    }
                }
            } catch (Throwable t) {
            }
            return Reflect.defaultReturn(m);
        }
    }

    private static final class ComfHandler implements InvocationHandler {
        public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
            String name = m.getName();
            if (Reflect.isObjectMethod(name)) {
                return Reflect.handleObjectMethod(proxy, name, args, "vwcn.ExtraDSI.Comf");
            }
            try {
                if ("updateRDKTireDisplay".equals(name) && args != null && args.length >= 2) {
                    int valid = (args[1] instanceof Number) ? ((Number) args[1]).intValue() : 0;
                    Object d = args[0];
                    if (valid != 1 || d == null) return Reflect.defaultReturn(m);

                    int pu = -1, pfl = -1, pfr = -1, prl = -1, prr = -1;
                    Object wp = Reflect.readMember(d, "wheelPressures");
                    if (wp != null) {
                        pu  = Reflect.readInt(wp, "pressureUnit", 0);
                        pfl = Reflect.readInt(wp, "frontLeft", -1);
                        pfr = Reflect.readInt(wp, "frontRight", -1);
                        prl = Reflect.readInt(wp, "rearLeft", -1);
                        prr = Reflect.readInt(wp, "rearRight", -1);
                        tpFL = toBar(pfl, pu);
                        tpFR = toBar(pfr, pu);
                        tpRL = toBar(prl, pu);
                        tpRR = toBar(prr, pu);
                    }

                    Object ws = Reflect.readMember(d, "wheelStates");
                    if (ws != null) {
                        int mask = 0;
                        int s0 = Reflect.readInt(ws, "frontLeft", 0);
                        int s1 = Reflect.readInt(ws, "frontRight", 0);
                        int s2 = Reflect.readInt(ws, "rearLeft", 0);
                        int s3 = Reflect.readInt(ws, "rearRight", 0);
                        if (isTireStateWarning(s0)) mask |= 1;
                        if (isTireStateWarning(s1)) mask |= 2;
                        if (isTireStateWarning(s2)) mask |= 4;
                        if (isTireStateWarning(s3)) mask |= 8;
                        tpWarn = mask;
                    }

                    if (!rdkLogged) {
                        rdkLogged = true;
                        Log.log("extradsi: RDK P(u=" + pu + ":" + pfl + "," + pfr + "," + prl + "," + prr + ")");
                    }
                }
            } catch (Throwable t) {
            }
            return Reflect.defaultReturn(m);
        }
    }

    private static void bindPosFields(Class cls) {
        posFieldsBound = true;
        fPosHeight = Reflect.findField(cls, "height");
        fPosState = Reflect.findField(cls, "state");
        fPosSats = Reflect.findField(cls, "usedSatellites");
        fPosDirAng = Reflect.findField(cls, "directionAngle");
        fPosDirSym = Reflect.findField(cls, "directionSymbolic");
        if (fPosHeight == null) mPosHeight = Reflect.findPublicMethod(cls, "getHeight", null);
        if (fPosState == null) mPosState = Reflect.findPublicMethod(cls, "getState", null);
        if (fPosSats == null) mPosSats = Reflect.findPublicMethod(cls, "getUsedSatellites", null);
        if (fPosDirAng == null) mPosDirAng = Reflect.findPublicMethod(cls, "getDirectionAngle", null);
        if (fPosDirSym == null) mPosDirSym = Reflect.findPublicMethod(cls, "getDirectionSymbolic", null);
    }

    private static int readCachedInt(Object obj, Field f, Method m, int defVal) {
        try {
            if (f != null) {
                Object v = f.get(obj);
                if (v instanceof Number) return ((Number) v).intValue();
            } else if (m != null) {
                Object v = m.invoke(obj, new Object[0]);
                if (v instanceof Number) return ((Number) v).intValue();
            }
        } catch (Throwable ig) {}
        return defVal;
    }

    /**
     * 将原厂 PosPosition.directionAngle（正北相对车头偏角，逆时针航向：正东=270°/正西=90°）
     * 转为标准顺时针真航向 0..359°（0=北, 90=东, 180=南, 270=西），过滤负值与超界哨兵值。
     */
    static int normalizeHeading(int rawDeg) {
        if (rawDeg < 0 || rawDeg > 360) return Integer.MIN_VALUE;
        int norm = rawDeg % 360;
        if (norm < 0) norm += 360;
        return (360 - norm) % 360;
    }

    private static final class NavHandler implements InvocationHandler {
        public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
            String name = m.getName();
            if (Reflect.isObjectMethod(name)) {
                return Reflect.handleObjectMethod(proxy, name, args, "vwcn.ExtraDSI.Nav");
            }
            try {
                if ("updateSoPosPosition".equals(name) && args != null && args.length >= 2) {
                    int valid = (args[1] instanceof Number) ? ((Number) args[1]).intValue() : 0;
                    Object pos = args[0];
                    if (valid != 1 || pos == null) {
                        Altitude.position(0, 0, 0);
                        return Reflect.defaultReturn(m);
                    }
                    navGotData = true;
                    if (!posFieldsBound) bindPosFields(pos.getClass());

                    int h = readCachedInt(pos, fPosHeight, mPosHeight, Integer.MIN_VALUE);
                    int st = readCachedInt(pos, fPosState, mPosState, -1);
                    int sats = readCachedInt(pos, fPosSats, mPosSats, -1);
                    int rawAng = readCachedInt(pos, fPosDirAng, mPosDirAng, Integer.MIN_VALUE);
                    int rawSym = readCachedInt(pos, fPosDirSym, mPosDirSym, Integer.MIN_VALUE);

                    Altitude.position(h, st, sats);
                    // 过滤冷启未定位（state == 0 且无有效卫星）
                    if (st == 0 && sats <= 0) {
                        return Reflect.defaultReturn(m);
                    }
                    int normHdg = normalizeHeading(rawAng);
                    if (normHdg != Integer.MIN_VALUE) {
                        headingDeg = normHdg;
                    }
                    if (rawSym >= 0 && rawSym < 255) {
                        headingSym = rawSym;
                    }
                    if (!navLogged) {
                        navLogged = true;
                        Log.log("extradsi: sopos height=" + h + " state=" + st + " sats=" + sats
                            + " dirAng=" + rawAng + "->hdg=" + headingDeg + " dirSym=" + rawSym);
                    }
                }
            } catch (Throwable t) {
            }
            return Reflect.defaultReturn(m);
        }
    }

    private static final class VsOptHandler implements InvocationHandler {
        public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
            String name = m.getName();
            if (Reflect.isObjectMethod(name)) {
                return Reflect.handleObjectMethod(proxy, name, args, "vwcn.ExtraDSI.VsOpt");
            }
            try {
                if ("updateDynamicVehicleInfoHighFrequentViewOptions".equals(name)
                    && args != null && args.length >= 2) {
                    int valid = (args[1] instanceof Number) ? ((Number) args[1]).intValue() : 0;
                    Object vo = args[0];
                    if (valid != 1 || vo == null) return Reflect.defaultReturn(m);
                    int ps = Reflect.readViewOptState(vo, "currentOutputPower");
                    int ts = Reflect.readViewOptState(vo, "currentTorque");
                    if (ps == 0) pwrOpt = 0;
                    else if (ps == 2) pwrOpt = 1;
                    if (ts == 0) tqOpt = 0;
                    else if (ts == 2) tqOpt = 1;
                    if (!vsOptLogged) {
                        vsOptLogged = true;
                        Log.log("extradsi: hf viewOptions power=" + ps + " torque=" + ts);
                    }
                }
            } catch (Throwable t) {
            }
            return Reflect.defaultReturn(m);
        }
    }

    private static final class GenHandler implements InvocationHandler {
        public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
            String name = m.getName();
            if (Reflect.isObjectMethod(name)) {
                return Reflect.handleObjectMethod(proxy, name, args, "vwcn.ExtraDSI.Gen");
            }
            try {
                if ("updateDisplayDayNightDesign".equals(name) && args != null && args.length >= 2) {
                    int valid = (args[args.length - 1] instanceof Number)
                        ? ((Number) args[args.length - 1]).intValue() : 0;
                    if (valid == 1) {
                        boolean isNight = (args[0] instanceof Boolean)
                            ? ((Boolean) args[0]).booleanValue()
                            : (args[0] instanceof Number && ((Number) args[0]).intValue() != 0);
                        carNight = isNight ? 1 : 0;
                        if (!genLogged) {
                            genLogged = true;
                            Log.log("extradsi: displayDayNightDesign isNight=" + isNight);
                        }
                    }
                }
            } catch (Throwable t) {
            }
            return Reflect.defaultReturn(m);
        }
    }
}
