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
 * 纯 Java 1.4（J9 -jcl:foun11 兼容）轻量级 RFC 6762 mDNS / Bonjour 应答器。
 *
 * 目标：
 *   - 在车机 CarPlay 专用网卡（无线 bcm0/bcm1、有线 carplay0）上响应 `touareg.local.` 解析；
 *   - 无论每台途锐分配的是何种 10.x.y.1（无线）或 169.254.x.y（有线）地址，iPhone 均可免配置直连
 *     `http://touareg.local:6001`；
 *   - 仅应答来自 CarPlay 专用网卡的查询，不向车外公共 Wi-Fi（bcm2）或 4G（ecm0）广播；
 *   - 同时提供实时 CarPlay 网卡子网判断（供 VoiceHttpServer 做物理网卡隔离）。
 */
final class MdnsResponder implements Runnable {
    static final String HOST_LABEL = "touareg";
    static final String FQDN_LOWER = "touareg.local";
    private static final String MDNS_GROUP = "224.0.0.251";
    private static final int MDNS_PORT = 5353;
    private static final int TYPE_A = 1;
    private static final int TYPE_AAAA = 28;
    private static final int TYPE_NSEC = 47;
    private static final int TYPE_ANY = 255;

    private volatile boolean stopFlag = false;
    private MulticastSocket sock = null;
    private Thread thread = null;

    // 实时缓存的 CarPlay 专用接口 IPv4 列表（元素为 LocalIf）
    private final Object ifLock = new Object();
    private Vector carplayIfs = new Vector();
    private final Hashtable joinedIfNames = new Hashtable();

    static final class LocalIf {
        final String name;
        final NetworkInterface nif;
        final byte[] ip4;
        final InetAddress addr;

        LocalIf(String name, NetworkInterface nif, byte[] ip4, InetAddress addr) {
            this.name = name;
            this.nif = nif;
            this.ip4 = ip4;
            this.addr = addr;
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
        if (thread != null) {
            try { thread.interrupt(); } catch (Throwable ignored) {}
            thread = null;
        }
    }

