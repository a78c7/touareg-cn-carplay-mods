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
 * 根治冷启动时序问题：
 *   - MH2p 开机 16s 时 DSICarplay 后端尚未随手机连接就绪，过早订阅会挂在失效实例上收不到回调；
 *   - 现与 Dash.java 同步绑定 CarPlay/HMI 生命周期：
 *       1) 监听 Rebind.hold / Rebind.streamHold 从无到有（CarPlay 连上/重连）时，强制重新获取
 *          DSIProxy 服务实例并重新 setNotification；
 *       2) 自愈看门狗：在 CarPlay 活跃或刚开机阶段，若尚未收到任何有效回调，每 5 秒自动
 *          clearNotification + 重新 getService + setNotification，直至回调流打通；
 *       3) 将实时歌词(title)、歌名·歌手(artist)、专辑(album)、进度(ms)、总时长(ms) 与
 *          专辑封面路径(/ramdisks/sys/si/carplay_cover_art_*.jpg) 单次 UTF-8 写入 /tmp/media.state。
 */
public final class MediaBridge implements Runnable {
    static volatile boolean stop;

    private static final String STATE_PATH = "/tmp/media.state";
    private static final String CP_ACTIVE_PATH = "/tmp/cluster_cp_active";
    private static final int CP_CLEAR_GRACE_TICKS = 15; // 15 次 1s 循环（不依赖墙上时钟，抗 GPS 校时跳变）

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
    private static String lastLoggedTrackKey = "";
    private static int trackLogCount;
    private static int coverLogCount;
    private static boolean firstWriteLogged;
    private static boolean writeErrLogged;
    private static String lastCpSessionSig = "";
    private static volatile boolean cpDeviceSwitched;
    private static volatile boolean cpReconnectPending;

    private static final class Slot implements InvocationHandler {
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
            if (isMediaCallback(name) && args != null && args.length >= 2) {
                Object vf = args[args.length - 1];
                if ((vf instanceof Number) && ((Number) vf).intValue() == 1) {
                    mediaCbCount++;
                }
            }
            totalCbCount++;
            lastAnyCbMs = System.currentTimeMillis();
            if (!firstCbLogged) {
                firstCbLogged = true;
                Log.log("mediabridge: first cb [" + tag + "] " + name);
            }
            try {
                onCallback(tag, name, args);
            } catch (Throwable t) {
                // never throw back into DSI dispatcher
            }
            Class rt = method.getReturnType();
            if (rt == Boolean.TYPE) return Boolean.FALSE;
            if (rt == Integer.TYPE) return new Integer(0);
            if (rt == Long.TYPE) return new Long(0L);
            return null;
        }

