// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
package vwvc;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.Socket;
import java.net.URLEncoder;
import java.util.Vector;
import org.dsi.ifc.carcomfort.*;
import org.dsi.ifc.carkombi.*;
import org.dsi.ifc.carvehiclestates.*;

/**
 * VWVoiceClimate v1.0 全链路自动化回归测试（在 JDK 8 环境下实跑）。
 * 覆盖：
 *   1. Mock VW DSI 绑定、ViewOptions 多配置车型硬件自适应（双区/低配无通风/高配四区+方向盘加热）
 *   2. 60+ 条中文语音控制、复合句、错字容错、有状态相对调温/调风/调座椅
 *   3. 真实本地 TCP VoiceHttpServer（POST JSON / POST Unicode 转义 / POST 原始文本 / GET UTF-8 URL / /status / /caps / /）
 *   4. CarPlay 物理网卡安全隔离（放行 bcm0/carplay0，拦截 192.168.* 与公网）
 *   5. RFC 6762 mDNS 二进制报文编解码校验（A + NSEC 与 AAAA NSEC 快速应答）
 */
public final class VoiceClimateE2ETest {
    private static int passCount = 0;
    private static int failCount = 0;

    private static void check(String name, boolean cond, String detail) {
        if (cond) {
            passCount++;
        } else {
            failCount++;
            System.out.println("[FAIL] " + name + " -> " + detail);
        }
    }

    public static void main(String[] args) throws Exception {
        // 1. 绑定 Mock DSI（模拟中规常见双区配置：双区、有座椅加热/通风、有 AirCare/EcoAC、无方向盘加热、无后排）
        ClimateController ctrl = new ClimateController();
        boolean bound = ctrl.bindForTest();
        check("DSI bindForTest", bound && ctrl.isReady(), "bound=" + bound);

        MockDsiEnv.pushTouaregCn2ZoneViewOptions();
        MockDsiEnv.pushInitialState(true, 120, 120, 2, 0, 0); // 22.0 C, 22.0 C, fan 2

        // 2. 硬件自适应：无方向盘加热、无后排独立温区
        MockDsiEnv.clearCalls();
        assertReply("无方向盘加热提示", ctrl, "打开方向盘加热", "未配备方向盘加热", 0);
        assertReply("无后排空调提示", ctrl, "后排空调调到24度", "未配备后排", 0);
        assertReply("无后排开关提示", ctrl, "关闭后排空调", "未配备后排", 0);

        // 3. 基础语音控制与复合句
        assertReply("基础座椅加热", ctrl, "在车上打开座椅加热", "主驾座椅加热已调到3档", 1);
        assertReply("开关不误判关", ctrl, "打开座椅加热开关", "主驾座椅加热已调到3档", 1);
        assertReply("后置关座椅加热", ctrl, "座椅加热关了", "主驾座椅加热已关闭", 1);
        assertReply("副驾座椅加热2档", ctrl, "把副驾驶座椅加热调到两档", "副驾座椅加热已调到2档", 1);
        assertReply("主副驾座椅加热", ctrl, "主副驾座椅加热打开", "主驾座椅加热已调到3档，副驾座椅加热已调到3档", 2);
        assertReply("座椅通风", ctrl, "打开座椅通风", "主驾座椅通风已调到3档", 1);
        assertReply("副驾座椅通风1档", ctrl, "副驾座椅通风调到一档", "副驾座椅通风已调到1档", 1);
        assertReply("关闭所有座椅", ctrl, "关闭所有座椅", "座椅加热和通风已全部关闭", 4);

        assertReply("副驾打开并调温", ctrl, "打开副驾驶空调并调节到24度", "副驾温度已设为24度", 1);
        assertReply("副驾半度中文", ctrl, "副驾调到二十三度半", "副驾温度已设为23.5度", 1);
        assertReply("主驾温度", ctrl, "把空调调到22度", "主驾温度已设为22度", 1);
        assertReply("主副驾同设", ctrl, "主副驾空调调到24度", "主驾温度已设为24度，副驾温度已设为24度", 2);
        assertReply("无标点双温区", ctrl, "主驾21.5度副驾24.5度", "主驾温度已设为21.5度，副驾温度已设为24.5度", 2);

        // 4. 有状态相对调温 / 调风 / 调座椅（核心升级！）
        ctrl.setTempAbsolute(1, 220);
        ctrl.setTempAbsolute(2, 220);
        MockDsiEnv.clearCalls();
        assertReply("相对高两度", ctrl, "调高两度", "主驾温度已调高2度，现在24度", 1);
        assertReply("相对低一度半", ctrl, "调低一度半", "主驾温度已调低1.5度，现在22.5度", 1);
        assertReply("相对高半度", ctrl, "温度调高半度", "主驾温度已调高0.5度，现在23度", 1);
        assertReply("相对高一点默认1度", ctrl, "调高一点", "主驾温度已调高1度，现在24度", 1);
        assertReply("副驾相对高两度", ctrl, "副驾调高两度", "副驾温度已调高2度，现在24度", 1);
        assertReply("副驾相对低一度", ctrl, "副驾低一度", "副驾温度已调低1度，现在23度", 1);
        assertReply("调高到26度走绝对", ctrl, "把温度调高到26度", "主驾温度已设为26度", 1);
        ctrl.setTempAbsolute(1, 280);
        MockDsiEnv.clearCalls();
        assertReply("最高温边界", ctrl, "调高两度", "已经是最高28度", 0);

        ctrl.setFanAbsolute(2);
        MockDsiEnv.clearCalls();
        assertReply("风大一点", ctrl, "风大一点", "空调风量已调到3档", 1);
        assertReply("风小两档", ctrl, "风小两档", "空调风量已调到1档", 1);
        assertReply("风速调高到4档走绝对", ctrl, "风速调高到4档", "空调风量已调到4档", 1);
        assertReply("风速5档", ctrl, "风速调到五档", "空调风量已调到5档", 1);
        assertReply("最大风适配7档", ctrl, "风速最大", "空调风量已调到7档", 1);
        assertReply("风速3档中文", ctrl, "把空调风速调到三档", "空调风量已调到3档", 1);

        ctrl.setSeatHeat(1, 3);
        MockDsiEnv.clearCalls();
        assertReply("座椅加热调低一档", ctrl, "座椅加热调低一档", "主驾座椅加热已调到2档", 1);
        assertReply("座椅加热调高到3档走绝对", ctrl, "座椅加热调高到3档", "主驾座椅加热已调到3档", 1);

        // 5. 除雾（含 Siri 错字容错）、吹风方向、A/C、ECO、AirCare、循环、自动、同步、状态
        assertReply("前窗储物容错", ctrl, "打开前窗储物", "前挡除雾已打开", 1);
        assertReply("后窗储物容错", ctrl, "打开后窗储物", "后挡加热已打开", 1);
        assertReply("前后除雾并列", ctrl, "打开前挡除雾和后挡除雾", "前后挡除雾已打开", 2);
        assertReply("关闭除雾", ctrl, "关闭除雾", "前后挡除雾已关闭", 2);
        assertReply("吹脸", ctrl, "调成吹脸", "已调为吹脸", 2);
        assertReply("副驾吹脚", ctrl, "副驾吹脚", "副驾已调为吹脚", 1);
        assertReply("吹脸和吹脚", ctrl, "吹脸和吹脚", "已调为吹脸和吹脚", 2);
        assertReply("吹玻璃", ctrl, "吹挡风玻璃", "已调为吹挡风玻璃", 2);
        assertReply("自动风向", ctrl, "自动风向", "吹风方向已设为自动", 2);
        assertReply("打开空气净化", ctrl, "打开Air Care", "空气净化已打开", 1);
        assertReply("打开节能空调", ctrl, "打开ECO空调", "节能空调已打开", 1);
        assertReply("关闭制冷(A/C)", ctrl, "关闭A/C", "制冷已关闭", 1);
        assertReply("关闭制冷(无斜杠AC)", ctrl, "关闭空调AC", "制冷已关闭", 1);
        assertReply("打开制冷(无斜杠ac)", ctrl, "打开空调ac", "制冷已打开", 1);
        assertReply("关闭制冷(带空格A C)", ctrl, "关掉 A C", "制冷已关闭", 1);
        assertReply("英文含ac词不误伤", ctrl, "play back track", "没听懂", 0);
        assertReply("英文含a c子串不误伤(car)", ctrl, "play a car song", "没听懂", 0);
        assertReply("英文含a c子串不误伤(cold)", ctrl, "extra cold weather", "没听懂", 0);
        assertReply("打开内循环", ctrl, "打开内循环", "内循环已打开", 1);
        assertReply("切换外循环", ctrl, "切换外循环", "外循环已打开", 1);
        assertReply("打开自动空调", ctrl, "打开自动空调", "自动空调已打开", 2);
        assertReply("打开温区同步", ctrl, "打开温区同步", "温区同步已打开", 1);
        assertReply("关闭空调", ctrl, "把空调关了", "空调已关闭", 1);
        assertReply("打开空调", ctrl, "打开空调", "空调已打开", 1);
        assertReply("查询状态", ctrl, "现在空调什么状态", "主驾", 0);

        // 6. 复杂多指令复合句
        assertReply("复合句1", ctrl, "在车上打开座椅加热，把副驾驶空调调到24度", "主驾座椅加热已调到3档，副驾温度已设为24度", 2);
        assertReply("复合句2", ctrl, "关闭座椅加热和座椅通风", "主驾座椅加热已关闭，主驾座椅通风已关闭", 2);
        assertReply("复合句3", ctrl, "打开座椅加热和前窗储物", "主驾座椅加热已调到3档，前挡除雾已打开", 2);
        assertReply("复合句无标点", ctrl, "座椅加热2档副驾24度风速3档", "主驾座椅加热已调到2档，副驾温度已设为24度，空调风量已调到3档", 3);

        // 7. 闲聊不误触发
        assertReply("闲聊不误触", ctrl, "今天天气怎么样", "没听懂", 0);

        // 8. 切换为【低配无座椅通风】与【高配四区+方向盘加热】测试动态自适应
        MockDsiEnv.pushLowSpecNoVentViewOptions();
        assertReply("低配无座椅通风", ctrl, "打开座椅通风", "未配备主驾座椅通风", 0);

        MockDsiEnv.pushHighSpec4ZoneSwhViewOptions();
        assertReply("高配方向盘加热", ctrl, "打开方向盘加热", "方向盘加热已调到3档", 1);
        check("SWH ON writes heating=true step=3",
            MockDsiEnv.calls.toString().indexOf("swh(true,3)") >= 0, MockDsiEnv.calls.toString());
        assertReply("方向盘加热调低一点(3->2)", ctrl, "方向盘加热调低一点", "方向盘加热已调到2档", 1);
        assertReply("方向盘加热关小一点(2->1)", ctrl, "把方向盘加热关小一点", "方向盘加热已调到1档", 1);
        assertReply("方向盘加热调高一点(1->2)", ctrl, "方向盘加热调高一点", "方向盘加热已调到2档", 1);
        assertReply("方向盘加热最高", ctrl, "方向盘加热开到最高", "方向盘加热已调到3档", 1);
        assertReply("方向盘加热最低", ctrl, "方向盘加热调到最低", "方向盘加热已调到1档", 1);
        assertReply("方向盘加热调到2档", ctrl, "方向盘加热2档", "方向盘加热已调到2档", 1);
        // 关键回归（#14-5）：关闭方向盘加热时严禁将 heatingStep 写成 0（必须保留有效 1..3，防止 ECU 拒收关不掉）
        assertReply("关闭方向盘加热", ctrl, "关闭方向盘加热", "方向盘加热已关闭", 1);
        check("SWH OFF writes heating=false with valid step>=1 (never 0)",
            MockDsiEnv.calls.toString().indexOf("swh(false,0)") < 0
            && (MockDsiEnv.calls.toString().indexOf("swh(false,2)") >= 0
                || MockDsiEnv.calls.toString().indexOf("swh(false,1)") >= 0
                || MockDsiEnv.calls.toString().indexOf("swh(false,3)") >= 0),
            MockDsiEnv.calls.toString());
        // 关闭后再调低一档应礼貌提示已关闭且不发非法 0 档
        assertReply("方向盘加热已关再调低", ctrl, "方向盘加热调低一档", "方向盘加热已经关闭", 0);
        // 关机状态下说“调高一点”应从 0 -> 1 档
        assertReply("方向盘加热关机调高一点(0->1)", ctrl, "方向盘加热加一档", "方向盘加热已调到1档", 1);
        // 1 档再减一档应走安全关机（heating=false 且 step>=1）
        assertReply("方向盘加热1档减一档关机", ctrl, "方向盘加热减一档", "方向盘加热已关闭", 1);
        check("SWH rel-down-to-off keeps step>=1",
            MockDsiEnv.calls.toString().indexOf("swh(false,0)") < 0
            && MockDsiEnv.calls.toString().indexOf("swh(false,") >= 0,
            MockDsiEnv.calls.toString());
        assertReply("高配后排24度", ctrl, "后排空调调到24度", "后排温度已设为24度", 3); // ensureRow2On + z3 + z4

        testSpokenPrecision(ctrl);

        // 恢复双区配置做 HTTP 测试
        MockDsiEnv.pushTouaregCn2ZoneViewOptions();

        // 9. 物理网卡安全隔离测试
        MdnsResponder mdns = new MdnsResponder();
        check("CarPlay peer bcm0", mdns.isCarPlayPeer(InetAddress.getByName("10.174.189.2")), "bcm0");
        check("Reject OEM hotspot bcm1", !mdns.isCarPlayPeer(InetAddress.getByName("10.173.189.9")), "bcm1");
        check("Reject OEM hotspot v6 scope bcm1", !mdns.isCarPlayPeerV6Scope("bcm1"), "v6-bcm1");
        check("CarPlay peer wired", mdns.isCarPlayPeer(InetAddress.getByName("169.254.10.20")), "carplay0");
        check("CarPlay peer lo", mdns.isCarPlayPeer(InetAddress.getByName("127.0.0.1")), "lo");
        check("CarPlay peer lo v6", mdns.isCarPlayPeer(InetAddress.getByName("::1")), "lo6");
        check("CarPlay peer wired v6 scope carplay0", mdns.isCarPlayPeerV6Scope("carplay0"), "v6-carplay0");
        check("CarPlay peer wired v6 scope ncm0", mdns.isCarPlayPeerV6Scope("ncm0"), "v6-ncm0");
        check("Reject hotspot v6 scope bcm2", !mdns.isCarPlayPeerV6Scope("bcm2"), "v6-bcm2");
        check("Reject cellular v6 scope ecm0", !mdns.isCarPlayPeerV6Scope("ecm0"), "v6-ecm0");
        check("Reject 192.168 LAN", !mdns.isCarPlayPeer(InetAddress.getByName("192.168.1.100")), "lan");
        check("Reject public IP", !mdns.isCarPlayPeer(InetAddress.getByName("8.8.8.8")), "public");

        // 10. RFC 6762 mDNS 编解码验证
        testMdnsPackets();

        // 11. 真实本地 TCP HTTP Server 端到端测试
        int testPort = 16101;
        VoiceHttpServer srv = new VoiceHttpServer(ctrl, mdns, testPort);
        srv.start();
        Thread.sleep(200L);
        try {
            String ping = httpReq(testPort, "GET", "/ping", null, null);
            check("HTTP /ping", ping.indexOf("200 OK") >= 0 && ping.endsWith("ok"), ping);

            String html = httpReq(testPort, "GET", "/", null, null);
            check("HTTP GET / light page", html.indexOf("200 OK") >= 0 && html.indexOf("途锐 Ultra · 遥控面板") >= 0 && html.indexOf("toggle_map") >= 0 && html.indexOf("/shortcut/ai") >= 0, html);

            String caps = httpReq(testPort, "GET", "/caps", null, null);
            check("HTTP GET /caps JSON", caps.indexOf("\"hasAirCare\":true") >= 0 && caps.indexOf("\"hasRow2\":false") >= 0, caps);

            String postJson = httpReq(testPort, "POST", "/voice", "application/json; charset=utf-8",
                "{\"q\":\"在车上打开座椅加热，把副驾驶空调调到24度\"}");
            check("HTTP POST /voice JSON", postJson.indexOf("主驾座椅加热已调到3档，副驾温度已设为24度") >= 0, postJson);

            String postEsc = httpReq(testPort, "POST", "/voice", "application/json",
                "{\"q\":\"\\u6253\\u5f00\\u524d\\u6321\\u9664\\u96fe\"}");
            check("HTTP POST /voice JSON \\uXXXX", postEsc.indexOf("前挡除雾已打开") >= 0, postEsc);

            String postPlain = httpReq(testPort, "POST", "/voice", "text/plain; charset=utf-8", "副驾调高两度");
            check("HTTP POST /voice plain UTF-8", postPlain.indexOf("副驾温度已调高2度，现在26度") >= 0, postPlain);

            String getEnc = httpReq(testPort, "GET", "/voice?q=" + URLEncoder.encode("风速调到三档", "UTF-8"), null, null);
            check("HTTP GET /voice?q=UTF-8", getEnc.indexOf("空调风量已调到3档") >= 0, getEnc);

            // 12. HTTP/1.1 Keep-Alive 单连接连续复用 15 次 + 并发第二连接无阻塞验证
            testWebRequestGuard(testPort);
            testKeepAliveReuse(testPort);
        } finally {
            srv.stop();
        }

        // 13. PttSiriInterceptor v4 (IntObjectMultimap + $Proxy DialogActivatorManager + KeyHandler 实车字节码行为)
        testPttSiriInterceptor();

        // 14. HomeKit 守护进程启动参数（--iface auto，禁止写死 10.174.189.1）与退避重拉策略校验
        testHomeKitWatchdogConfig();

        // 15. v2.0 全车扩展控车、多意图复合句、驻车联锁、Toast 写入、/snapshot 与 POST /ext 全面测试
        testFullCarV2Extensions(ctrl, mdns);

        // 16. 全车只读 DSI 能力与状态全量体检探针 GET /probe_all_vo 全链路验证
        testProbeAllVo(ctrl, mdns);

        testVehicleHealth(ctrl);
        testReadback();
        testV255AuditFixes(mdns);
        testOwnerPhrasing();
        testV2544AuditRegressions();
        System.out.println("=== VWVoiceClimate E2E: PASS=" + passCount + " FAIL=" + failCount + " ===");
        if (failCount > 0) System.exit(1);
    }

    private static java.lang.reflect.Field fieldOf(Object obj, String key) throws Exception {
        java.lang.reflect.Field f = obj.getClass().getDeclaredField(key);
        f.setAccessible(true);
        return f;
    }

    private static void testReadback() throws Exception {
        for (int mib = 0; mib < 2; mib++) {
            de.vw.mib.asl.framework.api.dsiproxy.DSIProxyFactory.preferMibCarComfort = mib != 0;
            ClimateController ctrl = new ClimateController();
            check("Health readback binding", ctrl.bindForTest(), "bind");
            VehicleExtController ext = ctrl.getExtController();
            VehicleHealth h = (VehicleHealth)fieldOf(ext,"health").get(ext);
            long stale = MonoTick.ms() - 62000L;
            long[] last = (long[])fieldOf(ext,"lastQuery").get(ext);
            check("Missing vs invalid", h.oil(stale).indexOf("暂未收到原车") >= 0, "missing");
            RDKTireDisplayData t = new RDKTireDisplayData();
            t.wheelStates = new RDKWheelStates();
            t.wheelStates.frontLeft = t.wheelStates.frontRight = t.wheelStates.rearLeft = t.wheelStates.rearRight = 23;
            t.requiredWheelPressures = new RDKWheelPressures();
            t.wheelPressures = new RDKWheelPressures();
            t.wheelPressures.frontLeft = 24;
            t.requiredWheelPressures.frontLeft = 25;
            OilLevelData o = new OilLevelData();
            o.oilsystem = true; o.warnings = 4; o.level = 7; o.bargraph = true;
            h.update("updateRDKTireDisplay",new Object[]{t,new Integer(1)},stale);
            h.update("updateOilLevelData",new Object[]{o,new Integer(1)},stale);
            fieldOf(ext,"pdcTrunkTimestamp").setLong(ext,stale);
            fieldOf(ext,"vpsTrunkTimestamp").setLong(ext,stale);
            MockDsiEnv.readTires = t; MockDsiEnv.readOil = o;
            MockDsiEnv.readClose = MockDsiEnv.readOpen = true;
            int count = MockDsiEnv.readCount;
            assertReply("query while driving command ignored",ctrl,"打开空调，胎压正常吗","左前2.4，目标2.5，低0.1",0);
            assertReply("no cache renewal on repeated request",ctrl,"胎压","过期",0);
            ((DSICarVehicleStatesListener)binding(ext,"DSICarVehicleStates")).updateOilLevelData(o,1);
            fieldOf(h,"oilTime").setLong(h,stale);
            assertReply("read oil",ctrl,"机油量多少","原车刻度7",0);
            assertReply("open wins on conflict",ctrl,"后备箱关了吗","后备箱未关",0);
            check("single-use notification released",MockDsiEnv.readCount == count+3
                    && MockDsiEnv.readCount == MockDsiEnv.clearCount,"all temporary notifications");
            check("snapshot unaffected",ext.formatFullSnapshotJson(ctrl,"test").indexOf("\"trunkKnown\":false")>=0,"trunk stale");
            last[2]=0; MockDsiEnv.readOpen=false;
            assertReply("both closed",ctrl,"后备箱关了吗","原车反馈后备箱已关闭",0);
            last[2]=0; MockDsiEnv.readClose=false;
            assertReply("no response",ctrl,"后备箱关了吗","过期",0);
            ((org.dsi.ifc.carparkingsystem.DSICarParkingSystemListener)MockDsiEnv.lateListener).updateVPSVideoInfo(
                new org.dsi.ifc.carparkingsystem.VPSVideoInfo(true),1);
            assertReply("ignore late notification",ctrl,"后备箱关了吗","过期",0);
            last[1]=0; MockDsiEnv.readValidity=2;
            assertReply("invalid re-read",ctrl,"机油量多少","无效",0);
            last[1]=0; MockDsiEnv.readValidity=1; MockDsiEnv.failClear=true;
            assertReply("isolated failed clear",ctrl,"机油量多少","原车刻度7",0);
            last[1]=0; MockDsiEnv.failClear=false;
            assertReply("no listener leak on retry",ctrl,"机油量多少","过期",0);
            h.update("updateOilLevelData",new Object[]{o,new Integer(2)},MonoTick.ms());
            assertReply("invalid callback supersedes old oil",ctrl,"机油量多少","无效",0);
            o.oilsystem=false;
            h.update("updateOilLevelData",new Object[]{o,new Integer(1)},MonoTick.ms());
            assertReply("measurement unavailable",ctrl,"机油量多少","暂不提供",0);
            check("clock rollback", "clock".equals(h.status(true,stale-1)), "clock");
            MockDsiEnv.readOil=null; MockDsiEnv.readTires=null;
            ext.cleanup();
        }
        de.vw.mib.asl.framework.api.dsiproxy.DSIProxyFactory.preferMibCarComfort=false;
    }

