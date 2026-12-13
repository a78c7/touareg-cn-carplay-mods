/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import de.vw.mib.asl.framework.api.dsiproxy.DSIProxy;
import de.vw.mib.asl.framework.api.dsiproxy.DSIProxyFactory;
import java.io.File;
import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import org.dsi.ifc.base.DSIListener;

/**
 * 新能力 3：原厂 360 联动引擎（默认全关闭，实车 Dump5_lsd.jxe 字节码与实车验证主通道）。
 *
 * 包含两项共享同一状态机的低速盲区联动（均在 safe_mode 下强制停用）：
 *   A. 低速转向联动（/mnt/app/eso/bin/apps/cluster/turn_360_on）：低速前进挡打转向灯自动拉起 360；
 *   B. 雷达近距红区联动（/mnt/app/eso/bin/apps/cluster/radar_360_on）：前进挡低速行进中（0.5..12 km/h）
 *      遇前/前侧 8 探头进入极近红区（PDCStatusLevel == 3 HARD 持续 >= 400ms）且蜂鸣器发声
 *      （DSIGeneralVehicleStates.AcousticParkingSystem == true）时自动拉起/升级原厂 360。
 *   C. 只读诊断探针（/tmp/radar360_probe）：即使 radar_360_on 关闭，也可临时开启全量雷达信号日志抓包。
 *
 * 安全设计要点：
 * 1. 基础订阅 DSICarParkingSystem（ATTR_PARKINGSYSTEMVIEWOPTIONS / ATTR_PARKINGPOPUPCONTENT /
 *    ATTR_VPSSYSTEMSTATE / ATTR_VPSVIDEOINFO / ATTR_PDCPLASYSTEMSTATE），仅当 vpsSystemState.state >= 1
 *    且支持 birdview 时上报 p360ok=1；雷达 16 探头属性与 DSIGeneralVehicleStates 仅在开启
 *    radar_360_on 或 /tmp/radar360_probe 时按需订阅，未开启时零额外总线回调开销；
 * 2. 转向灯 1.2s 去抖保持窗（全部基于 MonoTick）：跨越 400ms 灭灯间隔；需连续 >= 2 脉冲或持续 >= 600ms
 *    防轻触；忽略 highwayBlinkingState == true；双闪（blink >= 3 或 1s 内左右交替）锁定禁止 2s；
 * 3. 雷达近距红区 7 道防误触铁律：
 *    - 默认关闭，无 360 或无 PDC 车型自动跳过；
 *    - 必须在动才弹：仅前进挡（lever 4..13）且 0.5 <= speed <= 12 km/h（静止等红灯绝不弹，防电瓶车钻缝）；
 *    - 仅前 4 扇区 + 左右前侧 4 扇区共 8 探头精确匹配 level == 3 (HARD) 持续 >= 400ms（严格排除 11..15 故障/越界码）
 *      且 AcousticParkingSystem == true；
 *    - 拆分「影像已开」与「仅原厂 OPS 雷达条（popup 1/4/7）」：若原厂已弹 OPS 小条，调用原厂
 *      showParkingPopup(DisplayContent) 原地升级 360（800ms 内摄像头未亮自动补发 setPDCPLASystemState 兜底）；
 *    - 与转向 360 共享所有权（OWNER_TURN / OWNER_RADAR），R 挡或 PLA 自动泊车最高优先级立即放手绝不关闭；
 *    - 手关行程锁：用户手关雷达弹出的 360 后锁死，直到车速 >= 20 km/h 或满 60s 且红区脱离后才解锁；
 *    - 优雅退场：红区全消 >= 3s、车速 >= 15 km/h、静止 > 15s 或挂 P/N 挡退出；若原厂已自退则零写入，
 *      若从 OPS 小条升级且障碍仍在黄/橙区则退回 OPS 小条，绝不暴力掐死原厂雷达；
 * 4. 拉起与退出主通道（与实车 Dump5_lsd.jxe ASLPLATarget.activatePDC / StatePopupOnOps.activateVPS 一致，
 *    在 vwcn-svc 工作线程异步执行，绝不阻塞回调与 vwcn-io）：
 *    - 常规拉起：有 PDC+VPS 走 setPDCPLASystemState(new PDCPLASystemState(on, false, 0))，纯 VPS 走 setVPSSystemState(on)；
 *    - OPS 雷达条原地升级：showParkingPopup(new DisplayContent(opsPopup, 2 [SPLIT], 2 [FRONT], 15 [LASTMODE], 0))；
 *    - 退出关闭后 3s 卡死兜底（triggerParking(false) / ScreenAreaParkingContentManager.hide()），兜底仍卡死则本趟熔断。
 */
final class TurnAssist360 implements InvocationHandler {
    private static final String FLAG_APP = "/mnt/app/eso/bin/apps/cluster/turn_360_on";
    private static final String RADAR_FLAG_APP = "/mnt/app/eso/bin/apps/cluster/radar_360_on";
    private static final String RADAR_PROBE_TMP = "/tmp/radar360_probe";
    private static final String SAFE_APP = "/mnt/app/eso/bin/apps/cluster/safe_mode";
    private static final String SAFE_TMP = "/tmp/vw_hmi_safe_mode";

    static final long HOLD_MS = 1200L;
    static final long MIN_SUSTAIN_MS = 600L;
    static final long HAZARD_LOCK_MS = 2000L;
    static final long ALT_DIR_WINDOW_MS = 1000L;
    static final float TRIGGER_MAX_SPEED = 15.0f;
    static final float EXIT_HIGH_SPEED = 20.0f;
    static final float STILL_SPEED = 1.0f;
    static final long STILL_EXIT_MS = 15000L;
    static final long OPEN_GRACE_MS = 1500L;
    static final long NORMAL_COOL_MS = 2500L;
    static final long MANUAL_DISMISS_COOL_MS = 15000L;
    static final long CLOSE_GUARD_MS = 3000L;

    // 雷达近距红区/近距橙区 360 阈值常量（2026-12-13 途锐 CR7 实车毫秒级日志标定：
    // 原厂 50cm 响起 ac=1(level=2)、29cm 才进 level=3(HARD)；旧版等 level=3+400ms 比心理预期慢 ~0.8s）
    static final float RADAR_MIN_SPEED = 0.5f;
    static final float RADAR_MAX_SPEED = 12.0f;
    static final float RADAR_EXIT_SPEED = 15.0f;
    static final float RADAR_DISMISS_UNLOCK_SPEED = 20.0f;
    static final long RADAR_DISMISS_UNLOCK_MS = 60000L;
    static final int RADAR_CLOSE_DIST_CM = 45;
    static final long RADAR_HARD_SUSTAIN_MS = 100L;
    static final long RADAR_CLOSE_SUSTAIN_MS = 250L;
    static final long RADAR_CLEAR_EXIT_MS = 3000L;
    static final long RADAR_UPGRADE_VERIFY_MS = 800L;
    static final long RADAR_DIAG_THROTTLE_MS = 150L;

    // 原厂 DSICarParkingSystem DisplayContent 枚举（Dump5_lsd.jxe 实锤）
    private static final int POPUP_NONE = 0;
    private static final int POPUP_OPS = 1;
    private static final int POPUP_VPS = 2;
    private static final int POPUP_VPSOPS = 3;
    private static final int POPUP_OPSAUTOACTIVATION = 4;
    private static final int POPUP_OPSFLANKGUARD = 7;
    private static final int POPUP_VPSOPSFLANKGUARD = 8;
    private static final int VPSSCREEN_SPLITSCREEN = 2;
    private static final int VPSCURRENTVIEW_FRONTVIEW = 2;
    private static final int VPSMODE_LASTMODE = 15;
    private static final int PDCSTATUSLEVEL_MEDIUM = 2;
    private static final int PDCSTATUSLEVEL_HARD = 3;

    private static final int OWNER_NONE = 0;
    private static final int OWNER_TURN = 1;
    private static final int OWNER_RADAR = 2;

    private static final int REQ_NONE = 0;
    private static final int REQ_OPEN = 1;
    private static final int REQ_CLOSE = 2;
    private static final int REQ_HIDE_FALLBACK = 3;
    private static final int REQ_RADAR_UPGRADE = 4;
    private static final int REQ_RADAR_FALLBACK_OPEN = 5;
    private static final int REQ_RADAR_DOWNGRADE_OPS = 6;

    // 导出给 Dash：-1=未知, 0=不支持 360 birdview, 1=支持
    static volatile int p360Ok = -1;

    private static final TurnAssist360 INSTANCE = new TurnAssist360();
    private static final Object LOCK = new Object();

    private static volatile boolean cfgEnabled;
    private static volatile boolean radarEnabled;
    private static volatile boolean probeEnabled;
    private static volatile boolean trippedThisBoot;
    private static volatile boolean ownedByUs;
    private static int ownerSource = OWNER_NONE;
    private static volatile boolean vpsActive;
    private static volatile boolean pdcActive;
    private static volatile boolean plaActive;
    private static volatile boolean pdcAvailable;
    private static volatile boolean pdcHasSideSectors;
    private static volatile boolean popupActive;
    private static volatile boolean popupVideoActive;
    private static volatile boolean popupOpsOnlyActive;
    private static volatile int lastPopupCode = POPUP_NONE;
    private static volatile int lastPopupScreen;
    private static volatile int lastPopupView;
    private static volatile int lastPopupMode;
    private static volatile int lastPopupBowl;
    private static volatile boolean apiParkingActive;
    private static volatile boolean speedToHigh;
    private static volatile boolean extMirrorFolded;
    private static volatile boolean trunkOpen;
    private static volatile boolean acousticParkingActive;
    private static volatile boolean srFront, srRear, srLeft, srRight;

    // Display 0 实时状态（由 Rebind 共享的 DSIDisplayManagementListener 推送）
    private static volatile boolean disp0Has17;
    private static volatile boolean disp0Has59;
    private static boolean closeGuardActive;
    private static boolean closeFallbackTried;
    private static long closedAtMs;
    private static long lastBlockLogMs;
    private static long lastRadarBlockLogMs;
    private static long lastRadarDiagLogMs;
    private static int stateChangeLogCnt;

    // 车辆与转向灯状态（受 LOCK 保护）
    private static float curSpeed = Float.NaN;
    private static int curLever = Integer.MIN_VALUE;
    private static boolean curHwyBlink;
    private static int curBlinkVal;
    private static int activeDir;        // 0=无, 1=左, 2=右
    private static int pulseCount;
    private static long pulseOnSinceMs;
    private static long lastPulseAtMs;
    private static boolean sustainReached;
    private static int lastDirSeen;
    private static long lastDirSeenAtMs;
    private static long hazardLockUntilMs;