        void resubscribe(DSIProxy proxy, String reason, boolean quiet) {
            if (missing || proxy == null) return;
            unsubscribe();
            cbCount = 0;
            mediaCbCount = 0;
            try {
                if (svcCls == null) svcCls = Class.forName(svcName);
                if (lstCls == null) lstCls = Class.forName(lstName);
                // 每次重订强制从 DSIProxy 取最新服务句柄，绝不复用冷启动早期的失效句柄
                Object freshSvc = proxy.getService(null, svcCls);
                if (freshSvc == null) return;
                svcObj = freshSvc;
                if (attrs == null) {
                    int[] tmp = new int[attrNames.length];
                    int n = 0;
                    for (int i = 0; i < attrNames.length; i++) {
                        int id = -1;
                        try {
                            id = svcCls.getField(attrNames[i]).getInt(null);
                        } catch (Throwable ig) {
                            id = fallbackAttrs[i];
                        }
                        if (id > 0) tmp[n++] = id;
                    }
                    attrs = new int[n];
                    System.arraycopy(tmp, 0, attrs, 0, n);
                }
                if (attrs.length == 0) return;
                Class[] sig = new Class[] { int[].class, DSIListener.class };
                mSet = svcCls.getMethod("setNotification", sig);
                mClear = svcCls.getMethod("clearNotification", sig);
                ClassLoader cl = lstCls.getClassLoader();
                if (cl == null) cl = Thread.currentThread().getContextClassLoader();
                if (cl == null) cl = ClassLoader.getSystemClassLoader();
                listener = (DSIListener) Proxy.newProxyInstance(cl, new Class[] { lstCls }, this);
                mSet.invoke(svcObj, new Object[] { attrs, listener });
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
            listener = null;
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

    static void onCallback(String tag, String method, Object[] args) {
        if (args == null || args.length < 2) return;
        int valid = (args[args.length - 1] instanceof Number)
            ? ((Number) args[args.length - 1]).intValue() : 0;

        boolean needFlush = false;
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
                if (valid != 1 || !(args[0] instanceof Number)) return;
                if (activeSource.length() > 0 && !tag.equals(activeSource)) return;
                long p = ((Number) args[0]).longValue();
                if (p < 0L) p = 0L;
                long now = System.currentTimeMillis();
                if (tag.equals(activeSource) && (title.length() > 0 || coverPath.length() > 0)) {
                    active = true;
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
                        lastCpSessionSig = "";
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
                    StringBuffer sb = new StringBuffer(128);
                    sb.append(sid).append('|').append(osb).append('|').append(apv).append('|').append(lang);
                    String sig = sb.toString();
                    if (sid.length() == 0 && osb.length() == 0 && apv.length() == 0 && lang.length() == 0) {
                        sig = cleanLine(String.valueOf(di), 96);
                    }
                    if (sig.length() > 0) {
                        if (lastCpSessionSig.length() > 0 && !sig.equals(lastCpSessionSig)) {
                            lastCpSessionSig = sig;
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
                            cpDeviceSwitched = true;
                            cpReconnectPending = true;
                            Log.log("mediabridge: carplay device/session switched -> cleared cache & resubscribing");
                        } else if (lastCpSessionSig.length() == 0) {
                            lastCpSessionSig = sig;
                        }
                    }
                }
            }

            if (needFlush) {
                flushStateLocked();
            }
        }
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
            long lastSubAt = 0L;
            long lastClSubAt = 0L;
            int retryCount = 0;
            int clRetryCount = 0;

            while (!stop) {
                long now = System.currentTimeMillis();
                boolean cpLive = isCarPlayStreamLive();
                boolean cpJustConnected = (cpLive && !prevCpLive);
                boolean cpJustDisconnected = (!cpLive && prevCpLive);
                prevCpLive = cpLive;

                if (cpJustConnected) {
                    cpDisconnectTicks = 0;
                    cpReconnectPending = true;
                } else if (cpJustDisconnected) {
                    // 短断宽限 15s：无线 CarPlay 偶发 3~10s 闪断重连时先暂停走字并保留歌名/封面缓存，
                    // 防止手机端音乐 App 未重推 NowPlaying 导致仪表变「未播放音乐」；超 15s 真断开再清空。
                    cpDisconnectTicks = 1;
                    cpReconnectPending = false;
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

                if (slots[0].mediaCbCount > 0) {
                    cpReconnectPending = false;
                }

                DSIProxy proxy = null;
                try {
                    proxy = DSIProxyFactory.getDSIProxyAPI().getDSIProxy();
                } catch (Throwable ig) {}

                if (proxy != null) {
                    // 以真实媒体回调 mediaCbCount 为准，且宽限期内重连未收到新回调时不受旧缓存阻塞看门狗
                    boolean needMediaPull = (slots[0].mediaCbCount == 0 && (!hasLiveMedia("carplay") || cpReconnectPending));
                    long wdInterval = (retryCount < 4) ? 4000L : 30000L;
                    if (cpDeviceSwitched) {
                        cpDeviceSwitched = false;
                        cpDisconnectTicks = 0;
                        cpReconnectPending = true;
                        slots[0].resubscribe(proxy, "dev-switch", false);
                        lastSubAt = now;
                        retryCount = 0;
                    } else if (cpJustConnected) {
                        // CarPlay 刚连上/切入仪表（对应 30s 或重连时刻）：强制用最新服务句柄重新订阅！
                        slots[0].resubscribe(proxy, "cp-live", false);
                        lastSubAt = now;
                        retryCount = 0;
                    } else if (cpLive && needMediaPull && (now - lastSubAt) >= wdInterval) {
                        // 自愈看门狗：前 4 次每 4s 重订补拉（覆盖重连初期 4~16s 窗口），之后退避至每 30s 静默重订
                        retryCount++;
                        slots[0].resubscribe(proxy, "watchdog#" + retryCount, retryCount > 4);
                        lastSubAt = now;
                    } else if (!slots[0].subscribed && (now - lastSubAt) >= 15000L) {
                        // 兜底：即使未走 Rebind.hold，开机满 30s 后也订阅一次
                        slots[0].resubscribe(proxy, "idle-init", false);
                        lastSubAt = now;
                    }

                    // CarLife 通道：按需订阅并在无回调时温和自愈重试（最多 4 次，间隔 30s）
                    if (!slots[1].missing && !cpLive) {
                        if (!slots[1].subscribed && (now - lastSubAt) >= 2000L) {
                            slots[1].resubscribe(proxy, "init", false);
                            lastClSubAt = now;
                        } else if (slots[1].subscribed && slots[1].cbCount == 0 && clRetryCount < 4 && (now - lastClSubAt) >= 30000L) {
                            clRetryCount++;
                            slots[1].resubscribe(proxy, "cl-retry#" + clRetryCount, true);
                            lastClSubAt = now;
                        }
                    }
                }

                Thread.sleep(1000L);
            }
            for (int i = 0; i < slots.length; i++) slots[i].unsubscribe();
        } catch (Throwable t) {
            Log.log("mediabridge loop err: " + t);
        }
    }
}