    private static Object binding(VehicleExtController ext,String name) {
        DsiAllVoProbe.SharedBinding[] all=ext.getExtBindingSnapshots();
        for(int i=0;i<all.length;i++) if (all[i]!=null && name.equals(all[i].key)) return all[i].listener;
        return null;
    }

    private static void testVehicleHealth(ClimateController ctrl) {
        DsiAllVoProbe.SharedBinding[] bindings = ctrl.getExtController().getExtBindingSnapshots();
        DSICarVehicleStatesListener oil = null;
        DSICarComfortListener tires = null;
        DSICarKombiListener kombi = null;
        for (int i = 0; i < bindings.length; i++) {
            DsiAllVoProbe.SharedBinding b = bindings[i];
            if ("DSICarComfort".equals(b.key)) {
                tires = (DSICarComfortListener)b.listener;
                check("Only RDK stays subscribed", b.coreAttrs.length == 1 && b.coreAttrs[0] == 37, b.key);
            } else if ("DSICarVehicleStates".equals(b.key)) {
                oil = (DSICarVehicleStatesListener)b.listener;
                check("Only oil level stays subscribed", b.coreAttrs.length == 1 && b.coreAttrs[0] == 2, b.key);
            } else if ("DSICarKombi".equals(b.key)) {
                kombi = (DSICarKombiListener)b.listener;
                boolean change = false, inspection = false;
                for (int n = 0; n < b.coreAttrs.length; n++) {
                    if (b.coreAttrs[n] == 2) inspection = true;
                    if (b.coreAttrs[n] == 3) change = true;
                }
                check("Both maintenance counters subscribed", change && inspection, b.key);
            }
        }

        assertReply("No service frame", ctrl, "保养还有多久", "未知", 0);
        SIAOilInspection o = new SIAOilInspection();
        o.distanceStatus = o.timeStatus = 2; o.distance = 5700; o.time = 196;
        kombi.updateSIAOilInspection(o, 1);
        SIAServiceData i = new SIAServiceData();
        i.distanceStatus = i.timeStatus = 2; i.distance = 47900; i.time = 879;
        kombi.updateSIAServiceData(i, 1);
        assertReply("Maintenance", ctrl, "打开按摩，保养还有多久", "机油保养还剩5700公里，还剩196天；整车检查还剩47900公里，还剩879天", 0);
        assertReply("Oil service", ctrl, "什么时候换机油", "还剩196天", 0);
        assertReply("Oil service phrasing", ctrl, "机油什么时候换", "还剩196天", 0);
        i.timeStatus = 3; i.time = 5; i.distanceUnit = 1;
        kombi.updateSIAServiceData(i, 1);
        assertReply("Inspection overdue", ctrl, "整车检查", "47900英里，已超期5天", 0);
        i.timeStatus = 1; i.distanceUnit = 15;
        kombi.updateSIAServiceData(i, 1);
        assertReply("Unsupported distance and time", ctrl, "整车检查", "里程未知，时间未知", 0);
        kombi.updateSIAOilInspection(o, 2);
        assertReply("Invalid maintenance", ctrl, "机油保养", "未知", 0);

        OilLevelData level = new OilLevelData();
        level.oilsystem = true; level.bargraph = true; level.warnings = 4; level.level = 8;
        oil.updateOilLevelData(level, 1);
        assertReply("Oil level not fuel", ctrl, "机油量还剩多少", "机油液位正常，原车刻度8", 0);
        assertReply("No refill inference", ctrl, "机油还有多少升", "具体油量未知", 0);
        assertReply("Do not switch modes", ctrl, "切换运动模式，机油尺", "机油液位正常", 0);
        level.warnings = 3;
        oil.updateOilLevelData(level, 1);
        assertReply("Sensor error", ctrl, "机油正常吗", "传感器异常", 0);
        level.warnings = 7;
        oil.updateOilLevelData(level, 1);
        assertReply("Cold oil", ctrl, "机油液位", "热车测量条件", 0);
        level.warnings = 4;
        oil.updateOilLevelData(level, 2);
        assertReply("Invalid oil", ctrl, "机油量", "未知", 0);
        level.level = 32768;
        oil.updateOilLevelData(level, 1);
        assertReply("Invalid scale", ctrl, "机油多不多", "刻度未知", 0);

        RDKTireDisplayData r = new RDKTireDisplayData();
        RDKWheelPressures v = new RDKWheelPressures(), t = new RDKWheelPressures();
        RDKWheelStates st = new RDKWheelStates();
        r.wheelPressures = v; r.requiredWheelPressures = t; r.wheelStates = st;
        st.frontLeft = st.frontRight = st.rearLeft = st.rearRight = 23;
        v.frontLeft = v.frontRight = v.rearLeft = v.rearRight = 26;
        t.frontLeft = t.frontRight = 25; t.rearLeft = t.rearRight = 27;
        tires.updateRDKTireDisplay(r, 1);
        assertReply("Stored tire pressures", ctrl, "胎压正常吗", "存值，非实时", 0);
        assertReply("Above front target", ctrl, "查车", "左前2.6，目标2.5，高0.1", 0);
        assertReply("Below rear target", ctrl, "打开空调，哪个胎压低", "右后2.6，目标2.7，低0.1", 0);
        st.frontLeft = 5; t.rearRight = 32768; v.frontRight = 255;
        tires.updateRDKTireDisplay(r, 1);
        assertReply("Unknown state", ctrl, "胎压", "左前未知", 0);
        assertReply("Invalid pressure", ctrl, "胎压", "右前未知", 0);
        assertReply("Unknown target", ctrl, "胎压", "右后存值2.6，目标未知", 0);
        t.pressureUnit = 15; v.pressureUnit = 15;
        tires.updateRDKTireDisplay(r, 1);
        assertReply("Unknown pressure unit", ctrl, "胎压", "右后未知", 0);
        tires.updateRDKTireDisplay(null, 2);
        assertReply("Invalid tire frame", ctrl, "胎压", "暂未收到", 0);

        VehicleHealth sample = new VehicleHealth();
        sample.update("updateSIAOilInspection", new Object[] {o, new Integer(1)}, 100000);
        sample.update("updateRDKTireDisplay", new Object[] {r, new Integer(1)}, 100000);
        sample.update("updateOilLevelData", new Object[] {level, new Integer(1)}, 100000);
        check("Expired readings and clock rollback", sample.tires(160001).indexOf("暂未收到") >= 0
            && sample.oil(160001).indexOf("暂未收到") >= 0 && sample.service(3700001, true, false).indexOf("未知") >= 0
            && sample.service(99999, true, false).indexOf("未知") >= 0, "timestamps");

        de.vw.mib.asl.framework.api.dsiproxy.DSIProxyFactory.preferMibCarComfort = true;
        try {
            ClimateController mib = new ClimateController();
            check("MIB comfort binding", mib.bindForTest(), "MIB service");
            v.pressureUnit = t.pressureUnit = 0;
            de.vw.mib.dsi.carcomfort.MockMibCarComfortService.lastListener.updateRDKTireDisplay(r, 1);
            assertReply("MIB service same payload", mib, "胎压", "左后存值2.6，目标2.7，低0.1", 0);
            mib.getExtController().cleanup();
            assertReply("Cleared samples", mib, "胎压", "未知", 0);
        } finally {
            de.vw.mib.asl.framework.api.dsiproxy.DSIProxyFactory.preferMibCarComfort = false;
        }
    }

