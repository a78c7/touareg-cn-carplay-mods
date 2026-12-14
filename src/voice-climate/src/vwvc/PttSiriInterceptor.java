// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
package vwvc;

import java.io.File;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.Collection;
import java.util.Iterator;
import java.util.List;
import java.util.Map;
import java.util.Vector;

/**
 * 途锐 CR7 (MH2p) 方向盘语音键短按直唤 Siri + 彻底屏蔽原厂大众语音拦截器（v4 实车字节码精确版）。
 *
 * 实车 J9ROMClass 逆向验证结果（P2878 lsd.jxe）：
 *   1) SystemKeyUtil.mapKeyId2Listeners 的真实类型为 de.vw.mib.collections.ints.IntObjectMultimap：
 *      - get(int) 仅返回单个首位元素（非 List），必须用 keyIterator() + getAll(int) 遍历全部监听者；
 *      - 替换监听者走 IntObjectMultimap 原生 removeValue(int, Object) + put(int, Object)，
 *        既同步维护 writes/cachedSizeWritesCount，又确保我们的代理位于 KeyHandler 之后执行。
 *   2) speechgeneral.ptt.DialogActivatorManager 通过 AsyncServiceFactory.create(...) 以 $ProxyXX
 *      注册为 KeyListener，需递归剥壳识别底层目标。
 *   3) carplay.speech.KeyHandler 字段与行为（P2878 lsd.jxe 字节码逐条核验）：
 *      - properties (CarPlayGlobalProperies).isConnected()：判定 CarPlay 是否已连接；
 *      - speech (SpeechApplicant).isCarplayActive() / wasSiriStart()：判定 Siri 是否激活或刚拉起；
 *      - onPressed() 预热 Siri（空闲时 PrewarmSiri），onReleased() 在 Siri 激活时调用 StopSiri()，
 *        onLongPressed() 在 Siri 空闲时调用 speech.readActivationState() 异步授权后发 requestSIRIAction(1) (ButtonDown)，
 *        onLongReleased() 在 isCarplayActive() || wasSiriStart() 时调用 StopSiri() 发 requestSIRIAction(2) (ButtonUp)。
 *      因此短按释放时：若按下时 Siri 空闲，则吞掉原厂语音并调用 KeyHandler.onLongPressed() 唤起 Siri，
 *      随后在常驻守护线程异步等待 Siri 就绪 + 稳定脉冲窗口后自动补发 KeyHandler.onLongReleased()（Issue #14），
 *      完成标准 Tap-to-Siri 按松闭环（避免 iPhone 误判按键长按不放而死等倾听）；
 *      若按下时 Siri 已在对话中，则让 KeyHandler.onReleased() 正常 StopSiri()，绝不二次误唤。
 *   4) 纯 Java 1.4（J9 -jcl:foun11 兼容），所有反射调用显式 setAccessible(true)。
 */
final class PttSiriInterceptor implements Runnable {
    private static final String FLAG_APP = "/mnt/app/eso/bin/apps/cluster/siri_short";
    private static final String FLAG_TMP = "/tmp/vwcn_siri_short";
    private static final String OFF_TMP  = "/tmp/vw_ptt_siri_off";
    static final String PROP_PTT_HOOKED  = "vw.ptt.siri.hooked";
    private static final long COOLDOWN_MS = 900L;
    private static final long RELEASE_POLL_MS = 25L;
    private static final long RELEASE_SETTLE_MS = 120L;
    private static final long RELEASE_WAIT_TIMEOUT_MS = 2000L;

    private volatile boolean stopFlag = false;
    private Thread worker = null;

    private final Vector hookRecords = new Vector();

    private volatile Object carplayListEntry = null;
    private volatile Method mKeyListenerOnLongPressed = null;
    private volatile Method mKeyListenerOnLongReleased = null;
    private volatile Object carplayProps = null;
    private volatile Method mPropsIsConnected = null;
    private volatile Object carplaySpeech = null;
    private volatile Method mSpeechIsCarplayActive = null;
    private volatile Method mSpeechWasSiriStart = null;
    private volatile int carplayKeyId = -1;

    private final Object releaseLock = new Object();
    private Thread releaseWorker = null;
    private boolean releaseStop = false;
    private int releaseGen = 0;
    private boolean releasePending = false;
    private int pendingReleaseKey = -1;
    private int pendingReleaseGen = 0;
    private long releasePollMs = RELEASE_POLL_MS;
    private long releaseSettleMs = RELEASE_SETTLE_MS;
    private long releaseWaitTimeoutMs = RELEASE_WAIT_TIMEOUT_MS;

