/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import de.vw.mib.asl.framework.api.dsiproxy.DSIProxy;
import de.vw.mib.asl.framework.api.dsiproxy.DSIProxyFactory;
import de.vw.mib.display.DisplayManagementResponse;
import de.vw.mib.display.DisplayManagementService;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileWriter;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.util.StringTokenizer;
import java.util.Vector;
import org.dsi.ifc.base.DSIListener;
import org.osgi.framework.BundleContext;
import org.osgi.framework.ServiceReference;

/**
 * 仪表显示层（Display 4）调度与抢屏恢复守卫线程（vwcn-rebind）。
 *
 * v25.0 P0/P1 根治：
 * 1. 彻底删除途锐固件必抛 NPE 的 getActiveDisplayables(4) 与 DisplayManager 依赖；
 * 2. 所有 DisplayManagementService 获取均在 finally 中严格配对 bctx.ungetService(r)，杜绝引用泄漏；
 * 3. 移除已退役的 v23_force_vis0 / v23_keep_vis1 兼容分支；
 * 4. 增加 Display 4 安全上下文保护：处于 R 挡或 360 泊车活跃态时绝不强抢覆盖，
 *    对 activeContext(ctxId, 4) 记录未知上下文并谨慎让位；
 * 5. 共享单一 DSIDisplayManagementListener：同时向 TurnAssist360 转发 Display 0 事件；
 * 6. 全部冷却与轮询时间改用 MonoTick.nowMs()，支持 Activator.stop() 优雅退出。
 */
public final class Rebind implements Runnable {
    static volatile boolean stop;
    static BundleContext bctx;
    static final int MAIN_DISPLAY = 0;
    static final int CLUSTER_DISPLAY = 4;
    static final int DISP = 33;
    static final String DM_SVC_NAME = "de.vw.mib.display.DisplayManagementService";

    private static Thread rebindThread;

    static String DEFAULT_SEQ = "33;vis1;rate10;st";
    static volatile int[] hold;
    static volatile int[] streamHold;
    static volatile boolean overlayMode;
    // Idle has a manual return target, but no live phone video to restore.
    static volatile boolean idleMode;
    // #32/#56: 冷启发出 idle58,33 时若原厂地图 33 尚未就绪（vis1/st 抛异常），允许在 60s 窗口内等原厂初始化完成：
    //   - 连续空列表 [] 不是用户手动切页，保留冷启重试额度（最多 5 次）防止 #56 0.7s 内连发 3 次 [] 误退回原车；
    //   - 原厂 [33] 首次就绪仅消费单次补发置顶；一旦收到完整 [58,33] 确认或切非 33 原车页即刻撤除主动探测，不破坏手动让权；
    //   - 独立 empty-list 守卫贯穿完整 60s 窗口：避免 #56 在 34~37s 探测就绪 / [58,33] / 先行 [33] 后，46~47s 仍被原厂冷启 [] 顶回原车地图。
    static volatile boolean idleBootPending;
    static volatile boolean idleBootReassertOnce;
    static volatile int idleBootRetries;
    static volatile long idleBootDeadlineMono;
    static volatile long idleBootEmptyGuardUntilMono;
    static final long IDLE_BOOT_WINDOW_MS = 60000L;
    static final int IDLE_BOOT_MAX_RETRIES = 5;
    static final long IDLE_BOOT_PROBE_MS = 2000L;
    static boolean nativeReplacedIdle(int[] ids) {
        return idleMode && ids != null && ids.length == 1 && ids[0] == DISP;
    }
    static volatile boolean userNative;
    static volatile boolean toggleRequested;
    static final long HOLD_FALLBACK_MS = 5000L;
    static final File TOGGLE_FILE = new File("/tmp/vwcn_toggle");
    static final File NATIVE_FLAG = new File("/tmp/vwcn_user_native");
    static File nativeFlagFile = NATIVE_FLAG;

    // 反射缓存的 MapViewerClusterService（仅低频 vis/st 命令使用，消除 5 个原厂桩类）
    private static Object mvcObj;
    private static Class mvcIface;

    // 共享事件驱动监听器状态
    static volatile boolean dsiWatchInstalled;
    static volatile boolean dsiWatchConfirmed;
    static final Object RESTORE_LOCK = new Object();
    static volatile boolean restoreNeeded;
    static volatile boolean restoreFromCtx;
    static volatile int lastCtxId = -1;
    static volatile String lastSeenCluster;
    static volatile long lastAssertMono;
    static volatile long lastCtxCheckMono;
    static volatile int lastHoldRate = 30;
    private static int ctxLogCnt;
    private static long lastCtxLogMono;
    private static int fallbackHoldCnt;
    // 显示序列仅由 vwcn-rebind 消费。泊车期间用后到的渲染器目标替换旧目标。
    private static volatile String deferredDisplay;

    static String applied = "";
    static String appliedToggle = "";

