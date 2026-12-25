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
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import org.dsi.ifc.base.DSIListener;

/**
 * 途锐 MH2p 实车媒体元数据与专辑封面桥接器（纯 Java 1.4 / class 48.0，0 独立线程）。
 *
 * v25.0 架构优化：
 * 1. DSI 回调线程严格零文件 I/O、零 UDP 发送：仅更新内存字段并置 dirty = true；
 * 2. vwcn-io 线程每 100ms 消费 dirty 快照，当 /dev/shmem/touareg_dash_shm 存在时通过 UdpBridge
 *    发送 M <seq> <media_kv> 单包（严格裁剪 < 1024B 且保留完整 END=1 哨兵），
 *    SHM 不存在时自动回退工作线程写 /tmp/media.state；
 * 3. 生命周期轮询由 vwcn-svc 在开机 >= 15s 后每秒驱动，所有时间判定基于 MonoTick.nowMs()。
 */
public final class MediaBridge {
    private static final String STATE_PATH = "/tmp/media.state";
    private static final String CP_ACTIVE_PATH = "/tmp/cluster_cp_active";
    private static final String WIRED_SESSION_PATH = "/tmp/cl_wired_session";
    private static final int CP_CLEAR_GRACE_TICKS = 15;
    private static final int DEV_SWITCH_COOLDOWN_TICKS = 4;
    private static final int MAX_MEDIA_PAYLOAD_BYTES = 980; // 留出 "M <seq> " 前缀余量，确保整包 < 1024B

    private static final Object LOCK = new Object();
    private static String activeSource = "";
    private static boolean active;
    private static boolean playing;
    private static String appName = "";
    private static String title = "";
    private static String artist = "";
    private static String album = "";
    private static long posMs;
    private static long durMs;
    private static String coverPath = "";
    private static int coverSeq;
    private static int trackSeq;
    private static int seq;
    private static boolean dirty;
    private static long lastFlushMono;
    private static long lastFlushedPos = -1L;
    private static volatile long lastAnyCbMono;
    private static volatile int totalCbCount;
    private static boolean firstCbLogged;
    private static boolean emptyMediaCbLogged;
    private static String lastLoggedTrackKey = "";
    private static int trackLogCount;
    private static int coverLogCount;
    private static boolean firstWriteLogged;
    private static boolean writeErrLogged;
    private static String lastCpSessionSig = "";
    private static String lastCpSid = "";
    private static String lastCpOsb = "";
    private static String lastCpApv = "";
    private static String lastCpLang = "";
    private static int cpMediaSeq;
    private static int cpSwitchMediaSeq;
    private static volatile boolean cpDeviceSwitched;
    private static volatile boolean cpReconnectPending;

    // 由 vwcn-svc 驱动的生命周期状态
    private static Slot[] slots;
    private static boolean svcInited;
    private static boolean prevCpLive;
    private static int cpDisconnectTicks;
    private static String lastWiredTok = "";
    private static int tick;
    private static int lastCpSubTick;
    private static int lastClSubTick;
    private static int retryCount;
    private static int clRetryCount;

    private MediaBridge() {}

    static final class Slot implements InvocationHandler {
        final String tag;
        final String svcName;
        final String lstName;
        final String[] attrNames;
        final int[] fallbackAttrs;
        Class svcCls;
        Class lstCls;
        Object svcObj;
        Method mSet;
        Method mClear;
        DSIListener listener;
        int[] attrs;
        int[] mediaOnlyAttrs;
        boolean missing;
        boolean subscribed;
        volatile int cbCount;
        volatile int mediaCbCount;

        Slot(String tag, String svcName, String lstName, String[] attrNames, int[] fallbackAttrs) {
            this.tag = tag;
            this.svcName = svcName;
            this.lstName = lstName;
            this.attrNames = attrNames;
            this.fallbackAttrs = fallbackAttrs;
        }

        private static boolean isMediaCallback(String name) {
            return "updateNowPlayingData".equals(name)
                || "updatePlaybackState".equals(name)
                || "updatePlayposition".equals(name)
                || "updatePlayPosition".equals(name)
                || "updateCoverArtUrl".equals(name);
        }

