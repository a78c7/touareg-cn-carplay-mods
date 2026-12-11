package vwpopup;

import de.vw.mib.coreapi.asl.SystemEventSender;
import java.io.File;
import java.io.FileWriter;
import java.lang.reflect.Field;
import org.osgi.framework.BundleActivator;
import org.osgi.framework.BundleContext;

/**
 * VW MH2p HMI 弹窗过滤插件（Bundle ID 98）安全过渡壳。
 *
 * 1. 当检测到 Bundle 97（VWClusterNav_v6.jar）已安装时，立即记录
 *    "VWPopupFilter: delegated to Bundle 97" 并直接返回（0 线程、0 Proxy、零开销，绝不影响 Lateload）；
 * 2. 当未安装 Bundle 97（纯弹窗过滤独立装机车友）时，使用静态直调适配器（DirectSender implements SystemEventSender）
 *    过滤三类弹窗（no_sim_dataonly / no_bt_auth / no_online_main_user），零 Proxy 装箱开销；
 * 3. 纯 Java 1.4 / J2ME Foundation Profile 1.1（class version 48.0）。
 */
public final class Activator implements BundleActivator, Runnable {
    private static final String B97_JAR = "/mnt/app/eso/hmi/lsd/jars/VWClusterNav_v6.jar";
    private static final String ALT_B97_JAR = "/eso/hmi/lsd/jars/VWClusterNav_v6.jar";

    private static final String LOG_PATH = "/tmp/vw_popup_filter.log";
    private static final long LOG_MAX = 65536L;
    private static final String BYPASS_FLAG = "/tmp/vw_popup_filter_off";
    private static final String SAFE_MODE_APP = "/mnt/app/eso/bin/apps/cluster/safe_mode";
    private static final String SAFE_MODE_TMP = "/tmp/vw_hmi_safe_mode";
    private static final String FLAG_DIR = "/mnt/app/eso/hmi/lsd/config/popup_filter";
    private static final String ALT_FLAG_DIR = "/eso/hmi/lsd/config/popup_filter";
    private static final String FLAG_SIM = FLAG_DIR + "/no_sim_dataonly";
    private static final String ALT_FLAG_SIM = ALT_FLAG_DIR + "/no_sim_dataonly";
    private static final String FLAG_BT_AUTH = FLAG_DIR + "/no_bt_auth";
    private static final String ALT_FLAG_BT_AUTH = ALT_FLAG_DIR + "/no_bt_auth";
    private static final String FLAG_ONLINE_MAIN_USER = FLAG_DIR + "/no_online_main_user";
    private static final String ALT_FLAG_ONLINE_MAIN_USER = ALT_FLAG_DIR + "/no_online_main_user";

    private static final String SIM_CONST_CLASS = "generated.de.vw.mib.asl.internal.phone.ASLPhoneSystemEventConstants";
    private static final String SIM_CONST_FIELD = "PHONE_SIM_DATAONLY";
    private static final String BT_CONST_CLASS = "generated.de.vw.mib.asl.internal.phone.bluetooth.ASLPhoneBluetoothSystemEventConstants";
    private static final String BT_CONST_FIELD = "BLUETOOTH_CONNECT_AUTH_REQUIRED";
    private static final String ONLINE_CONST_CLASS = "generated.de.vw.mib.asl.internal.online.ASLOnlineSystemEventConstants";
    private static final String ONLINE_CONST_FIELD = "ONLINE_NOTIFY_MAIN_USER";

    private static final String SM_CLASS = "de.vw.mib.event.internal.ServiceManager";
    private static final String SM_FIELD = "systemEventSender";

    private volatile boolean stop;
    private volatile boolean bypassed;
    private volatile boolean blockSim;
    private volatile boolean blockBtAuth;
    private volatile boolean blockOnlineMainUser;
    private volatile int evSim = -1;
    private volatile int evBtAuth = -1;
    private volatile int evOnlineMainUser = -1;
    private volatile Field senderField;
    private volatile Object origSender;
    private volatile Object wrappedSender;
    private Thread worker;
    private int droppedSim;
    private int droppedBtAuth;
    private int droppedOnlineMainUser;

    /** 静态直调适配器（仅在独立装机分支加载），彻底消灭高频 fireSystemEvent(int) 的 Proxy 装箱开销。 */
    private final class DirectSender implements SystemEventSender {
        final SystemEventSender orig;

        DirectSender(SystemEventSender orig) {
            this.orig = orig;
        }

        public void fireSystemEvent(int eventId) {
            if (!bypassed) {
                if (blockSim && evSim >= 0 && eventId == evSim) {
                    onDropped(0, eventId);
                    return;
                }
                if (blockBtAuth && evBtAuth >= 0 && eventId == evBtAuth) {
                    onDropped(1, eventId);
                    return;
                }
                if (blockOnlineMainUser && evOnlineMainUser >= 0 && eventId == evOnlineMainUser) {
                    onDropped(2, eventId);
                    return;
                }
            }
            SystemEventSender target = orig;
            if (target != null) {
                target.fireSystemEvent(eventId);
            }
        }

        public String toString() {
            return "VWPopupFilter[" + orig + "]";
        }
    }

    public void start(BundleContext ctx) throws Exception {
        try {
            // 若 Bundle 97（VWClusterNav_v6.jar）已安装，三弹窗过滤已由其统一托管，直接静默让位
            if (new File(B97_JAR).exists() || new File(ALT_B97_JAR).exists()) {
                log("VWPopupFilter: delegated to Bundle 97");
                return;
            }
            if (new File(SAFE_MODE_APP).exists() || new File(SAFE_MODE_TMP).exists()) {
                log("VWPopupFilter " + BuildInfo.VERSION + ": safe_mode active, bypassing hook");
                return;
            }
            log("VWPopupFilter " + BuildInfo.VERSION + " standalone Activator.start");
            stop = false;
            Thread t = new Thread(this, "vw-popup-filter");
            t.setDaemon(true);
            worker = t;
            t.start();
        } catch (Throwable t) {
            log("start error: " + t);
        }
    }