    private boolean longSeen = false;
    private boolean siriActiveAtPress = false;
    private long lastSiriTriggerAt = 0L;
    private String lastStage = "init";
    private volatile boolean testForceEnabled = false;

    private static final class SpeechCandidate {
        final Object container;   // IntObjectMultimap 或 java.util.List
        final int keyId;
        final Object entry;
        final boolean isMultimap;

        SpeechCandidate(Object container, int keyId, Object entry, boolean isMultimap) {
            this.container = container;
            this.keyId = keyId;
            this.entry = entry;
            this.isMultimap = isMultimap;
        }
    }

    private static final class HookRecord {
        final Object container;
        final int keyId;
        final Object orig;
        final Object proxy;
        final boolean isMultimap;

        HookRecord(Object container, int keyId, Object orig, Object proxy, boolean isMultimap) {
            this.container = container;
            this.keyId = keyId;
            this.orig = orig;
            this.proxy = proxy;
            this.isMultimap = isMultimap;
        }
    }

    void start() {
        if (worker != null) return;
        stopFlag = false;
        worker = new Thread(this, "vwvc-ptt-siri");
        worker.setDaemon(true);
        worker.start();
    }

    void stop() {
        stopFlag = true;
        restoreAllHooks();
        if (worker != null) {
            try { worker.interrupt(); } catch (Throwable ignored) {}
            worker = null;
        }
    }

    void setTestForceEnabled(boolean enabled) {
        this.testForceEnabled = enabled;
    }

    void setTestReleaseTimings(long pollMs, long settleMs, long timeoutMs) {
        synchronized (releaseLock) {
            this.releasePollMs = (pollMs > 0L) ? pollMs : RELEASE_POLL_MS;
            this.releaseSettleMs = (settleMs >= 0L) ? settleMs : RELEASE_SETTLE_MS;
            this.releaseWaitTimeoutMs = (timeoutMs > 0L) ? timeoutMs : RELEASE_WAIT_TIMEOUT_MS;
        }
    }

    private boolean isFeatureEnabled() {
        if (testForceEnabled) return true;
        if (ClimateController.isBypassed()) return false;
        if (new File(OFF_TMP).exists()) return false;
        return new File(FLAG_APP).exists() || new File(FLAG_TMP).exists();
    }

    private boolean isCarPlayOnline() {
        if (carplayProps != null && mPropsIsConnected != null) {
            try {
                Object r = mPropsIsConnected.invoke(carplayProps, new Object[0]);
                if (r instanceof Boolean) return ((Boolean) r).booleanValue();
            } catch (Throwable ignored) {}
        }
        File st = new File("/tmp/cl_status");
        if (st.exists() && st.length() > 10L) {
            long age = System.currentTimeMillis() - st.lastModified();
            if (age >= -5000L && age < 20000L) return true;
        }
        File cp = new File("/tmp/cluster_cp.state");
        if (cp.exists() && cp.length() > 12L) {
            java.io.FileInputStream in = null;
            try {
                in = new java.io.FileInputStream(cp);
                byte[] buf = new byte[256];
                int n = in.read(buf);
                if (n > 0 && new String(buf, 0, n).indexOf("session_active:b:true") >= 0) {
                    return true;
                }
            } catch (Throwable ignored) {
            } finally {
                if (in != null) try { in.close(); } catch (Throwable ignored) {}
            }
        }
        return false;
    }

    private boolean isSiriDialogActive() {
        if (carplaySpeech != null && mSpeechIsCarplayActive != null) {
            try {
                Object r = mSpeechIsCarplayActive.invoke(carplaySpeech, new Object[0]);
                if (r instanceof Boolean) return ((Boolean) r).booleanValue();
            } catch (Throwable ignored) {}
        }
        return false;
    }

    private boolean isWasSiriStart() {
        if (carplaySpeech != null && mSpeechWasSiriStart != null) {
            try {
                Object r = mSpeechWasSiriStart.invoke(carplaySpeech, new Object[0]);
                if (r instanceof Boolean) return ((Boolean) r).booleanValue();
            } catch (Throwable ignored) {}
        }
        return false;
    }

    private boolean isSiriReadyForRelease() {
        return isSiriDialogActive() || isWasSiriStart();
    }

    private int cancelPendingRelease() {
        synchronized (releaseLock) {
            releaseGen++;
            releasePending = false;
            releaseLock.notifyAll();
            return releaseGen;
        }
    }

    private void stopReleaseWorker() {
        Thread rw;
        synchronized (releaseLock) {
            releaseGen++;
            releasePending = false;
            releaseStop = true;
            rw = releaseWorker;
            releaseWorker = null;
            releaseLock.notifyAll();
        }
        if (rw != null) {
            try { rw.interrupt(); } catch (Throwable ignored) {}
        }
    }

