// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
package vwvc;

import java.io.ByteArrayOutputStream;
import java.net.DatagramPacket;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.MulticastSocket;
import java.net.NetworkInterface;
import java.util.Enumeration;
import java.util.Hashtable;
import java.util.Vector;

/**
 * 纯 Java 1.4（J9 -jcl:foun11 兼容）轻量级 RFC 6762 双栈（IPv4 + IPv6 链路本地）mDNS / Bonjour 应答器。
 *
 * 目标：
 *   - 在车机 CarPlay 专用网卡（无线 bcm0/bcm1、有线 carplay0/ncm*）上响应 `touareg.local.` 解析；
 *   - 同时支持 IPv4（10.x.y.1 / 169.254.x.y）与有线 CarPlay IPv6 链路本地（fe80::，AAAA 记录），
 *     iPhone 均可免配置直连 `http://touareg.local:6001`；
 *   - 仅应答来自 CarPlay 专用网卡的查询，严格拦截车外 Wi-Fi（bcm2）或 4G（ecm0）；
 *   - 同时提供实时 CarPlay 网卡子网与 IPv6 scope 隔离判断（供 VoiceHttpServer 做物理网卡隔离）。
 */
final class MdnsResponder implements Runnable {
    static final String HOST_LABEL = "touareg";
    static final String FQDN_LOWER = "touareg.local";
    private static final String MDNS_GROUP = "224.0.0.251";
    private static final String MDNS_GROUP6 = "ff02::fb";
    private static final int MDNS_PORT = 5353;
    private static final int TYPE_A = 1;
    private static final int TYPE_AAAA = 28;
    private static final int TYPE_NSEC = 47;
    private static final int TYPE_ANY = 255;

    private volatile boolean stopFlag = false;
    private MulticastSocket sock = null;
    private MulticastSocket sock6 = null;
    private Thread thread = null;
    private Thread thread6 = null;

    // 实时缓存的 CarPlay 专用接口列表（元素为 LocalIf，可含 IPv4、IPv6 或双栈）
    private final Object ifLock = new Object();
    private Vector carplayIfs = new Vector();
    private Hashtable nonCarPlayScopes = new Hashtable();
    private boolean scannedOnce = false;
    private final Hashtable joinedIfNames = new Hashtable();
    private final Hashtable joinedIfNames6 = new Hashtable();

    static final class LocalIf {
        final String name;
        final NetworkInterface nif;
        byte[] ip4;
        InetAddress addr4;
        byte[] ip6;
        InetAddress addr6;
        String scope6;

        LocalIf(String name, NetworkInterface nif) {
            this.name = name;
            this.nif = nif;
            this.scope6 = "";
        }
    }

    synchronized void start() {
        if (thread != null) return;
        stopFlag = false;
        thread = new Thread(this, "vwvc-mdns");
        thread.setDaemon(true);
        thread.start();
    }

    synchronized void stop() {
        stopFlag = true;
        if (sock != null) {
            try { sock.close(); } catch (Throwable ignored) {}
            sock = null;
        }
        if (sock6 != null) {
            try { sock6.close(); } catch (Throwable ignored) {}
            sock6 = null;
        }
        if (thread != null) {
            try { thread.interrupt(); } catch (Throwable ignored) {}
            thread = null;
        }
        if (thread6 != null) {
            try { thread6.interrupt(); } catch (Throwable ignored) {}
            thread6 = null;
        }
    }

    /**
     * 判断访问客户端是否来自本车 CarPlay 私有链路（无线 bcm0/bcm1、有线 carplay0/ncm*、或本机 127.0.0.1 / ::1）。
     * 同时兼容 IPv4、IPv4-mapped IPv6（::ffff:a.b.c.d）以及有线 CarPlay 链路本地 IPv6（fe80::%carplay0）。
     */
    boolean isCarPlayPeer(InetAddress peer) {
        if (peer == null) return false;
        String host = peer.getHostAddress();
        if (host == null) return false;
        if ("127.0.0.1".equals(host) || "::1".equals(host) || "0:0:0:0:0:0:0:1".equals(host)) {
            return true;
        }

        byte[] pBytes = peer.getAddress();
        if (pBytes == null) return false;

        if (pBytes.length == 16) {
            if (isLoopbackV6(pBytes)) return true;
            byte[] mapped4 = extractMappedV4(pBytes);
            if (mapped4 != null) {
                return isCarPlayPeerV4Bytes(mapped4);
            }
            if (isLinkLocalV6(pBytes)) {
                return isCarPlayPeerV6Scope(extractScope(host));
            }
            return false;
        }
        if (pBytes.length != 4) return false;
        return isCarPlayPeerV4Bytes(pBytes);
    }