    // 雷达 16 探头分级与距离缓存（受 LOCK 保护）
    // front/rear: [0]=left, [1]=leftMiddle, [2]=rightMiddle, [3]=right
    // left/right: [0]=front, [1]=frontMiddle, [2]=rearMiddle, [3]=rear
    private static final int[] frontLvl = new int[4];
    private static final int[] rearLvl = new int[4];
    private static final int[] leftLvl = new int[4];
    private static final int[] rightLvl = new int[4];
    private static final int[] frontDist = new int[4];
    private static final int[] rearDist = new int[4];
    private static final int[] leftDist = new int[4];
    private static final int[] rightDist = new int[4];
    private static long radarHardSinceMs;
    private static long radarCloseSinceMs;
    private static long radarClearSinceMs;
    private static boolean radarUpgradedFromOps;
    private static boolean radarUpgradeFallbackSent;
    private static boolean radarManualDismissLock;
    private static long radarDismissLockAtMs;
    private static boolean radarDismissSawClear;
    private static boolean radarStillDismissLock;
    private static int cachedOpsConfig = -1; // -1=未知, 0=标准OPS, 1=FlankGuard

    private static long openedAtMs;
    private static long stillSinceMs;
    private static boolean seenParkingActiveAfterOpen;
    private static boolean manualDismissLock;
    private static boolean stillDismissLock;
    private static long cooldownUntilMs;
    private static int pendingReq = REQ_NONE;
    private static String pendingReason = "";

    // DSI 订阅与泊车激活反射缓存
    private static boolean subscribed;
    private static boolean radarSubActive;
    private static boolean unavailable;
    private static Class dsiSvcCls;
    private static Object dsiSvc;
    private static Method mDsiSetNotif;
    private static Method mDsiClear;
    private static Method mSetPdcPla;
    private static Constructor ctorPdcPla;
    private static Method mSetVpsState;
    private static Method mShowParkingPopup;
    private static Class clsDisplayContent;
    private static Constructor ctorDisplayContent5;
    private static Constructor ctorDisplayContent0;
    private static DSIListener dsiListener;
    private static int[] dsiAttrs;
    private static int[] dsiRadarAttrs;
    private static long lastSubTryMs;

    // DSIGeneralVehicleStates（仅 radarEnabled || probeEnabled 时按需订阅）
    private static boolean gvsSubActive;
    private static boolean gvsUnavailable;
    private static Object gvsSvc;
    private static Method mGvsClear;
    private static DSIListener gvsListener;
    private static int[] gvsAttrs;
    private static long lastGvsSubTryMs;

    private static boolean voLogged;
    private static boolean videoInfoLogged;
    private static boolean vpsStateLogged;
    private static boolean pdcStateLogged;
    private static boolean popupContentLogged;
    private static boolean opsConfigLogged;

    private static boolean videoFieldsBound;
    private static Field fViSpeedHigh, fViMirrorFolded, fViTrunkOpen;
    private static boolean dcFieldsBound;
    private static Field fDcPopup, fDcScreen, fDcView, fDcMode, fDcBowl;

    private static Object parkingActSvc;
    private static Method mTriggerParking;
    private static Object parkingServices;
    private static Method mIsParkingActivated;
    private static long lastApiPollMs;
    private static long lastApiResolveFailMs;
    private static boolean apiResolveFailLogged;

    private TurnAssist360() {}

    static boolean isEnabled() {
        return (cfgEnabled || radarEnabled || probeEnabled) && !trippedThisBoot;
    }

    /** 供 Rebind 判断是否应保护 Display 4 不强抢覆盖泊车界面（仅依据已实锤可靠信号，防未知 DTO 毒化）。 */
    static boolean isParkingActive() {
        return ownedByUs || vpsActive || pdcActive || plaActive || apiParkingActive || disp0Has17;
    }

    static boolean isForwardGear(int lever) {
        // 1=P, 2=R, 3=N; 4/13=D, 5/11=S, 6/7/10/12=M, 8=E, 9=B
        return lever >= 4 && lever <= 13;
    }

    private static boolean isPopupVideoCode(int popup) {
        return popup == POPUP_VPS || popup == POPUP_VPSOPS || popup == POPUP_VPSOPSFLANKGUARD
            || popup == 12 || popup == 13 || popup == 14 || popup == 16 || popup == 18;
    }

    private static boolean isPopupOpsOnlyCode(int popup) {
        return popup == POPUP_OPS || popup == POPUP_OPSAUTOACTIVATION || popup == POPUP_OPSFLANKGUARD;
    }

    static void refreshConfig() {
        boolean safe = new File(SAFE_APP).exists() || new File(SAFE_TMP).exists();
        cfgEnabled = !safe && new File(FLAG_APP).exists();
        radarEnabled = !safe && new File(RADAR_FLAG_APP).exists();
        probeEnabled = !safe && new File(RADAR_PROBE_TMP).exists();
    }

    /** 由 Dash 高频回调喂入实时车速（km/h）。 */
    static void onSpeed(float speedKmh) {
        synchronized (LOCK) {
            curSpeed = speedKmh;
        }
    }

    /** 由 Dash 中频回调喂入转向灯脉冲（1=左, 2=右, >=3=双闪）、轻拨变道标志与换挡杆位置。 */
    static void onMidFrequent(int blink, boolean hwyBlink, int lever) {
        long now = MonoTick.nowMs();
        synchronized (LOCK) {
            if (lever != Integer.MIN_VALUE) {
                curLever = lever;
                // 切入 R 挡：立即释放所有权且绝不调用关闭，完全保护原厂倒车影像
                if (lever == 2) {
                    closeGuardActive = false;
                    closeFallbackTried = false;
                    if (pendingReq != REQ_NONE) {
                        pendingReq = REQ_NONE;
                    }
                    if (ownedByUs) {
                        ownedByUs = false;
                        ownerSource = OWNER_NONE;
                        radarUpgradedFromOps = false;
                        radarUpgradeFallbackSent = false;
                        stillSinceMs = 0L;
                        radarClearSinceMs = 0L;
                        Log.log("turn360: shifted to R -> released ownership (no close)");
                    }
                }
            }
            curHwyBlink = hwyBlink;
            if (hwyBlink) {
                // 高速轻拨变道三闪：清空未确认脉冲，绝不误拉起
                if (!ownedByUs) {
                    resetTurnLocked();
                }
            } else if (blink >= 3) {
                // 双闪报警灯：锁定禁止 2s
                hazardLockUntilMs = now + HAZARD_LOCK_MS;
                resetTurnLocked();
            } else if (blink == 1 || blink == 2) {
                // 1s 内左右交替同样视为双闪/异常闪烁
                if (lastDirSeen != 0 && lastDirSeen != blink && (now - lastDirSeenAtMs) <= ALT_DIR_WINDOW_MS) {
                    hazardLockUntilMs = now + HAZARD_LOCK_MS;
                    resetTurnLocked();
                } else {
                    if (curBlinkVal != blink) {
                        // 亮灯上升沿
                        if (activeDir == blink && (now - lastPulseAtMs) <= HOLD_MS) {
                            pulseCount++;
                        } else {
                            activeDir = blink;
                            pulseCount = 1;
                            sustainReached = false;
                        }
                        pulseOnSinceMs = now;
                    }
                    lastPulseAtMs = now;
                    lastDirSeen = blink;
                    lastDirSeenAtMs = now;
                }
            } else if (blink == 0) {
                if (curBlinkVal == activeDir && activeDir != 0) {
                    // 灭灯下降沿刷新去抖锚点，确保 HOLD_MS=1200ms 是真正的灭灯后保持窗（而非被 400ms 亮灯期吃掉）
                    lastPulseAtMs = now;
                    if (pulseOnSinceMs > 0L && (now - pulseOnSinceMs) >= MIN_SUSTAIN_MS) {
                        sustainReached = true;
                    }
                }
            }
            if (blink >= 0) {
                curBlinkVal = blink;
            }
        }
    }

    /** 由 Rebind 共享的 DSIDisplayManagementListener 推送 Display 0 实时可见窗口列表。 */
    static void onDisplay0Changed(int[] ids) {
        boolean has17 = false;
        boolean has59 = false;
        if (ids != null) {
            for (int i = 0; i < ids.length; i++) {
                if (ids[i] == 17) has17 = true;
                else if (ids[i] == 59) has59 = true;
            }
        }
        disp0Has17 = has17;
        disp0Has59 = has59;
    }

    private static void resetTurnLocked() {
        activeDir = 0;
        pulseCount = 0;
        pulseOnSinceMs = 0L;
        lastPulseAtMs = 0L;
        sustainReached = false;
    }

    private static boolean isNativeParkingActiveLocked() {
        return vpsActive || pdcActive || plaActive || popupActive || apiParkingActive || disp0Has17;
    }

    /** 原厂是否已打开 360/倒车摄像头影像（排除仅显示左侧 OPS 雷达条的状态）。 */
    private static boolean isNativeVideoActiveLocked() {
        return vpsActive || popupVideoActive;
    }

    /** 原厂是否仅弹出 OPS 小雷达条、尚未点亮 360 影像。 */
    private static boolean isNativeOpsOnlyLocked() {
        return !vpsActive && !popupVideoActive && popupOpsOnlyActive;
    }

    /** 前 4 扇区 + 左右前侧 4 扇区共 8 探头是否存在精确 HARD(3) 极近红区告警（严格排除 11..15 故障/越界码）。 */
    private static boolean isFrontOrFrontSideHardLocked() {
        for (int i = 0; i < 4; i++) {
            if (frontLvl[i] == PDCSTATUSLEVEL_HARD) return true;
        }
        return leftLvl[0] == PDCSTATUSLEVEL_HARD || leftLvl[1] == PDCSTATUSLEVEL_HARD
            || rightLvl[0] == PDCSTATUSLEVEL_HARD || rightLvl[1] == PDCSTATUSLEVEL_HARD;
    }

    /** 前/前侧 8 探头是否进入橙区近距（level==2 且精确距离 1..45cm），用于蜂鸣已响时提前 ~0.8s 丝滑拉起 360。 */
    private static boolean isFrontOrFrontSideCloseDistLocked() {
        for (int i = 0; i < 4; i++) {
            if (frontLvl[i] == PDCSTATUSLEVEL_MEDIUM && frontDist[i] >= 1 && frontDist[i] <= RADAR_CLOSE_DIST_CM) {
                return true;
            }
        }
        for (int i = 0; i < 2; i++) {
            if (leftLvl[i] == PDCSTATUSLEVEL_MEDIUM && leftDist[i] >= 1 && leftDist[i] <= RADAR_CLOSE_DIST_CM) {
                return true;
            }
            if (rightLvl[i] == PDCSTATUSLEVEL_MEDIUM && rightDist[i] >= 1 && rightDist[i] <= RADAR_CLOSE_DIST_CM) {
                return true;
            }
        }
        return false;
    }

