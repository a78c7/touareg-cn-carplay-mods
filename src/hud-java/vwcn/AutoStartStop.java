/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import de.vw.mib.asl.framework.api.dsiproxy.DSIProxy;
import de.vw.mib.asl.framework.api.dsiproxy.DSIProxyFactory;
import java.io.File;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import org.dsi.ifc.base.DSIListener;

/**
 * 新能力 1：开机自动关闭自动启停（默认关闭，高低配安全降级）。
 *
 * 开关文件：/mnt/app/eso/bin/apps/cluster/auto_ss_off（safe_mode 下强制停用）。
 * 机制：
 * 1. 反射订阅 org.dsi.ifc.careco.DSICarEco 的 ATTR_EAVIEWOPTIONS 与 ATTR_EASTARTSTOP；
 * 2. updateEAViewOptions 读取 vo.startStop.state：state == 2 上报 ssok=1，state == 0 上报 ssok=0
 *    （无启停车型自动跳过，供 8080 控制台与仪表隐藏该项）；
 * 3. 一次性状态机（全部基于 MonoTick，在 vwcn-svc 工作线程执行）：
 *    就绪后若开关开启且当前启停为 true 且 !doneThisBoot，延迟 1.5s 静默调用 setEAStartStop(false)；
 *    若 2.0s 未收到 false 回执最多重试 1 次，之后永久置 doneThisBoot = true，绝不与车主手动重开打架。
 */
final class AutoStartStop implements InvocationHandler {
    private static final String FLAG_APP = "/mnt/app/eso/bin/apps/cluster/auto_ss_off";
    private static final String SAFE_APP = "/mnt/app/eso/bin/apps/cluster/safe_mode";
    private static final String SAFE_TMP = "/tmp/vw_hmi_safe_mode";

    private static final long DELAY_MS = 1500L;
    private static final long RETRY_WAIT_MS = 2000L;
    private static final int MAX_ATTEMPTS = 2;

    // 导出给 Dash：-1=未知, 0=不支持(state==0), 1=支持(state==2)
    static volatile int ssOk = -1;

    private static final AutoStartStop INSTANCE = new AutoStartStop();

    private static volatile boolean cfgEnabled;
    private static volatile int curStartStop = -1; // -1=未知, 0=关闭, 1=开启
    private static volatile boolean doneThisBoot;
    private static volatile boolean waitingAck;

    private static boolean subscribed;
    private static boolean unavailable;
    private static Class svcCls;
    private static Object svcObj;
    private static Method mSetNotif;
    private static Method mClearNotif;
    private static Method mSetEAStartStop;
    private static DSIListener listener;
    private static int[] attrs;

    private static long armedAtMs;
    private static long lastSentAtMs;
    private static int attempts;
    private static long lastSubTryMs;
    private static boolean voLogged;

    private AutoStartStop() {}

    static void refreshConfig() {
        boolean safe = new File(SAFE_APP).exists() || new File(SAFE_TMP).exists();
        cfgEnabled = !safe && new File(FLAG_APP).exists();
    }

    /** 由 vwcn-svc 在开机 >= 9s 后周期调用，负责订阅与一次性关闭状态机推进。 */
    static void poll(long now) {
        if (unavailable) return;
        if (!subscribed) {
            if (lastSubTryMs != 0L && (now - lastSubTryMs) < 5000L) return;
            lastSubTryMs = now;
            subscribe();
            return;
        }
        stepStateMachine(now);
    }

    private static void subscribe() {
        String[] svcNames = new String[] {
            "org.dsi.ifc.careco.DSICarEco",
            "de.vw.mib.dsi.careco.DSICarEco"
        };
        String[] lsnNames = new String[] {
            "org.dsi.ifc.careco.DSICarEcoListener",
            "de.vw.mib.dsi.careco.DSICarEcoListener"
        };
        DSIProxy p;
        try {
            p = DSIProxyFactory.getDSIProxyAPI().getDSIProxy();
        } catch (Throwable t) {
            return;
        }
        if (p == null) return;

        boolean anyClassFound = false;
        for (int i = 0; i < svcNames.length; i++) {
            try {
                Class sc = Class.forName(svcNames[i]);
                Class lc = Class.forName(lsnNames[i]);
                anyClassFound = true;
                Object svc = p.getService(null, sc);
                if (svc == null) continue;

                int aVo = Reflect.resolveIntConst(sc, "ATTR_EAVIEWOPTIONS", -1);
                int aSs = Reflect.resolveIntConst(sc, "ATTR_EASTARTSTOP", -1);
                int[] a;
                if (aVo > 0 && aSs > 0) a = new int[] { aVo, aSs };
                else if (aVo > 0) a = new int[] { aVo };
                else if (aSs > 0) a = new int[] { aSs };
                else continue;

                Method ms = Reflect.findNotifMethod(sc, "setNotification");
                Method mc = Reflect.findNotifMethod(sc, "clearNotification");
                Method mSetSs = Reflect.findPublicMethod(sc, "setEAStartStop", new Class[] { Boolean.TYPE });
                if (ms == null) continue;

                DSIListener lsn = (DSIListener) Reflect.newProxy(lc, INSTANCE);
                ms.invoke(svc, new Object[] { a, lsn });

                svcCls = sc;
                svcObj = svc;
                attrs = a;
                mSetNotif = ms;
                mClearNotif = mc;
                mSetEAStartStop = mSetSs;
                listener = lsn;
                subscribed = true;
                Log.log("autoss: subscribed " + svcNames[i] + " (vo=" + aVo + ", ss=" + aSs
                    + ", setter=" + (mSetSs != null) + ", enabled=" + cfgEnabled + ")");
                return;
            } catch (ClassNotFoundException cnf) {
                // 尝试下一个包名
            } catch (Throwable t) {
                Log.log("autoss: sub " + svcNames[i] + " err: " + t);
            }
        }
        if (!anyClassFound) {
            unavailable = true;
            ssOk = 0;
            Log.log("autoss: DSICarEco class not present in this HMI, disabled");
        }
    }

