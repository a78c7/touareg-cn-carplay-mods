/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import de.vw.mib.asl.framework.api.dsiproxy.DSIProxy;
import de.vw.mib.asl.framework.api.dsiproxy.DSIProxyFactory;
import de.vw.mib.genericevents.Target;
import java.io.File;
import java.io.FileInputStream;
import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.lang.reflect.Proxy;
import org.dsi.ifc.base.DSIListener;
import org.osgi.framework.BundleContext;
import org.osgi.framework.ServiceReference;

/**
 * CarPlay 曲目文本与解耦专辑封面 -> 原厂 12 寸数字驾驶舱音频页桥接器（纯 Java 1.4 / 0 独立线程）。
 *
 * 三层严格解耦，全部以 ASL Datapool 1470 == 6 (SmartphoneIntegration) && 2910062 == 2 (CarPlay) 为硬门禁：
 * - Layer A（文本 & 播放进度，默认开启，/tmp/vwcn_audio_bap_off 热关闭）：
 *     通过 BAPStage.setDelegate(proxyCtx) 包装 LSG 49 FctID 21 (CurrentStationInfo) 与 FctID 52 (PlayPosition)，
 *     在 origPL.statusProperty 之前原地改写 BAP 实体，避免与原厂 200ms 节流定时刷新打架；
 *     非 CarPlay 声源或歌名为空时 100% 原样透传。
 * - Layer B（只读诊断观测，常驻节流，严格零 PII）：
 *     一次性查询诊断适配位 1174（CoverArt），挂载只读 DSIKombiPictureServerListener 与
 *     DSIProxyInterceptor 观测 indicationCoverArt / responseCoverArt（仅记录数值代码、布尔与扩展名）。
 * - Layer C（解耦可热切专辑封面，/tmp/vwcn_coverart_mode: c1|off|c2|c2:N|force_c1|force_c2）：
 *     独立 try/catch + 3 次异常熔断器，绝不影响 Layer A 文本或 lsd 主线程；
 *     文件合法性校验严格仅在 ServiceWorker (vwcn-svc) 执行，DSI/BAP 回调零磁盘 I/O；
 *     切源/清空/关闭/卸载时发送 responseCoverArt(-1, 0, 0, NOPICTURE, null) 并恢复原厂委托。
 */
final class AudioBapBridge {
    // ASL Datapool 硬门禁常量
    static final int PROP_AUDIO_COMPONENT = 1470;
    static final int AUDIO_COMP_SMARTPHONE = 6;
    static final int PROP_SI_CONN_TYPE = 2910062;
    static final int SI_CONN_CARPLAY = 2;

    // BAP AudioSD (LSG 49) FctID 与字段类型常量
    static final int LSG_AUDIO_SD = 49;
    static final int FCT_ACTIVE_SOURCE = 16;
    static final int FCT_CURRENT_STATION_INFO = 21;
    static final int FCT_CURRENT_STATION_HANDLE = 22;
    static final int FCT_PLAY_POSITION = 52;

    static final int BAP_MAX_TEXT = 73;
    static final int PI_TYPE_TITLE = 72;
    static final int SI_TYPE_ARTIST = 73;
    static final int SI_TYPE_UNKNOWN = 0;
    static final int TI_TYPE_ALBUM = 74;
    static final int TI_TYPE_ANY_UNKNOWN = 5;
    static final int QI_TYPE_ANY_UNKNOWN = 5;

    // DSIKombiPictureServer 协议常量
    static final int ADDRESSTYPE_BAP = 0;
    static final int COVERARTTYPE_NOPICTURE = 0;
    static final int COVERARTTYPE_NORMAL = 1;
    static final int COVERARTTYPE_DEFAULT = 2;
    static final int SOURCETYPE_CARPLAY = 37;
    static final int SOURCETYPE_PORTABLE_DEVICE = 15;
    static final int ADAPT_BIT_COVER_ART = 1174;

    // CoverArt 模式与适配位三态
    static final int MODE_OFF = 0;
    static final int MODE_C1 = 1;
    static final int MODE_C2 = 2;

    static final int ADAPT_UNKNOWN = -1;
    static final int ADAPT_FALSE = 0;
    static final int ADAPT_TRUE = 1;

    private static final long BOOT_GATE_MS = 30000L;
    private static final long PERIODIC_INTERVAL_MS = 1000L;
    private static final long DISCOVERY_RETRY_MS = 2000L;
    private static final long ADAPT_WAIT_MS = 2000L;
    private static final long OBS_LOG_THROTTLE_MS = 5000L;
    private static final long COVER_MAX_BYTES = 2097152L;
    private static final int COVER_MAX_ERRORS = 3;

    // 反射类名（纯反射，不增补 stubs/）
    private static final String CLS_ASL_DATAPOOL = "de.vw.mib.datapool.ASLDatapool";
    private static final String CLS_ASL_DP_OBSERVER = "de.vw.mib.datapool.ASLDatapoolObserver";
    private static final String CLS_SERVICE_MANAGER = "de.vw.mib.asl.framework.internal.framework.ServiceManager";
    private static final String CLS_API_FACTORY = "de.vw.mib.bap.mqbab2.common.api.APIFactory";
    private static final String CLS_BAP_PROVIDER = "de.vw.mib.asl.api.bap.BAPInterfaceProvider";
    private static final String CLS_DIAG_FACTORY = "de.vw.mib.asl.framework.api.diagnosis.ASLDiagnosisFactory";
    private static final String CLS_ADAPTION_RESP = "de.vw.mib.asl.framework.api.diagnosis.AdaptionResponse";
    private static final String CLS_KOMBI_PIC_SVC = "org.dsi.ifc.kombipictureserver.DSIKombiPictureServer";
    private static final String CLS_KOMBI_PIC_LSN = "org.dsi.ifc.kombipictureserver.DSIKombiPictureServerListener";
    private static final String CLS_DSI_INTERCEPTOR = "de.vw.mib.asl.framework.api.dsiproxy.DSIProxyInterceptor";
    private static final String CLS_DSI_UTILS = "de.vw.mib.asl.framework.internal.framework.dsi.util.Utils";
    private static final String CLS_RESOURCE_LOCATOR = "org.dsi.ifc.global.ResourceLocator";

    // 热开关文件与 8080 持久化开关（包内可替换，便于单元测试隔离）
    static File audioBapOffFile = new File("/tmp/vwcn_audio_bap_off");
    static File audioBapPersistOffFile = new File("/mnt/app/eso/bin/apps/cluster/audio_bap_off");
    static File coverArtModeFile = new File("/tmp/vwcn_coverart_mode");

    private static final Object LIFE_LOCK = new Object();
    private static final Object HOOK_LOCK = new Object();
    private static final Object SNAP_LOCK = new Object();
    private static final Object COVER_LOCK = new Object();

    // 可复用零分配快照缓冲
    private static final String[] BAP_SNAP_STR = new String[4];
    private static final int[] BAP_SNAP_TIM = new int[5];
    private static final String[] SVC_SNAP_STR = new String[4];
    private static final int[] SVC_SNAP_TIM = new int[5];

    // 生命周期与调度标志
    private static volatile BundleContext bundleContext;
    private static volatile boolean stopped;
    private static boolean shutdownDone;
    private static boolean bypassBootGate;
    private static long lastPeriodicMs;
    private static long lastDiscoveryMs;

    // 非阻塞 dirty 通知位（由 MediaBridge / ASLDatapoolObserver 置位，vwcn-svc 消费）
    private static volatile boolean dirtyTrack;
    private static volatile boolean dirtyPos;
    private static volatile boolean dirtyCover;
    private static volatile boolean dirtyCoverPush;
    private static volatile boolean dirtySource;
    private static volatile boolean pendingCoverTeardown;

    // 配置缓存（持久化开关仅在 ServiceWorker 2s refreshAllConfigs() 刷新，热开关在 poll() 刷新）
    private static volatile boolean persistAudioBapOff;
    private static volatile boolean layerAEnabled = true;
    private static volatile int coverArtMode = MODE_C1;
    private static volatile boolean coverForceMode;
    private static volatile int c2SrcType = SOURCETYPE_PORTABLE_DEVICE;
    private static String lastModeRaw = "";
    private static boolean unknownModeLogged;

    // ASLDatapool 状态
    private static Object aslDatapool;
    private static ServiceReference aslDpRef;
    private static BundleContext aslDpRefCtx;
    private static Method mDpGetInt;
    private static Method mDpRegObs;
    private static Method mDpUnregObs;
    private static Object dpObserverProxy;
    private static boolean dpObserverRegistered;
    private static boolean lastCarPlayAudio;

    // BAP AudioSD (LSG 49) 状态
    private static Object bapDispatcher;
    private static Method mGetLcu;
    private static Method mProcDpChange;
    private static StageHook hook16;
    private static StageHook hook21;
    private static StageHook hook22;
    private static StageHook hook52;

    // 实体字段反射缓存（热路径零查找；volatile 保证跨线程安全发布）
    private static volatile Class cachedCsiCls;
    private static Field fCsiPi, fCsiPiType, fCsiSi, fCsiSiType, fCsiTi, fCsiTiType, fCsiQi, fCsiQiType;
    private static volatile Class cachedBapStrCls;
    private static Method mBapStrSetContent, mBapStrSetEmpty;
    private static volatile Class cachedPpCls;
    private static Field fPpTimePos, fPpTotalTime;
    private static volatile Class cachedCshCls;
    private static Field fCshFsgHandle;
    private static volatile Class cachedAsCls;
    private static Field fAsSourceType;

    // Layer A 限流与状态记录
    private static int lastRewrittenTrackSeq = -1;
    private static int s21RewriteLogCount;
    private static int lastPushedPosSec = -1;
    private static int lastPushedDurSec = -1;
    private static boolean layerAErrLogged;

    // Layer B 适配位 1174 与只读 DSI 观测状态
    private static volatile int adapt1174State = ADAPT_UNKNOWN;
    private static boolean adaptQuerySent;
    private static long adaptQuerySentAtMs;
    private static int adaptQueryAttempts;
    private static boolean adaptSkipLogged;

    private static Object dsiProxyObj;
    private static Class kombiPicCls;
    private static Class kombiPicLsnCls;
    private static Class dsiInterceptorCls;
    private static Object kombiPicSvc;
    private static Method mRespCoverArt;
    private static Object kombiPicLsnProxy;
    private static boolean kombiLsnRegistered;
    private static Object dsiInterceptorProxy;
    private static boolean dsiInterceptorRegistered;
    private static Class resourceLocatorCls;
    private static Constructor ctorResourceLocatorStr;