    private void scheduleSyntheticLongRelease(int targetKey, int gen) {
        if (carplayListEntry == null || mKeyListenerOnLongReleased == null) return;
        synchronized (releaseLock) {
            if (stopFlag || gen != releaseGen) return;
            releaseStop = false;
            pendingReleaseKey = targetKey;
            pendingReleaseGen = gen;
            releasePending = true;
            if (releaseWorker == null || !releaseWorker.isAlive()) {
                releaseWorker = new Thread(new Runnable() {
                    public void run() {
                        runReleaseLoop();
                    }
                }, "vwvc-ptt-rel");
                releaseWorker.setDaemon(true);
                releaseWorker.start();
            }
            releaseLock.notifyAll();
        }
    }

    /** 25ms 高频等待循环内的轻量门禁：仅检查内存代际、线程身份与 CarPlay 在线态，避免反复 stat() QNX Flash。 */
    private boolean isReleaseGenAlive(int gen) {
        if (stopFlag) return false;
        synchronized (releaseLock) {
            if (releaseStop || releaseGen != gen || Thread.currentThread() != releaseWorker) return false;
        }
        return isCarPlayOnline();
    }

    private void waitReleaseInterruptible(long maxWaitMs, int gen) {
        if (maxWaitMs <= 0L) return;
        synchronized (releaseLock) {
            if (stopFlag || releaseStop || releaseGen != gen || Thread.currentThread() != releaseWorker) return;
            try {
                releaseLock.wait(maxWaitMs);
            } catch (InterruptedException ignored) {}
        }
    }

    /**
     * 异步等待 SpeechApplicant.readActivationState() 授权回调拉起 Siri 后补发配对 onLongReleased()，
     * 使用步进耗时累加防车机 1970->2026 NTP/GPS 时钟跳变。
     */
    private void runReleaseLoop() {
        while (true) {
            int targetKey;
            int gen;
            long pollMs;
            long settleMs;
            long timeoutMs;
            synchronized (releaseLock) {
                while (!stopFlag && !releaseStop && !releasePending && Thread.currentThread() == releaseWorker) {
                    try {
                        releaseLock.wait();
                    } catch (InterruptedException ignored) {
                        if (stopFlag || releaseStop || Thread.currentThread() != releaseWorker) return;
                    }
                }
                if (stopFlag || releaseStop || Thread.currentThread() != releaseWorker) return;
                targetKey = pendingReleaseKey;
                gen = pendingReleaseGen;
                releasePending = false;
                pollMs = releasePollMs;
                settleMs = releaseSettleMs;
                timeoutMs = releaseWaitTimeoutMs;
            }

            if (!isFeatureEnabled() || !isReleaseGenAlive(gen)) continue;

            boolean hasSpeechProbe = (carplaySpeech != null)
                && (mSpeechIsCarplayActive != null || mSpeechWasSiriStart != null);
            boolean ready = !hasSpeechProbe;
            long waitedMs = 0L;

            if (hasSpeechProbe) {
                long prevWall = System.currentTimeMillis();
                while (true) {
                    if (!isReleaseGenAlive(gen)) {
                        VoiceLog.log("PTT auto-release cancelled while waiting (gen=" + gen + ")");
                        break;
                    }
                    if (isSiriReadyForRelease()) {
                        ready = true;
                        break;
                    }
                    if (waitedMs >= timeoutMs) {
                        VoiceLog.log("PTT auto-release timeout (" + waitedMs + "ms) waiting for Siri activation; skipped");
                        break;
                    }
                    long step = timeoutMs - waitedMs;
                    if (step > pollMs) step = pollMs;
                    waitReleaseInterruptible(step, gen);
                    long nowWall = System.currentTimeMillis();
                    long dt = nowWall - prevWall;
                    prevWall = nowWall;
                    if (dt <= 0L || dt > 500L) dt = step;
                    waitedMs += dt;
                }
            }

            if (!ready || !isReleaseGenAlive(gen)) continue;

            // 稳定脉冲窗口：保证 resultChangeActivationState() 紧跟的 requestSIRIAction(1) 先发出再补 ButtonUp(2)
            long settledMs = 0L;
            long prevWall = System.currentTimeMillis();
            while (settledMs < settleMs) {
                if (!isReleaseGenAlive(gen)) break;
                long rem = settleMs - settledMs;
                long step = (rem > pollMs) ? pollMs : rem;
                waitReleaseInterruptible(step, gen);
                long nowWall = System.currentTimeMillis();
                long dt = nowWall - prevWall;
                prevWall = nowWall;
                if (dt <= 0L || dt > 500L) dt = step;
                settledMs += dt;
            }

            if (!isFeatureEnabled() || !isReleaseGenAlive(gen)) {
                VoiceLog.log("PTT auto-release cancelled during settle window (gen=" + gen + ")");
                continue;
            }
            boolean activeNow = false;
            boolean startedNow = false;
            if (hasSpeechProbe) {
                activeNow = isSiriDialogActive();
                startedNow = isWasSiriStart();
                if (!activeNow && !startedNow) {
                    VoiceLog.log("PTT auto-release skipped: Siri no longer active after settle");
                    continue;
                }
            }

            Object targetEntry = this.carplayListEntry;
            Method mRel = this.mKeyListenerOnLongReleased;
            if (targetEntry != null && mRel != null) {
                // 最终持锁复核代际（收口 TOCTOU 窗口），确认未在反射探测间隙被新按键/停机取消
                synchronized (releaseLock) {
                    if (stopFlag || releaseStop || releaseGen != gen || Thread.currentThread() != releaseWorker) {
                        continue;
                    }
                }
                try {
                    mRel.invoke(targetEntry, new Object[] { new Integer(targetKey) });
                    VoiceLog.log("PTT short-press auto-invoked CarPlay onLongReleased(" + targetKey
                        + ") after wait=" + waitedMs + "ms+settle=" + settledMs
                        + "ms (siriActive=" + activeNow + " wasSiriStart=" + startedNow + ")");
                } catch (Throwable t) {
                    VoiceLog.log("PTT invoke CarPlay onLongReleased err: " + t);
                }
            }
        }
    }

