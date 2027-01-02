// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Host only. From src/hud-java after build.sh, with JDK 8 on PATH:
// javac -d out/test -cp out/classes:out/stubs test/HudReliabilityTest.java
// java -cp out/test:out/classes:out/stubs vwcn.HudReliabilityTest
package vwcn;

import de.vw.mib.asl.framework.api.dsiproxy.DSIProxy;
import de.vw.mib.asl.framework.api.dsiproxy.DSIProxyFactory;
import de.vw.mib.display.DisplayManagementService;
import de.vw.mib.display.DisplayManagementResponse;
import de.vw.mib.genericevents.Target;
import java.io.File;
import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.List;
import org.dsi.ifc.base.DSIBase;
import org.dsi.ifc.base.DSIListener;
import org.osgi.framework.BundleContext;
import org.osgi.framework.ServiceReference;

// Only shadows the UDP/file transport on the test class path.
final class UdpBridge {
    static String line, command;
    static void sendCmd(String s) { command = s; }
    static boolean isShmPresent() { return true; }
    static boolean sendDash(long n, String value) { line = value; return true; }
    static boolean writeFallbackFile(String path, String value) { throw new AssertionError(path); }
}

public final class HudReliabilityTest implements DisplayManagementService, BundleContext, ServiceReference {
    public static final class Speed {
        public int speedValueState = 1;
        public float speedValue;
    }
    public static final class High {
        public Speed vehicleSpeed = new Speed();
        public Speed realVehicleSpeed = new Speed();
    }
    public static final class Mid {
        public int automaticGearShiftTransMode, blinkingState;
        public boolean highwayBlinkingState;
        public int gearboxOilTemperature = 60;
        public int edsDisplay;
        public boolean espStatusBrakeTemperature01;
        public int espStatusBrakeTemperature02;
    }
    public static final class BcCons {
        public int state = 1;
        public float consumptionValue;
        public int consumptionUnit;
    }
    public static final class BcDist {
        public int distanceValueState = 1;
        public double distanceValue;
    }
    public static final class BcTime {
        public int state = 1;
        public int timeValue;
    }
    public static final class BcGeneral {
        public BcDist distance = new BcDist();
        public Speed speed = new Speed();
        public BcTime timeValue = new BcTime();
    }
    public static final class BcRange {
        public int currentRangeValue;
    }
    public static final class BcRangeWithState {
        public int state = 1;
        public int currentRangeValue;
    }
    public static final class BcTank {
        public int state = 1;
        public int tankLevelValue;
    }
    public static final class ViewOptState {
        public int state;
        public ViewOptState(int s) { state = s; }
    }
    public static final class TadCfg {
        public int rollAngleInstallation = 1;
        public int pitchAngleInstallation = 1;
        public int rollAngleStartSoftWarning = 22;
        public int rollAngleStartHardWarning = 38;
        public int pitchAngleStartSoftWarning = -1;
        public int pitchAngleStartHardWarning = -1;
    }
    public static final class TadVo {
        public ViewOptState angleDisplay = new ViewOptState(2);
        public TadCfg configuration = new TadCfg();
    }
    public static final class WheelStates {
        public int frontLeft, frontRight, rearLeft, rearRight;
    }
    public static final class RdkDisplay {
        public WheelStates wheelStates = new WheelStates();
    }
    public static final class FakePos {
        public int height = 100;
        public int state = 2;
        public int usedSatellites = 8;
        public int directionAngle;
        public int directionSymbolic;
    }
    public interface FakeExtraCb {
        void updateTADViewOptions(Object vo, int valid);
        void updateTADCurrentPitchAngle(float v, int valid);
        void updateCharismaActiveProfile(int raw, int valid);
        void updateRDKTireDisplay(Object d, int valid);
        void updateSoPosPosition(Object pos, int valid);
    }
    public interface FakeKoCb {
        void updateBCCurrentConsumption1(Object o, int valid);
        void updateBCShortTermAverageConsumption1(Object o, int valid);
        void updateBCShortTermGeneral(Object o, int valid);
        void updateBCCurrentRange1(Object o, int valid);
        void updateBCTotalDistance(Object o, int valid);
        void updateBCTankLevel1(Object o, int valid);
    }
    public static final class Popup {}
    public static final class Parking {
        public boolean plaSystemState = true;
        public boolean pdcSystemState = true;
    }

    private static int opens, closes, popups, shows, lastDisplay, assertions;
    private static boolean takeoverInPopup;
    private static Runnable onShowDisplayablesHook;
    private static Runnable onSetUpdateRateHook;
    private static final High high = new High();
    private static final Mid mid = new Mid();
    private static final HudReliabilityTest fake = new HudReliabilityTest();
    private static Dash dash;

    public void setter(boolean on) { if (on) opens++; else closes++; }
    public void popup(Popup p) throws Exception {
        popups++;
        if (takeoverInPopup) {
            lever(2, 0);
            throw new Exception("reverse during popup");
        }
    }
    public void updatePDCPLASystemState(Parking state, int valid) {}
    public ServiceReference getServiceReference(String key) { return this; }
    public Object getService(ServiceReference ref) { return this; }
    public boolean ungetService(ServiceReference ref) { return true; }
    public void setUpdateRate(int id, int rate, DisplayManagementResponse response) {
        Runnable hook = onSetUpdateRateHook;
        if (hook != null) {
            onSetUpdateRateHook = null;
            hook.run();
        }
    }
    public void showDisplayables(int id, int[] ids) {
        check(id == 4, "only cluster allowed");
        shows++;
        lastDisplay = ids[0];
        Runnable hook = onShowDisplayablesHook;
        if (hook != null) {
            onShowDisplayablesHook = null;
            hook.run();
        }
    }
    private static void check(boolean b, String s) {
        assertions++;
        if (!b) throw new AssertionError(s);
    }
    private static Field field(Class<?> cls, String key) throws Exception {
        Field f = cls.getDeclaredField(key);
        f.setAccessible(true);
        return f;
    }
    private static void set(String name, Object value) throws Exception {
        field(TurnAssist360.class, name).set(null, value);
    }
    private static Object get(String name) throws Exception {
        return field(TurnAssist360.class, name).get(null);
    }
    private static void signal(String name, Object value, int valid) throws Exception {
        Method m = Dash.class.getDeclaredMethod(name, Object.class, int.class);
        m.setAccessible(true);
        m.invoke(dash, value, valid);
    }
    private static void speed(float v) throws Exception {
        high.vehicleSpeed.speedValue = v;
        signal("onHf", high, 1);
    }
    private static void lever(int gear, int blink) throws Exception {
        mid.automaticGearShiftTransMode = gear;
        mid.blinkingState = blink;
        signal("onMf", mid, 1);
    }
    private static boolean contains(String s) {
        Dash.tick100ms(MonoTick.nowMs());
        return UdpBridge.line.contains(" " + s);
    }
    private static void tick(int ticks) {
        for (int i = 0; i < ticks; i++) {
            MonoTick.ticks++;
            TurnAssist360.tick100ms(MonoTick.nowMs());
        }
    }
    private static void telemetry() throws Exception {
        field(Dash.class, "subscribed").set(dash, true);
        speed(0);
        lever(4, 0);
        check(contains("spd=0.0") && contains("gm=4"), "zero is a valid sample");
        for (int i = 0; i < 60; i++) {
            MonoTick.ticks += 3;
            speed(0);
            check(contains("spd=0.0") && contains("gm=4"), "unchanged valid callbacks renew speed only");
        }
        MonoTick.ticks += Dash.SPEED_TTL_MS / 100L;
        check(!contains("spd=") && !contains("rspd=") && contains("gm=4"), "HF gap, MF is change-only");
        speed(38);
        check(contains("spd=38.0"), "recovery");
        signal("onHf", high, 0);
        check(!contains("spd=") && !contains("rspd="), "explicit invalid");
        high.vehicleSpeed.speedValueState = 0;
        speed(0);
        check(!contains("spd="), "invalid nested value");
        high.vehicleSpeed.speedValueState = 1;
        for (float v : new float[] { -1, 4093, Float.NaN, Float.POSITIVE_INFINITY }) {
            speed(v);
            check(!contains("spd="), "out of range");
        }
        speed(3);
        signal("onMf", null, 0);
        check(!contains("gm=") && !contains("gc=") && contains("spd=3.0"), "invalid gear");
        lever(99, 1);
        check(!contains("gm="), "invalid lever");
        lever(4, 1);
        MonoTick.ticks += 25;
        tick(2);
        check((Integer)get("pendingReq") == 0, "expired speed cannot arm");
    }
    private static void queueTurn() throws Exception {
        lever(1, 0);
        set("cfgEnabled", true);
        set("plaActive", false);
        set("pdcActive", false);
        set("vpsActive", false);
        set("radarEnabled", false);
        speed(3);
        lever(4, 1);
        tick(2);
        check((Integer)get("pendingReq") == 1, "turn queued");
    }
    private static void cancelTurn() throws Throwable {
        for (String event : new String[] {"R","P","N","unknown","PLA","speed","wheel","invalid","disabled","late"}) {
            queueTurn();
            if (event.equals("R")) lever(2, 0);
            if (event.equals("P")) lever(1, 0);
            if (event.equals("N")) lever(3, 0);
            if (event.equals("unknown")) signal("onMf", null, 0);
            if (event.equals("PLA")) {
                Method m = HudReliabilityTest.class.getMethod("updatePDCPLASystemState", Parking.class, int.class);
                ((TurnAssist360)get("INSTANCE")).invoke(null, m, new Object[] { new Parking(), 1 });
            }
            if (event.equals("speed")) speed(30);
            if (event.equals("wheel")) {
                high.realVehicleSpeed.speedValue = 15.5f;
                speed(15);
                high.realVehicleSpeed.speedValue = 0f;
                check(Dash.currentSpeed() > 15f, "wheel speed vetoes turn");
            }
            if (event.equals("invalid")) signal("onHf", null, 0);
            if (event.equals("disabled")) set("cfgEnabled", false);
            if (event.equals("late")) MonoTick.ticks += 21;
            TurnAssist360.executePendingAction();
            check(opens == 0 && closes == 0 && !(Boolean)get("ownedByUs"), event);
        }
    }
    private static void radar() throws Exception {
        queueTurn();
        TurnAssist360.executePendingAction();
        check(opens == 1, "normal opening");
        set("radarEnabled", true);
        set("pdcAvailable", true);
        set("pdcActive", true);
        set("popupOpsOnlyActive", true);
        set("acousticParkingActive", true);
        ((int[])get("frontLvl"))[0] = 3;
        lever(4, 0);
        tick(15);
        check(!(Boolean)get("radarManualDismissLock"), "OPS alone is not a dismissed video");
        check((Integer)get("pendingReq") == 4, "fresh radar upgrade");
        TurnAssist360.executePendingAction();
        check(popups == 1, "real popup request");
        speed(2);
        tick(8);
        check((Integer)get("pendingReq") == 5, "delayed fallback queued");
        set("acousticParkingActive", false);
        TurnAssist360.executePendingAction();
        check(opens == 1, "cancel fallback after sound clears");
        set("acousticParkingActive", true);
        tick(2);
        takeoverInPopup = true;
        TurnAssist360.executePendingAction();
        check(popups == 2 && opens == 1 && closes == 0, "no direct fallback after reverse");
    }
    private static void display() throws Exception {
        set("pdcActive", false);
        Rebind.bctx = fake;
        Rebind.streamHold = new int[] {58,33};
        Method toggle = Rebind.class.getDeclaredMethod("applyToggle");
        toggle.setAccessible(true);
        lever(2, 0);
        toggle.invoke(null);
        check(Rebind.toggleRequested && !Rebind.userNative && shows == 0, "defer explicit toggle");
        signal("onMf", null, 0);
        check(Rebind.isDisplay4Protected(), "no unprotect on missing gear");
        Rebind.rebind("58");
        lever(4, 0);
        set("plaActive", true);
        Rebind.rebind("33");
        check(!Rebind.resumeDisplay() && shows == 0, "yield to PLA");
        set("plaActive", false);
        check(Rebind.resumeDisplay() && shows == 1 && lastDisplay == 33, "latest display only");
        check(!Rebind.resumeDisplay() && shows == 1 && !Rebind.toggleRequested, "no repeat");
    }
    public int clamp15, clamp50;
    private int disables;
    public void updateClampSignal(Object sample, int valid) {}
    public void updateEAStartStop(boolean enabled, int valid) {}
    public void disable(boolean enabled) {
        check(!enabled && clamp15 == 1 && clamp50 == 0, "only disable after cranking");
        disables++;
    }

    private void clamp(int ignition, int starter) throws Throwable {
        clamp15 = ignition;
        clamp50 = starter;
        AutoStartStop handler = (AutoStartStop)field(AutoStartStop.class, "INSTANCE").get(null);
        handler.invoke(null, getClass().getMethod("updateClampSignal", Object.class, int.class),
                new Object[]{this, 1});
    }

    private void eco(boolean enabled) throws Throwable {
        AutoStartStop handler = (AutoStartStop)field(AutoStartStop.class, "INSTANCE").get(null);
        handler.invoke(null, getClass().getMethod("updateEAStartStop", boolean.class, int.class),
                new Object[]{enabled, 1});
    }

    private void pollEco(int periods) throws Exception {
        Method m = AutoStartStop.class.getDeclaredMethod("stepStateMachine", long.class);
        m.setAccessible(true);
        for (int i = 0; i < periods; i++) {
            MonoTick.ticks += 5;
            m.invoke(null, MonoTick.nowMs());
        }
    }

