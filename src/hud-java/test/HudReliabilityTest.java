// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Host only. From src/hud-java after build.sh, with JDK 8 on PATH:
// javac -d out/test -cp out/classes:out/stubs test/HudReliabilityTest.java
// java -cp out/test:out/classes:out/stubs vwcn.HudReliabilityTest
package vwcn;

import de.vw.mib.display.DisplayManagementService;
import de.vw.mib.display.DisplayManagementResponse;
import java.io.File;
import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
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
    public void setUpdateRate(int id, int rate, DisplayManagementResponse response) {}
    public void showDisplayables(int id, int[] ids) {
        check(id == 4, "only cluster allowed");
        shows++;
        lastDisplay = ids[0];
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

    private static void win58OnlyHoldSwitch() throws Exception {
        File origMain = Rebind.win58OnlyFile;
        File origTmp = Rebind.win58OnlyTmpFile;
        File tmpFlag = File.createTempFile("win58_only_test_", ".flag");
        try {
            tmpFlag.delete();
            Rebind.win58OnlyFile = tmpFlag;
            Rebind.win58OnlyTmpFile = null;
            int[] base = new int[] { 58, 33 };
            int[] offHold = Rebind.effectiveHoldIds(base, false);
            check(offHold.length == 2 && offHold[0] == 58 && offHold[1] == 33, "win58_only off keeps [58,33]");
            tmpFlag.createNewFile();
            int[] onHold = Rebind.effectiveHoldIds(base, false);
            check(onHold.length == 1 && onHold[0] == 58, "win58_only on drops 33 on opaque hold/idle");
            int[] onOverlay = Rebind.effectiveHoldIds(base, true);
            check(onOverlay.length == 2 && onOverlay[0] == 58 && onOverlay[1] == 33, "win58_only never drops 33 on overlay");
        } finally {
            tmpFlag.delete();
            Rebind.win58OnlyFile = origMain;
            Rebind.win58OnlyTmpFile = origTmp;
        }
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

            Rebind.userNative = false;
            check(Rebind.rebind("vis1;idle58,33") && Rebind.idleBootPending, "re-arm for non-33 OEM page");
            Rebind.handleClusterDisplayables(new int[] { 12 });
            check(!Rebind.idleBootPending && Rebind.hold == null && Rebind.userNative,
                "non-[33] OEM page always yields even during cold-boot");

            Rebind.rebind("unhold");
        } finally {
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
        win58OnlyHoldSwitch();
        bc2ResetReflection();
        extNavBridge();
        extraDsiProtocol();
        dashEnumsAndSentinels();
        guidance();
        fake.ignitionCycles();
        Dash.shutdown();
        check(!UdpBridge.line.contains("spd=") && !UdpBridge.line.contains("gm="), "withdraw on unsubscribe");
        System.out.println("HudReliabilityTest: PASS (" + assertions + " assertions)");
    }
}