    private static void testFullCarV2Extensions(ClimateController ctrl, MdnsResponder mdns) throws Exception {
        VehicleExtController ext = ctrl.getExtController();
        check("EXT 9 services bound", ext != null && ext.countBoundServices() == 9,
            "bound=" + (ext != null ? ext.countBoundServices() : -1));

        // 使用临时文件测试 dash.state 与 auto_ss_off（确认不再写 /tmp/hud_toast.json）
        java.io.File tmpDash = java.io.File.createTempFile("vwvc_dash_", ".state");
        java.io.File tmpSsFlag = java.io.File.createTempFile("vwvc_ss_", ".flag");
        VehicleExtController.dashStatePath = tmpDash.getAbsolutePath();
        VehicleExtController.autoSsOffFlagPath = tmpSsFlag.getAbsolutePath();

        try {
            // 15.1 启动自动静默关闭自动启停（存在 auto_ss_off 标志）
            // 注意：extBoot 是临时实例，会覆盖 MockDsiEnv 里的静态 listener，测完必须恢复为 ctrl 主实例的 listener
            org.dsi.ifc.carlight.DSICarLightListener savedLightLsn = MockDsiEnv.lightListener;
            org.dsi.ifc.carseat.DSICarSeatListener savedSeatLsn = MockDsiEnv.seatListener;
            org.dsi.ifc.cardrivingcharacteristics.DSICarDrivingCharacteristicsListener savedDriveLsn = MockDsiEnv.driveListener;
            org.dsi.ifc.careco.DSICarEcoListener savedEcoLsn = MockDsiEnv.ecoListener;
            org.dsi.ifc.carkombi.DSICarKombiListener savedKombiLsn = MockDsiEnv.kombiListener;
            org.dsi.ifc.audio.DSISoundListener savedSoundLsn = MockDsiEnv.soundListener;
            org.dsi.ifc.carparkingsystem.DSICarParkingSystemListener savedParkingLsn = MockDsiEnv.parkingListener;
            int savedParkingSet = MockDsiEnv.parkingSetCount;
            MockDsiEnv.clearCalls();
            VehicleExtController extBoot = new VehicleExtController();
            extBoot.tryBindMissing(1);
            boolean autoSsCalled = MockDsiEnv.calls.toString().indexOf("startStop(false)") >= 0;
            check("Boot auto_ss_off calls setEAStartStop(false)", autoSsCalled, MockDsiEnv.calls.toString());
            MockDsiEnv.lightListener = savedLightLsn;
            MockDsiEnv.seatListener = savedSeatLsn;
            MockDsiEnv.driveListener = savedDriveLsn;
            MockDsiEnv.ecoListener = savedEcoLsn;
            MockDsiEnv.kombiListener = savedKombiLsn;
            MockDsiEnv.soundListener = savedSoundLsn;
            MockDsiEnv.parkingListener = savedParkingLsn;
            MockDsiEnv.parkingSetCount = savedParkingSet;

            // 临时模拟冷启动的单装 99 与已装 97 尚无首帧。主实例已绑定原厂服务。
            String jarPath = VehicleExtController.clusterJarPath;
            try {
                tmpDash.delete();
                VehicleExtController.clusterJarPath = tmpSsFlag.getAbsolutePath();
                assertReply("已安装仪表首帧前拒绝举升", ctrl, "打开空气悬挂最高", "安全拦截", 0);
                VehicleExtController.clusterJarPath += ".missing";
                assertReply("单装99无来源仍由原车互锁", ctrl, "打开空气悬挂最高", "举升模式已打开", 1);
                assertReply("单装99退出举升", ctrl, "关闭空气悬挂最高", "恢复标准", 1);
            } finally {
                VehicleExtController.clusterJarPath = jarPath;
            }
            // 15.2 写入模拟行驶态 dash.state（D4 挡 48.5 km/h，含胎压/油量/三温）
            writeTextFile(tmpDash,
                "n=10 spd=48.5 gm=4 gc=4 rpm=1650 oil=92 cool=90 gbt=76 cab=23.5 out=18 tank=68 rng=540 odo=41234.5 tpfl=2.5 tpfr=2.5 tprl=2.4 tprr=2.4 tpst=0\n");

            // 全句只读意图必须先于任何写入判断，包括前段指令、感受调温与后置否定。
            String[] readOnly = {
                "现在是什么驾驶模式", "现在是运动模式吗", "自动启停关了吗", "启停有没有打开", "空气悬挂最高？",
                "关闭自动启停?", "空调开了吗", "打开空调了没", "按摩开着吗", "查看HUD高度", "氛围灯亮度多少",
                "我没让你打开空调", "不要打开座椅加热", "别关空调", "不 要 关 闭自动启停", "关闭自动启停，算了", "不要切换运动模式",
                "我有点冷，空调开了吗", "切换越野模式，启停关了吗", "自动启停", "驾驶模式", "运动模式", "空气悬挂最低"
            };
            for (int ri = 0; ri < readOnly.length; ri++) {
                MockDsiEnv.clearCalls();
                String reply = VoiceParser.parseAndExecute(readOnly[ri], ctrl);
                check("只读或歧义零写入 " + readOnly[ri], MockDsiEnv.callCount() == 0 && reply.length() > 0,
                    reply + " " + MockDsiEnv.calls);
            }
            assertReply("空调问句只播状态", ctrl, "空调开了吗", "主驾", 0);
            assertReply("未支持的查询不可切换模式", ctrl, "现在是运动模式吗", "未执行", 0);

            // 15.3 一句话多意图并发解析与执行（核心场景）
            java.io.File legacyToast = new java.io.File("/tmp/hud_toast.json");
            legacyToast.delete();
            ctrl.setTempAbsolute(1, 220);
            MockDsiEnv.clearCalls();
            String multiReply = VoiceParser.parseAndExecute(
                "我有点冷，主驾调高两度、打开主驾座椅按摩、把氛围灯换成暖橙色、顺便报一下胎压", ctrl);
            check("Multi-intent temp +2 -> 24", multiReply.indexOf("主驾温度已调高2度，现在24度") >= 0, multiReply);
            check("Multi-intent drv massage on", multiReply.indexOf("主驾座椅按摩已打开") >= 0, multiReply);
            check("Multi-intent ambient warm orange", multiReply.indexOf("氛围灯已切换为暖橙色") >= 0, multiReply);
            check("Multi-intent tire pressure report", multiReply.indexOf("左前2.5") >= 0 && multiReply.indexOf("右后2.4") >= 0, multiReply);
            check("Multi-intent no double temp adjust", multiReply.indexOf("现在26度") < 0, multiReply);

            // 15.4 确认已彻底移除废弃的 /tmp/hud_toast.json 写入残留
            check("No legacy hud_toast.json written", !legacyToast.exists(), "legacy toast exists");

            // 15.5 单独情绪前缀（无显式温度）应体贴调高 2 度
            ctrl.setTempAbsolute(1, 220);
            assertReply("单句我有点冷", ctrl, "我有点冷", "主驾温度已调高2度，现在24度", 1);

            // 15.6 氛围灯 MLB Evo 原厂色盘吸附 + BAP txId/防死循环 + OSGi 非public实现类+ungetService + 冷启防灭按键背光 + 口语边界
            // 15.6a P1-3 冷启未收 IntLightViewOptions 前关氛围灯严禁误调 lightBright(0,false) 灭按键背光！
            {
                org.dsi.ifc.carlight.DSICarLightListener sL = MockDsiEnv.lightListener;
                org.dsi.ifc.carseat.DSICarSeatListener sS = MockDsiEnv.seatListener;
                org.dsi.ifc.cardrivingcharacteristics.DSICarDrivingCharacteristicsListener sD = MockDsiEnv.driveListener;
                org.dsi.ifc.careco.DSICarEcoListener sE = MockDsiEnv.ecoListener;
                org.dsi.ifc.carkombi.DSICarKombiListener sK = MockDsiEnv.kombiListener;
                org.dsi.ifc.audio.DSISoundListener sSo = MockDsiEnv.soundListener;
                org.dsi.ifc.carparkingsystem.DSICarParkingSystemListener sP = MockDsiEnv.parkingListener;
                int sPSet = MockDsiEnv.parkingSetCount;
                VehicleExtController extCold = new VehicleExtController();
                extCold.tryBindMissing(1);
                MockDsiEnv.clearCalls();
                String coldOff = extCold.setAmbientOn(false);
                check("Cold-boot ambient OFF before IntLightViewOptions refuses blind lightBright(0)",
                    coldOff.indexOf("尚未就绪") >= 0 && MockDsiEnv.calls.toString().indexOf("lightBright(") < 0,
                    coldOff + " " + MockDsiEnv.calls);
                MockDsiEnv.lightListener = sL; MockDsiEnv.seatListener = sS; MockDsiEnv.driveListener = sD;
                MockDsiEnv.ecoListener = sE; MockDsiEnv.kombiListener = sK; MockDsiEnv.soundListener = sSo; MockDsiEnv.parkingListener = sP;
                MockDsiEnv.parkingSetCount = sPSet;
            }
            // 15.6b P1-1 安装模拟 OSGi BundleContext（返回包级私有 SkinInformationAsyncValueSetterService 实现并校验 ungetService）
            final int[] osgiCounts = new int[] { 0, 0 }; // [0]=getService, [1]=ungetService
            final org.osgi.framework.ServiceReference mockSkinRef = new org.osgi.framework.ServiceReference() {};
            de.vw.mib.configuration.MockSkinSetterFactory.reset();
            final Object privateSkinSetter = de.vw.mib.configuration.MockSkinSetterFactory.createPrivateImpl();
            org.osgi.framework.BundleContext mockBc = new org.osgi.framework.BundleContext() {
                public org.osgi.framework.ServiceReference getServiceReference(String clazz) {
                    if ("de.vw.mib.configuration.SkinInformationAsyncValueSetterService".equals(clazz)) return mockSkinRef;
                    return null;
                }
                public Object getService(org.osgi.framework.ServiceReference ref) {
                    if (ref == mockSkinRef) { osgiCounts[0]++; return privateSkinSetter; }
                    return null;
                }
                public boolean ungetService(org.osgi.framework.ServiceReference ref) {
                    if (ref == mockSkinRef) { osgiCounts[1]++; return true; }
                    return false;
                }
            };
            java.lang.reflect.Field bcField = Activator.class.getDeclaredField("bundleContext");
            bcField.setAccessible(true);
            bcField.set(null, mockBc);

            MockDsiEnv.pushExtViewOptions(2, 2, 2, 2, 2, 2, 2, 2, 0x0F, 2);
            MockDsiEnv.clearCalls();
            // 模拟实车 MLB Evo 返回原厂 RGB 色盘（12 色测试分页 <=10/批 + txId 防串台 + 重复 startElement 防死循环）
            MockDsiEnv.lightListener.updateIntLightRGBColorListTotalNumberOfElements(12, 1);
            check("BAP RGB list page 1 <=10", MockDsiEnv.calls.toString().indexOf("reqRgbList(0,10)") >= 0, MockDsiEnv.calls.toString());
            org.dsi.ifc.carlight.IntLightRGBColorListRA0[] page1 = new org.dsi.ifc.carlight.IntLightRGBColorListRA0[10];
            for (int ri = 0; ri < 10; ri++) {
                org.dsi.ifc.carlight.IntLightRGBValues rv = new org.dsi.ifc.carlight.IntLightRGBValues();
                rv.baseColorRed = (ri == 9) ? 240 : (ri * 20);
                rv.baseColorGreen = (ri == 9) ? 110 : (200 - ri * 15);
                rv.baseColorBlue = (ri == 9) ? 18 : 250;
                page1[ri] = new org.dsi.ifc.carlight.IntLightRGBColorListRA0(ri + 1, rv);
            }
            // P1-2a 陌生 transactionID=9（模拟原厂 HMI 刷页广播）绝不触发我们额外续页！
            MockDsiEnv.clearCalls();
            MockDsiEnv.lightListener.responseIntLightRGBColorListRA0(
                new org.dsi.ifc.global.CarArrayListUpdateInfo(1, 9, 0, 1, 0, 10), page1);
            check("BAP foreign txId=9 does not trigger duplicate paging",
                MockDsiEnv.calls.toString().indexOf("reqRgbList(") < 0, MockDsiEnv.calls.toString());
            // 正常 txId=1 返回第 1 页 -> 续拉第 2 页 (10,2)
            MockDsiEnv.clearCalls();
            MockDsiEnv.lightListener.responseIntLightRGBColorListRA0(
                new org.dsi.ifc.global.CarArrayListUpdateInfo(1, 1, 0, 1, 0, 10), page1);
            check("BAP RGB list page 2 (10,2)", MockDsiEnv.calls.toString().indexOf("reqRgbList(10,2)") >= 0, MockDsiEnv.calls.toString());
            // P1-2b 模拟异常：txId=2 但重复返回 startElement=0（未推进）-> 必须立即停止续页防死循环！
            MockDsiEnv.clearCalls();
            MockDsiEnv.lightListener.responseIntLightRGBColorListRA0(
                new org.dsi.ifc.global.CarArrayListUpdateInfo(1, 2, 0, 1, 0, 10), page1);
            check("BAP non-advancing startElement stops paging (no loop)",
                MockDsiEnv.calls.toString().indexOf("reqRgbList(") < 0, MockDsiEnv.calls.toString());
            // 补齐第 2 页原厂红/蓝（广播入表照常更新缓存）
            org.dsi.ifc.carlight.IntLightRGBValues redFactory = new org.dsi.ifc.carlight.IntLightRGBValues();
            redFactory.baseColorRed = 230; redFactory.baseColorGreen = 22; redFactory.baseColorBlue = 22;
            org.dsi.ifc.carlight.IntLightRGBValues blueFactory = new org.dsi.ifc.carlight.IntLightRGBValues();
            blueFactory.baseColorRed = 15; blueFactory.baseColorGreen = 95; blueFactory.baseColorBlue = 245;
            MockDsiEnv.lightListener.responseIntLightRGBColorListRA0(
                new org.dsi.ifc.global.CarArrayListUpdateInfo(1, 2, 0, 1, 10, 2),
                new org.dsi.ifc.carlight.IntLightRGBColorListRA0[] {
                    new org.dsi.ifc.carlight.IntLightRGBColorListRA0(11, redFactory),
                    new org.dsi.ifc.carlight.IntLightRGBColorListRA0(12, blueFactory)
                });
            // 选红色必须吸附到原厂色盘 (230,22,22)、通过接口调用包级私有 HMI setter 且 ungetService 零泄漏！
            MockDsiEnv.clearCalls();
            String redRep = ext.setAmbientHueSat(0.0, 100.0);
            String redCalls = MockDsiEnv.calls.toString();
            check("Ambient snaps to factory RGB (230,22,22) & never sends profile(20)",
                redRep.indexOf("红") >= 0 && redCalls.indexOf("lightRgb(230,22,22)") >= 0
                && redCalls.indexOf("lightProfile(20)") < 0 && redCalls.indexOf("lightContour(") < 0, redCalls);
            check("P1-1 HMI SkinInformation private impl invoked & ungetService balanced",
                de.vw.mib.configuration.MockSkinSetterFactory.callCount == 1
                && de.vw.mib.configuration.MockSkinSetterFactory.lastR == 230
                && de.vw.mib.configuration.MockSkinSetterFactory.lastG == 22
                && de.vw.mib.configuration.MockSkinSetterFactory.lastB == 22
                && osgiCounts[0] == 1 && osgiCounts[1] == 1,
                "calls=" + de.vw.mib.configuration.MockSkinSetterFactory.callCount
                + " rgb=" + de.vw.mib.configuration.MockSkinSetterFactory.lastR + "," + de.vw.mib.configuration.MockSkinSetterFactory.lastG + "," + de.vw.mib.configuration.MockSkinSetterFactory.lastB
                + " get/unget=" + osgiCounts[0] + "/" + osgiCounts[1]);
            bcField.set(null, null);
            // 语音按颜色名选“红色”也必须按 RGB 最近邻命中原厂表 #11 (230,22,22)，不按内置下标 20 错位！
            MockDsiEnv.clearCalls();
            String redNameRep = VoiceParser.parseAndExecute("把氛围灯换成红色", ctrl);
            check("Voice color name snaps by RGB nearest not array index",
                redNameRep.indexOf("红") >= 0 && MockDsiEnv.calls.toString().indexOf("lightRgb(230,22,22)") >= 0,
                redNameRep + " " + MockDsiEnv.calls);
            // MLB Evo 关闭氛围灯必须走 ActiveProfile(8)，绝不调 lightBright(0,false) 灭按键背光！
            MockDsiEnv.clearCalls();
            String ambOffRep = VoiceParser.parseAndExecute("关闭氛围灯", ctrl);
            String ambOffCalls = MockDsiEnv.calls.toString();
            check("MLB Evo ambient OFF uses lightProfile(8) without lightBright(0)",
                ambOffRep.indexOf("已关闭") >= 0 && ambOffCalls.indexOf("lightProfile(8)") >= 0
                && ambOffCalls.indexOf("lightBright(") < 0, ambOffCalls);
            MockDsiEnv.clearCalls();
            String hsRep = ext.setAmbientHueSat(28.0, 92.0);
            check("Ambient HSV->nearest warm orange & wakes MLB Evo Profile(1)",
                (hsRep.indexOf("暖橙") >= 0 || hsRep.indexOf("橙") >= 0)
                && MockDsiEnv.calls.toString().indexOf("lightProfile(1)") >= 0, hsRep + " " + MockDsiEnv.calls);
            assertReply("氛围灯亮度50%", ctrl, "把氛围灯亮度调到50%", "氛围灯亮度已调到50%", -1);
            check("MLB Evo brightness uses lightIllum(1,50)", MockDsiEnv.calls.toString().indexOf("lightIllum(1,50)") >= 0, MockDsiEnv.calls.toString());
            assertReply("氛围灯亮度中文五十", ctrl, "把氛围灯亮度调到五十", "氛围灯亮度已调到50%", -1);
            assertReply("氛围灯亮度相对调低一点", ctrl, "把氛围灯亮度调低一点", "氛围灯亮度已调到30%", -1);
            assertReply("氛围灯亮度调高到80%", ctrl, "把氛围灯亮度调高到80%", "氛围灯亮度已调到80%", -1);
            assertReply("氛围灯亮度调低到20%", ctrl, "把氛围灯亮度调低到20%", "氛围灯亮度已调到20%", -1);
            assertReply("副驾敲击按摩3档", ctrl, "打开副驾敲击按摩3档", "副驾座椅按摩已打开（敲击3档）", -1);
            assertReply("运动模式(48.5km/h行车放行)", ctrl, "切换运动模式", "驾驶模式已切换为运动模式", 1);
            check("Sport mode sends real MH2p DYNAMIC=3", MockDsiEnv.calls.toString().indexOf("driveMode(3)") >= 0, MockDsiEnv.calls.toString());
            assertReply("关闭运动模式退回标准", ctrl, "关闭运动模式", "驾驶模式已切换为标准模式", 1);
            check("Close sport mode sends NORMAL=2", MockDsiEnv.calls.toString().indexOf("driveMode(2)") >= 0, MockDsiEnv.calls.toString());
            assertReply("越野模式(48.5km/h行车放行)", ctrl, "切换越野模式", "驾驶模式已切换为越野模式", 1);
            check("Offroad mode sends real MH2p OFFROAD=4", MockDsiEnv.calls.toString().indexOf("driveMode(4)") >= 0, MockDsiEnv.calls.toString());
            assertReply("关闭自动启停(48.5km/h行车放行)", ctrl, "关闭自动启停", "自动启停已关闭", 1);
            assertReply("打开自动启停(48.5km/h行车放行)", ctrl, "打开自动启停", "自动启停已打开", 1);

            // 15.6c 空气悬挂精准车速护栏全边界回归（高车速拦截 + 关闭随时放行 + D挡低速<=30km/h举升放行 + P挡/<=5km/h装载放行 + 无/过期dash.state兜底）
            // 1) 当前 48.5 km/h (D4)：开启举升(>30)与开启装载(>5)均必须拦截且 0 DSI 写；关闭举升/关闭装载随时放行！
            assertReply("空悬最高48.5km/h拦截", ctrl, "打开空气悬挂最高", "安全拦截", 0);
            assertReply("空悬升高48.5km/h拦截", ctrl, "把底盘升高", "安全拦截", 0);
            assertReply("空悬最低48.5km/h拦截", ctrl, "打开空气悬挂最低", "安全拦截", 0);
            assertReply("装卸模式48.5km/h拦截", ctrl, "打开装卸模式", "安全拦截", 0);
            assertReply("空气悬挂最高关闭(48.5km/h随时放行)", ctrl, "关闭空气悬挂最高", "空气悬挂已恢复标准高度", 1);
            assertReply("空气悬挂最低关闭(48.5km/h随时放行)", ctrl, "关闭空气悬挂最低", "空气悬挂已退出装卸模式", 1);

            // 2) 30.5 km/h (D3)：超过 30km/h 拦截举升与装载
            writeTextFile(tmpDash, "n=101 spd=30.5 gm=4 gc=3 rpm=1500 oil=92 cool=90 gbt=76 cab=23.5 out=18 tank=68 rng=540 odo=41234.5 tpfl=2.5 tpfr=2.5 tprl=2.4 tprr=2.4 tpst=0\n");
            assertReply("空悬最高30.5km/h拦截", ctrl, "打开空气悬挂最高", "安全拦截", 0);
            assertReply("空悬最低30.5km/h拦截", ctrl, "打开空气悬挂最低", "安全拦截", 0);

            // 3) 30.0 km/h (D3) & 25.0 km/h (D2)：D 挡 <=30km/h 举升放行（绝不锁死 P 挡！），但装载仍拦截(>5km/h)
            writeTextFile(tmpDash, "n=102 spd=30.0 gm=4 gc=3 rpm=1450 oil=92 cool=90 gbt=76 cab=23.5 out=18 tank=68 rng=540 odo=41234.5 tpfl=2.5 tpfr=2.5 tprl=2.4 tprr=2.4 tpst=0\n");
            assertReply("空悬最高D挡30.0km/h放行", ctrl, "打开空气悬挂最高", "空气悬挂举升模式已打开", 1);
            assertReply("空悬升高D挡30.0km/h放行", ctrl, "把底盘升高", "空气悬挂举升模式已打开", 1);
            assertReply("空悬口语升高D挡30.0km/h放行", ctrl, "打开空气悬挂", "空气悬挂举升模式已打开", 1);
            assertReply("空悬口语关闭", ctrl, "关闭空气悬挂", "空气悬挂已恢复标准高度", 1);
            assertReply("空悬最低30.0km/h仍拦截", ctrl, "打开空气悬挂最低", "安全拦截", 0);

            // 4) 5.5 km/h (D1)：装载模式 >5km/h 拦截；5.0 km/h (D1)：装载模式 <=5km/h 放行
            writeTextFile(tmpDash, "n=103 spd=5.5 gm=4 gc=1 rpm=900 oil=92 cool=90 gbt=76 cab=23.5 out=18 tank=68 rng=540 odo=41234.5 tpfl=2.5 tpfr=2.5 tprl=2.4 tprr=2.4 tpst=0\n");
            assertReply("空悬最低5.5km/h拦截", ctrl, "打开空气悬挂最低", "安全拦截", 0);
            writeTextFile(tmpDash, "n=104 spd=5.0 gm=4 gc=1 rpm=850 oil=92 cool=90 gbt=76 cab=23.5 out=18 tank=68 rng=540 odo=41234.5 tpfl=2.5 tpfr=2.5 tprl=2.4 tprr=2.4 tpst=0\n");
            assertReply("空悬最低5.0km/h放行", ctrl, "打开空气悬挂最低", "空气悬挂装卸降低模式已打开", 1);
            assertReply("空悬最低关闭", ctrl, "关闭空气悬挂最低", "空气悬挂已退出装卸模式", 1);

            // 5) P 挡驻车 (spd=0.0 gm=1)：举升与装载均放行
            writeTextFile(tmpDash, "n=105 spd=0.0 gm=1 gc=0 rpm=750 oil=92 cool=90 gbt=76 cab=23.5 out=18 tank=68 rng=540 odo=41234.5 tpfl=2.5 tpfr=2.5 tprl=2.4 tprr=2.4 tpst=0\n");
            assertReply("装卸降低模式(P挡放行)", ctrl, "打开装卸模式", "空气悬挂装卸降低模式已打开", 1);
            assertReply("空气悬挂最低打开(P挡放行)", ctrl, "打开空气悬挂最低", "空气悬挂装卸降低模式已打开", 1);
            assertReply("空气悬挂最低关闭(P挡)", ctrl, "关闭空气悬挂最低", "空气悬挂已退出装卸模式", 1);
            assertReply("空气悬挂最高打开(P挡放行)", ctrl, "打开空气悬挂最高", "空气悬挂举升模式已打开", 1);
            assertReply("空气悬挂最高关闭(P挡)", ctrl, "关闭空气悬挂最高", "空气悬挂已恢复标准高度", 1);

            // 6) 装有仪表时，过期、缺失、P 挡缺速、无效温度均不得冒充实时数据。
            tmpDash.setLastModified(System.currentTimeMillis() - 15000L);
            assertReply("旧驻车数据拒绝举升", ctrl, "打开空气悬挂最高", "安全拦截", 0);
            assertReply("旧驻车数据拒绝装载", ctrl, "打开空气悬挂最低", "安全拦截", 0);
            assertReply("失联时允许退出", ctrl, "关闭空气悬挂最高", "恢复标准", 1);
            String stale = ext.formatFullSnapshotJson(ctrl, "mock");
            check("过期遥测不得回退成实测", stale.indexOf("\"dashValid\":false") >= 0
                && stale.indexOf("\"cabinTempC\":null") >= 0 && stale.indexOf("\"outsideTempC\":null") >= 0
                && stale.indexOf("车内 未知 / 车外 未知") >= 0 && stale.indexOf("68%") < 0, stale);
            writeTextFile(tmpDash, "n=106 gm=1 cab=NaN out=-3276.5 tank=256 oil=none\n");
            assertReply("P 挡但缺速度拒绝装载", ctrl, "打开空气悬挂最低", "安全拦截", 0);
            String malformed = ext.formatFullSnapshotJson(ctrl, "mock");
            check("无效采样不输出默认值", malformed.indexOf("\"hasCabinSensor\":false") >= 0
                && malformed.indexOf("\"hasOutsideSensor\":false") >= 0 && malformed.indexOf("\"fuelPct\":-1") >= 0
                && malformed.indexOf("NaN") < 0, malformed);
            writeTextFile(tmpDash, "n=106 spd=0 rspd=1.2 gm=1\n");
            check("表显为零但车轮有速度不报停车", !ext.readDashSnapshot().parked, "wheel motion");
            writeTextFile(tmpDash, "n=106 rspd=5.2 spd=5 gm=4\n");
            assertReply("轮速越界拒绝装载", ctrl, "打开空气悬挂最低", "安全拦截", 0);
            writeTextFile(tmpDash, "n=106 spd=9 spd=0 gm=1\n");
            check("重复车速不能作为停车依据", !ext.readDashSnapshot().hasSpeed, "duplicate speed");
            writeTextFile(tmpDash, "n=107 spd=3");
            assertReply("截断车速不可用", ctrl, "打开空气悬挂最高", "安全拦截", 0);
            writeTextFile(tmpDash, "n=107 spd=0.0 gm=1 tank=68\n");
            assertReply("正常采样可查油量", ctrl, "还剩多少油", "68%", 0);
            tmpDash.delete();
            assertReply("遥测中断不得再报旧数", ctrl, "还剩多少油", "暂未", 0);
            assertReply("失去来源拒绝举升", ctrl, "打开空气悬挂最高", "安全拦截", 0);

            // 恢复 48.5 km/h 遥测继续后续三温/油量与 HUD 回归
            writeTextFile(tmpDash,
                "n=10 spd=48.5 gm=4 gc=4 rpm=1650 oil=92 cool=90 gbt=76 cab=23.5 out=18 tank=68 rng=540 odo=41234.5 tpfl=2.5 tpfr=2.5 tprl=2.4 tprr=2.4 tpst=0\n");
            assertReply("关闭自动启停", ctrl, "关闭自动启停", "自动启停已关闭", 1);
            assertReply("HUD雪地模式", ctrl, "打开HUD雪地模式", "HUD雪地蓝配色已打开", 1);
            check("HUD snow mode sends setHUDColour(design=0, col=1)", MockDsiEnv.calls.toString().indexOf("hudColor(0,1)") >= 0, MockDsiEnv.calls.toString());
            assertReply("HUD亮度80%", ctrl, "把抬头显示亮度调到80%", "抬头显示亮度已调到80%", 1);
            check("HUD brightness sends hudBright(80)", MockDsiEnv.calls.toString().indexOf("hudBright(80)") >= 0, MockDsiEnv.calls.toString());
            assertReply("HUD亮度相对调高一点", ctrl, "把HUD亮度调高一点", "抬头显示亮度已调到100%", 1);
            check("HUD brightness relative +20 from 80 -> 100", MockDsiEnv.calls.toString().indexOf("hudBright(100)") >= 0, MockDsiEnv.calls.toString());
            assertReply("HUD高度调高一点", ctrl, "把HUD高度调高一点", "抬头显示高度已调到65%", 1);
            check("HUD height relative +15 from 50 -> 65", MockDsiEnv.calls.toString().indexOf("hudHeight(65)") >= 0, MockDsiEnv.calls.toString());
            assertReply("HUD高度带百分号80%", ctrl, "把HUD高度调到80%", "抬头显示高度已调到80%", 1);
            check("HUD height with % sends hudHeight(80) not hudBright", MockDsiEnv.calls.toString().indexOf("hudHeight(80)") >= 0 && MockDsiEnv.calls.toString().indexOf("hudBright(") < 0, MockDsiEnv.calls.toString());
            assertReply("HUD高度相对升高10", ctrl, "把HUD高度升高10", "抬头显示高度已调到90%", 1);
            check("HUD height relative +10 from 80 -> 90", MockDsiEnv.calls.toString().indexOf("hudHeight(90)") >= 0, MockDsiEnv.calls.toString());
            assertReply("HUD高度调低到20%", ctrl, "把HUD高度调低到20%", "抬头显示高度已调到20%", 1);
            check("HUD height absolute low-to 20%", MockDsiEnv.calls.toString().indexOf("hudHeight(20)") >= 0, MockDsiEnv.calls.toString());
            assertReply("HUD高度调高到80%", ctrl, "把HUD高度调高到80%", "抬头显示高度已调到80%", 1);
            check("HUD height absolute high-to 80%", MockDsiEnv.calls.toString().indexOf("hudHeight(80)") >= 0, MockDsiEnv.calls.toString());
            assertReply("HUD高度中文八十", ctrl, "把HUD高度调到八十", "抬头显示高度已调到80%", 1);
            assertReply("HUD高度最低", ctrl, "HUD高度调到最低", "抬头显示高度已调到0%", 1);
            check("HUD height min -> 0", MockDsiEnv.calls.toString().indexOf("hudHeight(0)") >= 0, MockDsiEnv.calls.toString());
            assertReply("丹拿动感音效", ctrl, "丹拿音效切换动感模式", "丹拿音效已切换为动感模式", 1);
            assertReply("丹拿主驾声场", ctrl, "音响声场设为主驾聚焦", "音响声场焦点已设为主驾聚焦", 1);
            assertReply("空调柔和模式", ctrl, "空调设成柔和模式", "空调吹风风格已设为柔和模式", 2);
            assertReply("查询油量续航", ctrl, "还剩多少油", "剩余油量68%，续航约540公里", 0);
            assertReply("查询三温", ctrl, "查一下机油温度", "机油92度，冷却液90度，变速箱76度", 0);

            // 15.7 只读车窗/天窗/车门/后备箱未关检测 + 诚实拒绝软件弹开后备箱（CR7 实车验证）
            writeTextFile(tmpDash, "n=12 spd=0.0 gm=1 gc=0 rpm=750 oil=90 cool=89 gbt=75 cab=22.5 out=18 tank=68 rng=540 odo=41234.5 tpfl=2.5 tpfr=2.5 tprl=2.4 tprr=2.4 tpst=0\n");
            MockDsiEnv.clearCalls();
            String bootHonest = VoiceParser.parseAndExecute("打开后备箱", ctrl);
            check("Voice open trunk honestly reports read-only on CR7 with 0 DSI writes",
                bootHonest.indexOf("未配备") >= 0 && bootHonest.indexOf("已关闭") >= 0 && MockDsiEnv.callCount() == 0,
                "reply=" + bootHonest + " calls=" + MockDsiEnv.callCount());

            assertReply("门窗未关查询", ctrl, "车窗未关吗", "均已关闭", 0);
            assertReply("门窗反问查询", ctrl, "车窗关了没", "均已关闭", 0);
            assertReply("门窗正反问句", ctrl, "车门关不关得好", "均已关闭", 0);
            String closedQuery = VoiceParser.parseAndExecute("车窗和天窗关了吗", ctrl);
            check("Voice query openings all closed",
                closedQuery.indexOf("均已关闭") >= 0 && closedQuery.indexOf("未配备") < 0 && MockDsiEnv.callCount() == 0, closedQuery);

            // P1-1 红队回归：组合查询不拆碎、无标点混排保持只读、关闭后备箱/打开车门不答非所问、肯定式问句不漏判
            String comboQuery = VoiceParser.parseAndExecute("车窗、天窗、后备箱关了吗", ctrl);
            check("P1-1 combo query '车窗、天窗、后备箱关了吗' single clean reply",
                comboQuery.indexOf("均已关闭") >= 0 && comboQuery.indexOf("未配备") < 0 && comboQuery.indexOf("，") < 0, comboQuery);
            String winBootQuery = VoiceParser.parseAndExecute("车窗和后备箱关了吗", ctrl);
            check("P1-1 '车窗和后备箱关了吗' single clean reply",
                winBootQuery.indexOf("均已关闭") >= 0 && winBootQuery.indexOf("未配备") < 0, winBootQuery);
            String askOpen1 = VoiceParser.parseAndExecute("后备箱开了吗", ctrl);
            String askOpen2 = VoiceParser.parseAndExecute("车窗开着吗", ctrl);
            check("P1-1 affirmative questions '后备箱开了吗'/'车窗开着吗' route to query",
                askOpen1.indexOf("均已关闭") >= 0 && askOpen2.indexOf("均已关闭") >= 0, askOpen1 + " | " + askOpen2);
            String closeBootRep = VoiceParser.parseAndExecute("关闭后备箱", ctrl);
            String openDoorRep = VoiceParser.parseAndExecute("打开车门", ctrl);
            check("P1-1 '关闭后备箱'/'打开车门' target-accurate reply",
                closeBootRep.indexOf("后备箱") >= 0 && closeBootRep.indexOf("车窗天窗") < 0
                && openDoorRep.indexOf("车门") >= 0 && openDoorRep.indexOf("车窗天窗") < 0,
                closeBootRep + " | " + openDoorRep);
            MockDsiEnv.clearCalls();
            String noPunctMix = VoiceParser.parseAndExecute("主驾24度车窗关了吗", ctrl);
            check("整句问句即使混入无标点调温也不写车",
                noPunctMix.indexOf("均已关闭") >= 0 && MockDsiEnv.callCount() == 0, noPunctMix);

            MockDsiEnv.listener.updateAirconPureAirExtended(null, 0, null, 2);
            String partial = ext.formatFullSnapshotJson(ctrl, "mock");
            check("仅有后备箱回调不能判全车关好", partial.indexOf("\"airOpeningsKnown\":false") >= 0
                && partial.indexOf("\"trunkKnown\":true") >= 0 && partial.indexOf("\"openingsKnown\":false") >= 0
                && partial.indexOf("检查不完整") >= 0 && partial.indexOf("后备箱已关闭") < 0, partial);
            check("回调过期和时钟回拨", !VehicleExtController.openingsFresh(MonoTick.ms() - 61000L)
                && !VehicleExtController.openingsFresh(MonoTick.ms() + 15000L), "timestamp");
            // 模拟车窗未关 + 天窗未关（4 参 updateAirconPureAirExtended）& 后备箱未关（updateVPSVideoInfo）
            org.dsi.ifc.caraircondition.AirconPureAirSetup paSetup = new org.dsi.ifc.caraircondition.AirconPureAirSetup();
            MockDsiEnv.listener.updateAirconPureAirExtended(
                paSetup, 0, new org.dsi.ifc.caraircondition.AirconPureAirMessages(true, false, true), 1);
            MockDsiEnv.clearCalls();
            String specific = VoiceParser.parseAndExecute("后备箱关了吗", ctrl);
            check("车窗打开也应回答后备箱", specific.indexOf("后备箱已关闭") >= 0 &&
                specific.indexOf("车窗") >= 0 && MockDsiEnv.callCount() == 0, specific);
            MockDsiEnv.parkingListener.updateVPSVideoInfo(new org.dsi.ifc.carparkingsystem.VPSVideoInfo(true), 1);
            // P1-4 红队回归：VPS 已报后备箱未关时，PDC 发回一条 false 绝不能误消警覆盖 true！
            MockDsiEnv.parkingListener.updatePDCInfo(new org.dsi.ifc.carparkingsystem.PDCInfo(false), 1);
            // 随后发一条 invalid(flag=2) 回调必须被忽略，不覆盖已确认的 true！
            MockDsiEnv.listener.updateAirconPureAirExtended(
                paSetup, 0, new org.dsi.ifc.caraircondition.AirconPureAirMessages(false, false, false), 2);
            MockDsiEnv.parkingListener.updateVPSVideoInfo(new org.dsi.ifc.carparkingsystem.VPSVideoInfo(false), 2);
            String openQuery = VoiceParser.parseAndExecute("查一下车窗有没有关", ctrl);
            check("Voice query openings alerts window/roof/trunk & ignores PDC stale false & validFlag=2",
                openQuery.indexOf("车窗") >= 0 && openQuery.indexOf("天窗") >= 0 && openQuery.indexOf("后备箱") >= 0
                && openQuery.indexOf("车门") < 0, openQuery);

            // 15.10 HTTP 6001 新增端点：GET /snapshot (含忘关字段与告警), GET /state, POST /ext
            int port2 = 16102;
            VoiceHttpServer srv2 = new VoiceHttpServer(ctrl, mdns, port2);
            srv2.start();
            Thread.sleep(200L);
            try {
                String snapOpen = httpReq(port2, "GET", "/snapshot", null, null);
                check("HTTP GET /snapshot forgetAlert when windows/roof/trunk open",
                    snapOpen.indexOf("200 OK") >= 0
                    && snapOpen.indexOf("\"windowsOpen\":true") >= 0
                    && snapOpen.indexOf("\"roofOpen\":true") >= 0
                    && snapOpen.indexOf("\"doorsOpen\":false") >= 0
                    && snapOpen.indexOf("\"trunkOpen\":true") >= 0
                    && snapOpen.indexOf("\"openingsKnown\":false") >= 0
                    && snapOpen.indexOf("\"forgetAlert\":\"未关闭提醒：车窗、天窗、后备箱未关！\"") >= 0
                    && snapOpen.indexOf("\"summary\":\"⚠️ 未关闭提醒：车窗、天窗、后备箱未关！") >= 0, snapOpen);

                // 两路（VPS + PDC）都报关闭后 forgetAlert 才归零清空；且单测 PDC 单独报 true 也可触发后备箱未关
                MockDsiEnv.parkingListener.updateVPSVideoInfo(new org.dsi.ifc.carparkingsystem.VPSVideoInfo(false), 1);
                MockDsiEnv.parkingListener.updatePDCInfo(new org.dsi.ifc.carparkingsystem.PDCInfo(true), 1);
                String pdcOnlySnap = httpReq(port2, "GET", "/snapshot", null, null);
                check("P1-4 PDCInfo alone can raise trunkOpen=true when VPS is false",
                    pdcOnlySnap.indexOf("\"trunkOpen\":true") >= 0 && pdcOnlySnap.indexOf("后备箱") >= 0, pdcOnlySnap);

                MockDsiEnv.listener.updateAirconPureAirExtended(
                    paSetup, 0, new org.dsi.ifc.caraircondition.AirconPureAirMessages(false, false, false), 1);
                MockDsiEnv.parkingListener.updatePDCInfo(new org.dsi.ifc.carparkingsystem.PDCInfo(false), 1);

                String snap = httpReq(port2, "GET", "/snapshot", null, null);
                check("HTTP GET /snapshot 200 & complete fields + closed check",
                    snap.indexOf("200 OK") >= 0 && snap.indexOf("\"parked\":true") >= 0
                    && snap.indexOf("\"fuelPct\":68") >= 0 && snap.indexOf("\"rangeKm\":540") >= 0
                    && snap.indexOf("\"oilTempC\":90") >= 0 && snap.indexOf("\"tires\":{\"fl\":2.5") >= 0
                    && snap.indexOf("\"windowsOpen\":false") >= 0 && snap.indexOf("\"trunkOpen\":false") >= 0
                    && snap.indexOf("\"openingsKnown\":true") >= 0
                    && snap.indexOf("\"forgetAlert\":\"\"") >= 0
                    && snap.indexOf("\"oilLevel\":{") >= 0 && snap.indexOf("\"service\":{\"oilChange\":") >= 0
                    && snap.indexOf("闭锁检查：车窗/天窗/车门/后备箱已关闭") >= 0
                    && snap.indexOf("\"ambient\":{") >= 0 && snap.indexOf("\"drive\":{") >= 0
                    && snap.indexOf("\"summary\":\"") >= 0 && snap.indexOf("68%") >= 0, snap);

                // 验证机油液位 + 保养数据在 /snapshot 结构化输出与「车况」一步全量语音播报（胎压+保养+机油+门窗后备箱）
                org.dsi.ifc.carvehiclestates.OilLevelData oilSnap = new org.dsi.ifc.carvehiclestates.OilLevelData();
                oilSnap.oilsystem = true; oilSnap.bargraph = true; oilSnap.warnings = 4; oilSnap.level = 6;
                ((org.dsi.ifc.carvehiclestates.DSICarVehicleStatesListener) binding(ext, "DSICarVehicleStates"))
                    .updateOilLevelData(oilSnap, 1);
                org.dsi.ifc.carkombi.SIAOilInspection siaOil = new org.dsi.ifc.carkombi.SIAOilInspection();
                siaOil.distanceStatus = 2; siaOil.distance = 8800; siaOil.distanceUnit = 0; siaOil.timeStatus = 2; siaOil.time = 210;
                MockDsiEnv.kombiListener.updateSIAOilInspection(siaOil, 1);
                org.dsi.ifc.carkombi.SIAServiceData siaChk = new org.dsi.ifc.carkombi.SIAServiceData();
                siaChk.distanceStatus = 2; siaChk.distance = 18800; siaChk.distanceUnit = 0; siaChk.timeStatus = 2; siaChk.time = 365;
                MockDsiEnv.kombiListener.updateSIAServiceData(siaChk, 1);
                String snapHealth = httpReq(port2, "GET", "/snapshot", null, null);
                check("HTTP GET /snapshot emits fresh oilLevel & service fields",
                    snapHealth.indexOf("\"oilLevel\":{\"fresh\":true,\"status\":\"fresh\",\"warning\":4,\"level\":6,\"max\":8,\"warn\":false,\"label\":\"正常 6/8\"}") >= 0
                    && snapHealth.indexOf("\"oilChange\":{\"fresh\":true,\"dist\":8800,\"distOverdue\":false,\"unit\":\"km\",\"days\":210,\"daysOverdue\":false}") >= 0
                    && snapHealth.indexOf("\"inspection\":{\"fresh\":true,\"dist\":18800,\"distOverdue\":false,\"unit\":\"km\",\"days\":365,\"daysOverdue\":false}") >= 0,
                    snapHealth);
                String checkCarVoice = httpReq(port2, "POST", "/voice", "application/json", "{\"q\":\"车况\"}");
                check("HTTP POST /voice 车况 reads tires + service + oil + openings in 1 step",
                    checkCarVoice.indexOf("200 OK") >= 0
                    && checkCarVoice.indexOf("胎压") >= 0
                    && checkCarVoice.indexOf("还剩8800公里") >= 0
                    && checkCarVoice.indexOf("原车刻度6") >= 0
                    && checkCarVoice.indexOf("车窗、天窗、车门和后备箱均已关闭") >= 0,
                    checkCarVoice);
                // 清理临时注入的机油/保养帧并验证 /snapshot 回退 fresh:false，不污染后续测试
                ((org.dsi.ifc.carvehiclestates.DSICarVehicleStatesListener) binding(ext, "DSICarVehicleStates"))
                    .updateOilLevelData(null, 2);
                MockDsiEnv.kombiListener.updateSIAOilInspection(null, 2);
                MockDsiEnv.kombiListener.updateSIAServiceData(null, 2);
                String snapCleared = httpReq(port2, "GET", "/snapshot", null, null);
                check("HTTP GET /snapshot degrades oilLevel & service to fresh:false after clear",
                    snapCleared.indexOf("\"oilLevel\":{\"fresh\":false") >= 0
                    && snapCleared.indexOf("\"oilChange\":{\"fresh\":false") >= 0
                    && snapCleared.indexOf("\"inspection\":{\"fresh\":false") >= 0,
                    snapCleared);

                // 验证 :6001 首页清爽浅色大按钮遥控面板 + 折叠区 3 条已签名 .shortcut 文件直下（无废弃 btnBoot 与 /shortcut/sync）
                String homeHtml = httpReq(port2, "GET", "/", null, null);
                check("HTTP GET / contains light big-button remote panel & folded 3 shortcuts (no boot/sync)",
                    homeHtml.indexOf("200 OK") >= 0
                    && homeHtml.indexOf("drive_mode_next") >= 0
                    && homeHtml.indexOf("toggle_map") >= 0
                    && homeHtml.indexOf("drv_temp_delta") >= 0
                    && homeHtml.indexOf("Math.min(28") >= 0
                    && homeHtml.indexOf("ambient_brightness_delta") >= 0
                    && homeHtml.indexOf("<details>") >= 0
                    && homeHtml.indexOf("/shortcut/check") >= 0
                    && homeHtml.indexOf("/shortcut/ai") >= 0
                    && homeHtml.indexOf("/shortcut/snapshot") >= 0
                    && homeHtml.indexOf("/shortcut/sync") < 0
                    && homeHtml.indexOf("btnBoot") < 0, homeHtml);

                // 确认废弃的 /shortcut/sync 返回 404
                String sync404 = httpReq(port2, "GET", "/shortcut/sync", null, null);
                check("HTTP GET /shortcut/sync removed -> 404", sync404.indexOf("404 Not Found") >= 0, sync404);

                // P1-1 & 收尾回归 2：验证低配单模式拒绝 + 顺序循环 + 复合句不吃“再切” + 关闭前缀不误伤切换
                MockDsiEnv.clearCalls();
                String unequipSnow = ctrl.getExtController().setDriveMode("snow");
                check("P1-1 unequipped snow mode rejected with 0 DSI writes",
                    unequipSnow.indexOf("未配备雪地模式") >= 0 && MockDsiEnv.callCount() == 0,
                    unequipSnow + " " + MockDsiEnv.calls);
                ctrl.getExtController().setDriveMode("normal");
                MockDsiEnv.clearCalls();
                String cyc1 = VoiceParser.parseAndExecute("切换驾驶模式", ctrl);
                check("Voice cycle drive mode normal -> sport",
                    cyc1.indexOf("运动模式") >= 0 && MockDsiEnv.calls.toString().indexOf("driveMode(3)") >= 0,
                    cyc1 + " " + MockDsiEnv.calls);
                MockDsiEnv.clearCalls();
                String cyc2 = httpReq(port2, "POST", "/ext", "application/json", "{\"k\":\"drive_mode\",\"v\":\"next\"}");
                check("HTTP /ext drive_mode=next sport -> offroad",
                    cyc2.indexOf("200 OK") >= 0 && cyc2.indexOf("越野模式") >= 0 && MockDsiEnv.calls.toString().indexOf("driveMode(4)") >= 0,
                    cyc2 + " " + MockDsiEnv.calls);
                MockDsiEnv.clearCalls();
                String cyc3 = httpReq(port2, "POST", "/ext", "application/json", "{\"k\":\"drive_mode_next\",\"v\":\"1\"}");
                check("HTTP /ext drive_mode_next offroad -> eco (skips unequipped snow/individual)",
                    cyc3.indexOf("200 OK") >= 0 && cyc3.indexOf("经济模式") >= 0 && MockDsiEnv.calls.toString().indexOf("driveMode(5)") >= 0,
                    cyc3 + " " + MockDsiEnv.calls);
                // P1-2: 复合句“打开座椅加热，再切换驾驶模式”不吃“切”字（eco -> comfort）
                MockDsiEnv.clearCalls();
                String compoundCyc = VoiceParser.parseAndExecute("打开座椅加热，再切换驾驶模式", ctrl);
                check("P1-2 compound '再切换驾驶模式' keeps verb & cycles eco -> comfort",
                    compoundCyc.indexOf("舒适模式") >= 0 && MockDsiEnv.calls.toString().indexOf("driveMode(1)") >= 0,
                    compoundCyc + " " + MockDsiEnv.calls);
                // P1-2: “关闭自动启停和切换运动模式”与“关闭自动启停并切换运动模式”均不误继承“关闭”
                MockDsiEnv.clearCalls();
                String compoundOffAndSwitch = VoiceParser.parseAndExecute("关闭自动启停和切换运动模式", ctrl);
                check("P1-2 '关闭自动启停和切换运动模式' does not inherit off into drive mode",
                    compoundOffAndSwitch.indexOf("自动启停已关闭") >= 0
                    && compoundOffAndSwitch.indexOf("运动模式") >= 0
                    && MockDsiEnv.calls.toString().indexOf("driveMode(3)") >= 0,
                    compoundOffAndSwitch + " " + MockDsiEnv.calls);
                MockDsiEnv.clearCalls();
                String compoundBingSwitch = VoiceParser.parseAndExecute("关闭自动启停并切换运动模式", ctrl);
                check("P1-2 '关闭自动启停并切换运动模式' splits cleanly & keeps verb",
                    compoundBingSwitch.indexOf("自动启停已关闭") >= 0
                    && compoundBingSwitch.indexOf("运动模式") >= 0
                    && MockDsiEnv.calls.toString().indexOf("driveMode(3)") >= 0,
                    compoundBingSwitch + " " + MockDsiEnv.calls);
                // 边界回归：hasDriveMode=true 但 7 个单模式全 false 时 cycleDriveMode 拒绝盲切且 0 DSI 写
                {
                    org.dsi.ifc.cardrivingcharacteristics.CharismaViewOptions emptyCvo = new org.dsi.ifc.cardrivingcharacteristics.CharismaViewOptions();
                    emptyCvo.activeProfile = new org.dsi.ifc.global.CarViewOption(2);
                    emptyCvo.profileComfort = new org.dsi.ifc.global.CarViewOption(0);
                    emptyCvo.profileAutoNormal = new org.dsi.ifc.global.CarViewOption(0);
                    emptyCvo.profileDynamic = new org.dsi.ifc.global.CarViewOption(0);
                    emptyCvo.profileOffroadAllroad = new org.dsi.ifc.global.CarViewOption(0);
                    emptyCvo.profileEfficiency = new org.dsi.ifc.global.CarViewOption(0);
                    emptyCvo.profileRaceSport = new org.dsi.ifc.global.CarViewOption(0);
                    MockDsiEnv.driveListener.updateCharismaViewOptions(emptyCvo, 1);
                    MockDsiEnv.clearCalls();
                    String emptyCyc = ctrl.getExtController().cycleDriveMode();
                    check("cycleDriveMode refuses when all 7 individual modes are false",
                        emptyCyc.indexOf("未配备可切换的驾驶模式") >= 0 && MockDsiEnv.callCount() == 0,
                        emptyCyc + " " + MockDsiEnv.calls);
                    MockDsiEnv.pushExtViewOptions(2, 2, 2, 2, 2, 2, 2, 2, 0x0F, 2);
                }

                // 收尾回归 3：验证「切换仪表地图」+ iOS Siri 中英混排空格「切回 CarPlay 地图」+ 复合句 + /ext toggle_map
                java.io.File tmpToggle = java.io.File.createTempFile("vwcn_toggle_", ".flag");
                tmpToggle.delete();
                VehicleExtController.clusterTogglePath = tmpToggle.getAbsolutePath();
                try {
                    MockDsiEnv.clearCalls();
                    String readOnlyMap = httpReq(port2, "POST", "/voice", "application/json",
                        "{\"q\":\"切换仪表地图，自动启停关了吗\"}");
                    check("HTTP 问句既不写切图文件也不调用 DSI",
                        readOnlyMap.indexOf("未执行") >= 0 && !tmpToggle.exists() && MockDsiEnv.callCount() == 0, readOnlyMap);
                    String mapVoice = VoiceParser.parseAndExecute("切换仪表地图", ctrl);
                    check("Voice toggle cluster map writes trigger file",
                        mapVoice.indexOf("仪表地图切换指令") >= 0 && tmpToggle.exists() && readTextFile(tmpToggle).indexOf("1") >= 0,
                        mapVoice + " exists=" + tmpToggle.exists());
                    tmpToggle.delete();
                    String mapCompound = VoiceParser.parseAndExecute("主驾24度，再切换仪表地图", ctrl);
                    check("P1-2 compound '再切换仪表地图' writes trigger file",
                        mapCompound.indexOf("24") >= 0 && mapCompound.indexOf("仪表地图切换指令") >= 0 && tmpToggle.exists(),
                        mapCompound + " exists=" + tmpToggle.exists());
                    tmpToggle.delete();
                    String mapBack = VoiceParser.parseAndExecute("切回CarPlay地图", ctrl);
                    check("P1-2 '切回CarPlay地图' writes trigger file",
                        mapBack.indexOf("仪表地图切换指令") >= 0 && tmpToggle.exists(),
                        mapBack + " exists=" + tmpToggle.exists());
                    tmpToggle.delete();
                    String mapSpaced = VoiceParser.parseAndExecute("切回 CarPlay 地图", ctrl);
                    check("P1-A iOS Siri spaced '切回 CarPlay 地图' writes trigger file",
                        mapSpaced.indexOf("仪表地图切换指令") >= 0 && tmpToggle.exists(),
                        mapSpaced + " exists=" + tmpToggle.exists());
                    tmpToggle.delete();
                    String mapTwoWord = VoiceParser.parseAndExecute("切回 Car Play 地图", ctrl);
                    check("P1-A iOS Siri '切回 Car Play 地图' writes trigger file",
                        mapTwoWord.indexOf("仪表地图切换指令") >= 0 && tmpToggle.exists(),
                        mapTwoWord + " exists=" + tmpToggle.exists());
                    tmpToggle.delete();
                    String mapSpacedCompound = VoiceParser.parseAndExecute("打开座椅加热，再切回 CarPlay 地图", ctrl);
                    check("P1-A compound '打开座椅加热，再切回 CarPlay 地图' writes trigger file",
                        mapSpacedCompound.indexOf("座椅加热") >= 0 && mapSpacedCompound.indexOf("仪表地图切换指令") >= 0 && tmpToggle.exists(),
                        mapSpacedCompound + " exists=" + tmpToggle.exists());
                    tmpToggle.delete();
                    String mapOffAndBack = VoiceParser.parseAndExecute("关闭自动启停和切回 CarPlay 地图", ctrl);
                    check("P1-A '关闭自动启停和切回 CarPlay 地图' writes trigger file",
                        mapOffAndBack.indexOf("自动启停已关闭") >= 0 && mapOffAndBack.indexOf("仪表地图切换指令") >= 0 && tmpToggle.exists(),
                        mapOffAndBack + " exists=" + tmpToggle.exists());
                    tmpToggle.delete();
                    String mapExt = httpReq(port2, "POST", "/ext", "application/json", "{\"k\":\"toggle_map\",\"v\":\"1\"}");
                    check("HTTP /ext toggle_map writes trigger file",
                        mapExt.indexOf("200 OK") >= 0 && mapExt.indexOf("\"ok\":true") >= 0 && tmpToggle.exists(),
                        mapExt + " exists=" + tmpToggle.exists());
                } finally {
                    tmpToggle.delete();
                    VehicleExtController.clusterTogglePath = "/tmp/vwcn_toggle";
                }
                String[] scUrls = new String[] { "/shortcut/check", "/shortcut/ai", "/shortcut/snapshot" };
                for (int si = 0; si < scUrls.length; si++) {
                    String scResp = httpReq(port2, "GET", scUrls[si], null, null);
                    check("HTTP GET " + scUrls[si] + " returns signed AEA1 shortcut",
                        scResp.indexOf("200 OK") >= 0
                        && scResp.indexOf("application/x-apple-shortcut") >= 0
                        && scResp.indexOf("AEA1") >= 0 && scResp.length() > 20000,
                        "url=" + scUrls[si] + " len=" + scResp.length());
                }

                String stAlias = httpReq(port2, "GET", "/state", null, null);
                check("HTTP GET /state alias 200", stAlias.indexOf("200 OK") >= 0 && stAlias.indexOf("\"ambientOn\":") >= 0, stAlias);

                String extOk = httpReq(port2, "POST", "/ext", "application/json", "{\"k\":\"drive_mode\",\"v\":\"sport\"}");
                check("HTTP POST /ext drive_mode=sport", extOk.indexOf("200 OK") >= 0 && extOk.indexOf("\"ok\":true") >= 0, extOk);

                String extAmb = httpReq(port2, "POST", "/ext", "application/json", "{\"k\":\"ambient_hs\",\"v\":\"200,75\"}");
                check("HTTP POST /ext ambient_hs", extAmb.indexOf("200 OK") >= 0 && extAmb.indexOf("\"ok\":true") >= 0, extAmb);

                String extBootResp = httpReq(port2, "POST", "/ext", "application/json", "{\"k\":\"boot_open\",\"v\":1}");
                check("HTTP POST /ext boot_open honestly returns 400 unsupported",
                    extBootResp.indexOf("400 Bad Request") >= 0 && extBootResp.indexOf("\"ok\":false") >= 0
                    && extBootResp.indexOf("\"unsupported\":true") >= 0, extBootResp);

                // 验证 HTTP POST /ext 空气悬挂车速护栏返回 409 Conflict + ok:false 且 0 DSI 写，关闭随时返回 200 OK
                writeTextFile(tmpDash, "n=200 spd=45.0 gm=4 gc=4 rpm=1600 oil=90 cool=89 gbt=75 cab=22.5 out=18 tank=68 rng=540 odo=41234.5 tpfl=2.5 tpfr=2.5 tprl=2.4 tprr=2.4 tpst=0\n");
                MockDsiEnv.clearCalls();
                String extLiftBlk = httpReq(port2, "POST", "/ext", "application/json", "{\"k\":\"suspension_lift\",\"v\":\"1\"}");
                check("HTTP POST /ext suspension_lift=1 at 45km/h -> 409 Conflict & 0 DSI writes",
                    extLiftBlk.indexOf("409 Conflict") >= 0 && extLiftBlk.indexOf("\"ok\":false") >= 0
                    && extLiftBlk.indexOf("安全拦截") >= 0 && MockDsiEnv.callCount() == 0, extLiftBlk);
                MockDsiEnv.clearCalls();
                String extLoadBlk = httpReq(port2, "POST", "/ext", "application/json", "{\"k\":\"suspension_loading\",\"v\":\"1\"}");
                check("HTTP POST /ext suspension_loading=1 at 45km/h -> 409 Conflict & 0 DSI writes",
                    extLoadBlk.indexOf("409 Conflict") >= 0 && extLoadBlk.indexOf("\"ok\":false") >= 0
                    && extLoadBlk.indexOf("安全拦截") >= 0 && MockDsiEnv.callCount() == 0, extLoadBlk);
                MockDsiEnv.clearCalls();
                String extLiftOffOk = httpReq(port2, "POST", "/ext", "application/json", "{\"k\":\"suspension_lift\",\"v\":\"0\"}");
                String extLoadOffOk = httpReq(port2, "POST", "/ext", "application/json", "{\"k\":\"suspension_loading\",\"v\":\"0\"}");
                check("HTTP POST /ext suspension off at 45km/h -> 200 OK",
                    extLiftOffOk.indexOf("200 OK") >= 0 && extLiftOffOk.indexOf("\"ok\":true") >= 0
                    && extLoadOffOk.indexOf("200 OK") >= 0 && extLoadOffOk.indexOf("\"ok\":true") >= 0
                    && MockDsiEnv.callCount() == 2, extLiftOffOk + " | " + extLoadOffOk);
                // 恢复 P 挡 0 km/h
                writeTextFile(tmpDash, "n=201 spd=0.0 gm=1 gc=0 rpm=750 oil=90 cool=89 gbt=75 cab=22.5 out=18 tank=68 rng=540 odo=41234.5 tpfl=2.5 tpfr=2.5 tprl=2.4 tprr=2.4 tpst=0\n");

                // ---- 低配车硬件自适应过滤回归（关闭氛围灯/按摩/空悬/HUD/丹拿/尾门，保留驾驶模式与启停）----
                MockDsiEnv.pushExtViewOptions(
                    0, /* ambient */
                    0, /* drvMassage */
                    0, /* psgMassage */
                    2, /* driveMode */
                    0, /* airSusp */
                    2, /* startStop */
                    0, /* hud */
                    0, /* hudSnow */
                    0, /* dynaudio mask */
                    0  /* boot */
                );
                String lowCaps = httpReq(port2, "GET", "/caps", null, null);
                check("Low-trim /caps extViewOptsReady=true",
                    lowCaps.indexOf("\"extViewOptsReady\":true") >= 0
                        && lowCaps.indexOf("\"hasAmbient\":false") >= 0
                        && lowCaps.indexOf("\"hasDrvMassage\":false") >= 0
                        && lowCaps.indexOf("\"hasPsgMassage\":false") >= 0
                        && lowCaps.indexOf("\"hasAirSuspension\":false") >= 0
                        && lowCaps.indexOf("\"hasHud\":false") >= 0
                        && lowCaps.indexOf("\"hasHudSnow\":false") >= 0
                        && lowCaps.indexOf("\"hasDynaudio\":false") >= 0
                        && lowCaps.indexOf("\"hasBoot\":false") >= 0
                        && lowCaps.indexOf("\"hasDriveMode\":true") >= 0
                        && lowCaps.indexOf("\"hasStartStop\":true") >= 0,
                    lowCaps);

                // 验证低配车 POST /ext 诚实拒绝（400 + ok:false + unsupported:true，零 DSI 调用，零 Toast）
                String[] lowKeys = new String[] {
                    "{\"k\":\"drv_massage\",\"v\":2}",
                    "{\"k\":\"psg_massage\",\"v\":1}",
                    "{\"k\":\"hud_on\",\"v\":1}",
                    "{\"k\":\"hud_snow\",\"v\":1}",
                    "{\"k\":\"suspension_lift\",\"v\":1}",
                    "{\"k\":\"ambient_color\",\"v\":\"暖橙色\"}",
                    "{\"k\":\"sound_eq\",\"v\":\"动感\"}",
                    "{\"k\":\"boot_open\",\"v\":1}"
                };
                for (int li = 0; li < lowKeys.length; li++) {
                    MockDsiEnv.clearCalls();
                    String lr = httpReq(port2, "POST", "/ext", "application/json", lowKeys[li]);
                    check("Low-trim reject " + lowKeys[li],
                        lr.indexOf("400 Bad Request") >= 0 && lr.indexOf("\"ok\":false") >= 0
                            && lr.indexOf("\"unsupported\":true") >= 0 && lr.indexOf("未配备") >= 0
                            && MockDsiEnv.callCount() == 0,
                        lr + " calls=" + MockDsiEnv.callCount());
                }

                // 验证低配车一句话多意图 AI 控车：合法项照常执行，未配备项诚实拒答且不调 DSI
                MockDsiEnv.clearCalls();
                String lowVoice = VoiceParser.parseAndExecute("主驾调到24度、打开主驾座椅按摩、把氛围灯换成暖橙色、关闭自动启停", ctrl);
                check("Low-trim multi-intent honest reply",
                    lowVoice.indexOf("24") >= 0 && lowVoice.indexOf("未配备主驾座椅按摩") >= 0
                        && lowVoice.indexOf("未配备30色氛围灯") >= 0 && lowVoice.indexOf("自动启停已关闭") >= 0,
                    lowVoice);
                String lowCalls = MockDsiEnv.calls.toString();
                check("Low-trim multi-intent zero unequipped DSI writes",
                    lowCalls.indexOf("massage(") < 0 && lowCalls.indexOf("lightRgb(") < 0
                        && lowCalls.indexOf("startStop(false)") >= 0,
                    lowCalls);

                // 验证 state=1 (VIEWOPTIONSTATE_NOT_ACCESSIBLE，如未点火/行驶锁定) 仍被识别为已装备，绝不误杀高配车！
                MockDsiEnv.pushExtViewOptions(1, 1, 0, 2, 1, 2, 1, 1, 0x0F, 1);
                String st1Caps = httpReq(port2, "GET", "/caps", null, null);
                check("High-trim state=1 NOT_ACCESSIBLE still equipped",
                    st1Caps.indexOf("\"hasAmbient\":true") >= 0
                        && st1Caps.indexOf("\"hasDrvMassage\":true") >= 0
                        && st1Caps.indexOf("\"hasPsgMassage\":false") >= 0
                        && st1Caps.indexOf("\"hasAirSuspension\":true") >= 0
                        && st1Caps.indexOf("\"hasHud\":true") >= 0
                        && st1Caps.indexOf("\"hasHudSnow\":true") >= 0
                        && st1Caps.indexOf("\"hasDynaudio\":true") >= 0
                        && st1Caps.indexOf("\"hasBoot\":false") >= 0,
                    st1Caps);

                // 恢复满配 ViewOptions
                MockDsiEnv.pushExtViewOptions(2, 2, 2, 2, 2, 2, 2, 2, 0x0F, 2);
            } finally {
                srv2.stop();
            }
        } finally {
            VehicleExtController.dashStatePath = "/tmp/dash.state";
            VehicleExtController.autoSsOffFlagPath = "/mnt/persist_new/vw_homekit/auto_ss_off";
            tmpDash.delete();
            tmpSsFlag.delete();
        }
    }

