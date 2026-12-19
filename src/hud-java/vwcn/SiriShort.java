/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import de.vw.mib.asl.framework.api.dsiproxy.DSIProxy;
import de.vw.mib.asl.framework.api.dsiproxy.DSIProxyFactory;
import java.io.File;
import java.io.FileInputStream;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.util.Hashtable;
import org.dsi.ifc.base.DSIListener;

/**
 * 方向盘语音键短按直接唤起手机 Siri（可选功能，默认关闭）。
 *
 * v25.0 P0/P1 根治：
 * 1. 仅在 cpSvc != null && mSiriAction != null 时才置 cpResolved = true，
 *    根治开机 9s 服务尚未就绪导致一次失败永久锁死的问题；
 * 2. 在 unsubscribe() 中严格配对清理 DSICarPlayListener，消除监听器泄漏；
 * 3. 回调线程严格零 Flash stat()：由 vwcn-svc 每 2s 刷新 volatile boolean 配置与在线态缓存；
 * 4. 触发动作投递给统一 vwcn-svc 工作线程执行，绝不再每次按键 new Thread；
 * 5. 冷却与短按时长全部改用 MonoTick.nowMs()，DSI 失败回退走 UdpBridge.sendCmd("siri #N")。
 */
final class SiriShort implements InvocationHandler {
    private static final String FLAG_APP = "/mnt/app/eso/bin/apps/cluster/siri_short";
    private static final String FLAG_TMP = "/tmp/vwcn_siri_short";
    private static final String SAFE_APP = "/mnt/app/eso/bin/apps/cluster/safe_mode";
    private static final String SAFE_TMP = "/tmp/vw_hmi_safe_mode";
    private static final String PROP_VOICE_PTT_HOOKED = "vw.ptt.siri.hooked";
    private static final long SHORT_MAX_MS = 600L; // 适配 100ms MonoTick 步进（约 500~600ms 上限）
    private static final long COOLDOWN_MS = 1200L;

    private static final SiriShort INSTANCE = new SiriShort();

    // 由 vwcn-svc 每 2s 刷新的开关与在线状态缓存（回调线程纯读 volatile，零 Flash stat）
    private static volatile boolean cfgEnabled;
    private static volatile boolean cfgCpFileOnline;

    private Class kpCls;
    private Object kp;
    private Method mSetNotif;
    private Method mClearNotif;
    private DSIListener listener;
    private int[] attrs;
    private boolean subscribed;

    private Hashtable voiceKeys;
    private Hashtable kstNames;
    private final Hashtable downAt = new Hashtable();
    private final Hashtable longSeen = new Hashtable();
    private long lastTriggerMono;
    private int cmdSeq;

    // 反射缓存的 DSICarPlay 服务、方法与配对清理的在线监听器
    private boolean cpResolved;
    private Object cpSvc;
    private Method mSiriAction;
    private Method mCpClear;
    private DSIListener cpLsn;
    private int[] cpLsnAttrs;
    private boolean cpLsnSubscribed;
    private int actDown = 1;
    private int actUp = 2;
    private volatile int cpDevCount = -1;

    // 投递给 vwcn-svc 执行的异步动作标志
    private volatile boolean pendingTrigger;
    private volatile String pendingTriggerInfo = "";
    private boolean yieldLogged;

    private SiriShort() {}

    /** 检测同 JVM 内槽位 99 VWVoiceClimate.PttSiriInterceptor 是否已接管方向盘语音键，避免双触发打架。 */
    static boolean isDelegatedToVoiceBridge() {
        try {
            return "1".equals(System.getProperty(PROP_VOICE_PTT_HOOKED));
        } catch (Throwable ignored) {
            return false;
        }
    }

    /** 由 vwcn-svc 每 2s 调用：刷新 Flash 开关缓存与 CarPlay 在线状态缓存。 */
    static void refreshConfig() {
        boolean safe = new File(SAFE_APP).exists() || new File(SAFE_TMP).exists();
        cfgEnabled = !safe && (new File(FLAG_APP).exists() || new File(FLAG_TMP).exists());
        cfgCpFileOnline = stateFileSessionActive() || clStatusAlive();
    }

    /** 由 vwcn-svc 在开机 >= 9s 后周期调用：管理订阅并在需要时补解析 DSICarPlay。 */
    static void pollService() {
        INSTANCE.stepService();
    }

    /** 由 vwcn-svc 唤醒后立即执行挂起的 Siri 动作（0 new Thread）。 */
    static void executePendingAction() {
        INSTANCE.runPendingTrigger();
    }

    static void shutdown() {
        if (INSTANCE.subscribed) {
            INSTANCE.unsubscribe();
        }
    }

