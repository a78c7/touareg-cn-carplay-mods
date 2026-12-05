package vwcn;

import de.vw.mib.asl.framework.api.dsiproxy.DSIProxy;
import de.vw.mib.asl.framework.api.dsiproxy.DSIProxyFactory;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import org.dsi.ifc.base.DSIListener;

/**
 * 途锐 MH2p 实车媒体元数据与专辑封面桥接器（纯 Java 1.4 / class 48.0，全反射零新桩类）。
 *
 * 根治冷启动时序与重连连发问题：
 *   - MH2p 开机 16s 时 DSICarplay 后端尚未随手机连接就绪，过早订阅会挂在失效实例上收不到回调；
 *   - 现与 Dash.java / clusterd / cl_wired 同步绑定 CarPlay/HMI 生命周期：
 *       1) 首次订阅通过 DSIProxy.getService 获取服务句柄并全量订阅（含 ATTR_DEVICEINFO）；
 *          后续刷新直接复用缓存句柄，仅对媒体属性做无 clearNotification 的幂等 setNotification，
 *          避免重复 getService / clearNotification 扰动 DSICarplay 会话；仅调用抛异常时回退全量重订；
 *       2) 自愈看门狗与 dev-switch 4s 冷却防抖均基于单调 1s tick 计数（抗 1970->GPS 授时跳变），
 *          并对 DeviceInfo 字段渐进补齐（仅 0->1）免误清缓存、脱敏打印变动摘要；
 *       3) 将实时歌词(title)、歌名·歌手(artist)、专辑(album)、进度(ms)、总时长(ms) 与
 *          专辑封面路径(/ramdisks/sys/si/carplay_cover_art_*.jpg) 单次 UTF-8 写入 /tmp/media.state。
 */
public final class MediaBridge implements Runnable {
    static volatile boolean stop;

    private static final String STATE_PATH = "/tmp/media.state";
    private static final String CP_ACTIVE_PATH = "/tmp/cluster_cp_active";
    private static final String WIRED_SESSION_PATH = "/tmp/cl_wired_session";
    private static final int CP_CLEAR_GRACE_TICKS = 15; // 15 次 1s 循环（不依赖墙上时钟，抗 GPS 校时跳变）
    private static final int DEV_SWITCH_COOLDOWN_TICKS = 4; // dev-switch 最小刷新冷却间隔（4 秒，防重连连发）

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
    private static int seq;
    private static long lastFlushMs;
    private static long lastFlushedPos = -1L;
    private static volatile long lastAnyCbMs;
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
            if ("equals".equals(name)) {
                return (args != null && args.length == 1 && proxy == args[0]) ? Boolean.TRUE : Boolean.FALSE;
            }
            if ("hashCode".equals(name)) return new Integer(System.identityHashCode(proxy));
            if ("toString".equals(name)) return "vwcn.MediaBridge$" + tag;
            cbCount++;
            totalCbCount++;
            lastAnyCbMs = System.currentTimeMillis();
            if (!firstCbLogged) {
                firstCbLogged = true;
                Log.log("mediabridge: first cb [" + tag + "] " + name);
            }
            boolean gotReal = false;
            try {
                gotReal = onCallback(tag, name, args);
            } catch (Throwable t) {
                // never throw back into DSI dispatcher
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
            Class rt = method.getReturnType();
            if (rt == Boolean.TYPE) return Boolean.FALSE;
            if (rt == Integer.TYPE) return new Integer(0);
            if (rt == Long.TYPE) return new Long(0L);
            return null;
        }