    /** 前/前侧 8 探头是否仍存在任一有效预警（LOW=1 / MEDIUM=2 / HARD=3），供退场决定降回 OPS 条或全关。 */
    private static boolean isFrontOrFrontSideAnyWarnLocked() {
        for (int i = 0; i < 4; i++) {
            if (frontLvl[i] >= 1 && frontLvl[i] <= PDCSTATUSLEVEL_HARD) return true;
        }
        return (leftLvl[0] >= 1 && leftLvl[0] <= PDCSTATUSLEVEL_HARD)
            || (leftLvl[1] >= 1 && leftLvl[1] <= PDCSTATUSLEVEL_HARD)
            || (rightLvl[0] >= 1 && rightLvl[0] <= PDCSTATUSLEVEL_HARD)
            || (rightLvl[1] >= 1 && rightLvl[1] <= PDCSTATUSLEVEL_HARD);
    }

    /** 由 vwcn-io 每 100ms 评估一次纯内存状态机，有动作则投递给 vwcn-svc 异步执行。 */
    static void tick100ms(long now) {
        boolean notifySvc = false;
        synchronized (LOCK) {
            // 1. 维护 1.2s 去抖保持窗与单次亮灯 >= 600ms 判定
            if (activeDir != 0) {
                if (curBlinkVal == activeDir && pulseOnSinceMs > 0L && (now - pulseOnSinceMs) >= MIN_SUSTAIN_MS) {
                    sustainReached = true;
                }
                if ((now - lastPulseAtMs) > HOLD_MS) {
                    resetTurnLocked();
                }
            }

            // 1b. 维护雷达前/前侧 8 探头近距持续计时（均要求蜂鸣器已发声 acousticParkingActive）：
            //     - HARD(3, <=29cm) 持续 100ms 瞬弹；
            //     - MEDIUM(2) 且精确距离 <=45cm 持续 250ms 提前弹（比死等红区+400ms 提前 ~0.8s）
            boolean frontHardOnly = isFrontOrFrontSideHardLocked();
            boolean frontClose = isFrontOrFrontSideCloseDistLocked();
            boolean frontHard = frontHardOnly || frontClose;
            if (frontHardOnly && acousticParkingActive) {
                if (radarHardSinceMs == 0L) radarHardSinceMs = now;
            } else {
                radarHardSinceMs = 0L;
            }
            if (frontHard && acousticParkingActive) {
                if (radarCloseSinceMs == 0L) radarCloseSinceMs = now;
            } else {
                radarCloseSinceMs = 0L;
            }
            boolean radarHardConfirmed = (radarHardSinceMs > 0L && (now - radarHardSinceMs) >= RADAR_HARD_SUSTAIN_MS)
                || (radarCloseSinceMs > 0L && (now - radarCloseSinceMs) >= RADAR_CLOSE_SUSTAIN_MS);

            // 2. 解除转向/雷达的防抖与手关锁
            if (manualDismissLock && activeDir == 0) {
                manualDismissLock = false;
                cooldownUntilMs = now + MANUAL_DISMISS_COOL_MS;
                Log.log("turn360: turn signal off -> manualDismissLock cleared, 15s cooldown");
            }
            if (stillDismissLock && (activeDir == 0 || (!Float.isNaN(curSpeed) && curSpeed >= STILL_SPEED))) {
                stillDismissLock = false;
            }
            if (radarManualDismissLock) {
                if (!frontHard) radarDismissSawClear = true;
                boolean speedCleared = !Float.isNaN(curSpeed) && curSpeed >= RADAR_DISMISS_UNLOCK_SPEED;
                boolean timeCleared = radarDismissSawClear && (now - radarDismissLockAtMs) >= RADAR_DISMISS_UNLOCK_MS;
                if (speedCleared || timeCleared) {
                    radarManualDismissLock = false;
                    radarDismissSawClear = false;
                    Log.log("radar360: manualDismissLock cleared (" + (speedCleared ? "speed>=20" : "60s+clear") + ")");
                }
            }
            if (radarStillDismissLock && (!frontHard || (!Float.isNaN(curSpeed) && curSpeed >= RADAR_MIN_SPEED))) {
                radarStillDismissLock = false;
            }

            // 3. 关闭兜底守卫：仅依据原厂泊车真实硬状态（pdc/vps/d17）判定是否卡死，
            //    实车确认 MH2p 正常退出后 Display 0 常驻 [16]，绝不误判黑屏熔断
            if (closeGuardActive) {
                if (curLever == 2 || plaActive) {
                    closeGuardActive = false;
                    closeFallbackTried = false;
                } else if (!pdcActive && !vpsActive && !disp0Has17) {
                    closeGuardActive = false;
                    closeFallbackTried = false;
                } else if ((now - closedAtMs) >= CLOSE_GUARD_MS) {
                    if (!closeFallbackTried) {
                        closeFallbackTried = true;
                        closedAtMs = now;
                        pendingReq = REQ_HIDE_FALLBACK;
                        pendingReason = "close-stuck";
                        notifySvc = true;
                        Log.log("turn360: parking still active >" + CLOSE_GUARD_MS
                            + "ms after close (pdc=" + (pdcActive ? 1 : 0)
                            + ",vps=" + (vpsActive ? 1 : 0) + ",d17=" + (disp0Has17 ? 1 : 0)
                            + ") -> invoking hide fallback");
                    } else {
                        closeGuardActive = false;
                        closeFallbackTried = false;
                        trippedThisBoot = true;
                        Log.log("turn360: parking remained stuck after fallback -> tripping circuit breaker for this boot");
                    }
                }
            }

            boolean nativeOn = isNativeParkingActiveLocked();
            boolean nativeVideoOn = isNativeVideoActiveLocked();
            boolean nativeOpsOnly = isNativeOpsOnlyLocked();

            // 4. 若当前由本模块持有 360：跟踪手动关闭、OPS 升级兜底与自动退出条件
            if (ownedByUs) {
                if (ownerSource == OWNER_RADAR) {
                    if (nativeVideoOn) {
                        seenParkingActiveAfterOpen = true;
                    }
                } else if (nativeOn) {
                    seenParkingActiveAfterOpen = true;
                }

                // R 挡或原厂自动泊车(PLA)最高优先级保护：立即放手绝不关闭
                if (curLever == 2 || plaActive) {
                    ownedByUs = false;
                    ownerSource = OWNER_NONE;
                    radarUpgradedFromOps = false;
                    radarUpgradeFallbackSent = false;
                    stillSinceMs = 0L;
                    radarClearSinceMs = 0L;
                    Log.log("turn360: " + (curLever == 2 ? "R gear" : "PLA") + " active -> releasing ownership without close");
                } else if (ownerSource == OWNER_RADAR && radarUpgradedFromOps && !radarUpgradeFallbackSent
                    && !nativeVideoOn && pendingReq == REQ_NONE
                    && (now - openedAtMs) >= RADAR_UPGRADE_VERIFY_MS) {
                    // 从 OPS 雷达条发 showParkingPopup 800ms 后摄像头未亮，补发一次 setPDCPLASystemState 兜底唤醒四路摄像头
                    radarUpgradeFallbackSent = true;
                    radarUpgradedFromOps = false;
                    pendingReq = REQ_RADAR_FALLBACK_OPEN;
                    pendingReason = "upgrade-no-vps-800ms";
                    notifySvc = true;
                } else if (ownerSource == OWNER_TURN && seenParkingActiveAfterOpen && !nativeOn
                    && (now - openedAtMs) >= OPEN_GRACE_MS) {
                    // 转向拉起的 360 已被用户手动关闭（按 [X] 或实体 [P]）
                    ownedByUs = false;
                    ownerSource = OWNER_NONE;
                    stillSinceMs = 0L;
                    manualDismissLock = true;
                    Log.log("turn360: user manually dismissed 360 -> manualDismissLock engaged");
                } else if (ownerSource == OWNER_RADAR && seenParkingActiveAfterOpen && !nativeVideoOn
                    && (now - openedAtMs) >= OPEN_GRACE_MS) {
                    // 雷达拉起的 360 影像消失：若仍在红区或未满正常退出条件，视为用户手关并锁定行程锁
                    ownedByUs = false;
                    ownerSource = OWNER_NONE;
                    radarUpgradedFromOps = false;
                    radarUpgradeFallbackSent = false;
                    stillSinceMs = 0L;
                    radarClearSinceMs = 0L;
                    boolean likelyAutoExit = !frontHard && (!Float.isNaN(curSpeed) && curSpeed >= RADAR_EXIT_SPEED);
                    if (!likelyAutoExit) {
                        radarManualDismissLock = true;
                        radarDismissLockAtMs = now;
                        radarDismissSawClear = !frontHard;
                        Log.log("radar360: user dismissed 360 -> radarManualDismissLock engaged (unlock >=20km/h or 60s+clear)");
                    } else {
                        Log.log("radar360: native 360 exited cleanly at speed=" + ((int) curSpeed));
                    }
                } else if (ownerSource == OWNER_TURN) {
                    // 转向 360 静止 < 1 km/h 堵车防常亮计时
                    if (!Float.isNaN(curSpeed) && curSpeed < STILL_SPEED) {
                        if (stillSinceMs == 0L) stillSinceMs = now;
                    } else {
                        stillSinceMs = 0L;
                    }

                    String exitReason = null;
                    if (!cfgEnabled || trippedThisBoot) {
                        exitReason = "disabled";
                    } else if (activeDir == 0) {
                        // 转向灯灭但若此时前雷达正处于红区报警且开启了 radar_360_on，无缝交棒给雷达持有不闪退
                        if (radarEnabled && radarHardConfirmed && !radarManualDismissLock
                            && !Float.isNaN(curSpeed) && curSpeed < RADAR_EXIT_SPEED && isForwardGear(curLever)) {
                            ownerSource = OWNER_RADAR;
                            radarClearSinceMs = 0L;
                            radarUpgradedFromOps = false;
                            radarUpgradeFallbackSent = true;
                            stillSinceMs = 0L;
                            Log.log("radar360: handoff from turn360 (hard front obstacle active)");
                        } else {
                            exitReason = "turn-off-1.2s";
                        }
                    } else if (!Float.isNaN(curSpeed) && curSpeed >= EXIT_HIGH_SPEED) {
                        exitReason = "speed>=20";
                    } else if (speedToHigh) {
                        exitReason = "speedToHigh";
                    } else if (stillSinceMs > 0L && (now - stillSinceMs) >= STILL_EXIT_MS) {
                        exitReason = "still>15s";
                    }

                    if (exitReason != null) {
                        ownedByUs = false;
                        ownerSource = OWNER_NONE;
                        stillSinceMs = 0L;
                        if ("still>15s".equals(exitReason)) {
                            stillDismissLock = true;
                        }
                        cooldownUntilMs = now + NORMAL_COOL_MS;
                        closedAtMs = now;
                        closeGuardActive = true;
                        closeFallbackTried = false;
                        pendingReq = REQ_CLOSE;
                        pendingReason = exitReason;
                        notifySvc = true;
                    }
                } else if (ownerSource == OWNER_RADAR) {
                    // 雷达 360 退场条件评估
                    if (!frontHard) {
                        if (radarClearSinceMs == 0L) radarClearSinceMs = now;
                    } else {
                        radarClearSinceMs = 0L;
                    }
                    if (!Float.isNaN(curSpeed) && curSpeed < RADAR_MIN_SPEED) {
                        if (stillSinceMs == 0L) stillSinceMs = now;
                    } else {
                        stillSinceMs = 0L;
                    }

                    String exitReason = null;
                    if (!radarEnabled || trippedThisBoot) {
                        exitReason = "radar-disabled";
                    } else if (!isForwardGear(curLever)) {
                        exitReason = "gear=" + curLever;
                    } else if (!Float.isNaN(curSpeed) && curSpeed >= RADAR_EXIT_SPEED) {
                        exitReason = "radar-speed>=15";
                    } else if (speedToHigh) {
                        exitReason = "radar-speedToHigh";
                    } else if (radarClearSinceMs > 0L && (now - radarClearSinceMs) >= RADAR_CLEAR_EXIT_MS) {
                        exitReason = "radar-clear-3s";
                    } else if (stillSinceMs > 0L && (now - stillSinceMs) >= STILL_EXIT_MS) {
                        exitReason = "radar-still>15s";
                    }

                    if (exitReason != null) {
                        boolean wasOpsUpgrade = radarUpgradedFromOps;
                        boolean keepOpsBar = wasOpsUpgrade && isFrontOrFrontSideAnyWarnLocked()
                            && isForwardGear(curLever)
                            && (Float.isNaN(curSpeed) || curSpeed < RADAR_EXIT_SPEED)
                            && !"radar-still>15s".equals(exitReason);
                        ownedByUs = false;
                        ownerSource = OWNER_NONE;
                        radarUpgradedFromOps = false;
                        radarUpgradeFallbackSent = false;
                        stillSinceMs = 0L;
                        radarClearSinceMs = 0L;
                        if ("radar-still>15s".equals(exitReason)) {
                            radarStillDismissLock = true;
                        }
                        cooldownUntilMs = now + NORMAL_COOL_MS;
                        if (!nativeVideoOn) {
                            // 原厂影像已自行退出，直接静默释放所有权，零写入
                            Log.log("radar360: exit (" + exitReason + ") video already off -> no close");
                        } else if (keepOpsBar) {
                            // 从原厂 OPS 条升级且障碍仍在黄/橙区：优雅退回原厂 OPS 雷达条，绝不暴力掐死雷达
                            pendingReq = REQ_RADAR_DOWNGRADE_OPS;
                            pendingReason = exitReason;
                            notifySvc = true;
                        } else {
                            closedAtMs = now;
                            closeGuardActive = true;
                            closeFallbackTried = false;
                            pendingReq = REQ_CLOSE;
                            pendingReason = exitReason;
                            notifySvc = true;
                        }
                    }
                }
            } else {
                // 5A. 未持有 360 时：优先评估低速转向 360（100% 保留原有条件）
                boolean turnConfirmed = (activeDir != 0)
                    && (pulseCount >= 2 || sustainReached)
                    && !curHwyBlink
                    && now >= hazardLockUntilMs;

                if (cfgEnabled && !trippedThisBoot && p360Ok == 1
                    && pendingReq == REQ_NONE
                    && !nativeOn
                    && turnConfirmed
                    && !manualDismissLock && !stillDismissLock
                    && now >= cooldownUntilMs
                    && !Float.isNaN(curSpeed) && curSpeed >= 0f && curSpeed <= TRIGGER_MAX_SPEED
                    && !speedToHigh && !extMirrorFolded && !trunkOpen
                    && isForwardGear(curLever)) {
                    ownedByUs = true;
                    ownerSource = OWNER_TURN;
                    openedAtMs = now;
                    closeGuardActive = false;
                    closeFallbackTried = false;
                    stillSinceMs = 0L;
                    seenParkingActiveAfterOpen = false;
                    pendingReq = REQ_OPEN;
                    pendingReason = (activeDir == 1 ? "left" : "right") + " spd=" + ((int) curSpeed)
                        + " lv=" + curLever + " cpDisp0=" + (disp0Has59 ? 1 : 0);
                    notifySvc = true;
                } else if (radarEnabled && !trippedThisBoot && p360Ok == 1 && pdcAvailable
                    && pendingReq == REQ_NONE
                    && !nativeVideoOn && !plaActive
                    && radarHardConfirmed
                    && !radarManualDismissLock && !radarStillDismissLock
                    && now >= cooldownUntilMs
                    && !Float.isNaN(curSpeed) && curSpeed >= RADAR_MIN_SPEED && curSpeed <= RADAR_MAX_SPEED
                    && !speedToHigh && !extMirrorFolded && !trunkOpen
                    && isForwardGear(curLever)) {
                    // 5B. 雷达近距红区自动弹 360（7 道防误触全部放行）
                    ownedByUs = true;
                    ownerSource = OWNER_RADAR;
                    openedAtMs = now;
                    closeGuardActive = false;
                    closeFallbackTried = false;
                    stillSinceMs = 0L;
                    radarClearSinceMs = 0L;
                    seenParkingActiveAfterOpen = false;
                    if (nativeOpsOnly && mShowParkingPopup != null) {
                        radarUpgradedFromOps = true;
                        radarUpgradeFallbackSent = false;
                        pendingReq = REQ_RADAR_UPGRADE;
                    } else {
                        radarUpgradedFromOps = false;
                        radarUpgradeFallbackSent = true;
                        pendingReq = REQ_OPEN;
                    }
                    pendingReason = (frontHardOnly ? "radar-hard" : "radar-45cm") + " spd=" + ((int) (curSpeed * 10f)) / 10f
                        + " lv=" + curLever + " pop=" + lastPopupCode
                        + " ac=" + (acousticParkingActive ? 1 : 0)
                        + " F=" + frontLvl[0] + frontLvl[1] + frontLvl[2] + frontLvl[3]
                        + " dF=" + frontDist[0] + "," + frontDist[1] + "," + frontDist[2] + "," + frontDist[3];
                    notifySvc = true;
                } else {
                    if (cfgEnabled && turnConfirmed && !trippedThisBoot
                        && isForwardGear(curLever) && (now - lastBlockLogMs) >= 5000L) {
                        lastBlockLogMs = now;
                        Log.log("turn360: skip open dir=" + activeDir + " p360ok=" + p360Ok
                            + " native=" + (nativeOn ? 1 : 0)
                            + "(vps=" + (vpsActive ? 1 : 0) + ",pdc=" + (pdcActive ? 1 : 0)
                            + ",pla=" + (plaActive ? 1 : 0) + ",pop=" + (popupActive ? 1 : 0)
                            + ",api=" + (apiParkingActive ? 1 : 0) + ",d17=" + (disp0Has17 ? 1 : 0) + ")"
                            + " lock=" + (manualDismissLock ? 1 : 0)
                            + " slock=" + (stillDismissLock ? 1 : 0)
                            + " cool=" + (now < cooldownUntilMs ? (cooldownUntilMs - now) : 0)
                            + " spd=" + (Float.isNaN(curSpeed) ? -1 : (int) curSpeed)
                            + " hi=" + (speedToHigh ? 1 : 0) + " mir=" + (extMirrorFolded ? 1 : 0)
                            + " trk=" + (trunkOpen ? 1 : 0));
                    }
                    if (radarEnabled && frontHard && !trippedThisBoot
                        && isForwardGear(curLever) && (now - lastRadarBlockLogMs) >= 3000L) {
                        lastRadarBlockLogMs = now;
                        Log.log("radar360: skip open p360ok=" + p360Ok + " pdcAv=" + (pdcAvailable ? 1 : 0)
                            + " vid=" + (nativeVideoOn ? 1 : 0) + " opsOnly=" + (nativeOpsOnly ? 1 : 0)
                            + " pop=" + lastPopupCode + " ac=" + (acousticParkingActive ? 1 : 0)
                            + " conf=" + (radarHardConfirmed ? 1 : 0)
                            + " rlock=" + (radarManualDismissLock ? 1 : 0)
                            + " rslock=" + (radarStillDismissLock ? 1 : 0)
                            + " spd=" + (Float.isNaN(curSpeed) ? -1f : (((int) (curSpeed * 10f)) / 10f))
                            + " hi=" + (speedToHigh ? 1 : 0) + " mir=" + (extMirrorFolded ? 1 : 0)
                            + " trk=" + (trunkOpen ? 1 : 0));
                    }
                }
            }
        }
        if (notifySvc) {
            ServiceWorker.notifyNow();
        }
    }