    private void stepService() {
        boolean want = cfgEnabled;
        if (want && !subscribed) {
            subscribe();
        } else if (!want && subscribed) {
            unsubscribe();
        } else if (subscribed && !cpResolved) {
            // 开机早期 CarPlay 服务尚未就绪时温和重探，直到成功绑定
            resolveCarPlayService();
        }
        runPendingTrigger();
    }

    private static boolean stateFileSessionActive() {
        File f = new File("/tmp/cluster_cp.state");
        if (!f.exists() || f.length() < 12L) return false;
        FileInputStream in = null;
        try {
            in = new FileInputStream(f);
            byte[] buf = new byte[256];
            int n = in.read(buf);
            if (n > 0) {
                String head = new String(buf, 0, n);
                // 外部 8080 /api/nav/push 注入带 @ext_nav 头，并非真实苹果 CarPlay 在线
                if (head.indexOf("@ext_nav") >= 0) return false;
                if (head.indexOf("session_active:b:true") >= 0) return true;
            }
        } catch (Throwable ig) {
        } finally {
            if (in != null) try { in.close(); } catch (Throwable ig) {}
        }
        return false;
    }

    private static boolean clStatusAlive() {
        File st = new File("/tmp/cl_status");
        if (!st.exists() || st.length() <= 10L) return false;
        long age = System.currentTimeMillis() - st.lastModified();
        return age >= -5000L && age < 15000L;
    }

    /** 回调线程调用：纯内存读 volatile，零文件 I/O。 */
    private boolean carplayOnlineFast() {
        if (cpDevCount > 0) return true;
        if (Rebind.streamHold != null) return true;
        return cfgCpFileOnline;
    }

    private void loadVoiceConsts() {
        if (voiceKeys != null) return;
        voiceKeys = new Hashtable();
        kstNames = new Hashtable();
        String[] clsNames = new String[] {
            "org.dsi.ifc.keypanel.Constants",
            "org.dsi.ifc.keypanel.DSIKeyPanel"
        };
        for (int c = 0; c < clsNames.length; c++) {
            try {
                Class cls = Class.forName(clsNames[c]);
                Field[] fs = cls.getFields();
                for (int i = 0; i < fs.length; i++) {
                    Field f = fs[i];
                    if (f.getType() != Integer.TYPE) continue;
                    String n = f.getName();
                    int v = f.getInt(null);
                    Integer key = new Integer(v);
                    if (n.startsWith("KST_") && !kstNames.containsKey(key)) {
                        kstNames.put(key, n);
                    } else if (n.startsWith("KEY_")) {
                        String u = n.toUpperCase();
                        if (u.indexOf("PTT") >= 0 || u.indexOf("VOICE") >= 0
                            || u.indexOf("SPEECH") >= 0 || u.indexOf("SDS") >= 0) {
                            if (!voiceKeys.containsKey(key)) voiceKeys.put(key, n);
                        }
                    }
                }
            } catch (Throwable t) {
                Log.log("siri consts " + clsNames[c] + ": " + t);
            }
        }
        Log.log("siri: loaded voiceKeys=" + voiceKeys.size() + " kst=" + kstNames.size());
    }

    private void subscribe() {
        try {
            loadVoiceConsts();
            if (voiceKeys.size() == 0) {
                Log.log("siri: no KEY_PTT/VOICE constants found, skipping subscribe");
                return;
            }
            if (kpCls == null) kpCls = Class.forName("org.dsi.ifc.keypanel.DSIKeyPanel");
            Class kplCls = Class.forName("org.dsi.ifc.keypanel.DSIKeyPanelListener");
            if (attrs == null) {
                int aKey = Reflect.resolveIntConst(kpCls, "ATTR_KEY2", -1);
                if (aKey < 0) return;
                attrs = new int[] { aKey };
            }
            if (kp == null) {
                DSIProxy p = DSIProxyFactory.getDSIProxyAPI().getDSIProxy();
                if (p != null) kp = p.getService(null, kpCls);
            }
            if (kp == null) return;
            if (mSetNotif == null) mSetNotif = Reflect.findNotifMethod(kpCls, "setNotification");
            if (mClearNotif == null) mClearNotif = Reflect.findNotifMethod(kpCls, "clearNotification");
            if (mSetNotif == null) return;
            if (listener == null) {
                listener = (DSIListener) Reflect.newProxy(kplCls, this);
            }
            mSetNotif.invoke(kp, new Object[] { attrs, listener });
            subscribed = true;
            resolveCarPlayService();
            Log.log("siri: subscribed to DSIKeyPanel ATTR_KEY2");
        } catch (Throwable t) {
            Log.log("siri subscribe failed: " + t);
        }
    }