    /** 基于 IPv6 链路本地地址的 scope 字符串（如 "carplay0"、"bcm2" 或数字索引）校验是否属 CarPlay 网卡。 */
    boolean isCarPlayPeerV6Scope(String rawScope) {
        String scope = (rawScope != null) ? rawScope.trim().toLowerCase() : "";
        if (scope.length() > 0) {
            if (isCarPlayInterfaceName(scope)) return true;
            if (!isAllDigits(scope)) {
                // 明确携带非 CarPlay 网卡名（例如 %bcm2 / %ecm0 / %en0）
                return false;
            }
            ensureScannedForPeerCheck();
            synchronized (ifLock) {
                if (nonCarPlayScopes.containsKey(scope)) return false;
                for (int i = 0; i < carplayIfs.size(); i++) {
                    LocalIf lif = (LocalIf) carplayIfs.elementAt(i);
                    if (scope.equals(lif.scope6)) return true;
                }
            }
            return false;
        }

        // 无 %scope 兜底：仅当本机存在已上线的 IPv6 CarPlay 网卡且不存在非 CarPlay IPv6 网卡冲突时放行
        ensureScannedForPeerCheck();
        synchronized (ifLock) {
            boolean hasCarPlayV6 = false;
            for (int i = 0; i < carplayIfs.size(); i++) {
                LocalIf lif = (LocalIf) carplayIfs.elementAt(i);
                if (lif.ip6 != null) {
                    hasCarPlayV6 = true;
                    break;
                }
            }
            return hasCarPlayV6 && nonCarPlayScopes.isEmpty();
        }
    }

    private void ensureScannedForPeerCheck() {
        boolean need;
        synchronized (ifLock) {
            need = !scannedOnce;
        }
        if (need) {
            refreshInterfaces(null, null);
        }
    }

    private boolean isCarPlayPeerV4Bytes(byte[] pBytes) {
        int b0 = pBytes[0] & 0xFF;
        int b1 = pBytes[1] & 0xFF;
        int b2 = pBytes[2] & 0xFF;
        if (b0 == 127) return true;

        // 1) 与当前实时扫描到的 CarPlay 网卡同子网（/24 对 10.x，/16 对 169.254.x）
        synchronized (ifLock) {
            for (int i = 0; i < carplayIfs.size(); i++) {
                LocalIf lif = (LocalIf) carplayIfs.elementAt(i);
                if (lif.ip4 == null) continue;
                int l0 = lif.ip4[0] & 0xFF;
                int l1 = lif.ip4[1] & 0xFF;
                int l2 = lif.ip4[2] & 0xFF;
                if (l0 == 169 && l1 == 254 && b0 == 169 && b1 == 254) {
                    return true;
                }
                if (l0 == b0 && l1 == b1 && l2 == b2) {
                    return true;
                }
            }
        }

        // 2) 静态兜底：已知途锐无线/有线 CarPlay 专用网段（不含 192.168.* 外部局域网）
        if (b0 == 10 && (b1 == 174 || b1 == 173) && b2 == 189) return true;
        if (b0 == 169 && b1 == 254) return true;
        return false;
    }

    static boolean isLinkLocalV6(byte[] raw) {
        return raw != null && raw.length == 16
            && (raw[0] & 0xFF) == 0xFE
            && (raw[1] & 0xC0) == 0x80;
    }

    static boolean isLoopbackV6(byte[] raw) {
        if (raw == null || raw.length != 16 || raw[15] != 1) return false;
        for (int i = 0; i < 15; i++) {
            if (raw[i] != 0) return false;
        }
        return true;
    }