    private static void testProbeAllVo(ClimateController ctrl, MdnsResponder mdns) throws Exception {
        // 16.1 未显式请求 /probe_all_vo 前，泊车、胎压和机油仅绑定核心属性，其余临时探针服务保持 0 订阅
        int tireSets = MockDsiEnv.comfortSetCount, oilSets = MockDsiEnv.vsSetCount;
        check("Probe lazy-init zero temp bindings before request",
            MockDsiEnv.parkingSetCount == 1 && tireSets == 3 && MockDsiEnv.daSetCount == 0
                && MockDsiEnv.wlcSetCount == 0 && oilSets == 3 && MockDsiEnv.pmSetCount == 0,
            "counts=p:" + MockDsiEnv.parkingSetCount + ",c:" + MockDsiEnv.comfortSetCount + ",da:" + MockDsiEnv.daSetCount + ",vs:" + MockDsiEnv.vsSetCount);

        java.io.File tmpProbe = java.io.File.createTempFile("vwvc_all_vo_", ".json");
        java.io.File tmpDash = java.io.File.createTempFile("vwvc_probe_dash_", ".state");
        tmpProbe.delete();
        DsiAllVoProbe.probeOutputPath = tmpProbe.getAbsolutePath();
        VehicleExtController.dashStatePath = tmpDash.getAbsolutePath();
        writeTextFile(tmpDash, "n=1 spd=0.0 gm=1 gc=0 rpm=750\n");

        int port3 = 16103;
        VoiceHttpServer srv3 = new VoiceHttpServer(ctrl, mdns, port3);
        srv3.start();
        Thread.sleep(200L);
        try {
            MockDsiEnv.clearCalls();
            String resp = httpReq(port3, "GET", "/probe_all_vo?wait=80", null, null);
            int hdrEnd = resp.indexOf("\r\n\r\n");
            String hdr = hdrEnd >= 0 ? resp.substring(0, hdrEnd) : resp;
            String body = hdrEnd >= 0 ? resp.substring(hdrEnd + 4) : "";

            // 16.2 HTTP 状态码、Content-Type 与 100% 零写入验证
            check("HTTP GET /probe_all_vo 200 JSON",
                hdr.indexOf("200 OK") >= 0 && hdr.indexOf("application/json") >= 0, hdr);
            check("Probe 100% read-only (zero DSI write calls)",
                MockDsiEnv.callCount() == 0, "calls=" + MockDsiEnv.calls);
            check("Probe never subscribes high-freq telemetry",
                !MockDsiEnv.vsSubscribedHighFreq, "vsSubscribedHighFreq=" + MockDsiEnv.vsSubscribedHighFreq);

            // 16.3 临时服务采样后必须全部自动 clearNotification 释放（DSICarParkingSystem 为 shared_core 复用，胎压和机油为 shared_core，仅释放额外属性）
            check("Probe auto-clears temp services after capture",
                MockDsiEnv.parkingSetCount == 2 && MockDsiEnv.parkingClearCount == 0
                    && MockDsiEnv.comfortSetCount == tireSets + 1 && MockDsiEnv.comfortClearCount == 1
                    && MockDsiEnv.daSetCount == 1 && MockDsiEnv.daClearCount == 1
                    && MockDsiEnv.wlcSetCount == 1 && MockDsiEnv.wlcClearCount == 1
                    && MockDsiEnv.vsSetCount == oilSets + 1 && MockDsiEnv.vsClearCount == 1
                    && MockDsiEnv.pmSetCount == 1 && MockDsiEnv.pmClearCount == 1,
                "set/clr=p:" + MockDsiEnv.parkingSetCount + "/" + MockDsiEnv.parkingClearCount
                    + ",c:" + MockDsiEnv.comfortSetCount + "/" + MockDsiEnv.comfortClearCount
                    + ",da:" + MockDsiEnv.daSetCount + "/" + MockDsiEnv.daClearCount
                    + ",vs:" + MockDsiEnv.vsSetCount + "/" + MockDsiEnv.vsClearCount);

            // 16.4 验证已有核心服务复用 & 扩展属性回调 & 多新服务全量读取
            check("Probe DSICarComfort shared_core + Mirror/Sunroof/Lock/Window/RDK",
                body.indexOf("\"DSICarComfort\"") >= 0
                    && body.indexOf("\"mode\": \"shared_core\"") >= 0
                    && body.indexOf("\"updateMirrorViewOptions\"") >= 0
                    && body.indexOf("\"mirrorControlFoldMirrorOut\": {\"state\":1,\"reason\":3}") >= 0
                    && body.indexOf("\"updateSunroofFrontViewOptions\"") >= 0
                    && body.indexOf("\"updateSunroofFrontSunroofState\"") >= 0
                    && body.indexOf("\"updateDoorLockingLockStatus\"") >= 0
                    && body.indexOf("\"updateDoorLockingWindowStatus\"") >= 0
                    && body.indexOf("\"updateWiperViewOptions\"") >= 0
                    && body.indexOf("\"updateBrakeViewOptions\"") >= 0
                    && body.indexOf("\"updateRDKTireDisplay\"") >= 0,
                "comfort check failed");

            check("Probe DSICarParkingSystem shared_core & DriverAssistance & WLC",
                body.indexOf("\"DSICarParkingSystem\"") >= 0
                    && body.indexOf("\"mode\": \"shared_core\"") >= 0
                    && body.indexOf("\"updateVPSCameraStates\"") >= 0
                    && body.indexOf("\"DSICarDriverAssistance\"") >= 0
                    && body.indexOf("\"updateLDWHCASystemOnOff\"") >= 0
                    && body.indexOf("\"DSIWirelessCharging\"") >= 0
                    && body.indexOf("\"updateBatteryLevel\"") >= 0,
                "parking/da/wlc check failed");

            // 16.5 验证边界条件：Float.NaN -> null、引号/换行 JSON 转义、循环引用保护、valid=1 防覆盖
            check("Probe VehicleStates NaN->null & JSON escape & circular_ref",
                body.indexOf("\"batteryVoltage\": 12.6") >= 0
                    && body.indexOf("\"quattroSportTemperatureOil\": null") >= 0
                    && body.indexOf("\"value\": \"WVG\\\"TEST\\nVIN001\"") >= 0
                    && body.indexOf("<circular_ref:org.dsi.ifc.carvehiclestates.DynamicVehicleInfoMidFrequent>") >= 0,
                "vs edge check failed");

            check("Probe PowerManagement valid=1 preserved over trailing valid=2",
                body.indexOf("\"updateCarLocked\"") >= 0
                    && body.indexOf("\"valid\": 1") >= 0
                    && body.indexOf("\"lastValid\": 2") >= 0
                    && body.indexOf("\"updateDriverDoorOpened\"") >= 0,
                "pm valid flag check failed");

            // 16.6 验证单服务抛错 & 缺失服务免疫
            check("Probe isolates throwing & missing services",
                body.indexOf("\"DSICarAuxHeaterCooler\"") >= 0
                    && body.indexOf("simulated ECU offline") >= 0
                    && body.indexOf("\"DSICarHybrid\"") >= 0
                    && body.indexOf("\"bound\": false") >= 0,
                "isolation check failed");

            // 16.7 验证 summary.equipped / notExisting / configurations 精准汇总
            check("Probe summary equipped/notExisting/configurations accurate",
                body.indexOf("\"DSICarComfort.updateMirrorViewOptions.mirrorControlFoldMirrorOut\": {\"state\":1,\"reason\":3}") >= 0
                    && body.indexOf("\"DSICarComfort.updateDoorLockingViewOptions.bootClose\": {\"state\":2,\"reason\":0}") >= 0
                    && body.indexOf("\"DSICarParkingSystem.updateParkingSystemViewOptions.vpsSystemOnOff\": {\"state\":2,\"reason\":0}") >= 0
                    && body.indexOf("\"DSICarComfort.updateDoorLockingViewOptions.rearBlind\"") >= 0
                    && body.indexOf("\"notExisting\"") >= 0
                    && body.indexOf("\"DSICarComfort.updateDoorLockingViewOptions.configuration\"") >= 0
                    && body.indexOf("\"DSICarParkingSystem.updateParkingSystemViewOptions.vpsConfiguration\"") >= 0,
                "summary check failed");

            // 16.8 验证 JSON 基本语法平衡与磁盘原子落盘一致
            check("Probe JSON balanced braces & atomic dump file written",
                isBasicBalancedJson(body) && tmpProbe.exists() && body.equals(readTextFile(tmpProbe)),
                "exists=" + tmpProbe.exists() + " balanced=" + isBasicBalancedJson(body));

            // 16.9 验证 ?cached=1 直接读缓存不二次触发订阅
            String cachedResp = httpReq(port3, "GET", "/probe_all_vo?cached=1", null, null);
            check("Probe ?cached=1 returns cached JSON without re-subscribing",
                cachedResp.indexOf("200 OK") >= 0 && cachedResp.indexOf("\"DSICarComfort\"") >= 0
                    && MockDsiEnv.parkingSetCount == 2 && MockDsiEnv.comfortSetCount == tireSets + 1,
                "parkingSetCount=" + MockDsiEnv.parkingSetCount + " comfortSetCount=" + MockDsiEnv.comfortSetCount);

            // 16.10 验证体检之后，原有控车（空调、驾驶模式、只读闭锁查询）仍 100% 正常工作
            MockDsiEnv.clearCalls();
            String acRep = VoiceParser.parseAndExecute("主驾调到23度，打开主驾座椅加热", ctrl);
            String dmRep = VoiceParser.parseAndExecute("切换标准模式", ctrl);
            String openRep = VoiceParser.parseAndExecute("查一下后备箱关了吗", ctrl);
            check("Core controls intact after probe_all_vo",
                acRep.indexOf("主驾温度已设为23度") >= 0
                    && acRep.indexOf("主驾座椅加热已调到3档") >= 0
                    && dmRep.indexOf("标准模式") >= 0
                    && openRep.indexOf("已关闭") >= 0
                    && MockDsiEnv.callCount() >= 3,
                "ac=" + acRep + " dm=" + dmRep + " open=" + openRep + " calls=" + MockDsiEnv.callCount());
        } finally {
            srv3.stop();
            DsiAllVoProbe.probeOutputPath = "/tmp/vw_all_vo_probe.json";
            VehicleExtController.dashStatePath = "/tmp/dash.state";
            tmpProbe.delete();
            tmpDash.delete();
        }
    }