    /**
     * 判断访问客户端是否来自本车 CarPlay 私有链路（无线 bcm0/bcm1、有线 carplay0、或本机 127.0.0.1）。
     */
    boolean isCarPlayPeer(InetAddress peer) {
        if (peer == null) return false;
        String ip = peer.getHostAddress();
        if (ip == null) return false;
        if ("127.0.0.1".equals(ip)) return true;

        byte[] pBytes = peer.getAddress();
        if (pBytes == null || pBytes.length != 4) return false;

        int b0 = pBytes[0] & 0xFF;
        int b1 = pBytes[1] & 0xFF;
        int b2 = pBytes[2] & 0xFF;

        // 1) 与当前实时扫描到的 CarPlay 网卡同子网（/24 对 10.x，/16 对 169.254.x）
        synchronized (ifLock) {
            for (int i = 0; i < carplayIfs.size(); i++) {
                LocalIf lif = (LocalIf) carplayIfs.elementAt(i);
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

    /**
     * 返回当前 CarPlay 接口摘要（用于 /caps 和日志诊断）。
     */
    String describeCarPlayInterfaces() {
        refreshInterfaces(null);
        StringBuffer sb = new StringBuffer();
        synchronized (ifLock) {
            for (int i = 0; i < carplayIfs.size(); i++) {
                LocalIf lif = (LocalIf) carplayIfs.elementAt(i);
                if (i > 0) sb.append(", ");
                sb.append(lif.name).append('=').append(lif.addr.getHostAddress());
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

            refreshInterfaces(ms);
            VoiceLog.log("MdnsResponder listening on UDP " + MDNS_PORT + " for " + FQDN_LOWER
                + " ifs=[" + describeCarPlayInterfaces() + "]");

            byte[] buf = new byte[1500];
            long lastScanMs = System.currentTimeMillis();

            while (!stopFlag && !ClimateController.isBypassed()) {
                long now = System.currentTimeMillis();
                if (now - lastScanMs >= 5000L || now < lastScanMs) {
                    lastScanMs = now;
                    refreshInterfaces(ms);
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
                    handlePacket(ms, groupAddr, pkt);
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
            VoiceLog.log("MdnsResponder stopped");
        }
    }

    private void refreshInterfaces(MulticastSocket ms) {
        Vector found = new Vector();
        try {
            Enumeration ifs = NetworkInterface.getNetworkInterfaces();
            InetSocketAddress mcastSockAddr = (ms != null)
                ? new InetSocketAddress(InetAddress.getByName(MDNS_GROUP), MDNS_PORT)
                : null;
            while (ifs != null && ifs.hasMoreElements()) {
                NetworkInterface nif = (NetworkInterface) ifs.nextElement();
                String name = nif.getName();
                if (!isCarPlayInterfaceName(name)) continue;

                Enumeration addrs = nif.getInetAddresses();
                while (addrs != null && addrs.hasMoreElements()) {
                    InetAddress addr = (InetAddress) addrs.nextElement();
                    if (!(addr instanceof Inet4Address)) continue;
                    byte[] raw = addr.getAddress();
                    if (raw == null || raw.length != 4) continue;
                    int b0 = raw[0] & 0xFF;
                    if (b0 == 127 || b0 == 0) continue;

                    LocalIf lif = new LocalIf(name, nif, raw, addr);
                    found.addElement(lif);

                    if (ms != null && mcastSockAddr != null) {
                        String key = name + ":" + addr.getHostAddress();
                        if (!joinedIfNames.containsKey(key)) {
                            try {
                                ms.joinGroup(mcastSockAddr, nif);
                                joinedIfNames.put(key, Boolean.TRUE);
                                VoiceLog.log("MdnsResponder joined 224.0.0.251 on " + key);
                            } catch (Throwable jErr) {
                                // 部分 QNX 驱动支持按默认组加入
                                try {
                                    ms.joinGroup(InetAddress.getByName(MDNS_GROUP));
                                    joinedIfNames.put(key, Boolean.TRUE);
                                    VoiceLog.log("MdnsResponder joined default group for " + key);
                                } catch (Throwable ignored) {}
                            }
                        }
                    }
                }
            }
        } catch (Throwable t) {
            VoiceLog.log("MdnsResponder scan err: " + t);
        }

        synchronized (ifLock) {
            carplayIfs = found;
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

    private void handlePacket(MulticastSocket ms, InetAddress groupAddr, DatagramPacket pkt) throws Exception {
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
                if (qtype == TYPE_A || qtype == TYPE_ANY) wantA = true;
                else if (qtype == TYPE_AAAA) wantAAAA = true;
            }
        }

        if (!wantA && !wantAAAA) return;

        LocalIf matched = pickLocalInterfaceForPeer(peer);
        if (matched == null) return;

        byte[] resp = buildMdnsResponse(txId, matched.ip4, wantA, wantAAAA, wantUnicast);
        if (wantUnicast) {
            DatagramPacket upkt = new DatagramPacket(resp, resp.length, peer, pkt.getPort());
            ms.send(upkt);
        }
        // 标准 mDNS 同时也通过匹配接口发一条多播应答（端口 5353 时）
        if (pkt.getPort() == MDNS_PORT) {
            try {
                ms.setInterface(matched.addr);
            } catch (Throwable ignored) {}
            DatagramPacket mpkt = new DatagramPacket(resp, resp.length, groupAddr, MDNS_PORT);
            ms.send(mpkt);
        }
    }

    private LocalIf pickLocalInterfaceForPeer(InetAddress peer) {
        byte[] pb = (peer != null) ? peer.getAddress() : null;
        synchronized (ifLock) {
            if (carplayIfs.size() == 0) return null;
            if (pb != null && pb.length == 4) {
                int p0 = pb[0] & 0xFF;
                int p1 = pb[1] & 0xFF;
                int p2 = pb[2] & 0xFF;
                for (int i = 0; i < carplayIfs.size(); i++) {
                    LocalIf lif = (LocalIf) carplayIfs.elementAt(i);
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
     * 构造符合 RFC 6762 的 mDNS 应答包（静态可独立单测）。
     * - 当查询 A/ANY：Answer 带 A 记录 + Additional 带 NSEC（仅声明 A 存在，消除 iOS 等 AAAA 5 秒超时）；
     * - 当仅查询 AAAA：Answer 带 NSEC（告知无 AAAA），iOS 立即用 A 记录直连。
     */
    static byte[] buildMdnsResponse(int txId, byte[] ip4, boolean includeA, boolean onlyAAAA, boolean unicast) {
        ByteArrayOutputStream out = new ByteArrayOutputStream(128);
        int id = unicast ? txId : 0;
        writeU16(out, id);
        writeU16(out, 0x8400); // QR=1, AA=1, NOERROR
        writeU16(out, 0);      // QDCOUNT=0
        writeU16(out, 1);      // ANCOUNT=1 (either A or NSEC)
        writeU16(out, 0);      // NSCOUNT=0
        writeU16(out, includeA ? 1 : 0); // ARCOUNT=1 (NSEC) when A is in Answer

        if (includeA) {
            // Answer: touareg.local. IN A <ip4> (TTL=120, cache-flush=0x8001)
            writeFqdn(out);
            writeU16(out, TYPE_A);
            writeU16(out, 0x8001);
            writeU32(out, 120);
            writeU16(out, 4);
            out.write(ip4, 0, 4);

            // Additional: NSEC declaring ONLY Type A (bit 1 -> 0x40 in window 0)
            writeNsecRecord(out);
        } else {
            // Answer: NSEC declaring ONLY Type A exists (so AAAA negative-cached immediately)
            writeNsecRecord(out);
        }
        return out.toByteArray();
    }

    private static void writeNsecRecord(ByteArrayOutputStream out) {
        // Name pointer to offset 12 (0xC00C) if already written, else full name
        if (out.size() > 12) {
            writeU16(out, 0xC00C);
        } else {
            writeFqdn(out);
        }
        writeU16(out, TYPE_NSEC);
        writeU16(out, 0x8001); // IN + cache-flush
        writeU32(out, 120);
        // RDATA: Next Domain Name (touareg.local.) + Type Bit Map (Window 0, Len 1, 0x40 = Type A)
        ByteArrayOutputStream rdata = new ByteArrayOutputStream(24);
        writeFqdn(rdata);
        rdata.write(0x00); // window block 0
        rdata.write(0x01); // bitmap length 1 byte
        rdata.write(0x40); // bit 1 (Type A = 1)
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