    static byte[] extractMappedV4(byte[] raw) {
        if (raw == null || raw.length != 16) return null;
        for (int i = 0; i < 10; i++) {
            if (raw[i] != 0) return null;
        }
        if ((raw[10] & 0xFF) != 0xFF || (raw[11] & 0xFF) != 0xFF) return null;
        return new byte[] { raw[12], raw[13], raw[14], raw[15] };
    }

    static String extractScope(String hostAddr) {
        if (hostAddr == null) return "";
        int pct = hostAddr.indexOf('%');
        if (pct < 0 || pct + 1 >= hostAddr.length()) return "";
        return hostAddr.substring(pct + 1).trim().toLowerCase();
    }

    private static boolean isAllDigits(String s) {
        if (s == null || s.length() == 0) return false;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c < '0' || c > '9') return false;
        }
        return true;
    }

    /**
     * 返回当前 CarPlay 接口摘要（用于 /caps 和日志诊断，含 IPv4 与 IPv6 链路本地地址）。
     */
    String describeCarPlayInterfaces() {
        refreshInterfaces(null, null);
        StringBuffer sb = new StringBuffer();
        synchronized (ifLock) {
            for (int i = 0; i < carplayIfs.size(); i++) {
                LocalIf lif = (LocalIf) carplayIfs.elementAt(i);
                if (i > 0) sb.append(", ");
                sb.append(lif.name).append('=');
                if (lif.addr4 != null) {
                    sb.append(lif.addr4.getHostAddress());
                    if (lif.addr6 != null) sb.append('+').append(lif.addr6.getHostAddress());
                } else if (lif.addr6 != null) {
                    sb.append(lif.addr6.getHostAddress());
                }
            }
        }
        return sb.length() > 0 ? sb.toString() : "none";
    }

    public void run() {
        InetAddress groupAddr = null;
        try {
            groupAddr = InetAddress.getByName(MDNS_GROUP);
            MulticastSocket ms = new MulticastSocket(null);
            ms.setReuseAddress(true);
            ms.bind(new InetSocketAddress(MDNS_PORT));
            ms.setSoTimeout(3000);
            try { ms.setTimeToLive(255); } catch (Throwable ignored) {}
            this.sock = ms;

            startV6ResponderIfPossible();
            refreshInterfaces(ms, this.sock6);
            VoiceLog.log("MdnsResponder listening on UDP " + MDNS_PORT + " for " + FQDN_LOWER
                + " ifs=[" + describeCarPlayInterfaces() + "] v6sock=" + (this.sock6 != null));

            byte[] buf = new byte[1500];
            long lastScanMs = System.currentTimeMillis();

            while (!stopFlag && !ClimateController.isBypassed()) {
                long now = System.currentTimeMillis();
                if (now - lastScanMs >= 5000L || now < lastScanMs) {
                    lastScanMs = now;
                    refreshInterfaces(ms, this.sock6);
                }

                DatagramPacket pkt = new DatagramPacket(buf, buf.length);
                try {
                    ms.receive(pkt);
                } catch (java.net.SocketTimeoutException ste) {
                    continue;
                } catch (Throwable t) {
                    if (!stopFlag) {
                        VoiceLog.log("MdnsResponder recv err: " + t);
                        try { Thread.sleep(300L); } catch (InterruptedException ignored) {}
                    }
                    continue;
                }

                try {
                    handlePacket(ms, groupAddr, pkt, false);
                } catch (Throwable t) {
                    VoiceLog.log("MdnsResponder handle err: " + t);
                }
            }
        } catch (Throwable t) {
            VoiceLog.log("MdnsResponder failed (HTTP 6001 unaffected): " + t);
        } finally {
            if (sock != null) {
                try { sock.close(); } catch (Throwable ignored) {}
                sock = null;
            }
            if (sock6 != null) {
                try { sock6.close(); } catch (Throwable ignored) {}
                sock6 = null;
            }
            VoiceLog.log("MdnsResponder stopped");
        }
    }

    /** 尽力开启独立 IPv6 ff02::fb:5353 mDNS 接收线程（适配纯 IPv6 有线 CarPlay；不支持则静默降级）。 */
    private void startV6ResponderIfPossible() {
        try {
            final InetAddress group6 = InetAddress.getByName(MDNS_GROUP6);
            final MulticastSocket ms6 = new MulticastSocket(null);
            ms6.setReuseAddress(true);
            ms6.bind(new InetSocketAddress(MDNS_PORT));
            ms6.setSoTimeout(3000);
            try { ms6.setTimeToLive(255); } catch (Throwable ignored) {}
            this.sock6 = ms6;

            Thread t6 = new Thread(new Runnable() {
                public void run() {
                    byte[] buf = new byte[1500];
                    while (!stopFlag && !ClimateController.isBypassed()) {
                        DatagramPacket pkt = new DatagramPacket(buf, buf.length);
                        try {
                            ms6.receive(pkt);
                        } catch (java.net.SocketTimeoutException ste) {
                            continue;
                        } catch (Throwable t) {
                            if (!stopFlag) {
                                try { Thread.sleep(300L); } catch (InterruptedException ignored) {}
                            }
                            continue;
                        }
                        try {
                            handlePacket(ms6, group6, pkt, true);
                        } catch (Throwable ignored) {}
                    }
                }
            }, "vwvc-mdns6");
            t6.setDaemon(true);
            t6.start();
            this.thread6 = t6;
        } catch (Throwable t) {
            VoiceLog.log("MdnsResponder IPv6 ff02::fb skipped (IPv4 unaffected): " + t);
            if (sock6 != null) {
                try { sock6.close(); } catch (Throwable ignored) {}
                sock6 = null;
            }
        }
    }

    private void refreshInterfaces(MulticastSocket ms, MulticastSocket ms6) {
        Vector found = new Vector();
        Hashtable nonCpScopes = new Hashtable();
        try {
            Enumeration ifs = NetworkInterface.getNetworkInterfaces();
            InetSocketAddress mcastSockAddr = (ms != null)
                ? new InetSocketAddress(InetAddress.getByName(MDNS_GROUP), MDNS_PORT)
                : null;
            InetSocketAddress mcastSockAddr6 = (ms6 != null)
                ? new InetSocketAddress(InetAddress.getByName(MDNS_GROUP6), MDNS_PORT)
                : null;
            while (ifs != null && ifs.hasMoreElements()) {
                NetworkInterface nif = (NetworkInterface) ifs.nextElement();
                String name = nif.getName();
                boolean isCp = isCarPlayInterfaceName(name);

                LocalIf lif = isCp ? new LocalIf(name, nif) : null;
                Enumeration addrs = nif.getInetAddresses();
                while (addrs != null && addrs.hasMoreElements()) {
                    InetAddress addr = (InetAddress) addrs.nextElement();
                    byte[] raw = addr.getAddress();
                    if (raw == null) continue;
                    if (raw.length == 4 && (addr instanceof Inet4Address)) {
                        if (!isCp) continue;
                        int b0 = raw[0] & 0xFF;
                        if (b0 == 127 || b0 == 0) continue;
                        if (lif.ip4 == null) {
                            lif.ip4 = raw;
                            lif.addr4 = addr;
                        }
                        if (ms != null && mcastSockAddr != null) {
                            String key = name + ":" + addr.getHostAddress();
                            if (!joinedIfNames.containsKey(key)) {
                                try {
                                    ms.joinGroup(mcastSockAddr, nif);
                                    joinedIfNames.put(key, Boolean.TRUE);
                                    VoiceLog.log("MdnsResponder joined 224.0.0.251 on " + key);
                                } catch (Throwable jErr) {
                                    try {
                                        ms.joinGroup(InetAddress.getByName(MDNS_GROUP));
                                        joinedIfNames.put(key, Boolean.TRUE);
                                        VoiceLog.log("MdnsResponder joined default group for " + key);
                                    } catch (Throwable ignored) {}
                                }
                            }
                        }
                    } else if (raw.length == 16 && isLinkLocalV6(raw)) {
                        String sc = extractScope(addr.getHostAddress());
                        if (!isCp) {
                            if (sc.length() > 0) nonCpScopes.put(sc, Boolean.TRUE);
                            if (name != null) nonCpScopes.put(name.toLowerCase(), Boolean.TRUE);
                            continue;
                        }
                        if (lif.ip6 == null) {
                            lif.ip6 = raw;
                            lif.addr6 = addr;
                            lif.scope6 = sc;
                        }
                        if (ms6 != null && mcastSockAddr6 != null) {
                            String key6 = name + ":" + addr.getHostAddress();
                            if (!joinedIfNames6.containsKey(key6)) {
                                try {
                                    ms6.joinGroup(mcastSockAddr6, nif);
                                    joinedIfNames6.put(key6, Boolean.TRUE);
                                    VoiceLog.log("MdnsResponder joined ff02::fb on " + key6);
                                } catch (Throwable ignored) {}
                            }
                        }
                    }
                }
                if (isCp && (lif.ip4 != null || lif.ip6 != null)) {
                    found.addElement(lif);
                }
            }
        } catch (Throwable t) {
            VoiceLog.log("MdnsResponder scan err: " + t);
        }

        synchronized (ifLock) {
            carplayIfs = found;
            nonCarPlayScopes = nonCpScopes;
            scannedOnce = true;
        }
    }

    static boolean isCarPlayInterfaceName(String name) {
        if (name == null) return false;
        String lower = name.toLowerCase();
        // 仅允许大众 MH2p 无线 CarPlay AP（bcm0/bcm1）和有线 CarPlay 网卡（carplay0/ncm/usb）
        // 明确排除 bcm2（外部热点客户端）和 ecm0（4G 蜂窝）
        if ("bcm0".equals(lower) || "bcm1".equals(lower)) return true;
        if (lower.startsWith("carplay")) return true;
        if (lower.startsWith("ncm")) return true;
        return false;
    }

    private void handlePacket(MulticastSocket ms, InetAddress groupAddr, DatagramPacket pkt, boolean isV6) throws Exception {
        int len = pkt.getLength();
        if (len < 12) return;
        byte[] data = pkt.getData();
        int off = pkt.getOffset();

        int txId = readU16(data, off);
        int flags = readU16(data, off + 2);
        // QR 位（最高位）必须为 0（查询报文）
        if ((flags & 0x8000) != 0) return;

        int qdCount = readU16(data, off + 4);
        if (qdCount <= 0 || qdCount > 32) return;

        // 仅响应来自 CarPlay 私有链路的查询
        InetAddress peer = pkt.getAddress();
        if (!isCarPlayPeer(peer)) return;

        int[] posRef = new int[] { off + 12 };
        boolean wantA = false;
        boolean wantAAAA = false;
        boolean wantUnicast = (pkt.getPort() != MDNS_PORT);

        for (int i = 0; i < qdCount; i++) {
            String qname = decodeDnsName(data, off, len, posRef);
            if (qname == null || posRef[0] + 4 > off + len) return;
            int qtype = readU16(data, posRef[0]);
            int qclass = readU16(data, posRef[0] + 2);
            posRef[0] += 4;

            if (FQDN_LOWER.equals(qname.toLowerCase())) {
                if ((qclass & 0x8000) != 0) wantUnicast = true;
                if (qtype == TYPE_ANY) {
                    wantA = true;
                    wantAAAA = true;
                } else if (qtype == TYPE_A) {
                    wantA = true;
                } else if (qtype == TYPE_AAAA) {
                    wantAAAA = true;
                }
            }
        }

        if (!wantA && !wantAAAA) return;

        LocalIf matched = pickLocalInterfaceForPeer(peer);
        if (matched == null) return;

        byte[] resp = buildMdnsResponse(txId, matched.ip4, matched.ip6, wantA, wantAAAA, wantUnicast);
        if (resp == null || resp.length == 0) return;
        if (wantUnicast) {
            DatagramPacket upkt = new DatagramPacket(resp, resp.length, peer, pkt.getPort());
            ms.send(upkt);
        }
        // 标准 mDNS 同时也通过匹配接口发一条多播应答（端口 5353 时）
        if (pkt.getPort() == MDNS_PORT) {
            try {
                if (isV6) {
                    if (matched.nif != null) ms.setNetworkInterface(matched.nif);
                } else if (matched.addr4 != null) {
                    ms.setInterface(matched.addr4);
                }
            } catch (Throwable ignored) {}
            DatagramPacket mpkt = new DatagramPacket(resp, resp.length, groupAddr, MDNS_PORT);
            ms.send(mpkt);
        }
    }

    private LocalIf pickLocalInterfaceForPeer(InetAddress peer) {
        byte[] pb = (peer != null) ? peer.getAddress() : null;
        String scope = (peer != null) ? extractScope(peer.getHostAddress()) : "";
        synchronized (ifLock) {
            if (carplayIfs.size() == 0) return null;
            if (pb != null && pb.length == 16) {
                byte[] mapped4 = extractMappedV4(pb);
                if (mapped4 != null) {
                    pb = mapped4;
                } else {
                    for (int i = 0; i < carplayIfs.size(); i++) {
                        LocalIf lif = (LocalIf) carplayIfs.elementAt(i);
                        if (lif.ip6 == null) continue;
                        if (scope.length() > 0 && (scope.equals(lif.scope6) || scope.equals(lif.name.toLowerCase()))) {
                            return lif;
                        }
                    }
                    for (int i = 0; i < carplayIfs.size(); i++) {
                        LocalIf lif = (LocalIf) carplayIfs.elementAt(i);
                        if (lif.ip6 != null) return lif;
                    }
                    return (LocalIf) carplayIfs.elementAt(0);
                }
            }
            if (pb != null && pb.length == 4) {
                int p0 = pb[0] & 0xFF;
                int p1 = pb[1] & 0xFF;
                int p2 = pb[2] & 0xFF;
                for (int i = 0; i < carplayIfs.size(); i++) {
                    LocalIf lif = (LocalIf) carplayIfs.elementAt(i);
                    if (lif.ip4 == null) continue;
                    int l0 = lif.ip4[0] & 0xFF;
                    int l1 = lif.ip4[1] & 0xFF;
                    int l2 = lif.ip4[2] & 0xFF;
                    if (l0 == 169 && l1 == 254 && p0 == 169 && p1 == 254) return lif;
                    if (l0 == p0 && l1 == p1 && l2 == p2) return lif;
                }
            }
            return (LocalIf) carplayIfs.elementAt(0);
        }
    }

    /**
     * 兼容旧签名的单栈 IPv4 mDNS 应答构造（保留供既有单测调用）。
     */
    static byte[] buildMdnsResponse(int txId, byte[] ip4, boolean includeA, boolean onlyAAAA, boolean unicast) {
        return buildMdnsResponse(txId, ip4, null, includeA, onlyAAAA, unicast);
    }

    /**
     * 构造符合 RFC 6762 的双栈 mDNS 应答包（静态可独立单测）。
     * - 根据该网卡实际具备的 IPv4 (A) / IPv6 (AAAA) 与查询类型精准返回 A / AAAA；
     * - Additional/Answer 中附带精确 NSEC 位图，消除 iOS 等待缺失记录类型的 5 秒超时。
     */
    static byte[] buildMdnsResponse(int txId, byte[] ip4, byte[] ip6, boolean wantA, boolean wantAAAA, boolean unicast) {
        boolean hasA = (ip4 != null && ip4.length == 4);
        boolean hasAAAA = (ip6 != null && ip6.length == 16);
        if (!hasA && !hasAAAA) return new byte[0];

        boolean sendA = wantA && hasA;
        boolean sendAAAA = wantAAAA && hasAAAA;
        int anCount = (sendA ? 1 : 0) + (sendAAAA ? 1 : 0);
        int arCount = (anCount > 0) ? 1 : 0;
        if (anCount == 0) {
            // 仅请求了本网卡不存在的记录类型：在 Answer 中返回 NSEC 声明实际存在的类型
            anCount = 1;
            arCount = 0;
        }

        ByteArrayOutputStream out = new ByteArrayOutputStream(160);
        int id = unicast ? txId : 0;
        writeU16(out, id);
        writeU16(out, 0x8400); // QR=1, AA=1, NOERROR
        writeU16(out, 0);      // QDCOUNT=0
        writeU16(out, anCount);
        writeU16(out, 0);      // NSCOUNT=0
        writeU16(out, arCount);

        if (sendA) {
            writeNameOrPtr(out);
            writeU16(out, TYPE_A);
            writeU16(out, 0x8001);
            writeU32(out, 120);
            writeU16(out, 4);
            out.write(ip4, 0, 4);
        }
        if (sendAAAA) {
            writeNameOrPtr(out);
            writeU16(out, TYPE_AAAA);
            writeU16(out, 0x8001);
            writeU32(out, 120);
            writeU16(out, 16);
            out.write(ip6, 0, 16);
        }

        writeNsecRecord(out, hasA, hasAAAA);
        return out.toByteArray();
    }

    private static void writeNameOrPtr(ByteArrayOutputStream out) {
        if (out.size() > 12) {
            writeU16(out, 0xC00C);
        } else {
            writeFqdn(out);
        }
    }

    private static void writeNsecRecord(ByteArrayOutputStream out, boolean hasA, boolean hasAAAA) {
        writeNameOrPtr(out);
        writeU16(out, TYPE_NSEC);
        writeU16(out, 0x8001); // IN + cache-flush
        writeU32(out, 120);
        // RDATA: Next Domain Name (touareg.local.) + Type Bit Map (Window 0)
        // Type A = 1 -> byte 0 bit 1 = 0x40; Type AAAA = 28 -> byte 3 bit 4 = 0x08
        ByteArrayOutputStream rdata = new ByteArrayOutputStream(28);
        writeFqdn(rdata);
        rdata.write(0x00); // window block 0
        if (hasAAAA) {
            rdata.write(0x04); // bitmap length 4 bytes (covers types 0..31)
            rdata.write(hasA ? 0x40 : 0x00);
            rdata.write(0x00);
            rdata.write(0x00);
            rdata.write(0x08); // bit 28 (Type AAAA = 28)
        } else {
            rdata.write(0x01); // bitmap length 1 byte
            rdata.write(0x40); // bit 1 (Type A = 1)
        }
        byte[] rb = rdata.toByteArray();
        writeU16(out, rb.length);
        out.write(rb, 0, rb.length);
    }

    private static void writeFqdn(ByteArrayOutputStream out) {
        byte[] l1 = HOST_LABEL.getBytes();
        byte[] l2 = "local".getBytes();
        out.write(l1.length);
        out.write(l1, 0, l1.length);
        out.write(l2.length);
        out.write(l2, 0, l2.length);
        out.write(0);
    }

    static String decodeDnsName(byte[] data, int pktOff, int pktLen, int[] posRef) {
        StringBuffer sb = new StringBuffer(32);
        int pos = posRef[0];
        int end = pktOff + pktLen;
        boolean jumped = false;
        int nextPosAfter = pos;
        int hops = 0;

        while (pos < end && hops < 16) {
            int labelLen = data[pos] & 0xFF;
            if (labelLen == 0) {
                if (!jumped) nextPosAfter = pos + 1;
                posRef[0] = nextPosAfter;
                return sb.toString();
            }
            if ((labelLen & 0xC0) == 0xC0) {
                if (pos + 1 >= end) return null;
                int ptr = ((labelLen & 0x3F) << 8) | (data[pos + 1] & 0xFF);
                if (!jumped) {
                    nextPosAfter = pos + 2;
                    jumped = true;
                }
                pos = pktOff + ptr;
                hops++;
                continue;
            }
            pos++;
            if (pos + labelLen > end) return null;
            if (sb.length() > 0) sb.append('.');
            for (int i = 0; i < labelLen; i++) {
                sb.append((char) (data[pos + i] & 0xFF));
            }
            pos += labelLen;
        }
        return null;
    }

    static int readU16(byte[] b, int off) {
        return ((b[off] & 0xFF) << 8) | (b[off + 1] & 0xFF);
    }

    private static void writeU16(ByteArrayOutputStream out, int v) {
        out.write((v >> 8) & 0xFF);
        out.write(v & 0xFF);
    }

    private static void writeU32(ByteArrayOutputStream out, int v) {
        out.write((v >> 24) & 0xFF);
        out.write((v >> 16) & 0xFF);
        out.write((v >> 8) & 0xFF);
        out.write(v & 0xFF);
    }
}
