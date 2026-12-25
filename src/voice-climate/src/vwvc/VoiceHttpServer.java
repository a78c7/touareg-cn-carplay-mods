// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
package vwvc;

import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileReader;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.util.Hashtable;

/**
 * 途锐语音控车局域网 HTTP 服务（TCP 6001，Java 1.4 / IBM J9 foun11 兼容）。
 *
 * 物理网卡安全隔离策略：
 *   1. CarPlay 私有链路（无线 bcm0、有线 carplay0、本机 127.0.0.1）：
 *      iPhone 必须先经过中控屏蓝牙配对与 CarPlay 授权才能接入该链路，默认免手工口令，扫码即用；
 *      若存在 /mnt/app/eso/bin/apps/voice/require_token，则同样强制校验 ?t=...。
 *   2. 原车移动热点 bcm1、车外 Wi-Fi / 局域网（如 bcm2 连上手机热点或外部 192.168.*）：
 *      默认直接 403 拒绝；仅当配置了 /tmp/vw_voice_dev_token 或 /mnt/app/eso/bin/apps/voice/http_token
 *      且请求携带匹配口令 ?t=... 时才放行（方便开发者远程调试，绝不对路人暴露）。
 *   3. 手机上的陌生网页（见 webRequestRejectReason）：
 *      网页发出的请求与车主本人来自同一部手机，只看网卡分不出来，因此再按请求头拒绝跨站请求。
 */
final class VoiceHttpServer implements Runnable {
    static final int DEFAULT_PORT = 6001;
    private static final int MAX_BODY_BYTES = 4096;
    private static final int MAX_CONCURRENT_CLIENTS = 12;
    private static final int KEEPALIVE_IDLE_MS = 5000;
    private static final int KEEPALIVE_MAX_REQS = 100;
    private static final String REQUIRE_TOKEN_FLAG = "/mnt/app/eso/bin/apps/voice/require_token";
    private static final String PERSIST_TOKEN_PATH = "/mnt/app/eso/bin/apps/voice/http_token";
    private static final String DEV_TOKEN_PATH = "/tmp/vw_voice_dev_token";

    private final ClimateController ctrl;
    private final MdnsResponder mdns;
    private final int port;
    private volatile boolean stopFlag = false;
    private ServerSocket server = null;
    private Thread thread = null;
    private final Object clientCountLock = new Object();
    private int activeClients = 0;

    VoiceHttpServer(ClimateController ctrl, MdnsResponder mdns) {
        this(ctrl, mdns, DEFAULT_PORT);
    }

    VoiceHttpServer(ClimateController ctrl, MdnsResponder mdns, int port) {
        this.ctrl = ctrl;
        this.mdns = mdns;
        this.port = port;
    }

    synchronized void start() {
        if (thread != null) return;
        stopFlag = false;
        thread = new Thread(this, "vwvc-http");
        thread.setDaemon(true);
        thread.start();
    }

    synchronized void stop() {
        stopFlag = true;
        if (server != null) {
            try { server.close(); } catch (Throwable ignored) {}
            server = null;
        }
        if (thread != null) {
            try { thread.interrupt(); } catch (Throwable ignored) {}
            thread = null;
        }
    }

    public void run() {
        try {
            ServerSocket ss = new ServerSocket();
            ss.setReuseAddress(true);
            ss.bind(new InetSocketAddress(port), 16);
            this.server = ss;
            VoiceLog.log("VoiceHttpServer listening on *:" + ss.getLocalPort() + " (HTTP/1.1 keep-alive; IPv6 bridged by vw_homekit on QNX)");
            while (!stopFlag && !ClimateController.isBypassed()) {
                Socket sock = null;
                try {
                    sock = ss.accept();
                    dispatchSocket(sock);
                    sock = null;
                } catch (Throwable t) {
                    if (sock != null) {
                        try { sock.close(); } catch (Throwable ignored) {}
                    }
                    if (!stopFlag) {
                        VoiceLog.log("VoiceHttpServer accept err: " + t);
                        try { Thread.sleep(150L); } catch (InterruptedException ignored) {}
                    }
                }
            }
        } catch (Throwable t) {
            VoiceLog.log("VoiceHttpServer failed to bind port " + port + ": " + t);
        } finally {
            if (server != null) {
                try { server.close(); } catch (Throwable ignored) {}
                server = null;
            }
            VoiceLog.log("VoiceHttpServer stopped");
        }
    }

    private boolean isAuthorized(InetAddress peer, String givenTok) {
        if (peer == null) return false;
        String ip = peer.getHostAddress();
        boolean carplayPeer = (mdns != null)
            ? mdns.isCarPlayPeer(peer)
            : ("127.0.0.1".equals(ip) || "::1".equals(ip) || "0:0:0:0:0:0:0:1".equals(ip));
        if (carplayPeer) {
            if (!new File(REQUIRE_TOKEN_FLAG).exists()) {
                return true;
            }
            String expected = loadToken();
            return expected != null && expected.equals(givenTok);
        }
        // 非 CarPlay 网卡（例如 192.168.* / 172.20.* 热点或外部 Wi-Fi）：仅允许私有网段且必须提供有效调试口令
        if (ip == null || !(ip.startsWith("192.168.") || ip.startsWith("10.") || ip.startsWith("172."))) {
            return false;
        }
        String expected = loadToken();
        return expected != null && givenTok != null && expected.equals(givenTok);
    }

    /** 本控制页的请求都带这个头；跨站网页要带它必须先过 CORS 预检，而本服务从不应答预检。 */
    static final String PAGE_HEADER = "x-touareg-page";

    /**
     * 判断请求是否来自陌生网页。返回 null 表示放行，否则返回拒绝原因。
     *
     * 快捷指令、8080 反代和 vw_homekit 都不是网页：不带 Origin / Referer，只用 POST 控车或 GET 读取，不受影响。
     *   - Host 必须是 IP、localhost 或 .local 名字：公网域名改指向车机（DNS 重绑定）时 Host 仍是那个域名；
     *   - 浏览器跨站 POST 一定带 Origin，值与 Host 不符即拒绝；
     *   - 浏览器跨站 GET（图片、跳转）可能什么都不带，因此浏览器用 GET 控车时必须带本页专用头。
     */
    static String webRequestRejectReason(String method, String path, String host, String origin,
                                         String referer, String userAgent, boolean fromOwnPage) {
        if (host != null && !isLocalHostName(host)) return "host";
        if (origin != null && !isSameSite(origin, host)) return "origin";
        boolean opensPage = "/".equals(path) || "/index.html".equals(path) || path.startsWith("/shortcut");
        if (opensPage) return null;
        if (referer != null && referer.length() > 0 && !isSameSite(referer, host)) return "referer";
        boolean protectedGet = "/ac".equals(path) || "/ext".equals(path) || "/voice".equals(path)
            || "/probe_all_vo".equals(path) || "/probe_all_vo/".equals(path);
        if (protectedGet && !"POST".equals(method) && !fromOwnPage && userAgent != null && userAgent.startsWith("Mozilla/")) {
            return "browser-get";
        }
        return null;
    }

