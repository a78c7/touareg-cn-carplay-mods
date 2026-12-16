package vwcn;
import de.esolutions.fw.comm.asi.navigation.esoposproviderfull.impl.EsoPosProviderFullProxy;
import java.io.File;
import java.io.FileWriter;

public class AltitudeTest {
    public static class PosStruct {
        public float elevation;
        public float elevationStdDev;
        public PosStruct(float e, float s) { elevation = e; elevationStdDev = s; }
    }

    static int count;
    static final int NONE = Integer.MIN_VALUE;
    static void check(boolean b) {
        count++;
        if (!b) throw new AssertionError("check " + count + " " + OriginalGps.reason());
    }
    static String wrap(String p) {
        int sum = 0;
        for (int i = 0; i < p.length(); i++) sum ^= p.charAt(i);
        return "$" + p + "*" + Integer.toHexString(256 + sum).substring(1) + "\r\n";
    }
    static String frame(String talker, String time, String value) {
        return wrap(talker + "," + time + ".00,4807.038000,N,01131.000000,E,1,08,0.9," + value + ",M,,M,,");
    }
    static String frame(String time, String value) {
        return frame("GPGGA", time, value);
    }
    static void send(String t, String h) {
        EsoPosProviderFullProxy.latest.listener.updatePosition(null, new String[] { frame(t, h) });
    }
    static void expect(int v) { check(Altitude.current() == v); }
    static void rejected(String s, String reason) {
        Gga g = new Gga(new String[] { s });
        check(g.metres == NONE && reason.equals(g.reason));
    }
    static void accepted(String[] lines, int metres) {
        Gga g = new Gga(lines);
        check(g.metres == metres && "valid".equals(g.reason));
    }
    static void writeWired(File f, long sec, int metres) throws Exception {
        FileWriter fw = new FileWriter(f, false);
        try {
            String s = Long.toString(sec);
            while (s.length() < 10) s = "0" + s;
            String v = Integer.toString(metres + 1000);
            while (v.length() < 4) v = "0" + v;
            fw.write(s + " " + v + "\n");
        } finally {
            fw.close();
        }
    }