    private void ignitionCycles() throws Throwable {
        Class<?> c = AutoStartStop.class;
        field(c, "svcObj").set(null, this);
        field(c, "mSetEAStartStop").set(null, getClass().getMethod("disable", boolean.class));
        field(c, "cfgEnabled").set(null, true);
        AutoStartStop.ssOk = 1;
        clamp(0, 0); clamp(1, 0); eco(false); pollEco(30);
        check(disables == 0, "initially off with ignition on");
        clamp(1, 1); clamp(1, 0); eco(true); pollEco(4);
        check(disables == 1, "delayed engine start after early off sample");
        eco(false); eco(true); pollEco(12);
        clamp(1, 1); clamp(1, 0); pollEco(12);
        check(disables == 1, "manual re-enable and traffic stop are respected");
        clamp(0, 0); clamp(0, 0); clamp(1, 1); eco(true); pollEco(10);
        check(disables == 1, "no send while cranking");
        clamp(1, 0); pollEco(4);
        check(disables == 2, "short stop and restart with early enabled callback");
        pollEco(20);
        check(disables == 3, "only one retry when no acknowledgement");
        clamp(0, 0); clamp(1, 0); eco(true); pollEco(1); eco(false); pollEco(12);
        clamp(1, 1); clamp(1, 0); eco(true); pollEco(12);
        check(disables == 3, "manual off before first crank cannot trigger a second automation");
        field(c, "cfgEnabled").set(null, false);
        clamp(0, 0); clamp(1, 0); eco(true); pollEco(20);
        check(disables == 3, "disabled setting");
    }

    private static void guidance() throws Exception {
        Bridge b = new Bridge();
        Method accept = Bridge.class.getDeclaredMethod("acceptState", String.class, long.class, float.class);
        accept.setAccessible(true);
        Field active = field(Bridge.class, "active");
        String nav = "session_active:b:true\nroute_state:n:1\nsource_supports_rg:n:1\n"
            + "slot_count:n:1\ncurrent_slot:n:0\nslot_0_type:n:1\ndist_to_maneuver:n:450\n";
        for (float speed : new float[]{0f, Float.NaN, 3f, 60f}) {
            for (int i = 0; i < 100; i++) {
                MonoTick.ticks += 3;
                accept.invoke(b, nav, MonoTick.nowMs(), speed);
            }
            check(active.getBoolean(b), "keep HUD through stops, unknown speed and short motion");
        }
        MonoTick.ticks += 40;
        accept.invoke(b, nav, MonoTick.nowMs(), 60f);
        check(active.getBoolean(b), "poll gap is not evidence of motion");
        for (int i = 0; i < 100; i++) {
            MonoTick.ticks += 3;
            accept.invoke(b, nav, MonoTick.nowMs(), 60f);
        }
        check(!active.getBoolean(b), "frozen guidance must be cleared");
        MonoTick.ticks += 3;
        accept.invoke(b, nav, MonoTick.nowMs(), 0f);
        check(!active.getBoolean(b), "a stop cannot resurrect a stale turn");
        Rebind.userNative = true;
        Rebind.toggleRequested = false;
        for (int i = 1; i <= 160; i++) {
            MonoTick.ticks += 3;
            accept.invoke(b, nav.replace("450", Integer.toString(450 - i)), MonoTick.nowMs(), 60f);
            check(active.getBoolean(b), "changing distance keeps the same maneuver alive");
        }
        check(!Rebind.toggleRequested, "recovered guidance must not take the map back");
        Rebind.userNative = false;
        for (int i = 0; i < 5; i++) accept.invoke(b, nav.replace("true", "false"), MonoTick.nowMs(), 0f);
        check(!active.getBoolean(b), "route ended");
    }

    private static InvocationHandler newInnerHandler(Class<?> outer, String simpleName, Object enclosing) throws Exception {
        Class<?> c = Class.forName(outer.getName() + "$" + simpleName);
        Constructor<?> ctor = enclosing == null ? c.getDeclaredConstructor() : c.getDeclaredConstructor(outer);
        ctor.setAccessible(true);
        return (InvocationHandler) (enclosing == null ? ctor.newInstance() : ctor.newInstance(enclosing));
    }

    private static void extraDsiProtocol() throws Throwable {
        // [A-P0-1] 俯仰角取反与 -0.0f 防护
        check(ExtraDSI.normalizePitch(12.5f) == -12.5f, "downhill positive -> negative");
        check(ExtraDSI.normalizePitch(-8.5f) == 8.5f, "uphill negative -> positive");
        check(Float.floatToIntBits(ExtraDSI.normalizePitch(0.0f)) == 0, "0.0f stays +0.0f");
        check(Float.floatToIntBits(ExtraDSI.normalizePitch(-0.0f)) == 0, "-0.0f becomes +0.0f");
        check(Float.isNaN(ExtraDSI.normalizePitch(61.0f)), "pitch > 60 rejected");
        check(Float.isNaN(ExtraDSI.normalizePitch(-61.0f)), "pitch < -60 rejected");
        check(Float.isNaN(ExtraDSI.normalizePitch(Float.NaN)), "pitch NaN rejected");

        // [A-P0-2] 罗盘航向角 360-x 逆时针转标准顺时针真航向
        check(ExtraDSI.normalizeHeading(0) == 0, "N=0");
        check(ExtraDSI.normalizeHeading(360) == 0, "360->0");
        check(ExtraDSI.normalizeHeading(270) == 90, "OEM 270 -> true East 90");
        check(ExtraDSI.normalizeHeading(90) == 270, "OEM 90 -> true West 270");
        check(ExtraDSI.normalizeHeading(180) == 180, "S=180");
        check(ExtraDSI.normalizeHeading(315) == 45, "OEM 315 -> NE 45");
        check(ExtraDSI.normalizeHeading(45) == 315, "OEM 45 -> NW 315");
        check(ExtraDSI.normalizeHeading(1) == 359, "1->359");
        check(ExtraDSI.normalizeHeading(359) == 1, "359->1");
        check(ExtraDSI.normalizeHeading(-1) == Integer.MIN_VALUE, "neg rejected");
        check(ExtraDSI.normalizeHeading(-90) == Integer.MIN_VALUE, "-90 rejected");
        check(ExtraDSI.normalizeHeading(361) == Integer.MIN_VALUE, "361 rejected");
        check(ExtraDSI.normalizeHeading(Integer.MIN_VALUE) == Integer.MIN_VALUE, "MIN rejected");

        // [O-8] 空悬 Lift=2/Sink=1、驾驶模式 255/RACE=6、胎压 21/22、pitch 独立警告阈值
        check(ExtraDSI.normalizeSuspMove(2) == 1, "LIFT=2 -> smov=1");
        check(ExtraDSI.normalizeSuspMove(1) == 2, "SINK=1 -> smov=2");
        check(ExtraDSI.normalizeSuspMove(3) == 3, "HOLD=3 -> smov=3");
        check(ExtraDSI.normalizeSuspMove(0) == 0, "INACTIVE=0 -> smov=0");
        check(ExtraDSI.normalizeDriveProfile(255) == -1, "NOPROFILE_INIT 255 filtered");
        check(ExtraDSI.normalizeDriveProfile(6) == 3, "RACE 6 normalized to sport 3");
        check(ExtraDSI.normalizeDriveProfile(4) == 4, "offroad stays 4");
        check(ExtraDSI.isTireStateWarning(2) && ExtraDSI.isTireStateWarning(4), "low pressure warn");
        check(ExtraDSI.isTireStateWarning(21) && ExtraDSI.isTireStateWarning(22), "overtemp/overpressure warn");
        check(!ExtraDSI.isTireStateWarning(0) && !ExtraDSI.isTireStateWarning(1), "normal tire no warn");

        // 端到端回调测试 DrvHandler / ComfHandler / NavHandler
        InvocationHandler drv = newInnerHandler(ExtraDSI.class, "DrvHandler", null);
        Method mTadVo = FakeExtraCb.class.getMethod("updateTADViewOptions", Object.class, int.class);
        Method mPitch = FakeExtraCb.class.getMethod("updateTADCurrentPitchAngle", float.class, int.class);
        Method mProf = FakeExtraCb.class.getMethod("updateCharismaActiveProfile", int.class, int.class);
        TadVo vo = new TadVo();
        drv.invoke(null, mTadVo, new Object[] { vo, new Integer(1) });
        check(ExtraDSI.rollSoftWarn == 22 && ExtraDSI.rollHardWarn == 38, "roll warn read");
        check(ExtraDSI.pitchSoftWarn == 22 && ExtraDSI.pitchHardWarn == 38, "pitch warn fallback to roll");
        vo.configuration.pitchAngleStartSoftWarning = 18;
        vo.configuration.pitchAngleStartHardWarning = 30;
        drv.invoke(null, mTadVo, new Object[] { vo, new Integer(1) });
        check(ExtraDSI.pitchSoftWarn == 18 && ExtraDSI.pitchHardWarn == 30, "independent pitch warn");

        drv.invoke(null, mPitch, new Object[] { new Float(10.0f), new Integer(1) });
        check(ExtraDSI.pitchDeg == -10.0f, "handler negates downhill pitch");
        drv.invoke(null, mPitch, new Object[] { new Float(-7.5f), new Integer(1) });
        check(ExtraDSI.pitchDeg == 7.5f, "handler negates uphill pitch");

        ExtraDSI.driveProfileId = -1;
        drv.invoke(null, mProf, new Object[] { new Integer(255), new Integer(1) });
        check(ExtraDSI.driveProfileId == -1, "255 ignored");
        drv.invoke(null, mProf, new Object[] { new Integer(6), new Integer(1) });
        check(ExtraDSI.driveProfileId == 3 && ExtraDSI.offroadActive == 0, "RACE=6 -> sport 3");

        InvocationHandler comf = newInnerHandler(ExtraDSI.class, "ComfHandler", null);
        Method mRdk = FakeExtraCb.class.getMethod("updateRDKTireDisplay", Object.class, int.class);
        RdkDisplay rdk = new RdkDisplay();
        rdk.wheelStates.frontLeft = 21;
        rdk.wheelStates.rearRight = 22;
        comf.invoke(null, mRdk, new Object[] { rdk, new Integer(1) });
        check(ExtraDSI.tpWarn == (1 | 8), "tpWarn includes 21/22");

        InvocationHandler nav = newInnerHandler(ExtraDSI.class, "NavHandler", null);
        Method mPos = FakeExtraCb.class.getMethod("updateSoPosPosition", Object.class, int.class);
        FakePos pos = new FakePos();
        pos.directionAngle = 270;
        nav.invoke(null, mPos, new Object[] { pos, new Integer(1) });
        check(ExtraDSI.headingDeg == 90, "NavHandler converts 270 -> 90 East");
    }