    private static boolean isSameSite(String url, String host) {
        if (host == null || !url.startsWith("http://")) return false;
        String rest = url.substring(7);
        int slash = rest.indexOf('/');
        return host.equals(slash >= 0 ? rest.substring(0, slash) : rest);
    }

    private static boolean isLocalHostName(String host) {
        if (host.startsWith("[")) return true; // IPv6 字面量
        int colon = host.indexOf(':');
        String name = (colon >= 0) ? host.substring(0, colon) : host;
        if (name.endsWith(".")) name = name.substring(0, name.length() - 1);
        if ("localhost".equals(name) || name.endsWith(".local")) return true;
        if (name.length() == 0) return false;
        for (int i = 0; i < name.length(); i++) {
            char ch = name.charAt(i);
            if (ch != '.' && (ch < '0' || ch > '9')) return false;
        }
        return true;
    }

    private static String loadToken() {
        String[] paths = new String[] { DEV_TOKEN_PATH, PERSIST_TOKEN_PATH };
        for (int i = 0; i < paths.length; i++) {
            File f = new File(paths[i]);
            if (!f.exists()) continue;
            BufferedReader br = null;
            try {
                br = new BufferedReader(new FileReader(f));
                String line = br.readLine();
                if (line != null && line.trim().length() >= 4) {
                    return line.trim();
                }
            } catch (Throwable ignored) {
            } finally {
                if (br != null) { try { br.close(); } catch (Throwable ignored) {} }
            }
        }
        return null;
    }

    private void dispatchSocket(final Socket sock) {
        try { sock.setTcpNoDelay(true); } catch (Throwable ignored) {}
        boolean spawned = false;
        synchronized (clientCountLock) {
            if (activeClients < MAX_CONCURRENT_CLIENTS) {
                activeClients++;
                spawned = true;
            }
        }
        if (spawned) {
            try {
                Thread t = new Thread(new Runnable() {
                    public void run() {
                        try {
                            handleClientLoop(sock, true);
                        } catch (Throwable ignored) {
                        } finally {
                            try { sock.close(); } catch (Throwable ignored) {}
                            synchronized (clientCountLock) { activeClients--; }
                        }
                    }
                }, "vwvc-http-cli");
                t.setDaemon(true);
                t.start();
            } catch (Throwable t) {
                synchronized (clientCountLock) { activeClients--; }
                try { sock.close(); } catch (Throwable ignored) {}
            }
        } else {
            // 达到并发上限时绝不在 accept() 主线程同步执行 handleClientLoop，立即回 503 并断开，避免饿死 HomeKit/Siri
            VoiceLog.log("VoiceHttpServer busy (active=" + MAX_CONCURRENT_CLIENTS + "), returning 503");
            try {
                sock.setSoTimeout(200);
                sendResponse(sock.getOutputStream(), "503 Service Unavailable",
                    "text/plain; charset=utf-8", "服务繁忙，请稍后重试", false);
                try {
                    InputStream in = sock.getInputStream();
                    int avail = in.available();
                    if (avail > 0) {
                        byte[] drain = new byte[avail > 512 ? 512 : avail];
                        in.read(drain);
                    }
                } catch (Throwable ignored) {}
                try { sock.shutdownOutput(); } catch (Throwable ignored) {}
            } catch (Throwable ignored) {
            } finally {
                try { sock.close(); } catch (Throwable ignored) {}
            }
        }
    }