    private void unsubscribe() {
        try {
            if (kp != null && listener != null && attrs != null && mClearNotif != null) {
                mClearNotif.invoke(kp, new Object[] { attrs, listener });
            }
        } catch (Throwable t) {
            Log.log("siri clear keypanel failed: " + t);
        }
        // 配对清理 DSICarPlayListener，防止多次开关泄漏监听器
        try {
            if (cpLsnSubscribed && cpSvc != null && cpLsn != null && cpLsnAttrs != null && mCpClear != null) {
                mCpClear.invoke(cpSvc, new Object[] { cpLsnAttrs, cpLsn });
            }
        } catch (Throwable t) {
            Log.log("siri clear carplay listener failed: " + t);
        }
        cpLsnSubscribed = false;
        cpResolved = false;
        subscribed = false;
        downAt.clear();
        longSeen.clear();
        Log.log("siri: unsubscribed");
    }

    private void resolveCarPlayService() {
        if (cpResolved && cpSvc != null && mSiriAction != null) return;
        String[] svcNames = new String[] {
            "org.dsi.ifc.carplay.DSICarPlay",
            "org.dsi.ifc.carplay.DSICarplay"
        };
        DSIProxy p;
        try {
            p = DSIProxyFactory.getDSIProxyAPI().getDSIProxy();
        } catch (Throwable t) {
            return;
        }
        if (p == null) return;

        for (int i = 0; i < svcNames.length; i++) {
            try {
                Class c = Class.forName(svcNames[i]);
                Object svc = p.getService(null, c);
                if (svc == null) continue;
                Method[] ms = c.getMethods();
                for (int j = 0; j < ms.length; j++) {
                    String mn = ms[j].getName();
                    Class[] pt = ms[j].getParameterTypes();
                    if ((mn.equalsIgnoreCase("requestSIRIAction") || mn.equalsIgnoreCase("requestSiriAction"))
                        && pt.length == 1 && pt[0] == Integer.TYPE) {
                        cpSvc = svc;
                        mSiriAction = ms[j];
                        Log.log("siri: bound " + svcNames[i] + "." + mn + "(int)");
                        break;
                    }
                }
                // 读取标准 SIRIACTION 常量
                try {
                    Class cc = Class.forName("org.dsi.ifc.carplay.Constants");
                    Field[] fs = cc.getFields();
                    for (int k = 0; k < fs.length; k++) {
                        if (fs[k].getType() != Integer.TYPE) continue;
                        String fn = fs[k].getName().toUpperCase();
                        if (fn.indexOf("SIRIACTION") >= 0) {
                            int v = fs[k].getInt(null);
                            if (fn.indexOf("BUTTONDOWN") >= 0 || fn.indexOf("START") >= 0) actDown = v;
                            else if (fn.indexOf("BUTTONUP") >= 0 || fn.indexOf("STOP") >= 0) actUp = v;
                        }
                    }
                } catch (Throwable ig) {}

                // 订阅 DSICarPlayListener 以支持不装仪表地图时的在线检测，并保存清理句柄
                if (!cpLsnSubscribed) {
                    try {
                        Class cplCls = Class.forName(svcNames[i] + "Listener");
                        int attrId = Reflect.resolveIntConst(c, "ATTR_DEVICELIST", -1);
                        if (attrId < 0) attrId = Reflect.resolveIntConst(c, "ATTR_DEVICECONFIGURATION", -1);
                        if (attrId > 0) {
                            int[] ca = new int[] { attrId };
                            Method mCpSet = Reflect.findNotifMethod(c, "setNotification");
                            Method mCpClr = Reflect.findNotifMethod(c, "clearNotification");
                            if (mCpSet != null) {
                                DSIListener lsn = (DSIListener) Reflect.newProxy(cplCls, new InvocationHandler() {
                                    public Object invoke(Object prx, Method md, Object[] ag) throws Throwable {
                                        String mn2 = md.getName();
                                        if (Reflect.isObjectMethod(mn2)) {
                                            return Reflect.handleObjectMethod(prx, mn2, ag, "vwcn.SiriShort.CPListener");
                                        }
                                        try {
                                            if ("updateDeviceList".equals(mn2) && ag != null && ag.length >= 1) {
                                                if (ag[0] instanceof Object[]) cpDevCount = ((Object[]) ag[0]).length;
                                                else cpDevCount = (ag[0] != null) ? 1 : 0;
                                            } else if ("updateDeviceConfiguration".equals(mn2) && ag != null && ag.length >= 2) {
                                                int vf = (ag[1] instanceof Number) ? ((Number) ag[1]).intValue() : 0;
                                                cpDevCount = (vf == 1 && ag[0] != null) ? 1 : 0;
                                            }
                                        } catch (Throwable ig3) {}
                                        return Reflect.defaultReturn(md);
                                    }
                                });
                                mCpSet.invoke(svc, new Object[] { ca, lsn });
                                cpLsn = lsn;
                                cpLsnAttrs = ca;
                                mCpClear = mCpClr;
                                cpLsnSubscribed = true;
                                Log.log("siri: subscribed to " + svcNames[i] + " online state");
                            }
                        }
                    } catch (Throwable ig) {}
                }
                if (cpSvc != null && mSiriAction != null) {
                    cpResolved = true;
                    Log.log("siri: dsi ready=true down=" + actDown + " up=" + actUp);
                    return;
                }
            } catch (Throwable ig) {}
        }
    }