    private static void dashEnumsAndSentinels() throws Throwable {
        field(Dash.class, "subscribed").set(dash, true);
        // [A-P1-1] EDS & 刹车温度枚举单元测试
        check(!Dash.isEdsActive(0) && !Dash.isEdsActive(1) && !Dash.isEdsActive(6), "EDS 0/1/6 inactive");
        check(Dash.isEdsActive(2) && Dash.isEdsActive(3) && Dash.isEdsActive(4) && Dash.isEdsActive(5), "EDS 2..5 active");
        check(!Dash.isBrakeOverheat(0, 0) && !Dash.isBrakeOverheat(0, 1) && !Dash.isBrakeOverheat(0, 2)
            && !Dash.isBrakeOverheat(0, 5) && !Dash.isBrakeOverheat(0, 7), "brake cold/warm/wet not hot");
        check(Dash.isBrakeOverheat(1, 0) && Dash.isBrakeOverheat(0, 3) && Dash.isBrakeOverheat(0, 4), "brake hot");

        // 端到端 onMf：EDS=1(NOTACTIVE) + brk2=1(COLD)/2(WARM)/5(WET) 不得置位，gbt < -40 过滤
        mid.edsDisplay = 1;
        mid.espStatusBrakeTemperature01 = false;
        mid.espStatusBrakeTemperature02 = 1;
        mid.gearboxOilTemperature = -3276;
        lever(4, 0);
        check((dash.cidFlags & (1 << 4)) == 0 && (dash.cidFlags & (1 << 6)) == 0, "eds=1 & brk2=1 no false alarm");
        check(!contains("gbt="), "gbt=-3276 filtered");

        mid.espStatusBrakeTemperature02 = 2;
        mid.gearboxOilTemperature = -41;
        lever(4, 0);
        check((dash.cidFlags & (1 << 6)) == 0 && !contains("gbt="), "brk2=2 & gbt=-41 filtered");

        mid.espStatusBrakeTemperature02 = 5;
        mid.gearboxOilTemperature = 255;
        lever(4, 0);
        check((dash.cidFlags & (1 << 6)) == 0 && !contains("gbt="), "brk2=5 & gbt=255 filtered");

        mid.edsDisplay = 2;
        mid.espStatusBrakeTemperature02 = 3;
        mid.gearboxOilTemperature = 84;
        lever(4, 0);
        check((dash.cidFlags & (1 << 4)) != 0 && (dash.cidFlags & (1 << 6)) != 0, "eds=2 & brk2=3 active");
        check(contains("gbt=84"), "valid gbt=84 emitted");
        mid.edsDisplay = 0;
        mid.espStatusBrakeTemperature02 = 0;

        // [A-P1-14] CarBC 哨兵与 state==1 过滤
        InvocationHandler ko = newInnerHandler(Dash.class, "KoHandler", dash);
        Method mCurCons = FakeKoCb.class.getMethod("updateBCCurrentConsumption1", Object.class, int.class);
        Method mAvgCons = FakeKoCb.class.getMethod("updateBCShortTermAverageConsumption1", Object.class, int.class);
        Method mGen = FakeKoCb.class.getMethod("updateBCShortTermGeneral", Object.class, int.class);
        Method mRng = FakeKoCb.class.getMethod("updateBCCurrentRange1", Object.class, int.class);
        Method mOdo = FakeKoCb.class.getMethod("updateBCTotalDistance", Object.class, int.class);
        Method mTank = FakeKoCb.class.getMethod("updateBCTankLevel1", Object.class, int.class);

        BcCons cc = new BcCons();
        cc.state = 0; cc.consumptionValue = 8.5f;
        ko.invoke(null, mCurCons, new Object[] { cc, new Integer(1) });
        check(!contains("cv="), "current cons state=0 filtered");
        cc.state = 1;
        ko.invoke(null, mCurCons, new Object[] { cc, new Integer(1) });
        check(contains("cv=8.5"), "current cons state=1 valid");

        BcCons ac = new BcCons();
        ac.state = 0; ac.consumptionValue = 9.2f;
        ko.invoke(null, mAvgCons, new Object[] { ac, new Integer(1) });
        check(!contains("ca="), "avg cons state=0 filtered");
        ac.state = 1; ac.consumptionValue = 3276.7f;
        ko.invoke(null, mAvgCons, new Object[] { ac, new Integer(1) });
        check(!contains("ca="), "avg cons sentinel 3276.7 filtered");
        ac.consumptionValue = 10.4f;
        ko.invoke(null, mAvgCons, new Object[] { ac, new Integer(1) });
        check(contains("ca=10.4"), "avg cons valid");

        BcGeneral gen = new BcGeneral();
        gen.distance.distanceValueState = 0; gen.distance.distanceValue = 50.0;
        gen.speed.speedValueState = 0; gen.speed.speedValue = 60.0f;
        gen.timeValue.state = 0; gen.timeValue.timeValue = 30;
        ko.invoke(null, mGen, new Object[] { gen, new Integer(1) });
        check(!contains("td=") && !contains("ts=") && !contains("tt="), "general state=0 filtered");
        gen.distance.distanceValueState = 1; gen.distance.distanceValue = 4.294967e8;
        gen.speed.speedValueState = 1; gen.speed.speedValue = 6553.4f;
        gen.timeValue.state = 1; gen.timeValue.timeValue = 65535;
        ko.invoke(null, mGen, new Object[] { gen, new Integer(1) });
        check(!contains("td=") && !contains("ts=") && !contains("tt="), "general sentinels filtered");
        gen.distance.distanceValue = 128.5;
        gen.speed.speedValue = 54.2f;
        gen.timeValue.timeValue = 142;
        ko.invoke(null, mGen, new Object[] { gen, new Integer(1) });
        check(contains("td=128.5") && contains("ts=54.2") && contains("tt=142"), "general valid");

        BcRange rngNoSt = new BcRange();
        rngNoSt.currentRangeValue = 65535;
        ko.invoke(null, mRng, new Object[] { rngNoSt, new Integer(1) });
        check(!contains("rng="), "range 65535 filtered");
        rngNoSt.currentRangeValue = 65532;
        ko.invoke(null, mRng, new Object[] { rngNoSt, new Integer(1) });
        check(!contains("rng="), "range 65532 filtered");
        rngNoSt.currentRangeValue = 480;
        ko.invoke(null, mRng, new Object[] { rngNoSt, new Integer(1) });
        check(contains("rng=480"), "range without state field accepted");
        BcRangeWithState rngSt = new BcRangeWithState();
        rngSt.state = 0; rngSt.currentRangeValue = 480;
        ko.invoke(null, mRng, new Object[] { rngSt, new Integer(1) });
        check(!contains("rng="), "range state=0 filtered");

        BcDist odo = new BcDist();
        odo.distanceValueState = 1; odo.distanceValue = 4.295e8;
        ko.invoke(null, mOdo, new Object[] { odo, new Integer(1) });
        check(!contains("odo="), "odo sentinel filtered");
        odo.distanceValue = 12345.6;
        ko.invoke(null, mOdo, new Object[] { odo, new Integer(1) });
        check(contains("odo=12345.6"), "odo valid");

        BcTank tank = new BcTank();
        tank.state = 1; tank.tankLevelValue = 255;
        ko.invoke(null, mTank, new Object[] { tank, new Integer(1) });
        check(!contains("tank="), "tank 255 filtered");
        tank.state = 0; tank.tankLevelValue = 75;
        ko.invoke(null, mTank, new Object[] { tank, new Integer(1) });
        check(!contains("tank="), "tank state=0 filtered");
        tank.state = 1; tank.tankLevelValue = 75;
        ko.invoke(null, mTank, new Object[] { tank, new Integer(1) });
        check(contains("tank=75"), "tank valid");
    }

    public interface OilListener extends DSIListener {
        void updateBCOilTemperatureValue(Object temp, int valid);
        void asyncException(int code, String message, int type);
    }
    public static class OilTemp {
        public int state = 1, temperatureUnit;
        public float temperatureValue = 96f;
    }
    public static class OilService implements org.dsi.ifc.base.DSIBase {
        OilListener current, rejected;
        int sets, clears, attr, rejectSet;
        boolean failClear, failSet, synchronous, syncBeforeFailSet, frameOnClear, coldOnClear, wrongRegistration;
        OilService sameAs;
        public void setNotification(int[] ids, DSIListener listener) {
            sets++;
            if (ids.length != 1 || current != null) wrongRegistration = true;
            attr = ids[0];
            if (sets == rejectSet) {
                rejected = (OilListener)listener;
                throw new IllegalStateException("not ready");
            }
            current = (OilListener)listener;
            if (syncBeforeFailSet) {
                current.updateBCOilTemperatureValue(new OilTemp(), 1);
                throw new IllegalStateException("sync then fail");
            }
            if (failSet) throw new IllegalStateException("partial registration");
            if (synchronous) current.updateBCOilTemperatureValue(new OilTemp(), 1);
        }
        public void clearNotification(int[] ids, DSIListener listener) {
            clears++;
            if (current == null && rejected == listener) throw new IllegalArgumentException("not registered");
            if (ids.length != 1 || ids[0] != attr || listener != current) wrongRegistration = true;
            if (frameOnClear) current.updateBCOilTemperatureValue(new OilTemp(), 1);
            if (coldOnClear) {
                OilTemp cold = new OilTemp();
                cold.state = 0;
                cold.temperatureValue = -3276.5f;
                current.updateBCOilTemperatureValue(cold, 1);
            }
            if (failClear) throw new IllegalStateException("busy");
            current = null;
        }
        public boolean equals(Object o) {
            if (this == o) return true;
            if (!(o instanceof OilService)) return false;
            OilService other = (OilService)o;
            return sameAs != null && (sameAs == other || sameAs == other.sameAs);
        }
    }
    public static final class AlternateOilService extends OilService {
        public static final int ATTR_BCOILTEMPERATUREVALUE = 164;
    }

    private static void pollOil(long now) {
        MonoTick.ticks = now / 100L;
        dash.oilSubscription.poll(MonoTick.nowMs());
    }
    private static void oilRecovery() throws Exception {
        OilService svc = new AlternateOilService();
        Method set = OilService.class.getMethod("setNotification", int[].class, DSIListener.class);
        Method clear = OilService.class.getMethod("clearNotification", int[].class, DSIListener.class);
        field(Dash.class, "mKoSet").set(dash, set);
        field(Dash.class, "mKoClear").set(dash, clear);
        Dash.setTestKombi(svc.getClass(), svc);
        Dash.OilSubscription sub = dash.oilSubscription;
        OilTemp temp = new OilTemp();
        try {
            for (int id : Dash.KO_ATTRS) check(id != 64, "oil is not in the bulk subscription");
            long start = MonoTick.nowMs();
            sub.start(OilListener.class, start);
            check(svc.attr == 164 && !contains("oil="), "resolve named attribute and wait for first frame");
            OilListener first = svc.current;
            pollOil(start + 14900);
            check(svc.sets == 1, "no early retry");
            svc.synchronous = true;
            pollOil(start + 15000);
            check(svc.sets == 2 && svc.clears == 1 && contains("oil=96"), "recover missed callback during set");
            first.updateBCOilTemperatureValue(null, 0);
            pollOil(start + 600000);
            check(contains("oil=96") && svc.sets == 2, "ignore stale callbacks and keep steady valid temperature");

            start = MonoTick.nowMs();
            svc.synchronous = false;
            svc.current.updateBCOilTemperatureValue(temp, 0);
            check(!contains("oil=") && contains("tank=75"), "invalid outer status drops oil only");
            temp.state = 0;
            svc.current.updateBCOilTemperatureValue(temp, 1);
            check(!contains("oil="), "invalid inner status rejects numeric oil");
            svc.current.updateBCOilTemperatureValue(new Object(), 1);
            check(!contains("oil="), "missing fields are not valid");
            temp.state = 1;
            for (float bad : new float[]{-3276.5f, Float.NaN, Float.POSITIVE_INFINITY, 301f}) {
                temp.temperatureValue = bad;
                svc.current.updateBCOilTemperatureValue(temp, 1);
                check(!contains("oil="), "invalid oil filtered: " + bad);
            }
            pollOil(start + 15000);
            pollOil(start + 74900);
            check(svc.sets == 3, "renewed budget after valid frame, second retry backs off");
            pollOil(start + 75000);
            pollOil(start + 255000);
            pollOil(start + 900000);
            check(svc.sets == 5 && svc.current != null, "three retries, keep listening after budget exhausted");
            temp.temperatureValue = 102;
            svc.current.updateBCOilTemperatureValue(temp, 1);
            check(contains("oil=102"), "late warm-up after retry budget");
            svc.current.asyncException(1, "error", 64);
            check(!contains("oil="), "oil async error withdraws stale value");
            svc.failClear = true;
            start = MonoTick.nowMs();
            pollOil(start + 15000);
            check(svc.sets == 5 && svc.clears == 5, "failed clear must not stack a new listener");
            svc.failClear = false;
            svc.synchronous = true;
            pollOil(start + 75000);
            check(svc.sets == 6 && contains("oil=96"), "retry after temporary clear failure");
            OilListener old = svc.current;
            sub.stop();
            old.updateBCOilTemperatureValue(temp, 1);
            pollOil(start + 900000);
            check(svc.current == null && !contains("oil="), "stop cancels retries and ignores delayed valid callback");
            check(!svc.wrongRegistration, "clear matching oil subscription only");

            svc = new OilService();
            Dash.setTestKombi(svc.getClass(), svc);
            start = MonoTick.nowMs();
            svc.failSet = true;
            sub.start(OilListener.class, start);
            check(svc.attr == 64 && !contains("oil="), "legacy attribute fallback and failed set");
            svc.failSet = false;
            svc.synchronous = true;
            pollOil(start + 15000);
            check(contains("oil=96") && svc.sets == 2 && !svc.wrongRegistration, "recover from partial set failure");
            sub.stop();

            svc = new OilService();
            Dash.setTestKombi(svc.getClass(), svc);
            svc.rejectSet = 1;
            svc.synchronous = true;
            start = MonoTick.nowMs();
            sub.start(OilListener.class, start);
            pollOil(start + 15000);
            check(svc.sets == 2 && svc.current == svc.rejected && contains("oil=96"),
                "retry rejected first registration even when clear rejects unknown listeners");
            sub.stop();

            svc = new OilService();
            Dash.setTestKombi(svc.getClass(), svc);
            start = MonoTick.nowMs();
            svc.rejectSet = 4;
            sub.start(OilListener.class, start);
            pollOil(start + 15000);
            pollOil(start + 75000);
            pollOil(start + 255000);
            check(svc.sets == 4 && svc.current == null && !contains("oil="), "last set rejected after clearing");
            svc.synchronous = true;
            pollOil(start + 434900);
            check(svc.sets == 4, "back off after final failed set");
            pollOil(start + 435000);
            check(svc.sets == 5 && contains("oil=96") && !svc.wrongRegistration, "recover beyond final failed set");
            sub.stop();

            svc = new OilService();
            Dash.setTestKombi(svc.getClass(), svc);
            start = MonoTick.nowMs();
            svc.rejectSet = 1;
            sub.start(OilListener.class, start);
            for (int delay : new int[]{15000, 75000, 255000}) {
                svc.rejectSet++;
                pollOil(start + delay);
            }
            check(svc.current == null && svc.sets == 4, "four rejected registrations");
            pollOil(start + 435000);
            pollOil(start + 614900);
            check(svc.sets == 5 && svc.current != null && !contains("oil="), "silent first success keeps slow backoff");
            svc.synchronous = true;
            pollOil(start + 615000);
            check(svc.sets == 6 && contains("oil=96") && !svc.wrongRegistration, "retry silent subscription after repeated failures");
            sub.stop();

            svc = new OilService();
            Dash.setTestKombi(svc.getClass(), svc);
            start = MonoTick.nowMs();
            sub.start(OilListener.class, start);
            svc.failClear = true;
            OilService fresh = new OilService();
            fresh.synchronous = true;
            DSIProxyFactory.testApi = () -> (target, cls) -> cls == OilService.class ? fresh : null;
            pollOil(start + 15000);
            svc.current.updateBCOilTemperatureValue(null, 0);
            check(svc.clears == 1 && fresh.sets == 1 && contains("oil=96"), "replace failed service and ignore its late frame");
            sub.stop();
            check(fresh.clears == 1 && fresh.current == null, "stop clears only the replacement service");
            DSIProxyFactory.testApi = null;

            svc = new OilService();
            Dash.setTestKombi(svc.getClass(), svc);
            start = MonoTick.nowMs();
            sub.start(OilListener.class, start);
            OilListener cold = svc.current;
            temp.state = 0;
            temp.temperatureValue = -3276.5f;
            // 单帧冷车哨兵后静默等待 10 分钟：不无谓拆装重订。
            cold.updateBCOilTemperatureValue(temp, 1);
            pollOil(start + 600000);
            check(svc.sets == 1 && !contains("oil="), "single cold frame silences retries while waiting for warm-up");
            // 冷车后遇 asyncException：精确 15s 重试，连续异常不推迟截止时间。
            long errAt = MonoTick.nowMs();
            cold.asyncException(1, "error", 64);
            pollOil(errAt + 5000);
            cold.asyncException(1, "repeat", 64);
            pollOil(errAt + 14900);
            check(svc.sets == 1 && svc.clears == 0, "no early retry before 15s after cold asyncException");
            svc.failClear = svc.frameOnClear = true;
            pollOil(errAt + 15000);
            check(svc.clears == 1 && svc.current == cold && contains("oil=96"), "retry at 15s and accept first valid frame during failed clear");
            pollOil(errAt + 900000);
            check(svc.clears == 1 && svc.sets == 1, "keep confirmed listener after failed-clear recovery");
            svc.failClear = svc.frameOnClear = false;
            sub.stop();

            // 冷车后遇到 valid==0 同样 15s 准点重试。
            svc = new OilService();
            Dash.setTestKombi(svc.getClass(), svc);
            start = MonoTick.nowMs();
            sub.start(OilListener.class, start);
            svc.current.updateBCOilTemperatureValue(temp, 1);
            pollOil(start + 300000);
            long dropAt = MonoTick.nowMs();
            svc.current.updateBCOilTemperatureValue(temp, 0);
            pollOil(dropAt + 14900);
            check(svc.sets == 1, "no early retry after cold->invalid");
            svc.synchronous = true;
            pollOil(dropAt + 15000);
            check(svc.sets == 2 && contains("oil=96"), "retry at 15s after cold->invalid");
            sub.stop();

            // P1 修复回归：clear 成功但同步回放 96°C、新监听静默 -> 暂留 15s 后撤回旧值，不残留、不无限重订。
            svc = new OilService();
            Dash.setTestKombi(svc.getClass(), svc);
            start = MonoTick.nowMs();
            svc.frameOnClear = true;
            sub.start(OilListener.class, start);
            pollOil(start + 15000);
            check(svc.sets == 2 && svc.clears == 1 && contains("oil=96"), "carry valid frame briefly after successful clear");
            pollOil(start + 29900);
            check(contains("oil=96") && svc.sets == 2, "carried reading stays visible before 15s observation ends");
            pollOil(start + 30000);
            check(!contains("oil=") && svc.sets == 2, "withdraw stale carried reading when new listener stays silent");
            // 每轮 clear 都同步回放有效帧且新监听始终静默：有限次耗尽后停手，绝不无限重订，且旧值最终撤回。
            pollOil(start + 75000);
            pollOil(start + 255000);
            pollOil(start + 270000);
            int setsAfterBound = svc.sets;
            pollOil(start + 285000);
            pollOil(start + 900000);
            check(svc.sets == setsAfterBound && setsAfterBound <= 5 && !contains("oil=") && !svc.wrongRegistration,
                "repeated clear replay must remain bounded and never leave stale oil");
            sub.stop();

            // P1 修复回归：clear 窗口期最后收到冷车帧且 clear 成功，新监听静默仍继续补订。
            svc = new OilService();
            Dash.setTestKombi(svc.getClass(), svc);
            start = MonoTick.nowMs();
            svc.coldOnClear = true;
            sub.start(OilListener.class, start);
            pollOil(start + 15000);
            svc.coldOnClear = false;
            svc.synchronous = true;
            pollOil(start + 75000);
            check(svc.sets == 3 && contains("oil=96") && !svc.wrongRegistration,
                "cold frame during successful clear must not drop retries for new listener");
            sub.stop();

            // P2 修复回归：setNotification 同步推帧后抛异常 + 清理失败不叠加注册；equals 相同包装也不叠加。
            svc = new OilService();
            Dash.setTestKombi(svc.getClass(), svc);
            start = MonoTick.nowMs();
            svc.syncBeforeFailSet = true;
            sub.start(OilListener.class, start);
            check(!contains("oil="), "uncertain setNotification failure withdraws reading");
            svc.syncBeforeFailSet = false;
            svc.failClear = true;
            OilService alias = new OilService();
            svc.sameAs = svc;
            alias.sameAs = svc;
            DSIProxyFactory.testApi = () -> (target, cls) -> cls == OilService.class ? alias : null;
            pollOil(start + 15000);
            check(svc.sets == 1 && alias.sets == 0 && !svc.wrongRegistration,
                "do not stack listener on failed clear when set saw callback or proxy equals current service");
            DSIProxyFactory.testApi = null;
            svc.failClear = false;
            svc.synchronous = true;
            pollOil(start + 75000);
            check(svc.sets == 2 && contains("oil=96") && !svc.wrongRegistration, "recover once clear succeeds");
            sub.stop();

            svc = new OilService();
            Dash.setTestKombi(svc.getClass(), svc);
            start = MonoTick.nowMs();
            sub.start(OilListener.class, start);
            field(Dash.class, "mKoClear").set(dash, null);
            OilService other = new OilService();
            DSIProxyFactory.testApi = () -> (target, cls) -> cls == OilService.class ? other : null;
            pollOil(start + 15000);
            check(svc.sets == 1 && other.sets == 0 && svc.clears == 0,
                "no duplicate registration or service swap without a clear method");
            DSIProxyFactory.testApi = null;
            field(Dash.class, "mKoClear").set(dash, clear);
            pollOil(start + 75000);
            pollOil(start + 255000);
            svc.current.asyncException(2, "connection lost", 64);
            svc.synchronous = true;
            pollOil(start + 435000);
            check(svc.sets == 4 && contains("oil=96") && !svc.wrongRegistration, "new service error after retry limit");
        } finally {
            DSIProxyFactory.testApi = null;
            sub.stop();
            Dash.setTestKombi(null, null);
            field(Dash.class, "mKoSet").set(dash, null);
            field(Dash.class, "mKoClear").set(dash, null);
        }
    }