        void resubscribe(DSIProxy proxy, String reason, boolean quiet) {
            if (missing || proxy == null) return;
            // 优先复用缓存 svcObj：绝不调 proxy.getService()、绝不调 clearNotification()，
            // 仅对媒体属性（mediaOnlyAttrs，不含 ATTR_DEVICEINFO）做幂等 setNotification 温和拉取快照（#19/#32）。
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
                        int id = -1;
                        try {
                            id = svcCls.getField(attrNames[i]).getInt(null);
                        } catch (Throwable ig) {
                            id = fallbackAttrs[i];
                        }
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
                Class[] sig = new Class[] { int[].class, DSIListener.class };
                if (mSet == null) mSet = svcCls.getMethod("setNotification", sig);
                if (mClear == null) mClear = svcCls.getMethod("clearNotification", sig);
                if (listener == null) {
                    ClassLoader cl = lstCls.getClassLoader();
                    if (cl == null) cl = Thread.currentThread().getContextClassLoader();
                    if (cl == null) cl = ClassLoader.getSystemClassLoader();
                    listener = (DSIListener) Proxy.newProxyInstance(cl, new Class[] { lstCls }, this);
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

    private Slot[] slots;

    public static void start() {
        Thread t = new Thread(new MediaBridge(), "vwcn-mediabridge");
        t.setDaemon(true);
        t.start();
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

    private static Object readMember(Object obj, String fieldName) {
        if (obj == null) return null;
        Class cls = obj.getClass();
        try {
            return cls.getField(fieldName).get(obj);
        } catch (Throwable ig) {}
        try {
            String getter = "get" + Character.toUpperCase(fieldName.charAt(0)) + fieldName.substring(1);
            Method m = cls.getMethod(getter, new Class[0]);
            return m.invoke(obj, new Object[0]);
        } catch (Throwable ig) {}
        return null;
    }

    private static String readStr(Object obj, String fieldName, int maxLen) {
        Object v = readMember(obj, fieldName);
        return (v instanceof String) ? cleanLine((String) v, maxLen) : "";
    }

    private static long readLong(Object obj, String fieldName, long defVal) {
        Object v = readMember(obj, fieldName);
        return (v instanceof Number) ? ((Number) v).longValue() : defVal;
    }

    private static int readInt(Object obj, String fieldName, int defVal) {
        Object v = readMember(obj, fieldName);
        return (v instanceof Number) ? ((Number) v).intValue() : defVal;
    }

    private static String readAnyStr(Object obj, String fieldName, int maxLen) {
        Object v = readMember(obj, fieldName);
        return (v != null) ? cleanLine(String.valueOf(v), maxLen) : "";
    }

    /** 优先读取 clusterd 写入的 /tmp/cluster_cp_active，彻底与 gles60_mode 独立仪表占位解耦（Issue #32）；
     *  若文件不存在（兼容旧版 clusterd），回退 Rebind.hold / Rebind.streamHold 判断。 */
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
                if (fis != null) {
                    try { fis.close(); } catch (Throwable ig) {}
                }
            }
        }
        return (Rebind.hold != null || Rebind.streamHold != null);
    }