    public static void main(String[] args) throws Exception {
        Log.setAsyncMode(true);
        MonoTick.ticks = 160;
        // 1. 初始未收到 updateState(-1) 时不应死锁，且移除 priming 后首帧有效 GGA 立即上屏
        EsoPosProviderFullProxy.autoUpdateState = false;
        OriginalGps.poll(16000);
        EsoPosProviderFullProxy p = EsoPosProviderFullProxy.latest;
        check(p != null && !p.configured);
        p.alive = true;
        OriginalGps.poll(17000);
        check(p.configured && p.subscribed);
        // 传入含 elevation 的 sPosition 结构体：仅打诊断日志，绝不混入发布值
        p.listener.updatePosition(new PosStruct(888.5f, 2.1f), new String[] { "$GPRMC,000000,A*00" });
        expect(NONE);
        send("235958", "12.0"); expect(12);
        send("235959", "0.0"); expect(0);
        send("000000", "-14.7"); expect(-15);
        send("235959", "28.0"); expect(-15); // 倒序 UTC 不更新
        MonoTick.ticks += 29;
        send("000000", "39.0"); expect(-15); // 重复 UTC 不续期
        MonoTick.ticks++; expect(NONE);       // GPS 3s TTL 过期

        // 2. DSI 回退 30s TTL：驻车超过 3s 仍有效，30s 后才过期，且过滤国行压零 0m
        Altitude.position(99, 2, 12); expect(99);
        MonoTick.ticks += 200; // +20s < 30s
        expect(99);
        send("000001", "3.2"); expect(3);    // GPS 优先级高于 DSI
        send("000002", ""); expect(99);       // GPS 无效后回退到仍有效的 DSI
        MonoTick.ticks += 100; // 累计 +30s >= 30s
        expect(NONE);
        Altitude.position(0, 2, 12); expect(NONE);
        Altitude.position(-13, 2, 8); expect(-13);
        Altitude.position(45, 0, 0); expect(NONE);

        // 3. updateState 完整状态机：0/3/4 暂停并清零，1(READY)/2(RUNNING) 恢复消费
        send("000003", "40.0"); expect(40);
        p.listener.updateState(3); expect(NONE);
        check("inactive:3".equals(OriginalGps.reason()));
        send("000004", "44"); expect(NONE);
        p.listener.updateState(1);
        check("ready".equals(OriginalGps.reason()));
        send("000005", "45"); expect(45);
        p.listener.updateState(0); expect(NONE);
        send("000006", "46"); expect(NONE);
        p.listener.updateState(4); expect(NONE);
        p.listener.updateState(2);
        check("running".equals(OriginalGps.reason()));
        send("000007", "20"); expect(20);

        // 4. isError() 诊断记录 getLifecycle().getErrorCode() (err=14) 与 15s->30s->60s->120s 退避
        check(OriginalGps.retryBackoffMs(1) == 15000L);
        check(OriginalGps.retryBackoffMs(2) == 30000L);
        check(OriginalGps.retryBackoffMs(3) == 60000L);
        check(OriginalGps.retryBackoffMs(4) == 120000L);
        check(OriginalGps.retryBackoffMs(8) == 120000L);

        p.lifecycle.errorCode = 14;
        p.error = true;
        OriginalGps.poll(20000);
        expect(NONE);
        check(p.closed);
        check("offline:err=14".equals(OriginalGps.reason()));
        // 第 1 次失败退避 15s (20000 + 15000 = 35000)
        OriginalGps.poll(34999); check(p == EsoPosProviderFullProxy.latest);
        OriginalGps.poll(35000);
        EsoPosProviderFullProxy q = EsoPosProviderFullProxy.latest;
        check(q != p);
        // 第 2 次失败：connectAsync=false 抛 IllegalStateException -> 退避 30s
        q.error = true;
        q.lifecycle.errorCode = 14;
        OriginalGps.poll(36000);
        check(q.closed);
        OriginalGps.poll(65999); check(q == EsoPosProviderFullProxy.latest);
        EsoPosProviderFullProxy.connectShouldFail = true;
        OriginalGps.poll(66000);
        check(OriginalGps.reason().indexOf("IllegalStateException") >= 0);
        EsoPosProviderFullProxy.connectShouldFail = false;
        // 第 3 次失败后退避 60s (66000 + 60000 = 126000)
        OriginalGps.poll(125999);
        EsoPosProviderFullProxy beforeRetry = EsoPosProviderFullProxy.latest;
        OriginalGps.poll(126000);
        EsoPosProviderFullProxy r = EsoPosProviderFullProxy.latest;
        check(r != beforeRetry);
        EsoPosProviderFullProxy.autoUpdateState = true;
        r.alive = true;
        OriginalGps.poll(127000);
        // 旧 proxy 回调必须被忽略
        p.listener.updatePosition(null, new String[] { frame("000010", "333") });
        expect(NONE);
        // 新会话首帧即生效（无 priming 吞首帧），且重置退避计数
        send("111111", "123.0"); expect(123);
        send("111112", "-0.5"); expect(-1);
        OriginalGps.stop(); expect(NONE); check(r.closed);

        // 5. Gga 多星系/北斗/多行拆分/quality=6/HDOP<=8.0 与空 HDOP 校验
        String base = "GPGGA,123456.00,4807.038000,N,01131.000000,E,1,08,0.9,22.0,M,,M,,";
        accepted(new String[] { wrap(base.replace(",1,08", ",6,08")) }, 22);       // quality=6 惯导放行
        rejected(wrap(base.replace(",1,08", ",0,08")), "quality");
        rejected(wrap(base.replace(",08,", ",03,")), "satellites");
        accepted(new String[] { wrap(base.replace("0.9", "6.0")) }, 22);          // HDOP 6.0 放行
        accepted(new String[] { wrap(base.replace("0.9", "8.0")) }, 22);          // HDOP 8.0 边界放行
        accepted(new String[] { wrap(base.replace(",0.9,", ",,")) }, 22);         // 空 HDOP 兼容
        rejected(wrap(base.replace("0.9", "8.1")), "precision");                  // >8.0 拒收
        rejected(wrap(base.replace("0.9", "0.0")), "precision");
        rejected(wrap(base.replace("22.0", "")), "height");
        rejected(wrap(base.replace("22.0", "9000")), "height");
        rejected(wrap(base.replace("22.0", "NaN")), "height");
        rejected(wrap(base.replace("123456", "126060")), "time");
        rejected(wrap(base.replace("4807", "4860")), "coordinate");
        rejected(wrap(base.replace(",M,", ",F,")), "unit");
        rejected(wrap(base).replace("22.0", "21.0"), "checksum");
        rejected("$" + base, "format");
        // 同帧含 $GPGGA + $GNGGA 不再误判 "multiple"，优先选 $GNGGA
        String gp100 = frame("GPGGA", "123456", "100.0");
        String gn105 = frame("GNGGA", "123456", "105.0");
        accepted(new String[] { gp100, gn105 }, 105);
        accepted(new String[] { gn105, gp100 }, 105);
        accepted(new String[] { gp100, frame("GPGGA", "123457", "102.0") }, 102);
        // 北斗 $BDGGA / $GBGGA + 坏帧不覆盖好帧
        String bd88 = frame("BDGGA", "123456", "88.0");
        String gb77 = frame("GBGGA", "123456", "77.0");
        accepted(new String[] { bd88 }, 88);
        accepted(new String[] { gb77 }, 77);
        accepted(new String[] { wrap(base.replace(",1,08", ",0,08")), bd88 }, 88);
        // 单字符串内带 \r\n 的多句 NMEA 拆分
        String packed = "$GPRMC,123456.00,A,4807.038,N,01131.000,E,0.0,0.0,161226,,,A*7A\r\n"
            + gn105 + "$GPGSV,1,1,04*79\r\n";
        accepted(new String[] { packed }, 105);
        check(new Gga(null).metres == NONE);

        // 6. 有线 wired 读端 5s 补偿窗口 + 合法 0m 海拔
        File tmpWired = File.createTempFile("vwcn_gga_alt_test_", ".state");
        File prevWired = Altitude.wiredFile;
        try {
            Altitude.wiredFile = tmpWired;
            long nowSec = System.currentTimeMillis() / 1000L;
            writeWired(tmpWired, nowSec - 1, 50);
            Altitude.readWired(MonoTick.nowMs()); // priming 第一帧
            expect(NONE);
            writeWired(tmpWired, nowSec, 0);      // 第 2 帧合法 0m
            Altitude.readWired(MonoTick.nowMs());
            expect(0);
            // 3.5s 整秒截断场景（< 5s 窗）仍有效，不闪烁
            writeWired(tmpWired, nowSec - 3, 66);
            Altitude.readWired(MonoTick.nowMs());
            expect(66);
            // 超过 5s 窗过期
            writeWired(tmpWired, nowSec - 6, 77);
            Altitude.readWired(MonoTick.nowMs());
            expect(NONE);
        } finally {
            Altitude.wiredFile = prevWired;
            tmpWired.delete();
        }

        System.out.println("AltitudeTest PASS " + count + " checks");
    }
}
