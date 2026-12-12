/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import java.io.File;
import java.io.FileOutputStream;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;

/**
 * 基于车机 lo0 放行规则（pass quick on lo0 all）的轻量无连接 UDP 状态桥（127.0.0.1:47201）。
 *
 * 协议帧格式（UTF-8 单包，严格 < 1024B）：
 *   - D <seq> <dash_line>   遥测状态行（由 Dash 经 vwcn-io 发送）
 *   - M <seq> <media_kv>    媒体元数据块（由 MediaBridge 经 vwcn-io 发送，含 END=1 哨兵）
 *   - K <seq> <cmd>         按键命令（zoomin/zoomout/siri，发往 clusterd 统一单写者转交）
 *
 * 向后兼容自动回退：
 *   - 当 /dev/shmem/touareg_dash_shm 存在时，说明新版 clusterd 已启用 SHM+UDP 通道，
 *     仅走 UDP（避免与 clusterd 双写 /tmp/dash.state 产生竞态）；
 *   - 当 SHM 不存在时（兼容旧版 clusterd 或仅装 netd），自动回退单次原地写文件。
 */
final class UdpBridge {
    static final int PORT = 47201;
    static final int MAX_PACKET_BYTES = 1020; // 严格 < 1024B 单包上限
    static final String SHM_PATH = "/dev/shmem/touareg_dash_shm";
    static final String CMD_FALLBACK_PATH = "/tmp/cl_alt_cmd";

    private static final Object SOCK_LOCK = new Object();
    private static DatagramSocket sock;
    private static InetAddress loopback;
    private static volatile boolean shmPresent;
    private static boolean shmCheckedOnce;
    private static long lastShmCheckMs;
    private static long lastErrLogMs;
    private static int cmdSeq;

    private UdpBridge() {}

    /** 刷新并返回 /dev/shmem/touareg_dash_shm 是否存在（节流每 1s 检测一次）。 */
    static boolean isShmPresent() {
        long now = MonoTick.nowMs();
        if (!shmCheckedOnce || (now - lastShmCheckMs) >= 1000L) {
            lastShmCheckMs = now;
            boolean exists = new File(SHM_PATH).exists();
            if (!shmCheckedOnce || exists != shmPresent) {
                shmCheckedOnce = true;
                shmPresent = exists;
                Log.log("udp: shm " + SHM_PATH + " present=" + (exists ? 1 : 0));
            }
        }
        return shmPresent;
    }

    /** 发送遥测 D 包。返回 true 表示已通过 UDP 成功发出。 */
    static boolean sendDash(long seq, String dashLine) {
        if (dashLine == null || dashLine.length() == 0) return false;
        StringBuffer sb = new StringBuffer(dashLine.length() + 24);
        sb.append("D ").append(seq).append(' ').append(dashLine);
        return sendRaw(sb.toString());
    }

    /** 发送媒体 M 包（调用方需已裁剪确保整包 UTF-8 < 1024B 且含 END=1）。 */
    static boolean sendMedia(int seq, String mediaKv) {
        if (mediaKv == null || mediaKv.length() == 0) return false;
        StringBuffer sb = new StringBuffer(mediaKv.length() + 24);
        sb.append("M ").append(seq).append(' ').append(mediaKv);
        return sendRaw(sb.toString());
    }

    /** 发送按键命令 K 包；若 SHM 不存在或 UDP 发送失败，自动回退写 /tmp/cl_alt_cmd。 */
    static void sendCmd(String cmd) {
        if (cmd == null || cmd.length() == 0) return;
        int seq;
        synchronized (SOCK_LOCK) {
            seq = ++cmdSeq;
        }
        if (isShmPresent()) {
            StringBuffer sb = new StringBuffer(cmd.length() + 24);
            sb.append("K ").append(seq).append(' ').append(cmd);
            if (sendRaw(sb.toString())) return;
        }
        writeFallbackFile(CMD_FALLBACK_PATH, cmd + "\n");
    }

    static boolean writeFallbackFile(String path, String content) {
        FileOutputStream fos = null;
        try {
            byte[] data = content.getBytes("UTF-8");
            fos = new FileOutputStream(path, false);
            fos.write(data);
            fos.flush();
            return true;
        } catch (Throwable t) {
            return false;
        } finally {
            if (fos != null) {
                try { fos.close(); } catch (Throwable ig) {}
            }
        }
    }

    private static boolean sendRaw(String msg) {
        try {
            byte[] data = msg.getBytes("UTF-8");
            int len = data.length;
            if (len > MAX_PACKET_BYTES) {
                // 极罕见超长包保护：按字节边界截断到最后一个完整 UTF-8 字符起点
                len = MAX_PACKET_BYTES;
                while (len > 0 && (data[len] & 0xC0) == 0x80) {
                    len--;
                }
                if (len <= 0) return false;
            }
            synchronized (SOCK_LOCK) {
                if (loopback == null) {
                    loopback = InetAddress.getByName("127.0.0.1");
                }
                if (sock == null) {
                    sock = new DatagramSocket();
                }
                DatagramPacket pkt = new DatagramPacket(data, len, loopback, PORT);
                sock.send(pkt);
            }
            return true;
        } catch (Throwable t) {
            long now = MonoTick.nowMs();
            if ((now - lastErrLogMs) >= 10000L) {
                lastErrLogMs = now;
                Log.log("udp: send failed: " + t);
            }
            close();
            return false;
        }
    }

    static void close() {
        synchronized (SOCK_LOCK) {
            if (sock != null) {
                try { sock.close(); } catch (Throwable ig) {}
                sock = null;
            }
        }
    }
}