    /** 由 vwcn-svc 周期调用（开机 >= 9s 后）：管理 DSI 订阅、按需扩展雷达通道、轮询 ASL 泊车态并执行挂起动作。 */
    static void pollService(long now) {
        if (!unavailable && !subscribed) {
            if (lastSubTryMs == 0L || (now - lastSubTryMs) >= 5000L) {
                lastSubTryMs = now;
                subscribe();
            }
        }
        boolean wantRadar = (radarEnabled || probeEnabled) && !trippedThisBoot;
        if (subscribed) {
            if (wantRadar && !radarSubActive) {
                subscribeRadarAttrs();
            } else if (!wantRadar && radarSubActive) {
                unsubscribeRadarAttrs();
            }
        }
        if (wantRadar && !gvsSubActive && !gvsUnavailable) {
            if (lastGvsSubTryMs == 0L || (now - lastGvsSubTryMs) >= 5000L) {
                lastGvsSubTryMs = now;
                subscribeGvsAcoustic();
            }
        } else if (!wantRadar && gvsSubActive) {
            unsubscribeGvsAcoustic();
        }
        if (cfgEnabled || radarEnabled) {
            // 确保共享 Display 0 监听器已安装（即使仪表未 hold CarPlay）
            Rebind.ensureDsiWatcher();
        }
        // 当处于持有态或开启任一联动时，每 500ms 查询一次 isParkingActivated() 精准同步原厂泊车态
        if ((ownedByUs || cfgEnabled || radarEnabled) && (now - lastApiPollMs) >= 500L) {
            lastApiPollMs = now;
            pollApiParkingState();
        }
        executePendingAction();
    }