    public static synchronized void start(BundleContext c) {
        bctx = c;
        if (rebindThread != null && rebindThread.isAlive()) return;
        stop = false;
        rebindThread = new Thread(new Rebind(), "vwcn-rebind");
        rebindThread.setDaemon(true);
        rebindThread.start();
    }

    static synchronized void stopThread() {
        stop = true;
        Thread t = rebindThread;
        if (t != null) t.interrupt();
        rebindThread = null;
    }

    static String list(int[] a) {
        if (a == null) return "null";
        StringBuffer b = new StringBuffer("[");
        for (int i = 0; i < a.length; i++) {
            if (i > 0) b.append(',');
            b.append(a[i]);
        }
        return b.append(']').toString();
    }

    private static void setNativeFlag(boolean on) {
        File flag = nativeFlagFile;
        if (flag == null) return;
        FileWriter fw = null;
        try {
            if (on) {
                fw = new FileWriter(flag);
                fw.write("1\n");
                fw.close();
                fw = null;
            } else if (flag.exists()) {
                flag.delete();
            }
        } catch (Throwable ig) {
        } finally {
            if (fw != null) try { fw.close(); } catch (Throwable ig) {}
        }
    }

    /** Display 4 安全保护：倒车 R 挡或 360 泊车活跃态时，严禁强抢仪表显示层。 */
    static boolean isDisplay4Protected() {
        return Dash.isGearProtected() || TurnAssist360.isParkingActive();
    }

    static boolean hasDeferredDisplay() {
        return deferredDisplay != null;
    }

    private static boolean deferIfProtected(String seq) {
        if (!isDisplay4Protected()) return false;
        deferredDisplay = seq;
        toggleRequested = false; // 新目标覆盖此前还未执行的切换
        return true;
    }

    static boolean resumeDisplay() {
        String seq = deferredDisplay;
        if (seq == null || isDisplay4Protected()) return false;
        deferredDisplay = null;
        if (!rebind(seq)) deferredDisplay = seq;
        return true;
    }

    private static boolean isActivePrefix(int[] actual, int[] target) {
        if (target == null || target.length == 0) return actual == null || actual.length == 0;
        if (actual == null || actual.length == 0 || actual.length > target.length) return false;
        for (int i = 0; i < actual.length; i++) {
            if (actual[i] != target[i]) return false;
        }
        return true;
    }

    static void handleClusterDisplayables(int[] ids) {
        int[] h = hold;
        if (h == null) return;
        boolean replacedIdle = false;
        boolean coldBootReassert = false;
        boolean fullConfirmDuringBoot = false;
        int bootRetryNo = 0;
        synchronized (RESTORE_LOCK) {
            if (hold == h) {
                if (idleMode && idleBootPending && ids != null && ids.length == h.length && isActivePrefix(ids, h)) {
                    // 完整收到 [58,33] 同屏确认：停止主动探测，但保留 empty-list 守卫至 60s 窗口结束，防止 #56 晚到 [] 误清 hold
                    idleBootPending = false;
                    fullConfirmDuringBoot = true;
                }
                if (!isDisplay4Protected() && idleMode && (nativeReplacedIdle(ids) || !isActivePrefix(ids, h))) {
                    boolean isEmpty = (ids == null || ids.length == 0);
                    boolean isOem33 = nativeReplacedIdle(ids);
                    long nowMono = MonoTick.nowMs();
                    boolean emptyGuarded = isEmpty && idleBootEmptyGuardUntilMono > 0L
                        && nowMono <= idleBootEmptyGuardUntilMono;
                    boolean oem33Guarded = isOem33 && idleBootPending
                        && nowMono <= idleBootDeadlineMono;
                    if ((emptyGuarded || oem33Guarded) && idleBootRetries < IDLE_BOOT_MAX_RETRIES) {
                        // 冷启窗口内：
                        //   - 收到空列表 []（如 #56 0.7s 内连发 3 次 [] 或 46~47s 晚到 []）不是用户切页，在 60s 守卫与重试额度内保住 hold；
                        //   - 收到原厂导航首次就绪 [33] 仅做一次补发并结束 idleBootPending，避免与后续手动切原车冲突（保留 empty-list 守卫）。
                        bootRetryNo = ++idleBootRetries;
                        if (isOem33) {
                            idleBootPending = false;
                        }
                        if (idleBootRetries >= IDLE_BOOT_MAX_RETRIES) {
                            idleBootPending = false;
                            idleBootEmptyGuardUntilMono = 0L;
                        }
                        idleBootReassertOnce = true;
                        restoreNeeded = true;
                        lastSeenCluster = list(ids);
                        restoreFromCtx = false;
                        coldBootReassert = true;
                    } else {
                        // 原车地图 [33] 或其他原车页已接管待机屏：清 hold 防上下键后台盲切皮肤，
                        // 并同步写 /tmp/vwcn_user_native 让 v23_idle 休眠并放行独立越野。
                        idleBootPending = false;
                        idleBootEmptyGuardUntilMono = 0L;
                        idleBootReassertOnce = false;
                        idleBootRetries = 0;
                        hold = null;
                        userNative = true;
                        setNativeFlag(true);
                        restoreNeeded = false;
                        restoreFromCtx = false;
                        toggleRequested = false;
                        replacedIdle = true;
                    }
                } else {
                    restoreNeeded = !isActivePrefix(ids, h);
                    lastSeenCluster = restoreNeeded ? list(ids) : null;
                    restoreFromCtx = false;
                }
            }
        }
        if (fullConfirmDuringBoot) {
            Log.log("rebind: full " + list(ids) + " seen during idle cold-boot (probe done, empty-list guard kept)");
        }
        if (coldBootReassert) {
            Log.log("rebind: OEM " + list(ids) + " during idle cold-boot (try " + bootRetryNo + "/" + IDLE_BOOT_MAX_RETRIES + ") -> scheduling idle re-assert");
        } else if (replacedIdle) {
            Log.log("rebind: OEM page " + list(ids) + " replaced idle -> hold cleared, userNative=true");
        }
    }