    private static boolean isBasicBalancedJson(String s) {
        if (s == null) return false;
        String t = s.trim();
        if (!t.startsWith("{") || !t.endsWith("}")) return false;
        int depth = 0;
        boolean inStr = false;
        boolean esc = false;
        for (int i = 0; i < t.length(); i++) {
            char c = t.charAt(i);
            if (inStr) {
                if (esc) { esc = false; continue; }
                if (c == '\\') { esc = true; continue; }
                if (c == '"') { inStr = false; continue; }
                if (c < 32) return false; // JSON 字符串内部禁止裸控制字符
            } else {
                if (c == '"') { inStr = true; continue; }
                if (c == '{' || c == '[') depth++;
                else if (c == '}' || c == ']') {
                    depth--;
                    if (depth < 0) return false;
                }
            }
        }
        return !inStr && depth == 0;
    }

    private static void writeTextFile(java.io.File f, String content) throws Exception {
        java.io.FileOutputStream fos = new java.io.FileOutputStream(f, false);
        try {
            fos.write(content.getBytes("UTF-8"));
            fos.flush();
        } finally {
            fos.close();
        }
    }

    private static String readTextFile(java.io.File f) throws Exception {
        java.io.FileInputStream fis = new java.io.FileInputStream(f);
        ByteArrayOutputStream baos = new ByteArrayOutputStream();
        try {
            byte[] buf = new byte[512];
            int n;
            while ((n = fis.read(buf)) > 0) baos.write(buf, 0, n);
            return new String(baos.toByteArray(), "UTF-8");
        } finally {
            fis.close();
        }
    }

    private static void testHomeKitWatchdogConfig() {
        String[] cmd = ClimateController.buildHomeKitCommand();
        StringBuffer joined = new StringBuffer();
        for (int i = 0; i < cmd.length; i++) {
            if (i > 0) joined.append(' ');
            joined.append(cmd[i]);
        }
        String s = joined.toString();
        check("HomeKit cmd uses --iface auto", s.indexOf("--iface auto") >= 0, s);
        check("HomeKit cmd does NOT hardcode 10.174.189.1", s.indexOf("10.174.189.1") < 0, s);
        check("HomeKit cmd does NOT hardcode bcm0", s.indexOf("--iface bcm0") < 0, s);
        check("HomeKit cmd keeps port 7100 & state path",
            s.indexOf("--port 7100") >= 0 && s.indexOf("/mnt/persist_new/vw_homekit/state.dat") >= 0, s);
        check("HomeKit backoff 1..3 -> 5s",
            ClimateController.computeHomeKitBackoffTicks(1) == 5
                && ClimateController.computeHomeKitBackoffTicks(3) == 5, "backoff 1..3");
        check("HomeKit backoff 4..6 -> 15s",
            ClimateController.computeHomeKitBackoffTicks(4) == 15
                && ClimateController.computeHomeKitBackoffTicks(6) == 15, "backoff 4..6");
        check("HomeKit backoff 7+ -> 30s",
            ClimateController.computeHomeKitBackoffTicks(7) == 30
                && ClimateController.computeHomeKitBackoffTicks(20) == 30, "backoff 7+");
    }

    private static final class MockSystemKeyUtil {
        private final de.vw.mib.collections.ints.IntObjectMultimap mapKeyId2Listeners =
            new de.vw.mib.collections.ints.IntObjectMultimap();
        private final de.vw.mib.collections.ints.IntObjectMultimap mapKeyIdWithKeyboardId2Listeners =
            new de.vw.mib.collections.ints.IntObjectMultimap();
        private final de.vw.mib.collections.ints.IntObjectMultimap mapKeyboardId2Listeners =
            new de.vw.mib.collections.ints.IntObjectMultimap();

        void dispatchPressed(int kid) {
            java.util.Iterator it = mapKeyId2Listeners.getAll(kid).iterator();
            while (it.hasNext()) ((de.vw.mib.asl.api.system.KeyListener) it.next()).onPressed(kid);
        }
        void dispatchReleased(int kid) {
            java.util.Iterator it = mapKeyId2Listeners.getAll(kid).iterator();
            while (it.hasNext()) ((de.vw.mib.asl.api.system.KeyListener) it.next()).onReleased(kid);
        }
    }

    private static final class AsyncServiceWrapper implements java.lang.reflect.InvocationHandler {
        private final Object target;
        AsyncServiceWrapper(Object target) { this.target = target; }
        public Object invoke(Object proxy, java.lang.reflect.Method m, Object[] args) throws Throwable {
            return m.invoke(target, args);
        }
    }