    public void run() {
        VoiceLog.log("PttSiriInterceptor v4 thread started");
        try { Thread.sleep(6000L); } catch (InterruptedException ignored) { return; }

        int attempts = 0;
        while (!stopFlag && hookRecords.size() == 0) {
            if (ClimateController.isBypassed()) return;
            attempts++;
            try {
                if (tryInstallHook(attempts)) {
                    try { System.setProperty(PROP_PTT_HOOKED, "1"); } catch (Throwable ignored) {}
                    VoiceLog.log("PttSiriInterceptor HOOKED! count=" + hookRecords.size()
                        + " carplayKeyId=" + carplayKeyId
                        + " carplayEntry=" + carplayListEntry.getClass().getName()
                        + " propsBound=" + (mPropsIsConnected != null)
                        + " speechBound=" + (mSpeechIsCarplayActive != null)
                        + " prop=1");
                    return;
                }
            } catch (Throwable t) {
                if (attempts <= 3 || (attempts % 10) == 0) {
                    VoiceLog.log("PttSiriInterceptor attempt#" + attempts + " err [" + lastStage + "]: " + t);
                }
            }
            try { Thread.sleep(attempts < 20 ? 2000L : 5000L); } catch (InterruptedException ignored) { return; }
        }
    }

    private static Method findMethodAccessible(Class cls, String name, Class[] sig) throws NoSuchMethodException {
        Class cur = cls;
        while (cur != null) {
            try {
                Method m = cur.getDeclaredMethod(name, sig);
                m.setAccessible(true);
                return m;
            } catch (NoSuchMethodException ignored) {
                cur = cur.getSuperclass();
            }
        }
        Method m = cls.getMethod(name, sig);
        m.setAccessible(true);
        return m;
    }

    private Object resolveSystemKeyUtil() throws Exception {
        lastStage = "forName(SystemServicesProvider)";
        Class provCls = Class.forName("de.vw.mib.asl.internal.impl.system.SystemServicesProvider");
        lastStage = "getSystemServices";
        Method mGetSvc = findMethodAccessible(provCls, "getSystemServices", new Class[0]);
        Object sysSvc = mGetSvc.invoke(null, new Object[0]);
        if (sysSvc == null) return null;
        lastStage = "getSystemKeyUtil";
        Method mGetSku = findMethodAccessible(sysSvc.getClass(), "getSystemKeyUtil", new Class[0]);
        return mGetSku.invoke(sysSvc, new Object[0]);
    }