    // DSI Utils 方法名解析缓存（volatile 保证安全发布，先写方法再置 true）
    private static volatile boolean dsiUtilsResolved;
    private static Method mUtilsGetTypeIdxStr;
    private static Method mUtilsGetTypeIdxCls;
    private static Method mUtilsGetRtSvcMethodName;
    private static int cachedKombiPicTypeIdx = Integer.MIN_VALUE;
    private static String[] testDsiMethodNames;

    // Layer B 日志节流
    private static int obsIndLogCount;
    private static String lastObsIndSig = "";
    private static long lastObsIndLogMs;
    private static int obsRespLogCount;
    private static String lastObsRespSig = "";
    private static long lastObsRespLogMs;
    private static int coverOverrideLogCount;

    // Layer C CoverArt 状态与熔断器
    private static volatile String activeCoverPath;
    private static volatile String activeCoverExt = "";
    private static volatile int activeCoverHandle = -1;
    private static int nextCoverHandle;
    private static volatile boolean coverArtPushed;
    private static int lastCoverSeq = -1;
    private static String lastCoverPath = "";
    private static long lastCoverLen = -1L;
    private static long lastCoverMtime = -1L;
    private static int lastPushedCoverMode = -1;
    private static int lastPushedC2Src = -1;
    private static int lastRejectedCoverSeq = -1;
    private static volatile Thread ownCoverCallThread;
    private static volatile int coverErrCount;
    private static volatile boolean coverTripped;

    private AudioBapBridge() {}

    static final class StageHook {
        final int fctId;
        Object stage;
        Field fContext;
        Method mSetDelegate;
        Object origCtx;
        Object proxyCtx;
        volatile boolean active;

        StageHook(int fctId) {
            this.fctId = fctId;
        }
    }

    // ==================== 公共生命周期入口 ====================

    /** 由 Activator.start(ctx) 调用：仅保存 BundleContext，延迟至开机 >=30s 在 vwcn-svc 懒发现。 */
    static void init(BundleContext ctx) {
        synchronized (LIFE_LOCK) {
            bundleContext = ctx;
            stopped = false;
            shutdownDone = false;
        }
    }

    /** 由 MediaBridge 在 DSI 回调或清理时调用：严格非阻塞，仅置 dirty 位并唤醒 vwcn-svc。 */
    static void onCarPlayMediaChanged(boolean trackChanged, boolean posChanged, boolean coverChanged) {
        if (stopped) return;
        if (trackChanged) dirtyTrack = true;
        if (posChanged) dirtyPos = true;
        if (coverChanged) dirtyCover = true;
        if (trackChanged || posChanged || coverChanged) {
            ServiceWorker.notifyNow();
        }
    }

    /** 由 ServiceWorker (vwcn-svc) 主循环调用：处理即时 dirty 通知与周期维护。 */
    static void poll() {
        if (stopped) return;
        long now = MonoTick.nowMs();
        if (!bypassBootGate && now < BOOT_GATE_MS) return;

        boolean doPeriodic = (lastPeriodicMs == 0L || (now - lastPeriodicMs) >= PERIODIC_INTERVAL_MS);
        boolean doDiscovery = (lastDiscoveryMs == 0L || (now - lastDiscoveryMs) >= DISCOVERY_RETRY_MS);

        boolean needTrack = dirtyTrack;
        boolean needPos = dirtyPos;
        boolean needCover = dirtyCover;
        boolean needCoverPush = dirtyCoverPush;
        boolean needSource = dirtySource;
        boolean needTeardown = pendingCoverTeardown;

        if (!doPeriodic && !needTrack && !needPos && !needCover
            && !needCoverPush && !needSource && !needTeardown) {
            return;
        }

        if (needTrack) dirtyTrack = false;
        if (needPos) dirtyPos = false;
        if (needCover) dirtyCover = false;
        if (needCoverPush) dirtyCoverPush = false;
        if (needSource) dirtySource = false;

        boolean layerAChanged = false;
        boolean modeChanged = false;
        if (doPeriodic) {
            lastPeriodicMs = now;
            int cfgMask = syncConfigFiles();
            layerAChanged = (cfgMask & 1) != 0;
            modeChanged = (cfgMask & 2) != 0;
        }

        if (doDiscovery) {
            lastDiscoveryMs = now;
            try { ensureAslDatapool(); } catch (Throwable ig) {}
            try { ensureBapAudioSd(); } catch (Throwable ig) {}
            try { ensureLayerBObservers(now); } catch (Throwable ig) {}
        }

        if (stopped) return;

        // 消费发现/重挂阶段可能新置位的刷新请求（如启动时序后到或阿语 resetBindingFactory 重挂）
        if (dirtyTrack) { needTrack = true; dirtyTrack = false; }
        if (dirtyPos) { needPos = true; dirtyPos = false; }
        if (dirtyCover) { needCover = true; dirtyCover = false; }
        if (dirtyCoverPush) { needCoverPush = true; dirtyCoverPush = false; }

        // 每次周期维护或切源通知均核对一次当前是否处于 CarPlay 音频焦点
        boolean cpAudioNow = isCarPlayAudioActive();
        boolean sourceToggled = (cpAudioNow != lastCarPlayAudio);
        if (sourceToggled) {
            lastCarPlayAudio = cpAudioNow;
            Log.log("audiobap: cpAudio=" + (cpAudioNow ? 1 : 0)
                + " (1470=" + readDatapoolInt(PROP_AUDIO_COMPONENT, 0)
                + " 2910062=" + readDatapoolInt(PROP_SI_CONN_TYPE, 0) + ")");
        }

        // Layer A: 文本（21）与播放进度（52）刷新
        try {
            if (layerAChanged) {
                refreshStage(FCT_CURRENT_STATION_INFO);
                refreshStage(FCT_PLAY_POSITION);
            } else if (sourceToggled) {
                refreshStage(FCT_CURRENT_STATION_INFO);
                refreshStage(FCT_PLAY_POSITION);
                if (!cpAudioNow) {
                    lastPushedPosSec = -1;
                    lastPushedDurSec = -1;
                }
            } else if (layerAEnabled && cpAudioNow) {
                if (needTrack) {
                    refreshStage(FCT_CURRENT_STATION_INFO);
                    refreshStage(FCT_PLAY_POSITION);
                } else if (needPos) {
                    maybeRefreshPlayPosition();
                }
            }
        } catch (Throwable t) {
            if (!layerAErrLogged) {
                layerAErrLogged = true;
                Log.log("audiobap: layerA poll err: " + t);
            }
        }

        // Layer C: 解耦专辑封面状态机（完全隔离在自身 try/catch 与熔断器内；总开关关闭时一并退让）
        if (doPeriodic || layerAChanged || needCover || needCoverPush || needSource || sourceToggled || modeChanged || needTeardown) {
            reconcileCoverArtSafe(now, cpAudioNow, needCoverPush || sourceToggled || modeChanged || layerAChanged);
        }
    }

    /** 由 Activator.stop() 与 ServiceWorker 退出时调用（幂等）：清封面、还原全部委托、反注册监听并刷新 LSG 49。 */
    static void shutdown() {
        synchronized (LIFE_LOCK) {
            if (shutdownDone) return;
            shutdownDone = true;
            stopped = true;
        }

        // 1. 立即清空内存封面态并下发 NOPICTURE 防止残图
        boolean hadCover = false;
        synchronized (COVER_LOCK) {
            hadCover = coverArtPushed || activeCoverPath != null;
            activeCoverPath = null;
            activeCoverExt = "";
            activeCoverHandle = -1;
        }
        if (hadCover) {
            try { sendCoverArtClearInternal(); } catch (Throwable ig) {}
        }

        // 2. 还原全部 BAP Stage 委托
        synchronized (HOOK_LOCK) {
            restoreStageLocked(hook16);
            restoreStageLocked(hook22);
            restoreStageLocked(hook21);
            restoreStageLocked(hook52);
        }

        // 3. 反注册 DSI 监听/拦截器与 ASLDatapoolObserver
        unregisterDsiHooks();
        unregisterDatapoolObserver();

        // 4. 通知 BAP AudioSD 重新按原厂状态刷新 16/21/22/52
        refreshStage(FCT_ACTIVE_SOURCE);
        refreshStage(FCT_CURRENT_STATION_INFO);
        refreshStage(FCT_CURRENT_STATION_HANDLE);
        refreshStage(FCT_PLAY_POSITION);

        Log.log("audiobap: shutdown complete");
    }

    // ==================== 文本清洗与数值辅助（Java 1.4） ====================

    /** 清洗控制字符并安全截断至 <= maxLen 字符，防止拆分 UTF-16 代理对。 */
    static String cleanBapText(String s, int maxLen) {
        if (s == null || maxLen <= 0) return "";
        int len = s.length();
        if (len == 0) return "";
        StringBuffer sb = new StringBuffer(len < maxLen ? len : maxLen);
        int i = 0;
        // 跳过前导空白与控制字符
        while (i < len) {
            char c = s.charAt(i);
            if (c <= ' ' || c == 0x7F) {
                i++;
            } else {
                break;
            }
        }
        for (; i < len && sb.length() < maxLen; i++) {
            char c = s.charAt(i);
            if (c == '\r' || c == '\n' || c == '\t') {
                sb.append(' ');
            } else if (c < 0x20 || c == 0x7F) {
                continue;
            } else {
                sb.append(c);
            }
        }
        int end = sb.length();
        // 去掉末尾空白
        while (end > 0 && sb.charAt(end - 1) <= ' ') {
            end--;
        }
        // 避免截断在 UTF-16 高代理项（如 Emoji 半截）
        if (end > 0) {
            char last = sb.charAt(end - 1);
            if (last >= 0xD800 && last <= 0xDBFF) {
                end--;
                while (end > 0 && sb.charAt(end - 1) <= ' ') {
                    end--;
                }
            }
        }
        if (end <= 0) return "";
        return (end == sb.length()) ? sb.toString() : sb.substring(0, end);
    }

    static int clampInt(int v, int minVal, int maxVal) {
        if (v < minVal) return minVal;
        if (v > maxVal) return maxVal;
        return v;
    }