    public void stop(BundleContext ctx) throws Exception {
        stop = true;
        Thread t = worker;
        if (t != null) t.interrupt();
        worker = null;
        try {
            Field f = senderField;
            Object orig = origSender;
            Object w = wrappedSender;
            if (f != null && orig != null && w != null && f.get(null) == w) {
                f.set(null, orig);
                log("stop: restored original systemEventSender");
            }
        } catch (Throwable ex) {
            log("stop error: " + ex);
        }
    }

    public void run() {
        try {
            evSim = resolveConst(SIM_CONST_CLASS, SIM_CONST_FIELD);
            evBtAuth = resolveConst(BT_CONST_CLASS, BT_CONST_FIELD);
            evOnlineMainUser = resolveConst(ONLINE_CONST_CLASS, ONLINE_CONST_FIELD);
            refreshFlags();
            log("resolved events: PHONE_SIM_DATAONLY=" + evSim
                + " BLUETOOTH_CONNECT_AUTH_REQUIRED=" + evBtAuth
                + " ONLINE_NOTIFY_MAIN_USER=" + evOnlineMainUser
                + " | flags: no_sim_dataonly=" + blockSim
                + " no_bt_auth=" + blockBtAuth
                + " no_online_main_user=" + blockOnlineMainUser);

            if (evSim < 0 && evBtAuth < 0 && evOnlineMainUser < 0) {
                log("no target event constants found in this HMI; exiting without hooking");
                return;
            }

            Class smCls = Class.forName(SM_CLASS);
            Field f;
            try {
                f = smCls.getField(SM_FIELD);
            } catch (NoSuchFieldException e) {
                f = smCls.getDeclaredField(SM_FIELD);
                f.setAccessible(true);
            }
            senderField = f;

            int waitCount = 0;
            while (!stop) {
                refreshFlags();
                boolean attached = ensureHooked(f);
                try {
                    if (attached) {
                        Thread.sleep(5000L);
                    } else {
                        waitCount++;
                        if (waitCount == 1 || waitCount == 20 || waitCount == 120) {
                            log("waiting for systemEventSender (attempt " + waitCount + ")");
                        }
                        Thread.sleep(waitCount <= 120 ? 500L : 5000L);
                    }
                } catch (InterruptedException ie) {
                    if (stop) break;
                }
            }
        } catch (Throwable t) {
            log("monitor loop error: " + t);
        }
    }

    private void refreshFlags() {
        bypassed = new File(BYPASS_FLAG).exists()
            || new File(SAFE_MODE_APP).exists()
            || new File(SAFE_MODE_TMP).exists();
        blockSim = new File(FLAG_SIM).exists() || new File(ALT_FLAG_SIM).exists();
        blockBtAuth = new File(FLAG_BT_AUTH).exists() || new File(ALT_FLAG_BT_AUTH).exists();
        blockOnlineMainUser = new File(FLAG_ONLINE_MAIN_USER).exists()
            || new File(ALT_FLAG_ONLINE_MAIN_USER).exists();
    }

    private static int resolveConst(String clsName, String fieldName) {
        try {
            Class c = Class.forName(clsName);
            Field f = c.getField(fieldName);
            return f.getInt(null);
        } catch (Throwable t) {
            log("resolve " + clsName + "." + fieldName + " failed: " + t);
            return -1;
        }
    }

    private boolean ensureHooked(Field f) {
        try {
            Object cur = f.get(null);
            if (cur == null) return false;
            if (cur == wrappedSender || (cur instanceof DirectSender)) return true;
            if (!(cur instanceof SystemEventSender)) {
                log("unexpected systemEventSender type: " + cur.getClass().getName());
                return false;
            }
            SystemEventSender orig = (SystemEventSender) cur;
            DirectSender wrap = new DirectSender(orig);
            origSender = orig;
            wrappedSender = wrap;
            f.set(null, wrap);
            log("direct adapter installed around " + cur.getClass().getName());
            return true;
        } catch (Throwable t) {
            log("ensureHooked error: " + t);
            return false;
        }
    }

    synchronized void onDropped(int kind, int id) {
        int cnt;
        String name;
        if (kind == 0) {
            cnt = ++droppedSim;
            name = "PHONE_SIM_DATAONLY";
        } else if (kind == 1) {
            cnt = ++droppedBtAuth;
            name = "BLUETOOTH_CONNECT_AUTH_REQUIRED";
        } else {
            cnt = ++droppedOnlineMainUser;
            name = "ONLINE_NOTIFY_MAIN_USER";
        }
        if (cnt <= 20 || (cnt % 50) == 0) {
            log("dropped " + name + " (" + id + ") #" + cnt);
        }
    }

    private static synchronized void log(String msg) {
        FileWriter w = null;
        try {
            File f = new File(LOG_PATH);
            boolean append = !f.exists() || f.length() <= LOG_MAX;
            w = new FileWriter(LOG_PATH, append);
            StringBuffer sb = new StringBuffer();
            sb.append(System.currentTimeMillis()).append(' ').append(msg).append('\n');
            w.write(sb.toString());
        } catch (Throwable t) {
            // ignore
        } finally {
            if (w != null) {
                try { w.close(); } catch (Throwable ig) {}
            }
        }
    }
}