    private static void testPttSiriInterceptor() throws Exception {
        final int PTT_KEY = 15;
        MockSystemKeyUtil sku = new MockSystemKeyUtil();
        de.vw.mib.asl.internal.carplay.common.CarPlayGlobalProperies props =
            new de.vw.mib.asl.internal.carplay.common.CarPlayGlobalProperies();
        de.vw.mib.asl.internal.carplay.speech.SpeechApplicant speech =
            new de.vw.mib.asl.internal.carplay.speech.SpeechApplicant();
        de.vw.mib.asl.internal.carplay.speech.KeyHandler cpKh =
            new de.vw.mib.asl.internal.carplay.speech.KeyHandler(props, speech);
        de.vw.mib.asl.internal.speechgeneral.ptt.DialogActivatorManager vwMgr =
            new de.vw.mib.asl.internal.speechgeneral.ptt.DialogActivatorManager();

        // 模拟 AsyncServiceFactory 将 DialogActivatorManager 包成 $Proxy，并在其前放一个干扰监听器（复现 get(kid) 漏扫）
        de.vw.mib.asl.api.system.KeyListener decoy = new de.vw.mib.asl.api.system.KeyListener() {
            public void onPressed(int k) {}
            public void onReleased(int k) {}
            public void onLongPressed(int k) {}
            public void onLongReleased(int k) {}
            public void onUltraLongPressed(int k) {}
            public void onMultiPressed(int k) {}
        };
        Object vwProxy = java.lang.reflect.Proxy.newProxyInstance(
            de.vw.mib.asl.api.system.KeyListener.class.getClassLoader(),
            new Class[] { de.vw.mib.asl.api.system.KeyListener.class },
            new AsyncServiceWrapper(vwMgr));

        sku.mapKeyId2Listeners.put(PTT_KEY, decoy);
        sku.mapKeyId2Listeners.put(PTT_KEY, vwProxy);
        sku.mapKeyId2Listeners.put(PTT_KEY, cpKh);

        PttSiriInterceptor ptt = new PttSiriInterceptor();
        ptt.setTestForceEnabled(true);
        ptt.setTestReleaseTimings(10L, 35L, 800L);
        boolean hooked = ptt.installOnSystemKeyUtil(sku, 1, "de.vw.mib.asl.api.system.KeyListener");
        check("PTT v4 IntObjectMultimap hook installed", hooked, "hooked=" + hooked);
        check("PTT sets vw.ptt.siri.hooked=1 for SiriShort yield",
            "1".equals(System.getProperty(PttSiriInterceptor.PROP_PTT_HOOKED)),
            "prop=" + System.getProperty(PttSiriInterceptor.PROP_PTT_HOOKED));

        // 场景 1: CarPlay 已连、Siri 空闲（模拟实车异步 45ms 授权激活）-> 短按应吞掉大众语音、唤起 Siri 并自动补发 onLongReleased 完成 Tap-to-Siri 闭环
        speech.asyncActivateDelayMs = 45L;
        sku.dispatchPressed(PTT_KEY);
        sku.dispatchReleased(PTT_KEY);
        check("PTT short-press invokes onLongPressed immediately", speech.startSiriCount == 1,
            "start=" + speech.startSiriCount);
        check("PTT short-press blocks VW speech", vwMgr.vwPressedCount == 0 && vwMgr.vwReleasedCount == 0,
            "vwP=" + vwMgr.vwPressedCount + " vwR=" + vwMgr.vwReleasedCount);
        long waitDeadline = System.currentTimeMillis() + 1000L;
        while (speech.longReleasedCount < 1 && System.currentTimeMillis() < waitDeadline) {
            Thread.sleep(15L);
        }
        check("PTT short-press auto-invokes onLongReleased -> StopSiri(ButtonUp) after async activation",
            speech.longReleasedCount == 1 && speech.stopSiriCount == 1 && speech.siriActive && !speech.wasSiriStart(),
            "longRel=" + speech.longReleasedCount + " stop=" + speech.stopSiriCount
                + " active=" + speech.siriActive + " wasStart=" + speech.wasSiriStart());

        // 场景 2: Siri 正在对话中 -> 再次短按应直接走 KeyHandler.onReleased -> StopSiri 关闭 Siri，绝不二次重开也不弹原厂语音
        sku.dispatchPressed(PTT_KEY);
        sku.dispatchReleased(PTT_KEY);
        Thread.sleep(80L);
        check("PTT short-press stops active Siri without reopen",
            speech.stopSiriCount == 2 && !speech.siriActive && speech.startSiriCount == 1 && speech.longReleasedCount == 1,
            "stop=" + speech.stopSiriCount + " active=" + speech.siriActive
                + " start=" + speech.startSiriCount + " longRel=" + speech.longReleasedCount);
        check("PTT stop-Siri still blocks VW speech", vwMgr.vwPressedCount == 0 && vwMgr.vwReleasedCount == 0,
            "vwP=" + vwMgr.vwPressedCount + " vwR=" + vwMgr.vwReleasedCount);

        // 场景 2b: 短按后尚未补发松手期间若 CarPlay 断连 -> 必须自动取消补发，绝不误发 onLongReleased
        Thread.sleep(950L); // 越过 900ms 冷却期
        speech.asyncActivateDelayMs = 150L;
        sku.dispatchPressed(PTT_KEY);
        sku.dispatchReleased(PTT_KEY);
        Thread.sleep(20L);
        props.connected = false; // 激活完成前断开 CarPlay
        Thread.sleep(260L);
        check("PTT auto-release cancelled on CarPlay disconnect",
            speech.startSiriCount == 2 && speech.longReleasedCount == 1 && speech.stopSiriCount == 2,
            "start=" + speech.startSiriCount + " longRel=" + speech.longReleasedCount + " stop=" + speech.stopSiriCount);
        speech.siriActive = false;
        speech.wasSiriStartFlag = false;
        speech.asyncActivateDelayMs = 0L;

        // 场景 3: CarPlay 未连接 -> 必须原样放行给大众原厂语音
        props.connected = false;
        sku.dispatchPressed(PTT_KEY);
        sku.dispatchReleased(PTT_KEY);
        check("PTT disconnected passthrough to VW speech", vwMgr.vwPressedCount == 1 && vwMgr.vwReleasedCount == 1,
            "vwP=" + vwMgr.vwPressedCount + " vwR=" + vwMgr.vwReleasedCount);

        // 场景 4: restoreAllHooks 还原原始代理
        ptt.restoreAllHooks();
        check("PTT restoreAllHooks clears vw.ptt.siri.hooked",
            !"1".equals(System.getProperty(PttSiriInterceptor.PROP_PTT_HOOKED)),
            "prop=" + System.getProperty(PttSiriInterceptor.PROP_PTT_HOOKED));
        props.connected = true;
        sku.dispatchPressed(PTT_KEY);
        sku.dispatchReleased(PTT_KEY);
        check("PTT restoreAllHooks works", vwMgr.vwPressedCount == 2 && vwMgr.vwReleasedCount == 2,
            "vwP=" + vwMgr.vwPressedCount + " vwR=" + vwMgr.vwReleasedCount);
    }

    private static void testV255AuditFixes(MdnsResponder mdns) throws Exception {
        ClimateController ctrl = new ClimateController();
        check("A-P1-x fresh ClimateController bindForTest", ctrl.bindForTest(), "bind");
        VehicleExtController ext = ctrl.getExtController();
        MockDsiEnv.pushTouaregCn2ZoneViewOptions();
        MockDsiEnv.pushExtViewOptions(2, 2, 2, 2, 2, 2, 2, 2, 0x0F, 2);
        MockDsiEnv.pushInitialState(true, 120, 120, 3, 0, 0);

        // 1) [A-P1-2] toggleClusterMap 每次写入递增 seq + ts，连续两次不删文件也能被 Rebind 识别为变化
        java.io.File tmpToggle = java.io.File.createTempFile("vwvc_tog_v255_", ".flag");
        String origTogglePath = VehicleExtController.clusterTogglePath;
        VehicleExtController.clusterTogglePath = tmpToggle.getAbsolutePath();
        try {
            String r1 = VoiceParser.parseAndExecute("切换仪表地图", ctrl);
            String c1 = readTextFile(tmpToggle);
            String r2 = VoiceParser.parseAndExecute("切回 CarPlay 地图", ctrl);
            String c2 = readTextFile(tmpToggle);
            check("A-P1-2 toggleClusterMap writes distinct seq+ts on consecutive calls",
                r1.indexOf("仪表地图切换指令") >= 0 && r2.indexOf("仪表地图切换指令") >= 0
                && c1.startsWith("seq=") && c1.indexOf(" ts=") > 0 && c1.endsWith("\n")
                && c2.startsWith("seq=") && c2.indexOf(" ts=") > 0 && c2.endsWith("\n")
                && !c1.equals(c2),
                "c1=" + c1.trim() + " c2=" + c2.trim());
        } finally {
            VehicleExtController.clusterTogglePath = origTogglePath;
            tmpToggle.delete();
        }

        // 2) [A-P1-3] ECO 模式 / 节能模式路由至驾驶模式 eco，显式 ECO 空调 / 节能空调仍走空调
        assertReply("A-P1-3 切换ECO模式走驾驶模式", ctrl, "切换ECO模式", "驾驶模式已切换为经济模式", 1);
        check("A-P1-3 切换ECO模式写 driveMode(5)",
            MockDsiEnv.calls.toString().indexOf("driveMode(5)") >= 0
            && MockDsiEnv.calls.toString().indexOf("ecoAc") < 0, MockDsiEnv.calls.toString());
        assertReply("A-P1-3 切换 ECO 模式(带空格)走驾驶模式", ctrl, "切换 ECO 模式", "驾驶模式已切换为经济模式", 1);
        assertReply("A-P1-3 切节能模式走驾驶模式", ctrl, "切节能模式", "驾驶模式已切换为经济模式", 1);
        check("A-P1-3 切节能模式写 driveMode(5)",
            MockDsiEnv.calls.toString().indexOf("driveMode(5)") >= 0, MockDsiEnv.calls.toString());
        assertReply("A-P1-3 关闭ECO模式退回标准驾驶模式", ctrl, "关闭ECO模式", "驾驶模式已切换为标准模式", 1);
        assertReply("A-P1-3 裸词ECO模式零写入", ctrl, "ECO模式", "未执行操作", 0);
        assertReply("A-P1-3 打开ECO空调仍走节能空调", ctrl, "打开ECO空调", "节能空调已打开", 1);
        assertReply("A-P1-3 打开节能空调仍走节能空调", ctrl, "打开节能空调", "节能空调已打开", 1);
        assertReply("A-P1-3 关闭节能空调仍走节能空调", ctrl, "关闭节能空调", "节能空调已关闭", 1);
        assertReply("A-P1-3 打开空调节能模式仍走节能空调", ctrl, "打开空调节能模式", "节能空调已打开", 1);

        // 3) [A-P2-7] 自然语含「当前/不/没」放行 + 真实否定与疑问句仍严格 0 写入
        ctrl.setTempAbsolute(1, 220);
        assertReply("A-P2-7 把当前温度调高两度", ctrl, "把当前温度调高两度", "主驾温度已调高2度，现在24度", 1);
        assertReply("A-P2-7 空调不够冷调低两度", ctrl, "空调不够冷调低两度", "主驾温度已调低2度，现在22度", 1);
        assertReply("A-P2-7 风不够大调大一点", ctrl, "风不够大调大一点", "空调风量已调到", 1);
        assertReply("A-P2-7 主驾座椅加热没开帮我打开", ctrl, "主驾座椅加热没开帮我打开", "主驾座椅加热已调到3档", 1);
        assertReply("A-P2-7 空调没开帮我打开", ctrl, "空调没开帮我打开", "空调已打开", 1);
        assertReply("A-P2-7 特别冷调高两度不被别字误杀", ctrl, "特别冷，把温度调高两度", "主驾温度已调高2度，现在24度", 1);
        assertReply("A-P2-7 这么热调低两度不被么字误杀", ctrl, "这么热调低两度", "主驾温度已调低2度，现在22度", 1);
        assertReply("A-P2-7 空调没关帮我关掉", ctrl, "空调没关帮我关掉", "空调已关闭", 1);
        ctrl.setHvacOn(true);
        MockDsiEnv.clearCalls();
        String bareSeat = VoiceParser.parseAndExecute("主驾座椅没开帮我打开", ctrl);
        check("A-P2-7 主驾座椅没开帮我打开不被否定/查询全局拦截",
            bareSeat.indexOf("未执行操作") < 0, bareSeat);

        String[] realNegations = new String[] {
            "别开空调", "不要开空调", "不用开座椅加热", "别关空调", "不要关自动启停",
            "先别开座椅加热", "先别切运动模式", "不开座椅加热", "不关自动启停",
            "不要把当前温度调高两度", "我没让你打开空调", "千万别把空气悬挂升起来"
        };
        for (int ni = 0; ni < realNegations.length; ni++) {
            MockDsiEnv.clearCalls();
            String nr = VoiceParser.parseAndExecute(realNegations[ni], ctrl);
            check("A-P2-7 真实否定零写入: " + realNegations[ni],
                MockDsiEnv.callCount() == 0 && nr.indexOf("未执行操作") >= 0,
                nr + " calls=" + MockDsiEnv.calls);
        }
        String[] realQueries = new String[] {
            "现在多少度", "当前温度是多少", "当前温度", "有没有开", "关了吗",
            "空调有没有开", "自动启停关了吗", "当前是什么驾驶模式",
            "空调没开", "我没开空调", "座椅加热没开", "氛围灯没开"
        };
        for (int qi = 0; qi < realQueries.length; qi++) {
            MockDsiEnv.clearCalls();
            String qr = VoiceParser.parseAndExecute(realQueries[qi], ctrl);
            check("A-P2-7 真实问句零写入: " + realQueries[qi],
                MockDsiEnv.callCount() == 0 && qr.length() > 0,
                qr + " calls=" + MockDsiEnv.calls);
        }
        assertReply("A-P2-7 当前温度是多少返回状态", ctrl, "当前温度是多少", "主驾", 0);

        // 4) [A-P1-4] MonoTick 1970->2026 (+56年) 校时前跳与回拨防护（含 VehicleHealth / Openings / Trunk / queryOnce）
        long[] fakeWall = new long[] { 10000L }; // 1970-01-01 00:00:10
        MonoTick.testWallClock = fakeWall;
        MonoTick.resetForTest(10000L, MonoTick.INITIAL_MS);
        try {
            long m0 = MonoTick.ms();
            // 1970 状态下写入保养、机油、胎压、车窗与后备箱
            SIAOilInspection siaO = new SIAOilInspection();
            siaO.distanceStatus = siaO.timeStatus = 2; siaO.distance = 8800; siaO.time = 240;
            MockDsiEnv.kombiListener.updateSIAOilInspection(siaO, 1);
            SIAServiceData siaI = new SIAServiceData();
            siaI.distanceStatus = siaI.timeStatus = 2; siaI.distance = 22000; siaI.time = 500;
            MockDsiEnv.kombiListener.updateSIAServiceData(siaI, 1);
            OilLevelData oilD = new OilLevelData();
            oilD.oilsystem = true; oilD.bargraph = true; oilD.warnings = 4; oilD.level = 6;
            ((DSICarVehicleStatesListener) binding(ext, "DSICarVehicleStates")).updateOilLevelData(oilD, 1);
            RDKTireDisplayData tireD = new RDKTireDisplayData();
            tireD.wheelStates = new RDKWheelStates();
            tireD.wheelStates.frontLeft = tireD.wheelStates.frontRight = tireD.wheelStates.rearLeft = tireD.wheelStates.rearRight = 0;
            tireD.wheelPressures = new RDKWheelPressures();
            tireD.wheelPressures.frontLeft = tireD.wheelPressures.frontRight = tireD.wheelPressures.rearLeft = tireD.wheelPressures.rearRight = 25;
            tireD.requiredWheelPressures = new RDKWheelPressures();
            tireD.requiredWheelPressures.frontLeft = tireD.requiredWheelPressures.frontRight = tireD.requiredWheelPressures.rearLeft = tireD.requiredWheelPressures.rearRight = 25;
            ((DSICarComfortListener) binding(ext, "DSICarComfort")).updateRDKTireDisplay(tireD, 1);
            MockDsiEnv.listener.updateAirconPureAirExtended(
                new org.dsi.ifc.caraircondition.AirconPureAirSetup(), 0,
                new org.dsi.ifc.caraircondition.AirconPureAirMessages(false, false, false), 1);
            MockDsiEnv.parkingListener.updateVPSVideoInfo(new org.dsi.ifc.carparkingsystem.VPSVideoInfo(false), 1);
            MockDsiEnv.parkingListener.updatePDCInfo(new org.dsi.ifc.carparkingsystem.PDCInfo(false), 1);

            // 模拟 GPS 授时从 1970 跳变至 2026 (+56 年)
            fakeWall[0] = 1797408000000L;
            long mAfterJump = MonoTick.ms();
            check("A-P1-4 MonoTick clamps 1970->2026 jump",
                mAfterJump >= m0 && (mAfterJump - m0) <= 500L,
                "m0=" + m0 + " after=" + mAfterJump + " diff=" + (mAfterJump - m0));
            assertReply("A-P1-4 1970->2026 后保养未过期", ctrl, "保养还有多久", "还剩8800公里", 0);
            assertReply("A-P1-4 1970->2026 后胎压未过期", ctrl, "胎压正常吗", "左前2.5", 0);
            assertReply("A-P1-4 1970->2026 后机油未过期", ctrl, "机油量多少", "原车刻度6", 0);
            assertReply("A-P1-4 1970->2026 后门窗后备箱未过期", ctrl, "车窗和后备箱关了吗", "均已关闭", 0);

            // 模拟墙钟向后回拨 1 小时：MonoTick 绝不回退，且 ticker 仍按 100ms 推进
            fakeWall[0] -= 3600000L;
            long mAfterRollback = MonoTick.ms();
            check("A-P1-4 MonoTick never rolls back on wall-clock rollback",
                mAfterRollback >= mAfterJump, "before=" + mAfterJump + " after=" + mAfterRollback);
            long mAfterTickAnomaly = MonoTick.sampleWall(fakeWall[0] - 5000L, 100L, true);
            check("A-P1-4 MonoTick ticker advances on rollback (no cooldown deadlock)",
                mAfterTickAnomaly == mAfterRollback + 100L,
                "before=" + mAfterRollback + " after=" + mAfterTickAnomaly);

            // 验证 queryOnce 5000ms 冷却在墙钟回拨后绝不死锁
            MonoTick.advanceForTest(62000L); // 让油位过期
            long[] lastQ = (long[]) fieldOf(ext, "lastQuery").get(ext);
            lastQ[1] = 0L;
            MockDsiEnv.readOil = oilD;
            MockDsiEnv.readValidity = 1;
            assertReply("A-P1-4 首次按需查机油成功", ctrl, "机油量多少", "原车刻度6", 0);
            // 立刻再查被 5s 冷却拦住
            assertReply("A-P1-4 5s 冷却期内不重复查", ctrl, "机油量多少", "过期", 0);
            // 墙钟大幅回拨后再推进 5100ms，冷却必须正常解除
            fakeWall[0] -= 7200000L;
            MonoTick.ms();
            MonoTick.advanceForTest(5100L);
            assertReply("A-P1-4 墙钟回拨后 5s 冷却正常解除不死锁", ctrl, "机油量多少", "原车刻度6", 0);
            MockDsiEnv.readOil = null;
        } finally {
            MonoTick.clearTestWallClock();
        }

        // 5) [A-P1-5] DSI 回调 validFlag != 1 必须忽略 + ClimateController.isVoAvailable() 放行 state == 1
        {
            // 先在满配高配上推送全零 validFlag=2 无效帧，所有硬件能力与状态必须纹丝不动
            MockDsiEnv.pushHighSpec4ZoneSwhViewOptions();
            MockDsiEnv.pushTouaregCn2ZoneViewOptions();
            MockDsiEnv.pushHighSpec4ZoneSwhViewOptions();
            MockDsiEnv.pushExtViewOptions(2, 2, 2, 2, 2, 2, 2, 2, 0x0F, 2);
            ctrl.setTempAbsolute(1, 230);
            ext.setDriveMode("sport");

            org.dsi.ifc.caraircondition.AirconMasterViewOptions zeroM = new org.dsi.ifc.caraircondition.AirconMasterViewOptions();
            zeroM.airconEcoAC = new org.dsi.ifc.caraircondition.CarViewOption(0);
            zeroM.airconPureAirExtended = new org.dsi.ifc.caraircondition.CarViewOption(0);
            zeroM.airconSteeringWheelHeaterViewOptions = new org.dsi.ifc.caraircondition.AirconSteeringWheelHeaterViewOptions();
            zeroM.configuration = new org.dsi.ifc.caraircondition.AirconMasterConfiguration(2, false, false);
            MockDsiEnv.listener.updateAirconViewOptionsMaster(zeroM, 2); // validFlag=2 INVALID!

            org.dsi.ifc.caraircondition.AirconRowViewOptions zeroR1 = new org.dsi.ifc.caraircondition.AirconRowViewOptions();
            zeroR1.zoneLeftViewOptions = new org.dsi.ifc.caraircondition.AirconZoneViewOptions(0, 0, 0);
            zeroR1.zoneRightViewOptions = new org.dsi.ifc.caraircondition.AirconZoneViewOptions(0, 0, 0);
            MockDsiEnv.listener.updateAirconViewOptionsRow1(zeroR1, 2); // validFlag=2 INVALID!
            MockDsiEnv.listener.updateAirconTempZone1(new org.dsi.ifc.caraircondition.AirconTemp(60, 0), 2);

            org.dsi.ifc.carlight.IntLightViewOptions zeroLight = new org.dsi.ifc.carlight.IntLightViewOptions();
            MockDsiEnv.lightListener.updateIntLightViewOptions(zeroLight, 2);
            org.dsi.ifc.carseat.SeatViewOptions zeroSeat = new org.dsi.ifc.carseat.SeatViewOptions();
            MockDsiEnv.seatListener.updateSeatViewOptions(zeroSeat, 2);
            org.dsi.ifc.cardrivingcharacteristics.CharismaViewOptions zeroChar = new org.dsi.ifc.cardrivingcharacteristics.CharismaViewOptions();
            MockDsiEnv.driveListener.updateCharismaViewOptions(zeroChar, 2);
            org.dsi.ifc.cardrivingcharacteristics.SuspensionControlViewOptions zeroSusp = new org.dsi.ifc.cardrivingcharacteristics.SuspensionControlViewOptions();
            MockDsiEnv.driveListener.updateSuspensionControlViewOptions(zeroSusp, 2);
            MockDsiEnv.driveListener.updateCharismaActiveProfile(5, 2);
            org.dsi.ifc.carkombi.HUDViewOptions zeroHud = new org.dsi.ifc.carkombi.HUDViewOptions();
            MockDsiEnv.kombiListener.updateHUDViewOptions(zeroHud, 2);
            MockDsiEnv.soundListener.updatePresetEQList(0, 2);
            MockDsiEnv.soundListener.updatePresetPositionList(0, 2);

            String capsAfterInvalid = ctrl.formatCapabilitiesJson("test");
            check("A-P1-5 validFlag=2 invalid frames ignored across climate & ext",
                capsAfterInvalid.indexOf("\"hasSteeringWheelHeat\":true") >= 0
                && capsAfterInvalid.indexOf("\"hasRow2\":true") >= 0
                && capsAfterInvalid.indexOf("\"hasDrvSeatVent\":true") >= 0
                && capsAfterInvalid.indexOf("\"hasAmbient\":true") >= 0
                && capsAfterInvalid.indexOf("\"hasDrvMassage\":true") >= 0
                && capsAfterInvalid.indexOf("\"hasAirSuspension\":true") >= 0
                && capsAfterInvalid.indexOf("\"hasHud\":true") >= 0
                && capsAfterInvalid.indexOf("\"hasDynaudio\":true") >= 0
                && capsAfterInvalid.indexOf("\"drvTempC\":23") >= 0
                && capsAfterInvalid.indexOf("\"driveMode\":\"sport\"") >= 0,
                capsAfterInvalid);

            // 验证 ClimateController.isVoAvailable() 放行 state == 1 (NOT_ACCESSIBLE，如未点火/关空调)
            org.dsi.ifc.caraircondition.AirconMasterViewOptions st1M = new org.dsi.ifc.caraircondition.AirconMasterViewOptions();
            st1M.airconEcoAC = new org.dsi.ifc.caraircondition.CarViewOption(1);
            st1M.airconPureAirExtended = new org.dsi.ifc.caraircondition.CarViewOption(1);
            st1M.airconSteeringWheelHeaterViewOptions = new org.dsi.ifc.caraircondition.AirconSteeringWheelHeaterViewOptions();
            st1M.airconSteeringWheelHeaterViewOptions.heating = new org.dsi.ifc.caraircondition.CarViewOption(1);
            st1M.configuration = new org.dsi.ifc.caraircondition.AirconMasterConfiguration(2, false, false);
            MockDsiEnv.listener.updateAirconViewOptionsMaster(st1M, 1);

            org.dsi.ifc.caraircondition.AirconRowViewOptions st1R1 = new org.dsi.ifc.caraircondition.AirconRowViewOptions();
            st1R1.zoneLeftViewOptions = new org.dsi.ifc.caraircondition.AirconZoneViewOptions(1, 1, 1);
            st1R1.zoneRightViewOptions = new org.dsi.ifc.caraircondition.AirconZoneViewOptions(1, 1, 1);
            st1R1.configuration = new org.dsi.ifc.caraircondition.AirconRowConfiguration(7, 12);
            MockDsiEnv.listener.updateAirconViewOptionsRow1(st1R1, 1);

            String capsSt1 = ctrl.formatCapabilitiesJson("test");
            check("A-P1-5 ClimateController state==1 keeps all equipped options",
                capsSt1.indexOf("\"hasSteeringWheelHeat\":true") >= 0
                && capsSt1.indexOf("\"hasDrvSeatHeat\":true") >= 0
                && capsSt1.indexOf("\"hasPsgSeatHeat\":true") >= 0
                && capsSt1.indexOf("\"hasDrvSeatVent\":true") >= 0
                && capsSt1.indexOf("\"hasPsgSeatVent\":true") >= 0
                && capsSt1.indexOf("\"hasAirCare\":true") >= 0
                && capsSt1.indexOf("\"hasEcoAc\":true") >= 0
                && capsSt1.indexOf("\"hasAirDist\":true") >= 0,
                capsSt1);
            assertReply("A-P1-5 state==1 放行方向盘加热", ctrl, "打开方向盘加热", "方向盘加热已调到", 1);
            assertReply("A-P1-5 state==1 放行座椅通风", ctrl, "打开座椅通风", "主驾座椅通风已调到3档", 1);
            assertReply("A-P1-5 state==1 放行空气净化", ctrl, "打开空气净化", "空气净化已打开", 1);
            MockDsiEnv.pushTouaregCn2ZoneViewOptions();
        }

        // 6) [A-P1-6] 后备箱单路 Readback（仅 PDC 或仅 VPS）& 单路 invalid 不覆盖另一路有效关闭
        {
            long staleT = MonoTick.ms() - 62000L;
            fieldOf(ext, "vpsTrunkValid").setBoolean(ext, true);
            fieldOf(ext, "pdcTrunkValid").setBoolean(ext, true);
            fieldOf(ext, "vpsTrunkOpen").setBoolean(ext, false);
            fieldOf(ext, "pdcTrunkOpen").setBoolean(ext, false);
            fieldOf(ext, "vpsTrunkTimestamp").setLong(ext, staleT);
            fieldOf(ext, "pdcTrunkTimestamp").setLong(ext, staleT);
            long[] lastQ = (long[]) fieldOf(ext, "lastQuery").get(ext);
            try {
                lastQ[2] = 0L;
                MockDsiEnv.readOnlyPdcClose = true;
                MockDsiEnv.readValidity = 1;
                assertReply("A-P1-6 仅 PDC 单路返回关闭即有效", ctrl, "后备箱关了吗", "原车反馈后备箱已关闭", 0);
                MockDsiEnv.readOnlyPdcClose = false;

                lastQ[2] = 0L;
                MockDsiEnv.readOnlyVpsClose = true;
                assertReply("A-P1-6 仅 VPS 单路返回关闭即有效", ctrl, "后备箱关了吗", "原车反馈后备箱已关闭", 0);
                MockDsiEnv.readOnlyVpsClose = false;

                lastQ[2] = 0L;
                MockDsiEnv.readVpsInvalidPdcClose = true;
                assertReply("A-P1-6 VPS无效不覆盖PDC有效关闭", ctrl, "后备箱关了吗", "原车反馈后备箱已关闭", 0);
                MockDsiEnv.readVpsInvalidPdcClose = false;

                lastQ[2] = 0L;
                MockDsiEnv.readOnlyPdcClose = true;
                MockDsiEnv.readValidity = 2;
                assertReply("A-P1-6 单路无效报数据无效", ctrl, "后备箱关了吗", "原车数据无效", 0);
            } finally {
                MockDsiEnv.readOnlyPdcClose = false;
                MockDsiEnv.readOnlyVpsClose = false;
                MockDsiEnv.readVpsInvalidPdcClose = false;
                MockDsiEnv.readValidity = 1;
            }
        }

        // 7) [A-P2-6] 挡位范围 1..13（含 gm=13 D挡 / gm=11 S挡 / gm=10,12 M挡 / gm=9 B挡）
        java.io.File tmpDashGear = java.io.File.createTempFile("vwvc_gear_", ".state");
        String origDash = VehicleExtController.dashStatePath;
        VehicleExtController.dashStatePath = tmpDashGear.getAbsolutePath();
        try {
            int[] validGms = new int[] { 9, 10, 11, 12, 13 };
            String[] expectPrefixes = new String[] { "B", "M", "S", "M", "D" };
            for (int gi = 0; gi < validGms.length; gi++) {
                writeTextFile(tmpDashGear, "n=400 spd=38.0 gm=" + validGms[gi] + " gc=4 rpm=1800\n");
                VehicleExtController.DashSnapshot ds = ext.readDashSnapshot();
                check("A-P2-6 gm=" + validGms[gi] + " hasGear=true & label=" + expectPrefixes[gi] + "4",
                    ds.hasGear && (expectPrefixes[gi] + "4").equals(ds.gearLabel) && !ds.parked,
                    "hasGear=" + ds.hasGear + " label=" + ds.gearLabel);
            }
            writeTextFile(tmpDashGear, "n=401 spd=45.0 gm=13 gc=5 rpm=1900\n");
            String capsGm13 = ctrl.formatCapabilitiesJson("test");
            check("A-P2-6 gm=13 /caps hasParkedSensor=true & gear=D5",
                capsGm13.indexOf("\"hasParkedSensor\":true") >= 0 && capsGm13.indexOf("\"gear\":\"D5\"") >= 0,
                capsGm13);
            writeTextFile(tmpDashGear, "n=402 spd=0.0 gm=14 gc=0 rpm=750\n");
            check("A-P2-6 gm=14 out of range hasGear=false", !ext.readDashSnapshot().hasGear, "gm=14");
        } finally {
            VehicleExtController.dashStatePath = origDash;
            tmpDashGear.delete();
        }

        // 8) [A-P1-7] VoiceHttpServer 12 并发饱和时立即回 503，绝不在 accept 线程阻塞
        int portBusy = 16105;
        VoiceHttpServer srvBusy = new VoiceHttpServer(ctrl, mdns, portBusy);
        srvBusy.start();
        Thread.sleep(200L);
        Socket[] idleSocks = new Socket[12];
        try {
            for (int i = 0; i < 12; i++) {
                idleSocks[i] = new Socket("127.0.0.1", portBusy);
                idleSocks[i].setSoTimeout(3000);
            }
            // 等待 accept 线程把 12 个工作线程全部拉起
            Thread.sleep(250L);
            long tStart = MonoTick.ms();
            String resp503 = httpReq(portBusy, "GET", "/ping", null, null);
            long elapsed = MonoTick.ms() - tStart;
            check("A-P1-7 13th connection gets fast 503 without blocking accept()",
                resp503.indexOf("503 Service Unavailable") >= 0 && elapsed < 1000L,
                "elapsed=" + elapsed + "ms resp=" + resp503);
            for (int i = 0; i < 12; i++) {
                if (idleSocks[i] != null) { try { idleSocks[i].close(); } catch (Throwable ignored) {} idleSocks[i] = null; }
            }
            Thread.sleep(200L);
            String respAfter = httpReq(portBusy, "GET", "/ping", null, null);
            check("A-P1-7 server recovers 200 OK immediately after idle sockets close",
                respAfter.indexOf("200 OK") >= 0 && respAfter.endsWith("ok"), respAfter);
        } finally {
            for (int i = 0; i < 12; i++) {
                if (idleSocks[i] != null) { try { idleSocks[i].close(); } catch (Throwable ignored) {} }
            }
            srvBusy.stop();
        }
        ext.cleanup();
    }