    static String toLowerAscii(String s) {
        if (s == null) return "";
        int len = s.length();
        StringBuffer sb = new StringBuffer(len);
        for (int i = 0; i < len; i++) {
            char c = s.charAt(i);
            if (c >= 'A' && c <= 'Z') c = (char) (c + 32);
            sb.append(c);
        }
        return sb.toString();
    }

    /** 仅提取小写扩展名用于校验与脱敏日志（绝不返回目录或文件名）。 */
    static String extractExtOnly(String path) {
        if (path == null || path.length() < 2) return "";
        int slash = path.lastIndexOf('/');
        int dot = path.lastIndexOf('.');
        if (dot <= slash + 1 || dot >= path.length() - 1) return "";
        int extLen = path.length() - dot - 1;
        if (extLen > 8) return "";
        return toLowerAscii(path.substring(dot + 1));
    }

    static boolean isSupportedCoverExt(String ext) {
        return "jpg".equals(ext) || "jpeg".equals(ext) || "png".equals(ext)
            || "gif".equals(ext) || "bmp".equals(ext);
    }

    private static boolean isAllowedC2SrcType(int src) {
        return src == 15 || src == 16 || src == 19 || src == 21 || src == 22;
    }

    // ==================== 热开关配置同步（仅在 vwcn-svc） ====================

    /** 由 ServiceWorker.refreshAllConfigs() 每 2s 调用：隔离 Flash stat 远离回调与高频路径。 */
    static void refreshConfig() {
        File pf = audioBapPersistOffFile;
        boolean off = (pf != null && pf.exists());
        if (off != persistAudioBapOff) {
            persistAudioBapOff = off;
            ServiceWorker.notifyNow();
        }
    }

    private static int syncConfigFiles() {
        int changedMask = 0;
        boolean newLayerA = !persistAudioBapOff && !(audioBapOffFile != null && audioBapOffFile.exists());
        if (newLayerA != layerAEnabled) {
            layerAEnabled = newLayerA;
            changedMask |= 1;
            Log.log("audiobap: layerA=" + (newLayerA ? "on" : "off")
                + (persistAudioBapOff ? " (persist)" : ""));
        }

        String raw = readSmallTextFile(coverArtModeFile, 64);
        if (!raw.equals(lastModeRaw)) {
            lastModeRaw = raw;
            int newMode = MODE_C1;
            boolean newForce = false;
            int newC2Src = SOURCETYPE_PORTABLE_DEVICE;
            String norm = toLowerAscii(raw.trim());
            if (norm.length() == 0 || "c1".equals(norm) || "1".equals(norm) || "default".equals(norm)) {
                newMode = MODE_C1;
                newForce = false;
            } else if ("off".equals(norm) || "0".equals(norm) || "false".equals(norm) || "disable".equals(norm)) {
                newMode = MODE_OFF;
                newForce = false;
            } else if ("force_c1".equals(norm)) {
                newMode = MODE_C1;
                newForce = true;
            } else if ("c2".equals(norm)) {
                newMode = MODE_C2;
                newForce = false;
                newC2Src = SOURCETYPE_PORTABLE_DEVICE;
            } else if ("force_c2".equals(norm)) {
                newMode = MODE_C2;
                newForce = true;
                newC2Src = SOURCETYPE_PORTABLE_DEVICE;
            } else if (norm.startsWith("c2:") || norm.startsWith("force_c2:")) {
                boolean f = norm.startsWith("force_c2:");
                int colon = norm.indexOf(':');
                int parsed = parsePositiveInt(norm.substring(colon + 1), -1);
                newMode = MODE_C2;
                newForce = f;
                if (isAllowedC2SrcType(parsed)) {
                    newC2Src = parsed;
                } else {
                    newC2Src = SOURCETYPE_PORTABLE_DEVICE;
                    Log.log("audiobap: invalid c2 srcType=" + parsed + ", fallback=15");
                }
            } else {
                newMode = MODE_OFF;
                newForce = false;
                if (!unknownModeLogged) {
                    unknownModeLogged = true;
                    Log.log("audiobap: unknown coverart mode len=" + norm.length() + " -> off");
                }
            }

            if (newMode != coverArtMode || newForce != coverForceMode || newC2Src != c2SrcType) {
                coverArtMode = newMode;
                coverForceMode = newForce;
                c2SrcType = newC2Src;
                adaptSkipLogged = false;
                if (norm.length() == 0 || newMode != MODE_OFF || "off".equals(norm) || "0".equals(norm) || "false".equals(norm) || "disable".equals(norm)) {
                    unknownModeLogged = false;
                }
                changedMask |= 2;
                Log.log("audiobap: coverart mode=" + modeName(newMode)
                    + " force=" + (newForce ? 1 : 0) + " c2src=" + newC2Src);
            }
        }
        return changedMask;
    }

    private static String modeName(int m) {
        if (m == MODE_C1) return "c1";
        if (m == MODE_C2) return "c2";
        return "off";
    }

    private static String readSmallTextFile(File f, int maxBytes) {
        if (f == null || !f.exists() || !f.isFile()) return "";
        FileInputStream fis = null;
        try {
            fis = new FileInputStream(f);
            byte[] buf = new byte[maxBytes];
            int n = fis.read(buf);
            if (n <= 0) return "";
            return new String(buf, 0, n).trim();
        } catch (Throwable ig) {
            return "";
        } finally {
            if (fis != null) try { fis.close(); } catch (Throwable ig) {}
        }
    }