    public interface KombiWithConst {
        int BCMENUE_ONE = 1;
        int BCMENUE_TWO = 2;
        void resetBCMenue(int menue);
    }

    public interface KombiMissingConst {
        int BCMENUE_ONE = 1;
        void resetBCMenue(int menue);
    }

    private static void bc2ResetReflection() throws Exception {
        File origReq = Dash.bc2ResetReqFile;
        File origRes = Dash.bc2ResetResFile;
        File tmpDir = new File(System.getProperty("java.io.tmpdir"), "vwcn_bc2_test_" + System.nanoTime());
        tmpDir.mkdirs();
        File req = new File(tmpDir, "req");
        File res = new File(tmpDir, "res");
        Dash.bc2ResetReqFile = req;
        Dash.bc2ResetResFile = res;
        try {
            final int[] calledVal = new int[] { -1 };
            final int[] callCount = new int[] { 0 };
            KombiWithConst okKombi = new KombiWithConst() {
                public void resetBCMenue(int menue) {
                    calledVal[0] = menue;
                    callCount[0]++;
                }
            };
            Dash.setTestKombi(KombiWithConst.class, okKombi);
            writeText(req, "tok101\n");
            Dash.pollResetRequest();
            check(!req.exists(), "bc2 req deleted after poll");
            check(callCount[0] == 1 && calledVal[0] == 2, "bc2 reset invokes BCMENUE_TWO=2 via reflection");
            String r1 = readText(res);
            check(r1.startsWith("tok101|1|") && r1.indexOf("BCMENUE_TWO=2") >= 0, "bc2 ok result format");

            // Missing BCMENUE_TWO constant: must NOT guess and must NOT invoke resetBCMenue
            final int[] badCalls = new int[] { 0 };
            KombiMissingConst badKombi = new KombiMissingConst() {
                public void resetBCMenue(int menue) { badCalls[0]++; }
            };
            Dash.setTestKombi(KombiMissingConst.class, badKombi);
            res.delete();
            writeText(req, "tok102\n");
            Dash.pollResetRequest();
            check(badCalls[0] == 0, "bc2 missing constant never guesses");
            String r2 = readText(res);
            check(r2.startsWith("tok102|0|"), "bc2 missing constant reports error");

            // Target exception propagated cleanly
            KombiWithConst errKombi = new KombiWithConst() {
                public void resetBCMenue(int menue) { throw new RuntimeException("bus busy"); }
            };
            Dash.setTestKombi(KombiWithConst.class, errKombi);
            res.delete();
            writeText(req, "tok103\n");
            Dash.pollResetRequest();
            String r3 = readText(res);
            check(r3.startsWith("tok103|0|") && r3.indexOf("bus busy") >= 0, "bc2 target exception logged & returned");
        } finally {
            Dash.setTestKombi(null, null);
            Dash.bc2ResetReqFile = origReq;
            Dash.bc2ResetResFile = origRes;
            req.delete();
            res.delete();
            tmpDir.delete();
        }
    }

    private static void writeText(File f, String s) throws Exception {
        java.io.FileOutputStream out = new java.io.FileOutputStream(f);
        try { out.write(s.getBytes("UTF-8")); } finally { out.close(); }
    }

    private static String readText(File f) throws Exception {
        java.io.BufferedReader br = new java.io.BufferedReader(new java.io.FileReader(f));
        try {
            String line = br.readLine();
            return line == null ? "" : line;
        } finally { br.close(); }
    }

