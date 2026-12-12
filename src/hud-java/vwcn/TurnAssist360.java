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
 * 新能力 3：原厂 360 低速转向联动（默认关闭，实车 Dump5_lsd.jxe 字节码与实车验证主通道）。
 *
 * 开关文件：/mnt/app/eso/bin/apps/cluster/turn_360_on（safe_mode 下强制停用）。
 *
 * 安全设计要点：
 * 1. 订阅 DSICarParkingSystem（ATTR_PARKINGSYSTEMVIEWOPTIONS / ATTR_PARKINGPOPUPCONTENT /
 *    ATTR_VPSSYSTEMSTATE / ATTR_VPSVIDEOINFO / ATTR_PDCPLASYSTEMSTATE），仅当 vpsSystemState.state == 2
 *    且支持 birdview 时上报 p360ok=1；
 * 2. 转向灯 1.2s 去抖保持窗（全部基于 MonoTick）：跨越 400ms 灭灯间隔；需连续 >= 2 脉冲或持续 >= 600ms
 *    防轻触；忽略 highwayBlinkingState == true；双闪（blink >= 3 或 1s 内左右交替）锁定禁止 2s；
 * 3. 严防堵车误弹与手动优先：
 *    - 触发仅在：speed <= 15 km/h、!speedToHigh、前进挡（lever 4..13，严禁 P/R/N）、
 *      !extMirrorFolded、!trunkOpen 且原厂未处于泊车/自动泊车(PLA)态；
 *    - 退出（仅 ownedByUs == true）：转向灯灭超 1.2s、车速 >= 20 km/h、speedToHigh、静止 < 1 km/h 超 15s；
 *    - 切入 R 挡或检测到 PLA 自动泊车激活时立即释放 ownedByUs = false 且绝不调用关闭；
 *    - 检测到用户手动关闭 360 时锁死 manualDismissLock 直到转向灯灭超 1.2s + 15s 冷却；正常退出后 2.5s 冷却；
 * 4. 拉起与退出主通道（与实车 Dump5_lsd.jxe ASLPLATarget.activatePDC / deactivateParking 一致，
 *    在 vwcn-svc 工作线程异步执行，绝不阻塞回调与 vwcn-io）：
 *    - 有 PDC+VPS 车型（途锐 CR7）：DSICarParkingSystem.setPDCPLASystemState(new PDCPLASystemState(on, false, 0))
 *      （由原厂泊车 ECU 直接唤醒四路摄像头并经 OpsVpsHsmTarget 弹出实时 360 画面，避免 triggerParking(true)
 *      仅弹出空白 ESAM 菜单黑框）；
 *    - 纯 VPS 无 PDC 车型：DSICarParkingSystem.setVPSSystemState(on)；
 *    同时监控原厂泊车硬状态（pdcActive / vpsActive / disp0Has17）：仅当发出关闭指令后泊车硬状态
 *    仍卡住超 3s 时，才尝试 triggerParking(false) / ScreenAreaParkingContentManager.hide() 兜底；
 *    若兜底后仍卡住才熔断本趟联动（实车验证 MH2p 退出 360 后 Display 0 常驻 [16] 而不重发 [59]，
 *    绝不以 Display 0 [16] 误判黑屏熔断）。
 */
final class TurnAssist360 implements InvocationHandler {
    private static final String FLAG_APP = "/mnt/app/eso/bin/apps/cluster/turn_360_on";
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

    private static final int REQ_NONE = 0;
    private static final int REQ_OPEN = 1;
    private static final int REQ_CLOSE = 2;
    private static final int REQ_HIDE_FALLBACK = 3;

    // 导出给 Dash：-1=未知, 0=不支持 360 birdview, 1=支持
    static volatile int p360Ok = -1;

    private static final TurnAssist360 INSTANCE = new TurnAssist360();
    private static final Object LOCK = new Object();

    private static volatile boolean cfgEnabled;
    private static volatile boolean trippedThisBoot;
    private static volatile boolean ownedByUs;
    private static volatile boolean vpsActive;
    private static volatile boolean pdcActive;
    private static volatile boolean plaActive;
    private static volatile boolean pdcAvailable;
    private static volatile boolean popupActive;
    private static volatile boolean apiParkingActive;
    private static volatile boolean speedToHigh;
    private static volatile boolean extMirrorFolded;
    private static volatile boolean trunkOpen;