    /**
     * 递归剥壳（最多 3 层）：识别 AsyncServiceFactory 包装的 $ProxyXX 底层真实目标对象。
     */
    private static Object unwrapTargetByToken(Object obj, String token, int depth) {
        if (obj == null || depth > 3) return null;
        String cn = obj.getClass().getName();
        if (cn.indexOf(token) >= 0) return obj;
        if (Proxy.isProxyClass(obj.getClass())) {
            try {
                Object h = Proxy.getInvocationHandler(obj);
                return unwrapTargetByToken(h, token, depth + 1);
            } catch (Throwable ignored) {
                return null;
            }
        }
        if (depth > 0 || cn.indexOf("Proxy") >= 0 || cn.indexOf("Async") >= 0
            || cn.indexOf("Handler") >= 0 || cn.indexOf("Wrapper") >= 0 || cn.indexOf("$") >= 0) {
            Class cls = obj.getClass();
            while (cls != null && cls != Object.class) {
                Field[] fs = cls.getDeclaredFields();
                for (int i = 0; i < fs.length; i++) {
                    if (fs[i].getType().isPrimitive()) continue;
                    try {
                        fs[i].setAccessible(true);
                        Object v = fs[i].get(obj);
                        if (v != null && v != obj) {
                            Object r = unwrapTargetByToken(v, token, depth + 1);
                            if (r != null) return r;
                        }
                    } catch (Throwable ignored) {}
                }
                cls = cls.getSuperclass();
            }
        }
        return null;
    }

    private static String describeEntry(Object o) {
        if (o == null) return "null";
        String cn = o.getClass().getName();
        if (!Proxy.isProxyClass(o.getClass())) return cn;
        try {
            Object h = Proxy.getInvocationHandler(o);
            if (h == null) return cn + "(h=null)";
            StringBuffer sb = new StringBuffer(96);
            sb.append(cn).append("->").append(h.getClass().getName()).append("[");
            Class cls = h.getClass();
            int shown = 0;
            while (cls != null && cls != Object.class && shown < 3) {
                Field[] fs = cls.getDeclaredFields();
                for (int i = 0; i < fs.length && shown < 3; i++) {
                    if (fs[i].getType().isPrimitive()) continue;
                    try {
                        fs[i].setAccessible(true);
                        Object v = fs[i].get(h);
                        if (v != null) {
                            if (shown > 0) sb.append(",");
                            sb.append(fs[i].getName()).append("=").append(v.getClass().getName());
                            shown++;
                        }
                    } catch (Throwable ignored) {}
                }
                cls = cls.getSuperclass();
            }
            sb.append("]");
            return sb.toString();
        } catch (Throwable t) {
            return cn + "(err:" + t + ")";
        }
    }

    private static final class ScanState {
        Object foundCarplayEntry = null;
        Object foundCarplayReal = null;
        int foundCarplayKey = -1;
        final Vector speechCandidates = new Vector();
        boolean verbose = false;
    }

    private void inspectSingleEntry(Object entry, Object container, int kid, int idx, String mapName, boolean isMultimap, ScanState st) {
        if (entry == null) return;
        if (st.verbose) {
            VoiceLog.log("PttSiri scan " + mapName + "[" + kid + "][" + idx + "] = " + describeEntry(entry));
        }
        Object realCp = unwrapTargetByToken(entry, "carplay.speech.KeyHandler", 0);
        if (realCp != null) {
            st.foundCarplayEntry = entry;
            st.foundCarplayReal = realCp;
            st.foundCarplayKey = kid;
        }
        Object realSp = unwrapTargetByToken(entry, "speechgeneral.ptt", 0);
        if (realSp == null) realSp = unwrapTargetByToken(entry, "DialogActivatorManager", 0);
        if (realSp != null) {
            st.speechCandidates.addElement(new SpeechCandidate(container, kid, entry, isMultimap));
        }
    }

    private void inspectListContainer(List lst, int kid, String mapName, ScanState st) {
        for (int i = 0; i < lst.size(); i++) {
            inspectSingleEntry(lst.get(i), lst, kid, i, mapName, false, st);
        }
    }

    private void inspectMultimapValues(Object mapObj, int kid, Object colObj, String mapName, ScanState st) {
        if (colObj == null) return;
        Vector snap = new Vector();
        if (colObj instanceof Collection) {
            Iterator it = ((Collection) colObj).iterator();
            while (it.hasNext()) snap.addElement(it.next());
        } else {
            try {
                Method mIt = findMethodAccessible(colObj.getClass(), "iterator", new Class[0]);
                Object itObj = mIt.invoke(colObj, new Object[0]);
                Method mHas = findMethodAccessible(itObj.getClass(), "hasNext", new Class[0]);
                Method mNext = findMethodAccessible(itObj.getClass(), "next", new Class[0]);
                while (((Boolean) mHas.invoke(itObj, new Object[0])).booleanValue()) {
                    snap.addElement(mNext.invoke(itObj, new Object[0]));
                }
            } catch (Throwable t) {
                if (st.verbose) VoiceLog.log("PttSiri getAll(" + kid + ") iter err: " + t);
                return;
            }
        }
        for (int i = 0; i < snap.size(); i++) {
            inspectSingleEntry(snap.elementAt(i), mapObj, kid, i, mapName, true, st);
        }
    }

