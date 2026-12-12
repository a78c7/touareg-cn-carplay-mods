// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
package vwvc;

import java.io.File;
import java.io.FileOutputStream;
import java.io.OutputStreamWriter;

/**
 * 途锐离线语音控车环形日志（Java 1.4 / IBM J9 foun11 兼容）。
 * 日志落在 /tmp/vw_voice_climate.log（内存盘 /dev/shmem），单文件硬上限 256 KB，零闪存磨损。
 */
final class VoiceLog {
    private static final String LOG_PATH = "/tmp/vw_voice_climate.log";
    private static final long MAX_BYTES = 262144L;
    private static final long START_MS = System.currentTimeMillis();
    private static final Object LOCK = new Object();

    static void log(String msg) {
        synchronized (LOCK) {
            OutputStreamWriter osw = null;
            try {
                File f = new File(LOG_PATH);
                boolean append = !(f.exists() && f.length() > MAX_BYTES);
                FileOutputStream fos = new FileOutputStream(f, append);
                osw = new OutputStreamWriter(fos, "UTF-8");
                long elapsed = System.currentTimeMillis() - START_MS;
                osw.write("[" + elapsed + "] " + msg + "\n");
                osw.flush();
            } catch (Throwable ignored) {
            } finally {
                if (osw != null) {
                    try { osw.close(); } catch (Throwable ignored) {}
                }
            }
        }
    }
}