    /** 立即执行 vwcn-svc 被唤醒后的挂起动作（无等待延迟）。 */
    static void executePendingAction() {
        int req;
        String reason;
        synchronized (LOCK) {
            req = pendingReq;
            reason = pendingReason;
            pendingReq = REQ_NONE;
            pendingReason = "";
        }
        if (req == REQ_NONE) return;
        if (req == REQ_OPEN) {
            boolean ok = setParkingActive(true);
            Log.log("turn360: OPEN (" + reason + ") via=" + (pdcAvailable ? "pdcPla" : "vpsOnly") + " ok=" + ok);
            if (!ok) {
                synchronized (LOCK) {
                    ownedByUs = false;
                    ownerSource = OWNER_NONE;
                    cooldownUntilMs = MonoTick.nowMs() + NORMAL_COOL_MS;
                }
            }
        } else if (req == REQ_RADAR_UPGRADE) {
            int popupCode = resolveOpsUpgradePopupCode();
            boolean ok = showParkingPopup(popupCode, VPSSCREEN_SPLITSCREEN, VPSCURRENTVIEW_FRONTVIEW, VPSMODE_LASTMODE, 0);
            Log.log("radar360: UPGRADE (" + reason + ") showParkingPopup(" + popupCode + ",2,2,15,0) ok=" + ok);
            if (!ok) {
                // showParkingPopup 反射调用失败则立即回退 setParkingActive(true)
                boolean fb = setParkingActive(true);
                Log.log("radar360: UPGRADE direct-fallback setParkingActive(true) ok=" + fb);
                synchronized (LOCK) {
                    radarUpgradedFromOps = false;
                    radarUpgradeFallbackSent = true;
                    if (!fb) {
                        ownedByUs = false;
                        ownerSource = OWNER_NONE;
                        cooldownUntilMs = MonoTick.nowMs() + NORMAL_COOL_MS;
                    }
                }
            }
        } else if (req == REQ_RADAR_FALLBACK_OPEN) {
            boolean ok = setParkingActive(true);
            Log.log("radar360: UPGRADE_FALLBACK (" + reason + ") setParkingActive(true) ok=" + ok);
            if (!ok) {
                synchronized (LOCK) {
                    ownedByUs = false;
                    ownerSource = OWNER_NONE;
                    cooldownUntilMs = MonoTick.nowMs() + NORMAL_COOL_MS;
                }
            }
        } else if (req == REQ_RADAR_DOWNGRADE_OPS) {
            synchronized (LOCK) {
                if (curLever == 2 || plaActive) {
                    Log.log("radar360: DOWNGRADE aborted (" + (curLever == 2 ? "R gear" : "PLA") + " active)");
                    return;
                }
            }
            boolean ok = showParkingPopup(POPUP_OPSAUTOACTIVATION, 0, 0, 0, 0);
            Log.log("radar360: DOWNGRADE_OPS (" + reason + ") showParkingPopup(4,0,0,0,0) ok=" + ok);
        } else if (req == REQ_CLOSE) {
            // 二次确认此时未切入 R 挡且未激活 PLA，严防竞态误关倒车影像/自动泊车
            synchronized (LOCK) {
                if (curLever == 2 || plaActive) {
                    Log.log("turn360: CLOSE aborted (" + (curLever == 2 ? "R gear" : "PLA") + " active)");
                    return;
                }
            }
            boolean ok = setParkingActive(false);
            Log.log("turn360: CLOSE (" + reason + ") via=" + (pdcAvailable ? "pdcPla" : "vpsOnly") + " ok=" + ok);
        } else if (req == REQ_HIDE_FALLBACK) {
            synchronized (LOCK) {
                if (curLever == 2 || plaActive) {
                    Log.log("turn360: HIDE_FALLBACK aborted (" + (curLever == 2 ? "R gear" : "PLA") + " active)");
                    return;
                }
            }
            tryHideParkingFallback();
        }
    }

    private static void subscribe() {
        String[] svcNames = new String[] {
            "org.dsi.ifc.carparkingsystem.DSICarParkingSystem",
            "de.vw.mib.dsi.carparkingsystem.DSICarParkingSystem"
        };
        String[] lsnNames = new String[] {
            "org.dsi.ifc.carparkingsystem.DSICarParkingSystemListener",
            "de.vw.mib.dsi.carparkingsystem.DSICarParkingSystemListener"
        };
        DSIProxy p;
        try {
            p = DSIProxyFactory.getDSIProxyAPI().getDSIProxy();
        } catch (Throwable t) {
            return;
        }
        if (p == null) return;

        String[] wantAttrs = new String[] {
            "ATTR_PARKINGSYSTEMVIEWOPTIONS",
            "ATTR_PARKINGPOPUPCONTENT",
            "ATTR_VPSSYSTEMSTATE",
            "ATTR_VPSVIDEOINFO",
            "ATTR_PDCPLASYSTEMSTATE"
        };

        boolean anyClassFound = false;
        for (int k = 0; k < svcNames.length; k++) {
            try {
                Class sc = Class.forName(svcNames[k]);
                Class lc = Class.forName(lsnNames[k]);
                anyClassFound = true;
                Object svc = p.getService(null, sc);
                if (svc == null) continue;

                int[] tmp = new int[wantAttrs.length];
                int n = 0;
                for (int i = 0; i < wantAttrs.length; i++) {
                    int id = Reflect.resolveIntConst(sc, wantAttrs[i], -1);
                    if (id > 0) tmp[n++] = id;
                }
                if (n == 0) continue;
                int[] a = new int[n];
                System.arraycopy(tmp, 0, a, 0, n);

                Method ms = Reflect.findNotifMethod(sc, "setNotification");
                Method mc = Reflect.findNotifMethod(sc, "clearNotification");
                if (ms == null) continue;

                DSIListener lsn = (DSIListener) Reflect.newProxy(lc, INSTANCE);
                ms.invoke(svc, new Object[] { a, lsn });

                dsiSvcCls = sc;
                dsiSvc = svc;
                mDsiSetNotif = ms;
                mDsiClear = mc;
                dsiListener = lsn;
                dsiAttrs = a;
                bindDsiSetters(sc);
                subscribed = true;
                Log.log("turn360: subscribed " + svcNames[k] + " (" + n + " attrs, pdcPlaSetter="
                    + (mSetPdcPla != null && ctorPdcPla != null) + ", vpsSetter=" + (mSetVpsState != null)
                    + ", popupSetter=" + (mShowParkingPopup != null)
                    + ", turn=" + cfgEnabled + ", radar=" + radarEnabled + ", probe=" + probeEnabled + ")");
                return;
            } catch (ClassNotFoundException cnf) {
                // 尝试下一个包名
            } catch (Throwable t) {
                Log.log("turn360: sub " + svcNames[k] + " err: " + t);
            }
        }
        if (!anyClassFound) {
            unavailable = true;
            p360Ok = 0;
            Log.log("turn360: DSICarParkingSystem not present in this HMI, disabled");
        }
    }

    /** 按需追加订阅雷达 16 探头分级/距离与发声通道（仅 radar_360_on 或 /tmp/radar360_probe 开启时订阅）。 */
    private static void subscribeRadarAttrs() {
        if (!subscribed || radarSubActive || dsiSvc == null || dsiSvcCls == null
            || dsiListener == null || mDsiSetNotif == null) return;
        String[] extra = new String[] {
            "ATTR_PDCSTATUSLEVELFRONT",
            "ATTR_PDCSTATUSLEVELREAR",
            "ATTR_PDCSTATUSLEVELRIGHT",
            "ATTR_PDCSTATUSLEVELLEFT",
            "ATTR_PDCDISTANCEVALUESFRONT",
            "ATTR_PDCDISTANCEVALUESREAR",
            "ATTR_PDCDISTANCEVALUESRIGHT",
            "ATTR_PDCDISTANCEVALUESLEFT",
            "ATTR_PDCSOUNDREPRODUCTION"
        };
        int[] tmp = new int[extra.length];
        int n = 0;
        for (int i = 0; i < extra.length; i++) {
            int id = Reflect.resolveIntConst(dsiSvcCls, extra[i], -1);
            if (id > 0) tmp[n++] = id;
        }
        if (n == 0) return;
        int[] a = new int[n];
        System.arraycopy(tmp, 0, a, 0, n);
        try {
            mDsiSetNotif.invoke(dsiSvc, new Object[] { a, dsiListener });
            dsiRadarAttrs = a;
            radarSubActive = true;
            Log.log("radar360: subscribed " + n + " PDC radar attrs (radar=" + radarEnabled
                + ", probe=" + probeEnabled + ")");
        } catch (Throwable t) {
            Log.log("radar360: sub PDC radar attrs err: " + t);
        }
    }

    private static void unsubscribeRadarAttrs() {
        if (!radarSubActive) return;
        try {
            if (dsiSvc != null && dsiListener != null && dsiRadarAttrs != null && mDsiClear != null) {
                mDsiClear.invoke(dsiSvc, new Object[] { dsiRadarAttrs, dsiListener });
            }
        } catch (Throwable ig) {}
        radarSubActive = false;
        dsiRadarAttrs = null;
        synchronized (LOCK) {
            for (int i = 0; i < 4; i++) {
                frontLvl[i] = 0; rearLvl[i] = 0; leftLvl[i] = 0; rightLvl[i] = 0;
                frontDist[i] = 0; rearDist[i] = 0; leftDist[i] = 0; rightDist[i] = 0;
            }
            srFront = false; srRear = false; srLeft = false; srRight = false;
            radarHardSinceMs = 0L;
            radarClearSinceMs = 0L;
        }
        Log.log("radar360: unsubscribed PDC radar attrs");
    }

    /** 按需订阅 DSIGeneralVehicleStates.ATTR_ACOUSTICPARKINGSYSTEM(6)（雷达蜂鸣器实时发声信号）。 */
    private static void subscribeGvsAcoustic() {
        if (gvsSubActive || gvsUnavailable) return;
        String[] svcNames = new String[] {
            "org.dsi.ifc.generalvehiclestates.DSIGeneralVehicleStates",
            "de.vw.mib.dsi.generalvehiclestates.DSIGeneralVehicleStates"
        };
        String[] lsnNames = new String[] {
            "org.dsi.ifc.generalvehiclestates.DSIGeneralVehicleStatesListener",
            "de.vw.mib.dsi.generalvehiclestates.DSIGeneralVehicleStatesListener"
        };
        DSIProxy p;
        try {
            p = DSIProxyFactory.getDSIProxyAPI().getDSIProxy();
        } catch (Throwable t) {
            return;
        }
        if (p == null) return;

        boolean anyClassFound = false;
        for (int k = 0; k < svcNames.length; k++) {
            try {
                Class sc = Class.forName(svcNames[k]);
                Class lc = Class.forName(lsnNames[k]);
                anyClassFound = true;
                Object svc = p.getService(null, sc);
                if (svc == null) continue;

                int attrId = Reflect.resolveIntConst(sc, "ATTR_ACOUSTICPARKINGSYSTEM", 6);
                if (attrId <= 0) continue;
                int[] a = new int[] { attrId };

                Method ms = Reflect.findNotifMethod(sc, "setNotification");
                Method mc = Reflect.findNotifMethod(sc, "clearNotification");
                if (ms == null) continue;

                DSIListener lsn = (DSIListener) Reflect.newProxy(lc, INSTANCE);
                ms.invoke(svc, new Object[] { a, lsn });

                gvsSvc = svc;
                mGvsClear = mc;
                gvsListener = lsn;
                gvsAttrs = a;
                gvsSubActive = true;
                Log.log("radar360: subscribed " + svcNames[k] + " ATTR_ACOUSTICPARKINGSYSTEM=" + attrId);
                return;
            } catch (ClassNotFoundException cnf) {
                // 尝试下一个包名
            } catch (Throwable t) {
                Log.log("radar360: sub " + svcNames[k] + " err: " + t);
            }
        }
        if (!anyClassFound) {
            gvsUnavailable = true;
            Log.log("radar360: DSIGeneralVehicleStates not present in this HMI");
        }
    }

