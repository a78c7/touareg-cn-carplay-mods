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
 * 2. 反射订阅 org.dsi.ifc.powermanagement.DSIPowerManagement 的 ATTR_CLAMPSIGNAL (KL15/KL50)，
 *    熄火再点火（KL15 断开再接通）开始新周期。仅通电时若只收到关闭状态，首次起动后再确认；
 *    等红灯启停机熄火期间 clamp15 始终为 true，绝不误触发，亦不与车主手动重开打架；
 *    若当前车机缺少 DSIPowerManagement，自动优雅退化为开机单次触发；
 * 3. updateEAViewOptions 读取 vo.startStop.state：state == 2 上报 ssok=1，state == 0 上报 ssok=0
 *    （无启停车型自动跳过，供 8080 控制台与仪表隐藏该项）；
 * 4. 每点火周期一次性状态机（全部基于 MonoTick，在 vwcn-svc 工作线程执行）：
 *    就绪后若开关开启且当前启停为 true 且 !doneThisBoot，延迟 1.5s 静默调用 setEAStartStop(false)；
 *    若 2.0s 未收到 false 回执最多重试 1 次，之后本点火周期置 doneThisBoot = true。
 */
final class AutoStartStop implements InvocationHandler {
    private static final String FLAG_APP = "/mnt/app/eso/bin/apps/cluster/auto_ss_off";
    private static final String SAFE_APP = "/mnt/app/eso/bin/apps/cluster/safe_mode";
    private static final String SAFE_TMP = "/tmp/vw_hmi_safe_mode";

    private static final long DELAY_MS = 1500L;
    private static final long RETRY_WAIT_MS = 2000L;
    private static final long REARM_OFF_GRACE_MS = 5000L;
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

    // KL15/KL50 点火周期监听（DSIPowerManagement.ATTR_CLAMPSIGNAL = 4）
    private static boolean pmSubscribed;
    private static boolean pmUnavailable;
    private static Object pmSvcObj;
    private static Method pmClearNotif;
    private static DSIListener pmListener;
    private static int[] pmAttrs;
    private static long lastPmSubTryMs;
    private static volatile int lastClamp15 = -1; // -1=未知, 0=熄火, 1=点火
    private static volatile boolean pendingReArm;
    // 仅在本轮只见过“关闭”且从未发过指令时，允许首次真实起动纠正通电阶段的过早完成。
    private static boolean cranking;
    private static boolean sawCrank;
    private static boolean sawEnabled;
    private static volatile long reArmedAtMs;
    private static final Object STATE_LOCK = new Object();

    private AutoStartStop() {}

    static void refreshConfig() {
        boolean safe = new File(SAFE_APP).exists() || new File(SAFE_TMP).exists();
        cfgEnabled = !safe && new File(FLAG_APP).exists();
    }

    /** 由 vwcn-svc 在开机 >= 9s 后周期调用，负责订阅与每点火周期一次性关闭状态机推进。 */
    static void poll(long now) {
        if (unavailable) return;
        if (!subscribed) {
            if (lastSubTryMs != 0L && (now - lastSubTryMs) < 5000L) return;
            lastSubTryMs = now;
            subscribe();
            return;
        }
        if (!pmSubscribed && !pmUnavailable) {
            if (lastPmSubTryMs == 0L || (now - lastPmSubTryMs) >= 5000L) {
                lastPmSubTryMs = now;
                subscribePowerMgmt();
            }
        }
        stepStateMachine(now);
    }