    private void scanMapObject(Object mapObj, String mapName, ScanState st) {
        if (mapObj == null) {
            if (st.verbose) VoiceLog.log("PttSiri map " + mapName + " = null");
            return;
        }
        if (st.verbose) {
            VoiceLog.log("PttSiri map " + mapName + " class=" + mapObj.getClass().getName());
        }

        // 路径 1（主路径）：MIB2 原生 de.vw.mib.collections.ints.IntObjectMultimap (keyIterator + getAll(int))
        try {
            Method mKeyIt = findMethodAccessible(mapObj.getClass(), "keyIterator", new Class[0]);
            Method mGetAll = findMethodAccessible(mapObj.getClass(), "getAll", new Class[] { Integer.TYPE });
            Object itObj = mKeyIt.invoke(mapObj, new Object[0]);
            Method mHas = findMethodAccessible(itObj.getClass(), "hasNext", new Class[0]);
            Method mNext = null;
            try {
                mNext = findMethodAccessible(itObj.getClass(), "next", new Class[0]);
            } catch (NoSuchMethodException e) {
                mNext = findMethodAccessible(itObj.getClass(), "nextInt", new Class[0]);
            }
            int scannedKeys = 0;
            while (((Boolean) mHas.invoke(itObj, new Object[0])).booleanValue()) {
                int kid = ((Number) mNext.invoke(itObj, new Object[0])).intValue();
                Object col = mGetAll.invoke(mapObj, new Object[] { new Integer(kid) });
                scannedKeys++;
                inspectMultimapValues(mapObj, kid, col, mapName, st);
            }
            if (st.verbose) VoiceLog.log("PttSiri multimap " + mapName + " scannedKeys=" + scannedKeys);
            return;
        } catch (NoSuchMethodException ignored) {
            // 非 IntObjectMultimap，继续尝试标准 java.util.Map
        } catch (Throwable t) {
            if (st.verbose) VoiceLog.log("PttSiri multimap " + mapName + " err: " + t);
        }

        // 路径 2：标准 java.util.Map<Integer, List<KeyListener>>
        if (mapObj instanceof Map) {
            Map jm = (Map) mapObj;
            Iterator it = jm.entrySet().iterator();
            while (it.hasNext()) {
                Map.Entry e = (Map.Entry) it.next();
                int kid = (e.getKey() instanceof Number) ? ((Number) e.getKey()).intValue() : -1;
                if (e.getValue() instanceof List) {
                    inspectListContainer((List) e.getValue(), kid, mapName, st);
                }
            }
        }
    }

    boolean tryInstallHook(int attempt) throws Exception {
        Object sku = resolveSystemKeyUtil();
        if (sku == null) {
            if (attempt == 1) VoiceLog.log("PttSiriInterceptor waiting for SystemKeyUtil...");
            return false;
        }
        return installOnSystemKeyUtil(sku, attempt, "de.vw.mib.asl.api.system.KeyListener");
    }