    private static void unsubscribeGvsAcoustic() {
        if (!gvsSubActive) return;
        try {
            if (gvsSvc != null && gvsListener != null && gvsAttrs != null && mGvsClear != null) {
                mGvsClear.invoke(gvsSvc, new Object[] { gvsAttrs, gvsListener });
            }
        } catch (Throwable ig) {}
        gvsSubActive = false;
        gvsSvc = null;
        gvsListener = null;
        gvsAttrs = null;
        acousticParkingActive = false;
    }

    static void unsubscribe() {
        unsubscribeGvsAcoustic();
        unsubscribeRadarAttrs();
        if (!subscribed) return;
        try {
            if (dsiSvc != null && dsiListener != null && dsiAttrs != null && mDsiClear != null) {
                mDsiClear.invoke(dsiSvc, new Object[] { dsiAttrs, dsiListener });
            }
        } catch (Throwable ig) {}
        subscribed = false;
    }

    private static void ensureParkingApi() {
        if (parkingActSvc != null && mTriggerParking != null && parkingServices != null) return;
        long now = MonoTick.nowMs();
        if (lastApiResolveFailMs != 0L && (now - lastApiResolveFailMs) < 30000L) return;
        try {
            Class facCls = Class.forName("de.vw.mib.asl.api.car.ASLCarFactory");
            Method mGetApi = facCls.getMethod("getParkingApi", new Class[0]);
            Object api = mGetApi.invoke(null, new Object[0]);
            if (api == null) {
                lastApiResolveFailMs = now;
                return;
            }

            if (parkingActSvc == null) {
                Object act = Reflect.invokeZero(api, "getParkingActivationService");
                if (act != null) {
                    Method mt = Reflect.findPublicMethod(act.getClass(), "triggerParking", new Class[] { Boolean.TYPE });
                    if (mt != null) {
                        parkingActSvc = act;
                        mTriggerParking = mt;
                        Log.log("turn360: bound ASLCarFactory.getParkingApi().getParkingActivationService().triggerParking(boolean)");
                    }
                }
            }
            if (parkingServices == null) {
                Object svcs = Reflect.invokeZero(api, "getParkingServices");
                if (svcs != null) {
                    Method mi = Reflect.findPublicMethod(svcs.getClass(), "isParkingActivated", new Class[0]);
                    if (mi != null) {
                        parkingServices = svcs;
                        mIsParkingActivated = mi;
                    }
                }
            }
            if (parkingActSvc == null || mTriggerParking == null) {
                lastApiResolveFailMs = now;
            }
        } catch (Throwable t) {
            lastApiResolveFailMs = now;
            if (!apiResolveFailLogged) {
                apiResolveFailLogged = true;
                Log.log("turn360: resolve ASLCarFactory parkingApi err (backoff 30s): " + t);
            }
        }
    }

    private static void pollApiParkingState() {
        ensureParkingApi();
        if (parkingServices != null && mIsParkingActivated != null) {
            try {
                Object res = mIsParkingActivated.invoke(parkingServices, new Object[0]);
                if (res instanceof Boolean) {
                    apiParkingActive = ((Boolean) res).booleanValue();
                }
            } catch (Throwable ig) {}
        }
    }

    /** 绑定 DSICarParkingSystem 激活与弹窗通道（与 Dump5_lsd.jxe ASLPLATarget / StatePopupOnOps 一致）。 */
    private static void bindDsiSetters(Class sc) {
        if (sc == null) return;
        try {
            mSetVpsState = Reflect.findPublicMethod(sc, "setVPSSystemState", new Class[] { Boolean.TYPE });
        } catch (Throwable ig) {}
        try {
            Method[] ms = sc.getMethods();
            for (int i = 0; i < ms.length; i++) {
                String mn = ms[i].getName();
                if ("setPDCPLASystemState".equals(mn)) {
                    Class[] pt = ms[i].getParameterTypes();
                    if (pt != null && pt.length == 1) {
                        Constructor ct = pt[0].getConstructor(
                            new Class[] { Boolean.TYPE, Boolean.TYPE, Integer.TYPE });
                        if (ct != null) {
                            mSetPdcPla = ms[i];
                            ctorPdcPla = ct;
                        }
                    }
                } else if ("showParkingPopup".equals(mn)) {
                    Class[] pt = ms[i].getParameterTypes();
                    if (pt != null && pt.length == 1) {
                        mShowParkingPopup = ms[i];
                        clsDisplayContent = pt[0];
                        try {
                            ctorDisplayContent5 = pt[0].getConstructor(
                                new Class[] { Integer.TYPE, Integer.TYPE, Integer.TYPE, Integer.TYPE, Integer.TYPE });
                        } catch (Throwable ig) {}
                        try {
                            ctorDisplayContent0 = pt[0].getConstructor(new Class[0]);
                        } catch (Throwable ig) {}
                    }
                }
            }
        } catch (Throwable t) {
            Log.log("turn360: bind setters err: " + t);
        }
    }

    /**
     * 按 Dump5_lsd.jxe StatePopupOnOps.activateVPS() 判定升级 360 的 popup 枚举码：
     * 优先反射读取原厂静态字段 OpsVpsHsmTarget.opsConfig（1 -> POPUP_VPSOPSFLANKGUARD=8，其余 -> POPUP_VPSOPS=3）；
     * 若读取失败则结合当前 popup（7 -> 8）或侧翼探头配备回退。
     */
    private static int resolveOpsUpgradePopupCode() {
        if (cachedOpsConfig < 0) {
            try {
                Class c = Class.forName("de.vw.mib.asl.internal.car.parkassistence.opsvps.OpsVpsHsmTarget");
                Field f = c.getDeclaredField("opsConfig");
                f.setAccessible(true);
                if (Modifier.isStatic(f.getModifiers())) {
                    cachedOpsConfig = f.getInt(null);
                }
            } catch (Throwable ig) {}
            if (!opsConfigLogged) {
                opsConfigLogged = true;
                Log.log("radar360: OpsVpsHsmTarget.opsConfig=" + cachedOpsConfig
                    + " pdcSide=" + (pdcHasSideSectors ? 1 : 0) + " curPopup=" + lastPopupCode);
            }
        }
        if (cachedOpsConfig == 1) return POPUP_VPSOPSFLANKGUARD;
        if (cachedOpsConfig == 0) return POPUP_VPSOPS;
        return (lastPopupCode == POPUP_OPSFLANKGUARD || pdcHasSideSectors) ? POPUP_VPSOPSFLANKGUARD : POPUP_VPSOPS;
    }

    /** 构造 DisplayContent 并调用 DSICarParkingSystem.showParkingPopup(DisplayContent)。 */
    private static boolean showParkingPopup(int popup, int screen, int view, int mode, int bowl) {
        if (dsiSvc == null || mShowParkingPopup == null || clsDisplayContent == null) {
            return false;
        }
        try {
            Object dc = null;
            if (ctorDisplayContent0 != null) {
                dc = ctorDisplayContent0.newInstance(new Object[0]);
                bindDisplayContentFields(dc.getClass());
                if (fDcPopup != null) fDcPopup.setInt(dc, popup);
                if (fDcScreen != null) fDcScreen.setInt(dc, screen);
                if (fDcView != null) fDcView.setInt(dc, view);
                if (fDcMode != null) fDcMode.setInt(dc, mode);
                if (fDcBowl != null) fDcBowl.setInt(dc, bowl);
            } else if (ctorDisplayContent5 != null) {
                dc = ctorDisplayContent5.newInstance(new Object[] {
                    new Integer(popup), new Integer(screen), new Integer(view),
                    new Integer(mode), new Integer(bowl)
                });
            }
            if (dc == null) return false;
            mShowParkingPopup.invoke(dsiSvc, new Object[] { dc });
            return true;
        } catch (Throwable t) {
            Log.log("radar360: showParkingPopup(" + popup + "," + screen + "," + view + "," + mode + "," + bowl + ") err: " + t);
            return false;
        }
    }

    private static void bindDisplayContentFields(Class cls) {
        if (dcFieldsBound || cls == null) return;
        dcFieldsBound = true;
        fDcPopup = Reflect.findField(cls, "popup");
        fDcScreen = Reflect.findField(cls, "screen");
        fDcView = Reflect.findField(cls, "view");
        fDcMode = Reflect.findField(cls, "mode");
        fDcBowl = Reflect.findField(cls, "bowl");
    }

    private static int readIntField(Field f, Object obj, int defVal) {
        if (f == null || obj == null) return defVal;
        try {
            return f.getInt(obj);
        } catch (Throwable ig) {}
        return defVal;
    }

    private static boolean readFrontRear4(Object obj, int[] dst) {
        if (obj == null) return false;
        int v0 = Reflect.readInt(obj, "left", 0);
        int v1 = Reflect.readInt(obj, "leftMiddle", 0);
        int v2 = Reflect.readInt(obj, "rightMiddle", 0);
        int v3 = Reflect.readInt(obj, "right", 0);
        boolean changed = (dst[0] != v0 || dst[1] != v1 || dst[2] != v2 || dst[3] != v3);
        dst[0] = v0; dst[1] = v1; dst[2] = v2; dst[3] = v3;
        return changed;
    }

    private static boolean readRightLeft4(Object obj, int[] dst) {
        if (obj == null) return false;
        int v0 = Reflect.readInt(obj, "front", 0);
        int v1 = Reflect.readInt(obj, "frontMiddle", 0);
        int v2 = Reflect.readInt(obj, "rearMiddle", 0);
        int v3 = Reflect.readInt(obj, "rear", 0);
        boolean changed = (dst[0] != v0 || dst[1] != v1 || dst[2] != v2 || dst[3] != v3);
        dst[0] = v0; dst[1] = v1; dst[2] = v2; dst[3] = v3;
        return changed;
    }

