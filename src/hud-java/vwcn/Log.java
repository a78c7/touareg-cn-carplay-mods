/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;

/**
 * 轻量异步有界滚动日志（/tmp/vwcn.log，严格上限 256KB，零 HMI 依赖）。
 *
 * 设计要点：
 * 1. 正常运行期（asyncMode == true）log() 仅在微秒级内存环形缓冲内入队，
 *    绝不做文件 I/O，避免全局大锁卡死 DSI 回调线程；
 * 2. 由 vwcn-io 线程每 100ms 批量落盘（/tmp 位于 QNX /dev/shmem 内存盘，无 rename()）；
 * 3. 超出 256KB 时原地截留尾部 128KB（对齐换行符），既严格有界又不丢近期排障现场。
 */
public final class Log {
    static final String LOG = "/tmp/vwcn.log";
    private static final long LOG_MAX = 262144L;      // 256 KB
    private static final int KEEP_TAIL = 131072;      // 滚动时保留尾部 128 KB
    private static final int Q_CAP = 128;

    private static final Object Q_LOCK = new Object();
    private static final Object FILE_LOCK = new Object();
    private static final String[] Q = new String[Q_CAP];
    private static int qHead;
    private static int qTail;
    private static int qCount;
    private static int qDropped;
    private static volatile boolean asyncMode;

    private Log() {}

    static void setAsyncMode(boolean on) {
        asyncMode = on;
    }

    public static void log(String msg) {
        if (msg == null) msg = "null";
        StringBuffer sb = new StringBuffer(msg.length() + 24);
        sb.append(System.currentTimeMillis()).append(' ').append(msg).append('\n');
        String line = sb.toString();

        if (!asyncMode) {
            writeBytes(line);
            return;
        }
        synchronized (Q_LOCK) {
            if (qCount >= Q_CAP) {
                // 队列满时丢弃最旧一条并计数，永不阻塞调用线程
                qHead = (qHead + 1) % Q_CAP;
                qCount--;
                qDropped++;
            }
            Q[qTail] = line;
            qTail = (qTail + 1) % Q_CAP;
            qCount++;
        }
    }

    /** 由 vwcn-io 线程周期调用，一次性取出所有待写日志并在锁外批量写盘。 */
    static void flushBatch() {
        String batch = drainQueue();
        if (batch != null) {
            writeBytes(batch);
        }
    }

    /** 启动早退（safe_mode）或退出收尾时调用，强制同步刷空队列。 */
    static void flushNow() {
        flushBatch();
    }

    private static String drainQueue() {
        synchronized (Q_LOCK) {
            if (qCount == 0 && qDropped == 0) return null;
            StringBuffer sb = new StringBuffer(qCount * 64 + 64);
            if (qDropped > 0) {
                sb.append(System.currentTimeMillis())
                  .append(" log: dropped ").append(qDropped).append(" lines (queue full)\n");
                qDropped = 0;
            }
            while (qCount > 0) {
                sb.append(Q[qHead]);
                Q[qHead] = null;
                qHead = (qHead + 1) % Q_CAP;
                qCount--;
            }
            return sb.toString();
        }
    }

    private static void writeBytes(String text) {
        if (text == null || text.length() == 0) return;
        synchronized (FILE_LOCK) {
            FileOutputStream fos = null;
            try {
                byte[] data = text.getBytes("UTF-8");
                File f = new File(LOG);
                long curLen = f.exists() ? f.length() : 0L;
                if (curLen + data.length > LOG_MAX) {
                    byte[] tail = readTailAligned(f, KEEP_TAIL);
                    fos = new FileOutputStream(LOG, false);
                    if (tail != null && tail.length > 0) {
                        fos.write(tail);
                    }
                    fos.write(data);
                } else {
                    fos = new FileOutputStream(LOG, true);
                    fos.write(data);
                }
            } catch (Throwable t) {
                // 日志落盘失败时静默吞掉，绝不反抛影响业务
            } finally {
                if (fos != null) {
                    try { fos.close(); } catch (Throwable ig) {}
                }
            }
        }
    }

    private static byte[] readTailAligned(File f, int maxTail) {
        if (!f.exists()) return null;
        long len = f.length();
        if (len <= 0L) return null;
        FileInputStream fis = null;
        try {
            long skip = len > maxTail ? (len - maxTail) : 0L;
            int toRead = (int) (len - skip);
            if (toRead <= 0) return null;
            fis = new FileInputStream(f);
            long skipped = 0L;
            while (skipped < skip) {
                long s = fis.skip(skip - skipped);
                if (s <= 0L) break;
                skipped += s;
            }
            byte[] buf = new byte[toRead];
            int off = 0;
            while (off < toRead) {
                int r = fis.read(buf, off, toRead - off);
                if (r <= 0) break;
                off += r;
            }
            if (off <= 0) return null;
            int start = 0;
            if (skip > 0L) {
                // 对齐到下一行首，避免半行乱码
                for (int i = 0; i < off; i++) {
                    if (buf[i] == '\n') {
                        start = i + 1;
                        break;
                    }
                }
            }
            if (start >= off) return null;
            byte[] out = new byte[off - start];
            System.arraycopy(buf, start, out, 0, out.length);
            return out;
        } catch (Throwable t) {
            return null;
        } finally {
            if (fis != null) {
                try { fis.close(); } catch (Throwable ig) {}
            }
        }
    }
}
