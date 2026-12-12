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
 *    首帧缓存 PosPosition 字段，导出 GNSS 海拔（altM）与越野罗盘真航向角（headingDeg 0..359, headingSym）；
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
    static volatile int altM = Integer.MIN_VALUE;
    static volatile int headingDeg = Integer.MIN_VALUE;
    static volatile int headingSym = Integer.MIN_VALUE;

    // 高频 ViewOptions 功率/扭矩可用性探测（-1=未知, 0=网关明确不下发, 1=可用）
    static volatile int pwrOpt = -1;
    static volatile int tqOpt = -1;

    private static Slot sDrv, sComf, sNav, sVsOpt;
    private static boolean rdkLogged, drvLogged, tadVoLogged, navLogged, vsOptLogged;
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
    }

    static synchronized void unsubscribeAll() {
        if (sDrv != null) sDrv.unsubscribe();
        if (sComf != null) sComf.unsubscribe();
        if (sNav != null) sNav.unsubscribe();
        if (sVsOpt != null) sVsOpt.unsubscribe();
        navGotData = false;
        lastNavResubMono = 0L;
        navResubAttempts = 0;
    }

    private static void ensureSlots() {
        if (sDrv == null) {
            sDrv = new Slot(
                new String[] { "org.dsi.ifc.cardrivingcharacteristics.DSICarDrivingCharacteristics" },
                new String[] { "org.dsi.ifc.cardrivingcharacteristics.DSICarDrivingCharacteristicsListener" },
                new String[] { "ATTR_TADVIEWOPTIONS", "ATTR_TADCURRENTROLLANGLE", "ATTR_TADCURRENTPITCHANGLE" },
                new int[] { -1, 22, 23 },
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
                        float v = ((Number) args[0]).floatValue();
                        if (!Float.isNaN(v) && v >= -60f && v <= 60f) pitchDeg = v;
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
                        if (s0 >= 2 && s0 <= 4) mask |= 1;
                        if (s1 >= 2 && s1 <= 4) mask |= 2;
                        if (s2 >= 2 && s2 <= 4) mask |= 4;
                        if (s3 >= 2 && s3 <= 4) mask |= 8;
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

    /** 将有效航向角归一化到 0..359（360 -> 0），过滤负值与超界哨兵值。 */
    static int normalizeHeading(int rawDeg) {
        if (rawDeg < 0 || rawDeg > 360) return Integer.MIN_VALUE;
        int deg = rawDeg % 360;
        if (deg < 0) deg += 360;
        return deg;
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
                    if (valid != 1 || pos == null) return Reflect.defaultReturn(m);
                    navGotData = true;
                    if (!posFieldsBound) bindPosFields(pos.getClass());

                    int h = readCachedInt(pos, fPosHeight, mPosHeight, Integer.MIN_VALUE);
                    int st = readCachedInt(pos, fPosState, mPosState, -1);
                    int sats = readCachedInt(pos, fPosSats, mPosSats, -1);
                    int rawAng = readCachedInt(pos, fPosDirAng, mPosDirAng, Integer.MIN_VALUE);
                    int rawSym = readCachedInt(pos, fPosDirSym, mPosDirSym, Integer.MIN_VALUE);

                    // 过滤冷启未定位（state == 0 且无有效卫星）
                    if (st == 0 && sats <= 0) {
                        return Reflect.defaultReturn(m);
                    }
                    if (h >= -500 && h <= 9000) altM = h;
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
}