    private static int parsePositiveInt(String s, int defVal) {
        if (s == null || s.length() == 0) return defVal;
        int val = 0;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c < '0' || c > '9') return defVal;
            val = val * 10 + (c - '0');
            if (val > 9999) return defVal;
        }
        return val;
    }

    // ==================== ASLDatapool 硬门禁与观察者 ====================

    private static void ensureAslDatapool() {
        if (aslDatapool == null) {
            Object dp = null;
            BundleContext ctx = resolveBundleContext();
            if (ctx != null) {
                try {
                    ServiceReference ref = ctx.getServiceReference(CLS_ASL_DATAPOOL);
                    if (ref != null) {
                        dp = ctx.getService(ref);
                        if (dp != null) {
                            aslDpRef = ref;
                            aslDpRefCtx = ctx;
                        }
                    }
                } catch (Throwable ig) {}
            }
            if (dp == null) {
                try {
                    Class apiCls = Class.forName(CLS_API_FACTORY);
                    Method mGetFac = apiCls.getMethod("getAPIFactory", new Class[0]);
                    Object fac = mGetFac.invoke(null, new Object[0]);
                    if (fac != null) {
                        dp = Reflect.invokeZero(fac, "getDataPool");
                    }
                } catch (Throwable ig) {}
            }
            if (dp != null) {
                aslDatapool = dp;
                mDpGetInt = Reflect.findPublicMethod(dp.getClass(), "getInteger",
                    new Class[] { Integer.TYPE, Integer.TYPE });
                Log.log("audiobap: ASLDatapool ready (" + dp.getClass().getName() + ")");
            }
        }

        if (aslDatapool != null && !dpObserverRegistered) {
            registerDatapoolObserver();
        }
    }

    private static BundleContext resolveBundleContext() {
        BundleContext ctx = bundleContext;
        if (ctx != null) return ctx;
        try {
            Class smCls = Class.forName(CLS_SERVICE_MANAGER);
            Field f = findDeclaredField(smCls, "bundleContext");
            if (f != null) {
                Object raw = f.get(null);
                if (raw instanceof BundleContext) return (BundleContext) raw;
            }
        } catch (Throwable ig) {}
        return null;
    }

    private static void registerDatapoolObserver() {
        Object dp = aslDatapool;
        if (dp == null) return;
        try {
            Class obsCls = null;
            try {
                obsCls = Class.forName(CLS_ASL_DP_OBSERVER);
            } catch (ClassNotFoundException cnf) {
                // 单元测试 mock Datapool：按 registerObserver(int, <iface>) 参数类型自动推导
                Method mReg = findMethodByNameAndSigPrefix(dp.getClass(), "registerObserver", Integer.TYPE);
                if (mReg != null) {
                    Class[] pt = mReg.getParameterTypes();
                    if (pt.length == 2 && pt[1].isInterface()) {
                        obsCls = pt[1];
                    }
                }
            }
            if (obsCls == null) return;
            Method mReg = Reflect.findPublicMethod(dp.getClass(), "registerObserver",
                new Class[] { Integer.TYPE, obsCls });
            if (mReg == null) return;
            Method mUnreg = Reflect.findPublicMethod(dp.getClass(), "unregisterObserver",
                new Class[] { Integer.TYPE, obsCls });
            Object proxy = Reflect.newProxy(obsCls, new InvocationHandler() {
                public Object invoke(Object p, Method m, Object[] args) throws Throwable {
                    String name = m.getName();
                    if (Reflect.isObjectMethod(name)) {
                        return Reflect.handleObjectMethod(p, name, args, "vwcn.AudioBapBridge$DpObs");
                    }
                    if (!stopped) {
                        dirtySource = true;
                        ServiceWorker.notifyNow();
                    }
                    return Reflect.defaultReturn(m);
                }
            });
            mReg.invoke(dp, new Object[] { new Integer(PROP_AUDIO_COMPONENT), proxy });
            mReg.invoke(dp, new Object[] { new Integer(PROP_SI_CONN_TYPE), proxy });
            mDpRegObs = mReg;
            mDpUnregObs = mUnreg;
            dpObserverProxy = proxy;
            dpObserverRegistered = true;
            Log.log("audiobap: ASLDatapoolObserver registered (1470, 2910062)");
        } catch (Throwable t) {
            // 降级为 ServiceWorker 1s 轮询，永不阻断
            dpObserverRegistered = true;
            Log.log("audiobap: ASLDatapoolObserver fallback poll (" + t.getClass().getName() + ")");
        }
    }

    private static void unregisterDatapoolObserver() {
        try {
            if (aslDatapool != null && mDpUnregObs != null && dpObserverProxy != null) {
                mDpUnregObs.invoke(aslDatapool, new Object[] { new Integer(PROP_AUDIO_COMPONENT), dpObserverProxy });
                mDpUnregObs.invoke(aslDatapool, new Object[] { new Integer(PROP_SI_CONN_TYPE), dpObserverProxy });
            }
        } catch (Throwable ig) {}
        dpObserverRegistered = false;
        dpObserverProxy = null;
        try {
            if (aslDpRefCtx != null && aslDpRef != null) {
                aslDpRefCtx.ungetService(aslDpRef);
            }
        } catch (Throwable ig) {}
        aslDpRef = null;
        aslDpRefCtx = null;
    }

    static int readDatapoolInt(int propId, int defVal) {
        Object dp = aslDatapool;
        Method m = mDpGetInt;
        if (dp == null || m == null) return defVal;
        try {
            Object v = m.invoke(dp, new Object[] { new Integer(propId), new Integer(defVal) });
            return (v instanceof Number) ? ((Number) v).intValue() : defVal;
        } catch (Throwable ig) {
            return defVal;
        }
    }

    /** 硬门禁：仅当音频焦点为 SmartphoneIntegration (1470==6) 且连接类型为 CarPlay (2910062==2) 时返回 true。 */
    static boolean isCarPlayAudioActive() {
        if (readDatapoolInt(PROP_AUDIO_COMPONENT, 0) != AUDIO_COMP_SMARTPHONE) return false;
        return readDatapoolInt(PROP_SI_CONN_TYPE, 0) == SI_CONN_CARPLAY;
    }

    // ==================== BAP AudioSD (LSG 49) 发现与 Stage 包装 ====================

    private static void ensureBapAudioSd() {
        if (bapDispatcher == null) {
            Object disp = discoverBapDispatcher();
            if (disp == null) return;
            Method getLcu = Reflect.findPublicMethod(disp.getClass(), "getLogicalControlUnit",
                new Class[] { Integer.TYPE });
            Method procDp = Reflect.findPublicMethod(disp.getClass(), "processDatapoolChangeWithThreadChange",
                new Class[] { Integer.TYPE, Integer.TYPE, Integer.TYPE });
            if (getLcu == null) return;
            bapDispatcher = disp;
            mGetLcu = getLcu;
            mProcDpChange = procDp;
            Log.log("audiobap: BAPDispatcher ready (" + disp.getClass().getName() + ")");
        }

        Object bapDp = fetchAudioSdDataPool();
        if (bapDp == null) return;

        synchronized (HOOK_LOCK) {
            if (stopped) return;
            hook21 = ensureStageHookedLocked(bapDp, FCT_CURRENT_STATION_INFO, hook21);
            hook52 = ensureStageHookedLocked(bapDp, FCT_PLAY_POSITION, hook52);
        }
    }

    /** 严禁调用 new BAPInterfaceProvider(ctx).getBapDispatcher()！仅反射读取静态字段等待就绪。 */
    private static Object discoverBapDispatcher() {
        try {
            Class provCls = Class.forName(CLS_BAP_PROVIDER);
            Field f = findDeclaredField(provCls, "_bapDispatcher");
            if (f != null && Modifier.isStatic(f.getModifiers())) {
                Object v = f.get(null);
                if (v != null) return v;
            }
        } catch (Throwable ig) {}
        try {
            Class apiCls = Class.forName(CLS_API_FACTORY);
            Field f = findDeclaredField(apiCls, "bapDispatcher");
            if (f != null && Modifier.isStatic(f.getModifiers())) {
                Object v = f.get(null);
                if (v != null) return v;
            }
        } catch (Throwable ig) {}
        return null;
    }

    private static Object fetchAudioSdDataPool() {
        Object disp = bapDispatcher;
        Method getLcu = mGetLcu;
        if (disp == null || getLcu == null) return null;
        try {
            Object lcu = getLcu.invoke(disp, new Object[] { new Integer(LSG_AUDIO_SD) });
            if (lcu == null) return null;
            return Reflect.invokeZero(lcu, "getContextDataPool");
        } catch (Throwable ig) {
            return null;
        }
    }

    private static Object fetchStage(Object bapDp, int fctId) {
        if (bapDp == null) return null;
        try {
            Method mGetStage = Reflect.findPublicMethod(bapDp.getClass(), "getStage",
                new Class[] { Integer.TYPE });
            if (mGetStage == null) return null;
            return mGetStage.invoke(bapDp, new Object[] { new Integer(fctId) });
        } catch (Throwable ig) {
            return null;
        }
    }

    private static StageHook ensureStageHookedLocked(Object bapDp, int fctId, StageHook existing) {
        Object stage = fetchStage(bapDp, fctId);
        if (stage == null) return existing;

        Field fCtx = findDeclaredField(stage.getClass(), "context");
        Method mSetDel = findSingleArgInterfaceMethod(stage.getClass(), "setDelegate");
        if (mSetDel == null) return existing;

        Object curCtx = readStageContext(stage, fCtx);
        if (curCtx == null) return existing;

        // 已挂接且当前 stage / context 未被 Arabic resetBindingFactory() 替换 -> 直接返回
        if (existing != null && existing.active && existing.stage == stage && curCtx == existing.proxyCtx) {
            return existing;
        }

        // 防止意外重复套娃
        if (Proxy.isProxyClass(curCtx.getClass())
            && (Proxy.getInvocationHandler(curCtx) instanceof StageCtxHandler)) {
            return existing;
        }

        try {
            Class ctxIface = mSetDel.getParameterTypes()[0];
            StageCtxHandler handler = new StageCtxHandler(fctId, curCtx);
            Object proxyCtx = Reflect.newProxy(ctxIface, handler);
            mSetDel.invoke(stage, new Object[] { proxyCtx });

            StageHook h = (existing != null) ? existing : new StageHook(fctId);
            h.stage = stage;
            h.fContext = fCtx;
            h.mSetDelegate = mSetDel;
            h.origCtx = curCtx;
            h.proxyCtx = proxyCtx;
            h.active = true;
            if (fctId == FCT_CURRENT_STATION_INFO) dirtyTrack = true;
            else if (fctId == FCT_PLAY_POSITION) dirtyPos = true;
            Log.log("audiobap: hooked stage " + fctId + " (" + stage.getClass().getName() + ")");
            return h;
        } catch (Throwable t) {
            Log.log("audiobap: hook stage " + fctId + " err: " + t.getClass().getName());
            return existing;
        }
    }

    private static boolean restoreStageLocked(StageHook h) {
        if (h == null || !h.active) return false;
        boolean restored = false;
        try {
            if (h.stage != null && h.mSetDelegate != null && h.origCtx != null) {
                Object curCtx = readStageContext(h.stage, h.fContext);
                if (curCtx == h.proxyCtx || curCtx == null) {
                    h.mSetDelegate.invoke(h.stage, new Object[] { h.origCtx });
                    restored = true;
                }
            }
        } catch (Throwable ig) {}
        h.active = false;
        h.proxyCtx = null;
        h.origCtx = null;
        h.stage = null;
        if (restored) {
            Log.log("audiobap: restored stage " + h.fctId);
        }
        return restored;
    }

    private static Object readStageContext(Object stage, Field fCtx) {
        if (stage == null) return null;
        if (fCtx != null) {
            try { return fCtx.get(stage); } catch (Throwable ig) {}
        }
        return Reflect.invokeZero(stage, "getDelegate");
    }

    /** 严格使用 processDatapoolChangeWithThreadChange(49, fctId, -1)，绝不调用已废弃的 processStageOutputValueWithThreadChange。 */
    static void refreshStage(int fctId) {
        Object disp = bapDispatcher;
        Method m = mProcDpChange;
        if (disp == null || m == null) return;
        try {
            m.invoke(disp, new Object[] {
                new Integer(LSG_AUDIO_SD), new Integer(fctId), new Integer(-1)
            });
        } catch (Throwable ig) {}
    }

    private static void maybeRefreshPlayPosition() {
        int posMs, durMs;
        synchronized (SNAP_LOCK) {
            MediaBridge.copyCarPlayState(SVC_SNAP_STR, SVC_SNAP_TIM);
            posMs = SVC_SNAP_TIM[1];
            durMs = SVC_SNAP_TIM[2];
        }
        if (durMs <= 0 || posMs < 0) {
            lastPushedPosSec = -1;
            lastPushedDurSec = -1;
            return;
        }
        int posSec = clampInt(posMs / 1000, 0, 65534);
        int durSec = clampInt(durMs / 1000, 1, 65534);
        if (posSec != lastPushedPosSec || durSec != lastPushedDurSec) {
            refreshStage(FCT_PLAY_POSITION);
        }
    }

    // ==================== Stage Delegate & PropertyListener 代理 ====================

    private static final class StageCtxHandler implements InvocationHandler {
        final int fctId;
        final Object origCtx;
        private Object lastOrigPL;
        private Object lastWrapPL;

        StageCtxHandler(int fctId, Object origCtx) {
            this.fctId = fctId;
            this.origCtx = origCtx;
        }

        public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
            String name = method.getName();
            if (Reflect.isObjectMethod(name)) {
                return Reflect.handleObjectMethod(proxy, name, args, "vwcn.AudioBapBridge$Ctx#" + fctId);
            }
            if ("getPropertyListener".equals(name)) {
                Object origPL = Reflect.invokeForward(origCtx, method, args);
                if (origPL == null) return null;
                if (Proxy.isProxyClass(origPL.getClass())
                    && (Proxy.getInvocationHandler(origPL) instanceof PropListenerHandler)) {
                    return origPL;
                }
                synchronized (this) {
                    if (origPL == lastOrigPL && lastWrapPL != null) {
                        return lastWrapPL;
                    }
                    Class plIface = method.getReturnType();
                    if (plIface == null || !plIface.isInterface()) {
                        return origPL;
                    }
                    Object wrap = Reflect.newProxy(plIface, new PropListenerHandler(fctId, origPL));
                    lastOrigPL = origPL;
                    lastWrapPL = wrap;
                    return wrap;
                }
            }
            return Reflect.invokeForward(origCtx, method, args);
        }
    }

    private static final class PropListenerHandler implements InvocationHandler {
        final int fctId;
        final Object origPL;

        PropListenerHandler(int fctId, Object origPL) {
            this.fctId = fctId;
            this.origPL = origPL;
        }

        public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
            String name = method.getName();
            if (Reflect.isObjectMethod(name)) {
                return Reflect.handleObjectMethod(proxy, name, args, "vwcn.AudioBapBridge$PL#" + fctId);
            }
            if (!stopped && "statusProperty".equals(name) && args != null && args.length >= 1 && args[0] != null) {
                Object entity = args[0];
                if (fctId == FCT_CURRENT_STATION_INFO) {
                    try {
                        mutateCurrentStationInfo(entity);
                    } catch (Throwable t) {
                        if (!layerAErrLogged) {
                            layerAErrLogged = true;
                            Log.log("audiobap: s21 mutate err: " + t.getClass().getName());
                        }
                    }
                } else if (fctId == FCT_PLAY_POSITION) {
                    try {
                        mutatePlayPosition(entity);
                    } catch (Throwable t) {
                        if (!layerAErrLogged) {
                            layerAErrLogged = true;
                            Log.log("audiobap: s52 mutate err: " + t.getClass().getName());
                        }
                    }
                } else if (fctId == FCT_CURRENT_STATION_HANDLE) {
                    try {
                        mutateStationHandle(entity);
                    } catch (Throwable t) {
                        onCoverError("s22", t);
                    }
                } else if (fctId == FCT_ACTIVE_SOURCE) {
                    try {
                        mutateActiveSource(entity);
                    } catch (Throwable t) {
                        onCoverError("s16", t);
                    }
                }
            }
            return Reflect.invokeForward(origPL, method, args);
        }
    }

    /** Layer A - Stage 21 (CurrentStationInfo_Status) 原地改写；非 CarPlay 或歌名为空时 100% 透传。 */
    private static void mutateCurrentStationInfo(Object entity) throws Throwable {
        if (!layerAEnabled || !isCarPlayAudioActive()) return;

        String rawTitle, rawArtist, rawAlbum;
        int trackSeq;
        synchronized (SNAP_LOCK) {
            boolean hasCp = MediaBridge.copyCarPlayState(BAP_SNAP_STR, BAP_SNAP_TIM);
            if (!hasCp) return;
            rawTitle = BAP_SNAP_STR[0];
            rawArtist = BAP_SNAP_STR[1];
            rawAlbum = BAP_SNAP_STR[2];
            trackSeq = BAP_SNAP_TIM[3];
        }

        String cTitle = cleanBapText(rawTitle, BAP_MAX_TEXT);
        if (cTitle.length() == 0) return;

        String cArtist = cleanBapText(rawArtist, BAP_MAX_TEXT);
        String cAlbum = cleanBapText(rawAlbum, BAP_MAX_TEXT);

        ensureCsiFields(entity.getClass());
        if (fCsiPi == null || fCsiPiType == null) return;

        setBapStringField(entity, fCsiPi, cTitle);
        fCsiPiType.setInt(entity, PI_TYPE_TITLE);

        if (fCsiSi != null && fCsiSiType != null) {
            if (cArtist.length() > 0) {
                setBapStringField(entity, fCsiSi, cArtist);
                fCsiSiType.setInt(entity, SI_TYPE_ARTIST);
            } else {
                setBapStringEmptyField(entity, fCsiSi);
                fCsiSiType.setInt(entity, SI_TYPE_UNKNOWN);
            }
        }

        if (fCsiTi != null && fCsiTiType != null) {
            if (cAlbum.length() > 0) {
                setBapStringField(entity, fCsiTi, cAlbum);
                fCsiTiType.setInt(entity, TI_TYPE_ALBUM);
            } else {
                setBapStringEmptyField(entity, fCsiTi);
                fCsiTiType.setInt(entity, TI_TYPE_ANY_UNKNOWN);
            }
        }

        if (fCsiQi != null && fCsiQiType != null) {
            setBapStringEmptyField(entity, fCsiQi);
            fCsiQiType.setInt(entity, QI_TYPE_ANY_UNKNOWN);
        }

        if (trackSeq != lastRewrittenTrackSeq) {
            lastRewrittenTrackSeq = trackSeq;
            s21RewriteLogCount++;
            if (s21RewriteLogCount <= 10 || (s21RewriteLogCount % 50) == 0) {
                Log.log("audiobap: s21 rewrite #" + s21RewriteLogCount
                    + " seq=" + trackSeq
                    + " len=" + cTitle.length() + "/" + cArtist.length() + "/" + cAlbum.length());
            }
        }
    }

    /** Layer A - Stage 52 (PlayPosition_Status) 原地改写；durMs <= 0 或非 CarPlay 时 100% 透传。 */
    private static void mutatePlayPosition(Object entity) throws Throwable {
        if (!layerAEnabled || !isCarPlayAudioActive()) return;

        int posMs, durMs;
        synchronized (SNAP_LOCK) {
            boolean hasCp = MediaBridge.copyCarPlayState(BAP_SNAP_STR, BAP_SNAP_TIM);
            if (!hasCp) return;
            posMs = BAP_SNAP_TIM[1];
            durMs = BAP_SNAP_TIM[2];
        }
        if (durMs <= 0 || posMs < 0) {
            lastPushedPosSec = -1;
            lastPushedDurSec = -1;
            return;
        }

        ensurePpFields(entity.getClass());
        if (fPpTimePos == null || fPpTotalTime == null) return;

        int posSec = clampInt(posMs / 1000, 0, 65534);
        int durSec = clampInt(durMs / 1000, 1, 65534);
        fPpTimePos.setInt(entity, posSec);
        fPpTotalTime.setInt(entity, durSec);
        lastPushedPosSec = posSec;
        lastPushedDurSec = durSec;
    }

    /** Layer C - Stage 22 (CurrentStation_Handle_Status)：仅在 CarPlay 有效封面在位时填 fsgHandle。 */
    private static void mutateStationHandle(Object entity) throws Throwable {
        if (!isCoverArtActiveNow()) return;
        int handle = activeCoverHandle;
        if (handle < 1 || handle > 65534) return;
        ensureCshFields(entity.getClass());
        if (fCshFsgHandle == null) return;
        fCshFsgHandle.setInt(entity, handle);
    }

    /** Layer C - Stage 16 (ActiveSource_Status)：仅在 c2 模式且 CarPlay 有效封面在位时映射 sourceType。 */
    private static void mutateActiveSource(Object entity) throws Throwable {
        if (coverArtMode != MODE_C2 || !isCoverArtActiveNow()) return;
        int src = c2SrcType;
        if (!isAllowedC2SrcType(src)) return;
        ensureAsFields(entity.getClass());
        if (fAsSourceType == null) return;
        fAsSourceType.setInt(entity, src);
    }

    private static void ensureCsiFields(Class cls) {
        if (cachedCsiCls == cls) return;
        fCsiPi = findDeclaredField(cls, "primaryInformation");
        fCsiPiType = findDeclaredField(cls, "pi_Type");
        fCsiSi = findDeclaredField(cls, "secondaryInformation");
        fCsiSiType = findDeclaredField(cls, "si_Type");
        fCsiTi = findDeclaredField(cls, "tertiaryInformation");
        fCsiTiType = findDeclaredField(cls, "ti_Type");
        fCsiQi = findDeclaredField(cls, "quaternaryInformation");
        fCsiQiType = findDeclaredField(cls, "qi_Type");
        cachedCsiCls = cls;
    }

    private static void ensurePpFields(Class cls) {
        if (cachedPpCls == cls) return;
        fPpTimePos = findDeclaredField(cls, "timePosition");
        fPpTotalTime = findDeclaredField(cls, "totalPlayTime");
        cachedPpCls = cls;
    }

    private static void ensureCshFields(Class cls) {
        if (cachedCshCls == cls) return;
        fCshFsgHandle = findDeclaredField(cls, "fsgHandle");
        cachedCshCls = cls;
    }

    private static void ensureAsFields(Class cls) {
        if (cachedAsCls == cls) return;
        fAsSourceType = findDeclaredField(cls, "sourceType");
        cachedAsCls = cls;
    }

    private static void ensureBapStringMethods(Class cls) {
        if (cachedBapStrCls == cls) return;
        mBapStrSetContent = Reflect.findPublicMethod(cls, "setContent", new Class[] { String.class });
        mBapStrSetEmpty = Reflect.findPublicMethod(cls, "setEmptyString", new Class[0]);
        cachedBapStrCls = cls;
    }

    private static void setBapStringField(Object entity, Field f, String value) throws Throwable {
        Object bs = f.get(entity);
        if (bs == null) return;
        ensureBapStringMethods(bs.getClass());
        if (mBapStrSetContent != null) {
            mBapStrSetContent.invoke(bs, new Object[] { value });
        }
    }

    private static void setBapStringEmptyField(Object entity, Field f) throws Throwable {
        Object bs = f.get(entity);
        if (bs == null) return;
        ensureBapStringMethods(bs.getClass());
        if (mBapStrSetEmpty != null) {
            mBapStrSetEmpty.invoke(bs, new Object[0]);
        } else if (mBapStrSetContent != null) {
            mBapStrSetContent.invoke(bs, new Object[] { "" });
        }
    }

    // ==================== Layer B: 适配位 1174 与只读 DSI 观测 ====================

    private static void ensureLayerBObservers(long now) {
        if (!adaptQuerySent && adapt1174State == ADAPT_UNKNOWN && adaptQueryAttempts < 6) {
            adaptQueryAttempts++;
            queryAdapt1174Once(now);
        }
        ensureKombiPictureServerHooks();
    }

    private static void queryAdapt1174Once(long now) {
        try {
            Class diagFacCls = Class.forName(CLS_DIAG_FACTORY);
            Method mGetDiag = diagFacCls.getMethod("getDiagnosisApi", new Class[0]);
            Object diagApi = mGetDiag.invoke(null, new Object[0]);
            if (diagApi == null) return;
            Object adaptApi = Reflect.invokeZero(diagApi, "getAdaptionApi");
            if (adaptApi == null) return;

            Class respCls = Class.forName(CLS_ADAPTION_RESP);
            Method mReq = Reflect.findPublicMethod(adaptApi.getClass(), "requestDashboardDisplayConfig",
                new Class[] { respCls });
            if (mReq == null) return;

            Object respProxy = Reflect.newProxy(respCls, new AdaptionRespHandler());
            mReq.invoke(adaptApi, new Object[] { respProxy });
            adaptQuerySent = true;
            adaptQuerySentAtMs = now;
        } catch (ClassNotFoundException cnf) {
            adaptQueryAttempts = 6;
        } catch (Throwable t) {
            if (adaptQueryAttempts >= 6) {
                Log.log("audiobap: adapt 1174 query unavailable (" + t.getClass().getName() + ")");
            }
        }
    }

    static final class AdaptionRespHandler implements InvocationHandler {
        public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
            String name = method.getName();
            if (Reflect.isObjectMethod(name)) {
                return Reflect.handleObjectMethod(proxy, name, args, "vwcn.AudioBapBridge$Adapt1174");
            }
            if ("onSuccess".equals(name) && args != null && args.length >= 1 && args[0] != null) {
                try {
                    Object access = args[0];
                    Method mGetBool = Reflect.findPublicMethod(access.getClass(), "getBoolean",
                        new Class[] { Integer.TYPE });
                    if (mGetBool != null) {
                        Object res = mGetBool.invoke(access, new Object[] { new Integer(ADAPT_BIT_COVER_ART) });
                        if (res instanceof Boolean) {
                            boolean val = ((Boolean) res).booleanValue();
                            adapt1174State = val ? ADAPT_TRUE : ADAPT_FALSE;
                            Log.log("audiobap: adapt 1174=" + val);
                            dirtyCover = true;
                            ServiceWorker.notifyNow();
                        }
                    }
                } catch (Throwable t) {
                    Log.log("audiobap: adapt 1174 parse err: " + t.getClass().getName());
                }
            } else if ("onError".equals(name)) {
                Log.log("audiobap: adapt 1174=error");
            }
            return Reflect.defaultReturn(method);
        }
    }

    private static void ensureKombiPictureServerHooks() {
        Object proxy = dsiProxyObj;
        if (proxy == null) {
            try {
                proxy = DSIProxyFactory.getDSIProxyAPI().getDSIProxy();
                dsiProxyObj = proxy;
            } catch (Throwable ig) {}
        }
        if (proxy == null) return;

        try {
            if (kombiPicCls == null) kombiPicCls = Class.forName(CLS_KOMBI_PIC_SVC);
            if (kombiPicLsnCls == null) kombiPicLsnCls = Class.forName(CLS_KOMBI_PIC_LSN);
            if (dsiInterceptorCls == null) dsiInterceptorCls = Class.forName(CLS_DSI_INTERCEPTOR);
            if (resourceLocatorCls == null) resourceLocatorCls = Class.forName(CLS_RESOURCE_LOCATOR);
        } catch (Throwable ig) {
            return;
        }

        if (ctorResourceLocatorStr == null && resourceLocatorCls != null) {
            try {
                ctorResourceLocatorStr = resourceLocatorCls.getConstructor(new Class[] { String.class });
            } catch (Throwable ig) {}
        }

        // 1. Live DSIKombiPictureServer proxy
        if (kombiPicSvc == null && kombiPicCls != null) {
            try {
                Object svc = null;
                if (proxy instanceof DSIProxy) {
                    svc = ((DSIProxy) proxy).getService(null, kombiPicCls);
                } else {
                    Method mGet = Reflect.findPublicMethod(proxy.getClass(), "getService",
                        new Class[] { Target.class, Class.class });
                    if (mGet != null) {
                        svc = mGet.invoke(proxy, new Object[] { null, kombiPicCls });
                    }
                }
                if (svc != null && resourceLocatorCls != null) {
                    Method mResp = Reflect.findPublicMethod(svc.getClass(), "responseCoverArt",
                        new Class[] { Long.TYPE, Integer.TYPE, Integer.TYPE, Integer.TYPE, resourceLocatorCls });
                    if (mResp != null) {
                        kombiPicSvc = svc;
                        mRespCoverArt = mResp;
                        dirtyCoverPush = true;
                        Log.log("audiobap: DSIKombiPictureServer service ready");
                    }
                }
            } catch (Throwable ig) {}
        }

        // 2. Read-only DSIKombiPictureServerListener (indicationCoverArt)
        if (!kombiLsnRegistered && kombiPicLsnCls != null) {
            try {
                Method mAdd = Reflect.findPublicMethod(proxy.getClass(), "addResponseListener",
                    new Class[] { Target.class, Class.class, DSIListener.class });
                if (mAdd != null) {
                    Object lsn = Reflect.newProxy(kombiPicLsnCls, new KombiPicListenerHandler());
                    mAdd.invoke(proxy, new Object[] { null, kombiPicLsnCls, lsn });
                    kombiPicLsnProxy = lsn;
                    kombiLsnRegistered = true;
                    Log.log("audiobap: DSIKombiPictureServerListener registered");
                }
            } catch (Throwable t) {
                Log.log("audiobap: addResponseListener err: " + t.getClass().getName());
            }
        }

        // 3. DSIProxyInterceptor on DSIKombiPictureServer
        if (!dsiInterceptorRegistered && kombiPicCls != null && dsiInterceptorCls != null) {
            try {
                Method mAddInt = Reflect.findPublicMethod(proxy.getClass(), "addServiceInterceptor",
                    new Class[] { Class.class, dsiInterceptorCls });
                if (mAddInt != null) {
                    Object inter = Reflect.newProxy(dsiInterceptorCls, new KombiPicInterceptorHandler());
                    mAddInt.invoke(proxy, new Object[] { kombiPicCls, inter });
                    dsiInterceptorProxy = inter;
                    dsiInterceptorRegistered = true;
                    Log.log("audiobap: DSIKombiPictureServer interceptor registered");
                }
            } catch (Throwable t) {
                Log.log("audiobap: addServiceInterceptor err: " + t.getClass().getName());
            }
        }
    }

    private static void unregisterDsiHooks() {
        Object proxy = dsiProxyObj;
        if (proxy == null) return;
        try {
            if (kombiLsnRegistered && kombiPicLsnCls != null && kombiPicLsnProxy != null) {
                Method mRem = Reflect.findPublicMethod(proxy.getClass(), "removeResponseListener",
                    new Class[] { Target.class, Class.class, DSIListener.class });
                if (mRem != null) {
                    mRem.invoke(proxy, new Object[] { null, kombiPicLsnCls, kombiPicLsnProxy });
                }
            }
        } catch (Throwable ig) {}
        kombiLsnRegistered = false;
        kombiPicLsnProxy = null;

        try {
            if (dsiInterceptorRegistered && kombiPicCls != null && dsiInterceptorCls != null && dsiInterceptorProxy != null) {
                Method mRemInt = Reflect.findPublicMethod(proxy.getClass(), "removeServiceInterceptor",
                    new Class[] { Class.class, dsiInterceptorCls });
                if (mRemInt != null) {
                    mRemInt.invoke(proxy, new Object[] { kombiPicCls, dsiInterceptorProxy });
                }
            }
        } catch (Throwable ig) {}
        dsiInterceptorRegistered = false;
        dsiInterceptorProxy = null;
    }

    private static final class KombiPicListenerHandler implements InvocationHandler {
        public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
            String name = method.getName();
            if (Reflect.isObjectMethod(name)) {
                return Reflect.handleObjectMethod(proxy, name, args, "vwcn.AudioBapBridge$KombiPicLsn");
            }
            if (!stopped && "indicationCoverArt".equals(name) && args != null && args.length >= 3) {
                try {
                    long id = (args[0] instanceof Number) ? ((Number) args[0]).longValue() : -1L;
                    int addr = (args[1] instanceof Number) ? ((Number) args[1]).intValue() : -1;
                    int src = (args[2] instanceof Number) ? ((Number) args[2]).intValue() : -1;
                    logObsIndication(id, addr, src);

                    // 强制模式且原厂 1174=false（原厂 CoverArt 未启动）时，异步触发 vwcn-svc 回推封面
                    if (coverForceMode && adapt1174State == ADAPT_FALSE && isCoverArtActiveNow()) {
                        dirtyCoverPush = true;
                        ServiceWorker.notifyNow();
                    }
                } catch (Throwable ig) {}
            }
            return Reflect.defaultReturn(method);
        }
    }

    private static void logObsIndication(long id, int addr, int src) {
        long now = MonoTick.nowMs();
        String sig = id + "|" + addr + "|" + src;
        if (obsIndLogCount < 20 || !sig.equals(lastObsIndSig) || (now - lastObsIndLogMs) >= OBS_LOG_THROTTLE_MS) {
            obsIndLogCount++;
            lastObsIndSig = sig;
            lastObsIndLogMs = now;
            Log.log("audiobap: obs indCover id=" + id + " addr=" + addr + " src=" + src
                + " cp=" + (isCarPlayAudioActive() ? 1 : 0) + " ch=" + activeCoverHandle);
        }
    }

    private static final class KombiPicInterceptorHandler implements InvocationHandler {
        public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
            String name = method.getName();
            if (Reflect.isObjectMethod(name)) {
                return Reflect.handleObjectMethod(proxy, name, args, "vwcn.AudioBapBridge$KombiPicInt");
            }
            if ("before".equals(name)) {
                if (stopped) return Boolean.TRUE;
                // 重入防护：放行我们自己在同一线程发出的 responseCoverArt 调用
                if (ownCoverCallThread == Thread.currentThread()) {
                    return Boolean.TRUE;
                }
                try {
                    if (args != null && args.length >= 4) {
                        String svcName = (args[0] instanceof String) ? (String) args[0] : null;
                        int methodIdx = (args[2] instanceof Number) ? ((Number) args[2]).intValue() : -1;
                        Object[] callArgs = (args[3] instanceof Object[]) ? (Object[]) args[3] : null;
                        handleInterceptorBefore(svcName, methodIdx, callArgs);
                    }
                } catch (Throwable ig) {}
                return Boolean.TRUE;
            }
            if ("after".equals(name)) {
                return null;
            }
            return Reflect.defaultReturn(method);
        }
    }

    private static void handleInterceptorBefore(String serviceName, int methodIndex, Object[] callArgs) {
        if (callArgs == null || callArgs.length < 5) return;
        String mName = resolveDsiMethodName(serviceName, methodIndex);
        if (!"responseCoverArt".equals(mName)) return;

        // Layer B 只读脱敏观测（严禁记录任何路径/URL 原文）
        long id = (callArgs[0] instanceof Number) ? ((Number) callArgs[0]).longValue() : -1L;
        int addr = (callArgs[1] instanceof Number) ? ((Number) callArgs[1]).intValue() : -1;
        int src = (callArgs[2] instanceof Number) ? ((Number) callArgs[2]).intValue() : -1;
        int type = (callArgs[3] instanceof Number) ? ((Number) callArgs[3]).intValue() : -1;
        Object rlObj = callArgs[4];
        String urlStr = (rlObj != null) ? readResourceLocatorUrl(rlObj) : "";
        boolean hasUrl = (urlStr.length() > 0);
        String ext = hasUrl ? extractExtOnly(urlStr) : "";
        logObsResponse(id, addr, src, type, hasUrl, ext);

        // Layer C: 仅在 CarPlay 有效封面在位时原地覆写原厂 NOPICTURE/DEFAULT 回复
        try {
            if (!isCoverArtActiveNow()) return;
            if (type != COVERARTTYPE_NOPICTURE && type != COVERARTTYPE_DEFAULT) return;

            String path;
            String curExt;
            int handle;
            synchronized (COVER_LOCK) {
                path = activeCoverPath;
                curExt = activeCoverExt;
                handle = activeCoverHandle;
            }
            if (path == null || handle < 1 || handle > 65534) return;
            Object newRl = createResourceLocator(path);
            if (newRl == null) return;

            int effSrc = getEffectiveCoverSrcType();
            callArgs[0] = new Long((long) handle);
            callArgs[1] = new Integer(ADDRESSTYPE_BAP);
            callArgs[2] = new Integer(effSrc);
            callArgs[3] = new Integer(COVERARTTYPE_NORMAL);
            callArgs[4] = newRl;
            coverArtPushed = true;

            coverOverrideLogCount++;
            if (coverOverrideLogCount <= 10 || (coverOverrideLogCount % 50) == 0) {
                Log.log("audiobap: coverart override oemType=" + type
                    + " -> h=" + handle + " src=" + effSrc + " ext=" + curExt);
            }
        } catch (Throwable t) {
            onCoverError("intercept", t);
        }
    }

    private static void logObsResponse(long id, int addr, int src, int type, boolean hasUrl, String ext) {
        long now = MonoTick.nowMs();
        String sig = id + "|" + addr + "|" + src + "|" + type + "|" + (hasUrl ? 1 : 0) + "|" + ext;
        if (obsRespLogCount < 20 || !sig.equals(lastObsRespSig) || (now - lastObsRespLogMs) >= OBS_LOG_THROTTLE_MS) {
            obsRespLogCount++;
            lastObsRespSig = sig;
            lastObsRespLogMs = now;
            Log.log("audiobap: obs respCover id=" + id + " addr=" + addr + " src=" + src
                + " type=" + type + " hasUrl=" + (hasUrl ? 1 : 0)
                + (ext.length() > 0 ? (" ext=" + ext) : ""));
        }
    }

    private static String resolveDsiMethodName(String serviceName, int methodIndex) {
        String[] testNames = testDsiMethodNames;
        if (testNames != null) {
            if (methodIndex >= 0 && methodIndex < testNames.length) {
                return testNames[methodIndex];
            }
            return null;
        }
        if (methodIndex < 0) return null;
        if (!dsiUtilsResolved) {
            try {
                Class uCls = Class.forName(CLS_DSI_UTILS);
                try { mUtilsGetTypeIdxStr = uCls.getMethod("getTypeIndex", new Class[] { String.class }); } catch (Throwable ig) {}
                try { mUtilsGetTypeIdxCls = uCls.getMethod("getTypeIndex", new Class[] { Class.class }); } catch (Throwable ig) {}
                try { mUtilsGetRtSvcMethodName = uCls.getMethod("getRuntimeServiceMethodName", new Class[] { Integer.TYPE, Integer.TYPE }); } catch (Throwable ig) {}
            } catch (Throwable ig) {}
            dsiUtilsResolved = true;
        }
        if (mUtilsGetRtSvcMethodName == null) return null;
        try {
            int typeIdx = Integer.MIN_VALUE;
            if (mUtilsGetTypeIdxStr != null && serviceName != null) {
                Object v = mUtilsGetTypeIdxStr.invoke(null, new Object[] { serviceName });
                if (v instanceof Number) typeIdx = ((Number) v).intValue();
            }
            if (typeIdx == Integer.MIN_VALUE && mUtilsGetTypeIdxCls != null && kombiPicCls != null) {
                if (cachedKombiPicTypeIdx == Integer.MIN_VALUE) {
                    Object v = mUtilsGetTypeIdxCls.invoke(null, new Object[] { kombiPicCls });
                    if (v instanceof Number) cachedKombiPicTypeIdx = ((Number) v).intValue();
                }
                typeIdx = cachedKombiPicTypeIdx;
            }
            if (typeIdx == Integer.MIN_VALUE) return null;
            Object res = mUtilsGetRtSvcMethodName.invoke(null, new Object[] {
                new Integer(typeIdx), new Integer(methodIndex)
            });
            return (res instanceof String) ? (String) res : null;
        } catch (Throwable ig) {
            return null;
        }
    }

    private static String readResourceLocatorUrl(Object rl) {
        if (rl == null) return "";
        Object u = Reflect.readMember(rl, "url");
        return (u instanceof String) ? (String) u : "";
    }

    // ==================== Layer C: 解耦专辑封面状态机与熔断器 ====================

    static boolean isCoverArtActiveNow() {
        if (stopped || coverTripped || !layerAEnabled) return false;
        if (coverArtMode == MODE_OFF) return false;
        if (adapt1174State == ADAPT_FALSE && !coverForceMode) return false;
        if (activeCoverPath == null || activeCoverHandle < 1) return false;
        return isCarPlayAudioActive();
    }

    static int getEffectiveCoverSrcType() {
        return (coverArtMode == MODE_C2) ? c2SrcType : SOURCETYPE_CARPLAY;
    }

    static boolean isCoverTripped() {
        return coverTripped;
    }

    private static void onCoverError(String where, Throwable t) {
        int cnt;
        boolean tripNow = false;
        synchronized (COVER_LOCK) {
            coverErrCount++;
            cnt = coverErrCount;
            if (cnt >= COVER_MAX_ERRORS && !coverTripped) {
                coverTripped = true;
                tripNow = true;
                activeCoverPath = null;
                activeCoverExt = "";
                activeCoverHandle = -1;
                pendingCoverTeardown = true;
            }
        }
        Throwable cause = t;
        if (cause instanceof java.lang.reflect.InvocationTargetException) {
            Throwable inner = ((java.lang.reflect.InvocationTargetException) cause).getTargetException();
            if (inner != null) cause = inner;
        }
        Log.log("audiobap: coverart err #" + cnt + " (" + where + "): "
            + (cause != null ? cause.getClass().getName() : "unknown"));
        if (tripNow) {
            Log.log("audiobap: coverart circuit breaker TRIPPED after " + cnt
                + " errors (Layer A text unaffected)");
            ServiceWorker.notifyNow();
        }
    }

    /** 仅在 ServiceWorker (vwcn-svc) 调用，包含文件校验、Stage 16/22 挂接/还原与封面推送/清除。 */
    private static void reconcileCoverArtSafe(long now, boolean cpAudioNow, boolean forceRePush) {
        try {
            if (pendingCoverTeardown) {
                pendingCoverTeardown = false;
                teardownCoverArtState("breaker");
                return;
            }
            if (coverTripped) return;

            if (!layerAEnabled) {
                teardownCoverArtState("audio-bap-off");
                return;
            }
            boolean adaptBlocked = (adapt1174State == ADAPT_FALSE && !coverForceMode);
            if (coverArtMode == MODE_OFF || adaptBlocked) {
                if (adaptBlocked && coverArtMode != MODE_OFF && !adaptSkipLogged) {
                    adaptSkipLogged = true;
                    Log.log("audiobap: coverart skipped (adapt 1174=false)");
                }
                teardownCoverArtState(adaptBlocked ? "adapt1174-false" : "mode-off");
                return;
            }

            // Layer C 处于 c1 或 c2 启用态：同步 Stage 22（以及仅 c2 时的 Stage 16）委托
            Object bapDp = fetchAudioSdDataPool();
            boolean restored16 = false;
            synchronized (HOOK_LOCK) {
                if (stopped) return;
                if (bapDp != null) {
                    hook22 = ensureStageHookedLocked(bapDp, FCT_CURRENT_STATION_HANDLE, hook22);
                    if (coverArtMode == MODE_C2) {
                        hook16 = ensureStageHookedLocked(bapDp, FCT_ACTIVE_SOURCE, hook16);
                    } else {
                        restored16 = restoreStageLocked(hook16);
                    }
                }
            }
            if (restored16) {
                refreshStage(FCT_ACTIVE_SOURCE);
            }

            // 非 CarPlay 音频焦点时立即清图并恢复原厂句柄/音源
            if (!cpAudioNow) {
                clearActiveCoverIfNeeded("source-exit");
                resetCoverTracking();
                return;
            }

            // 首次启动后若 1174 异步查询刚发出，短暂等待（<=2s）避免对 1174=false 实车误推首帧
            if (adaptQuerySent && adapt1174State == ADAPT_UNKNOWN && !coverForceMode
                && (now - adaptQuerySentAtMs) < ADAPT_WAIT_MS) {
                return;
            }

            // 读取当前 CarPlay 封面路径并在 vwcn-svc 上做磁盘合法性校验
            String rawPath;
            int cseq;
            synchronized (SNAP_LOCK) {
                boolean hasCp = MediaBridge.copyCarPlayState(SVC_SNAP_STR, SVC_SNAP_TIM);
                rawPath = hasCp ? SVC_SNAP_STR[3] : "";
                cseq = SVC_SNAP_TIM[4];
            }

            if (rawPath == null || rawPath.length() == 0) {
                clearActiveCoverIfNeeded("cover-empty");
                resetCoverTracking();
                return;
            }

            String ext = extractExtOnly(rawPath);
            if (rawPath.charAt(0) != '/' || !isSupportedCoverExt(ext)) {
                logCoverRejectedOnce(cseq);
                clearActiveCoverIfNeeded("bad-ext");
                return;
            }

            File f = new File(rawPath);
            if (!f.isFile()) {
                logCoverRejectedOnce(cseq);
                clearActiveCoverIfNeeded("missing-file");
                return;
            }
            long len = f.length();
            if (len < 1L || len > COVER_MAX_BYTES) {
                logCoverRejectedOnce(cseq);
                clearActiveCoverIfNeeded("bad-len");
                return;
            }
            long mtime = f.lastModified();

            boolean changed = forceRePush
                || activeCoverPath == null
                || cseq != lastCoverSeq
                || !rawPath.equals(lastCoverPath)
                || len != lastCoverLen
                || mtime != lastCoverMtime
                || coverArtMode != lastPushedCoverMode
                || c2SrcType != lastPushedC2Src;

            if (!changed) return;

            int handle;
            synchronized (COVER_LOCK) {
                int h = nextCoverHandle + 1;
                if (h < 1 || h > 65534) h = 1;
                nextCoverHandle = h;
                handle = h;
                activeCoverPath = rawPath;
                activeCoverExt = ext;
                activeCoverHandle = handle;
            }

            lastCoverSeq = cseq;
            lastCoverPath = rawPath;
            lastCoverLen = len;
            lastCoverMtime = mtime;
            lastPushedCoverMode = coverArtMode;
            lastPushedC2Src = c2SrcType;

            if (coverArtMode == MODE_C2) {
                refreshStage(FCT_ACTIVE_SOURCE);
            }
            refreshStage(FCT_CURRENT_STATION_HANDLE);

            int effSrc = getEffectiveCoverSrcType();
            pushCoverArtNormal(handle, effSrc, rawPath);
            Log.log("audiobap: coverart pushed h=" + handle + " src=" + effSrc
                + " ext=" + ext + " bytes=" + len + " cseq=" + cseq);
        } catch (Throwable t) {
            onCoverError("reconcile", t);
        }
    }

    private static void logCoverRejectedOnce(int cseq) {
        if (cseq != lastRejectedCoverSeq) {
            lastRejectedCoverSeq = cseq;
            Log.log("audiobap: coverart rejected (invalid file/ext) cseq=" + cseq);
        }
    }

    private static void resetCoverTracking() {
        lastCoverSeq = -1;
        lastCoverPath = "";
        lastCoverLen = -1L;
        lastCoverMtime = -1L;
    }

    private static void teardownCoverArtState(String reason) {
        boolean hadActive;
        synchronized (COVER_LOCK) {
            hadActive = (activeCoverPath != null || activeCoverHandle > 0 || coverArtPushed);
            activeCoverPath = null;
            activeCoverExt = "";
            activeCoverHandle = -1;
        }
        resetCoverTracking();

        boolean r16, r22;
        synchronized (HOOK_LOCK) {
            r16 = restoreStageLocked(hook16);
            r22 = restoreStageLocked(hook22);
        }
        if (hadActive) {
            try { sendCoverArtClearInternal(); } catch (Throwable ig) {}
            Log.log("audiobap: coverart cleared (" + reason + ")");
        }
        if (r16) refreshStage(FCT_ACTIVE_SOURCE);
        if (r22 || hadActive) refreshStage(FCT_CURRENT_STATION_HANDLE);
    }

    private static void clearActiveCoverIfNeeded(String reason) {
        boolean hadActive;
        synchronized (COVER_LOCK) {
            hadActive = (activeCoverPath != null || activeCoverHandle > 0 || coverArtPushed);
            activeCoverPath = null;
            activeCoverExt = "";
            activeCoverHandle = -1;
        }
        if (!hadActive) return;

        sendCoverArtClearInternal();
        if (coverArtMode == MODE_C2) {
            refreshStage(FCT_ACTIVE_SOURCE);
        }
        refreshStage(FCT_CURRENT_STATION_HANDLE);
        Log.log("audiobap: coverart cleared (" + reason + ")");
    }

    private static Object createResourceLocator(String path) throws Throwable {
        if (path == null || path.length() == 0) return null;
        Constructor c = ctorResourceLocatorStr;
        if (c == null && resourceLocatorCls != null) {
            c = resourceLocatorCls.getConstructor(new Class[] { String.class });
            ctorResourceLocatorStr = c;
        }
        if (c == null) return null;
        return c.newInstance(new Object[] { path });
    }

    private static void pushCoverArtNormal(int handle, int srcType, String path) throws Throwable {
        Object svc = kombiPicSvc;
        Method m = mRespCoverArt;
        if (svc == null || m == null) return;
        Object rl = createResourceLocator(path);
        if (rl == null) return;
        ownCoverCallThread = Thread.currentThread();
        try {
            m.invoke(svc, new Object[] {
                new Long((long) handle),
                new Integer(ADDRESSTYPE_BAP),
                new Integer(srcType),
                new Integer(COVERARTTYPE_NORMAL),
                rl
            });
            coverArtPushed = true;
        } finally {
            ownCoverCallThread = null;
        }
    }

    private static void sendCoverArtClearInternal() {
        Object svc = kombiPicSvc;
        Method m = mRespCoverArt;
        coverArtPushed = false;
        if (svc == null || m == null) return;
        ownCoverCallThread = Thread.currentThread();
        try {
            m.invoke(svc, new Object[] {
                new Long(-1L),
                new Integer(ADDRESSTYPE_BAP),
                new Integer(0),
                new Integer(COVERARTTYPE_NOPICTURE),
                null
            });
        } catch (Throwable t) {
            Log.log("audiobap: coverart clear err: " + t.getClass().getName());
        } finally {
            ownCoverCallThread = null;
        }
    }

    // ==================== 通用反射辅助 ====================

    private static Field findDeclaredField(Class cls, String name) {
        Class c = cls;
        while (c != null) {
            try {
                Field f = c.getDeclaredField(name);
                f.setAccessible(true);
                return f;
            } catch (NoSuchFieldException nsf) {
                c = c.getSuperclass();
            } catch (Throwable ig) {
                return null;
            }
        }
        return null;
    }

    private static Method findSingleArgInterfaceMethod(Class cls, String name) {
        if (cls == null) return null;
        Method[] ms = cls.getMethods();
        for (int i = 0; i < ms.length; i++) {
            if (name.equals(ms[i].getName())) {
                Class[] pt = ms[i].getParameterTypes();
                if (pt.length == 1 && pt[0].isInterface()) {
                    Method pub = Reflect.findPublicMethod(cls, name, pt);
                    return pub != null ? pub : ms[i];
                }
            }
        }
        return null;
    }

    private static Method findMethodByNameAndSigPrefix(Class cls, String name, Class firstArgType) {
        if (cls == null) return null;
        Method[] ms = cls.getMethods();
        for (int i = 0; i < ms.length; i++) {
            if (name.equals(ms[i].getName())) {
                Class[] pt = ms[i].getParameterTypes();
                if (pt.length == 2 && pt[0] == firstArgType) {
                    return ms[i];
                }
            }
        }
        return null;
    }

    // ==================== 仅限单元测试的包内注入接口 ====================

    static void resetForTest() {
        synchronized (LIFE_LOCK) {
            bundleContext = null;
            stopped = false;
            shutdownDone = false;
        }
        bypassBootGate = false;
        lastPeriodicMs = 0L;
        lastDiscoveryMs = 0L;
        dirtyTrack = false;
        dirtyPos = false;
        dirtyCover = false;
        dirtyCoverPush = false;
        dirtySource = false;
        pendingCoverTeardown = false;

        persistAudioBapOff = false;
        layerAEnabled = true;
        coverArtMode = MODE_C1;
        coverForceMode = false;
        c2SrcType = SOURCETYPE_PORTABLE_DEVICE;
        lastModeRaw = "";
        unknownModeLogged = false;

        aslDatapool = null;
        aslDpRef = null;
        aslDpRefCtx = null;
        mDpGetInt = null;
        mDpRegObs = null;
        mDpUnregObs = null;
        dpObserverProxy = null;
        dpObserverRegistered = false;
        lastCarPlayAudio = false;

        bapDispatcher = null;
        mGetLcu = null;
        mProcDpChange = null;
        hook16 = null;
        hook21 = null;
        hook22 = null;
        hook52 = null;

        cachedCsiCls = null;
        cachedBapStrCls = null;
        cachedPpCls = null;
        cachedCshCls = null;
        cachedAsCls = null;
        lastRewrittenTrackSeq = -1;
        s21RewriteLogCount = 0;
        lastPushedPosSec = -1;
        lastPushedDurSec = -1;
        layerAErrLogged = false;

        adapt1174State = ADAPT_UNKNOWN;
        adaptQuerySent = false;
        adaptQuerySentAtMs = 0L;
        adaptQueryAttempts = 0;
        adaptSkipLogged = false;

        dsiProxyObj = null;
        kombiPicCls = null;
        kombiPicLsnCls = null;
        dsiInterceptorCls = null;
        kombiPicSvc = null;
        mRespCoverArt = null;
        kombiPicLsnProxy = null;
        kombiLsnRegistered = false;
        dsiInterceptorProxy = null;
        dsiInterceptorRegistered = false;
        resourceLocatorCls = null;
        ctorResourceLocatorStr = null;
        dsiUtilsResolved = false;
        cachedKombiPicTypeIdx = Integer.MIN_VALUE;
        testDsiMethodNames = null;

        obsIndLogCount = 0;
        lastObsIndSig = "";
        lastObsIndLogMs = 0L;
        obsRespLogCount = 0;
        lastObsRespSig = "";
        lastObsRespLogMs = 0L;
        coverOverrideLogCount = 0;

        activeCoverPath = null;
        activeCoverExt = "";
        activeCoverHandle = -1;
        nextCoverHandle = 0;
        coverArtPushed = false;
        resetCoverTracking();
        lastPushedCoverMode = -1;
        lastPushedC2Src = -1;
        lastRejectedCoverSeq = -1;
        ownCoverCallThread = null;
        coverErrCount = 0;
        coverTripped = false;
    }

    static void setTestEnvironment(Object dp, Object disp, Object dsiProxy,
                                   Class kPicCls, Class kLsnCls, Class interCls, Class rlCls,
                                   String[] methodNames, boolean skipBootGate) {
        bypassBootGate = skipBootGate;
        aslDatapool = dp;
        if (dp != null) {
            mDpGetInt = Reflect.findPublicMethod(dp.getClass(), "getInteger",
                new Class[] { Integer.TYPE, Integer.TYPE });
        }
        bapDispatcher = disp;
        if (disp != null) {
            mGetLcu = Reflect.findPublicMethod(disp.getClass(), "getLogicalControlUnit",
                new Class[] { Integer.TYPE });
            mProcDpChange = Reflect.findPublicMethod(disp.getClass(), "processDatapoolChangeWithThreadChange",
                new Class[] { Integer.TYPE, Integer.TYPE, Integer.TYPE });
        }
        dsiProxyObj = dsiProxy;
        kombiPicCls = kPicCls;
        kombiPicLsnCls = kLsnCls;
        dsiInterceptorCls = interCls;
        resourceLocatorCls = rlCls;
        ctorResourceLocatorStr = null;
        testDsiMethodNames = methodNames;
        // 阻止测试环境尝试加载原厂 DiagnosisFactory
        adaptQueryAttempts = 6;
    }

    static void setTestAdapt1174(int state) {
        adapt1174State = state;
        adaptSkipLogged = false;
    }

    static int getActiveCoverHandleForTest() {
        return activeCoverHandle;
    }

    static String getActiveCoverPathForTest() {
        return activeCoverPath;
    }

    static void forcePollPeriodicForTest() {
        lastPeriodicMs = 0L;
        lastDiscoveryMs = 0L;
        poll();
    }
}