    /** 仅在 radar_360_on 或 /tmp/radar360_probe 开启时打印紧凑雷达诊断行（绝不阻塞回调线程）。 */
    private static void logRadarDiag(String tag, boolean important) {
        if (!radarEnabled && !probeEnabled) return;
        long now = MonoTick.nowMs();
        String line = null;
        synchronized (LOCK) {
            if (!important && (now - lastRadarDiagLogMs) < RADAR_DIAG_THROTTLE_MS) {
                return;
            }
            lastRadarDiagLogMs = now;
            StringBuffer sb = new StringBuffer(180);
            sb.append("radar360-diag[").append(tag).append("]: F=")
              .append(frontLvl[0]).append(',').append(frontLvl[1]).append(',').append(frontLvl[2]).append(',').append(frontLvl[3])
              .append(" L=").append(leftLvl[0]).append(',').append(leftLvl[1]).append(',').append(leftLvl[2]).append(',').append(leftLvl[3])
              .append(" R=").append(rightLvl[0]).append(',').append(rightLvl[1]).append(',').append(rightLvl[2]).append(',').append(rightLvl[3])
              .append(" B=").append(rearLvl[0]).append(',').append(rearLvl[1]).append(',').append(rearLvl[2]).append(',').append(rearLvl[3])
              .append(" dF=").append(frontDist[0]).append(',').append(frontDist[1]).append(',').append(frontDist[2]).append(',').append(frontDist[3])
              .append(" ac=").append(acousticParkingActive ? 1 : 0)
              .append(" sr=").append(srFront ? 1 : 0).append(srRear ? 1 : 0).append(srLeft ? 1 : 0).append(srRight ? 1 : 0)
              .append(" pop=").append(lastPopupCode).append('/').append(lastPopupScreen).append('/').append(lastPopupView)
              .append('/').append(lastPopupMode).append('/').append(lastPopupBowl)
              .append(" pdc=").append(pdcActive ? 1 : 0).append(" vps=").append(vpsActive ? 1 : 0)
              .append(" pla=").append(plaActive ? 1 : 0)
              .append(" spd=").append(Float.isNaN(curSpeed) ? -1f : (((int) (curSpeed * 10f)) / 10f))
              .append(" lv=").append(curLever);
            line = sb.toString();
        }
        if (line != null) Log.log(line);
    }

    /** 直接经 DSICarParkingSystem 拉起或关闭 360 泊车（有 PDC 走 setPDCPLASystemState，纯 VPS 走 setVPSSystemState）。 */
    private static boolean setParkingActive(boolean activate) {
        if (dsiSvc == null) {
            Log.log("turn360: setParkingActive(" + activate + ") dsiSvc null");
            return false;
        }
        if (mSetPdcPla == null && mSetVpsState == null && dsiSvcCls != null) {
            bindDsiSetters(dsiSvcCls);
        }
        try {
            if (pdcAvailable && mSetPdcPla != null && ctorPdcPla != null) {
                Object st = ctorPdcPla.newInstance(new Object[] {
                    activate ? Boolean.TRUE : Boolean.FALSE,
                    Boolean.FALSE,
                    new Integer(0)
                });
                mSetPdcPla.invoke(dsiSvc, new Object[] { st });
                return true;
            }
            if (mSetVpsState != null) {
                mSetVpsState.invoke(dsiSvc, new Object[] { activate ? Boolean.TRUE : Boolean.FALSE });
                return true;
            }
            Log.log("turn360: setParkingActive(" + activate + ") no available DSI setter");
            return false;
        } catch (Throwable t) {
            Log.log("turn360: setParkingActive(" + activate + ") err: " + t);
            return false;
        }
    }

    private static boolean triggerParking(boolean activate) {
        ensureParkingApi();
        if (parkingActSvc == null || mTriggerParking == null) {
            Log.log("turn360: triggerParking(" + activate + ") unavailable");
            return false;
        }
        try {
            mTriggerParking.invoke(parkingActSvc, new Object[] { activate ? Boolean.TRUE : Boolean.FALSE });
            return true;
        } catch (Throwable t) {
            Log.log("turn360: triggerParking(" + activate + ") err: " + t);
            return false;
        }
    }

    /** 泊车关闭卡死兜底：先尝试 triggerParking(false) 走原厂 deactivateParking，再尝试 ScreenAreaParkingContentManager.hide()。 */
    private static void tryHideParkingFallback() {
        if (triggerParking(false)) {
            Log.log("turn360: fallback triggerParking(false) invoked");
        }
        String[] candidates = new String[] {
            "de.vw.mib.asl.internal.car.parking.ScreenAreaParkingContentManager",
            "de.vw.mib.asl.internal.car.parkassistence.ScreenAreaParkingContentManager",
            "de.vw.mib.asl.internal.parking.ScreenAreaParkingContentManager",
            "de.vw.mib.asl.internal.car.ScreenAreaParkingContentManager"
        };
        for (int i = 0; i < candidates.length; i++) {
            try {
                Class c = Class.forName(candidates[i]);
                Object inst = null;
                Method mGet = Reflect.findPublicMethod(c, "getInstance", new Class[0]);
                if (mGet != null) {
                    inst = mGet.invoke(null, new Object[0]);
                }
                Method mHide = Reflect.findPublicMethod(c, "hide", new Class[0]);
                if (mHide != null && (Modifier.isStatic(mHide.getModifiers()) || inst != null)) {
                    mHide.invoke(Modifier.isStatic(mHide.getModifiers()) ? null : inst, new Object[0]);
                    Log.log("turn360: fallback " + candidates[i] + ".hide() invoked");
                    return;
                }
            } catch (Throwable ig) {}
        }
        Log.log("turn360: fallback ScreenAreaParkingContentManager.hide unavailable (waiting close verify)");
    }

    /** 递归探测 ParkingSystemViewOptions 内是否支持 birdview（最多 3 层，首帧记录详细摘要）。 */
    private static int detectBirdview(Object obj, int depth, StringBuffer diag) {
        if (obj == null || depth > 3) return -1;
        int found = -1;
        try {
            Field[] fs = obj.getClass().getFields();
            for (int i = 0; i < fs.length; i++) {
                String fn = fs[i].getName();
                String low = fn.toLowerCase();
                Object v = null;
                try { v = fs[i].get(obj); } catch (Throwable ig) {}
                if (v == null) continue;
                if (low.indexOf("birdview") >= 0) {
                    int val = -1;
                    if (v instanceof Boolean) val = ((Boolean) v).booleanValue() ? 1 : 0;
                    else if (v instanceof Number) val = ((Number) v).intValue() > 0 ? 1 : 0;
                    else {
                        int st = Reflect.readInt(v, "state", -1);
                        if (st >= 0) val = (st == 2) ? 1 : 0;
                    }
                    if (diag != null) diag.append(' ').append(fn).append('=').append(val);
                    if (val == 1) return 1;
                    if (val == 0 && found < 0) found = 0;
                } else if (depth < 3 && !(v instanceof Number) && !(v instanceof Boolean)
                    && !(v instanceof String) && !v.getClass().isArray()) {
                    if (low.indexOf("vps") >= 0 || low.indexOf("config") >= 0
                        || low.indexOf("view") >= 0 || low.indexOf("camera") >= 0
                        || low.indexOf("screen") >= 0 || low.indexOf("mode") >= 0) {
                        int sub = detectBirdview(v, depth + 1, diag);
                        if (sub == 1) return 1;
                        if (sub == 0 && found < 0) found = 0;
                    }
                }
            }
        } catch (Throwable ig) {}
        return found;
    }

    private static void bindVideoInfoFields(Object info) {
        videoFieldsBound = true;
        StringBuffer diag = new StringBuffer("turn360: VPSVideoInfo fields");
        try {
            Field[] fs = info.getClass().getFields();
            for (int i = 0; i < fs.length; i++) {
                String fn = fs[i].getName();
                String low = fn.toLowerCase();
                Object v = null;
                try { v = fs[i].get(info); } catch (Throwable ig) {}
                diag.append(' ').append(fn).append('=').append(v);
                if (low.indexOf("speedtohigh") >= 0 || low.indexOf("speedtoohigh") >= 0) {
                    fViSpeedHigh = fs[i];
                } else if (low.indexOf("mirrorfolded") >= 0 || low.indexOf("extmirror") >= 0) {
                    fViMirrorFolded = fs[i];
                } else if (low.indexOf("trunkopen") >= 0 || low.indexOf("rearlid") >= 0 || low.indexOf("bootlid") >= 0) {
                    fViTrunkOpen = fs[i];
                }
            }
        } catch (Throwable ig) {}
        if (!videoInfoLogged) {
            videoInfoLogged = true;
            Log.log(diag.toString());
        }
    }

    private static boolean readBoolField(Field f, Object obj, boolean cur) {
        if (f == null || obj == null) return cur;
        try {
            Object v = f.get(obj);
            if (v instanceof Boolean) return ((Boolean) v).booleanValue();
            if (v instanceof Number) return ((Number) v).intValue() != 0;
        } catch (Throwable ig) {}
        return cur;
    }