    // Display 0 实时状态（由 Rebind 共享的 DSIDisplayManagementListener 推送）
    private static volatile boolean disp0Has17;
    private static volatile boolean disp0Has59;
    private static boolean closeGuardActive;
    private static boolean closeFallbackTried;
    private static long closedAtMs;
    private static long lastBlockLogMs;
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
    private static boolean unavailable;
    private static Class dsiSvcCls;
    private static Object dsiSvc;
    private static Method mDsiClear;
    private static Method mSetPdcPla;
    private static Constructor ctorPdcPla;
    private static Method mSetVpsState;
    private static DSIListener dsiListener;
    private static int[] dsiAttrs;
    private static long lastSubTryMs;
    private static boolean voLogged;
    private static boolean videoInfoLogged;
    private static boolean vpsStateLogged;
    private static boolean pdcStateLogged;
    private static boolean popupContentLogged;

    private static boolean videoFieldsBound;
    private static Field fViSpeedHigh, fViMirrorFolded, fViTrunkOpen;

    private static Object parkingActSvc;
    private static Method mTriggerParking;
    private static Object parkingServices;
    private static Method mIsParkingActivated;
    private static long lastApiPollMs;
    private static long lastApiResolveFailMs;
    private static boolean apiResolveFailLogged;

    private TurnAssist360() {}

    static boolean isEnabled() {
        return cfgEnabled && !trippedThisBoot;
    }

    /** 供 Rebind 判断是否应保护 Display 4 不强抢覆盖泊车界面（仅依据已实锤可靠信号，防未知 DTO 毒化）。 */
    static boolean isParkingActive() {
        return ownedByUs || vpsActive || pdcActive || plaActive || apiParkingActive || disp0Has17;
    }

    static boolean isForwardGear(int lever) {
        // 1=P, 2=R, 3=N; 4/13=D, 5/11=S, 6/7/10/12=M, 8=E, 9=B
        return lever >= 4 && lever <= 13;
    }