    static synchronized void ensureDsiWatcher() {
        if (dsiWatchInstalled) return;
        try {
            DSIProxy p = DSIProxyFactory.getDSIProxyAPI().getDSIProxy();
            if (p == null) {
                Log.log("rebind: DSIProxy null, will retry (fallback active)");
                return;
            }
            Class lsnCls = Class.forName("org.dsi.ifc.displaymanagement.DSIDisplayManagementListener");
            Class targetCls = Class.forName("de.vw.mib.genericevents.Target");
            DSIListener dsiLsn = (DSIListener) Reflect.newProxy(lsnCls, new InvocationHandler() {
                public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
                    String name = m.getName();
                    if (Reflect.isObjectMethod(name)) {
                        return Reflect.handleObjectMethod(proxy, name, args, "vwcn.Rebind.DMListener");
                    }
                    try {
                        if ("showDisplayablesResult".equals(name) && args != null && args.length >= 2
                            && args[0] instanceof Number && args[1] instanceof int[]) {
                            int did = ((Number) args[0]).intValue();
                            int[] ids = (int[]) args[1];
                            if (did == MAIN_DISPLAY) {
                                // 向 360 低速转向联动同步中控 Display 0 实时窗口层
                                TurnAssist360.onDisplay0Changed(ids);
                            } else if (did == CLUSTER_DISPLAY) {
                                if (!dsiWatchConfirmed) {
                                    dsiWatchConfirmed = true;
                                    Log.log("rebind: DSI display 4 watcher confirmed active " + list(ids));
                                }
                                handleClusterDisplayables(ids);
                            }
                        } else if ("activeContext".equals(name) && args != null && args.length >= 2
                            && args[0] instanceof Number && args[1] instanceof Number) {
                            int ctxId = ((Number) args[0]).intValue();
                            int did = ((Number) args[1]).intValue();
                            long nowMono = MonoTick.nowMs();
                            if (did == CLUSTER_DISPLAY && hold != null
                                && (nowMono - lastAssertMono) >= 600L
                                && (nowMono - lastCtxCheckMono) >= 600L) {
                                ctxLogCnt++;
                                if (ctxLogCnt <= 10 || (nowMono - lastCtxLogMono) >= 5000L) {
                                    lastCtxLogMono = nowMono;
                                    Log.log("rebind: display 4 activeContext=" + ctxId
                                        + " (#" + ctxLogCnt + ", protected=" + (isDisplay4Protected() ? 1 : 0) + ")");
                                }
                                // 谨慎让位：R 挡/泊车态绝不触发抢屏；非保护态记录未知上下文后由主循环复核
                                if (!isDisplay4Protected()) {
                                    synchronized (RESTORE_LOCK) {
                                        if (!restoreNeeded) {
                                            lastCtxId = ctxId;
                                            lastSeenCluster = "ctx=" + ctxId;
                                            restoreFromCtx = true;
                                            restoreNeeded = true;
                                        }
                                    }
                                }
                            }
                        }
                    } catch (Throwable ig) {}
                    return Reflect.defaultReturn(m);
                }
            });
            Method mAdd = Reflect.findPublicMethod(p.getClass(), "addResponseListener",
                new Class[] { targetCls, Class.class, DSIListener.class });
            if (mAdd == null) throw new NoSuchMethodException("addResponseListener");
            try {
                mAdd.invoke(p, new Object[] { null, lsnCls, dsiLsn });
                dsiWatchInstalled = true;
                Log.log("rebind: DSIDisplayManagementListener registered (null target)");
            } catch (Throwable t1) {
                Object dummyTarget = Reflect.newProxy(targetCls, new InvocationHandler() {
                    public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
                        String n = m.getName();
                        if (Reflect.isObjectMethod(n)) {
                            return Reflect.handleObjectMethod(proxy, n, args, "vwcn.Rebind.Target");
                        }
                        if (m.getReturnType() == Integer.TYPE) return new Integer(0x7777);
                        return Reflect.defaultReturn(m);
                    }
                });
                mAdd.invoke(p, new Object[] { dummyTarget, lsnCls, dsiLsn });
                dsiWatchInstalled = true;
                Log.log("rebind: DSIDisplayManagementListener registered (proxy target)");
            }
        } catch (Throwable t) {
            Log.log("rebind: DSI watcher unavailable (" + t + "), using fallback hold");
        }
    }

    static void requestToggle(String reason) {
        if (streamHold == null) {
            Log.log("switch: ignored (" + reason + "), no active CarPlay stream");
            return;
        }
        Log.log("switch: requested (" + reason + ") cur=" + (userNative ? "native" : "carplay")
            + (overlayMode ? "+overlay" : ""));
        toggleRequested = true;
    }

    static void restoreCarPlayOnNavStart() {
        if (!idleMode && userNative && streamHold != null) {
            Log.log("switch: new CarPlay guidance started -> auto restore CarPlay map");
            toggleRequested = true;
        }
    }

    private static String csv(int[] a) {
        StringBuffer b = new StringBuffer();
        for (int i = 0; i < a.length; i++) {
            if (i > 0) b.append(',');
            b.append(a[i]);
        }
        return b.toString();
    }

    private static void applyToggle() {
        if (isDisplay4Protected() || hasDeferredDisplay()) {
            toggleRequested = true;
            return;
        }
        int[] sh = streamHold;
        if (sh == null) {
            Log.log("switch: aborted, stream ended");
            return;
        }
        if (!userNative) {
            synchronized (RESTORE_LOCK) {
                idleBootPending = false;
                idleBootDeadlineMono = 0L;
                idleBootEmptyGuardUntilMono = 0L;
                idleBootReassertOnce = false;
                idleBootRetries = 0;
                userNative = true;
                setNativeFlag(true);
                overlayMode = false;
                hold = null;
                restoreNeeded = false;
                restoreFromCtx = false;
            }
            Log.log("switch: CarPlay -> native map");
            rebind("33;vis1;rate10;st");
        } else {
            boolean wasOverlay = overlayMode;
            userNative = false;
            setNativeFlag(false);
            overlayMode = false;
            if (wasOverlay) {
                // 连 CarPlay 切原车地图叠框态返回 CarPlay：先释放透明叠加窗 58 回到 [33]，
                // 由 clusterd 在 ~1.5-2s 内停 overlay、重启 CarPlay 渲染器并发 hold58,33 接回（保留 streamHold）。
                hold = null;
                Log.log("switch: native+overlay -> CarPlay map (waiting clusterd restart renderer)");
                rebind("33;rate10;st");
            } else {
                int r = lastHoldRate >= 10 ? lastHoldRate : 30;
                // v25.0: 已彻底移除退役的 vis0，永不使原车地图状态机卡死 inst=1
                Log.log("switch: native -> CarPlay map " + list(sh) + " rate" + r);
                rebind((idleMode ? "idle" : "hold") + csv(sh) + ";rate" + r + ";st");
            }
        }
    }

    static int[] parse(String g) {
        g = g.trim();
        if (g.length() == 0) return new int[0];
        StringTokenizer t = new StringTokenizer(g, ",");
        int[] r = new int[t.countTokens()];
        for (int i = 0; i < r.length; i++) r[i] = Integer.parseInt(t.nextToken().trim());
        return r;
    }

    private static Object ensureMvc() throws Exception {
        if (mvcObj != null) return mvcObj;
        Class facCls = Class.forName("de.vw.mib.asl.api.navigation.ASLNavigationFactory");
        Class apiIface = Class.forName("de.vw.mib.asl.api.navigation.ASLNavigationAPI");
        Class lsnIface = Class.forName("de.vw.mib.asl.api.navigation.map.instrumentcluster.MapViewerClusterListener");
        mvcIface = Class.forName("de.vw.mib.asl.api.navigation.map.instrumentcluster.MapViewerClusterService");

        Object navApi = facCls.getMethod("getNavigationApi", new Class[0]).invoke(null, new Object[0]);
        if (navApi == null) return null;
        Object lsnProxy = Reflect.newProxy(lsnIface, new InvocationHandler() {
            public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
                String n = m.getName();
                if (Reflect.isObjectMethod(n)) {
                    return Reflect.handleObjectMethod(proxy, n, args, "vwcn.Rebind.MVCListener");
                }
                return Reflect.defaultReturn(m);
            }
        });
        Method mGetSvc = apiIface.getMethod("getMapViewerClusterService", new Class[] { lsnIface });
        mvcObj = mGetSvc.invoke(navApi, new Object[] { lsnProxy });
        return mvcObj;
    }

    private static Object callMvc(String methodName) throws Exception {
        Object mvc = ensureMvc();
        if (mvc == null || mvcIface == null) return null;
        Method m = mvcIface.getMethod(methodName, new Class[0]);
        return m.invoke(mvc, new Object[0]);
    }

    private static boolean isOemMapClusterReady() {
        try {
            Object v = callMvc("getMapViewerClusterVisibility");
            return v != null;
        } catch (Throwable t) {
            return false;
        }
    }

    /** 严格配对 getService / finally ungetService 执行单次 showDisplayables(4, ids)。
     *  调用前在 RESTORE_LOCK 下复核 hold 仍为预期目标（必要时复核 !userNative），防止覆盖并发手动切页。 */
    static boolean showClusterDisplayablesIfHeld(int[] ids, boolean requireNotUserNative) {
        BundleContext ctx = bctx;
        if (ctx == null || ids == null) return false;
        ServiceReference r = ctx.getServiceReference(DM_SVC_NAME);
        if (r == null) return false;
        try {
            DisplayManagementService s = (DisplayManagementService) ctx.getService(r);
            if (s == null) return false;
            synchronized (RESTORE_LOCK) {
                if (hold != ids || (requireNotUserNative && userNative)) {
                    return false;
                }
                if (isDisplay4Protected()) {
                    if (idleMode && !userNative) idleBootReassertOnce = true;
                    restoreNeeded = true;
                    return false;
                }
            }
            s.showDisplayables(CLUSTER_DISPLAY, ids);
            return true;
        } finally {
            try { ctx.ungetService(r); } catch (Throwable ig) {}
        }
    }

    static boolean rebind(String seq) {
        // 断流/重建使上一条切换请求失效。延后的是整个显示序列，不能只跳过第一步。
        if (seq.startsWith("unhold")) toggleRequested = false;
        if (deferIfProtected(seq)) return true;
        deferredDisplay = null;
        BundleContext ctx = bctx;
        if (ctx == null) {
            Log.log("rebind: no BundleContext");
            return false;
        }
        ServiceReference r = ctx.getServiceReference(DM_SVC_NAME);
        if (r == null) {
            Log.log("rebind: DisplayManagementService not found");
            return false;
        }
        try {
            DisplayManagementService s = (DisplayManagementService) ctx.getService(r);
            if (s == null) {
                Log.log("rebind: DisplayManagementService instance null");
                return false;
            }
            Vector groups = new Vector();
            int p = 0;
            while (true) {
                int q = seq.indexOf(';', p);
                if (q < 0) {
                    groups.addElement(seq.substring(p));
                    break;
                }
                groups.addElement(seq.substring(p, q));
                p = q + 1;
            }
            boolean visFailedInSeq = false;
            boolean idleBootArmedInSeq = false;
            for (int i = 0; i < groups.size() && !stop; i++) {
                String g = ((String) groups.elementAt(i)).trim();
                if (g.length() == 0 || g.startsWith("#")) continue;
                if (deferIfProtected(seq)) return true;
                if (g.startsWith("vis")) {
                    try {
                        callMvc(g.equals("vis1") ? "setMapViewerClusterVisible" : "setMapViewerClusterInvisible");
                        Log.log("rebind: " + g + " ok, visibility now " + callMvc("getMapViewerClusterVisibility"));
                    } catch (Throwable t) {
                        visFailedInSeq = true;
                        Log.log("rebind " + g + " error: " + unwrapErr(t));
                    }
                    Thread.sleep(600L);
                    continue;
                }
                if (g.equals("st")) {
                    try {
                        Log.log("rebind st: vis=" + callMvc("getMapViewerClusterVisibility")
                            + " inst=" + callMvc("getMapViewerClusterInstanceStatus")
                            + " zoom=" + callMvc("getZoomLevel")
                            + " az=" + callMvc("isAutozoomEnabled")
                            + " hold=" + list(hold));
                    } catch (Throwable t) {
                        synchronized (RESTORE_LOCK) {
                            if (!idleBootArmedInSeq && idleMode && hold != null && !userNative) {
                                long dl = MonoTick.nowMs() + IDLE_BOOT_WINDOW_MS;
                                idleBootPending = true;
                                idleBootRetries = 0;
                                idleBootDeadlineMono = dl;
                                idleBootEmptyGuardUntilMono = dl;
                                idleBootArmedInSeq = true;
                            }
                        }
                        Log.log("rebind st error: " + unwrapErr(t));
                    }
                    continue;
                }
                if (g.startsWith("rate")) {
                    final int rate = Integer.parseInt(g.substring(4).trim());
                    if (hold != null && !overlayMode && rate >= 10) lastHoldRate = rate;
                    s.setUpdateRate(CLUSTER_DISPLAY, rate, new DisplayManagementResponse() {
                        public void finished(int res) { Log.log("rebind: rate " + rate + " finished " + res); }
                        public void setResult(int[] a) {}
                        public void setResult(int a) {}
                    });
                    Log.log("rebind: setUpdateRate(4," + rate + ") sent");
                    Thread.sleep(400L);
                    continue;
                }
                if (g.startsWith("hold") || g.startsWith("idle")) {
                    boolean enteringIdle = g.startsWith("idle");
                    if (enteringIdle && userNative) return true;
                    ensureDsiWatcher();
                    int[] parsed = parse(g.substring(4));
                    boolean oemNotReady = enteringIdle && (visFailedInSeq || !isOemMapClusterReady());
                    long nowMono = MonoTick.nowMs();
                    synchronized (RESTORE_LOCK) {
                        if (enteringIdle && userNative) return true;
                        idleMode = enteringIdle;
                        idleBootReassertOnce = false;
                        idleBootRetries = 0;
                        if (enteringIdle) {
                            // 发出 showDisplayables(4,[58,33]) 并连睡 400+400ms 之前即武装 60s 空列表守卫
                            // （若原厂地图尚未就绪同时武装 idleBootPending），消除冷启 800ms 无保护窗口
                            long dl = nowMono + IDLE_BOOT_WINDOW_MS;
                            idleBootDeadlineMono = dl;
                            idleBootEmptyGuardUntilMono = dl;
                            idleBootPending = oemNotReady;
                            idleBootArmedInSeq = oemNotReady;
                        } else {
                            idleBootPending = false;
                            idleBootDeadlineMono = 0L;
                            idleBootEmptyGuardUntilMono = 0L;
                            idleBootArmedInSeq = false;
                        }
                        streamHold = parsed;
                        overlayMode = false;
                        userNative = false;
                        setNativeFlag(false);
                        hold = parsed;
                        restoreNeeded = false;
                        restoreFromCtx = false;
                    }
                    lastAssertMono = MonoTick.nowMs();
                    if (deferIfProtected(seq)) return true;
                    boolean stillHeld;
                    synchronized (RESTORE_LOCK) {
                        stillHeld = (hold == parsed);
                    }
                    if (!stillHeld) return true;
                    s.showDisplayables(CLUSTER_DISPLAY, parsed);
                    Log.log("rebind: hold display " + CLUSTER_DISPLAY + " -> " + list(parsed));
                    Thread.sleep(400L);
                    continue;
                }
                if (g.startsWith("nativeoverlay")) {
                    if (!userNative || streamHold == null) {
                        Log.log("rebind: ignored stale nativeoverlay (userNative=" + userNative
                            + " streamHold=" + list(streamHold) + ")");
                        return true;
                    }
                    ensureDsiWatcher();
                    int[] parsed = parse(g.substring(13));
                    // 严格保留 streamHold 与 userNative=true，绝不清空（确保双击 OK 仍可切回 CarPlay、上下键透传原车缩放）
                    overlayMode = true;
                    hold = parsed;
                    synchronized (RESTORE_LOCK) {
                        restoreNeeded = false;
                        restoreFromCtx = false;
                    }
                    lastAssertMono = MonoTick.nowMs();
                    if (deferIfProtected(seq)) return true;
                    s.showDisplayables(CLUSTER_DISPLAY, new int[] { DISP });
                    Thread.sleep(150L);
                    if (!userNative || streamHold == null) {
                        Log.log("rebind: aborted nativeoverlay mid-flight (returned to CarPlay)");
                        return true;
                    }
                    lastAssertMono = MonoTick.nowMs();
                    if (deferIfProtected(seq)) return true;
                    s.showDisplayables(CLUSTER_DISPLAY, hold);
                    Log.log("rebind: nativeoverlay display " + CLUSTER_DISPLAY + " -> " + list(hold)
                        + " (streamHold=" + list(streamHold) + ")");
                    Thread.sleep(400L);
                    continue;
                }
                if (g.equals("nativeunoverlay")) {
                    if (!userNative) {
                        Log.log("rebind: ignored stale nativeunoverlay (userNative=false)");
                        return true;
                    }
                    hold = null;
                    overlayMode = false;
                    synchronized (RESTORE_LOCK) {
                        restoreNeeded = false;
                        restoreFromCtx = false;
                    }
                    if (deferIfProtected(seq)) return true;
                    s.showDisplayables(CLUSTER_DISPLAY, new int[] { DISP });
                    Log.log("rebind: nativeunoverlay -> [33] (streamHold=" + list(streamHold) + ")");
                    Thread.sleep(300L);
                    continue;
                }
                if (g.startsWith("overlay")) {
                    ensureDsiWatcher();
                    int[] parsed = parse(g.substring(7));
                    synchronized (RESTORE_LOCK) {
                        idleMode = false;
                        idleBootPending = false;
                        idleBootDeadlineMono = 0L;
                        idleBootEmptyGuardUntilMono = 0L;
                        idleBootReassertOnce = false;
                        idleBootRetries = 0;
                        idleBootArmedInSeq = false;
                        streamHold = null;
                        overlayMode = true;
                        userNative = false;
                        setNativeFlag(false);
                        hold = parsed;
                        restoreNeeded = false;
                        restoreFromCtx = false;
                    }
                    lastAssertMono = MonoTick.nowMs();
                    if (deferIfProtected(seq)) return true;
                    s.showDisplayables(CLUSTER_DISPLAY, parsed);
                    Log.log("rebind: overlay display " + CLUSTER_DISPLAY + " -> " + list(parsed));
                    Thread.sleep(400L);
                    continue;
                }
                if (g.equals("unhold")) {
                    synchronized (RESTORE_LOCK) {
                        hold = null;
                        idleMode = false;
                        idleBootPending = false;
                        idleBootDeadlineMono = 0L;
                        idleBootEmptyGuardUntilMono = 0L;
                        idleBootReassertOnce = false;
                        idleBootRetries = 0;
                        idleBootArmedInSeq = false;
                        streamHold = null;
                        overlayMode = false;
                        userNative = false;
                        setNativeFlag(false);
                        restoreNeeded = false;
                        restoreFromCtx = false;
                    }
                    Log.log("rebind: unhold");
                    continue;
                }
                if (g.startsWith("sleep")) {
                    Thread.sleep(Integer.parseInt(g.substring(5).trim()));
                    continue;
                }
                int[] ids = parse(g);
                if (deferIfProtected(seq)) return true;
                s.showDisplayables(CLUSTER_DISPLAY, ids);
                Log.log("rebind: display " + CLUSTER_DISPLAY + " -> " + list(ids));
                Thread.sleep(400L);
            }
            return true;
        } catch (InterruptedException ie) {
            return false;
        } catch (Throwable t) {
            Log.log("rebind error: " + t);
            return false;
        } finally {
            try { ctx.ungetService(r); } catch (Throwable ig) {}
        }
    }

    private static String unwrapErr(Throwable t) {
        if (t instanceof InvocationTargetException) {
            Throwable c = ((InvocationTargetException) t).getTargetException();
            if (c != null) return c.toString();
        }
        return String.valueOf(t);
    }

    static boolean pollToggleFile(File toggleFile) {
        if (toggleFile == null || !toggleFile.exists()) return false;
        String tq = readRaw(toggleFile);
        if (tq.length() > 0 && !tq.equals(appliedToggle)) {
            appliedToggle = tq;
            requestToggle("file");
            return true;
        }
        return false;
    }

    public void run() {
        File f = new File("/tmp/vwcn_rebind");
        try {
            Thread.sleep(5000L);
        } catch (InterruptedException ie) {
            return;
        }
        if (TOGGLE_FILE.exists()) {
            appliedToggle = readRaw(TOGGLE_FILE);
        }
        long lastPollMono = 0L;
        long lastHoldMono = 0L;
        long lastIdleProbeMono = 0L;
        boolean wasProtected = false;
        String failedQ = null;
        long nextTryMono = 0L;
        while (!stop) {
            try {
                Thread.sleep(100L);
                long now = MonoTick.nowMs();
                pollToggleFile(TOGGLE_FILE);
                boolean protectedNow = isDisplay4Protected();
                if ((wasProtected && !protectedNow) || (now - lastPollMono) >= 1000L) {
                    lastPollMono = now;
                    String q = f.exists() ? readRaw(f) : "";
                    if (q.length() > 0 && !q.equals(applied)) {
                        boolean first = !q.equals(failedQ);
                        if (first || now >= nextTryMono) {
                            if (first) Log.log("rebind requested seq=" + q);
                            if (rebind(q.equals("1") ? DEFAULT_SEQ : q)) {
                                applied = q;
                                lastHoldMono = MonoTick.nowMs();
                                failedQ = null;
                            } else {
                                if (first) Log.log("rebind: not applied yet, will retry every 2 s");
                                failedQ = q;
                                nextTryMono = now + 2000L;
                            }
                        }
                    }
                }
                // 先读 clusterd 最新目标，再恢复。保护期间保留 restoreNeeded 直到收到在位通知或重新显示。
                wasProtected = isDisplay4Protected();
                if (wasProtected) continue;
                if (hasDeferredDisplay()) {
                    if (now >= nextTryMono && resumeDisplay()) {
                        lastHoldMono = MonoTick.nowMs();
                        if (hasDeferredDisplay()) nextTryMono = now + 2000L;
                    }
                    continue;
                }
                if (toggleRequested) {
                    toggleRequested = false;
                    applyToggle();
                    lastHoldMono = MonoTick.nowMs();
                    continue;
                }
                int[] h = hold;
                if (h != null) {
                    boolean doRestore = false;
                    boolean fromCtx = false;
                    boolean allowIdleOnce = false;
                    boolean wasIdleMode = false;
                    int ctxId = -1;
                    String prev = null;
                    synchronized (RESTORE_LOCK) {
                        if (hold == h && restoreNeeded) {
                            long refTs = restoreFromCtx
                                ? (lastAssertMono > lastCtxCheckMono ? lastAssertMono : lastCtxCheckMono)
                                : lastAssertMono;
                            if ((now - refTs) >= 500L) {
                                doRestore = true;
                                fromCtx = restoreFromCtx;
                                ctxId = lastCtxId;
                                wasIdleMode = idleMode;
                                restoreFromCtx = false;
                                restoreNeeded = false;
                                prev = lastSeenCluster;
                                lastSeenCluster = null;
                                if (!fromCtx && idleMode && !userNative && idleBootReassertOnce) {
                                    idleBootReassertOnce = false;
                                    allowIdleOnce = true;
                                }
                            }
                        }
                    }
                    if (doRestore) {
                        if (fromCtx) {
                            // 对未知 activeContext 谨慎让位：记录日志并由后续 showDisplayablesResult 确认是否真被切走
                            lastCtxCheckMono = now;
                            if (dsiWatchConfirmed) {
                                Log.log("rebind: activeContext=" + ctxId + " observed on display 4 -> yielding to showDisplayablesResult");
                                continue;
                            }
                        }
                        lastAssertMono = now;
                        lastHoldMono = now;
                        try {
                            if ((!wasIdleMode || allowIdleOnce) && showClusterDisplayablesIfHeld(h, wasIdleMode)) {
                                Log.log("rebind: " + (allowIdleOnce ? "cold-boot re-asserted idle " : "restored display ")
                                    + CLUSTER_DISPLAY + " -> " + list(h)
                                    + (prev != null ? " (was " + prev + ")" : ""));
                            }
                        } catch (Throwable t) { Log.log("hold restore error: " + t); }
                    } else if (idleMode && idleBootPending && !userNative) {
                        if (now > idleBootDeadlineMono) {
                            synchronized (RESTORE_LOCK) {
                                if (idleMode && idleBootPending && now > idleBootDeadlineMono) {
                                    idleBootPending = false;
                                    idleBootEmptyGuardUntilMono = 0L;
                                }
                            }
                            Log.log("rebind: idle cold-boot window expired -> stop probing OEM map");
                        } else if ((now - lastIdleProbeMono) >= IDLE_BOOT_PROBE_MS) {
                            lastIdleProbeMono = now;
                            if (isOemMapClusterReady()) {
                                if (completeIdleOemProbe(h)) {
                                    lastAssertMono = now;
                                    lastHoldMono = now;
                                    try {
                                        if (showClusterDisplayablesIfHeld(h, true)) {
                                            long remainMs = idleBootEmptyGuardUntilMono - now;
                                            Log.log("rebind: OEM map ready after cold boot -> re-asserted idle " + list(h)
                                                + " (empty-list guard kept " + (remainMs > 0L ? (remainMs / 1000L) : 0L) + "s)");
                                        }
                                    } catch (Throwable t) { Log.log("idle cold-boot re-assert error: " + t); }
                                }
                            }
                        }
                    } else if (idleMode && idleBootEmptyGuardUntilMono > 0L && now > idleBootEmptyGuardUntilMono) {
                        synchronized (RESTORE_LOCK) {
                            if (idleMode && idleBootEmptyGuardUntilMono > 0L && now > idleBootEmptyGuardUntilMono) {
                                idleBootEmptyGuardUntilMono = 0L;
                            }
                        }
                        Log.log("rebind: idle cold-boot empty-list guard expired");
                    } else if (!dsiWatchConfirmed && (now - lastHoldMono) >= HOLD_FALLBACK_MS) {
                        if (!dsiWatchInstalled) ensureDsiWatcher();
                        if (isDisplay4Protected()) {
                            lastHoldMono = now;
                            continue;
                        }
                        lastHoldMono = now;
                        lastAssertMono = now;
                        fallbackHoldCnt++;
                        try {
                            if (!idleMode && showClusterDisplayablesIfHeld(h, false)) {
                                if (fallbackHoldCnt <= 5 || (fallbackHoldCnt % 12) == 0) {
                                    Log.log("rebind: fallback hold #" + fallbackHoldCnt + " -> " + list(h));
                                }
                            }
                        } catch (Throwable t) { Log.log("hold error: " + t); }
                    }
                }
            } catch (InterruptedException ie) {
                break;
            } catch (Throwable t) {
                Log.log("rebind loop error: " + t);
            }
        }
    }

    /** 主动探测原厂地图就绪后在 RESTORE_LOCK 下复核 hold/userNative 并结束 idleBootPending，
     *  保留 60s empty-list 守卫防晚到 [] 撤防（#56）；若并发已被手动切走则返回 false 拒绝补发。 */
    static boolean completeIdleOemProbe(int[] expectedHold) {
        synchronized (RESTORE_LOCK) {
            if (!idleMode || !idleBootPending || userNative || hold == null || hold != expectedHold) {
                return false;
            }
            idleBootPending = false;
            return true;
        }
    }

    /** 兼容无参调用：在 RESTORE_LOCK 下结束 idleBootPending，保留 60s empty-list 守卫（#56）。 */
    static void completeIdleOemProbe() {
        synchronized (RESTORE_LOCK) {
            idleBootPending = false;
        }
    }

    static String readRaw(File f) {
        FileInputStream in = null;
        try {
            in = new FileInputStream(f);
            byte[] b = new byte[160];
            int n = in.read(b);
            return n > 0 ? new String(b, 0, n).trim() : "";
        } catch (Throwable t) {
            return "";
        } finally {
            if (in != null) try { in.close(); } catch (Throwable ig) {}
        }
    }
}