    boolean installOnSystemKeyUtil(Object sku, int attempt, String keyListenerClassName) throws Exception {
        lastStage = "scanMaps";

        ScanState st = new ScanState();
        st.verbose = (attempt == 1 || attempt == 8 || attempt == 20);

        String[] mapFields = new String[] {
            "mapKeyId2Listeners",
            "mapKeyIdWithKeyboardId2Listeners",
            "mapKeyboardId2Listeners"
        };
        for (int f = 0; f < mapFields.length; f++) {
            scanMapObject(readDeclaredField(sku, mapFields[f]), mapFields[f], st);
        }

        if (st.foundCarplayEntry == null || st.speechCandidates.size() == 0) {
            if (attempt == 1 || attempt == 5 || attempt == 8 || attempt == 15 || attempt == 20) {
                VoiceLog.log("PttSiriInterceptor waiting#" + attempt
                    + ": carplay=" + (st.foundCarplayEntry != null)
                    + " carplayKey=" + st.foundCarplayKey
                    + " speechCount=" + st.speechCandidates.size());
            }
            return false;
        }

        lastStage = "wrapHook";
        Class klIface = Class.forName(keyListenerClassName);
        Method mLong = klIface.getMethod("onLongPressed", new Class[] { Integer.TYPE });
        mLong.setAccessible(true);
        Method mLongRel = null;
        try {
            mLongRel = klIface.getMethod("onLongReleased", new Class[] { Integer.TYPE });
            mLongRel.setAccessible(true);
        } catch (NoSuchMethodException ignored) {}
        resolveCarplayRefs(st.foundCarplayReal);

        ClassLoader cl = klIface.getClassLoader();
        if (cl == null) cl = Thread.currentThread().getContextClassLoader();
        if (cl == null) cl = ClassLoader.getSystemClassLoader();

        this.carplayListEntry = st.foundCarplayEntry;
        this.mKeyListenerOnLongPressed = mLong;
        this.mKeyListenerOnLongReleased = mLongRel;
        this.carplayKeyId = st.foundCarplayKey;
        synchronized (releaseLock) {
            releaseStop = false;
        }

        for (int i = 0; i < st.speechCandidates.size(); i++) {
            SpeechCandidate cand = (SpeechCandidate) st.speechCandidates.elementAt(i);
            // 仅拦截与 carplay.speech.KeyHandler 相同的 PTT 按键（若 keyId 已知），避免误伤其他硬件键
            if (st.foundCarplayKey >= 0 && cand.keyId >= 0 && cand.keyId != st.foundCarplayKey) {
                continue;
            }
            Object prx = Proxy.newProxyInstance(cl, new Class[] { klIface }, new SingleHookHandler(cand.entry));
            boolean replaced = false;
            if (cand.isMultimap) {
                replaced = swapInMultimap(cand.container, cand.keyId, cand.entry, prx);
            } else if (cand.container instanceof List) {
                List lst = (List) cand.container;
                synchronized (lst) {
                    int idx = lst.indexOf(cand.entry);
                    if (idx >= 0) {
                        lst.set(idx, prx);
                        replaced = true;
                    }
                }
            }
            if (replaced) {
                hookRecords.addElement(new HookRecord(cand.container, cand.keyId, cand.entry, prx, cand.isMultimap));
                VoiceLog.log("PttSiriInterceptor wrapped #" + i + " key=" + cand.keyId
                    + " multimap=" + cand.isMultimap + ": " + describeEntry(cand.entry));
            }
        }
        if (hookRecords.size() > 0) {
            try { System.setProperty(PROP_PTT_HOOKED, "1"); } catch (Throwable ignored) {}
            return true;
        }
        return false;
    }

    private static boolean swapInMultimap(Object mapObj, int keyId, Object oldVal, Object newVal) {
        synchronized (mapObj) {
            try {
                Method mRemove = findMethodAccessible(mapObj.getClass(), "removeValue",
                    new Class[] { Integer.TYPE, Object.class });
                Method mPut = findMethodAccessible(mapObj.getClass(), "put",
                    new Class[] { Integer.TYPE, Object.class });
                mRemove.invoke(mapObj, new Object[] { new Integer(keyId), oldVal });
                mPut.invoke(mapObj, new Object[] { new Integer(keyId), newVal });
                return true;
            } catch (Throwable t) {
                VoiceLog.log("PttSiri swapInMultimap removeValue+put err: " + t);
            }
            try {
                Method mReplace = findMethodAccessible(mapObj.getClass(), "replaceOneValue",
                    new Class[] { Object.class, Object.class });
                mReplace.invoke(mapObj, new Object[] { oldVal, newVal });
                return true;
            } catch (Throwable t) {
                VoiceLog.log("PttSiri swapInMultimap replaceOneValue err: " + t);
                return false;
            }
        }
    }

    private void resolveCarplayRefs(Object realKeyHandler) {
        if (realKeyHandler == null) return;
        try {
            Class cls = realKeyHandler.getClass();
            while (cls != null && cls != Object.class) {
                Field[] fs = cls.getDeclaredFields();
                for (int i = 0; i < fs.length; i++) {
                    if (fs[i].getType().isPrimitive()) continue;
                    fs[i].setAccessible(true);
                    Object v = fs[i].get(realKeyHandler);
                    if (v == null) continue;
                    String cn = v.getClass().getName();
                    if (this.carplayProps == null && cn.indexOf("CarPlayGlobalProperies") >= 0) {
                        Method m = null;
                        try {
                            m = findMethodAccessible(v.getClass(), "isConnected", new Class[0]);
                        } catch (NoSuchMethodException e) {
                            m = findMethodAccessible(v.getClass(), "isCarplayActive", new Class[0]);
                        }
                        this.carplayProps = v;
                        this.mPropsIsConnected = m;
                        VoiceLog.log("PttSiriInterceptor bound CarPlayGlobalProperies." + m.getName() + "()");
                    } else if (this.carplaySpeech == null && cn.indexOf("SpeechApplicant") >= 0) {
                        this.carplaySpeech = v;
                        try {
                            Method m = findMethodAccessible(v.getClass(), "isCarplayActive", new Class[0]);
                            this.mSpeechIsCarplayActive = m;
                            VoiceLog.log("PttSiriInterceptor bound SpeechApplicant.isCarplayActive()");
                        } catch (NoSuchMethodException ignored) {}
                        try {
                            Method m2 = findMethodAccessible(v.getClass(), "wasSiriStart", new Class[0]);
                            this.mSpeechWasSiriStart = m2;
                            VoiceLog.log("PttSiriInterceptor bound SpeechApplicant.wasSiriStart()");
                        } catch (NoSuchMethodException ignored) {}
                    }
                }
                cls = cls.getSuperclass();
            }
        } catch (Throwable t) {
            VoiceLog.log("PttSiriInterceptor resolveCarplayRefs err: " + t);
        }
    }