    private static void rebindIdleNativeFlag() throws Exception {
        File tmpFlag = File.createTempFile("vwcn_user_native_test_", ".flag");
        tmpFlag.delete();
        File prevFlag = Rebind.nativeFlagFile;
        try {
            Rebind.nativeFlagFile = tmpFlag;
            set("plaActive", false);
            set("pdcActive", false);
            set("vpsActive", false);
            lever(4, 0);

            // 1. idle 态被原车地图 [33] 接管：必须清 hold、置 userNative=true 并写 /tmp/vwcn_user_native
            Rebind.userNative = false;
            check(Rebind.rebind("idle58,33") && Rebind.idleMode && Rebind.hold != null, "enter idle");
            check(!tmpFlag.exists(), "flag absent in idle");
            Rebind.handleClusterDisplayables(new int[] { 58, 33 });
            check(Rebind.hold != null && !Rebind.userNative && !tmpFlag.exists(), "idle stays active on [58,33]");
            Rebind.handleClusterDisplayables(new int[] { 33 });
            check(Rebind.hold == null && Rebind.userNative && tmpFlag.exists(), "native [33] clears hold and writes flag");

            // 2. idle 态切去非 [33] 原车页（如驾驶辅助/媒体 [12]）：也必须清 hold 防止上下键盲切皮肤，并写 flag
            Rebind.userNative = false;
            check(Rebind.rebind("idle58,33") && !tmpFlag.exists(), "re-enter idle clears flag");
            Rebind.handleClusterDisplayables(new int[] { 12 });
            check(Rebind.hold == null && Rebind.userNative && tmpFlag.exists(), "non-[33] OEM page clears hold and writes flag");

            // 3. Display 4 保护态（R 挡）不触发离位接管
            Rebind.userNative = false;
            check(Rebind.rebind("idle58,33") && !tmpFlag.exists(), "re-enter idle for protected check");
            lever(2, 0);
            Rebind.handleClusterDisplayables(new int[] { 33 });
            check(Rebind.hold != null && !Rebind.userNative && !tmpFlag.exists(), "R gear does not mark userNative");
            lever(4, 0);

            // 4. 实时 CarPlay (hold58,33, idleMode=false) 被 [33] 切走时走恢复逻辑，不置 userNative
            check(Rebind.rebind("hold58,33") && !Rebind.idleMode && !tmpFlag.exists(), "live hold");
            Rebind.handleClusterDisplayables(new int[] { 33 });
            check(Rebind.hold != null && !Rebind.userNative && Rebind.restoreNeeded && !tmpFlag.exists(),
                "live hold requests restore instead of userNative");

            // 5. #32 冷启待机皮肤竞态单次补发：vis1 失败后进入 idle58,33 -> 置 idleBootPending=true；
            //    窗口内原厂 33 首次上线推 [33] 时调度一次补发且不置 userNative，补发消费后再次 [33] 立刻让权
            Rebind.userNative = false;
            check(Rebind.rebind("unhold;33;vis1;idle58,33;st") && Rebind.idleMode && Rebind.idleBootPending,
                "cold-boot vis1/st failure arms idleBootPending");
            Rebind.handleClusterDisplayables(new int[] { 58 });
            check(Rebind.idleBootPending && !Rebind.userNative && Rebind.hold != null,
                "[58] alone keeps idleBootPending armed");
            Rebind.handleClusterDisplayables(new int[] { 33 });
            check(!Rebind.idleBootPending && Rebind.idleBootReassertOnce && Rebind.restoreNeeded
                && !Rebind.userNative && Rebind.hold != null && !tmpFlag.exists(),
                "first [33] during cold-boot schedules one-shot re-assert");
            Rebind.idleBootReassertOnce = false;
            Rebind.restoreNeeded = false;
            Rebind.handleClusterDisplayables(new int[] { 33 });
            check(Rebind.hold == null && Rebind.userNative && tmpFlag.exists(),
                "subsequent [33] after cold-boot yields immediately to user");

            // 6. 冷启窗口内若收到完整 [58,33] 确认或用户切非 [33] 原车页 [12]，立刻撤除冷启补发保护
            Rebind.userNative = false;
            check(Rebind.rebind("vis1;idle58,33") && Rebind.idleBootPending, "re-arm idleBootPending");
            Rebind.handleClusterDisplayables(new int[] { 58, 33 });
            check(!Rebind.idleBootPending, "full [58,33] completes cold-boot");
            Rebind.handleClusterDisplayables(new int[] { 33 });
            check(Rebind.hold == null && Rebind.userNative, "after [58,33] user switch to [33] yields");

            // #56: 冷启 0.7s 内原厂连发 3 次 [] 不得提前耗尽 idleBootPending 或误写 userNative=true
            Rebind.userNative = false;
            check(Rebind.rebind("vis1;idle58,33") && Rebind.idleBootPending, "re-arm for multi-[] cold-boot");
            for (int r = 1; r <= 3; r++) {
                Rebind.handleClusterDisplayables(new int[0]);
                check(Rebind.idleBootPending && Rebind.idleBootReassertOnce && Rebind.restoreNeeded
                    && !Rebind.userNative && Rebind.hold != null && !tmpFlag.exists(),
                    "cold-boot empty [] #" + r + " preserves pending & schedules re-assert");
                Rebind.idleBootReassertOnce = false;
                Rebind.restoreNeeded = false;
            }
            // 第 4 次原厂 [33] 首次就绪仍可补发并结束 pending，随后再次 [33] 立即让权
            Rebind.handleClusterDisplayables(new int[] { 33 });
            check(!Rebind.idleBootPending && Rebind.idleBootReassertOnce && Rebind.restoreNeeded
                && !Rebind.userNative && Rebind.hold != null,
                "[33] after multi-[] still re-asserts once then disarms pending");
            Rebind.idleBootReassertOnce = false;
            Rebind.restoreNeeded = false;
            Rebind.handleClusterDisplayables(new int[] { 33 });
            check(Rebind.hold == null && Rebind.userNative && tmpFlag.exists(),
                "[33] after pending disarmed yields to user");

            // #56: 冷启 34~37s isOemMapClusterReady() 提前就绪后，46~47s 原厂仍可能推空列表 []
            Rebind.userNative = false;
            check(Rebind.rebind("vis1;idle58,33") && Rebind.idleBootPending && Rebind.idleBootEmptyGuardUntilMono > 0L,
                "re-arm for #56 early OEM probe + late []");
            Rebind.completeIdleOemProbe();
            check(!Rebind.idleBootPending && Rebind.idleBootEmptyGuardUntilMono > 0L,
                "completeIdleOemProbe disarms probe but keeps empty-list guard");
            Rebind.handleClusterDisplayables(new int[0]);
            check(Rebind.idleBootReassertOnce && Rebind.restoreNeeded && !Rebind.userNative
                && Rebind.hold != null && !tmpFlag.exists(),
                "late [] at 46~47s after early probe still re-asserts idle");
            Rebind.idleBootReassertOnce = false;
            Rebind.restoreNeeded = false;
            // 同窗口若收到手动 [33]，因为 idleBootPending 已为 false，立刻让权
            Rebind.handleClusterDisplayables(new int[] { 33 });
            check(Rebind.hold == null && Rebind.userNative && Rebind.idleBootEmptyGuardUntilMono == 0L,
                "explicit [33] after early probe still yields immediately");

            // #56: 冷启途中先收到完整 [58,33] 或先行 [33] 补发，再遇晚到 [] 仍不得误退回原车
            Rebind.userNative = false;
            check(Rebind.rebind("vis1;idle58,33") && Rebind.idleBootPending, "re-arm for [58,33] then late []");
            Rebind.handleClusterDisplayables(new int[] { 58, 33 });
            check(!Rebind.idleBootPending && Rebind.idleBootEmptyGuardUntilMono > 0L,
                "[58,33] stops probe but keeps empty-list guard");
            Rebind.handleClusterDisplayables(new int[0]);
            check(Rebind.idleBootReassertOnce && Rebind.restoreNeeded && !Rebind.userNative && Rebind.hold != null,
                "late [] after [58,33] still re-asserts idle");
            Rebind.idleBootReassertOnce = false;
            Rebind.restoreNeeded = false;

            Rebind.userNative = false;
            check(Rebind.rebind("vis1;idle58,33") && Rebind.idleBootPending, "re-arm for [33] then late []");
            Rebind.handleClusterDisplayables(new int[] { 33 });
            check(!Rebind.idleBootPending && Rebind.idleBootEmptyGuardUntilMono > 0L,
                "first [33] stops probe but keeps empty-list guard");
            Rebind.idleBootReassertOnce = false;
            Rebind.restoreNeeded = false;
            Rebind.handleClusterDisplayables(new int[0]);
            check(Rebind.idleBootReassertOnce && Rebind.restoreNeeded && !Rebind.userNative && Rebind.hold != null,
                "late [] after first [33] still re-asserts idle");
            Rebind.idleBootReassertOnce = false;
            Rebind.restoreNeeded = false;

            Rebind.userNative = false;
            check(Rebind.rebind("vis1;idle58,33") && Rebind.idleBootPending, "re-arm for non-33 OEM page");
            Rebind.handleClusterDisplayables(new int[] { 12 });
            check(!Rebind.idleBootPending && Rebind.idleBootEmptyGuardUntilMono == 0L
                && Rebind.hold == null && Rebind.userNative,
                "non-[33] OEM page always yields even during cold-boot");

            // #56 真实 clusterd 序列（无 vis1）：idle58,33;rate30;st 在 800ms 睡眠窗内收到 [] 不得清空 hold/置 userNative
            Rebind.userNative = false;
            onShowDisplayablesHook = new Runnable() {
                public void run() {
                    Rebind.handleClusterDisplayables(new int[0]);
                }
            };
            check(Rebind.rebind("idle58,33;rate30;st"), "real clusterd idle58,33;rate30;st completes");
            check(Rebind.hold != null && !Rebind.userNative && !tmpFlag.exists()
                && Rebind.idleBootPending && Rebind.idleBootEmptyGuardUntilMono > 0L
                && Rebind.idleBootReassertOnce && Rebind.restoreNeeded,
                "[] arriving inside 800ms idle58,33;rate30;st window is guarded");
            Rebind.idleBootReassertOnce = false;
            Rebind.restoreNeeded = false;

            // #56 真实 clusterd 序列：800ms 睡眠窗内（rate30 阶段、st 执行前）收到 [33] 仅消费单次补发，
            // 且后续 st 异常不得重新武装 idleBootPending；再次手动 [33] 立即让权
            Rebind.userNative = false;
            onSetUpdateRateHook = new Runnable() {
                public void run() {
                    Rebind.handleClusterDisplayables(new int[] { 33 });
                }
            };
            check(Rebind.rebind("idle58,33;rate30;st"), "real clusterd idle58,33;rate30;st with [33] in rate30");
            check(Rebind.hold != null && !Rebind.userNative && !tmpFlag.exists()
                && !Rebind.idleBootPending && Rebind.idleBootEmptyGuardUntilMono > 0L
                && Rebind.idleBootReassertOnce && Rebind.restoreNeeded,
                "[33] inside 800ms window schedules one-shot re-assert and st does not re-arm pending");
            Rebind.idleBootReassertOnce = false;
            Rebind.restoreNeeded = false;
            Rebind.handleClusterDisplayables(new int[] { 33 });
            check(Rebind.hold == null && Rebind.userNative && tmpFlag.exists()
                && Rebind.idleBootEmptyGuardUntilMono == 0L,
                "second [33] after 800ms-window [33] yields immediately");

            // 并发手动切页竞态：isOemMapClusterReady 探测期间用户手动切到 [12]/[33]，
            // completeIdleOemProbe(h) 与 showClusterDisplayablesIfHeld(h, true) 必须拒绝覆盖
            Rebind.userNative = false;
            check(Rebind.rebind("idle58,33") && Rebind.idleBootPending, "arm idle for concurrent probe race");
            int[] staleHold = Rebind.hold;
            Rebind.handleClusterDisplayables(new int[] { 12 });
            check(Rebind.hold == null && Rebind.userNative, "manual [12] clears hold");
            int showsBefore = shows;
            check(!Rebind.completeIdleOemProbe(staleHold), "completeIdleOemProbe rejects stale hold after [12]");
            check(!Rebind.showClusterDisplayablesIfHeld(staleHold, true),
                "showClusterDisplayablesIfHeld never clobbers manual [12]");
            check(shows == showsBefore, "zero showDisplayables calls after manual [12]");

            // 并发手动切 [33]（已确认 [58,33] 后）同样不得被旧引用覆写
            Rebind.userNative = false;
            check(Rebind.rebind("idle58,33") && Rebind.idleBootEmptyGuardUntilMono > 0L, "arm idle for [33] race");
            int[] staleHold33 = Rebind.hold;
            Rebind.handleClusterDisplayables(new int[] { 58, 33 });
            Rebind.handleClusterDisplayables(new int[] { 33 });
            check(Rebind.hold == null && Rebind.userNative && Rebind.idleBootEmptyGuardUntilMono == 0L,
                "manual [33] clears hold and empty guard");
            showsBefore = shows;
            check(!Rebind.showClusterDisplayablesIfHeld(staleHold33, true),
                "showClusterDisplayablesIfHeld never clobbers manual [33]");
            check(shows == showsBefore, "zero showDisplayables calls after manual [33]");

            // 无并发切页时，completeIdleOemProbe(h) + showClusterDisplayablesIfHeld(h, true) 正常补发并保留 60s 守卫
            Rebind.userNative = false;
            check(Rebind.rebind("idle58,33") && Rebind.idleBootPending, "arm idle for clean probe completion");
            int[] liveIdleHold = Rebind.hold;
            showsBefore = shows;
            check(Rebind.completeIdleOemProbe(liveIdleHold), "completeIdleOemProbe succeeds when hold still active");
            check(!Rebind.idleBootPending && Rebind.idleBootEmptyGuardUntilMono > 0L,
                "probe completion clears pending and keeps 60s empty guard");
            check(Rebind.showClusterDisplayablesIfHeld(liveIdleHold, true) && shows == showsBefore + 1,
                "showClusterDisplayablesIfHeld re-asserts active idle hold");

            // hold58,33（启动 CarPlay）与 overlay58,33 必须立即清零 idleBootEmptyGuardUntilMono
            check(Rebind.rebind("hold58,33") && !Rebind.idleMode && Rebind.idleBootEmptyGuardUntilMono == 0L,
                "hold58,33 clears idleBootEmptyGuardUntilMono");
            check(Rebind.rebind("idle58,33") && Rebind.idleBootEmptyGuardUntilMono > 0L, "re-arm idle before overlay");
            check(Rebind.rebind("overlay58,33") && !Rebind.idleMode && Rebind.idleBootEmptyGuardUntilMono == 0L,
                "overlay58,33 clears idleBootEmptyGuardUntilMono");

            Rebind.rebind("unhold");
        } finally {
            onShowDisplayablesHook = null;
            onSetUpdateRateHook = null;
            Rebind.nativeFlagFile = prevFlag;
            tmpFlag.delete();
        }
    }

    static void extNavBridge() throws Throwable {
        Bridge bridge = new Bridge();
        Method accept = Bridge.class.getDeclaredMethod("acceptState", String.class, long.class, float.class);
        accept.setAccessible(true);
        Field oemF = Bridge.class.getDeclaredField("oemNavActive");
        oemF.setAccessible(true);
        Field activeF = Bridge.class.getDeclaredField("active");
        activeF.setAccessible(true);
        String extFrame = "@ext_nav\n@ts=1001\nsession_active:b:true\nroute_state:n:1\nsource_supports_rg:n:1\n"
            + "source_name:s:ExtApp\ndist_to_maneuver:n:180\nslot_count:n:2\ncurrent_slot:n:1\n"
            + "slot_0_type:n:1\nslot_0_road:s:OldRd\nslot_1_type:n:2\nslot_1_road:s:NewRd\n";
        // 1. 外部导航激活时不抢用户原车地图 (userNative=true -> toggleRequested 必须保持 false)
        Rebind.streamHold = new int[] { 58, 33 };
        Rebind.idleMode = false;
        Rebind.userNative = true;
        Rebind.toggleRequested = false;
        oemF.setBoolean(null, false);
        accept.invoke(bridge, extFrame, 1000L, 0.0f);
        check(activeF.getBoolean(bridge), "ext_nav activates HUD");
        check(!Rebind.toggleRequested, "ext_nav must not force-switch native cluster map");
        // 2. 原厂自带导航上线时立刻让权释放 active 且不清空原厂 DP_RG_STATE
        oemF.setBoolean(null, true);
        accept.invoke(bridge, extFrame, 2000L, 0.0f);
        check(!activeF.getBoolean(bridge), "ext_nav yields to active OEM native nav");
        oemF.setBoolean(null, false);
        Rebind.userNative = Rebind.toggleRequested = false;
        Rebind.streamHold = null;
    }

    // ==================== AudioBapBridge 模拟桩与单测 ====================

    public interface MockDpObserver {
        void datapoolValueChanged(int propId);
    }

    public static final class MockAslDatapool {
        int comp1470 = 6;
        int conn2910062 = 2;
        final List<Integer> registeredProps = new ArrayList<Integer>();
        MockDpObserver lastObserver;

        public int getInteger(int propId, int defVal) {
            if (propId == 1470) return comp1470;
            if (propId == 2910062) return conn2910062;
            return defVal;
        }

        public void registerObserver(int propId, MockDpObserver obs) {
            registeredProps.add(Integer.valueOf(propId));
            lastObserver = obs;
        }

        public void unregisterObserver(int propId, MockDpObserver obs) {
            registeredProps.remove(Integer.valueOf(propId));
        }

        void setAndNotify(int comp, int conn) {
            comp1470 = comp;
            conn2910062 = conn;
            if (lastObserver != null) {
                lastObserver.datapoolValueChanged(1470);
            }
        }
    }

    public static final class MockBapString {
        String content = "";
        boolean empty = true;

        public MockBapString setContent(String s) {
            content = (s == null) ? "" : s;
            empty = content.length() == 0;
            return this;
        }

        public void setEmptyString() {
            content = "";
            empty = true;
        }

        public boolean equalTo(MockBapString o) {
            return o != null && empty == o.empty && content.equals(o.content);
        }
    }

    public static final class MockCurrentStationInfoStatus {
        public final MockBapString primaryInformation = new MockBapString();
        public int pi_Type;
        public final MockBapString secondaryInformation = new MockBapString();
        public int si_Type;
        public final MockBapString tertiaryInformation = new MockBapString();
        public int ti_Type;
        public final MockBapString quaternaryInformation = new MockBapString();
        public int qi_Type;