    private static void subscribePowerMgmt() {
        String[] svcNames = new String[] {
            "org.dsi.ifc.powermanagement.DSIPowerManagement",
            "de.vw.mib.dsi.powermanagement.DSIPowerManagement"
        };
        String[] lsnNames = new String[] {
            "org.dsi.ifc.powermanagement.DSIPowerManagementListener",
            "de.vw.mib.dsi.powermanagement.DSIPowerManagementListener"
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

                int aClamp = Reflect.resolveIntConst(sc, "ATTR_CLAMPSIGNAL", 4);
                if (aClamp <= 0) aClamp = 4;
                int[] a = new int[] { aClamp };
                Method ms = Reflect.findNotifMethod(sc, "setNotification");
                Method mc = Reflect.findNotifMethod(sc, "clearNotification");
                if (ms == null) continue;

                DSIListener lsn = (DSIListener) Reflect.newProxy(lc, INSTANCE);
                ms.invoke(svc, new Object[] { a, lsn });

                pmSvcObj = svc;
                pmAttrs = a;
                pmClearNotif = mc;
                pmListener = lsn;
                pmSubscribed = true;
                Log.log("autoss: subscribed " + svcNames[i] + " (clampAttr=" + aClamp + ") for per-KL15 re-arm");
                return;
            } catch (ClassNotFoundException cnf) {
                // 尝试下一个包名
            } catch (Throwable t) {
                Log.log("autoss: sub " + svcNames[i] + " err: " + t);
            }
        }
        if (!anyClassFound) {
            pmUnavailable = true;
            Log.log("autoss: DSIPowerManagement unavailable, falling back to boot-once mode");
        }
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
        boolean doSend = false;
        synchronized (STATE_LOCK) {
            if (doneThisBoot || !cfgEnabled) {
                armedAtMs = 0L;
                return;
            }
            if (lastClamp15 == 0 || cranking || pendingReArm) {
                // KL15 熄火态（含 KL-S 开门提前唤醒 / 短时熄火）：既不发控制指令也不提前锁死 doneThisBoot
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
                        doSend = true;
                    } else {
                        waitingAck = false;
                        doneThisBoot = true;
                        Log.log("autoss: no off-ack after " + attempts + " attempts, stopping for this boot");
                    }
                }
            } else if (ssOk == 1 && curStartStop == 0) {
                // 若本趟点火就绪时启停已处于关闭状态（例如车主前 10s 已手按关闭），标记完成绝不与后续手动重开打架；
                // 重臂后 5s 宽限期内不因残留 false 帧抢先锁死，等待新周期 CAN 网关回传真实启停态
                if (reArmedAtMs == 0L || (now - reArmedAtMs) >= REARM_OFF_GRACE_MS) {
                    armedAtMs = 0L;
                    doneThisBoot = true;
                    Log.log("autoss: already off on ignition -> marking doneThisBoot");
                }
                return;
            } else if (ssOk == 1 && curStartStop == 1) {
                // 就绪且当前启停为开启(true)时，开始 1.5s 静默延迟
                if (armedAtMs == 0L) {
                    armedAtMs = now;
                } else if ((now - armedAtMs) >= DELAY_MS) {
                    doSend = true;
                }
            } else {
                armedAtMs = 0L;
            }
        }
        if (doSend) {
            sendDisable(now);
        }
    }

    private static void sendDisable(long now) {
        if (svcObj == null || mSetEAStartStop == null) {
            doneThisBoot = true;
            Log.log("autoss: setEAStartStop method unavailable");
            return;
        }
        // A callback may have arrived after stepStateMachine released the lock.
        // Reserve the attempt under the lock, never hold it across the DSI call.
        synchronized (STATE_LOCK) {
            if (!cfgEnabled || doneThisBoot || lastClamp15 == 0 || cranking || pendingReArm
                    || ssOk != 1 || curStartStop != 1 || (!waitingAck && armedAtMs == 0L)) return;
            attempts++;
            lastSentAtMs = now;
            waitingAck = true;
        }
        try {
            mSetEAStartStop.invoke(svcObj, new Object[] { Boolean.FALSE });
            Log.log("autoss: sent setEAStartStop(false) attempt #" + attempts);
        } catch (Throwable t) {
            waitingAck = false;
            doneThisBoot = true;
            Log.log("autoss: setEAStartStop failed: " + t);
        }
    }

    static void unsubscribe() {
        if (pmSubscribed) {
            try {
                if (pmSvcObj != null && pmListener != null && pmAttrs != null && pmClearNotif != null) {
                    pmClearNotif.invoke(pmSvcObj, new Object[] { pmAttrs, pmListener });
                }
            } catch (Throwable ig) {}
            pmSubscribed = false;
        }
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
                        int nv = on ? 1 : 0;
                        boolean changed;
                        boolean acked = false;
                        synchronized (STATE_LOCK) {
                            changed = (nv != curStartStop);
                            curStartStop = nv;
                            if (on && lastClamp15 != 0) sawEnabled = true;
                            if (!on && waitingAck) {
                                waitingAck = false;
                                doneThisBoot = true;
                                acked = true;
                            }
                        }
                        if (changed) {
                            Log.log("autoss: EAStartStop -> " + on);
                        }
                        if (acked) {
                            Log.log("autoss: confirmed off via callback");
                        }
                    } else if ("updateClampSignal".equals(name) && args[0] != null) {
                        int c15 = Reflect.readFlag(args[0], "clamp15");
                        int c50 = Reflect.readFlag(args[0], "clamp50");
                        if (c15 == 0 || c15 == 1) {
                            boolean logOff = false;
                            boolean logOn = false;
                            int prev15Log = -1;
                            int ssOkLog = -1;
                            synchronized (STATE_LOCK) {
                                int prev15 = lastClamp15;
                                lastClamp15 = c15;
                                if (c15 == 0) {
                                    // KL15 熄火态（含首次 KL-S 解锁唤醒 c15==0 与行车后熄火 1->0）：
                                    // 清除旧周期残留 curStartStop 并置 pendingReArm；等红灯启停机熄火时 KL15 保持 1 绝不进入此分支
                                    if (prev15 != 0 || !pendingReArm) {
                                        logOff = true;
                                        prev15Log = prev15;
                                    }
                                    pendingReArm = true;
                                    cranking = false;
                                    sawCrank = false;
                                    sawEnabled = false;
                                    curStartStop = -1;
                                    waitingAck = false;
                                    armedAtMs = 0L;
                                } else if (c50 == 1) {
                                    // 先通电再起动时 KL15 不再跳变。保留已执行或车主手动选择的状态。
                                    if (!sawCrank && !sawEnabled && attempts == 0
                                            && curStartStop == 0 && !waitingAck) {
                                        pendingReArm = true;
                                        Log.log("autoss: first crank after accessory off sample");
                                    }
                                    cranking = true;
                                    sawCrank = true;
                                    armedAtMs = 0L;
                                } else if (pendingReArm && (c50 == 0 || !cranking)) {
                                    cranking = false;
                                    // KL15 重新接通且起动机 KL50 已释放：保留打火期间刚到达的新周期 true，仅清可能滞后残留的 false，并开启 5s 宽限窗
                                    pendingReArm = false;
                                    doneThisBoot = false;
                                    attempts = 0;
                                    waitingAck = false;
                                    armedAtMs = 0L;
                                    if (curStartStop == 0) curStartStop = -1;
                                    reArmedAtMs = MonoTick.nowMs();
                                    logOn = true;
                                    ssOkLog = ssOk;
                                } else if (c50 == 0) {
                                    cranking = false;
                                }
                            }
                            if (logOff) {
                                Log.log("autoss: KL15 off (prev=" + prev15Log + ") -> armed for next ignition cycle");
                            } else if (logOn) {
                                Log.log("autoss: KL15 on -> re-armed auto disable (ssOk=" + ssOkLog + ")");
                            }
                        }
                    }
                }
            }
        } catch (Throwable ig) {}
        return Reflect.defaultReturn(method);
    }
}