    private static Object readDeclaredField(Object obj, String name) {
        Class cls = obj.getClass();
        while (cls != null && cls != Object.class) {
            try {
                Field f = cls.getDeclaredField(name);
                f.setAccessible(true);
                return f.get(obj);
            } catch (NoSuchFieldException ignored) {
                cls = cls.getSuperclass();
            } catch (Throwable t) {
                return null;
            }
        }
        return null;
    }

    void restoreAllHooks() {
        for (int i = 0; i < hookRecords.size(); i++) {
            HookRecord rec = (HookRecord) hookRecords.elementAt(i);
            try {
                if (rec.isMultimap) {
                    swapInMultimap(rec.container, rec.keyId, rec.proxy, rec.orig);
                } else if (rec.container instanceof List) {
                    List lst = (List) rec.container;
                    synchronized (lst) {
                        int idx = lst.indexOf(rec.proxy);
                        if (idx >= 0) lst.set(idx, rec.orig);
                    }
                }
            } catch (Throwable ignored) {}
        }
        hookRecords.removeAllElements();
        stopReleaseWorker();
        try { System.setProperty(PROP_PTT_HOOKED, "0"); } catch (Throwable ignored) {}
    }

    private final class SingleHookHandler implements InvocationHandler {
        private final Object orig;

        SingleHookHandler(Object orig) {
            this.orig = orig;
        }

        public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
            String name = method.getName();
            if ("equals".equals(name)) {
                return (args != null && args.length == 1 && (args[0] == proxy || args[0] == orig))
                    ? Boolean.TRUE : Boolean.FALSE;
            }
            if ("hashCode".equals(name)) {
                return new Integer(System.identityHashCode(orig));
            }
            if ("toString".equals(name)) {
                return "vwvc.PttSiriInterceptor(" + orig + ")";
            }

            if (isFeatureEnabled() && isCarPlayOnline()) {
                int kid = (args != null && args.length >= 1 && args[0] instanceof Number)
                    ? ((Number) args[0]).intValue() : carplayKeyId;

                if ("onPressed".equals(name)) {
                    cancelPendingRelease();
                    longSeen = false;
                    siriActiveAtPress = isSiriDialogActive();
                    VoiceLog.log("PTT intercepted onPressed(key=" + kid + " siriActive=" + siriActiveAtPress + ") -> suppressed VW speech");
                    return null;
                }
                if ("onLongPressed".equals(name) || "onUltraLongPressed".equals(name)) {
                    cancelPendingRelease();
                    longSeen = true;
                    VoiceLog.log("PTT intercepted " + name + "(key=" + kid + ") -> native CarPlay handles");
                    return null;
                }
                if ("onLongReleased".equals(name)) {
                    cancelPendingRelease();
                    longSeen = false;
                    siriActiveAtPress = false;
                    return null;
                }
                if ("onReleased".equals(name)) {
                    if (!longSeen) {
                        if (siriActiveAtPress) {
                            VoiceLog.log("PTT short-press RELEASED while Siri active -> StopSiri handled by KeyHandler");
                        } else {
                            long now = System.currentTimeMillis();
                            long diff = now - lastSiriTriggerAt;
                            if (diff < 0L || diff >= COOLDOWN_MS) {
                                lastSiriTriggerAt = now;
                                int targetKey = (carplayKeyId >= 0) ? carplayKeyId : kid;
                                int gen = cancelPendingRelease();
                                VoiceLog.log("PTT short-press RELEASED -> invoking CarPlay onLongPressed(" + targetKey + ")");
                                try {
                                    mKeyListenerOnLongPressed.invoke(carplayListEntry, new Object[] { new Integer(targetKey) });
                                    scheduleSyntheticLongRelease(targetKey, gen);
                                } catch (Throwable t) {
                                    VoiceLog.log("PTT invoke CarPlay onLongPressed err: " + t);
                                }
                            }
                        }
                    }
                    longSeen = false;
                    siriActiveAtPress = false;
                    return null;
                }
                if ("onMultiPressed".equals(name)) {
                    return null;
                }
            }

            try {
                method.setAccessible(true);
                return method.invoke(orig, args);
            } catch (InvocationTargetException ite) {
                throw ite.getTargetException();
            }
        }
    }
}