        MockCurrentStationInfoStatus copy() {
            MockCurrentStationInfoStatus c = new MockCurrentStationInfoStatus();
            c.primaryInformation.setContent(primaryInformation.content);
            c.primaryInformation.empty = primaryInformation.empty;
            c.pi_Type = pi_Type;
            c.secondaryInformation.setContent(secondaryInformation.content);
            c.secondaryInformation.empty = secondaryInformation.empty;
            c.si_Type = si_Type;
            c.tertiaryInformation.setContent(tertiaryInformation.content);
            c.tertiaryInformation.empty = tertiaryInformation.empty;
            c.ti_Type = ti_Type;
            c.quaternaryInformation.setContent(quaternaryInformation.content);
            c.quaternaryInformation.empty = quaternaryInformation.empty;
            c.qi_Type = qi_Type;
            return c;
        }

        boolean equalTo(MockCurrentStationInfoStatus o) {
            return o != null
                && primaryInformation.equalTo(o.primaryInformation) && pi_Type == o.pi_Type
                && secondaryInformation.equalTo(o.secondaryInformation) && si_Type == o.si_Type
                && tertiaryInformation.equalTo(o.tertiaryInformation) && ti_Type == o.ti_Type
                && quaternaryInformation.equalTo(o.quaternaryInformation) && qi_Type == o.qi_Type;
        }
    }

    public static final class MockPlayPositionStatus {
        public int timePosition = 65535;
        public int totalPlayTime = 65535;
    }

    public static final class MockStationHandleStatus {
        public int fsgHandle = -1;
    }

    public static final class MockActiveSourceStatus {
        public int sourceType = 37;
    }

    public interface MockPropertyListener {
        boolean statusProperty(Object entity, Object prop);
    }

    public interface MockStageContext {
        MockPropertyListener getPropertyListener(Object ctrl);
    }

    // 精确复现原厂 Function.context 为父类 protected 字段、子类 CurrentStationInfoChinaJp 继承的层次结构
    public static class MockStageBase {
        protected MockStageContext context;
        public void setDelegate(MockStageContext ctx) {
            this.context = ctx;
        }
    }

    public static final class MockStage extends MockStageBase {
        final int fctId;
        MockStage(int fctId, MockStageContext initCtx) {
            this.fctId = fctId;
            this.context = initCtx;
        }
        boolean emitStatus(Object entity) {
            MockPropertyListener pl = context.getPropertyListener(this);
            return pl.statusProperty(entity, null);
        }
    }

    public static final class MockBapDataPool implements MockStageContext {
        final MockStage s16 = new MockStage(16, this);
        final MockStage s21 = new MockStage(21, this);
        final MockStage s22 = new MockStage(22, this);
        final MockStage s52 = new MockStage(52, this);

        MockCurrentStationInfoStatus lastCsi;
        int csiTotalCalls;
        int csiUniqueFrames;
        MockPlayPositionStatus lastPp;
        MockStationHandleStatus lastHandle;
        MockActiveSourceStatus lastSource;

        public MockStage getStage(int fctId) {
            if (fctId == 16) return s16;
            if (fctId == 21) return s21;
            if (fctId == 22) return s22;
            if (fctId == 52) return s52;
            return null;
        }

        // 每次调用返回全新 PropertyListener（复现原厂 AbstractBAPDataPool 陷阱 #2）
        public MockPropertyListener getPropertyListener(Object ctrl) {
            return new MockPropertyListener() {
                public boolean statusProperty(Object entity, Object prop) {
                    if (entity instanceof MockCurrentStationInfoStatus) {
                        MockCurrentStationInfoStatus st = (MockCurrentStationInfoStatus) entity;
                        csiTotalCalls++;
                        if (lastCsi == null || !st.equalTo(lastCsi)) {
                            csiUniqueFrames++;
                            lastCsi = st.copy();
                        }
                        return true;
                    }
                    if (entity instanceof MockPlayPositionStatus) {
                        lastPp = (MockPlayPositionStatus) entity;
                        return true;
                    }
                    if (entity instanceof MockStationHandleStatus) {
                        lastHandle = (MockStationHandleStatus) entity;
                        return true;
                    }
                    if (entity instanceof MockActiveSourceStatus) {
                        lastSource = (MockActiveSourceStatus) entity;
                        return true;
                    }
                    return false;
                }
            };
        }
    }

    public static final class MockAudioSdLcu {
        final MockBapDataPool dp = new MockBapDataPool();
        public MockBapDataPool getContextDataPool() { return dp; }
    }

    public static final class MockBapDispatcher {
        final MockAudioSdLcu lcu = new MockAudioSdLcu();
        final List<Integer> refreshedFctIds = new ArrayList<Integer>();

        public MockAudioSdLcu getLogicalControlUnit(int lsgId) {
            return (lsgId == 49) ? lcu : null;
        }

        public void processDatapoolChangeWithThreadChange(int lsgId, int fctId, int updateId) {
            check(lsgId == 49 && updateId == -1, "refresh must target LSG 49 with updateId=-1");
            refreshedFctIds.add(Integer.valueOf(fctId));
        }
    }

    public static final class MockResourceLocator {
        public int id = -1;
        public String url;
        public MockResourceLocator(String url) {
            if (url == null) throw new IllegalArgumentException("null url");
            this.url = url;
        }
    }

    public interface MockKombiPicService extends DSIBase {
        void responseCoverArt(long id, int addrType, int srcType, int coverArtType, MockResourceLocator rl);
    }

    public interface MockKombiPicListener extends DSIListener {
        void indicationCoverArt(long id, int addrType, int srcType);
    }

    public interface MockDsiInterceptor {
        boolean before(String serviceName, int instanceId, int methodIndex, Object[] args);
        void after(String serviceName, int instanceId, int methodIndex, Object[] args);
    }

    public static final class CoverCallRecord {
        final long id;
        final int addrType;
        final int srcType;
        final int coverArtType;
        final String url;
        CoverCallRecord(long id, int addrType, int srcType, int coverArtType, String url) {
            this.id = id;
            this.addrType = addrType;
            this.srcType = srcType;
            this.coverArtType = coverArtType;
            this.url = url;
        }
    }

    public static final class MockDsiProxy implements DSIProxy, MockKombiPicService {
        final List<CoverCallRecord> calls = new ArrayList<CoverCallRecord>();
        MockKombiPicListener registeredLsn;
        MockDsiInterceptor registeredInter;
        boolean throwOnCoverNormal;

        public DSIBase getService(Target target, Class serviceClass) {
            return (serviceClass == MockKombiPicService.class) ? this : null;
        }

        public void addResponseListener(Target t, Class lsnCls, DSIListener lsn) {
            if (lsnCls == MockKombiPicListener.class) registeredLsn = (MockKombiPicListener) lsn;
        }

        public void removeResponseListener(Target t, Class lsnCls, DSIListener lsn) {
            if (registeredLsn == lsn) registeredLsn = null;
        }

        public void addServiceInterceptor(Class svcCls, MockDsiInterceptor inter) {
            if (svcCls == MockKombiPicService.class) registeredInter = inter;
        }

        public void removeServiceInterceptor(Class svcCls, MockDsiInterceptor inter) {
            if (registeredInter == inter) registeredInter = null;
        }

        public void responseCoverArt(long id, int addrType, int srcType, int coverArtType, MockResourceLocator rl) {
            Object[] args = new Object[] {
                Long.valueOf(id), Integer.valueOf(addrType), Integer.valueOf(srcType),
                Integer.valueOf(coverArtType), rl
            };
            if (registeredInter != null) {
                boolean proceed = registeredInter.before(
                    "org.dsi.ifc.kombipictureserver.DSIKombiPictureServer", 0, 0, args);
                if (!proceed) return;
            }
            if (throwOnCoverNormal && ((Integer) args[3]).intValue() == 1) {
                throw new RuntimeException("simulated kombi fault");
            }
            MockResourceLocator finRl = (MockResourceLocator) args[4];
            calls.add(new CoverCallRecord(
                ((Long) args[0]).longValue(),
                ((Integer) args[1]).intValue(),
                ((Integer) args[2]).intValue(),
                ((Integer) args[3]).intValue(),
                finRl != null ? finRl.url : null
            ));
            if (registeredInter != null) {
                registeredInter.after(
                    "org.dsi.ifc.kombipictureserver.DSIKombiPictureServer", 0, 0, args);
            }
        }
    }

    public static final class MockAccess {
        final boolean val1174;
        MockAccess(boolean v) { val1174 = v; }
        public boolean getBoolean(int id) { return id == 1174 && val1174; }
    }

    public static final class MockTrackData {
        public String title;
        public String artist;
        public String album;
        public long duration;
        MockTrackData(String t, String ar, String al, long d) {
            title = t; artist = ar; album = al; duration = d;
        }
    }

    public static final class MockCoverUrl {
        public String url;
        MockCoverUrl(String u) { url = u; }
    }

    public interface FakeAdaptCb {
        void onSuccess(Object access);
    }

    private static MockCurrentStationInfoStatus makeOemCsi(String pi) {
        MockCurrentStationInfoStatus st = new MockCurrentStationInfoStatus();
        st.primaryInformation.setContent(pi);
        st.pi_Type = 72;
        st.secondaryInformation.setEmptyString();
        st.si_Type = 0;
        st.tertiaryInformation.setEmptyString();
        st.ti_Type = 5;
        st.quaternaryInformation.setEmptyString();
        st.qi_Type = 5;
        return st;
    }