        public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
            String name = method.getName();
            if (Reflect.isObjectMethod(name)) {
                return Reflect.handleObjectMethod(proxy, name, args, "vwcn.MediaBridge$" + tag);
            }
            cbCount++;
            totalCbCount++;
            lastAnyCbMono = MonoTick.nowMs();
            if (!firstCbLogged) {
                firstCbLogged = true;
                Log.log("mediabridge: first cb [" + tag + "] " + name);
            }
            boolean gotReal = false;
            try {
                gotReal = onCallback(tag, name, args);
            } catch (Throwable t) {
                // 绝不反抛回 DSI 分发线程
            }
            if (gotReal) {
                mediaCbCount++;
            } else if (isMediaCallback(name) && !emptyMediaCbLogged && args != null && args.length >= 2) {
                Object vf = args[args.length - 1];
                if ((vf instanceof Number) && ((Number) vf).intValue() == 1) {
                    emptyMediaCbLogged = true;
                    Log.log("mediabridge: empty media cb [" + tag + "] " + name + " (channel alive, waiting real track)");
                }
            }
            return Reflect.defaultReturn(method);
        }

        void resubscribe(DSIProxy proxy, String reason, boolean quiet) {
            if (missing || proxy == null) return;
            if (subscribed && svcObj != null && mSet != null && listener != null
                && mediaOnlyAttrs != null && mediaOnlyAttrs.length > 0) {
                try {
                    mSet.invoke(svcObj, new Object[] { mediaOnlyAttrs, listener });
                    if (!quiet) {
                        Log.log("mediabridge: refreshed " + tag + " (" + mediaOnlyAttrs.length + " attrs, " + reason + ")");
                    }
                    return;
                } catch (Throwable rt) {
                    Log.log("mediabridge: " + tag + " refresh failed -> fallback full resubscribe (" + reason + "): " + rt);
                    unsubscribe();
                    svcObj = null;
                }
            }
            try {
                if (svcCls == null) svcCls = Class.forName(svcName);
                if (lstCls == null) lstCls = Class.forName(lstName);
                Object freshSvc = proxy.getService(null, svcCls);
                if (freshSvc == null) return;
                if (attrs == null) {
                    int[] tmp = new int[attrNames.length];
                    int[] mtmp = new int[attrNames.length];
                    int n = 0;
                    int mn = 0;
                    for (int i = 0; i < attrNames.length; i++) {
                        int id = Reflect.resolveIntConst(svcCls, attrNames[i], fallbackAttrs[i]);
                        if (id > 0) {
                            tmp[n++] = id;
                            if (!"ATTR_DEVICEINFO".equals(attrNames[i])) {
                                mtmp[mn++] = id;
                            }
                        }
                    }
                    attrs = new int[n];
                    System.arraycopy(tmp, 0, attrs, 0, n);
                    if (mn > 0) {
                        mediaOnlyAttrs = new int[mn];
                        System.arraycopy(mtmp, 0, mediaOnlyAttrs, 0, mn);
                    } else {
                        mediaOnlyAttrs = attrs;
                    }
                }
                if (attrs.length == 0) return;
                if (mSet == null) mSet = Reflect.findNotifMethod(svcCls, "setNotification");
                if (mClear == null) mClear = Reflect.findNotifMethod(svcCls, "clearNotification");
                if (mSet == null) return;
                if (listener == null) {
                    listener = (DSIListener) Reflect.newProxy(lstCls, this);
                }
                if (subscribed && svcObj != null) {
                    unsubscribe();
                }
                mSet.invoke(freshSvc, new Object[] { attrs, listener });
                svcObj = freshSvc;
                subscribed = true;
                if (!quiet) {
                    Log.log("mediabridge: subscribed " + tag + " (" + attrs.length + " attrs, " + reason + ")");
                }
            } catch (ClassNotFoundException cnf) {
                missing = true;
            } catch (Throwable t) {
                if (!quiet) Log.log("mediabridge: sub " + tag + " err (" + reason + "): " + t);
            }
        }