    private void handleClientLoop(Socket sock, boolean allowKeepAlive) throws Exception {
        InputStream in = sock.getInputStream();
        OutputStream out = sock.getOutputStream();
        int reqCount = 0;

        while (!stopFlag && !ClimateController.isBypassed() && reqCount < KEEPALIVE_MAX_REQS) {
            sock.setSoTimeout(reqCount == 0 ? 3000 : KEEPALIVE_IDLE_MS);
            String reqLine;
            try {
                reqLine = readAsciiLine(in);
            } catch (java.net.SocketTimeoutException ste) {
                break;
            }
            if (reqLine == null || reqLine.length() == 0) break;
            reqCount++;

            // 读请求头期间收紧超时，避免半包卡住
            sock.setSoTimeout(2500);
            int contentLength = 0;
            String contentType = "";
            String connHdr = "";
            String host = null;
            String origin = null;
            String referer = null;
            String userAgent = "";
            boolean fromOwnPage = false;
            int hcnt = 0;
            while (hcnt < 40) {
                String h = readAsciiLine(in);
                if (h == null || h.length() == 0) break;
                hcnt++;
                int colon = h.indexOf(':');
                if (colon > 0) {
                    String hk = h.substring(0, colon).trim().toLowerCase();
                    String hv = h.substring(colon + 1).trim();
                    if ("content-length".equals(hk)) {
                        try { contentLength = Integer.parseInt(hv); } catch (Throwable ignored) {}
                    } else if ("content-type".equals(hk)) {
                        contentType = hv.toLowerCase();
                    } else if ("connection".equals(hk)) {
                        connHdr = hv.toLowerCase();
                    } else if ("host".equals(hk)) {
                        host = hv.toLowerCase();
                    } else if ("origin".equals(hk)) {
                        origin = hv.toLowerCase();
                    } else if ("referer".equals(hk)) {
                        referer = hv.toLowerCase();
                    } else if ("user-agent".equals(hk)) {
                        userAgent = hv;
                    } else if (PAGE_HEADER.equals(hk)) {
                        fromOwnPage = true;
                    }
                }
            }

            boolean isHttp11 = reqLine.indexOf("HTTP/1.1") > 0;
            boolean keepAlive = allowKeepAlive
                && (reqCount < KEEPALIVE_MAX_REQS)
                && (isHttp11 ? (connHdr.indexOf("close") < 0) : (connHdr.indexOf("keep-alive") >= 0));

            int sp1 = reqLine.indexOf(' ');
            int sp2 = (sp1 > 0) ? reqLine.indexOf(' ', sp1 + 1) : -1;
            if (sp1 <= 0 || sp2 <= sp1) {
                sendResponse(out, "400 Bad Request", "text/plain; charset=utf-8", "无效请求", false);
                break;
            }
            String method = reqLine.substring(0, sp1).toUpperCase();
            String target = reqLine.substring(sp1 + 1, sp2);

            // 若 POST 请求体过大，直接读完或断开以防 Keep-Alive 字节错位
            byte[] bodyBytes = null;
            if ("POST".equals(method) && contentLength > 0) {
                if (contentLength > MAX_BODY_BYTES) {
                    sendResponse(out, "413 Payload Too Large", "text/plain; charset=utf-8", "请求内容过长", false);
                    break;
                }
                bodyBytes = readExactBytes(in, contentLength);
                if (bodyBytes.length < contentLength) {
                    keepAlive = false;
                }
            }

            String path = target;
            String query = "";
            int qm = target.indexOf('?');
            if (qm >= 0) {
                path = target.substring(0, qm);
                query = target.substring(qm + 1);
            }

            if ("/ping".equals(path)) {
                sendResponse(out, "200 OK", "text/plain; charset=utf-8", "ok", keepAlive);
            } else {
                Hashtable params = parseQuery(query);
                String givenTok = (String) params.get("t");
                if (!isAuthorized(sock.getInetAddress(), givenTok)) {
                    String peerIp = (sock.getInetAddress() != null) ? sock.getInetAddress().getHostAddress() : "null";
                    String ifs = (mdns != null) ? mdns.describeCarPlayInterfaces() : "none";
                    VoiceLog.log("HTTP 403 denied peer=" + peerIp + " path=" + path + " ifs=[" + ifs + "]");
                    sendResponse(out, "403 Forbidden", "text/plain; charset=utf-8",
                        "仅允许本车 CarPlay 私有链路访问（若已开启手机热点，请改用无线 CarPlay 地址 http://10.174.189.1:6001/）", false);
                    break;
                }

                String webReject = webRequestRejectReason(method, path, host, origin, referer, userAgent, fromOwnPage);
                if (webReject != null) {
                    VoiceLog.log("HTTP 403 web request path=" + path + " reason=" + webReject);
                    sendResponse(out, "403 Forbidden", "text/plain; charset=utf-8",
                        "已拒绝其他网页发来的控车请求，请用车机控制页或快捷指令操作", false);
                    break;
                }

                if ("/".equals(path) || "/index.html".equals(path) || "/shortcuts".equals(path)) {
                    sendResponse(out, "200 OK", "text/html; charset=utf-8", buildLightTestPageHtml(), keepAlive);
                } else if ("/shortcut/check".equals(path) || "/shortcuts/check".equals(path)) {
                    serveEmbeddedShortcut(out, "/shortcuts/check_car.shortcut", "touareg_check_car.shortcut",
                        "%E6%9F%A5%E8%BD%A6%E5%86%B5.shortcut", keepAlive);
                } else if ("/shortcut/ai".equals(path) || "/shortcuts/ai".equals(path)) {
                    serveEmbeddedShortcut(out, "/shortcuts/ai_control.shortcut", "touareg_ai_control.shortcut",
                        "%E9%80%94%E9%94%90%E6%8E%A7%E8%BD%A6.shortcut", keepAlive);
                } else if ("/shortcut/snapshot".equals(path) || "/shortcuts/snapshot".equals(path)) {
                    serveEmbeddedShortcut(out, "/shortcuts/parked_snapshot.shortcut", "touareg_parked_snapshot.shortcut",
                        "%E9%80%94%E9%94%90%E4%B8%8B%E8%BD%A6%E6%9F%A5%E8%BD%A6%E5%BF%AB%E7%85%A7.shortcut", keepAlive);
                } else if ("/status".equals(path)) {
                    sendResponse(out, "200 OK", "text/plain; charset=utf-8", ctrl.formatStatusSummary(), keepAlive);
                } else if ("/caps".equals(path) || "/state".equals(path)) {
                    String ifs = (mdns != null) ? mdns.describeCarPlayInterfaces() : "local";
                    sendResponse(out, "200 OK", "application/json; charset=utf-8", ctrl.formatCapabilitiesJson(ifs), keepAlive);
                } else if ("/snapshot".equals(path)) {
                    String ifs = (mdns != null) ? mdns.describeCarPlayInterfaces() : "local";
                    String snap = ctrl.getExtController().formatFullSnapshotJson(ctrl, ifs);
                    sendResponse(out, "200 OK", "application/json; charset=utf-8", snap, keepAlive);
                } else if ("/probe_all_vo".equals(path) || "/probe_all_vo/".equals(path)) {
                    int waitMs = parseIntParam((String) params.get("wait"), 1500, 0, 5000);
                    boolean keepTemp = isTrueParam((String) params.get("keep"));
                    boolean useCache = isTrueParam((String) params.get("cached"));
                    boolean compact = isTrueParam((String) params.get("compact"));
                    String probeJson = DsiAllVoProbe.runProbe(ctrl, waitMs, keepTemp, useCache, compact);
                    sendResponse(out, "200 OK", "application/json; charset=utf-8", probeJson, keepAlive);
                } else if ("/ext".equals(path)) {
                    String key = (String) params.get("k");
                    String val = (String) params.get("v");
                    if ((key == null || key.length() == 0) && bodyBytes != null && bodyBytes.length > 0) {
                        String bodyStr = new String(bodyBytes, "UTF-8").trim();
                        if (bodyStr.startsWith("{") || (contentType != null && contentType.indexOf("json") >= 0)) {
                            key = extractJsonScalarField(bodyStr, "k");
                            if (key == null) key = extractJsonScalarField(bodyStr, "key");
                            val = extractJsonScalarField(bodyStr, "v");
                            if (val == null) val = extractJsonScalarField(bodyStr, "value");
                        } else {
                            Hashtable form = parseQuery(bodyStr);
                            key = (String) form.get("k");
                            val = (String) form.get("v");
                        }
                    }
                    if (key == null || key.trim().length() == 0) {
                        sendResponse(out, "400 Bad Request", "application/json; charset=utf-8",
                            "{\"ok\":false,\"reply\":\"缺少参数 k\"}", keepAlive);
                    } else {
                        String reply = ctrl.getExtController().executeExtKey(key, val != null ? val : "", ctrl);
                        boolean blocked = (reply != null && reply.indexOf("拦截") >= 0);
                        boolean unsupported = (reply != null && (reply.indexOf("未配备") >= 0 || reply.indexOf("不支持") >= 0));
                        boolean failed = blocked || unsupported || (reply != null && (reply.indexOf("失败") >= 0 || reply.indexOf("无效") >= 0 || reply.indexOf("尚未就绪") >= 0));
                        VoiceLog.log(failed ? "EXT rejected" : "EXT accepted");
                        String jsonOut = "{\"ok\":" + (!failed) + ",\"key\":\"" + VehicleExtController.escapeJson(key)
                            + "\",\"unsupported\":" + unsupported
                            + ",\"reply\":\"" + VehicleExtController.escapeJson(reply) + "\"}";
                        String httpStatus = blocked ? "409 Conflict" : (unsupported ? "400 Bad Request" : "200 OK");
                        sendResponse(out, httpStatus,
                            "application/json; charset=utf-8", jsonOut, keepAlive);
                    }
                } else if ("/voice".equals(path)) {
                    String text = (String) params.get("q");
                    if ((text == null || text.trim().length() == 0) && bodyBytes != null && bodyBytes.length > 0) {
                        String bodyStr = new String(bodyBytes, "UTF-8").trim();
                        text = extractVoiceTextFromBody(bodyStr, contentType);
                    }
                    VoiceLog.log("VOICE request");
                    String reply = VoiceParser.parseAndExecute(text, ctrl);
                    sendResponse(out, "200 OK", "text/plain; charset=utf-8", reply, keepAlive);
                } else if ("/ac".equals(path)) {
                    String key = (String) params.get("k");
                    String val = (String) params.get("v");
                    if (key == null || val == null) {
                        sendResponse(out, "400 Bad Request", "text/plain; charset=utf-8", "缺少参数 k 或 v", keepAlive);
                    } else {
                        String reply = ctrl.executeDirectKey(key, val);
                        String httpStatus = "200 OK";
                        if (reply != null) {
                            if (reply.indexOf("尚未就绪") >= 0) httpStatus = "503 Service Unavailable";
                            else if (reply.indexOf("未配备") >= 0 || reply.indexOf("不支持") >= 0 || reply.indexOf("不兼容") >= 0 || reply.indexOf("未适配") >= 0) httpStatus = "400 Bad Request";
                            else if (reply.indexOf("失败") >= 0) httpStatus = "500 Internal Server Error";
                        }
                        sendResponse(out, httpStatus, "text/plain; charset=utf-8", reply != null ? reply : "", keepAlive);
                    }
                } else {
                    sendResponse(out, "404 Not Found", "text/plain; charset=utf-8", "未找到接口", keepAlive);
                }
            }

            if (!keepAlive) break;
        }
    }