    private static void audioBapBridgeTests() throws Throwable {
        File origOffFile = AudioBapBridge.audioBapOffFile;
        File origPersistOffFile = AudioBapBridge.audioBapPersistOffFile;
        File origModeFile = AudioBapBridge.coverArtModeFile;
        File tmpDir = new File(System.getProperty("java.io.tmpdir"), "vwcn_audiobap_test_" + System.nanoTime());
        tmpDir.mkdirs();
        File offFile = new File(tmpDir, "audio_bap_off");
        File persistOffFile = new File(tmpDir, "persist_audio_bap_off");
        File modeFile = new File(tmpDir, "coverart_mode");
        File validJpg = new File(tmpDir, "cover_0.jpg");
        File validPng = new File(tmpDir, "cover_1.PNG");
        File badExtFile = new File(tmpDir, "cover_bad.webp");
        File emptyJpg = new File(tmpDir, "cover_empty.jpg");
        writeText(validJpg, "FAKEJPEGDATA12345");
        writeText(validPng, "FAKEPNGDATA67890");
        writeText(badExtFile, "FAKEWEBPDATA");
        writeText(emptyJpg, "");

        try {
            // (a) cleanBapText(): 控制字符清洗、<=73 截断与高代理项保护
            check("".equals(AudioBapBridge.cleanBapText(null, 73)), "cleanBapText null -> empty");
            check("".equals(AudioBapBridge.cleanBapText("   \r\n\t ", 73)), "cleanBapText whitespace -> empty");
            check("Hello   World".equals(AudioBapBridge.cleanBapText("\u0001\u0007Hello\r\n\tWorld\u007F", 73)),
                "cleanBapText strips ctrl chars and maps cr/lf/tab to space");
            StringBuffer longSb = new StringBuffer();
            for (int i = 0; i < 85; i++) longSb.append('A');
            check(AudioBapBridge.cleanBapText(longSb.toString(), 73).length() == 73,
                "cleanBapText truncates to <= 73 chars");
            StringBuffer emojiBoundary = new StringBuffer();
            for (int i = 0; i < 72; i++) emojiBoundary.append('B');
            emojiBoundary.append('\uD83C').append('\uDFB5'); // musical note surrogate pair
            String cleanedEmoji = AudioBapBridge.cleanBapText(emojiBoundary.toString(), 73);
            check(cleanedEmoji.length() == 72, "cleanBapText never splits high surrogate at index 72");

            // 搭建完整模拟环境
            MediaBridge.clearSource("carplay");
            AudioBapBridge.resetForTest();
            AudioBapBridge.audioBapOffFile = offFile;
            AudioBapBridge.audioBapPersistOffFile = persistOffFile;
            AudioBapBridge.coverArtModeFile = modeFile;
            MockAslDatapool dp = new MockAslDatapool();
            MockBapDispatcher disp = new MockBapDispatcher();
            MockDsiProxy dsi = new MockDsiProxy();
            AudioBapBridge.setTestEnvironment(
                dp, disp, dsi,
                MockKombiPicService.class, MockKombiPicListener.class,
                MockDsiInterceptor.class, MockResourceLocator.class,
                new String[] { "responseCoverArt", "responseStationArt" },
                true
            );
            AudioBapBridge.setTestAdapt1174(AudioBapBridge.ADAPT_TRUE);
            AudioBapBridge.forcePollPeriodicForTest();

            check(dp.registeredProps.contains(Integer.valueOf(1470))
                && dp.registeredProps.contains(Integer.valueOf(2910062)),
                "ASLDatapoolObserver registered on 1470 and 2910062");
            check(disp.lcu.dp.s21.context != disp.lcu.dp, "stage 21 delegate wrapped");
            check(disp.lcu.dp.s52.context != disp.lcu.dp, "stage 52 delegate wrapped");
            check(disp.lcu.dp.s22.context != disp.lcu.dp, "stage 22 delegate wrapped in c1");
            check(disp.lcu.dp.s16.context == disp.lcu.dp, "stage 16 untouched in c1");
            check(dsi.registeredLsn != null && dsi.registeredInter != null, "DSI listener & interceptor registered");

            // (b) Stage 21 拦截、防 200ms 反刷打架、非 CarPlay/空标题透传、热关闭与阿语重挂
            MediaBridge.onCallback("carplay", "updateNowPlayingData", new Object[] {
                new MockTrackData("Bohemian Rhapsody", "Queen", "A Night at the Opera", 354000L), Integer.valueOf(1)
            });
            AudioBapBridge.poll();
            check(disp.refreshedFctIds.contains(Integer.valueOf(21)), "track change triggers stage 21 refresh");

            // 模拟原厂 200ms 定时器连续 5 次下发 "Apple CarPlay"：必须每次在 origPL 之前原地改写且去重为 1 帧（零打架）
            disp.lcu.dp.csiTotalCalls = 0;
            disp.lcu.dp.csiUniqueFrames = 0;
            disp.lcu.dp.lastCsi = null;
            for (int r = 0; r < 5; r++) {
                disp.lcu.dp.s21.emitStatus(makeOemCsi("Apple CarPlay"));
            }
            check(disp.lcu.dp.csiTotalCalls == 5 && disp.lcu.dp.csiUniqueFrames == 1,
                "5x 200ms OEM refreshes deduplicate to 1 unique CarPlay frame (zero fight-back)");
            check("Bohemian Rhapsody".equals(disp.lcu.dp.lastCsi.primaryInformation.content)
                && disp.lcu.dp.lastCsi.pi_Type == 72, "s21 primary=title, pi_Type=72");
            check("Queen".equals(disp.lcu.dp.lastCsi.secondaryInformation.content)
                && disp.lcu.dp.lastCsi.si_Type == 73, "s21 secondary=artist, si_Type=73");
            check("A Night at the Opera".equals(disp.lcu.dp.lastCsi.tertiaryInformation.content)
                && disp.lcu.dp.lastCsi.ti_Type == 74, "s21 tertiary=album, ti_Type=74");
            check(disp.lcu.dp.lastCsi.quaternaryInformation.empty
                && disp.lcu.dp.lastCsi.qi_Type == 5, "s21 quaternary empty, qi_Type=5");

            // 缺省歌手与专辑时 si_Type=0 / ti_Type=5 且清空串
            MediaBridge.onCallback("carplay", "updateNowPlayingData", new Object[] {
                new MockTrackData("Solo Track", "", "", 120000L), Integer.valueOf(1)
            });
            disp.lcu.dp.s21.emitStatus(makeOemCsi("Apple CarPlay"));
            check("Solo Track".equals(disp.lcu.dp.lastCsi.primaryInformation.content)
                && disp.lcu.dp.lastCsi.secondaryInformation.empty && disp.lcu.dp.lastCsi.si_Type == 0
                && disp.lcu.dp.lastCsi.tertiaryInformation.empty && disp.lcu.dp.lastCsi.ti_Type == 5,
                "empty artist/album sets empty string and si=0/ti=5");

            // 非 CarPlay 音源（FM=1、BT/SD=2、Android Auto 2910062=3）100% 透传
            dp.comp1470 = 1;
            disp.lcu.dp.s21.emitStatus(makeOemCsi("FM 98.5"));
            check("FM 98.5".equals(disp.lcu.dp.lastCsi.primaryInformation.content), "FM 1470=1 passthrough");
            dp.comp1470 = 2;
            disp.lcu.dp.s21.emitStatus(makeOemCsi("BT Track"));
            check("BT Track".equals(disp.lcu.dp.lastCsi.primaryInformation.content), "BT/SD 1470=2 passthrough");
            dp.comp1470 = 6; dp.conn2910062 = 3;
            disp.lcu.dp.s21.emitStatus(makeOemCsi("Android Auto"));
            check("Android Auto".equals(disp.lcu.dp.lastCsi.primaryInformation.content), "AA 2910062=3 passthrough");
            dp.conn2910062 = 2;

            // CarPlay 歌名为空时 100% 透传原厂 "Apple CarPlay"
            MediaBridge.clearSource("carplay");
            disp.lcu.dp.s21.emitStatus(makeOemCsi("Apple CarPlay"));
            check("Apple CarPlay".equals(disp.lcu.dp.lastCsi.primaryInformation.content), "empty title passthrough");

            // 恢复曲目并测试 /tmp/vwcn_audio_bap_off 热关闭与恢复
            MediaBridge.onCallback("carplay", "updateNowPlayingData", new Object[] {
                new MockTrackData("Live Song", "Singer", "LP", 210000L), Integer.valueOf(1)
            });
            writeText(offFile, "1\n");
            AudioBapBridge.forcePollPeriodicForTest();
            disp.lcu.dp.s21.emitStatus(makeOemCsi("Apple CarPlay"));
            check("Apple CarPlay".equals(disp.lcu.dp.lastCsi.primaryInformation.content), "audio_bap_off passthrough");
            offFile.delete();
            AudioBapBridge.forcePollPeriodicForTest();
            disp.lcu.dp.s21.emitStatus(makeOemCsi("Apple CarPlay"));
            check("Live Song".equals(disp.lcu.dp.lastCsi.primaryInformation.content), "audio_bap re-enabled");

            // 模拟阿语切换 resetBindingFactory() 重置 stage21.context 后自动重挂
            disp.lcu.dp.s21.setDelegate(disp.lcu.dp);
            check(disp.lcu.dp.s21.context == disp.lcu.dp, "simulated Arabic reset cleared proxyCtx");
            AudioBapBridge.forcePollPeriodicForTest();
            check(disp.lcu.dp.s21.context != disp.lcu.dp, "poll re-attached stage 21 after Arabic reset");
            disp.lcu.dp.s21.emitStatus(makeOemCsi("Apple CarPlay"));
            check("Live Song".equals(disp.lcu.dp.lastCsi.primaryInformation.content), "re-attached stage 21 rewrites");

            // (c) Stage 52 PlayPosition 钳位与透传
            MediaBridge.onCallback("carplay", "updatePlayposition", new Object[] { Long.valueOf(45000L), Integer.valueOf(1) });
            MockPlayPositionStatus pp = new MockPlayPositionStatus();
            disp.lcu.dp.s52.emitStatus(pp);
            check(disp.lcu.dp.lastPp.timePosition == 45 && disp.lcu.dp.lastPp.totalPlayTime == 210,
                "s52 normal 45s/210s");

            MediaBridge.onCallback("carplay", "updateNowPlayingData", new Object[] {
                new MockTrackData("Long Track", "A", "B", 99999000L), Integer.valueOf(1)
            });
            MediaBridge.onCallback("carplay", "updatePlayposition", new Object[] { Long.valueOf(99999000L), Integer.valueOf(1) });
            pp = new MockPlayPositionStatus();
            disp.lcu.dp.s52.emitStatus(pp);
            check(disp.lcu.dp.lastPp.timePosition == 65534 && disp.lcu.dp.lastPp.totalPlayTime == 65534,
                "s52 clamps overflow to 65534");

            MediaBridge.onCallback("carplay", "updateNowPlayingData", new Object[] {
                new MockTrackData("Short", "A", "B", 500L), Integer.valueOf(1)
            });
            MediaBridge.onCallback("carplay", "updatePlayposition", new Object[] { Long.valueOf(0L), Integer.valueOf(1) });
            pp = new MockPlayPositionStatus();
            disp.lcu.dp.s52.emitStatus(pp);
            check(disp.lcu.dp.lastPp.timePosition == 0 && disp.lcu.dp.lastPp.totalPlayTime == 1,
                "s52 clamps sub-second dur to 1s");

            MediaBridge.onCallback("carplay", "updateNowPlayingData", new Object[] {
                new MockTrackData("Stream", "A", "B", 0L), Integer.valueOf(1)
            });
            pp = new MockPlayPositionStatus();
            disp.lcu.dp.s52.emitStatus(pp);
            check(disp.lcu.dp.lastPp.timePosition == 65535 && disp.lcu.dp.lastPp.totalPlayTime == 65535,
                "s52 durMs<=0 passes through 65535 untouched");

            // (d) Layer C: 1174=false 休眠、c1 / c2:19 / off / force_c1、文件校验、拦截器覆写、切源清图与 shutdown 还原
            // 先测试真实 AdaptionRespHandler.onSuccess(false) -> Layer C 休眠
            InvocationHandler adaptHandler = new AudioBapBridge.AdaptionRespHandler();
            Method mOnSucc = FakeAdaptCb.class.getMethod("onSuccess", Object.class);
            adaptHandler.invoke(null, mOnSucc, new Object[] { new MockAccess(false) });
            MediaBridge.onCallback("carplay", "updateCoverArtUrl", new Object[] {
                new MockCoverUrl("file://" + validJpg.getAbsolutePath()), Integer.valueOf(1)
            });
            dsi.calls.clear();
            AudioBapBridge.forcePollPeriodicForTest();
            check(AudioBapBridge.getActiveCoverPathForTest() == null && dsi.calls.isEmpty(),
                "adapt 1174=false keeps Layer C dormant");
            check(disp.lcu.dp.s22.context == disp.lcu.dp && disp.lcu.dp.s16.context == disp.lcu.dp,
                "adapt 1174=false leaves stage 16 & 22 unhooked");

            // force_c1 覆盖 1174=false 休眠
            writeText(modeFile, "force_c1\n");
            AudioBapBridge.forcePollPeriodicForTest();
            check(validJpg.getAbsolutePath().equals(AudioBapBridge.getActiveCoverPathForTest()),
                "force_c1 overrides adapt 1174=false");
            check(dsi.calls.size() == 1 && dsi.calls.get(0).srcType == 37 && dsi.calls.get(0).coverArtType == 1,
                "force_c1 pushes responseCoverArt(src=37, NORMAL=1)");

            // 切回正常 1174=true + 默认 c1 模式
            modeFile.delete();
            adaptHandler.invoke(null, mOnSucc, new Object[] { new MockAccess(true) });
            AudioBapBridge.forcePollPeriodicForTest();
            int h1 = AudioBapBridge.getActiveCoverHandleForTest();
            check(h1 >= 1 && h1 <= 65534, "c1 assigns valid rotating coverHandle");
            check(disp.lcu.dp.s16.context == disp.lcu.dp, "c1 never touches stage 16");
            MockStationHandleStatus sh = new MockStationHandleStatus();
            disp.lcu.dp.s22.emitStatus(sh);
            check(disp.lcu.dp.lastHandle.fsgHandle == h1, "c1 stage 22 provides coverHandle");

            // 非法扩展名 (.webp) 与 0 字节文件被拒并清图
            dsi.calls.clear();
            MediaBridge.onCallback("carplay", "updateCoverArtUrl", new Object[] {
                new MockCoverUrl(badExtFile.getAbsolutePath()), Integer.valueOf(1)
            });
            AudioBapBridge.poll();
            check(AudioBapBridge.getActiveCoverPathForTest() == null, "bad ext .webp rejected");
            check(dsi.calls.size() == 1 && dsi.calls.get(0).coverArtType == 0 && dsi.calls.get(0).url == null,
                "rejecting cover sends NOPICTURE clear");

            MediaBridge.onCallback("carplay", "updateCoverArtUrl", new Object[] {
                new MockCoverUrl(emptyJpg.getAbsolutePath()), Integer.valueOf(1)
            });
            AudioBapBridge.poll();
            check(AudioBapBridge.getActiveCoverPathForTest() == null, "0-byte jpg rejected");

            // 重新推有效 PNG 并验证 DSIProxyInterceptor 原地覆写原厂 NOPICTURE / DEFAULT
            dsi.calls.clear();
            MediaBridge.onCallback("carplay", "updateCoverArtUrl", new Object[] {
                new MockCoverUrl(validPng.getAbsolutePath()), Integer.valueOf(1)
            });
            AudioBapBridge.poll();
            int hPng = AudioBapBridge.getActiveCoverHandleForTest();
            check(hPng != h1 && hPng >= 1, "new cover rotates coverHandle");
            check(dsi.calls.size() == 1 && dsi.calls.get(0).id == (long) hPng && dsi.calls.get(0).srcType == 37
                && dsi.calls.get(0).coverArtType == 1 && validPng.getAbsolutePath().equals(dsi.calls.get(0).url),
                "c1 pushes valid PNG cover");

            // 模拟原厂 CoverArt 反刷 NOPICTURE 与 DEFAULT -> 拦截器原地覆写为 CarPlay 封面
            dsi.calls.clear();
            dsi.responseCoverArt(-1L, 0, 0, 0, null);
            dsi.responseCoverArt((long) hPng, 0, 255, 2, null);
            check(dsi.calls.size() == 2, "both OEM calls proceed in-place");
            for (int i = 0; i < 2; i++) {
                CoverCallRecord rec = dsi.calls.get(i);
                check(rec.id == (long) hPng && rec.addrType == 0 && rec.srcType == 37
                    && rec.coverArtType == 1 && validPng.getAbsolutePath().equals(rec.url),
                    "DSIProxyInterceptor overrides OEM NOPICTURE/DEFAULT #" + i);
            }

            // 非 responseCoverArt 方法 (methodIndex=1 -> responseStationArt) 绝不被篡改
            Object[] stationArtArgs = new Object[] {
                Long.valueOf(99L), Integer.valueOf(0), Integer.valueOf(1), Integer.valueOf(0), null
            };
            dsi.registeredInter.before("org.dsi.ifc.kombipictureserver.DSIKombiPictureServer", 0, 1, stationArtArgs);
            check(((Integer) stationArtArgs[3]).intValue() == 0 && stationArtArgs[4] == null,
                "interceptor never mutates responseStationArt");

            // 切到 c2:19 (USB) 模式：stage 16 映射 sourceType=19，且推送 srcType=19
            dsi.calls.clear();
            writeText(modeFile, "c2:19\n");
            AudioBapBridge.forcePollPeriodicForTest();
            check(disp.lcu.dp.s16.context != disp.lcu.dp, "c2 wraps stage 16");
            MockActiveSourceStatus as = new MockActiveSourceStatus();
            disp.lcu.dp.s16.emitStatus(as);
            check(disp.lcu.dp.lastSource.sourceType == 19, "c2:19 maps ActiveSource.sourceType=19");
            check(dsi.calls.size() == 1 && dsi.calls.get(0).srcType == 19 && dsi.calls.get(0).coverArtType == 1,
                "c2:19 pushes cover with srcType=19");

            // 切源 1470: 6 -> 2 (BT/SD)：立即发 NOPICTURE(0, null)，且原厂 BT responseCoverArt 100% 透传
            dsi.calls.clear();
            dp.setAndNotify(2, 2);
            AudioBapBridge.poll();
            check(AudioBapBridge.getActiveCoverPathForTest() == null, "source switch clears activeCoverPath");
            check(dsi.calls.size() == 1 && dsi.calls.get(0).id == -1L && dsi.calls.get(0).coverArtType == 0
                && dsi.calls.get(0).url == null, "source switch sends NOPICTURE clear");
            as = new MockActiveSourceStatus(); as.sourceType = 22;
            disp.lcu.dp.s16.emitStatus(as);
            check(disp.lcu.dp.lastSource.sourceType == 22, "stage 16 passthrough on BT source");
            dsi.calls.clear();
            dsi.responseCoverArt(77L, 0, 22, 0, null);
            check(dsi.calls.size() == 1 && dsi.calls.get(0).coverArtType == 0 && dsi.calls.get(0).url == null,
                "interceptor passes through OEM NOPICTURE untouched on BT source");

            // 切回 CarPlay (1470=6)，再热切 mode=off -> 清图并还原 stage 16 & 22
            dp.setAndNotify(6, 2);
            AudioBapBridge.poll();
            check(validPng.getAbsolutePath().equals(AudioBapBridge.getActiveCoverPathForTest()),
                "returning to CarPlay restores cover");
            dsi.calls.clear();
            writeText(modeFile, "off\n");
            AudioBapBridge.forcePollPeriodicForTest();
            check(AudioBapBridge.getActiveCoverPathForTest() == null, "mode=off clears cover");
            check(dsi.calls.size() == 1 && dsi.calls.get(0).coverArtType == 0 && dsi.calls.get(0).url == null,
                "mode=off sends NOPICTURE clear");
            check(disp.lcu.dp.s16.context == disp.lcu.dp && disp.lcu.dp.s22.context == disp.lcu.dp,
                "mode=off restores stage 16 & 22 delegates");

            // 重新开启 c2 后先测试 8080 持久化 audio_bap_off 同时关停 Layer A + Layer C，再恢复并测 shutdown()
            writeText(modeFile, "c2\n");
            AudioBapBridge.forcePollPeriodicForTest();
            check(disp.lcu.dp.s16.context != disp.lcu.dp && disp.lcu.dp.s22.context != disp.lcu.dp,
                "c2 active before persist off");
            dsi.calls.clear();
            writeText(persistOffFile, "1\n");
            AudioBapBridge.refreshConfig();
            AudioBapBridge.forcePollPeriodicForTest();
            disp.lcu.dp.s21.emitStatus(makeOemCsi("Apple CarPlay"));
            check("Apple CarPlay".equals(disp.lcu.dp.lastCsi.primaryInformation.content),
                "persistent audio_bap_off passes through Layer A");
            check(AudioBapBridge.getActiveCoverPathForTest() == null
                && disp.lcu.dp.s16.context == disp.lcu.dp && disp.lcu.dp.s22.context == disp.lcu.dp,
                "persistent audio_bap_off also disables Layer C and restores stage 16 & 22");
            check(dsi.calls.size() == 1 && dsi.calls.get(0).coverArtType == 0 && dsi.calls.get(0).url == null,
                "persistent audio_bap_off sends NOPICTURE clear");
            persistOffFile.delete();
            AudioBapBridge.refreshConfig();
            AudioBapBridge.forcePollPeriodicForTest();
            check(disp.lcu.dp.s16.context != disp.lcu.dp && disp.lcu.dp.s22.context != disp.lcu.dp
                && validPng.getAbsolutePath().equals(AudioBapBridge.getActiveCoverPathForTest()),
                "c2 active before shutdown");
            dsi.calls.clear();
            disp.refreshedFctIds.clear();
            AudioBapBridge.shutdown();
            check(dsi.calls.size() == 1 && dsi.calls.get(0).coverArtType == 0 && dsi.calls.get(0).url == null,
                "shutdown sends NOPICTURE clear");
            check(disp.lcu.dp.s16.context == disp.lcu.dp && disp.lcu.dp.s21.context == disp.lcu.dp
                && disp.lcu.dp.s22.context == disp.lcu.dp && disp.lcu.dp.s52.context == disp.lcu.dp,
                "shutdown restores all 4 stage delegates (16/21/22/52)");
            check(dsi.registeredLsn == null && dsi.registeredInter == null,
                "shutdown unregisters DSI listener & interceptor");
            check(dp.registeredProps.isEmpty(), "shutdown unregisters ASLDatapoolObserver");
            check(disp.refreshedFctIds.contains(Integer.valueOf(16))
                && disp.refreshedFctIds.contains(Integer.valueOf(21))
                && disp.refreshedFctIds.contains(Integer.valueOf(22))
                && disp.refreshedFctIds.contains(Integer.valueOf(52)),
                "shutdown refreshes LSG 49 FctIDs 16/21/22/52");

            // (e) CoverArt 熔断器：3 次异常后自动关闭封面并还原 16/22，但绝不影响 Layer A 曲目文本与进度！
            modeFile.delete();
            MediaBridge.clearSource("carplay");
            AudioBapBridge.resetForTest();
            AudioBapBridge.audioBapOffFile = offFile;
            AudioBapBridge.audioBapPersistOffFile = persistOffFile;
            AudioBapBridge.coverArtModeFile = modeFile;
            dp = new MockAslDatapool();
            disp = new MockBapDispatcher();
            dsi = new MockDsiProxy();
            dsi.throwOnCoverNormal = true;
            AudioBapBridge.setTestEnvironment(
                dp, disp, dsi,
                MockKombiPicService.class, MockKombiPicListener.class,
                MockDsiInterceptor.class, MockResourceLocator.class,
                new String[] { "responseCoverArt" },
                true
            );
            AudioBapBridge.setTestAdapt1174(AudioBapBridge.ADAPT_TRUE);
            MediaBridge.onCallback("carplay", "updateNowPlayingData", new Object[] {
                new MockTrackData("Resilient Song", "Band", "Record", 180000L), Integer.valueOf(1)
            });
            MediaBridge.onCallback("carplay", "updatePlayposition", new Object[] { Long.valueOf(30000L), Integer.valueOf(1) });
            AudioBapBridge.forcePollPeriodicForTest();

            // 连续触发 3 次封面推送异常 -> 前 2 次不跳闸，第 3 次熔断器跳闸
            for (int err = 1; err <= 3; err++) {
                File f = (err % 2 == 1) ? validJpg : validPng;
                MediaBridge.onCallback("carplay", "updateCoverArtUrl", new Object[] {
                    new MockCoverUrl(f.getAbsolutePath()), Integer.valueOf(1)
                });
                AudioBapBridge.poll();
                if (err < 3) {
                    check(!AudioBapBridge.isCoverTripped(), "breaker stays closed before 3rd error (#" + err + ")");
                }
            }
            check(AudioBapBridge.isCoverTripped(), "CoverArt circuit breaker trips after 3 errors");
            AudioBapBridge.poll(); // 消费 pendingCoverTeardown 还原 stage 16/22
            check(AudioBapBridge.getActiveCoverPathForTest() == null, "tripped breaker clears active cover");
            check(disp.lcu.dp.s22.context == disp.lcu.dp && disp.lcu.dp.s16.context == disp.lcu.dp,
                "tripped breaker restores stage 16 & 22");

            // 熔断后 Layer A Stage 21 与 Stage 52 依然 100% 正常工作！
            disp.lcu.dp.s21.emitStatus(makeOemCsi("Apple CarPlay"));
            check("Resilient Song".equals(disp.lcu.dp.lastCsi.primaryInformation.content)
                && "Band".equals(disp.lcu.dp.lastCsi.secondaryInformation.content)
                && "Record".equals(disp.lcu.dp.lastCsi.tertiaryInformation.content),
                "Layer A Stage 21 text unaffected after CoverArt breaker trip");
            pp = new MockPlayPositionStatus();
            disp.lcu.dp.s52.emitStatus(pp);
            check(disp.lcu.dp.lastPp.timePosition == 30 && disp.lcu.dp.lastPp.totalPlayTime == 180,
                "Layer A Stage 52 PlayPosition unaffected after CoverArt breaker trip");

            AudioBapBridge.shutdown();
            MediaBridge.clearSource("carplay");
        } finally {
            AudioBapBridge.resetForTest();
            AudioBapBridge.audioBapOffFile = origOffFile;
            AudioBapBridge.audioBapPersistOffFile = origPersistOffFile;
            AudioBapBridge.coverArtModeFile = origModeFile;
            offFile.delete();
            persistOffFile.delete();
            modeFile.delete();
            validJpg.delete();
            validPng.delete();
            badExtFile.delete();
            emptyJpg.delete();
            tmpDir.delete();
        }
    }