    static void refreshConfig() {
        boolean safe = new File(SAFE_APP).exists() || new File(SAFE_TMP).exists();
        cfgEnabled = !safe && new File(FLAG_APP).exists();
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
                    if (pendingReq == REQ_CLOSE || pendingReq == REQ_OPEN || pendingReq == REQ_HIDE_FALLBACK) {
                        pendingReq = REQ_NONE;
                    }
                    if (ownedByUs) {
                        ownedByUs = false;
                        stillSinceMs = 0L;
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

    /** 由 vwcn-io 每 100ms 评估一次纯内存状态机，有动作则投递给 vwcn-svc 异步执行。 */
    static void tick100ms(long now) {
        boolean notifySvc = false;
        synchronized (LOCK) {
            // 1. 维护 1.2s 去抖保持窗与单次亮灯 >= 250ms 判定
            if (activeDir != 0) {
                if (curBlinkVal == activeDir && pulseOnSinceMs > 0L && (now - pulseOnSinceMs) >= MIN_SUSTAIN_MS) {
                    sustainReached = true;
                }
                if ((now - lastPulseAtMs) > HOLD_MS) {
                    resetTurnLocked();
                }
            }

            // 2. 用户手动关闭后的锁定解除：转向灯灭超 1.2s 后进入 15s 冷却；
            //    静止超 15s 自动收起后的防抖锁：转向灯灭超 1.2s 或车辆重新起步（>= 1 km/h）后解除
            if (manualDismissLock && activeDir == 0) {
                manualDismissLock = false;
                cooldownUntilMs = now + MANUAL_DISMISS_COOL_MS;
                Log.log("turn360: turn signal off -> manualDismissLock cleared, 15s cooldown");
            }
            if (stillDismissLock && (activeDir == 0 || (!Float.isNaN(curSpeed) && curSpeed >= STILL_SPEED))) {
                stillDismissLock = false;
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

            // 4. 若当前由本模块持有 360：跟踪手动关闭与自动退出条件
            if (ownedByUs) {
                if (nativeOn) {
                    seenParkingActiveAfterOpen = true;
                }
                // R 挡或原厂自动泊车(PLA)最高优先级保护：立即放手绝不关闭
                if (curLever == 2 || plaActive) {
                    ownedByUs = false;
                    stillSinceMs = 0L;
                    Log.log("turn360: " + (curLever == 2 ? "R gear" : "PLA") + " active -> releasing ownership without close");
                } else if (seenParkingActiveAfterOpen && !nativeOn && (now - openedAtMs) >= OPEN_GRACE_MS) {
                    // 原厂泊车已被用户手动关闭（按 [X] 或实体 [P]）
                    ownedByUs = false;
                    stillSinceMs = 0L;
                    manualDismissLock = true;
                    Log.log("turn360: user manually dismissed 360 -> manualDismissLock engaged");
                } else {
                    // 静止 < 1 km/h 堵车防常亮计时
                    if (!Float.isNaN(curSpeed) && curSpeed < STILL_SPEED) {
                        if (stillSinceMs == 0L) stillSinceMs = now;
                    } else {
                        stillSinceMs = 0L;
                    }

                    String exitReason = null;
                    if (!cfgEnabled || trippedThisBoot) {
                        exitReason = "disabled";
                    } else if (activeDir == 0) {
                        exitReason = "turn-off-1.2s";
                    } else if (!Float.isNaN(curSpeed) && curSpeed >= EXIT_HIGH_SPEED) {
                        exitReason = "speed>=20";
                    } else if (speedToHigh) {
                        exitReason = "speedToHigh";
                    } else if (stillSinceMs > 0L && (now - stillSinceMs) >= STILL_EXIT_MS) {
                        exitReason = "still>15s";
                    }

                    if (exitReason != null) {
                        ownedByUs = false;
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
                }
            } else {
                // 5. 未持有 360 时评估拉起条件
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
                    openedAtMs = now;
                    closeGuardActive = false;
                    closeFallbackTried = false;
                    stillSinceMs = 0L;
                    seenParkingActiveAfterOpen = false;
                    pendingReq = REQ_OPEN;
                    pendingReason = (activeDir == 1 ? "left" : "right") + " spd=" + ((int) curSpeed)
                        + " lv=" + curLever + " cpDisp0=" + (disp0Has59 ? 1 : 0);
                    notifySvc = true;
                } else if (cfgEnabled && turnConfirmed && !trippedThisBoot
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
            }
        }
        if (notifySvc) {
            ServiceWorker.notifyNow();
        }
    }

    /** 由 vwcn-svc 周期调用（开机 >= 9s 后）：管理 DSI 订阅、轮询 ASL 泊车态并执行挂起动作。 */
    static void pollService(long now) {
        if (!unavailable && !subscribed) {
            if (lastSubTryMs == 0L || (now - lastSubTryMs) >= 5000L) {
                lastSubTryMs = now;
                subscribe();
            }
        }
        if (cfgEnabled) {
            // 确保共享 Display 0 监听器已安装（即使仪表未 hold CarPlay）
            Rebind.ensureDsiWatcher();
        }
        // 当处于持有态或开启联动时，每 500ms 查询一次 isParkingActivated() 精准同步原厂泊车态
        if ((ownedByUs || cfgEnabled) && (now - lastApiPollMs) >= 500L) {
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
                    cooldownUntilMs = MonoTick.nowMs() + NORMAL_COOL_MS;
                }
            }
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
                mDsiClear = mc;
                dsiListener = lsn;
                dsiAttrs = a;
                bindDsiSetters(sc);
                subscribed = true;
                Log.log("turn360: subscribed " + svcNames[k] + " (" + n + " attrs, pdcPlaSetter="
                    + (mSetPdcPla != null && ctorPdcPla != null) + ", vpsSetter=" + (mSetVpsState != null)
                    + ", enabled=" + cfgEnabled + ")");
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

    static void unsubscribe() {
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

    /** 绑定 DSICarParkingSystem 激活通道（与 Dump5_lsd.jxe ASLPLATarget.activatePDC / deactivateParking 完全一致）。 */
    private static void bindDsiSetters(Class sc) {
        if (sc == null) return;
        try {
            mSetVpsState = Reflect.findPublicMethod(sc, "setVPSSystemState", new Class[] { Boolean.TYPE });
        } catch (Throwable ig) {}
        try {
            Method[] ms = sc.getMethods();
            for (int i = 0; i < ms.length; i++) {
                if ("setPDCPLASystemState".equals(ms[i].getName())) {
                    Class[] pt = ms[i].getParameterTypes();
                    if (pt != null && pt.length == 1) {
                        Constructor ct = pt[0].getConstructor(
                            new Class[] { Boolean.TYPE, Boolean.TYPE, Integer.TYPE });
                        if (ct != null) {
                            mSetPdcPla = ms[i];
                            ctorPdcPla = ct;
                            break;
                        }
                    }
                }
            }
        } catch (Throwable t) {
            Log.log("turn360: bind setPDCPLASystemState err: " + t);
        }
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
                    else if ("updateParkingPopupContent".equals(name)) popupActive = false;
                    else if ("updatePDCPLASystemState".equals(name)) { pdcActive = false; plaActive = false; }
                } else {
                    if ("updateParkingSystemViewOptions".equals(name) && args[0] != null) {
                        Object vo = args[0];
                        int vpsSt = Reflect.readViewOptState(vo, "vpsSystemState");
                        int pdcPlaSt = Reflect.readViewOptState(vo, "pdcPLASystemState");
                        int pdcSysSt = Reflect.readViewOptState(vo, "pdcSystemState");
                        // CarViewOption: 0=未配备, 1=已配备但当前暂不可访问(如车速偏高/泊车活跃), 2=已配备且可访问
                        pdcAvailable = (pdcPlaSt >= 1 || pdcSysSt >= 1);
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
                    } else if ("updateParkingPopupContent".equals(name)) {
                        Object c = args[0];
                        if (c == null) {
                            popupActive = false;
                        } else if (c instanceof Number) {
                            popupActive = ((Number) c).intValue() > 0;
                        } else if (c instanceof Boolean) {
                            popupActive = ((Boolean) c).booleanValue();
                        } else {
                            // org.dsi.ifc.carparkingsystem.DisplayContent: 退出泊车后各字段归 0 但对象仍非 null，
                            // 绝不可把非 null 误判为 true！仅当明确读到任一内容整型字段 > 0 时才判活跃，否则 Fail-Safe 置 false。
                            boolean activeNow = false;
                            StringBuffer pdiag = popupContentLogged ? null : new StringBuffer("turn360: DisplayContent");
                            try {
                                Field[] fs = c.getClass().getFields();
                                for (int i = 0; i < fs.length; i++) {
                                    if (Modifier.isStatic(fs[i].getModifiers())) continue;
                                    Object fv = null;
                                    try { fv = fs[i].get(c); } catch (Throwable ig) {}
                                    if (pdiag != null) pdiag.append(' ').append(fs[i].getName()).append('=').append(fv);
                                    if (fv instanceof Number && ((Number) fv).intValue() > 0) {
                                        activeNow = true;
                                    } else if (fv instanceof Boolean && ((Boolean) fv).booleanValue()) {
                                        activeNow = true;
                                    }
                                }
                            } catch (Throwable ig) {}
                            popupActive = activeNow;
                            if (pdiag != null) {
                                popupContentLogged = true;
                                Log.log(pdiag.toString() + " -> popupActive=" + popupActive);
                            }
                        }
                    } else if ("updateVPSVideoInfo".equals(name) && args[0] != null) {
                        Object info = args[0];
                        if (!videoFieldsBound) bindVideoInfoFields(info);
                        speedToHigh = readBoolField(fViSpeedHigh, info, speedToHigh);
                        extMirrorFolded = readBoolField(fViMirrorFolded, info, extMirrorFolded);
                        trunkOpen = readBoolField(fViTrunkOpen, info, trunkOpen);
                    }
                }
            }
        } catch (Throwable ig) {}
        return Reflect.defaultReturn(method);
    }
}