    /**
     * 兼容三种 POST 请求体：
     *   1) JSON: {"q":"打开座椅加热，副驾调到24度"}（iOS 快捷指令 3 步直发默认格式）
     *   2) 表单: q=%E6%89%93%E5%BC%80...
     *   3) 纯 UTF-8 文本: 打开座椅加热
     */
    static String extractVoiceTextFromBody(String body, String contentType) {
        if (body == null || body.length() == 0) return "";
        if (body.startsWith("{") || (contentType != null && contentType.indexOf("json") >= 0)) {
            String q = extractJsonStringField(body, "q");
            if (q != null) return q;
            String t = extractJsonStringField(body, "text");
            if (t != null) return t;
        }
        if ((contentType != null && contentType.indexOf("form-urlencoded") >= 0) || body.startsWith("q=")) {
            Hashtable form = parseQuery(body);
            String q = (String) form.get("q");
            if (q != null) return q;
        }
        return body;
    }

    /**
     * 轻量级纯 Java 1.4 JSON 标量字段提取（支持字符串、数字、布尔值）。
     */
    static String extractJsonScalarField(String json, String key) {
        if (json == null || key == null) return null;
        String needle = "\"" + key + "\"";
        int kpos = json.indexOf(needle);
        if (kpos < 0) return null;
        int colon = json.indexOf(':', kpos + needle.length());
        if (colon < 0) return null;
        int i = colon + 1;
        int n = json.length();
        while (i < n && (json.charAt(i) == ' ' || json.charAt(i) == '\t' || json.charAt(i) == '\r' || json.charAt(i) == '\n')) {
            i++;
        }
        if (i >= n) return null;
        if (json.charAt(i) == '"') {
            return extractJsonStringField(json.substring(kpos), key);
        }
        int end = i;
        while (end < n) {
            char c = json.charAt(end);
            if (c == ',' || c == '}' || c == ']' || c <= ' ') break;
            end++;
        }
        if (end <= i) return null;
        return json.substring(i, end);
    }

    /**
     * 轻量级纯 Java 1.4 JSON 字符串字段提取（支持常见反斜杠与 Unicode 十六进制转义）。
     */
    static String extractJsonStringField(String json, String key) {
        String needle = "\"" + key + "\"";
        int kpos = json.indexOf(needle);
        if (kpos < 0) return null;
        int colon = json.indexOf(':', kpos + needle.length());
        if (colon < 0) return null;
        int q1 = json.indexOf('"', colon + 1);
        if (q1 < 0) return null;

        StringBuffer sb = new StringBuffer();
        int n = json.length();
        for (int i = q1 + 1; i < n; i++) {
            char c = json.charAt(i);
            if (c == '"') {
                return sb.toString();
            }
            if (c == '\\' && i + 1 < n) {
                char nxt = json.charAt(++i);
                if (nxt == '"' || nxt == '\\' || nxt == '/') sb.append(nxt);
                else if (nxt == 'n') sb.append('\n');
                else if (nxt == 'r') sb.append('\r');
                else if (nxt == 't') sb.append('\t');
                else if (nxt == 'u' && i + 4 < n) {
                    try {
                        int code = Integer.parseInt(json.substring(i + 1, i + 5), 16);
                        sb.append((char) code);
                        i += 4;
                    } catch (Throwable ignored) {}
                }
            } else {
                sb.append(c);
            }
        }
        return sb.toString();
    }

    /**
     * 正确支持 UTF-8 多字节百分号编码的查询串解析（避免中文乱码）。
     */
    static Hashtable parseQuery(String q) {
        Hashtable map = new Hashtable();
        if (q == null || q.length() == 0) return map;
        int pos = 0;
        while (pos < q.length()) {
            int amp = q.indexOf('&', pos);
            String pair = (amp < 0) ? q.substring(pos) : q.substring(pos, amp);
            pos = (amp < 0) ? q.length() : amp + 1;
            int eq = pair.indexOf('=');
            if (eq > 0) {
                String k = urlDecodeUtf8(pair.substring(0, eq)).trim();
                String v = urlDecodeUtf8(pair.substring(eq + 1)).trim();
                if (k.length() > 0) map.put(k, v);
            }
        }
        return map;
    }

    private static int parseIntParam(String s, int defVal, int minVal, int maxVal) {
        if (s == null || s.length() == 0) return defVal;
        try {
            int v = Integer.parseInt(s.trim());
            if (v < minVal) return minVal;
            if (v > maxVal) return maxVal;
            return v;
        } catch (Throwable ignored) {
            return defVal;
        }
    }

    private static boolean isTrueParam(String s) {
        if (s == null) return false;
        String t = s.trim().toLowerCase();
        return "1".equals(t) || "true".equals(t) || "yes".equals(t) || "on".equals(t);
    }

