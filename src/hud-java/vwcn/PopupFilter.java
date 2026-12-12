/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import de.vw.mib.coreapi.asl.SystemEventSender;
import java.io.File;
import java.lang.reflect.Field;
import java.lang.reflect.Proxy;

/**
 * 三弹窗过滤器（合并自原 Bundle 98 VWPopupFilter，统一由 Bundle 97 承载，0 独立线程）：
 * - /mnt/app/eso/hmi/lsd/config/popup_filter/no_sim_dataonly
 *     屏蔽「SIM 卡仅用于数据连接。」(ASLPhoneSystemEventConstants.PHONE_SIM_DATAONLY)
 * - /mnt/app/eso/hmi/lsd/config/popup_filter/no_bt_auth
 *     屏蔽蓝牙 OBEX 认证「输入用户名」(ASLPhoneBluetoothSystemEventConstants.BLUETOOTH_CONNECT_AUTH_REQUIRED)
 * - /mnt/app/eso/hmi/lsd/config/popup_filter/no_online_main_user
 *     屏蔽「欢迎使用众行家 / 已注册主用户」(ASLOnlineSystemEventConstants.ONLINE_NOTIFY_MAIN_USER)
 *
 * 使用静态直调适配器类（DirectSender implements SystemEventSender），彻底消灭高频
 * fireSystemEvent(int) 的动态 Proxy 装箱与反射分发开销。
 * 调试旁路：/tmp/vw_popup_filter_off 或 safe_mode。
 */
final class PopupFilter {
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

    static volatile boolean bypassed;
    static volatile boolean blockSim;
    static volatile boolean blockBtAuth;
    static volatile boolean blockOnlineMainUser;
    static volatile int evSim = -1;
    static volatile int evBtAuth = -1;
    static volatile int evOnlineMainUser = -1;

    private static boolean inited;
    private static boolean unavailable;
    private static Field senderField;
    private static volatile SystemEventSender origSender;
    private static volatile DirectSender wrappedSender;
    private static int waitCount;
    private static int droppedSim;
    private static int droppedBtAuth;
    private static int droppedOnlineMainUser;

    private PopupFilter() {}

    /** 静态直调适配器：高频 fireSystemEvent(int) 零装箱、零反射、零锁竞争。 */
    static final class DirectSender implements SystemEventSender {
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
            return "vwcn.PopupFilter[" + orig + "]";
        }
    }

    static synchronized void onDropped(int kind, int id) {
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
            Log.log("popup: dropped " + name + " (" + id + ") #" + cnt);
        }
    }

    /** 由 vwcn-svc 周期调用：解析常量、刷新开关缓存并确保挂接直调适配器。返回是否已挂接。 */
    static boolean poll() {
        if (unavailable) return true;
        refreshFlags();
        if (!inited) {
            inited = true;
            evSim = resolveConst(SIM_CONST_CLASS, SIM_CONST_FIELD);
            evBtAuth = resolveConst(BT_CONST_CLASS, BT_CONST_FIELD);
            evOnlineMainUser = resolveConst(ONLINE_CONST_CLASS, ONLINE_CONST_FIELD);
            Log.log("popup: events sim=" + evSim + " btAuth=" + evBtAuth + " onlineMain=" + evOnlineMainUser
                + " | flags sim=" + blockSim + " btAuth=" + blockBtAuth + " onlineMain=" + blockOnlineMainUser);
            if (evSim < 0 && evBtAuth < 0 && evOnlineMainUser < 0) {
                unavailable = true;
                Log.log("popup: no target event constants in this HMI, disabled");
                return true;
            }
            try {
                Class smCls = Class.forName(SM_CLASS);
                Field f;
                try {
                    f = smCls.getField(SM_FIELD);
                } catch (NoSuchFieldException e) {
                    f = smCls.getDeclaredField(SM_FIELD);
                    f.setAccessible(true);
                }
                senderField = f;
            } catch (Throwable t) {
                unavailable = true;
                Log.log("popup: resolve ServiceManager.systemEventSender failed: " + t);
                return true;
            }
        }
        return ensureHooked();
    }

    static void refreshFlags() {
        bypassed = new File(BYPASS_FLAG).exists()
            || new File(SAFE_MODE_APP).exists()
            || new File(SAFE_MODE_TMP).exists();
        blockSim = new File(FLAG_SIM).exists() || new File(ALT_FLAG_SIM).exists();
        blockBtAuth = new File(FLAG_BT_AUTH).exists() || new File(ALT_FLAG_BT_AUTH).exists();
        blockOnlineMainUser = new File(FLAG_ONLINE_MAIN_USER).exists()
            || new File(ALT_FLAG_ONLINE_MAIN_USER).exists();
    }

    private static boolean ensureHooked() {
        Field f = senderField;
        if (f == null) return false;
        try {
            Object cur = f.get(null);
            if (cur == null) {
                waitCount++;
                if (waitCount == 1 || waitCount == 20 || waitCount == 120) {
                    Log.log("popup: waiting for systemEventSender (attempt " + waitCount + ")");
                }
                return false;
            }
            if (cur == wrappedSender || (cur instanceof DirectSender)) {
                return true;
            }
            // 防旧版 v24.x Bundle 98 (VWPopupFilter) 并存时互相嵌套成环引发 StackOverflowError：
            // 1) 识别旧版 VWPopupFilter 固定 toString 前缀直接退让；
            // 2) 若本类曾挂接过且外部动态代理已套在外层，严禁再反包成环。
            String curStr = "";
            try { curStr = String.valueOf(cur); } catch (Throwable ig) {}
            if (curStr.indexOf("VWPopupFilter[") >= 0) {
                if (waitCount == 0) {
                    waitCount = 1;
                    Log.log("popup: legacy VWPopupFilter (bundle 98) active -> yielding to avoid proxy cycle");
                }
                return true;
            }
            if (wrappedSender != null && Proxy.isProxyClass(cur.getClass())) {
                Log.log("popup: external proxy wrapped around us (" + cur.getClass().getName() + ") -> skipping re-wrap");
                return true;
            }
            if (!(cur instanceof SystemEventSender)) {
                Log.log("popup: unexpected systemEventSender type: " + cur.getClass().getName());
                return false;
            }
            SystemEventSender orig = (SystemEventSender) cur;
            DirectSender wrapper = new DirectSender(orig);
            origSender = orig;
            wrappedSender = wrapper;
            f.set(null, wrapper);
            Log.log("popup: direct adapter installed around " + cur.getClass().getName());
            return true;
        } catch (Throwable t) {
            Log.log("popup: ensureHooked error: " + t);
            return false;
        }
    }

    /** Activator.stop() 时还原原厂 systemEventSender。 */
    static void restore() {
        try {
            Field f = senderField;
            SystemEventSender orig = origSender;
            DirectSender wrap = wrappedSender;
            if (f != null && orig != null && wrap != null && f.get(null) == wrap) {
                f.set(null, orig);
                Log.log("popup: restored original systemEventSender");
            }
        } catch (Throwable t) {
            Log.log("popup: restore error: " + t);
        }
    }

    private static int resolveConst(String clsName, String fieldName) {
        try {
            Class c = Class.forName(clsName);
            return c.getField(fieldName).getInt(null);
        } catch (Throwable t) {
            Log.log("popup: resolve " + clsName + "." + fieldName + " failed: " + t);
            return -1;
        }
    }
}