    private static void stepStateMachine(long now) {
        if (doneThisBoot || !cfgEnabled) {
            armedAtMs = 0L;
            return;
        }
        if (ssOk == 0) {
            // 当前未配备自动启停（或冷启 CAN 暂未就绪）：本轮跳过，不锁死 doneThisBoot 防瞬态误跳过
            armedAtMs = 0L;
            return;
        }
        if (waitingAck) {
            if (curStartStop == 0) {
                waitingAck = false;
                doneThisBoot = true;
                Log.log("autoss: confirmed off (attempt #" + attempts + ")");
                return;
            }
            if ((now - lastSentAtMs) >= RETRY_WAIT_MS) {
                if (attempts < MAX_ATTEMPTS) {
                    sendDisable(now);
                } else {
                    waitingAck = false;
                    doneThisBoot = true;
                    Log.log("autoss: no off-ack after " + attempts + " attempts, stopping for this boot");
                }
            }
            return;
        }

        // 若本趟开机就绪时启停已处于关闭状态（例如车主前 10s 已手按关闭），标记完成绝不与后续手动重开打架
        if (ssOk == 1 && curStartStop == 0) {
            armedAtMs = 0L;
            doneThisBoot = true;
            Log.log("autoss: already off on boot -> marking doneThisBoot");
            return;
        }

        // 就绪且当前启停为开启(true)时，开始 1.5s 静默延迟
        if (ssOk == 1 && curStartStop == 1) {
            if (armedAtMs == 0L) {
                armedAtMs = now;
            } else if ((now - armedAtMs) >= DELAY_MS) {
                sendDisable(now);
            }
        } else {
            armedAtMs = 0L;
        }
    }

    private static void sendDisable(long now) {
        if (svcObj == null || mSetEAStartStop == null) {
            doneThisBoot = true;
            Log.log("autoss: setEAStartStop method unavailable");
            return;
        }
        try {
            attempts++;
            lastSentAtMs = now;
            waitingAck = true;
            mSetEAStartStop.invoke(svcObj, new Object[] { Boolean.FALSE });
            Log.log("autoss: sent setEAStartStop(false) attempt #" + attempts);
        } catch (Throwable t) {
            waitingAck = false;
            doneThisBoot = true;
            Log.log("autoss: setEAStartStop failed: " + t);
        }
    }

    static void unsubscribe() {
        if (!subscribed) return;
        try {
            if (svcObj != null && listener != null && attrs != null && mClearNotif != null) {
                mClearNotif.invoke(svcObj, new Object[] { attrs, listener });
            }
        } catch (Throwable ig) {}
        subscribed = false;
    }

    public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
        String name = method.getName();
        if (Reflect.isObjectMethod(name)) {
            return Reflect.handleObjectMethod(proxy, name, args, "vwcn.AutoStartStop");
        }
        try {
            if (args != null && args.length >= 2) {
                int valid = (args[args.length - 1] instanceof Number)
                    ? ((Number) args[args.length - 1]).intValue() : 0;
                if (valid == 1) {
                    if ("updateEAViewOptions".equals(name) && args[0] != null) {
                        int st = Reflect.readViewOptState(args[0], "startStop");
                        if (st == 2) ssOk = 1;
                        else if (st == 0) ssOk = 0;
                        if (!voLogged) {
                            voLogged = true;
                            Log.log("autoss: EAViewOptions startStop.state=" + st + " -> ssok=" + ssOk);
                        }
                    } else if ("updateEAStartStop".equals(name) && args[0] instanceof Boolean) {
                        boolean on = ((Boolean) args[0]).booleanValue();
                        curStartStop = on ? 1 : 0;
                        if (!on && waitingAck) {
                            waitingAck = false;
                            doneThisBoot = true;
                            Log.log("autoss: confirmed off via callback");
                        }
                    }
                }
            }
        } catch (Throwable ig) {}
        return Reflect.defaultReturn(method);
    }
}