    /** 车主日常说法：三档升降、别名、客气话，以及听不懂时绝不动车。 */
    private static void testOwnerPhrasing() throws Exception {
        ClimateController ctrl = new ClimateController();
        ctrl.bindForTest();
        MockDsiEnv.pushTouaregCn2ZoneViewOptions();
        MockDsiEnv.pushHighSpec4ZoneSwhViewOptions();
        MockDsiEnv.pushExtViewOptions(2, 2, 2, 2, 2, 2, 2, 2, 15, 0);
        String[] fn = { "座椅加热", "座椅通风" };
        for (int f = 0; f < 2; f++) {
            for (int cur = 0; cur <= 3; cur++) {
                String[][] step = { { "升", "1" }, { "加", "1" }, { "调高", "1" }, { "降", "-1" }, { "减", "-1" }, { "调低", "-1" } };
                for (int k = 0; k < step.length; k++) {
                    for (int n = 1; n <= 2; n++) {
                        MockDsiEnv.pushInitialState(true, 120, 120, 3, 0, 0);
                        if (f == 0) ctrl.setSeatHeat(1, cur); else ctrl.setSeatVent(1, cur);
                        MockDsiEnv.clearCalls();
                        int want = Math.max(0, Math.min(3, cur + n * Integer.parseInt(step[k][1])));
                        String q = fn[f] + step[k][0] + (n == 1 ? "一" : "两") + (k % 2 == 0 ? "档" : "挡");
                        String expect = want == cur ? "已经" : (want == 0 ? "已关闭" : "已调到" + want + "档");
                        assertReply("三档升降 当前" + cur, ctrl, q, expect, want == cur ? 0 : 1);
                    }
                }
            }
        }
        String[][] ok = {
            { "座椅加热一挡", "座椅加热已调到1档" }, { "座椅加热二挡", "座椅加热已调到2档" }, { "座椅通风三挡", "座椅通风已调到3档" },
            { "开前玻璃除雾", "前挡除雾已打开" }, { "关前玻璃除雾", "前挡除雾已关闭" }, { "副驾调到二十六度", "副驾温度已设为26度" },
            { "打开运动驾驶", "运动模式" }, { "切换到舒适驾驶", "舒适模式" }, { "切换到越野", "越野模式" }, { "打开个性驾驶", "个性" },
            { "可以把座椅加热打开吗", "座椅加热已调到3档" }, { "能不能帮我把空调调到24度", "主驾温度已设为24度" },
            { "太冷了把座椅加热打开", "主驾座椅加热已调到3档" }, { "副驾太热了", "副驾温度已调低2度" },
            { "空调26度风大一点", "主驾温度已设为26度，空调风量已调到4档" }, { "取消按摩", "按摩已关闭" },
            { "关闭座椅加热，打开雨刮", "没听懂“打开雨刮”" },
            { "座椅加热降低为1档", "主驾座椅加热已调到1档" }, { "座椅加热减少到2档", "主驾座椅加热已调到2档" },
            { "座椅通风调低至1档", "主驾座椅通风已调到1档" }, { "加热座椅", "主驾座椅加热已调到3档" },
            { "天气太热了把空调打开", "空调已打开" }, { "快点把空调打开", "空调已打开" }, { "赶紧打开空调", "空调已打开" },
            { "打开空调谢谢", "空调已打开" }, { "温度调高两度谢谢", "主驾温度已调高2度" }, { "温度调到24度左右", "主驾温度已设为24度" },
            { "全车24度", "主驾温度已设为24度" }, { "可以主驾26度副驾24度", "主驾温度已设为26度，副驾温度已设为24度" }
        };
        for (int i = 0; i < ok.length; i++) {
            MockDsiEnv.pushInitialState(true, 120, 120, 3, 1, 1);
            MockDsiEnv.clearCalls();
            assertReply("车主说法", ctrl, ok[i][0], ok[i][1], -1);
        }
        String[] none = {
            "座椅加热5档", "方向盘加热四档", "风速调到九档", "调到35度", "空调调到10度", "运动驾驶", "可以升高悬架吗", "能不能切换运动驾驶",
            "车身升高", "降低速度", "减速", "把车速调高一点", "导航去空调维修店", "打开空调滤芯", "今天外面24度", "我想喝热一点的水",
            "播放高一点", "加一下微信", "外面太冷了", "孩子有点热", "座椅加热开了吗", "空调开着吗", "取消导航", "离开运动驾驶"
        };
        for (int i = 0; i < none.length; i++) {
            MockDsiEnv.pushInitialState(true, 120, 120, 3, 1, 1);
            MockDsiEnv.clearCalls();
            String reply = VoiceParser.parseAndExecute(none[i], ctrl);
            check("不猜 [" + none[i] + "]", MockDsiEnv.callCount() == 0, reply + " calls=" + MockDsiEnv.calls);
        }
    }

    private static void assertReply(String name, ClimateController ctrl, String input, String expectSub, int expectCalls) {
        MockDsiEnv.clearCalls();
        String rep = VoiceParser.parseAndExecute(input, ctrl);
        int calls = MockDsiEnv.callCount();
        boolean ok = rep != null && rep.indexOf(expectSub) >= 0 && (expectCalls < 0 || calls == expectCalls);
        check(name + " [" + input + "]", ok, "reply=" + rep + " calls=" + calls + " (expectSub=" + expectSub + " expectCalls=" + expectCalls + ")");
    }

    /** 口语精度：百分比个位数、后排座椅、降回标准高度、关小、座椅冷热感受。 */
    private static void testSpokenPrecision(ClimateController ctrl) {
        MockDsiEnv.pushExtViewOptions(2, 2, 2, 2, 2, 2, 2, 2, 255, 2);
        String[][] cases = new String[][] {
            { "把氛围灯亮度调到百分之三十五", "氛围灯亮度已调到35%", "lightIllum(1,35)" },
            { "氛围灯亮度百分之八", "氛围灯亮度已调到8%", "lightIllum(1,8)" },
            { "氛围灯亮度百分之百", "氛围灯亮度已调到100%", "lightIllum(1,100)" },
            { "把抬头显示亮度调到百分之二十五", "抬头显示亮度已调到25%", "hudBright(25)" },
            { "风量调到百分之三十五", "空调风量已调到2档", "fan(1,2)" },
            { "加热后排座椅", "后排座椅暂不支持", null },
            { "后排座椅通风", "后排座椅暂不支持", null },
            { "左后座椅加热打开", "后排座椅暂不支持", null },
            { "关闭前后座椅", "座椅加热和通风已全部关闭", "seatHeat(2,0,0)" },
            { "主驾和副驾座椅加热打开", "副驾座椅加热已调到3档", "seatHeat(2,1,6)" },
            { "打开后挡风玻璃加热", "后挡加热已打开", "rearDefrost(true)" },
            { "悬架降回标准高度", "空气悬挂已恢复标准高度", "suspLift(false)" },
            { "降回标准高度", "未执行操作", null },
            { "座椅高度调高", "未执行操作", null },
            { "座椅加热关小一点", "主驾座椅加热已调到1档", "seatHeat(1,1,2)" },
            { "风量关小一点", "空调风量已调到3档", "fan(1,3)" },
            { "把风关小一点", "空调风量已调到3档", "fan(1,3)" },
            { "空调关小一点", "空调风量已调到3档", "fan(1,3)" },
            { "空调开大一点", "空调风量已调到5档", "fan(1,5)" },
            { "空调温度关小一点", "主驾温度已调低", "temp(1,1" },
            { "氛围灯关小一点", "氛围灯亮度已调到", "lightIllum(1," },
            { "座椅按摩关小一点", "1档", "massage(1,1,1)" },
            { "关闭空调", "空调已关闭", "row(1,false)" },
            { "座椅太热了", "主驾座椅加热已调到1档", "seatHeat(1,1,2)" },
            { "座椅太热了，温度调到24度", "主驾座椅加热已调到1档，主驾温度已设为24度", "temp(1,140)" },
            { "副驾座椅有点冷", "副驾座椅加热已调到3档", "seatHeat(2,1,6)" },
            { "太热了", "主驾温度已调低2度", "temp(1,100)" },
            { "太冷了把座椅加热打开", "主驾座椅加热已调到3档", "[seatHeat(1,1,6)]" },
            { "太冷了座椅加热打开", "主驾座椅加热已调到3档", "[seatHeat(1,1,6)]" },
            { "太冷了，把座椅加热打开", "主驾座椅加热已调到3档", "[seatHeat(1,1,6)]" },
            { "太热了把座椅通风打开", "未配备主驾座椅通风", null },
            { "太热座椅通风关掉", "未配备主驾座椅通风", null },
            { "太热了把座椅加热关掉", "主驾座椅加热已关闭", "[seatHeat(1,0,0)]" },
            { "副驾有点冷把座椅加热打开", "副驾座椅加热已调到3档", "[seatHeat(2,1,6)]" },
            { "座椅加热太热了", "主驾座椅加热已调到1档", "[seatHeat(1,1,2)]" },
            { "座椅加热太冷了", "主驾座椅加热已调到3档", "[seatHeat(1,1,6)]" }
        };
        for (int i = 0; i < cases.length; i++) {
            MockDsiEnv.pushInitialState(true, 120, 120, 4, 2, 2);
            MockDsiEnv.clearCalls();
            String rep = VoiceParser.parseAndExecute(cases[i][0], ctrl);
            String calls = MockDsiEnv.calls.toString();
            boolean ok = rep != null && rep.indexOf(cases[i][1]) >= 0
                && (cases[i][2] == null ? MockDsiEnv.callCount() == 0 : calls.indexOf(cases[i][2]) >= 0);
            check("口语精度 [" + cases[i][0] + "]", ok, "reply=" + rep + " calls=" + calls);
        }
        MockDsiEnv.pushInitialState(true, 120, 120, 4, 2, 2);
    }

    private static void testMdnsPackets() {
        byte[] ip4 = new byte[] { 10, (byte) 174, (byte) 189, 1 };
        byte[] respA = MdnsResponder.buildMdnsResponse(0x1234, ip4, true, false, false);
        check("mDNS A header QR/AA", MdnsResponder.readU16(respA, 2) == 0x8400, "flags=" + MdnsResponder.readU16(respA, 2));
        check("mDNS A ANCOUNT=1", MdnsResponder.readU16(respA, 6) == 1, "an=" + MdnsResponder.readU16(respA, 6));
        check("mDNS A ARCOUNT=1 (NSEC)", MdnsResponder.readU16(respA, 10) == 1, "ar=" + MdnsResponder.readU16(respA, 10));

        int[] posRef = new int[] { 12 };
        String decoded = MdnsResponder.decodeDnsName(respA, 0, respA.length, posRef);
        check("mDNS decode touareg.local", "touareg.local".equals(decoded), "decoded=" + decoded);
        check("mDNS A record type=1", MdnsResponder.readU16(respA, posRef[0]) == 1, "type=" + MdnsResponder.readU16(respA, posRef[0]));
        int rdataOff = posRef[0] + 10;
        boolean ipMatch = (respA[rdataOff] == 10 && (respA[rdataOff + 1] & 0xFF) == 174
            && (respA[rdataOff + 2] & 0xFF) == 189 && respA[rdataOff + 3] == 1);
        check("mDNS A record IP=10.174.189.1", ipMatch, "ip mismatch");

        byte[] respAAAA = MdnsResponder.buildMdnsResponse(0x5678, ip4, false, true, true);
        check("mDNS AAAA unicast txId", MdnsResponder.readU16(respAAAA, 0) == 0x5678, "id");
        check("mDNS AAAA NSEC ANCOUNT=1", MdnsResponder.readU16(respAAAA, 6) == 1, "an");

        // 纯 IPv6 有线 CarPlay 链路本地 AAAA 应答验证
        byte[] ip6 = new byte[] {
            (byte) 0xFE, (byte) 0x80, 0, 0, 0, 0, 0, 0,
            0x02, 0x11, 0x22, (byte) 0xFF, (byte) 0xFE, 0x33, 0x44, 0x55
        };
        byte[] respV6Only = MdnsResponder.buildMdnsResponse(0x2233, null, ip6, false, true, true);
        check("mDNS v6-only ANCOUNT=1", MdnsResponder.readU16(respV6Only, 6) == 1, "an=" + MdnsResponder.readU16(respV6Only, 6));
        check("mDNS v6-only ARCOUNT=1 (NSEC)", MdnsResponder.readU16(respV6Only, 10) == 1, "ar=" + MdnsResponder.readU16(respV6Only, 10));
        int[] pos6 = new int[] { 12 };
        String dec6 = MdnsResponder.decodeDnsName(respV6Only, 0, respV6Only.length, pos6);
        check("mDNS v6-only decode touareg.local", "touareg.local".equals(dec6), "dec=" + dec6);
        check("mDNS v6-only type=28 (AAAA)", MdnsResponder.readU16(respV6Only, pos6[0]) == 28, "t=" + MdnsResponder.readU16(respV6Only, pos6[0]));
        check("mDNS v6-only rdlen=16", MdnsResponder.readU16(respV6Only, pos6[0] + 8) == 16, "l=" + MdnsResponder.readU16(respV6Only, pos6[0] + 8));

        // 双栈 A + AAAA 应答验证
        byte[] respDual = MdnsResponder.buildMdnsResponse(0x3344, ip4, ip6, true, true, false);
        check("mDNS dual ANCOUNT=2 (A+AAAA)", MdnsResponder.readU16(respDual, 6) == 2, "an=" + MdnsResponder.readU16(respDual, 6));
        check("mDNS dual ARCOUNT=1 (NSEC)", MdnsResponder.readU16(respDual, 10) == 1, "ar=" + MdnsResponder.readU16(respDual, 10));
    }