    public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
        String name = method.getName();
        if (Reflect.isObjectMethod(name)) {
            return Reflect.handleObjectMethod(proxy, name, args, "vwcn.TurnAssist360");
        }
        try {
            if (args != null && args.length >= 2) {
                int valid = (args[args.length - 1] instanceof Number)
                    ? ((Number) args[args.length - 1]).intValue() : 0;
                if (valid != 1) {
                    if ("updateVPSSystemState".equals(name)) vpsActive = false;
                    else if ("updateParkingPopupContent".equals(name)) {
                        popupActive = false;
                        popupVideoActive = false;
                        popupOpsOnlyActive = false;
                        lastPopupCode = POPUP_NONE;
                    } else if ("updatePDCPLASystemState".equals(name)) { pdcActive = false; plaActive = false; }
                    else if ("updateAcousticParkingSystem".equals(name)) acousticParkingActive = false;
                } else {
                    if ("updateParkingSystemViewOptions".equals(name) && args[0] != null) {
                        Object vo = args[0];
                        int vpsSt = Reflect.readViewOptState(vo, "vpsSystemState");
                        int pdcPlaSt = Reflect.readViewOptState(vo, "pdcPLASystemState");
                        int pdcSysSt = Reflect.readViewOptState(vo, "pdcSystemState");
                        // CarViewOption: 0=未配备, 1=已配备但当前暂不可访问(如车速偏高/泊车活跃), 2=已配备且可访问
                        pdcAvailable = (pdcPlaSt >= 1 || pdcSysSt >= 1);
                        Object pdcCfg = Reflect.readMember(vo, "pdcConfiguration");
                        if (pdcCfg != null) {
                            int rs = Reflect.readInt(pdcCfg, "numberRightSectors", 0);
                            int ls = Reflect.readInt(pdcCfg, "numberLeftSectors", 0);
                            pdcHasSideSectors = (rs > 0 || ls > 0);
                        }
                        StringBuffer diag = voLogged ? null : new StringBuffer();
                        int bv = detectBirdview(vo, 0, diag);
                        if (vpsSt >= 1 && bv == 1) {
                            p360Ok = 1;
                        } else if (vpsSt == 0 || (vpsSt >= 0 && bv == 0)) {
                            p360Ok = 0;
                        }
                        if (!voLogged) {
                            voLogged = true;
                            Log.log("turn360: ParkingSystemViewOptions vpsSystemState=" + vpsSt
                                + " pdcPla=" + pdcPlaSt + " pdcSys=" + pdcSysSt + " pdcAvail=" + pdcAvailable
                                + " sideSec=" + (pdcHasSideSectors ? 1 : 0)
                                + " birdview=" + bv + " -> p360ok=" + p360Ok
                                + (diag != null ? diag.toString() : ""));
                        }
                    } else if ("updatePDCPLASystemState".equals(name)) {
                        Object stObj = args[0];
                        boolean prevPdc = pdcActive;
                        boolean prevPla = plaActive;
                        if (stObj != null) {
                            int pSt = Reflect.readFlag(stObj, "pdcSystemState");
                            int plSt = Reflect.readFlag(stObj, "plaSystemState");
                            if (pSt >= 0) pdcActive = (pSt == 1);
                            if (plSt >= 0) plaActive = (plSt == 1);
                        } else {
                            pdcActive = false;
                            plaActive = false;
                        }
                        if (!pdcStateLogged || (cfgEnabled && (pdcActive != prevPdc || plaActive != prevPla) && stateChangeLogCnt < 20)) {
                            pdcStateLogged = true;
                            stateChangeLogCnt++;
                            Log.log("turn360: PDCPLASystemState pdc=" + pdcActive + " pla=" + plaActive);
                        }
                        if (pdcActive != prevPdc || plaActive != prevPla) {
                            logRadarDiag("pdcPla", true);
                        }
                    } else if ("updateVPSSystemState".equals(name)) {
                        Object stObj = args[0];
                        boolean prevVps = vpsActive;
                        if (stObj instanceof Boolean) {
                            vpsActive = ((Boolean) stObj).booleanValue();
                        } else if (stObj instanceof Number) {
                            vpsActive = ((Number) stObj).intValue() != 0;
                        } else if (stObj != null) {
                            int act = Reflect.readFlag(stObj, "systemState");
                            if (act < 0) act = Reflect.readFlag(stObj, "active");
                            if (act >= 0) vpsActive = (act == 1);
                            int sth = Reflect.readFlag(stObj, "speedToHigh");
                            if (sth >= 0) speedToHigh = (sth == 1);
                            int mf = Reflect.readFlag(stObj, "extMirrorFolded");
                            if (mf >= 0) extMirrorFolded = (mf == 1);
                            int tr = Reflect.readFlag(stObj, "trunkOpen");
                            if (tr >= 0) trunkOpen = (tr == 1);
                        } else {
                            vpsActive = false;
                        }
                        if (!vpsStateLogged || (cfgEnabled && vpsActive != prevVps && stateChangeLogCnt < 20)) {
                            vpsStateLogged = true;
                            stateChangeLogCnt++;
                            Log.log("turn360: VPSSystemState=" + stObj + " -> active=" + vpsActive);
                        }
                        if (vpsActive != prevVps) {
                            logRadarDiag("vps", true);
                        }
                    } else if ("updateParkingPopupContent".equals(name)) {
                        Object c = args[0];
                        int prevPop = lastPopupCode;
                        int prevScr = lastPopupScreen;
                        int prevVw = lastPopupView;
                        if (c == null) {
                            popupActive = false;
                            popupVideoActive = false;
                            popupOpsOnlyActive = false;
                            lastPopupCode = POPUP_NONE;
                            lastPopupScreen = 0; lastPopupView = 0; lastPopupMode = 0; lastPopupBowl = 0;
                        } else if (c instanceof Number) {
                            int pv = ((Number) c).intValue();
                            lastPopupCode = pv;
                            popupActive = pv > 0;
                            popupVideoActive = isPopupVideoCode(pv);
                            popupOpsOnlyActive = isPopupOpsOnlyCode(pv);
                        } else if (c instanceof Boolean) {
                            popupActive = ((Boolean) c).booleanValue();
                            popupVideoActive = false;
                            popupOpsOnlyActive = false;
                            lastPopupCode = popupActive ? 1 : 0;
                        } else {
                            // org.dsi.ifc.carparkingsystem.DisplayContent: 精确读取 popup/screen/view/mode/bowl，
                            // 退出泊车后各字段归 0 但对象仍非 null，绝不把非 null 误判为 true。
                            bindDisplayContentFields(c.getClass());
                            int pop = readIntField(fDcPopup, c, -1);
                            int scr = readIntField(fDcScreen, c, 0);
                            int vw = readIntField(fDcView, c, 0);
                            int md = readIntField(fDcMode, c, 0);
                            int bw = readIntField(fDcBowl, c, 0);
                            boolean activeNow = false;
                            if (pop >= 0) {
                                lastPopupCode = pop;
                                lastPopupScreen = scr;
                                lastPopupView = vw;
                                lastPopupMode = md;
                                lastPopupBowl = bw;
                                activeNow = (pop > 0 || scr > 0 || vw > 0);
                                popupVideoActive = isPopupVideoCode(pop);
                                popupOpsOnlyActive = isPopupOpsOnlyCode(pop);
                            } else {
                                // 兼容未知固件字段名回退扫描
                                try {
                                    Field[] fs = c.getClass().getFields();
                                    for (int i = 0; i < fs.length; i++) {
                                        if (Modifier.isStatic(fs[i].getModifiers())) continue;
                                        Object fv = null;
                                        try { fv = fs[i].get(c); } catch (Throwable ig) {}
                                        if (fv instanceof Number && ((Number) fv).intValue() > 0) activeNow = true;
                                        else if (fv instanceof Boolean && ((Boolean) fv).booleanValue()) activeNow = true;
                                    }
                                } catch (Throwable ig) {}
                                popupVideoActive = false;
                                popupOpsOnlyActive = false;
                            }
                            popupActive = activeNow;
                            if (!popupContentLogged) {
                                popupContentLogged = true;
                                Log.log("turn360: DisplayContent pop=" + lastPopupCode + " scr=" + lastPopupScreen
                                    + " vw=" + lastPopupView + " md=" + lastPopupMode + " bw=" + lastPopupBowl
                                    + " -> popupActive=" + popupActive + " vid=" + popupVideoActive + " opsOnly=" + popupOpsOnlyActive);
                            }
                        }
                        if (lastPopupCode != prevPop || lastPopupScreen != prevScr || lastPopupView != prevVw) {
                            logRadarDiag("popup", true);
                        }
                    } else if ("updateVPSVideoInfo".equals(name) && args[0] != null) {
                        Object info = args[0];
                        if (!videoFieldsBound) bindVideoInfoFields(info);
                        speedToHigh = readBoolField(fViSpeedHigh, info, speedToHigh);
                        extMirrorFolded = readBoolField(fViMirrorFolded, info, extMirrorFolded);
                        trunkOpen = readBoolField(fViTrunkOpen, info, trunkOpen);
                    } else if ("updatePDCStatusLevelFront".equals(name) && args[0] != null) {
                        boolean chg, hard;
                        synchronized (LOCK) {
                            chg = readFrontRear4(args[0], frontLvl);
                            hard = isFrontOrFrontSideHardLocked();
                        }
                        if (chg) logRadarDiag("lvlF", hard);
                    } else if ("updatePDCStatusLevelRear".equals(name) && args[0] != null) {
                        boolean chg;
                        synchronized (LOCK) {
                            chg = readFrontRear4(args[0], rearLvl);
                        }
                        if (chg && probeEnabled) logRadarDiag("lvlB", false);
                    } else if ("updatePDCStatusLevelLeft".equals(name) && args[0] != null) {
                        boolean chg, hard;
                        synchronized (LOCK) {
                            chg = readRightLeft4(args[0], leftLvl);
                            hard = isFrontOrFrontSideHardLocked();
                        }
                        if (chg) logRadarDiag("lvlL", hard);
                    } else if ("updatePDCStatusLevelRight".equals(name) && args[0] != null) {
                        boolean chg, hard;
                        synchronized (LOCK) {
                            chg = readRightLeft4(args[0], rightLvl);
                            hard = isFrontOrFrontSideHardLocked();
                        }
                        if (chg) logRadarDiag("lvlR", hard);
                    } else if ("updatePDCDistanceValuesFront".equals(name) && args[0] != null) {
                        boolean chg;
                        synchronized (LOCK) {
                            chg = readFrontRear4(args[0], frontDist);
                        }
                        if (chg && probeEnabled) logRadarDiag("distF", false);
                    } else if ("updatePDCDistanceValuesRear".equals(name) && args[0] != null) {
                        synchronized (LOCK) { readFrontRear4(args[0], rearDist); }
                    } else if ("updatePDCDistanceValuesLeft".equals(name) && args[0] != null) {
                        synchronized (LOCK) { readRightLeft4(args[0], leftDist); }
                    } else if ("updatePDCDistanceValuesRight".equals(name) && args[0] != null) {
                        synchronized (LOCK) { readRightLeft4(args[0], rightDist); }
                    } else if ("updatePDCSoundReproduction".equals(name) && args[0] != null) {
                        Object sr = args[0];
                        boolean nf = Reflect.readFlag(sr, "front") == 1;
                        boolean nr = Reflect.readFlag(sr, "rear") == 1;
                        boolean nl = Reflect.readFlag(sr, "left") == 1;
                        boolean nri = Reflect.readFlag(sr, "right") == 1;
                        boolean chg = (nf != srFront || nr != srRear || nl != srLeft || nri != srRight);
                        srFront = nf; srRear = nr; srLeft = nl; srRight = nri;
                        if (chg) logRadarDiag("soundRep", true);
                    } else if ("updateAcousticParkingSystem".equals(name)) {
                        boolean next = (args[0] instanceof Boolean)
                            ? ((Boolean) args[0]).booleanValue()
                            : (args[0] instanceof Number && ((Number) args[0]).intValue() != 0);
                        boolean chg = (next != acousticParkingActive);
                        acousticParkingActive = next;
                        if (chg) logRadarDiag("acoustic", true);
                    }
                }
            }
        } catch (Throwable ig) {}
        return Reflect.defaultReturn(method);
    }
}