    /** 读取 cl_wired.c 在 IdentificationAccepted 时写入的递增会话令牌（感知单屏有线 CarPlay / HiCar 盒子接入，Issue #32）。 */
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
            if (fis != null) {
                try { fis.close(); } catch (Throwable ig) {}
            }
        }
    }

    private static boolean canClaimSource(String tag, boolean hasContent, boolean isPlaying) {
        if (activeSource.length() == 0 || activeSource.equals(tag)) return true;
        if (isPlaying) return true;
        if (!playing && hasContent) return true;
        return false;
    }

    static void pauseSource(String tag) {
        synchronized (LOCK) {
            if (!tag.equals(activeSource) || !playing) return;
            playing = false;
            seq++;
            flushStateLocked();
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

    static void clearSource(String tag) {
        synchronized (LOCK) {
            if (!tag.equals(activeSource)) return;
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
            lastFlushedPos = -1L;
            seq++;
            flushStateLocked();
        }
    }

    private static void resetCpSessionLocked() {
        lastCpSessionSig = "";
        lastCpSid = "";
        lastCpOsb = "";
        lastCpApv = "";
        lastCpLang = "";
    }

    /** 脱敏对比单个 DeviceInfo 字段变化（严禁输出字段明文）：
     *  仅 0->1 为首次补齐（返回 false）；1->0 或 1->1* 为已有非空字段变更（返回 true）。 */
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

        boolean needFlush = false;
        boolean gotRealMedia = false;
        synchronized (LOCK) {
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
                        }
                        lastFlushedPos = -1L;
                        seq++;
                        needFlush = true;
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
                            activeSource = tag;
                            if (switched) {
                                appName = "";
                                if (coverPath.length() > 0) {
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
                            seq++;
                            needFlush = true;
                            if (hasAny && trackLogCount < 8) {
                                String tkey = tag + "|" + t + "|" + ar;
                                if (!tkey.equals(lastLoggedTrackKey)) {
                                    lastLoggedTrackKey = tkey;
                                    trackLogCount++;
                                    Log.log("mediabridge: track [" + tag + "] title=" + t + " artist=" + ar + " dur=" + d);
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
                        seq++;
                        needFlush = true;
                    }
                } else {
                    int st = readInt(pi, "status", 0);
                    String app = readStr(pi, "playbackApp", 80);
                    boolean isPl = (st == 1);
                    if (isPl || app.length() > 0) gotRealMedia = true;
                    if (canClaimSource(tag, app.length() > 0, isPl)) {
                        if (isPl || tag.equals(activeSource) || app.length() > 0) {
                            boolean switched = !tag.equals(activeSource);
                            activeSource = tag;
                            if (switched) {
                                title = "";
                                artist = "";
                                album = "";
                                durMs = 0L;
                                posMs = 0L;
                                lastFlushedPos = -1L;
                                if (coverPath.length() > 0) {
                                    coverPath = "";
                                    coverSeq++;
                                }
                            }
                            playing = isPl;
                            if (app.length() > 0) appName = app;
                            if (isPl && (title.length() > 0 || coverPath.length() > 0)) active = true;
                            else if (st == 0 && title.length() == 0 && coverPath.length() == 0) active = false;
                            seq++;
                            needFlush = true;
                        }
                    }
                }
            } else if ("updatePlayposition".equals(method) || "updatePlayPosition".equals(method)) {
                if (valid != 1 || !(args[0] instanceof Number)) return false;
                if (activeSource.length() > 0 && !tag.equals(activeSource)) return false;
                long p = ((Number) args[0]).longValue();
                if (p < 0L) p = 0L;
                long now = System.currentTimeMillis();
                if (tag.equals(activeSource) && (title.length() > 0 || coverPath.length() > 0)) {
                    active = true;
                    if (p > 0L) gotRealMedia = true;
                }
                posMs = p;
                if (lastFlushedPos < 0L || p < lastFlushedPos || (p - lastFlushedPos) >= 350L || (now - lastFlushMs) >= 420L) {
                    seq++;
                    needFlush = true;
                }
            } else if ("updateCoverArtUrl".equals(method)) {
                Object rl = args[0];
                if (valid != 1 || rl == null) {
                    if (tag.equals(activeSource) && coverPath.length() > 0) {
                        coverPath = "";
                        coverSeq++;
                        seq++;
                        needFlush = true;
                    }
                } else {
                    String u = readStr(rl, "url", 240);
                    if (u.startsWith("file://")) u = u.substring(7);
                    boolean ok = (u.length() > 1 && u.charAt(0) == '/');
                    if (ok) gotRealMedia = true;
                    if (canClaimSource(tag, ok, false) && (ok || tag.equals(activeSource))) {
                        String prevCover = coverPath;
                        activeSource = tag;
                        coverPath = ok ? u : "";
                        coverSeq++;
                        if (ok) active = true;
                        seq++;
                        needFlush = true;
                        if (ok && !u.equals(prevCover) && coverLogCount < 5) {
                            coverLogCount++;
                            Log.log("mediabridge: cover [" + tag + "] path=" + u + " cseq=" + coverSeq);
                        }
                    }
                }
            } else if ("updateDeviceInfo".equals(method) && "carplay".equals(tag)) {
                Object di = args[0];
                if (valid != 1 || di == null) {
                    if (lastCpSessionSig.length() > 0) {
                        resetCpSessionLocked();
                        if ("carplay".equals(activeSource) && playing) {
                            playing = false;
                            seq++;
                            needFlush = true;
                        }
                    }
                } else {
                    String sid = readAnyStr(di, "sessionID", 64);
                    String osb = readAnyStr(di, "osBuildVersion", 48);
                    String apv = readAnyStr(di, "airplayVersion", 48);
                    String lang = readAnyStr(di, "deviceLanguage", 32);
                    // 严格忽略冷启初始空 DeviceInfo（严禁回退 String.valueOf(di)，杜绝单机冷启误判 dev-switch，#19）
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
                                    lastFlushedPos = -1L;
                                    seq++;
                                    needFlush = true;
                                }
                                cpSwitchMediaSeq = cpMediaSeq;
                                cpDeviceSwitched = true;
                                cpReconnectPending = true;
                                Log.log("mediabridge: carplay device/session switched (" + diff.toString() + ") -> cleared cache & refreshing");
                            } else {
                                // 仅此前为空的字段首次补齐（0->1）且已有非空字段均未变：不清空有效媒体缓存、不误触发 dev-switch
                                Log.log("mediabridge: carplay device info-filled (" + diff.toString() + ")");
                            }
                        }
                    }
                }
            }

            if (gotRealMedia && "carplay".equals(tag)) {
                cpMediaSeq++;
            }

            if (needFlush) {
                flushStateLocked();
            }
        }
        return gotRealMedia;
    }

    private static void flushStateLocked() {
        FileOutputStream fos = null;
        try {
            StringBuffer sb = new StringBuffer(512);
            sb.append("active=").append(active ? 1 : 0).append('\n');
            sb.append("playing=").append(playing ? 1 : 0).append('\n');
            sb.append("source=").append(activeSource).append('\n');
            sb.append("app=").append(appName).append('\n');
            sb.append("title=").append(title).append('\n');
            sb.append("artist=").append(artist).append('\n');
            sb.append("album=").append(album).append('\n');
            sb.append("pos=").append(posMs).append('\n');
            sb.append("dur=").append(durMs).append('\n');
            sb.append("cover=").append(coverPath).append('\n');
            sb.append("cseq=").append(coverSeq).append('\n');
            sb.append("seq=").append(seq).append('\n');
            sb.append("END=1\n");
            byte[] data = sb.toString().getBytes("UTF-8");
            fos = new FileOutputStream(STATE_PATH, false);
            fos.write(data);
            fos.flush();
            lastFlushMs = System.currentTimeMillis();
            lastFlushedPos = posMs;
            if (!firstWriteLogged) {
                firstWriteLogged = true;
                Log.log("mediabridge: wrote " + STATE_PATH + " (" + data.length + " B, active=" + (active ? 1 : 0) + " cover=" + coverPath + ")");
            }
        } catch (Throwable t) {
            if (!writeErrLogged) {
                writeErrLogged = true;
                Log.log("mediabridge: write err: " + t);
            }
        } finally {
            if (fos != null) {
                try { fos.close(); } catch (Throwable ig) {}
            }
        }
    }

    public void run() {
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
        try {
            // 等待车机 HMI 完成主初始化（对照日志：CarPlay/Dash 均在 30s 后才就绪）
            Thread.sleep(15000L);
            boolean prevCpLive = false;
            int cpDisconnectTicks = 0;
            String lastWiredTok = readWiredSessionToken();
            int tick = 0;
            int lastCpSubTick = 0;
            int lastClSubTick = 0;
            int retryCount = 0;
            int clRetryCount = 0;

            while (!stop) {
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
                    // 单屏有线 CarPlay / HiCar 盒子接入（不开 stream 111）：立即清旧缓存与旧回调计数，清零 15s 宽限倒计时防误杀（Issue #32）
                    cpDisconnectTicks = 0;
                    cpReconnectPending = true;
                    slots[0].mediaCbCount = 0;
                    synchronized (LOCK) {
                        resetCpSessionLocked();
                        cpDeviceSwitched = false;
                    }
                    clearSource("carplay");
                    Log.log("mediabridge: wired carplay session token changed (" + wiredTok + ") -> cleared cache & refreshing");
                } else if (cpJustConnected) {
                    cpDisconnectTicks = 0;
                    cpReconnectPending = true;
                    slots[0].mediaCbCount = 0;
                    synchronized (LOCK) {
                        cpDeviceSwitched = false;
                    }
                } else if (cpJustDisconnected) {
                    // 短断宽限 15s：无线 CarPlay 偶发 3~10s 闪断重连时先暂停走字并保留歌名/封面缓存，
                    // 防止手机端音乐 App 未重推 NowPlaying 导致仪表变「未播放音乐」；超 15s 真断开再清空。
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

                // 冷却防抖期间若已收到新会话的真实媒体回调，直接销账 cpDeviceSwitched，免除多余补拉
                if (cpDeviceSwitched) {
                    synchronized (LOCK) {
                        if (cpDeviceSwitched && cpMediaSeq != cpSwitchMediaSeq) {
                            cpDeviceSwitched = false;
                        }
                    }
                }

                // 事件边界当拍严禁销账；仅从后续轮次收到新会话真实媒体回调后才结束重连等待，
                // 且断开宽限倒计时仅在 CarPlay 流恢复或单屏进入真实播放态时中止（防断开暂停收尾包打断 15s 清屏）。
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
                    // 以真实非空媒体回调 mediaCbCount 为准；同句柄重拉仅做无 clearNotification 的温和快照刷新
                    boolean needMediaPull = (slots[0].mediaCbCount == 0 && (!hasLiveMedia("carplay") || cpReconnectPending));
                    int wdTicks = (retryCount == 0) ? 8 : ((retryCount == 1) ? 15 : 30);
                    if (wiredJustConnected) {
                        synchronized (LOCK) {
                            cpDeviceSwitched = false;
                        }
                        slots[0].mediaCbCount = 0;
                        slots[0].resubscribe(proxy, "wired-connect", false);
                        lastCpSubTick = tick;
                        retryCount = 0;
                    } else if (cpJustConnected) {
                        synchronized (LOCK) {
                            cpDeviceSwitched = false;
                        }
                        slots[0].mediaCbCount = 0;
                        slots[0].resubscribe(proxy, "cp-live", false);
                        lastCpSubTick = tick;
                        retryCount = 0;
                    } else if (cpDeviceSwitched) {
                        // 距上次刷新不足 4s 时先暂挂防重连连发；满 4s 仍无新媒体回调则合并补刷 1 次（行驶中途换机满 4s 即 0 延迟响应）
                        if ((tick - lastCpSubTick) >= DEV_SWITCH_COOLDOWN_TICKS) {
                            synchronized (LOCK) {
                                cpDeviceSwitched = false;
                            }
                            cpDisconnectTicks = 0;
                            cpReconnectPending = true;
                            slots[0].mediaCbCount = 0;
                            slots[0].resubscribe(proxy, "dev-switch", false);
                            lastCpSubTick = tick;
                            retryCount = 0;
                        }
                    } else if ((cpLive || cpReconnectPending) && needMediaPull && (tick - lastCpSubTick) >= wdTicks) {
                        // 温和低频补拉：8s -> 15s -> 每 30s 静默刷新媒体属性，绝不轰炸 clearNotification
                        retryCount++;
                        slots[0].resubscribe(proxy, "watchdog#" + retryCount, retryCount > 2);
                        lastCpSubTick = tick;
                    } else if (!slots[0].subscribed && (tick - lastCpSubTick) >= 15) {
                        // 兜底：即使未走 Rebind.hold，开机满 30s 后也订阅一次
                        slots[0].resubscribe(proxy, "idle-init", false);
                        lastCpSubTick = tick;
                    } else if (!cpLive && !hasLiveMedia("carplay") && slots[0].subscribed && (tick - lastCpSubTick) >= 30) {
                        // 单屏无事件通知设备的低频 30s 静默保底刷新（不调 clearNotification，零扰动，Issue #32 Log 04）
                        slots[0].resubscribe(proxy, "idle-keep", true);
                        lastCpSubTick = tick;
                    }

                    // CarLife 通道：按需订阅并在无回调时温和自愈重试（最多 4 次，间隔 30s）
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

                Thread.sleep(1000L);
                tick++;
            }
            for (int i = 0; i < slots.length; i++) slots[i].unsubscribe();
        } catch (Throwable t) {
            Log.log("mediabridge loop err: " + t);
        }
    }
}