    /** 陌生网页控车必须 403 且不下发任何写入；快捷指令、8080 反代、本页自身照常可用。 */
    private static void testWebRequestGuard(int port) throws Exception {
        final String ua = "User-Agent: Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X)\r\n";
        final String own = "Host: touareg.local:6001\r\n";
        final String q = "{\"q\":\"打开座椅加热\"}";
        String[][] denied = new String[][] {
            { "网页跨站 POST", "POST", "/voice", own + ua + "Origin: http://evil.example\r\n", q },
            { "网页跨站表单 Origin null", "POST", "/ext", own + ua + "Origin: null\r\n", "k=hud_on&v=0" },
            { "网页图片 GET 控车", "GET", "/ac?k=hvac_on&v=0", own + ua, null },
            { "网页图片 GET /probe_all_vo", "GET", "/probe_all_vo?wait=5000&keep=1", own + ua, null },
            { "网页图片 GET /probe_all_vo/", "GET", "/probe_all_vo/?wait=5000&keep=1", own + ua, null },
            { "网页带来源 GET /probe_all_vo", "GET", "/probe_all_vo?wait=100", own + "Referer: http://evil.example/a\r\n", null },
            { "域名重绑定 GET /probe_all_vo", "GET", "/probe_all_vo?wait=100", "Host: evil.example:6001\r\n" + ua, null },
            { "网页跳转 GET 语音", "GET", "/voice?q=" + URLEncoder.encode("关闭空调", "UTF-8"), own + ua, null },
            { "网页带来源 GET", "GET", "/ac?k=hvac_on&v=0", own + "Referer: http://evil.example/a\r\n", null },
            { "域名重绑定读快照", "GET", "/snapshot", "Host: evil.example:6001\r\n" + ua, null },
            { "域名重绑定控车", "POST", "/voice", "Host: evil.example:6001\r\nOrigin: http://evil.example:6001\r\n" + ua, q },
            { "伪装数字开头域名", "GET", "/snapshot", "Host: 10.174.189.1.evil.example\r\n", null }
        };
        for (int i = 0; i < denied.length; i++) {
            MockDsiEnv.clearCalls();
            String resp = rawHttp(port, denied[i][1], denied[i][2], denied[i][3], denied[i][4]);
            check("6001 拒绝 " + denied[i][0], resp.indexOf("403 Forbidden") >= 0 && MockDsiEnv.callCount() == 0,
                resp + " calls=" + MockDsiEnv.calls);
        }
        final String page = "X-Touareg-Page: 1\r\n";
        String[][] allowed = new String[][] {
            { "快捷指令 POST", "POST", "/voice", own + "User-Agent: BackgroundShortcutRunner/1 CFNetwork/1 Darwin/24\r\nContent-Type: application/json\r\n", q },
            { "快捷指令 POST(浏览器 UA)", "POST", "/voice", own + ua + "Content-Type: application/json\r\n", q },
            { "快捷指令 GET 快照", "GET", "/snapshot", own, null },
            { "8080 反代 GET", "GET", "/ac?k=hvac_on&v=1", "Host: 127.0.0.1:6001\r\n", null },
            { "无 Host 本机调用", "GET", "/caps", "", null },
            { "本页 GET 控车", "GET", "/ac?k=hvac_on&v=1", own + ua + page + "Referer: http://touareg.local:6001/\r\n", null },
            { "本页 POST 控车", "POST", "/voice", own + ua + page + "Origin: http://touareg.local:6001\r\nContent-Type: application/json\r\n", q },
            { "IPv6 地址访问本页", "GET", "/", "Host: [fe80::1]:6001\r\n" + ua, null },
            { "从别处链接打开本页", "GET", "/", own + ua + "Referer: http://touareg.local:8080/\r\n", null }
        };
        for (int i = 0; i < allowed.length; i++) {
            String resp = rawHttp(port, allowed[i][1], allowed[i][2], allowed[i][3], allowed[i][4]);
            check("6001 放行 " + allowed[i][0], resp.indexOf("200 OK") >= 0, resp);
        }
        String home = rawHttp(port, "GET", "/", own + ua, null);
        check("6001 本页请求统一带专用头", home.indexOf("fetch(u('") < 0 && home.indexOf("'X-Touareg-Page'") >= 0, "home");
    }

    /** v25.4.4 审计修复全量回归：过去时问句零写入、高度词需悬架词+动词、装卸模式恢复标准、MODE_NOUNS 不误切驾驶模式、gearDirection/CLIMATE_WORDS/dropFeeling。 */
    private static void testV2544AuditRegressions() throws Exception {
        ClimateController ctrl = new ClimateController();
        check("v2544 fresh ClimateController bindForTest", ctrl.bindForTest(), "bind");
        VehicleExtController ext = ctrl.getExtController();
        MockDsiEnv.pushTouaregCn2ZoneViewOptions();
        MockDsiEnv.pushExtViewOptions(2, 2, 2, 2, 2, 2, 2, 2, 0x0F, 2);
        MockDsiEnv.pushInitialState(true, 120, 120, 3, 2, 2);

        java.io.File tmpDash = java.io.File.createTempFile("vwvc_v2544_dash_", ".state");
        String origDash = VehicleExtController.dashStatePath;
        VehicleExtController.dashStatePath = tmpDash.getAbsolutePath();
        try {
            writeTextFile(tmpDash, "n=1 spd=0.0 gm=1 gc=0 rpm=750\n");

            // 1a) 过去时/状态问句绝不写车（禁止剥离单字“你”和“吗”后误执行）
            String[] pastQueries = new String[] {
                "你关了空调吗", "你关了空调吗？", "你开了座椅加热吗", "你打开了空调吗",
                "你关闭了座椅加热吗", "你开着空调吗", "你关着空调吗", "你开空调吗",
                "你把空调打开了吗", "你关了空调？", "你能打开了空调吗", "可以切换到运动吗", "能不能切到越野"
            };
            for (int i = 0; i < pastQueries.length; i++) {
                MockDsiEnv.clearCalls();
                String r = VoiceParser.parseAndExecute(pastQueries[i], ctrl);
                check("1a 过去时问句零写入 [" + pastQueries[i] + "]",
                    MockDsiEnv.callCount() == 0 && r != null && r.length() > 0,
                    "reply=" + r + " calls=" + MockDsiEnv.calls);
            }
            // 礼貌请求照常工作
            assertReply("1a 你能帮我打开空调吗", ctrl, "你能帮我打开空调吗", "空调已打开", 1);
            assertReply("1a 你能帮我关空调吗", ctrl, "你能帮我关空调吗", "空调已关闭", 1);
            assertReply("1a 帮我关空调", ctrl, "帮我关空调", "空调已关闭", 1);
            assertReply("1a 你可以把座椅加热打开吗", ctrl, "你可以把座椅加热打开吗", "主驾座椅加热已调到3档", 1);
            assertReply("1a 你把空调打开好吗", ctrl, "你把空调打开好吗", "空调已打开", 1);
            assertReply("1a 麻烦你能帮我打开空调吗", ctrl, "麻烦你能帮我打开空调吗", "空调已打开", 1);

            // 1b) 裸词/非悬架高度绝不触发 setSuspensionLift
            String[] badHeights = new String[] {
                "标准高度", "正常高度", "降回标准高度", "恢复标准高度",
                "大灯高度降低", "头枕高度调高", "安全带高度升高", "座椅高度调高",
                "悬架标准高度", "底盘高度"
            };
            for (int i = 0; i < badHeights.length; i++) {
                MockDsiEnv.clearCalls();
                String r = VoiceParser.parseAndExecute(badHeights[i], ctrl);
                check("1b 裸词/非空悬高度零写入 [" + badHeights[i] + "]",
                    MockDsiEnv.callCount() == 0, "reply=" + r + " calls=" + MockDsiEnv.calls);
            }
            assertReply("1b 把悬架高度调高(P挡放行)", ctrl, "把悬架高度调高", "空气悬挂举升模式已打开", 1);
            check("1b 把悬架高度调高写 suspLift(true)", MockDsiEnv.calls.toString().indexOf("suspLift(true)") >= 0, MockDsiEnv.calls.toString());
            assertReply("1b 把底盘高度恢复正常", ctrl, "把底盘高度恢复正常", "空气悬挂已恢复标准高度", 1);
            check("1b 把底盘高度恢复正常写 suspLift(false)", MockDsiEnv.calls.toString().indexOf("suspLift(false)") >= 0, MockDsiEnv.calls.toString());

            // 1c) 处于装卸最低模式时恢复标准高度必须一并清除 loading 模式，且不破坏超速安全护栏
            assertReply("1c P挡打开装卸模式", ctrl, "打开装卸模式", "空气悬挂装卸降低模式已打开", 1);
            MockDsiEnv.clearCalls();
            String restoreFromLoad = VoiceParser.parseAndExecute("把悬架恢复标准高度", ctrl);
            String restoreCalls = MockDsiEnv.calls.toString();
            check("1c 装卸模式下把悬架恢复标准高度同时清除 loading 与 lift",
                restoreFromLoad.indexOf("空气悬挂已恢复标准高度") >= 0
                && restoreCalls.indexOf("suspLoading(false)") >= 0
                && restoreCalls.indexOf("suspLift(false)") >= 0
                && MockDsiEnv.callCount() == 2,
                "reply=" + restoreFromLoad + " calls=" + restoreCalls);
            String capsAfterRestore = ctrl.formatCapabilitiesJson("test");
            check("1c /caps suspensionLoadingOn & suspensionLiftOn 均归零",
                capsAfterRestore.indexOf("\"suspensionLoadingOn\":false") >= 0
                && capsAfterRestore.indexOf("\"suspensionLiftOn\":false") >= 0,
                capsAfterRestore);
            // 未处于装卸模式时仅发一次 suspLift(false)
            assertReply("1c 非装卸态把悬架恢复标准高度只发1次写入", ctrl, "把悬架恢复标准高度", "空气悬挂已恢复标准高度", 1);
            // 行驶 45km/h 下开启举升/装载仍被安全护栏拦截，退出装卸恢复标准随时放行
            assertReply("1c P挡重新开启装卸模式", ctrl, "打开装卸模式", "空气悬挂装卸降低模式已打开", 1);
            writeTextFile(tmpDash, "n=2 spd=45.0 gm=4 gc=4 rpm=1600\n");
            assertReply("1c 45km/h 把悬架高度调高仍拦截", ctrl, "把悬架高度调高", "安全拦截", 0);
            assertReply("1c 45km/h 打开空气悬挂最低仍拦截", ctrl, "打开空气悬挂最低", "安全拦截", 0);
            MockDsiEnv.clearCalls();
            String restoreMoving = VoiceParser.parseAndExecute("把悬架恢复标准高度", ctrl);
            check("1c 45km/h 下退出装卸恢复标准高度放行",
                restoreMoving.indexOf("空气悬挂已恢复标准高度") >= 0
                && MockDsiEnv.calls.toString().indexOf("suspLoading(false)") >= 0
                && MockDsiEnv.calls.toString().indexOf("suspLift(false)") >= 0,
                "reply=" + restoreMoving + " calls=" + MockDsiEnv.calls);
            writeTextFile(tmpDash, "n=3 spd=0.0 gm=1 gc=0 rpm=750\n");

            // 1d) MODE_NOUNS 不改写悬架语句（绝不误切驾驶模式）+ Siri 末尾标点与复合句支持
            MockDsiEnv.clearCalls();
            String suspStd = VoiceParser.parseAndExecute("把悬架切换到标准", ctrl);
            check("1d 把悬架切换到标准仅控悬架不碰驾驶模式",
                suspStd.indexOf("空气悬挂已恢复标准高度") >= 0
                && MockDsiEnv.calls.toString().indexOf("suspLift(false)") >= 0
                && MockDsiEnv.calls.toString().indexOf("driveMode(") < 0,
                "reply=" + suspStd + " calls=" + MockDsiEnv.calls);
            MockDsiEnv.clearCalls();
            String suspStdDot = VoiceParser.parseAndExecute("把悬架切换到标准。", ctrl);
            check("1d 把悬架切换到标准。不碰驾驶模式",
                suspStdDot.indexOf("空气悬挂已恢复标准高度") >= 0
                && MockDsiEnv.calls.toString().indexOf("driveMode(") < 0,
                "reply=" + suspStdDot + " calls=" + MockDsiEnv.calls);
            assertReply("1d 切换到运动。(Siri句号)", ctrl, "切换到运动。", "驾驶模式已切换为运动模式", 1);
            check("1d 切换到运动。写 driveMode(3)", MockDsiEnv.calls.toString().indexOf("driveMode(3)") >= 0, MockDsiEnv.calls.toString());
            assertReply("1d 切换到运动！(感叹号)", ctrl, "切换到运动！", "驾驶模式已切换为运动模式", 1);
            MockDsiEnv.clearCalls();
            String multiMode = VoiceParser.parseAndExecute("切换到运动，打开座椅加热", ctrl);
            check("1d 复合句 切换到运动，打开座椅加热",
                multiMode.indexOf("运动模式") >= 0 && multiMode.indexOf("主驾座椅加热已调到3档") >= 0
                && MockDsiEnv.calls.toString().indexOf("driveMode(3)") >= 0
                && MockDsiEnv.calls.toString().indexOf("seatHeat(1,1,6)") >= 0,
                "reply=" + multiMode + " calls=" + MockDsiEnv.calls);
            MockDsiEnv.clearCalls();
            String multiSuspAndMode = VoiceParser.parseAndExecute("把悬架切换到标准，切到舒适。", ctrl);
            check("1d 复合句 把悬架切换到标准，切到舒适。",
                multiSuspAndMode.indexOf("空气悬挂已恢复标准高度") >= 0
                && multiSuspAndMode.indexOf("舒适模式") >= 0
                && MockDsiEnv.calls.toString().indexOf("suspLift(false)") >= 0
                && MockDsiEnv.calls.toString().indexOf("driveMode(1)") >= 0,
                "reply=" + multiSuspAndMode + " calls=" + MockDsiEnv.calls);

            // 1e) 中等解析修复：gearDirection("因为") / CLIMATE_WORDS("和","至","驾驶员") / dropFeelingBeforeCommand("赶紧","快",逗号)
            MockDsiEnv.pushInitialState(true, 120, 120, 3, 2, 2);
            assertReply("1e 因为太热调低座椅加热(2->1档而非跳3档)", ctrl, "因为太热调低座椅加热", "主驾座椅加热已调到1档", 1);
            check("1e 因为太热调低座椅加热写 1档", MockDsiEnv.calls.toString().indexOf("seatHeat(1,1,2)") >= 0, MockDsiEnv.calls.toString());
            MockDsiEnv.pushInitialState(true, 120, 120, 3, 3, 2);
            assertReply("1e 为了省电调低座椅加热(3->2档)", ctrl, "为了省电调低座椅加热", "主驾座椅加热已调到2档", 1);
            assertReply("1e 显式降低为1档仍按绝对1档", ctrl, "因为太热把座椅加热降低为1档", "主驾座椅加热已调到1档", 1);

            assertReply("1e 主驾驶和副驾驶调到23度", ctrl, "主驾驶和副驾驶调到23度", "主驾温度已设为23度，副驾温度已设为23度", 2);
            assertReply("1e 把空调调至24度", ctrl, "把空调调至24度", "主驾温度已设为24度", 1);
            assertReply("1e 驾驶员调到24度", ctrl, "驾驶员调到24度", "主驾温度已设为24度", 1);
            assertReply("1e 驾驶员调至23.5度", ctrl, "驾驶员调至23.5度", "主驾温度已设为23.5度", 1);

            MockDsiEnv.pushInitialState(true, 120, 120, 3, 1, 1);
            assertReply("1e 天气太热了赶紧打开空调", ctrl, "天气太热了赶紧打开空调", "空调已打开", 1);
            assertReply("1e 天气太热了，赶紧打开空调", ctrl, "天气太热了，赶紧打开空调", "空调已打开", 1);
            assertReply("1e 太热了快开空调", ctrl, "太热了快开空调", "空调已打开", 1);
            MockDsiEnv.clearCalls();
            String commaFeel = VoiceParser.parseAndExecute("太冷了，把座椅加热打开", ctrl);
            check("1e 太冷了，把座椅加热打开 仅开座椅加热不顺手改温度",
                commaFeel.indexOf("主驾座椅加热已调到3档") >= 0
                && MockDsiEnv.callCount() == 1
                && MockDsiEnv.calls.toString().indexOf("seatHeat(1,1,6)") >= 0
                && MockDsiEnv.calls.toString().indexOf("temp(") < 0,
                "reply=" + commaFeel + " calls=" + MockDsiEnv.calls);
            MockDsiEnv.clearCalls();
            String commaUrgent = VoiceParser.parseAndExecute("太冷了，快把座椅加热打开", ctrl);
            check("1e 太冷了，快把座椅加热打开 仅开座椅加热",
                commaUrgent.indexOf("主驾座椅加热已调到3档") >= 0 && MockDsiEnv.callCount() == 1,
                "reply=" + commaUrgent + " calls=" + MockDsiEnv.calls);
        } finally {
            VehicleExtController.dashStatePath = origDash;
            tmpDash.delete();
            ext.cleanup();
        }
    }

    private static String rawHttp(int port, String method, String path, String headers, String body) throws Exception {
        Socket s = new Socket("127.0.0.1", port);
        try {
            s.setSoTimeout(5000);
            byte[] b = (body != null) ? body.getBytes("UTF-8") : new byte[0];
            OutputStream os = s.getOutputStream();
            os.write((method + " " + path + " HTTP/1.1\r\n" + headers + "Content-Length: " + b.length
                + "\r\nConnection: close\r\n\r\n").getBytes("ISO-8859-1"));
            os.write(b);
            os.flush();
            return readOneHttpResponse(s.getInputStream());
        } finally {
            s.close();
        }
    }

    private static void testKeepAliveReuse(int port) throws Exception {
        Socket s1 = new Socket("127.0.0.1", port);
        s1.setSoTimeout(3000);
        try {
            OutputStream os = s1.getOutputStream();
            InputStream is = s1.getInputStream();
            String[] queries = new String[] {
                "GET /ping HTTP/1.1",
                "GET /status HTTP/1.1",
                "GET /voice?q=" + URLEncoder.encode("调高一度", "UTF-8") + " HTTP/1.1",
                "GET /voice?q=" + URLEncoder.encode("调低一度", "UTF-8") + " HTTP/1.1",
                "POST /voice HTTP/1.1"
            };
            for (int round = 0; round < 3; round++) {
                for (int i = 0; i < queries.length; i++) {
                    String line = queries[i];
                    byte[] body = line.startsWith("POST") ? "{\"q\":\"打开座椅加热\"}".getBytes("UTF-8") : new byte[0];
                    StringBuffer req = new StringBuffer();
                    req.append(line).append("\r\nHost: 10.174.189.1:6001\r\nConnection: keep-alive\r\n");
                    if (body.length > 0) {
                        req.append("Content-Type: application/json\r\nContent-Length: ").append(body.length).append("\r\n");
                    }
                    req.append("\r\n");
                    os.write(req.toString().getBytes("ISO-8859-1"));
                    if (body.length > 0) os.write(body);
                    os.flush();

                    String resp = readOneHttpResponse(is);
                    boolean ok = resp.indexOf("200 OK") >= 0 && resp.toLowerCase().indexOf("connection: keep-alive") >= 0;
                    check("KeepAlive req #" + (round * 5 + i + 1), ok, resp);
                }
            }
            // 在 s1 仍保持空闲 Keep-Alive 时，并发打开第二条连接 s2 必须毫秒级响应（不阻塞）
            String ping2 = httpReq(port, "GET", "/ping", null, null);
            check("KeepAlive concurrent 2nd socket", ping2.indexOf("200 OK") >= 0 && ping2.endsWith("ok"), ping2);
        } finally {
            s1.close();
        }
    }

    private static String readOneHttpResponse(InputStream is) throws Exception {
        ByteArrayOutputStream hdr = new ByteArrayOutputStream(256);
        int b, matched = 0;
        int contentLen = 0;
        while ((b = is.read()) != -1) {
            hdr.write(b);
            if ((matched == 0 || matched == 2) && b == '\r') matched++;
            else if ((matched == 1 || matched == 3) && b == '\n') matched++;
            else matched = (b == '\r') ? 1 : 0;
            if (matched == 4) break;
        }
        String hStr = new String(hdr.toByteArray(), "ISO-8859-1");
        int clPos = hStr.toLowerCase().indexOf("content-length:");
        if (clPos >= 0) {
            int eol = hStr.indexOf('\r', clPos);
            String num = hStr.substring(clPos + 15, eol > clPos ? eol : hStr.length()).trim();
            contentLen = Integer.parseInt(num);
        }
        byte[] body = new byte[contentLen];
        int off = 0;
        while (off < contentLen) {
            int n = is.read(body, off, contentLen - off);
            if (n <= 0) break;
            off += n;
        }
        return hStr + new String(body, 0, off, "UTF-8");
    }

    private static String httpReq(int port, String method, String path, String contentType, String body) throws Exception {
        Socket s = new Socket("127.0.0.1", port);
        try {
            OutputStream os = s.getOutputStream();
            byte[] b = (body != null) ? body.getBytes("UTF-8") : new byte[0];
            StringBuffer req = new StringBuffer();
            req.append(method).append(' ').append(path).append(" HTTP/1.1\r\n");
            req.append("Host: touareg.local:6001\r\n");
            if (contentType != null) req.append("Content-Type: ").append(contentType).append("\r\n");
            if (b.length > 0) req.append("Content-Length: ").append(b.length).append("\r\n");
            req.append("Connection: close\r\n\r\n");
            os.write(req.toString().getBytes("ISO-8859-1"));
            if (b.length > 0) os.write(b);
            os.flush();

            InputStream is = s.getInputStream();
            ByteArrayOutputStream baos = new ByteArrayOutputStream();
            byte[] buf = new byte[1024];
            int n;
            while ((n = is.read(buf)) > 0) baos.write(buf, 0, n);
            return new String(baos.toByteArray(), "UTF-8");
        } finally {
            s.close();
        }
    }
}