        void unsubscribe() {
            if (!subscribed) return;
            try {
                if (svcObj != null && listener != null && attrs != null && mClear != null) {
                    mClear.invoke(svcObj, new Object[] { attrs, listener });
                }
            } catch (Throwable ig) {}
            subscribed = false;
        }
    }

    private static String cleanLine(String s, int maxLen) {
        if (s == null) return "";
        int len = s.length();
        StringBuffer sb = new StringBuffer(len < maxLen ? len : maxLen);
        for (int i = 0; i < len && sb.length() < maxLen; i++) {
            char c = s.charAt(i);
            if (c == '\r' || c == '\n' || c == '\t') c = ' ';
            else if (c < 0x20) continue;
            sb.append(c);
        }
        return sb.toString().trim();
    }

    private static String readStr(Object obj, String fieldName, int maxLen) {
        Object v = Reflect.readMember(obj, fieldName);
        return (v instanceof String) ? cleanLine((String) v, maxLen) : "";
    }

    private static long readLong(Object obj, String fieldName, long defVal) {
        Object v = Reflect.readMember(obj, fieldName);
        return (v instanceof Number) ? ((Number) v).longValue() : defVal;
    }

    private static String readAnyStr(Object obj, String fieldName, int maxLen) {
        Object v = Reflect.readMember(obj, fieldName);
        return (v != null) ? cleanLine(String.valueOf(v), maxLen) : "";
    }

    static boolean isCarPlayStreamLive() {
        String p = CP_ACTIVE_PATH;
        try {
            String ov = System.getProperty("vwcn.cp_active.path");
            if (ov != null && ov.length() > 0) p = ov;
        } catch (Throwable ig) {}
        File f = new File(p);
        if (f.exists()) {
            FileInputStream fis = null;
            try {
                fis = new FileInputStream(f);
                int b = fis.read();
                return b == '1';
            } catch (Throwable ig) {
                return false;
            } finally {
                if (fis != null) try { fis.close(); } catch (Throwable ig) {}
            }
        }
        return ((Rebind.hold != null && !Rebind.overlayMode) || Rebind.streamHold != null);
    }

    static String readWiredSessionToken() {
        String p = WIRED_SESSION_PATH;
        try {
            String ov = System.getProperty("vwcn.wired_session.path");
            if (ov != null && ov.length() > 0) p = ov;
        } catch (Throwable ig) {}
        File f = new File(p);
        if (!f.exists()) return "";
        FileInputStream fis = null;
        try {
            fis = new FileInputStream(f);
            byte[] buf = new byte[64];
            int n = fis.read(buf);
            if (n <= 0) return "";
            return cleanLine(new String(buf, 0, n), 64);
        } catch (Throwable ig) {
            return "";
        } finally {
            if (fis != null) try { fis.close(); } catch (Throwable ig) {}
        }
    }

    private static boolean canClaimSource(String tag, boolean hasContent, boolean isPlaying) {
        if (activeSource.length() == 0 || activeSource.equals(tag)) return true;
        if (isPlaying) return true;
        if (!playing && hasContent) return true;
        return false;
    }

    static void pauseSource(String tag) {
        boolean notifyTrack = false;
        synchronized (LOCK) {
            if (!tag.equals(activeSource) || !playing) return;
            playing = false;
            if ("carplay".equals(tag)) {
                trackSeq++;
                notifyTrack = true;
            }
            seq++;
            dirty = true;
        }
        if (notifyTrack) {
            try { AudioBapBridge.onCarPlayMediaChanged(true, false, false); } catch (Throwable ig) {}
        }
    }

    static boolean hasLiveMedia(String tag) {
        synchronized (LOCK) {
            return active && tag.equals(activeSource) && (title.length() > 0 || coverPath.length() > 0);
        }
    }

    static boolean isPlayingSource(String tag) {
        synchronized (LOCK) {
            return playing && tag.equals(activeSource);
        }
    }

    private static int clampLongToInt(long v) {
        if (v <= 0L) return 0;
        if (v >= 2147483647L) return 2147483647;
        return (int) v;
    }

    /**
     * 供 AudioBapBridge 零分配读取当前 CarPlay 媒体快照。
     * out4: [title, artist, album, coverPath]
     * outTiming: [playing?1:0, posMs, durMs, trackSeq, coverSeq]
     */
    static boolean copyCarPlayState(String[] out4, int[] outTiming) {
        synchronized (LOCK) {
            boolean isCp = "carplay".equals(activeSource)
                && (active || title.length() > 0 || coverPath.length() > 0);
            if (out4 != null && out4.length >= 4) {
                if (isCp) {
                    out4[0] = title;
                    out4[1] = artist;
                    out4[2] = album;
                    out4[3] = coverPath;
                } else {
                    out4[0] = "";
                    out4[1] = "";
                    out4[2] = "";
                    out4[3] = "";
                }
            }
            if (outTiming != null && outTiming.length >= 5) {
                if (isCp) {
                    outTiming[0] = playing ? 1 : 0;
                    outTiming[1] = clampLongToInt(posMs);
                    outTiming[2] = clampLongToInt(durMs);
                } else {
                    outTiming[0] = 0;
                    outTiming[1] = 0;
                    outTiming[2] = 0;
                }
                outTiming[3] = trackSeq;
                outTiming[4] = coverSeq;
            }
            return isCp;
        }
    }

    static void clearSource(String tag) {
        boolean notifyTrack = false;
        boolean notifyCover = false;
        synchronized (LOCK) {
            if (!tag.equals(activeSource)) return;
            boolean isCp = "carplay".equals(tag);
            active = false;
            playing = false;
            appName = "";
            title = "";
            artist = "";
            album = "";
            durMs = 0L;
            posMs = 0L;
            if (coverPath.length() > 0) {
                coverPath = "";
                coverSeq++;
                if (isCp) notifyCover = true;
            }
            if (isCp) {
                trackSeq++;
                notifyTrack = true;
                notifyCover = true;
            }
            lastFlushedPos = -1L;
            seq++;
            dirty = true;
        }
        if (notifyTrack || notifyCover) {
            try { AudioBapBridge.onCarPlayMediaChanged(notifyTrack, notifyTrack, notifyCover); } catch (Throwable ig) {}
        }
    }

    private static void resetCpSessionLocked() {
        lastCpSessionSig = "";
        lastCpSid = "";
        lastCpOsb = "";
        lastCpApv = "";
        lastCpLang = "";
    }

    private static boolean appendDeviceFieldDiff(StringBuffer diff, String name, String prev, String curr) {
        if (prev.equals(curr)) return false;
        if (diff.length() > 0) diff.append(',');
        diff.append(name).append(':');
        if (prev.length() == 0) {
            diff.append("0->1");
            return false;
        }
        if (curr.length() == 0) {
            diff.append("1->0");
            return true;
        }
        diff.append("1->1*");
        return true;
    }

    static boolean onCallback(String tag, String method, Object[] args) {
        if (args == null || args.length < 2) return false;
        int valid = (args[args.length - 1] instanceof Number)
            ? ((Number) args[args.length - 1]).intValue() : 0;

        boolean gotRealMedia = false;
        boolean notifyTrack = false;
        boolean notifyPos = false;
        boolean notifyCover = false;
        boolean isCpTag = "carplay".equals(tag);
        synchronized (LOCK) {
            boolean wasCpActive = "carplay".equals(activeSource);
            if ("updateNowPlayingData".equals(method)) {
                Object td = args[0];
                if (valid != 1 || td == null) {
                    if (tag.equals(activeSource)) {
                        active = false;
                        playing = false;
                        title = "";
                        artist = "";
                        album = "";
                        durMs = 0L;
                        posMs = 0L;
                        if (coverPath.length() > 0) {
                            coverPath = "";
                            coverSeq++;
                            if (isCpTag) notifyCover = true;
                        }
                        if (isCpTag) {
                            trackSeq++;
                            notifyTrack = true;
                            notifyPos = true;
                        }
                        lastFlushedPos = -1L;
                        seq++;
                        dirty = true;
                    }
                } else {
                    String t = readStr(td, "title", 200);
                    String ar = readStr(td, "artist", 180);
                    String al = readStr(td, "album", 160);
                    long d = readLong(td, "duration", 0L);
                    if (d < 0L) d = 0L;
                    boolean hasAny = (t.length() > 0 || ar.length() > 0 || al.length() > 0);
                    if (hasAny) gotRealMedia = true;
                    if (canClaimSource(tag, hasAny, false)) {
                        boolean switched = !tag.equals(activeSource);
                        if (hasAny || tag.equals(activeSource)) {
                            long prevDur = durMs;
                            boolean hadCover = coverPath.length() > 0;
                            activeSource = tag;
                            if (switched) {
                                appName = "";
                                if (hadCover) {
                                    coverPath = "";
                                    coverSeq++;
                                }
                                posMs = 0L;
                                lastFlushedPos = -1L;
                            }
                            title = t;
                            artist = ar;
                            album = al;
                            durMs = d;
                            active = (hasAny || coverPath.length() > 0);
                            if (isCpTag) {
                                trackSeq++;
                                notifyTrack = true;
                                if (switched || d != prevDur) notifyPos = true;
                                if (switched && hadCover) notifyCover = true;
                            } else if (wasCpActive && switched) {
                                trackSeq++;
                                notifyTrack = true;
                                notifyPos = true;
                                notifyCover = true;
                            }
                            seq++;
                            dirty = true;
                            if (hasAny && trackLogCount < 8) {
                                String tkey = tag + "|" + t + "|" + ar;
                                if (!tkey.equals(lastLoggedTrackKey)) {
                                    lastLoggedTrackKey = tkey;
                                    trackLogCount++;
                                    // Keep the media payload local. Even a short excerpt identifies a track.
                                    Log.log("mediabridge: track changed [" + tag + "] count=" + trackLogCount);
                                }
                            }
                        }
                    }
                }
            } else if ("updatePlaybackState".equals(method)) {
                Object pi = args[0];
                if (valid != 1 || pi == null) {
                    if (tag.equals(activeSource)) {
                        playing = false;
                        if (isCpTag) {
                            trackSeq++;
                            notifyTrack = true;
                        }
                        seq++;
                        dirty = true;
                    }
                } else {
                    int st = Reflect.readInt(pi, "status", 0);
                    String app = readStr(pi, "playbackApp", 80);
                    boolean isPl = (st == 1);
                    if (isPl || app.length() > 0) gotRealMedia = true;
                    if (canClaimSource(tag, app.length() > 0, isPl)) {
                        if (isPl || tag.equals(activeSource) || app.length() > 0) {
                            boolean switched = !tag.equals(activeSource);
                            boolean hadCover = coverPath.length() > 0;
                            activeSource = tag;
                            if (switched) {
                                title = "";
                                artist = "";
                                album = "";
                                durMs = 0L;
                                posMs = 0L;
                                lastFlushedPos = -1L;
                                if (hadCover) {
                                    coverPath = "";
                                    coverSeq++;
                                }
                            }
                            playing = isPl;
                            if (app.length() > 0) appName = app;
                            if (isPl && (title.length() > 0 || coverPath.length() > 0)) active = true;
                            else if (st == 0 && title.length() == 0 && coverPath.length() == 0) active = false;
                            if (isCpTag) {
                                trackSeq++;
                                notifyTrack = true;
                                if (switched) notifyPos = true;
                                if (switched && hadCover) notifyCover = true;
                            } else if (wasCpActive && switched) {
                                trackSeq++;
                                notifyTrack = true;
                                notifyPos = true;
                                notifyCover = true;
                            }
                            seq++;
                            dirty = true;
                        }
                    }
                }
            } else if ("updatePlayposition".equals(method) || "updatePlayPosition".equals(method)) {
                if (valid != 1 || !(args[0] instanceof Number)) return false;
                if (activeSource.length() > 0 && !tag.equals(activeSource)) return false;
                long p = ((Number) args[0]).longValue();
                if (p < 0L) p = 0L;
                long nowMono = MonoTick.nowMs();
                if (tag.equals(activeSource) && (title.length() > 0 || coverPath.length() > 0)) {
                    active = true;
                    if (p > 0L) gotRealMedia = true;
                }
                long prevPos = posMs;
                posMs = p;
                if (isCpTag && (p / 1000L) != (prevPos / 1000L)) {
                    notifyPos = true;
                }
                if (lastFlushedPos < 0L || p < lastFlushedPos || (p - lastFlushedPos) >= 350L
                    || (nowMono - lastFlushMono) >= 400L) {
                    seq++;
                    dirty = true;
                }
            } else if ("updateCoverArtUrl".equals(method)) {
                Object rl = args[0];
                if (valid != 1 || rl == null) {
                    if (tag.equals(activeSource) && coverPath.length() > 0) {
                        coverPath = "";
                        coverSeq++;
                        if (isCpTag) notifyCover = true;
                        seq++;
                        dirty = true;
                    }
                } else {
                    String u = readStr(rl, "url", 240);
                    if (u.startsWith("file://")) u = u.substring(7);
                    boolean ok = (u.length() > 1 && u.charAt(0) == '/');
                    if (ok) gotRealMedia = true;
                    if (canClaimSource(tag, ok, false) && (ok || tag.equals(activeSource))) {
                        boolean switched = !tag.equals(activeSource);
                        String prevCover = coverPath;
                        activeSource = tag;
                        coverPath = ok ? u : "";
                        coverSeq++;
                        if (ok) active = true;
                        if (isCpTag) {
                            notifyCover = true;
                            if (switched) {
                                trackSeq++;
                                notifyTrack = true;
                            }
                        } else if (wasCpActive && switched) {
                            trackSeq++;
                            notifyTrack = true;
                            notifyPos = true;
                            notifyCover = true;
                        }
                        seq++;
                        dirty = true;
                        if (ok && !u.equals(prevCover) && coverLogCount < 5) {
                            coverLogCount++;
                            Log.log("mediabridge: cover changed [" + tag + "] cseq=" + coverSeq);
                        }
                    }
                }
            } else if ("updateDeviceInfo".equals(method) && isCpTag) {
                Object di = args[0];
                if (valid != 1 || di == null) {
                    if (lastCpSessionSig.length() > 0) {
                        resetCpSessionLocked();
                        if ("carplay".equals(activeSource) && playing) {
                            playing = false;
                            trackSeq++;
                            notifyTrack = true;
                            seq++;
                            dirty = true;
                        }
                    }
                } else {
                    String sid = readAnyStr(di, "sessionID", 64);
                    String osb = readAnyStr(di, "osBuildVersion", 48);
                    String apv = readAnyStr(di, "airplayVersion", 48);
                    String lang = readAnyStr(di, "deviceLanguage", 32);
                    if (sid.length() > 0 || osb.length() > 0 || apv.length() > 0) {
                        StringBuffer sb = new StringBuffer(128);
                        sb.append(sid).append('|').append(osb).append('|').append(apv).append('|').append(lang);
                        String sig = sb.toString();
                        if (lastCpSessionSig.length() == 0) {
                            lastCpSessionSig = sig;
                            lastCpSid = sid;
                            lastCpOsb = osb;
                            lastCpApv = apv;
                            lastCpLang = lang;
                        } else if (!sig.equals(lastCpSessionSig)
                            || !sid.equals(lastCpSid) || !osb.equals(lastCpOsb)
                            || !apv.equals(lastCpApv) || !lang.equals(lastCpLang)) {
                            StringBuffer diff = new StringBuffer(64);
                            boolean realSwitch = false;
                            if (appendDeviceFieldDiff(diff, "sid", lastCpSid, sid)) realSwitch = true;
                            if (appendDeviceFieldDiff(diff, "osb", lastCpOsb, osb)) realSwitch = true;
                            if (appendDeviceFieldDiff(diff, "apv", lastCpApv, apv)) realSwitch = true;
                            if (appendDeviceFieldDiff(diff, "lang", lastCpLang, lang)) realSwitch = true;
                            lastCpSessionSig = sig;
                            lastCpSid = sid;
                            lastCpOsb = osb;
                            lastCpApv = apv;
                            lastCpLang = lang;
                            if (realSwitch) {
                                if ("carplay".equals(activeSource)) {
                                    active = false;
                                    playing = false;
                                    appName = "";
                                    title = "";
                                    artist = "";
                                    album = "";
                                    durMs = 0L;
                                    posMs = 0L;
                                    if (coverPath.length() > 0) {
                                        coverPath = "";
                                        coverSeq++;
                                    }
                                    trackSeq++;
                                    notifyTrack = true;
                                    notifyPos = true;
                                    notifyCover = true;
                                    lastFlushedPos = -1L;
                                    seq++;
                                    dirty = true;
                                }
                                cpSwitchMediaSeq = cpMediaSeq;
                                cpDeviceSwitched = true;
                                cpReconnectPending = true;
                                Log.log("mediabridge: carplay device/session switched (" + diff.toString() + ") -> cleared cache & refreshing");
                            } else {
                                Log.log("mediabridge: carplay device info-filled (" + diff.toString() + ")");
                            }
                        }
                    }
                }
            }

            if (gotRealMedia && isCpTag) {
                cpMediaSeq++;
            }
        }
        if (notifyTrack || notifyPos || notifyCover) {
            try { AudioBapBridge.onCarPlayMediaChanged(notifyTrack, notifyPos, notifyCover); } catch (Throwable ig) {}
        }
        return gotRealMedia;
    }

    private static String clipUtf8(String s, int maxBytes) {
        if (s == null || s.length() == 0) return "";
        try {
            if (s.getBytes("UTF-8").length <= maxBytes) return s;
            int lo = 0, hi = s.length();
            while (lo < hi) {
                int mid = (lo + hi + 1) / 2;
                if (s.substring(0, mid).getBytes("UTF-8").length <= maxBytes) lo = mid;
                else hi = mid - 1;
            }
            return s.substring(0, lo);
        } catch (Throwable t) {
            return s.length() > maxBytes ? s.substring(0, maxBytes) : s;
        }
    }

    private static String buildMediaPayload(boolean act, boolean play, String src, String app,
                                            String t, String ar, String al, long pos, long dur,
                                            String cov, int cseq, int curSeq, boolean fitUdp) {
        if (fitUdp) {
            // 优先保证 END=1 与基础字段完整，按需收缩长文本确保 UTF-8 整包 < 1024B
            al = clipUtf8(al, 120);
            ar = clipUtf8(ar, 160);
            t = clipUtf8(t, 220);
            app = clipUtf8(app, 64);
        }
        StringBuffer sb = new StringBuffer(512);
        sb.append("active=").append(act ? 1 : 0).append('\n');
        sb.append("playing=").append(play ? 1 : 0).append('\n');
        sb.append("source=").append(src).append('\n');
        sb.append("app=").append(app).append('\n');
        sb.append("title=").append(t).append('\n');
        sb.append("artist=").append(ar).append('\n');
        sb.append("album=").append(al).append('\n');
        sb.append("pos=").append(pos).append('\n');
        sb.append("dur=").append(dur).append('\n');
        sb.append("cover=").append(cov).append('\n');
        sb.append("cseq=").append(cseq).append('\n');
        sb.append("seq=").append(curSeq).append('\n');
        sb.append("END=1\n");
        String out = sb.toString();
        if (fitUdp) {
            try {
                if (out.getBytes("UTF-8").length > MAX_MEDIA_PAYLOAD_BYTES) {
                    // 极端长封面路径+全中文场景二次收紧，绝不截断末尾 END=1\n
                    return buildMediaPayload(act, play, src, clipUtf8(app, 32),
                        clipUtf8(t, 120), clipUtf8(ar, 90), clipUtf8(al, 48),
                        pos, dur, cov, cseq, curSeq, false);
                }
            } catch (Throwable ig) {}
        }
        return out;
    }

    /** 由 vwcn-io 线程每 100ms 调用：锁外发送 UDP M 包（或回退写 /tmp/media.state），零阻塞 DSI 回调。 */
    static void flushIfDirty(long nowMono) {
        boolean act, play;
        String src, app, t, ar, al, cov;
        long pos, dur;
        int cseq, curSeq;
        synchronized (LOCK) {
            if (!dirty) return;
            dirty = false;
            act = active;
            play = playing;
            src = activeSource;
            app = appName;
            t = title;
            ar = artist;
            al = album;
            pos = posMs;
            dur = durMs;
            cov = coverPath;
            cseq = coverSeq;
            curSeq = seq;
            lastFlushMono = nowMono;
            lastFlushedPos = pos;
        }

        boolean useUdp = UdpBridge.isShmPresent();
        String payload = buildMediaPayload(act, play, src, app, t, ar, al, pos, dur, cov, cseq, curSeq, useUdp);
        boolean ok;
        if (useUdp) {
            ok = UdpBridge.sendMedia(curSeq, payload);
            if (!ok) {
                ok = UdpBridge.writeFallbackFile(STATE_PATH, payload);
            }
        } else {
            ok = UdpBridge.writeFallbackFile(STATE_PATH, payload);
        }

        if (ok && !firstWriteLogged) {
            firstWriteLogged = true;
            Log.log("mediabridge: flushed (" + (useUdp ? "udp" : STATE_PATH)
                + ", active=" + (act ? 1 : 0) + " hasCover=" + (cov.length() > 0 ? 1 : 0) + ")");
        } else if (!ok && !writeErrLogged) {
            writeErrLogged = true;
            Log.log("mediabridge: flush failed");
        }
    }

    private static void ensureSlots() {
        if (slots != null) return;
        slots = new Slot[] {
            new Slot(
                "carplay",
                "org.dsi.ifc.carplay.DSICarplay",
                "org.dsi.ifc.carplay.DSICarplayListener",
                new String[] { "ATTR_DEVICEINFO", "ATTR_NOWPLAYINGDATA", "ATTR_PLAYBACKSTATE", "ATTR_PLAYPOSITION", "ATTR_COVERARTURL" },
                new int[] { 2, 3, 4, 5, 6 }
            ),
            new Slot(
                "carlife",
                "org.dsi.ifc.carlife.DSICarlife",
                "org.dsi.ifc.carlife.DSICarlifeListener",
                new String[] { "ATTR_NOWPLAYINGDATA", "ATTR_PLAYBACKSTATE", "ATTR_PLAYPOSITION", "ATTR_COVERARTURL" },
                new int[] { 2, 3, 5, 6 }
            )
        };
    }

    /** 由 vwcn-svc 在开机 >= 15s 后每秒调用一次，推进 CarPlay / CarLife 订阅与自愈状态机。 */
    static void poll1s() {
        ensureSlots();
        if (!svcInited) {
            svcInited = true;
            lastWiredTok = readWiredSessionToken();
        }
        try {
            boolean cpLive = isCarPlayStreamLive();
            boolean cpJustConnected = (cpLive && !prevCpLive);
            boolean cpJustDisconnected = (!cpLive && prevCpLive);
            prevCpLive = cpLive;

            String wiredTok = readWiredSessionToken();
            boolean wiredJustConnected = (wiredTok.length() > 0 && !wiredTok.equals(lastWiredTok));
            if (wiredJustConnected) {
                lastWiredTok = wiredTok;
            }

            if (wiredJustConnected) {
                cpDisconnectTicks = 0;
                cpReconnectPending = true;
                slots[0].mediaCbCount = 0;
                synchronized (LOCK) {
                    resetCpSessionLocked();
                    cpDeviceSwitched = false;
                }
                clearSource("carplay");
                Log.log("mediabridge: wired carplay session changed -> cleared cache & refreshing");
            } else if (cpJustConnected) {
                cpDisconnectTicks = 0;
                cpReconnectPending = true;
                slots[0].mediaCbCount = 0;
                synchronized (LOCK) {
                    cpDeviceSwitched = false;
                }
            } else if (cpJustDisconnected) {
                cpDisconnectTicks = 1;
                cpReconnectPending = false;
                slots[0].mediaCbCount = 0;
                synchronized (LOCK) {
                    cpDeviceSwitched = false;
                }
                pauseSource("carplay");
                Log.log("mediabridge: carplay disconnected -> grace hold (15s)");
            } else if (!cpLive && cpDisconnectTicks > 0) {
                cpDisconnectTicks++;
                if (cpDisconnectTicks > CP_CLEAR_GRACE_TICKS) {
                    cpDisconnectTicks = 0;
                    clearSource("carplay");
                    Log.log("mediabridge: carplay disconnected (>15s) -> cleared state");
                }
            }

            if (cpDeviceSwitched) {
                synchronized (LOCK) {
                    if (cpDeviceSwitched && cpMediaSeq != cpSwitchMediaSeq) {
                        cpDeviceSwitched = false;
                    }
                }
            }

            if (!wiredJustConnected && !cpJustConnected && !cpJustDisconnected
                && !cpDeviceSwitched && slots[0].mediaCbCount > 0) {
                cpReconnectPending = false;
                if (cpLive || isPlayingSource("carplay")) {
                    cpDisconnectTicks = 0;
                }
            }

            DSIProxy proxy = null;
            try {
                proxy = DSIProxyFactory.getDSIProxyAPI().getDSIProxy();
            } catch (Throwable ig) {}

            if (proxy != null) {
                boolean needMediaPull = (slots[0].mediaCbCount == 0 && (!hasLiveMedia("carplay") || cpReconnectPending));
                int wdTicks = (retryCount == 0) ? 8 : ((retryCount == 1) ? 15 : 30);
                if (wiredJustConnected) {
                    synchronized (LOCK) { cpDeviceSwitched = false; }
                    slots[0].mediaCbCount = 0;
                    slots[0].resubscribe(proxy, "wired-connect", false);
                    lastCpSubTick = tick;
                    retryCount = 0;
                } else if (cpJustConnected) {
                    synchronized (LOCK) { cpDeviceSwitched = false; }
                    slots[0].mediaCbCount = 0;
                    slots[0].resubscribe(proxy, "cp-live", false);
                    lastCpSubTick = tick;
                    retryCount = 0;
                } else if (cpDeviceSwitched) {
                    if ((tick - lastCpSubTick) >= DEV_SWITCH_COOLDOWN_TICKS) {
                        synchronized (LOCK) { cpDeviceSwitched = false; }
                        cpDisconnectTicks = 0;
                        cpReconnectPending = true;
                        slots[0].mediaCbCount = 0;
                        slots[0].resubscribe(proxy, "dev-switch", false);
                        lastCpSubTick = tick;
                        retryCount = 0;
                    }
                } else if ((cpLive || cpReconnectPending) && needMediaPull && (tick - lastCpSubTick) >= wdTicks) {
                    retryCount++;
                    slots[0].resubscribe(proxy, "watchdog#" + retryCount, retryCount > 2);
                    lastCpSubTick = tick;
                } else if (!slots[0].subscribed && (tick - lastCpSubTick) >= 15) {
                    slots[0].resubscribe(proxy, "idle-init", false);
                    lastCpSubTick = tick;
                } else if (!cpLive && !hasLiveMedia("carplay") && slots[0].subscribed && (tick - lastCpSubTick) >= 30) {
                    slots[0].resubscribe(proxy, "idle-keep", true);
                    lastCpSubTick = tick;
                }

                if (!slots[1].missing && !cpLive) {
                    if (!slots[1].subscribed && (tick - lastCpSubTick) >= 2) {
                        slots[1].resubscribe(proxy, "init", false);
                        lastClSubTick = tick;
                    } else if (slots[1].subscribed && slots[1].cbCount == 0 && clRetryCount < 4 && (tick - lastClSubTick) >= 30) {
                        clRetryCount++;
                        slots[1].resubscribe(proxy, "cl-retry#" + clRetryCount, true);
                        lastClSubTick = tick;
                    }
                }
            }
            tick++;
        } catch (Throwable t) {
            Log.log("mediabridge poll err: " + t);
        }
    }

    static void shutdown() {
        if (slots != null) {
            for (int i = 0; i < slots.length; i++) {
                slots[i].unsubscribe();
            }
        }
    }
}