    private void enqueueSiri(String keyInfo) {
        long now = MonoTick.nowMs();
        if ((now - lastTriggerMono) < COOLDOWN_MS) return;
        lastTriggerMono = now;
        pendingTriggerInfo = keyInfo;
        pendingTrigger = true;
        Log.log("siri: short press on " + keyInfo + " -> queued for worker");
        ServiceWorker.notifyNow();
    }

    private void runPendingTrigger() {
        if (!pendingTrigger) return;
        pendingTrigger = false;
        if (isDelegatedToVoiceBridge()) {
            if (!yieldLogged) {
                yieldLogged = true;
                Log.log("siri: yielded to VWVoiceClimate PttSiriInterceptor (vw.ptt.siri.hooked=1)");
            }
            return;
        }
        try {
            resolveCarPlayService();
            boolean dsiOk = false;
            if (cpSvc != null && mSiriAction != null) {
                mSiriAction.invoke(cpSvc, new Object[] { new Integer(actDown) });
                Thread.sleep(120L);
                mSiriAction.invoke(cpSvc, new Object[] { new Integer(actUp) });
                dsiOk = true;
                Log.log("siri: DSICarPlay tap sent (" + actDown + "->" + actUp + ") [" + pendingTriggerInfo + "]");
            }
            if (!dsiOk) {
                UdpBridge.sendCmd("siri #" + (++cmdSeq));
                Log.log("siri: fallback cmd sent #" + cmdSeq);
            }
        } catch (Throwable ex) {
            Log.log("siri trigger error: " + ex);
        }
    }

    public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
        String name = method.getName();
        if (Reflect.isObjectMethod(name)) {
            return Reflect.handleObjectMethod(proxy, name, args, "vwcn.SiriShort");
        }
        try {
            if ("updateKey2".equals(name) && args != null && args.length >= 5 && cfgEnabled) {
                if (isDelegatedToVoiceBridge()) {
                    if (!yieldLogged) {
                        yieldLogged = true;
                        Log.log("siri: yielded to VWVoiceClimate PttSiriInterceptor (vw.ptt.siri.hooked=1)");
                    }
                    return Reflect.defaultReturn(method);
                }
                int kbd = ((Integer) args[0]).intValue();
                int key = ((Integer) args[1]).intValue();
                int st = ((Integer) args[2]).intValue();
                int valid = ((Integer) args[4]).intValue();
                if (valid == 1) {
                    String kn = (String) voiceKeys.get(new Integer(key));
                    if (kn != null && carplayOnlineFast()) {
                        String stName = (String) kstNames.get(new Integer(st));
                        String id = kbd + ":" + key;
                        long now = MonoTick.nowMs();
                        if ("KST_PRESSED".equals(stName)) {
                            downAt.put(id, new Long(now));
                            longSeen.remove(id);
                        } else if (stName != null && (stName.indexOf("LONG") >= 0 || stName.indexOf("ULTRA") >= 0)) {
                            longSeen.put(id, Boolean.TRUE);
                        } else if ("KST_SHORT".equals(stName)) {
                            if (longSeen.get(id) == null) enqueueSiri(kn);
                        } else if ("KST_RELEASED".equals(stName)) {
                            Long t0 = (Long) downAt.remove(id);
                            Object wasLong = longSeen.remove(id);
                            if (t0 != null && wasLong == null) {
                                long dt = now - t0.longValue();
                                // 100ms MonoTick 粒度下极快短按 dt 可能为 0ms，配合 !wasLong 安全放行
                                if (dt >= 0L && dt <= SHORT_MAX_MS) {
                                    enqueueSiri(kn + " dt=" + dt + "ms");
                                }
                            }
                        }
                    }
                }
            }
        } catch (Throwable ex) {
            Log.log("siri invoke error: " + ex);
        }
        return Reflect.defaultReturn(method);
    }
}
