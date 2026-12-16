// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Host only. From src/hud-java after build.sh, with JDK 8 on PATH:
// javac -d out/test -cp out/classes:out/stubs test/HudReliabilityTest.java
// java -cp out/test:out/classes:out/stubs vwcn.HudReliabilityTest
package vwcn;

import de.vw.mib.display.DisplayManagementService;
import de.vw.mib.display.DisplayManagementResponse;
import java.lang.reflect.Field;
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
        NavZoom.clearInstance();
        NavZoom.zoomPreferred = false;
        Rebind.userNative = true;
        Rebind.restoreCarPlayOnNavStart();
        check(Rebind.toggleRequested, "real stream auto restore unchanged");
        Rebind.userNative = Rebind.toggleRequested = false;
        guidance();
        fake.ignitionCycles();
        Dash.shutdown();
        check(!UdpBridge.line.contains("spd=") && !UdpBridge.line.contains("gm="), "withdraw on unsubscribe");
        System.out.println("HudReliabilityTest: PASS (" + assertions + " assertions)");
    }
}