    static String urlDecodeUtf8(String s) {
        ByteArrayOutputStream baos = new ByteArrayOutputStream(s.length());
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '+') {
                baos.write(' ');
            } else if (c == '%' && i + 2 < s.length()) {
                int hi = Character.digit(s.charAt(i + 1), 16);
                int lo = Character.digit(s.charAt(i + 2), 16);
                if (hi >= 0 && lo >= 0) {
                    baos.write((hi << 4) | lo);
                    i += 2;
                } else {
                    baos.write((byte) c);
                }
            } else if (c < 128) {
                baos.write((byte) c);
            } else {
                try {
                    byte[] utf = String.valueOf(c).getBytes("UTF-8");
                    baos.write(utf, 0, utf.length);
                } catch (Throwable ignored) {}
            }
        }
        try {
            return new String(baos.toByteArray(), "UTF-8");
        } catch (Throwable ignored) {
            return s;
        }
    }

    private static String readAsciiLine(InputStream in) throws Exception {
        ByteArrayOutputStream baos = new ByteArrayOutputStream(128);
        int b;
        int count = 0;
        while ((b = in.read()) != -1) {
            if (b == '\n') break;
            if (b != '\r') {
                baos.write(b);
                if (++count > 2048) break;
            }
        }
        if (b == -1 && baos.size() == 0) return null;
        return new String(baos.toByteArray(), "ISO-8859-1");
    }

    private static byte[] readExactBytes(InputStream in, int len) throws Exception {
        byte[] buf = new byte[len];
        int off = 0;
        while (off < len) {
            int n = in.read(buf, off, len - off);
            if (n <= 0) break;
            off += n;
        }
        if (off == len) return buf;
        byte[] exact = new byte[off];
        System.arraycopy(buf, 0, exact, 0, off);
        return exact;
    }

    private static void sendResponse(OutputStream os, String status, String contentType, String body, boolean keepAlive) throws Exception {
        byte[] data = (body != null ? body : "").getBytes("UTF-8");
        StringBuffer hdr = new StringBuffer(224);
        hdr.append("HTTP/1.1 ").append(status).append("\r\n");
        hdr.append("Content-Type: ").append(contentType).append("\r\n");
        hdr.append("Content-Length: ").append(data.length).append("\r\n");
        hdr.append("Cache-Control: no-store\r\n");
        if (keepAlive) {
            hdr.append("Connection: keep-alive\r\n");
            hdr.append("Keep-Alive: timeout=").append(KEEPALIVE_IDLE_MS / 1000).append(", max=").append(KEEPALIVE_MAX_REQS).append("\r\n\r\n");
        } else {
            hdr.append("Connection: close\r\n\r\n");
        }
        os.write(hdr.toString().getBytes("ISO-8859-1"));
        os.write(data);
        os.flush();
    }

    private static void serveEmbeddedShortcut(OutputStream os, String resPath, String asciiName, String utf8EncodedName, boolean keepAlive) throws Exception {
        InputStream in = VoiceHttpServer.class.getResourceAsStream(resPath);
        if (in == null) {
            sendResponse(os, "404 Not Found", "text/plain; charset=utf-8", "shortcut resource missing: " + resPath, keepAlive);
            return;
        }
        ByteArrayOutputStream baos = new ByteArrayOutputStream(24576);
        try {
            byte[] buf = new byte[4096];
            int n;
            while ((n = in.read(buf)) > 0) {
                baos.write(buf, 0, n);
            }
        } finally {
            try { in.close(); } catch (Throwable ignored) {}
        }
        byte[] data = baos.toByteArray();
        StringBuffer hdr = new StringBuffer(320);
        hdr.append("HTTP/1.1 200 OK\r\n");
        hdr.append("Content-Type: application/x-apple-shortcut\r\n");
        hdr.append("Content-Disposition: attachment; filename=\"").append(asciiName)
           .append("\"; filename*=UTF-8''").append(utf8EncodedName).append("\r\n");
        hdr.append("Content-Length: ").append(data.length).append("\r\n");
        hdr.append("Cache-Control: no-store\r\n");
        if (keepAlive) {
            hdr.append("Connection: keep-alive\r\n");
            hdr.append("Keep-Alive: timeout=").append(KEEPALIVE_IDLE_MS / 1000).append(", max=").append(KEEPALIVE_MAX_REQS).append("\r\n\r\n");
        } else {
            hdr.append("Connection: close\r\n\r\n");
        }
        os.write(hdr.toString().getBytes("ISO-8859-1"));
        os.write(data);
        os.flush();
    }

    /**
     * 明亮清爽浅色系一页式大按钮遥控面板：按 /caps 只显示本车真实配备功能，顶部回显结果，快捷指令折叠放底部。
     */
    private String buildLightTestPageHtml() {
        String st = ctrl.formatStatusSummary();
        StringBuffer h = new StringBuffer(8192);
        h.append("<!doctype html><html lang='zh-CN'><head><meta charset='utf-8'><link rel='icon' href='data:,'>");
        h.append("<meta name='viewport' content='width=device-width,initial-scale=1,maximum-scale=1'>");
        h.append("<title>途锐 Ultra · 遥控面板</title><style>");
        h.append("*{box-sizing:border-box;-webkit-tap-highlight-color:transparent;}");
        h.append("body{margin:0;padding:14px 14px 28px;font-family:-apple-system,BlinkMacSystemFont,sans-serif;background:#f4f7fb;color:#0f172a;}");
        h.append(".wrap{max-width:560px;margin:0 auto;}");
        h.append(".card{background:#fff;border:1px solid #e6edf5;border-radius:16px;padding:14px;margin-bottom:12px;box-shadow:0 2px 10px rgba(15,23,42,.05);}");
        h.append(".hd{display:flex;align-items:center;justify-content:space-between;margin-bottom:8px;}");
        h.append("h1{margin:0;font-size:19px;color:#0f172a;letter-spacing:-.2px;}");
        h.append(".tag{font-size:11px;padding:3px 8px;border-radius:999px;background:#e0f2fe;color:#0369a1;font-weight:600;}");
        h.append(".st{background:#f8fafc;border:1px solid #e2e8f0;color:#334155;border-radius:10px;padding:8px 10px;font-size:13px;line-height:1.45;}");
        h.append(".res{margin-top:8px;padding:10px 12px;border-radius:10px;font-size:14px;font-weight:600;background:#ecfdf5;color:#047857;border:1px solid #a7f3d0;min-height:40px;display:flex;align-items:center;}");
        h.append(".res.err{background:#fef2f2;color:#b91c1c;border-color:#fecaca;}");
        h.append(".res.idle{background:#eff6ff;color:#1d4ed8;border-color:#bfdbfe;font-weight:500;}");
        h.append(".sec-t{font-size:13px;font-weight:700;color:#475569;margin:0 0 10px;display:flex;justify-content:space-between;align-items:center;}");
        h.append(".g2{display:grid;grid-template-columns:1fr 1fr;gap:9px;}");
        h.append(".g3{display:grid;grid-template-columns:1fr 1fr 1fr;gap:8px;}");
        h.append(".g4{display:grid;grid-template-columns:repeat(4,1fr);gap:7px;}");
        h.append(".btn{appearance:none;border:1px solid #dbe4f0;border-radius:12px;background:#f8fafc;color:#0f172a;padding:13px 10px;font-size:14px;font-weight:600;text-align:center;cursor:pointer;line-height:1.25;}");
        h.append(".btn:active{transform:scale(.98);background:#e2e8f0;}");
        h.append(".btn.pri{background:#2563eb;border-color:#2563eb;color:#fff;}");
        h.append(".btn.pri:active{background:#1d4ed8;}");
        h.append(".btn.on{background:#dbeafe;border-color:#3b82f6;color:#1d4ed8;}");
        h.append(".btn.warn{background:#fff7ed;border-color:#fdba74;color:#c2410c;}");
        h.append(".btn small{display:block;font-size:11px;font-weight:500;opacity:.75;margin-top:2px;}");
        h.append(".temp-row{display:grid;grid-template-columns:1fr 1fr;gap:9px;margin-bottom:9px;}");
        h.append(".tbox{background:#f8fafc;border:1px solid #e2e8f0;border-radius:12px;padding:8px;}");
        h.append(".tbox .tl{font-size:12px;color:#64748b;text-align:center;margin-bottom:6px;}");
        h.append(".tctl{display:flex;align-items:center;justify-content:space-between;gap:6px;}");
        h.append(".tctl button{width:40px;height:38px;border:1px solid #cbd5e1;border-radius:10px;background:#fff;color:#0f172a;font-size:20px;font-weight:700;cursor:pointer;}");
        h.append(".tctl span{font-size:20px;font-weight:700;color:#0f172a;min-width:54px;text-align:center;}");
        h.append(".sw-row{display:flex;gap:8px;margin-top:9px;flex-wrap:wrap;}");
        h.append(".sw{flex:1;min-width:44px;height:34px;border-radius:10px;border:2px solid #fff;box-shadow:0 0 0 1px #cbd5e1;cursor:pointer;}");
        h.append(".vrow{display:flex;gap:8px;}");
        h.append("input{flex:1;padding:11px 12px;border:1px solid #cbd5e1;border-radius:10px;font-size:14px;background:#fff;color:#0f172a;}");
        h.append("details{background:#fff;border:1px solid #e6edf5;border-radius:16px;padding:12px 14px;margin-bottom:12px;}");
        h.append("summary{font-size:14px;font-weight:700;color:#334155;cursor:pointer;list-style:none;}");
        h.append(".sc-list{display:flex;flex-direction:column;gap:9px;margin-top:12px;}");
        h.append(".sc-btn{display:block;text-decoration:none;background:#2563eb;color:#fff;border-radius:12px;padding:11px 13px;}");
        h.append(".sc-btn b{display:block;font-size:14px;margin-bottom:2px;}");
        h.append(".sc-btn span{display:block;font-size:12px;opacity:.88;}");
        h.append(".sc-tip{margin-top:10px;background:#f8fafc;border:1px solid #e2e8f0;border-radius:10px;padding:9px 11px;font-size:12px;color:#475569;line-height:1.55;}");
        h.append(".hide{display:none!important;}");
        h.append("</style></head><body><div class='wrap'>");

        // 顶部状态与实时回显结果条
        h.append("<div class='card'><div class='hd'><h1>途锐 Ultra · 遥控面板</h1><span class='tag' id='syncTag'>CarPlay 内网</span></div>");
        h.append("<div class='st' id='st'>").append(st).append("</div>");
        h.append("<div class='res idle' id='out'>就绪：点击下方大按钮直接控车</div></div>");

        // 1. 高频：驾驶模式 + 仪表地图切换
        h.append("<div class='card'><div class='sec-t'><span>驾驶模式与仪表地图</span><span id='dmCur'></span></div>");
        h.append("<div class='g2' style='margin-bottom:9px'>");
        h.append("<button class='btn pri' id='btnDmNext' onclick=\"ext('drive_mode_next','1')\">切换驾驶模式<small>顺序循环下一档</small></button>");
        h.append("<button class='btn pri' onclick=\"ext('toggle_map','1')\">切换仪表地图<small>CarPlay ↔ 原车</small></button>");
        h.append("</div><div class='g4' id='dmBar'>");
        h.append("<button class='btn' data-dm='eco' onclick=\"ext('drive_mode','eco')\">经济</button>");
        h.append("<button class='btn' data-dm='comfort' onclick=\"ext('drive_mode','comfort')\">舒适</button>");
        h.append("<button class='btn' data-dm='normal' onclick=\"ext('drive_mode','normal')\">标准</button>");
        h.append("<button class='btn' data-dm='sport' onclick=\"ext('drive_mode','sport')\">运动</button>");
        h.append("<button class='btn' data-dm='offroad' onclick=\"ext('drive_mode','offroad')\">越野</button>");
        h.append("<button class='btn hide' data-dm='snow' onclick=\"ext('drive_mode','snow')\">雪地</button>");
        h.append("<button class='btn hide' data-dm='individual' onclick=\"ext('drive_mode','individual')\">个性</button>");
        h.append("</div></div>");

        // 2. 空调与座椅
        h.append("<div class='card'><div class='sec-t'><span>空调与座椅</span><span id='acCur'></span></div>");
        h.append("<div class='temp-row'>");
        h.append("<div class='tbox'><div class='tl'>主驾温度</div><div class='tctl'><button onclick='stepTemp(1,-0.5)'>−</button><span id='tDrv'>22.0°</span><button onclick='stepTemp(1,0.5)'>+</button></div></div>");
        h.append("<div class='tbox'><div class='tl'>副驾温度</div><div class='tctl'><button onclick='stepTemp(2,-0.5)'>−</button><span id='tPsg'>22.0°</span><button onclick='stepTemp(2,0.5)'>+</button></div></div>");
        h.append("</div><div class='g3'>");
        h.append("<button class='btn' id='btnHvac' onclick='togAc(\"hvac_on\",!C.hvacOn)'>空调开关</button>");
        h.append("<button class='btn' id='btnDef' onclick='togAc(\"defrost\",!C.defrostOn)'>前挡除雾</button>");
        h.append("<button class='btn' id='btnRDef' onclick='togAc(\"rear_defrost\",!C.rearDefrostOn)'>后挡除雾</button>");
        h.append("<button class='btn' id='btnDHeat' onclick='cycSeat(\"drv_seat_heat\",C.drvSeatHeat)'>主驾加热<small id='sDHeat'>关</small></button>");
        h.append("<button class='btn' id='btnPHeat' onclick='cycSeat(\"psg_seat_heat\",C.psgSeatHeat)'>副驾加热<small id='sPHeat'>关</small></button>");
        h.append("<button class='btn hide' id='btnSwh' onclick='cycSeat(\"swh\",C.swhLevel)'>方向盘加热<small id='sSwh'>关</small></button>");
        h.append("<button class='btn hide' id='btnDVent' onclick='cycSeat(\"drv_seat_vent\",C.drvSeatVent)'>主驾通风<small id='sDVent'>关</small></button>");
        h.append("<button class='btn hide' id='btnPVent' onclick='cycSeat(\"psg_seat_vent\",C.psgSeatVent)'>副驾通风<small id='sPVent'>关</small></button>");
        h.append("<button class='btn hide' id='btnDMsg' onclick=\"ext('drv_massage',C.drvMassageOn?'0':'2')\">主驾按摩<small id='sDMsg'>关</small></button>");
        h.append("<button class='btn hide' id='btnPMsg' onclick=\"ext('psg_massage',C.psgMassageOn?'0':'2')\">副驾按摩<small id='sPMsg'>关</small></button>");
        h.append("</div></div>");

        // 3. 氛围灯（默认隐藏，按 hasAmbient 动态显示）
        h.append("<div class='card hide' id='secAmb'><div class='sec-t'><span>30 色氛围灯</span><span id='ambCur'></span></div>");
        h.append("<div class='g3'>");
        h.append("<button class='btn' id='btnAmbOn' onclick=\"ext('ambient_on',C.ambientOn?'0':'1')\">氛围灯开关</button>");
        h.append("<button class='btn' onclick=\"ext('ambient_brightness_delta','-20')\">调暗 −20%</button>");
        h.append("<button class='btn' onclick=\"ext('ambient_brightness_delta','20')\">调亮 +20%</button>");
        h.append("</div><div class='sw-row'>");
        h.append("<button class='sw' style='background:#38bdf8' title='冰川蓝' onclick=\"ext('ambient_color','冰蓝')\"></button>");
        h.append("<button class='sw' style='background:#ef4444' title='烈焰红' onclick=\"ext('ambient_color','红色')\"></button>");
        h.append("<button class='sw' style='background:#f97316' title='暖橙色' onclick=\"ext('ambient_color','暖橙色')\"></button>");
        h.append("<button class='sw' style='background:#22c55e' title='翡翠绿' onclick=\"ext('ambient_color','绿色')\"></button>");
        h.append("<button class='sw' style='background:#a855f7' title='魅紫色' onclick=\"ext('ambient_color','紫色')\"></button>");
        h.append("<button class='sw' style='background:#fef3c7' title='暖白色' onclick=\"ext('ambient_color','暖白')\"></button>");
        h.append("</div></div>");

        // 4. 底盘、W-HUD 与自动启停（默认隐藏防闪现，逐项按 /caps 显隐）
        h.append("<div class='card hide' id='secChassis'><div class='sec-t'><span>空悬 · HUD · 启停</span></div>");
        h.append("<div class='g2'>");
        h.append("<button class='btn hide' id='btnSusp' onclick=\"ext('suspension_lift',C.suspensionLiftOn?'0':'1')\">空气悬挂最高<small id='sSusp'>标准高度</small></button>");
        h.append("<button class='btn hide' id='btnSuspLoad' onclick=\"ext('suspension_loading',C.suspensionLoadingOn?'0':'1')\">空气悬挂最低<small id='sSuspLoad'>标准高度</small></button>");
        h.append("<button class='btn hide' id='btnHud' onclick=\"ext('hud_on',C.hudOn?'0':'1')\">抬头显示<small id='sHud'>状态</small></button>");
        h.append("<button class='btn hide' id='btnHudSnow' onclick=\"ext('hud_snow',C.hudSnowMode?'0':'1')\">抬头显示雪地<small id='sHudSnow'>默认</small></button>");
        h.append("<button class='btn hide' id='btnSS' onclick=\"ext('start_stop_off',C.startStopOff?'0':'1')\">自动启停<small id='sSS'>状态</small></button>");
        h.append("</div></div>");

        // 5. 自由语音指令输入
        h.append("<div class='card'><div class='sec-t'><span>一句话语音指令测试</span></div>");
        h.append("<div class='vrow'><input id='q' placeholder='例如：主驾24度、把氛围灯换成暖橙色、报胎压' onkeydown=\"if(event.key==='Enter')send()\"><button class='btn pri' style='padding:10px 16px' onclick='send()'>执行</button></div></div>");

        // 6. 折叠区：3 条精简已签名快捷指令下载
        h.append("<details><summary>▸ 展开：一键安装 3 条 iPhone 快捷指令</summary>");
        h.append("<div class='sc-list'>");
        h.append("<a class='sc-btn' id='dl_check' href='/shortcut/check'><b>1. 安装：查车况（喊 3 字一步播报）</b><span>按方向盘语音键喊「查车况」，免二次对话，直接播报胎压/保养/机油/门窗后备箱</span></a>");
        h.append("<a class='sc-btn' id='dl_ai' href='/shortcut/ai'><b>2. 安装：途锐控车（自由语音控车）</b><span>一句话同时调温、按摩、氛围灯、空悬或单查某一项（原「途锐全车AI控车」仍兼容）</span></a>");
        h.append("<a class='sc-btn' id='dl_snap' href='/shortcut/snapshot'><b>3. 安装：途锐下车查车快照</b><span>绑「断开 CarPlay」自动化，熄火自动存油量/胎压/车窗天窗后备箱忘关提醒</span></a>");
        h.append("</div><div class='sc-tip'>用法：点上方按钮选「下载」→ 点 Safari 地址栏蓝箭头里的文件名 → 点「添加快捷指令」。<br>装完后去快捷指令「自动化」里给第 3 条绑上「CarPlay 车载 · 断开（立即运行）」。断连可能导致读取失败，请在停车后断开前主动核实。</div></details>");

        h.append("</div><script>");
        h.append("var tok=new URLSearchParams(location.search).get('t'),C={};");
        h.append("function u(p){return tok?(p+(p.indexOf('?')>=0?'&':'?')+'t='+encodeURIComponent(tok)):p;}");
        h.append("function req(p,o){o=o||{};o.headers=o.headers||{};o.headers['X-Touareg-Page']='1';return fetch(u(p),o);}");
        h.append("function showRes(msg,ok){var e=document.getElementById('out');e.textContent=msg;e.className='res'+(ok===false?' err':'');}");
        h.append("function vis(id,show){var e=document.getElementById(id);if(e)e.classList.toggle('hide',!show);}");
        h.append("function on(id,yes){var e=document.getElementById(id);if(e)e.classList.toggle('on',!!yes);}");
        h.append("function txt(id,s){var e=document.getElementById(id);if(e)e.textContent=s;}");
        h.append("var DM_NAME={eco:'经济',comfort:'舒适',normal:'标准',sport:'运动',offroad:'越野',snow:'雪地',individual:'个性'};");
        h.append("function renderCaps(){");
        h.append("vis('btnDmNext',C.hasDriveMode!==false);vis('dmBar',C.hasDriveMode!==false);");
        h.append("txt('dmCur',C.driveMode?('当前：'+(DM_NAME[C.driveMode]||C.driveMode)):'');");
        h.append("document.querySelectorAll('#dmBar button').forEach(function(b){var m=b.getAttribute('data-dm');");
        h.append("var ok=true;if(m==='eco'&&C.hasEcoMode===false)ok=false;if(m==='comfort'&&C.hasComfortMode===false)ok=false;");
        h.append("if(m==='normal'&&C.hasNormalMode===false)ok=false;if(m==='sport'&&C.hasSportMode===false)ok=false;");
        h.append("if(m==='offroad'&&C.hasOffroadMode===false)ok=false;if(m==='snow'&&!C.hasSnowMode)ok=false;if(m==='individual'&&!C.hasIndividualMode)ok=false;");
        h.append("b.classList.toggle('hide',!ok);b.classList.toggle('on',C.driveMode===m);});");
        h.append("txt('tDrv',(C.drvTempC||22).toFixed(1)+'°');txt('tPsg',(C.psgTempC||22).toFixed(1)+'°');");
        h.append("on('btnHvac',C.hvacOn);on('btnDef',C.defrostOn);on('btnRDef',C.rearDefrostOn);");
        h.append("vis('btnDHeat',C.hasDrvSeatHeat!==false);vis('btnPHeat',C.hasPsgSeatHeat!==false);");
        h.append("vis('btnDVent',!!C.hasDrvSeatVent);vis('btnPVent',!!C.hasPsgSeatVent);vis('btnSwh',!!C.hasSteeringWheelHeat);");
        h.append("vis('btnDMsg',!!C.hasDrvMassage);vis('btnPMsg',!!C.hasPsgMassage);");
        h.append("txt('sDHeat',C.drvSeatHeat?(C.drvSeatHeat+'档'):'关');on('btnDHeat',C.drvSeatHeat>0);");
        h.append("txt('sPHeat',C.psgSeatHeat?(C.psgSeatHeat+'档'):'关');on('btnPHeat',C.psgSeatHeat>0);");
        h.append("txt('sSwh',C.swhLevel?(C.swhLevel+'档'):'关');on('btnSwh',C.swhLevel>0);");
        h.append("txt('sDVent',C.drvSeatVent?(C.drvSeatVent+'档'):'关');on('btnDVent',C.drvSeatVent>0);");
        h.append("txt('sPVent',C.psgSeatVent?(C.psgSeatVent+'档'):'关');on('btnPVent',C.psgSeatVent>0);");
        h.append("txt('sDMsg',C.drvMassageOn?'已开':'关');on('btnDMsg',C.drvMassageOn);");
        h.append("txt('sPMsg',C.psgMassageOn?'已开':'关');on('btnPMsg',C.psgMassageOn);");
        h.append("vis('secAmb',!!C.hasAmbient);on('btnAmbOn',C.ambientOn);");
        h.append("txt('ambCur',C.ambientOn?('已开 · '+(C.ambientBrightness||0)+'%'):'已关');");
        h.append("vis('btnSusp',!!C.hasAirSuspension);on('btnSusp',C.suspensionLiftOn);txt('sSusp',C.suspensionLiftOn?'最高举升中':'标准高度');");
        h.append("vis('btnSuspLoad',!!C.hasAirSuspension);on('btnSuspLoad',C.suspensionLoadingOn);txt('sSuspLoad',C.suspensionLoadingOn?'最低装卸中':'标准高度');");
        h.append("vis('btnHud',!!C.hasHud);on('btnHud',C.hudOn);txt('sHud',C.hudOn?'已开启':'已关闭');");
        h.append("vis('btnHudSnow',!!(C.hasHud&&C.hasHudSnow));on('btnHudSnow',C.hudSnowMode);txt('sHudSnow',C.hudSnowMode?'雪地蓝':'默认色');");
        h.append("vis('btnSS',!!C.hasStartStop);on('btnSS',!C.startStopOff);txt('sSS',C.startStopOff?'已关闭':'已开启');");
        h.append("vis('secChassis',!!(C.hasAirSuspension||C.hasHud||C.hasStartStop));}");
        h.append("function loadCaps(){req('/caps').then(function(r){return r.json();}).then(function(j){C=j||{};renderCaps();}).catch(function(){});");
        h.append("req('/status').then(function(r){return r.text();}).then(function(t){txt('st',t);}).catch(function(){});}");
        h.append("function ext(k,v){req('/ext',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({k:k,v:v})})");
        h.append(".then(function(r){return r.json();}).then(function(j){showRes(j.reply||'已执行',j.ok!==false);setTimeout(loadCaps,220);})");
        h.append(".catch(function(){showRes('请求失败，请检查车机连接',false);});}");
        h.append("function togAc(k,v){req('/ac?k='+encodeURIComponent(k)+'&v='+(v?'1':'0')).then(function(r){return r.text().then(function(t){showRes(t,r.ok);});}).then(function(){setTimeout(loadCaps,220);}).catch(function(){showRes('空调请求失败',false);});}");
        h.append("function stepTemp(z,d){var k=z===1?'drvTempC':'psgTempC',cur=C[k]||22;var nxt=Math.max(16,Math.min(28,Math.round((cur+d)*2)/2));C[k]=nxt;renderCaps();");
        h.append("req('/ac?k='+(z===1?'drv_temp_delta':'psg_temp_delta')+'&v='+d.toFixed(1)).then(function(r){return r.text().then(function(t){showRes(t,r.ok);});}).then(function(){setTimeout(loadCaps,220);}).catch(function(){showRes('调温请求失败，请检查车机连接',false);});}");
        h.append("function cycSeat(k,cur){var nxt=cur>0?(cur-1):3;req('/ac?k='+encodeURIComponent(k)+'&v='+nxt).then(function(r){return r.text().then(function(t){showRes(t,r.ok);});}).then(function(){setTimeout(loadCaps,220);}).catch(function(){showRes('座椅请求失败，请检查车机连接',false);});}");
        h.append("function send(){var s=document.getElementById('q').value;if(!s)return;");
        h.append("req('/voice',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({q:s})})");
        h.append(".then(function(r){return r.text().then(function(t){var ok=r.ok&&!/失败|未配备|尚未就绪|不支持|拦截|没听懂/.test(t);showRes('回复：'+t,ok);});}).then(function(){setTimeout(loadCaps,220);}).catch(function(){showRes('语音请求失败，请检查车机连接',false);});}");
        h.append("if(tok){['dl_ai','dl_snap'].forEach(function(id){var a=document.getElementById(id);if(a)a.href=u(a.getAttribute('href'));});}");
        h.append("loadCaps();</script></body></html>");
        return h.toString();
    }
}