    public interface ZoomApi { void incrementZoomIndex(); }
    public static void main(String[] args) throws Throwable {
        Log.setAsyncMode(true);
        MonoTick.ticks = 100;
        dash = (Dash)field(Dash.class, "INSTANCE").get(null);
        set("p360Ok", 1);
        set("dsiSvc", fake);
        set("mSetVpsState", HudReliabilityTest.class.getMethod("setter", boolean.class));
        set("mShowParkingPopup", HudReliabilityTest.class.getMethod("popup", Popup.class));
        set("clsDisplayContent", Popup.class);
        set("ctorDisplayContent0", Popup.class.getConstructor());
        telemetry();
        cancelTurn();
        queueTurn();
        set("cfgEnabled", false);
        set("vpsActive", true);
        tick(1);
        TurnAssist360.executePendingAction();
        check(opens == 0 && closes == 0, "never close a new native view");
        radar();
        display();
        check(Rebind.rebind("idle58,33") && Rebind.idleMode, "idle handoff");
        check(Rebind.nativeReplacedIdle(new int[] {33}), "idle yields to factory");
        check(!Rebind.nativeReplacedIdle(new int[] {58,33}), "idle acknowledged");
        Rebind.userNative = true;
        Rebind.restoreCarPlayOnNavStart();
        check(!Rebind.toggleRequested, "no restoration from navigation alone");
        check(Rebind.rebind("idle58,33") && Rebind.userNative, "stale idle cannot steal focus");
        Rebind.userNative = false;
        check(Rebind.rebind("hold58,33") && !Rebind.idleMode, "live video takes over");
        check(!Rebind.nativeReplacedIdle(new int[] {33}), "live not idle");
        NavZoom.wrap(fake, ZoomApi.class);
        NavZoom.zoomPreferred = true;
        Method inc = ZoomApi.class.getMethod("incrementZoomIndex");
        NavZoom.activeInstance.invoke(null, inc, null);
        check("zoomout 1".equals(UdpBridge.command), "up zoom dispatched");
        UdpBridge.command = null;
        NavZoom.activeInstance.invoke(null, inc, null);
        check(UdpBridge.command == null, "no duplicate zoom");
        // D 挡触发 360 期间放行方向盘缩放仪表地图，挂 R 挡仍屏蔽
        MonoTick.ticks += 4;
        lever(4, 0);
        set("vpsActive", true);
        NavZoom.activeInstance.invoke(null, inc, null);
        check("zoomout 1".equals(UdpBridge.command), "keys_zoom allowed during D-gear 360");
        UdpBridge.command = null;
        MonoTick.ticks += 4;
        lever(2, 0);
        NavZoom.activeInstance.invoke(null, inc, null);
        check(UdpBridge.command == null, "keys_zoom blocked in R gear");
        set("vpsActive", false);
        lever(4, 0);
        NavZoom.clearInstance();
        NavZoom.zoomPreferred = false;
        Rebind.userNative = true;
        Rebind.restoreCarPlayOnNavStart();
        check(Rebind.toggleRequested, "real stream auto restore unchanged");
        Rebind.userNative = Rebind.toggleRequested = false;
        // #44/#53: P 挡(gm=1) 确认静止 0 km/h 在静默超过 2s 后遥测保持 spd=0.0，
        // 但 TurnAssist360 的 currentSpeed() 仍严格 2s 过期；一旦切出 P 挡或车轮滚动立刻恢复严格锁定
        lever(1, 0);
        speed(0);
        check(contains("spd=0.0") && contains("gm=1"), "P gear standstill publishes spd=0.0");
        MonoTick.ticks += 300; // 30s silence in P gear (e.g. idling / KL15=1)
        check(contains("spd=0.0") && contains("gm=1"), "P gear standstill holds spd=0.0 past 2s");
        check(Float.isNaN(Dash.currentSpeed()), "TurnAssist360 currentSpeed still expires strictly at 2s");
        // Shifting out of P (gm=1 -> gm=4) without a fresh HF frame MUST immediately drop spd=
        lever(4, 0);
        check(!contains("spd=") && !contains("rspd=") && contains("gm=4"), "shift out of P with stale HF drops spd immediately");
        // Wheel motion in P disqualifies parked standstill hold
        lever(1, 0);
        speed(0);
        dash.wFL = 0.5f;
        MonoTick.ticks += Dash.SPEED_TTL_MS / 100L;
        check(!contains("spd="), "nonzero wheel speed vetoes P-gear standstill hold");
        dash.wFL = Float.NaN;
        lever(4, 0);

        rebindIdleNativeFlag();
        bc2ResetReflection();
        extNavBridge();
        audioBapBridgeTests();
        extraDsiProtocol();
        dashEnumsAndSentinels();
        oilRecovery();
        guidance();
        fake.ignitionCycles();
        Dash.shutdown();
        check(!UdpBridge.line.contains("spd=") && !UdpBridge.line.contains("gm="), "withdraw on unsubscribe");
        System.out.println("HudReliabilityTest: PASS (" + assertions + " assertions)");
    }
}
