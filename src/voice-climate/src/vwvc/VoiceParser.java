// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
package vwvc;

import java.util.Vector;

/**
 * 纯 Java 1.4（J9 -jcl:foun11 兼容，零 java.util.regex 依赖）离线中文车控语义解析器。
 *
 * 特点：
 *   - 专注日常高频基础控车与相对调节（不强塞多余一键组合场景）；
 *   - 支持单句、多指令复合句、无标点连说、中文数字与半度、Siri 同音错字容错；
 *   - 依托 ClimateController 实时车况状态，支持「调高两度」「副驾低一度」「风大一点」「座椅加热低一档」等相对指令。
 */
final class VoiceParser {

    static String parseAndExecute(String rawInput, ClimateController ctrl) {
        if (ctrl == null || !ctrl.isReady()) {
            return "车机空调服务尚未就绪";
        }
        if (rawInput == null || rawInput.trim().length() == 0) {
            return "没有听到指令，请再说一次";
        }

        String norm = normalize(rawInput);
        // 先看完整口述。若在 dispatchClause 中才识别末尾的问号或否定词，前半句可能已经写车。
        String intent = replaceAll(replaceAll(replaceAll(norm, " ", ""), "　", ""), "\n", "");
        // “可以把座椅加热打开吗”“取消按摩” 是客气或换个说法的命令，先还原成直接命令再判断
        String direct = politeToCommand(intent);
        if (direct == null) direct = cancelToOff(intent);
        if (direct != null) {
            norm = direct;
            intent = direct;
        }
        // Retain the existing explicitly appended tire report in a compound command.
        // Any question, negation or new read-only health topic still guards the whole utterance.
        boolean tireQuery = intent.indexOf("胎压") >= 0
            && !containsAny(intent, new String[] { "顺便报", "顺带报", "同时播报" });
        if (isQueryIntent(intent) || containsAny(intent, HEALTH_MARKERS) || tireQuery
            || (containsAny(intent, OPENING_NOUNS) && containsAny(intent, new String[] { "不", "未", "没" }))) {
            return answerReadOnly(intent, ctrl);
        }
        if (isNegationIntent(intent)) return NO_ACTION;
        Vector clauses = splitClauses(norm);
        Vector replies = new Vector();

        // 若同一句话里同时出现“我有点冷”与后续明确调温指令（如“主驾调高两度”），跳过情绪前缀防重复调温
        boolean hasExplicitTempClause = false;
        for (int i = 0; i < clauses.size(); i++) {
            String ci = ((String) clauses.elementAt(i)).trim();
            if (!isPureFeelingClause(ci) && (ci.indexOf("度") >= 0
                || containsAny(ci, new String[] { "调高", "调低", "升高", "降低", "温度" }))) {
                hasExplicitTempClause = true;
                break;
            }
        }

        String missed = null;
        for (int i = 0; i < clauses.size(); i++) {
            String c = ((String) clauses.elementAt(i)).trim();
            if (c.length() == 0) continue;
            if (isPureFeelingClause(c)) {
                if (hasExplicitTempClause && c.indexOf("座") < 0) continue;
                String fr = handleFeelingClause(c, ctrl);
                if (fr != null && fr.length() > 0) replies.addElement(fr);
                continue;
            }
            String reply = dispatchClause(c, ctrl);
            if (reply == null && clauses.size() > 1 && !fullyExplained(c)) missed = c;
            if (reply != null && reply.length() > 0 && !replies.contains(reply)) {
                replies.addElement(reply);
            }
        }

        if (replies.size() == 0) {
            return "没听懂刚才的指令，你可以说主驾调高两度、打开座椅按摩、把氛围灯换成暖橙色、切换运动模式、关闭自动启停或报一下胎压";
        }

        StringBuffer out = new StringBuffer();
        for (int i = 0; i < replies.size(); i++) {
            if (i > 0) out.append("，");
            out.append((String) replies.elementAt(i));
        }
        if (missed != null) out.append("，没听懂“").append(missed).append("”，这部分没执行");
        return out.toString();
    }

    private static final String[] MODE_NOUNS = { "运动", "舒适", "经济", "标准", "越野", "雪地", "个性化" };
    private static final String[] NON_DRIVE_MODE_TOPICS = {
        "悬架", "底盘", "空悬", "车身", "空调", "吹风", "风向", "风速", "风量", "风力",
        "hud", "抬头显示", "丹拿", "音响", "音效", "声场", "氛围灯", "座椅", "按摩", "方向盘"
    };
    private static final String[] MODE_SWITCH_VERBS = {
        "切换到", "切换成", "切换为", "切换", "切到", "切成", "切回", "切为", "换到", "换成", "换回", "换为", "切"
    };
    private static final String[] CANCELLABLE = {
        "按摩", "座椅加热", "座椅通风", "方向盘加热", "除雾", "氛围灯", "空气净化", "内循环", "同步", "最大制冷"
    };

    /** 将单句内的简写驾驶模式切换（如“切换到运动”“切到舒适”）补全为“...模式”，绝不误改悬架/空调等其他主题。 */
    private static String expandDriveModeShort(String c) {
        if (c == null || c.length() == 0 || containsAny(c, NON_DRIVE_MODE_TOPICS)) return c;
        for (int i = 0; i < MODE_NOUNS.length; i++) {
            for (int k = 0; k < MODE_SWITCH_VERBS.length; k++) {
                if (c.endsWith(MODE_SWITCH_VERBS[k] + MODE_NOUNS[i])) {
                    return c + "模式";
                }
            }
        }
        String[] extraNouns = { "动态", "eco", "节能", "个性" };
        for (int i = 0; i < extraNouns.length; i++) {
            for (int k = 0; k < MODE_SWITCH_VERBS.length; k++) {
                if (c.endsWith(MODE_SWITCH_VERBS[k] + extraNouns[i])) {
                    if ("个性".equals(extraNouns[i])) {
                        return c.substring(0, c.length() - 2) + "个性化模式";
                    }
                    return c + "模式";
                }
            }
        }
        return c;
    }

    /**
     * “能不能 / 可以 / 帮我 … 吗” 且说清了动作时按命令处理，返回去掉客气话的句子；其余返回 null，仍按询问处理。
     * 悬架、驾驶模式、启停影响行车，不从问句里推断；“关了吗 / 开了吗 / 你关了空调吗 / 你开了座椅加热吗” 是询问。
     */
    private static String politeToCommand(String s) {
        if (containsAny(s, new String[] { "悬架", "底盘", "高度", "启停", "模式", "车身", "装载", "装卸" })) return null;
        if (s.endsWith("了吗") || s.endsWith("了吗？") || s.endsWith("了吗?")) return null;
        String t = s;
        boolean polite = false;
        while (t.endsWith("?") || t.endsWith("？") || t.endsWith("。") || t.endsWith("！") || t.endsWith("!")) {
            t = t.substring(0, t.length() - 1);
        }
        boolean bareMa = t.endsWith("吗") && !t.endsWith("可以吗") && !t.endsWith("好吗") && !t.endsWith("行吗");
        String[] tails = { "可以吗", "好不好", "行不行", "好吗", "行吗", "好么", "行么", "吗" };
        // 单字“你”不构成礼貌请求头（防止“你关了空调吗”“你开了座椅加热吗”被剥离成命令写车）；
        // 仅认带情态/礼貌词的前缀（含“你能 / 你可以 / 你能不能 / 麻烦你 / 请你”）。
        String[] heads = {
            "麻烦你", "麻烦", "请你", "请",
            "你能不能", "能不能", "你可不可以", "可不可以",
            "你能否", "能否", "你可否", "可否",
            "你可以", "可以", "你能", "能"
        };
        boolean headAsk = false;
        for (int i = 0; i < heads.length; i++) {
            if (t.startsWith(heads[i])) {
                t = t.substring(heads[i].length());
                headAsk = true;
            }
        }
        for (int i = 0; i < tails.length; i++) {
            if (t.endsWith(tails[i])) {
                // 单独一个“吗”必须配合“可以 / 能 / 请 / 麻烦”等礼貌请求头，才是请求
                if ("吗".equals(tails[i]) && !headAsk) return null;
                t = t.substring(0, t.length() - tails[i].length());
                polite = true;
                break;
            }
        }
        if (polite && t.startsWith("你")) t = t.substring(1);
        if (!(polite || headAsk) || t.length() == 0) return null;
        // 过去时完成态或状态询问（如“开了 / 关了 / 打开了 / 开着 / 关着 … 吗”）一律视为查询，绝不写车
        if (bareMa && containsAny(t, new String[] { "开了", "关了", "打开了", "关闭了", "开启了", "关掉了", "调了", "设了" })) {
            return null;
        }
        if (containsAny(t, new String[] { "开着", "关着" })) return null;
        if (!expandDriveModeShort(t).equals(t)) return null;
        if (containsAny(t, QUERY_MARKERS) || isNegationIntent(t)) return null;
        boolean verb = containsAny(t, ACTION_VERBS) || t.startsWith("开") || t.startsWith("关")
            || t.startsWith("帮我开") || t.startsWith("帮我关") || t.indexOf("调") >= 0;
        return verb ? t : null;
    }

    /** “取消按摩” -> “关闭按摩”；只认能直接关闭的功能，其余否定句仍不执行。 */
    private static String cancelToOff(String s) {
        if (!s.startsWith("取消")) return null;
        String rest = s.substring(2);
        String[] zones = { "", "主驾", "副驾", "前排", "前挡", "后挡", "前后", "主驾座椅", "副驾座椅", "前排座椅", "座椅", "空调" };
        for (int i = 0; i < CANCELLABLE.length; i++) {
            for (int z = 0; z < zones.length; z++) {
                if (rest.equals(zones[z] + CANCELLABLE[i])) return "关闭" + rest;
            }
        }
        return null;
    }

    private static final String REAR_SEAT_UNSUPPORTED = "后排座椅暂不支持语音控制，未执行操作";
    private static final String NO_ACTION = "未执行操作，请明确说出要打开、关闭或切换的功能";
    private static final String[] HEALTH_MARKERS = {
        "保养", "换油", "更换机油", "换机油", "机油", "整车检查", "车辆检查", "车况", "查车", "车辆健康"
    };
    private static final String[] NEGATION_MARKERS = {
        "不要", "不用", "不必", "不需", "不准", "不许", "不可", "不能", "不让", "不给",
        "不想", "不愿", "不打算", "不准备", "不行", "不该",
        "不开", "不关", "不调", "不切", "不换", "不设", "不动", "不升", "不降", "不启", "不操作", "不执行",
        "不打开", "不关闭", "不开启", "不切换", "不调整", "不设置",
        "勿", "禁止", "无需", "免得", "取消", "算了", "停止操作",
        "没让", "没叫", "没说", "没要", "没打算", "没准备", "没必要", "没事"
    };
    private static final String[] QUERY_MARKERS = {
        "?", "？", "吗", "嘛", "呢", "什么", "怎么", "咋", "开么", "关么", "了么", "好么", "行么",
        "是否", "是不是", "有没有", "能否", "可否", "如何", "为何",
        "哪个", "哪里", "哪儿", "哪边", "哪种", "哪一",
        "几度", "几档", "几挡", "几级", "几种", "几速", "多少", "何时",
        "查", "状态", "确认", "告诉我", "看看", "看下", "看一下", "帮我看", "问", "想知道",
        "开没", "关没", "了没", "在没", "有没", "开着没", "关着没", "忘关",
        "能不能", "可不可以", "会不会", "行不行", "好不好"
    };
    private static final String[] CONTEXT_QUERY_MARKERS = {
        "当前", "现在是", "开着", "关着", "没关", "未关", "没开", "未开"
    };
    private static final String[] ACTION_VERBS = {
        "打开", "开启", "启用", "关闭", "关掉", "关了", "停掉", "停止", "退出",
        "调高", "调低", "调大", "调小", "调亮", "调暗", "调到", "调为", "调至", "调成", "调整", "调节",
        "升高", "降低", "升起", "降下", "举升", "抬高", "设为", "设到", "设成", "设置",
        "切换", "切到", "切回", "切为", "换成", "换回", "换为", "换个", "进入", "恢复", "开到", "放到",
        "加一", "加1", "加2", "加3", "减一", "减1", "减2", "减3",
        "高一点", "低一点", "大一点", "小一点", "亮一点", "暗一点", "吹脸", "吹脚", "吹玻璃"
    };

    private static boolean isQueryIntent(String intent) {
        if (containsAny(intent, QUERY_MARKERS)) return true;
        // "当前/现在是/开着/关着/没关/未关" 仅在不包含控车动作词时视为查询，放行如「把当前温度调高两度」等自然指令
        if (containsAny(intent, CONTEXT_QUERY_MARKERS) && !containsAny(intent, ACTION_VERBS)) {
            return true;
        }
        return false;
    }

    private static boolean isNegationIntent(String intent) {
        if (containsAny(intent, NEGATION_MARKERS)) return true;
        // 拦截真实禁止口令（如「别开」「别关」「先别」「别把空调打开」），放行「特别冷/分别/区别/识别」等非否定词
        int idx = 0;
        while ((idx = intent.indexOf('别', idx)) >= 0) {
            char prev = (idx > 0) ? intent.charAt(idx - 1) : 0;
            if (prev != '特' && prev != '分' && prev != '区' && prev != '识' && prev != '告' && prev != '个') {
                return true;
            }
            idx++;
        }
        return false;
    }

    // 只调用读取与格式化方法。未知问题也不能落回命令分发器。混合问句整句不执行写入。
    private static String answerReadOnly(String c, ClimateController ctrl) {
        VehicleExtController ext = ctrl.getExtController();
        if (ext != null && containsAny(c, OPENING_NOUNS)
            && !containsAny(c, new String[] { "除雾", "加热", "吹" })) return ext.formatOpeningsReport(ctrl, c);
        String report = telemetryReport(c, ctrl, ext);
        if (report != null) return report;
        if (containsAny(c, new String[] { "空调", "温度", "风量", "风速", "座椅加热", "座椅通风", "除雾", "几度", "多少度" })) {
            return ctrl.formatStatusSummary();
        }
        return "没听懂这个查询，未执行操作";
    }

    private static String telemetryReport(String c, ClimateController ctrl, VehicleExtController ext) {
        if (ext == null) return null;
        if (containsAny(c, HEALTH_MARKERS) || c.indexOf("胎压") >= 0) {
            boolean all = containsAny(c, new String[] { "车况", "车辆健康" })
                || (c.indexOf("查车") >= 0 && !containsAny(c, new String[] { "胎压", "保养", "机油", "整车检查", "车辆检查" }));
            boolean change = containsAny(c, new String[] { "机油保养", "换油", "换机油", "更换机油" })
                || (c.indexOf("机油") >= 0 && containsAny(c, new String[] { "要换", "该换", "多久换", "时候换", "何时换", "换一次", "到期" }));
            boolean inspection = containsAny(c, new String[] { "整车检查", "车辆检查" });
            boolean service = c.indexOf("保养") >= 0 && !change;
            boolean thermal = c.indexOf("机油温") >= 0;
            StringBuffer answer = new StringBuffer(256);
            if (all || c.indexOf("胎压") >= 0) answer.append(ext.formatTireReport());
            if (all || service || change || inspection) {
                if (answer.length() > 0) answer.append("。");
                answer.append(ext.formatService(all || change || service, all || inspection || service));
            }
            if (all || (c.indexOf("机油") >= 0 && !change && !thermal)
                || containsAny(c, new String[] { "机油量", "机油液位", "机油油位", "机油状态", "机油尺" })) {
                if (answer.length() > 0) answer.append("。");
                answer.append(ext.formatOilLevel());
                if (containsAny(c, new String[] { "升", "补加", "加多少" })) answer.append("，具体油量未知");
            }
            if (all) {
                if (answer.length() > 0) answer.append("。");
                answer.append(ext.formatOpeningsReport(ctrl));
            }
            if (thermal) {
                if (answer.length() > 0) answer.append("。");
                answer.append(ext.formatThermalReport());
            }
            if (answer.length() > 0) return answer.toString();
        }
        if (containsAny(c, new String[] { "油量", "剩多少油", "还有多少油", "续航" })) return ext.formatFuelReport();
        if (containsAny(c, new String[] { "机油温", "冷却液", "水温", "波箱温", "变速箱温", "三温" })) return ext.formatThermalReport();
        return null;
    }

    /* ======================== 1. 清洗、错字修正与中文数字规整 ======================== */

    static String normalize(String s) {
        String t = dropFeelingBeforeCommand(normalizePercent(s.trim().toLowerCase()));
        t = replaceAll(t, "\r", " ");
        t = replaceAll(t, "\t", " ");
        while (t.indexOf("  ") >= 0) t = replaceAll(t, "  ", " ");

        // Siri 中文常见同音识别纠错
        String[][] typos = new String[][] {
            { "储物", "除雾" }, { "除物", "除雾" }, { "除屋", "除雾" }, { "除污", "除雾" },
            { "出雾", "除雾" }, { "除务", "除雾" }, { "楚雾", "除雾" }, { "处雾", "除雾" },
            { "福家", "副驾" }, { "富家", "副驾" }, { "付家", "副驾" }, { "复加", "副驾" },
            { "副加", "副驾" }, { "副甲", "副驾" }, { "付驾", "副驾" },
            { "煮家", "主驾" }, { "主家", "主驾" }, { "主甲", "主驾" },
            { "坐椅", "座椅" }, { "座驾加热", "座椅加热" }, { "坐垫加热", "座椅加热" },
            { "加热座椅", "座椅加热" }, { "热座椅", "座椅加热" }, { "暖座椅", "座椅加热" },
            { "座加热", "座椅加热" }, { "屁股加热", "座椅加热" },
            { "坐垫通风", "座椅通风" }, { "冷风座椅", "座椅通风" }, { "座椅吹风", "座椅通风" },
            { "座椅制冷", "座椅通风" }, { "通风座椅", "座椅通风" }, { "座通风", "座椅通风" },
            { "吹屁股", "座椅通风" },
            { "后窗加热", "后挡除雾" }, { "后挡风玻璃加热", "后挡除雾" }, { "后玻璃加热", "后挡除雾" },
            { "后玻璃除雾", "后挡除雾" }, { "后窗除雾", "后挡除雾" }, { "后挡风除雾", "后挡除雾" },
            { "后挡加热", "后挡除雾" }, { "后排玻璃除雾", "后挡除雾" },
            { "前窗除雾", "前挡除雾" }, { "前挡风玻璃除雾", "前挡除雾" }, { "前玻璃除雾", "前挡除雾" },
            { "前风挡除雾", "前挡除雾" }, { "前挡风除雾", "前挡除雾" },
            { "空气内循环", "内循环" }, { "空气外循环", "外循环" },
            { "air care", "空气净化" }, { "aircare", "空气净化" }, { "空气净化器", "空气净化" },
            { "eco空调", "节能空调" }, { "eco 空调", "节能空调" }, { "空调eco", "节能空调" }, { "空调 eco", "节能空调" },
            { "eco 模式", "eco模式" },
            { "a/c", "压缩机制冷" }, { "压缩机", "压缩机制冷" },
            { "吹挡风玻璃", "吹玻璃" }, { "吹前挡", "吹玻璃" }, { "吹窗", "吹玻璃" },
            { "吹身体", "吹脸" }, { "吹面", "吹脸" }, { "吹腿", "吹脚" }, { "吹脚部", "吹脚" },
            { "气氛灯", "氛围灯" }, { "分围灯", "氛围灯" }, { "氛围燈", "氛围灯" }, { "环境灯", "氛围灯" },
            { "按摸", "按摩" }, { "安摩", "按摩" }, { "暗摩", "按摩" },
            { "太压", "胎压" }, { "轮胎气压", "胎压" }, { "轮胎压力", "胎压" },
            { "台头显示", "抬头显示" }, { "抬头显", "抬头显示" }, { "w-hud", "hud" },
            { "自动气停", "自动启停" }, { "发动机启停", "自动启停" }, { "起停", "启停" },
            { "后备厢", "后备箱" }, { "后尾门", "后备箱" }, { "电动尾门", "后备箱" }, { "尾门", "后备箱" },
            { "空气悬挂", "空气悬架" }, { "悬挂", "悬架" },
            { "底盘升高", "悬架举升" }, { "升高底盘", "悬架举升" }, { "空悬升高", "悬架举升" },
            { "空气悬架升高", "悬架举升" }, { "底盘举升", "悬架举升" }, { "空悬举升", "悬架举升" },
            { "升底盘", "悬架举升" }, { "抬高底盘", "悬架举升" },
            { "底盘降低", "降低悬架" }, { "降低底盘", "降低悬架" }, { "空悬降低", "降低悬架" },
            { "空气悬架降低", "降低悬架" }, { "降底盘", "降低悬架" },
            { "丹那", "丹拿" }, { "单拿", "丹拿" }
        };
        for (int i = 0; i < typos.length; i++) {
            t = replaceAll(t, typos[i][0], typos[i][1]);
        }
        // 处理简称“内循/外循”（避免重复替换已完整的“内循环/外循环”）
        t = replacePrefixNotFollowedBy(t, "内循", '环', "内循环");
        t = replacePrefixNotFollowedBy(t, "外循", '环', "外循环");
        // 兼容无斜杠独立词 "a c" / "ac"（如“关闭空调ac”“把ac关掉”“把a c打开”），严格检查 ASCII 字母词边界防误伤英文短语（如 play a car song / extra cold）
        t = replaceStandaloneAsciiToken(t, "a c", "压缩机制冷");
        t = replaceStandaloneAsciiToken(t, "ac", "压缩机制冷");

        // “家庭”里叫“运动驾驶”，程序里叫“运动模式”，两种叫法等同；简写“切换到运动”按分句在 dispatchClause 中补全，不误伤悬架等指令
        t = replaceAll(t, "个性化驾驶", "个性化模式");
        t = replaceAll(t, "个性驾驶", "个性化模式");
        t = replaceAll(t, "个性模式", "个性化模式");
        t = replaceAll(t, "节能驾驶", "节能模式");
        for (int i = 0; i < MODE_NOUNS.length; i++) {
            t = replaceAll(t, MODE_NOUNS[i] + "驾驶", MODE_NOUNS[i] + "模式");
        }

        // Siri 常把“二档”写成“二挡”；只改数字后面的，不碰“前挡 / 后挡 / 风挡”
        String gearDigits = "0123456789零一二两三四五六七八九十";
        for (int i = 1; i < t.length(); i++) {
            if (t.charAt(i) == '挡' && gearDigits.indexOf(t.charAt(i - 1)) >= 0) {
                t = t.substring(0, i) + "档" + t.substring(i + 1);
            }
        }

        // 合并“前挡除雾和后挡除雾”
        t = replaceAll(t, "前挡除雾和后挡除雾", "前后除雾");
        t = replaceAll(t, "前挡除雾跟后挡除雾", "前后除雾");
        t = replaceAll(t, "前挡除雾与后挡除雾", "前后除雾");
        t = replaceAll(t, "后挡除雾和前挡除雾", "前后除雾");

        // 中文数字 -> 阿拉伯数字（从长到短，覆盖温度 15..30 及 HUD/亮度常用 35..100）
        String[][] bigNums = new String[][] {
            { "一百", "100" },
            { "九十五", "95" }, { "九十", "90" }, { "八十五", "85" }, { "八十", "80" },
            { "七十五", "75" }, { "七十", "70" }, { "六十五", "65" }, { "六十", "60" },
            { "五十五", "55" }, { "五十", "50" }, { "四十五", "45" }, { "四十", "40" },
            { "三十五", "35" }, { "三十", "30" },
            { "二十九", "29" }, { "二十八", "28" }, { "二十七", "27" },
            { "二十六", "26" }, { "二十五", "25" }, { "二十四", "24" }, { "二十三", "23" },
            { "二十二", "22" }, { "二十一", "21" }, { "二十", "20" },
            { "十九", "19" }, { "十八", "18" }, { "十七", "17" }, { "十六", "16" }, { "十五", "15" }
        };
        for (int i = 0; i < bigNums.length; i++) {
            t = replaceAll(t, bigNums[i][0], bigNums[i][1]);
        }

        // 小数字与半度/档位
        String[][] unitNums = new String[][] {
            { "半度", "0.5度" },
            { "八度", "8度" }, { "七度", "7度" }, { "六度", "6度" }, { "五度", "5度" },
            { "四度", "4度" }, { "三度", "3度" }, { "两度", "2度" }, { "二度", "2度" }, { "一度", "1度" },
            { "十档", "10档" }, { "九档", "9档" }, { "八档", "8档" }, { "七档", "7档" }, { "六档", "6档" }, { "五档", "5档" },
            { "四档", "4档" }, { "三档", "3档" }, { "两档", "2档" }, { "二档", "2档" }, { "一档", "1档" }, { "零档", "0档" },
            { "七级", "7级" }, { "六级", "6级" }, { "五级", "5级" },
            { "四级", "4级" }, { "三级", "3级" }, { "两级", "2级" }, { "二级", "2级" }, { "一级", "1级" },
            { "度半", ".5度" }, { "度五", ".5度" }, { "度5", ".5度" },
            { "点五", ".5" }, { "点5", ".5" }, { "点零", "" }, { "点0", "" }
        };
        for (int i = 0; i < unitNums.length; i++) {
            t = replaceAll(t, unitNums[i][0], unitNums[i][1]);
        }

        // “调到三 / 开到二 / 高两 / 低一”等动词后单字数字
        String[] verbs = new String[] { "调到", "调至", "开到", "设为", "设到", "调为", "放到", "加到", "减到", "到", "至" };
        String[][] smallDigits = new String[][] {
            { "七", "7" }, { "六", "6" }, { "五", "5" },
            { "四", "4" }, { "三", "3" }, { "两", "2" }, { "二", "2" }, { "一", "1" }, { "零", "0" }
        };
        for (int v = 0; v < verbs.length; v++) {
            for (int d = 0; d < smallDigits.length; d++) {
                t = replaceAll(t, verbs[v] + smallDigits[d][0], verbs[v] + smallDigits[d][1]);
            }
        }

        // 去掉数字与单位之间的空格（如 "24 度" -> "24度"）
        t = stripSpacesBeforeUnits(t);

        // 规整 iOS Siri 中英混排空格（如 "切回 CarPlay 地图" / "切回 Car Play 地图" -> "切回carplay地图"）
        while (t.indexOf("car play") >= 0) t = replaceAll(t, "car play", "carplay");
        while (t.indexOf(" carplay") >= 0) t = replaceAll(t, " carplay", "carplay");
        while (t.indexOf("carplay ") >= 0) t = replaceAll(t, "carplay ", "carplay");

        // 合并“打开XX空调并调节到24度”、“打开座椅加热并调到2档”防误拆
        t = replaceAll(t, "空调并调节", "空调调");
        t = replaceAll(t, "空调并调整", "空调调");
        t = replaceAll(t, "空调并调", "空调调");
        t = replaceAll(t, "空调并设", "空调设");
        t = replaceAll(t, "加热并调节", "加热调");
        t = replaceAll(t, "加热并调", "加热调");
        t = replaceAll(t, "通风并调节", "通风调");
        t = replaceAll(t, "通风并调", "通风调");

        return t;
    }

    /** “百分之三十五 / 百分之八 / 百分之35” -> “35% / 8% / 35%”；认不出数字时原样保留。 */
    private static String normalizePercent(String s) {
        final String key = "百分之";
        final String digits = "零一二三四五六七八九";
        StringBuffer sb = new StringBuffer(s.length());
        int start = 0;
        int pos;
        while ((pos = s.indexOf(key, start)) >= 0) {
            sb.append(s.substring(start, pos));
            int i = pos + key.length();
            int val = -1;
            if (i < s.length() && s.charAt(i) == '百') {
                val = 100;
                i++;
            } else if (s.startsWith("一百", i)) {
                val = 100;
                i += 2;
            } else {
                int j = i;
                while (j < s.length() && j - i < 3 && s.charAt(j) >= '0' && s.charAt(j) <= '9') j++;
                if (j > i) {
                    val = parseIntDigits(s.substring(i, j));
                    i = j;
                } else {
                    int tens = 0;
                    int d = (i < s.length()) ? digits.indexOf(s.charAt(i) == '两' ? '二' : s.charAt(i)) : -1;
                    if (d >= 0) i++;
                    if (i < s.length() && s.charAt(i) == '十') {
                        tens = (d > 0) ? d : 1;
                        i++;
                        d = (i < s.length()) ? digits.indexOf(s.charAt(i)) : -1;
                        if (d >= 0) i++;
                        val = tens * 10 + (d > 0 ? d : 0);
                    } else if (d >= 0) {
                        val = d;
                    }
                }
            }
            if (val >= 0 && val <= 100) {
                sb.append(val).append('%');
                if (i < s.length() && s.charAt(i) == '%') i++;
            } else {
                sb.append(s.substring(pos, i));
            }
            start = i;
        }
        sb.append(s.substring(start));
        return sb.toString();
    }

    /* ======================== 2. 多指令分句 ======================== */

    private static final String[] NEXT_TARGET_TOKENS = new String[] {
        "副驾驶", "副驾", "主驾驶", "主驾", "后排", "右边", "右侧", "左边", "左侧",
        "座椅", "方向盘", "前挡", "后挡", "前后除雾", "除雾", "风速", "风量", "风力", "风大", "风小", "风调", "风开", "风关",
        "内循环", "外循环", "自动空调", "同步", "空气净化", "节能空调", "最大制冷", "压缩机制冷", "制冷",
        "吹脸", "吹脚", "吹玻璃", "自动风向", "空调",
        "氛围灯", "按摩", "驾驶模式", "运动模式", "舒适模式", "经济模式", "eco模式", "节能模式", "标准模式",
        "越野模式", "雪地模式", "个性化模式", "悬架", "底盘", "自动启停", "启停",
        "抬头显示", "hud", "丹拿", "音响", "声场", "后备箱", "车窗", "天窗", "车门", "胎压", "油量", "续航",
        "三温", "机油", "水温", "报一下", "查一下",
        "打开", "关闭", "关掉", "把", "切换", "切回", "换成", "换回"
    };

    private static final String[] OPENING_NOUNS = new String[] { "车窗", "天窗", "车门", "后备箱" };

    private static String joinAdjacentOpeningNouns(String s) {
        String r = s;
        for (int i = 0; i < OPENING_NOUNS.length; i++) {
            for (int j = 0; j < OPENING_NOUNS.length; j++) {
                r = replaceAll(r, OPENING_NOUNS[i] + "、" + OPENING_NOUNS[j], OPENING_NOUNS[i] + "和" + OPENING_NOUNS[j]);
            }
        }
        return r;
    }

    private static final String[] FEELINGS = new String[] { "有点冷", "太冷", "好冷", "真冷", "有点热", "太热", "好热", "真热" };

    private static final String[] WEATHER_PREFIX = { "今天", "天气", "外面", "外边", "今天天气", "今天外面", "外面天气" };

    /**
     * “太冷了把座椅加热打开” 连说时，冷热只是理由，后面才是命令：去掉理由，只做明说的事。
     * 前缀保留，因此 “副驾有点冷把座椅加热打开” 仍指副驾。必须先于同音纠错和无标点切分，
     * 否则 “太热座椅通风” 会被认成 “热座椅”，“打开” 也会被单独切走。
     */
    private static String dropFeelingBeforeCommand(String s) {
        final String[] starts = new String[] { "把", "请", "帮", "给我", "打开", "开", "关", "调", "座", "坐", "主驾", "副驾", "后排", "方向盘" };
        for (int i = 0; i < FEELINGS.length; i++) {
            int from = 0;
            int pos;
            while ((pos = s.indexOf(FEELINGS[i], from)) >= 0) {
                int end = pos + FEELINGS[i].length();
                while (end < s.length() && "了啊呀啦哦呢 ，,".indexOf(s.charAt(end)) >= 0) end++;
                int cmdPos = end;
                if (s.startsWith("赶紧", cmdPos) || s.startsWith("赶快", cmdPos) || s.startsWith("快点", cmdPos)) cmdPos += 2;
                else if (cmdPos < s.length() && s.charAt(cmdPos) == '快') cmdPos += 1;
                boolean command = false;
                for (int k = 0; k < starts.length && !command; k++) command = s.startsWith(starts[k], cmdPos);
                if (pos > 0 && s.charAt(pos - 1) == '不') command = false; // “不太冷” 不是感受理由
                String before = s.substring(0, pos).trim();
                if (before.indexOf('座') >= 0) command = false; // “座椅太热了，把温度调到24度” 中“座椅太热”是独立调座椅指令
                if (command) {
                    for (int k = 0; k < WEATHER_PREFIX.length; k++) {
                        if (before.equals(WEATHER_PREFIX[k])) { pos = 0; break; } // “天气太热了赶紧打开空调”
                    }
                    s = s.substring(0, pos) + s.substring(end);
                }
                from = command ? pos : end;
            }
        }
        return s;
    }

    static Vector splitClauses(String norm) {
        String s = joinAdjacentOpeningNouns(norm);
        String[] seps = new String[] {
            "，", ",", "。", "！", "!", "；", ";", "、",
            "并且", "而且", "然后", "顺便", "同时", "还有", "以及",
            "再把", "并把", "另外"
        };
        for (int i = 0; i < seps.length; i++) {
            s = replaceAll(s, seps[i], "\n");
        }
        // “再/并 + 动词”断句时保留后续动词（防“再切换驾驶模式/并切换运动模式/再切仪表地图/再关闭…”吃掉动词）
        String[][] keepVerbSeps = new String[][] {
            { "再打开", "\n打开" }, { "再关闭", "\n关闭" }, { "并打开", "\n打开" }, { "并关闭", "\n关闭" },
            { "再开", "\n开" }, { "再关", "\n关" }, { "再调", "\n调" }, { "再换", "\n换" },
            { "再切", "\n切" }, { "并切", "\n切" }, { "并换", "\n换" },
            { "再设", "\n设" }, { "再报", "\n报" }, { "再查", "\n查" }
        };
        for (int i = 0; i < keepVerbSeps.length; i++) {
            s = replaceAll(s, keepVerbSeps[i][0], keepVerbSeps[i][1]);
        }

        // 无标点连说切分：在 “度” 或带功能词的 “档/级” 或完整功能词后紧跟新目标词时断行
        s = splitAdjacentTargets(s);

        // 按行拆开，再处理同句内带“和/跟/与”的并列独立功能
        Vector rawLines = splitByNewline(s);
        Vector out = new Vector();
        for (int i = 0; i < rawLines.size(); i++) {
            String line = ((String) rawLines.elementAt(i)).trim();
            if (line.length() == 0) continue;
            splitConjunctionLine(line, out);
        }
        return out;
    }

    private static String splitAdjacentTargets(String s) {
        StringBuffer sb = new StringBuffer(s.length() + 16);
        int n = s.length();
        for (int i = 0; i < n; i++) {
            char c = s.charAt(i);
            sb.append(c);
            if (c == '\n') continue;
            int nextPos = i + 1;
            if (nextPos >= n) continue;

            boolean canBreakAfter = false;
            if (c == '度') {
                canBreakAfter = true;
            } else if (c == '档' || c == '级') {
                // 仅当当前行在“档/级”前面已经出现功能名时才切，避免切开“开2档座椅加热”
                String curLine = currentLineTail(sb);
                if (containsAny(curLine, new String[] { "座椅加热", "座椅通风", "风速", "风量", "风力", "方向盘加热" })) {
                    canBreakAfter = true;
                }
            } else {
                String curLine = currentLineTail(sb);
                if (endsWithAny(curLine, new String[] { "座椅加热", "座椅通风", "前挡除雾", "后挡除雾", "前后除雾", "内循环", "外循环", "自动空调", "空气净化" })) {
                    // 后面不能紧跟“开关/调/到/1/2/3/打开/关闭”等修饰本功能的词
                    char nc = s.charAt(nextPos);
                    if (nc != '开' && nc != '关' && nc != '调' && nc != '到' && nc != '设' && (nc < '0' || nc > '9')) {
                        canBreakAfter = true;
                    }
                }
            }

            // “把座椅加热打开” 的“打开”属于前面的座椅加热；后面还有新目标（“打开空调”）才断开
            if (canBreakAfter && s.startsWith("打开", nextPos)
                && !startsWithAnyAt(s, nextPos + 2, NEXT_TARGET_TOKENS)) {
                canBreakAfter = false;
            }
            if (canBreakAfter && startsWithAnyAt(s, nextPos, NEXT_TARGET_TOKENS)) {
                sb.append('\n');
            }
        }
        return sb.toString();
    }

    private static void splitConjunctionLine(String line, Vector out) {
        // 保留“主驾和副驾...”不被拆碎（作为双区一起处理）
        int conjPos = findIndependentConjunction(line);
        if (conjPos < 0) {
            out.addElement(line);
            return;
        }
        String left = line.substring(0, conjPos).trim();
        String right = line.substring(conjPos + 1).trim();
        // 如果前半句以关闭动词开头且后半句没带动词，把“关闭”继承给后半句（如“关闭座椅加热和座椅通风”）
        if (isOff(left) && !isOff(right) && !containsAny(right, new String[] { "打开", "开启", "调", "设", "切", "换", "查", "报" })) {
            right = "关闭" + right;
        }
        if (left.length() > 0) splitConjunctionLine(left, out);
        if (right.length() > 0) splitConjunctionLine(right, out);
    }

    private static int findIndependentConjunction(String line) {
        char[] conjs = new char[] { '和', '跟', '与' };
        for (int i = 1; i < line.length() - 1; i++) {
            char c = line.charAt(i);
            boolean isC = false;
            for (int k = 0; k < conjs.length; k++) {
                if (c == conjs[k]) { isC = true; break; }
            }
            if (!isC) continue;
            String before = line.substring(0, i);
            String after = line.substring(i + 1);
            // 排除“主驾和副驾”、“吹脸和吹脚”
            if ((before.endsWith("主驾") || before.endsWith("主驾驶"))
                && (after.startsWith("副驾") || after.startsWith("副驾驶"))) {
                continue;
            }
            if (before.endsWith("吹脸") && after.startsWith("吹脚")) continue;
            if (before.endsWith("吹脚") && after.startsWith("吹脸")) continue;
            // 排除并列闭锁查询（如“车窗和后备箱关了吗”“车窗和天窗开着吗”），禁止拆碎误播拒答
            if (endsWithAny(before, OPENING_NOUNS) && startsWithAnyAt(after, 0, OPENING_NOUNS)) {
                continue;
            }
            if (startsWithAnyAt(after, 0, NEXT_TARGET_TOKENS)) {
                return i;
            }
        }
        return -1;
    }

    private static boolean isPureFeelingClause(String c) {
        if (c == null || c.length() == 0 || c.length() > 10) return false;
        if (c.indexOf("度") >= 0 || c.indexOf("调") >= 0 || c.indexOf("开") >= 0 || c.indexOf("关") >= 0) return false;
        return containsAny(c, FEELINGS);
    }

    private static String handleFeelingClause(String c, ClimateController ctrl) {
        // “座椅太热了 / 副驾座椅有点冷” 说的是座椅，不动空调温度
        if (c.indexOf("座") >= 0) {
            if (isRearSeat(c)) return REAR_SEAT_UNSUPPORTED;
            // “加热” 里也有 “热” 字，冷热只看感受词本身
            boolean hot = containsAny(c, new String[] { "有点热", "太热", "好热", "真热" });
            int zone = isPsgZone(c) ? 2 : 1;
            if (c.indexOf("按摩") >= 0) return NO_ACTION;
            if (c.indexOf("通风") >= 0) return ctrl.adjustSeatVentRelative(zone, hot ? 1 : -1);
            return ctrl.adjustSeatHeatRelative(zone, hot ? -1 : 1);
        }
        if (!fullyExplained(c)) return null; // “外面太冷”“孩子有点热” 说不清要调哪里，不猜
        // 谁冷就调谁：“副驾太热了” 不能去动主驾
        int delta = c.indexOf("冷") >= 0 ? 20 : -20;
        if (isDualZone(c)) return ctrl.adjustTempRelative(1, delta) + "，" + ctrl.adjustTempRelative(2, delta);
        if (isRearZone(c)) {
            String r3 = ctrl.adjustTempRelative(3, delta);
            if (r3.indexOf("未配备") < 0) ctrl.adjustTempRelative(4, delta);
            return r3;
        }
        return ctrl.adjustTempRelative(isPsgZone(c) ? 2 : 1, delta);
    }

    /* ======================== 3. 单句意图分发 ======================== */

    private static String dispatchClause(String c, ClimateController ctrl) {
        boolean off = isOff(c);
        boolean dual = isDualZone(c);
        boolean psg = !dual && isPsgZone(c);
        boolean rear = !dual && isRearZone(c);
        VehicleExtController ext = ctrl.getExtController();

        // 后排座椅没有对应接口：明说不支持，绝不落到主驾座椅或后挡除雾
        if (isRearSeat(c) && containsAny(c, new String[] { "按摩", "加热", "通风" })) return REAR_SEAT_UNSUPPORTED;

        // 升降车身要说清楚，不能落到“升高 / 降低”的调温分支
        if (containsAny(c, new String[] { "车身", "车子" }) && containsAny(c, new String[] { "升", "降", "抬", "高", "低" })) {
            return "没有执行。要升降车身，请说悬架升高或悬架降低";
        }
        // 档位超出范围时不猜
        String gearErr = gearOutOfRange(c, ctrl);
        if (gearErr != null) return gearErr;

        // 0) 全车扩展控车与遥测查询（氛围灯/按摩/驾驶模式/空悬/启停/HUD/丹拿/尾门/胎压/油量/三温）
        if (ext != null) {
            String report = telemetryReport(c, ctrl, ext);
            if (report != null) return report;

            // 0.2 30 色氛围灯
            if (c.indexOf("氛围灯") >= 0) {
                if (off) return ext.setAmbientOn(false);
                int cIdx = VehicleExtController.matchAmbientColorName(c);
                if (cIdx > 0) return ext.setAmbientColorIndex(cIdx);
                if (c.indexOf("亮度") >= 0 || c.indexOf("%") >= 0 || containsAny(c, new String[] { "调亮", "亮一点", "调暗", "暗一点", "最亮", "最暗", "调高", "高一点", "调低", "低一点", "最高", "最低",
                    "太亮", "太刺眼", "太暗", "开大", "调大", "大一点", "关小", "调小", "小一点", "关暗", "关低", "关弱" })) {
                    if (containsAny(c, new String[] { "最亮", "最大", "最高" })) return ext.setAmbientBrightness(100);
                    if (containsAny(c, new String[] { "最暗", "最小", "最低" })) return ext.setAmbientBrightness(20);
                    boolean hasTo = containsAny(c, new String[] { "调到", "设为", "设到", "调为", "开到", "高到", "低到", "亮到", "暗到" });
                    boolean upRel = containsAny(c, new String[] { "调亮", "亮一点", "调高", "高一点", "升高", "开大", "调大", "大一点", "太暗" });
                    boolean dnRel = containsAny(c, new String[] { "调暗", "暗一点", "调低", "低一点", "降低", "关小", "调小", "小一点", "关暗", "关低", "关弱", "太亮", "太刺眼" });
                    int explicit = extractSmallInt(c, 0, 100, -1);
                    if (!hasTo && upRel) {
                        int step = (explicit >= 5 && explicit <= 80) ? explicit : 20;
                        return ext.adjustAmbientBrightnessRelative(step);
                    }
                    if (!hasTo && dnRel) {
                        int step = (explicit >= 5 && explicit <= 80) ? explicit : 20;
                        return ext.adjustAmbientBrightnessRelative(-step);
                    }
                    return ext.setAmbientBrightness(explicit >= 0 ? explicit : 70);
                }
                int numColor = extractSmallInt(c, 1, 30, -1);
                if (numColor >= 1 && (c.indexOf("号") >= 0 || c.indexOf("色") >= 0)) {
                    return ext.setAmbientColorIndex(numColor);
                }
                return ext.setAmbientOn(true);
            }

            // 0.3 座椅按摩
            if (c.indexOf("按摩") >= 0) {
                int prog = 1;
                if (c.indexOf("敲击") >= 0) prog = 2;
                else if (c.indexOf("舒展") >= 0 || c.indexOf("拉伸") >= 0) prog = 3;
                else if (c.indexOf("腰部") >= 0 || c.indexOf("护腰") >= 0) prog = 4;
                else if (c.indexOf("肩部") >= 0 || c.indexOf("肩颈") >= 0) prog = 5;
                int inten = extractGearLevel(c, 1, 3, 2);
                if (containsAny(c, new String[] { "关小", "关低", "关弱", "调小", "小一点", "轻一点" })) inten = 1;
                else if (containsAny(c, new String[] { "开大", "调大", "大一点", "重一点" })) inten = 3;
                if (dual) {
                    String r1 = ext.setSeatMassage(1, !off, prog, inten);
                    String r2 = ext.setSeatMassage(2, !off, prog, inten);
                    return r1 + "，" + r2;
                }
                return ext.setSeatMassage(psg ? 2 : 1, !off, prog, inten);
            }

            // 0.4 自动启停
            if (c.indexOf("自动启停") >= 0 || c.indexOf("启停") >= 0) {
                if (!off && !containsAny(c, new String[] { "打开", "开启", "启用", "恢复", "开自动启停" })) return NO_ACTION;
                return ext.setStartStopDisabled(off);
            }

            // 仅说出部件或模式名称不构成写入意图。
            if (containsAny(c, new String[] { "悬架", "空悬", "底盘", "装卸模式", "装载模式" })
                && !off && !containsAny(c, new String[] {
                    "打开", "开启", "切换", "切到", "切回", "切成", "换到", "换成", "换回",
                    "设为", "设到", "设成", "调到", "调至", "调成", "调回",
                    "升高", "升到", "举升", "抬高", "调高", "升起", "调低", "降低", "降下", "降到", "降回", "恢复"
                })) return NO_ACTION;

            // 0.5 空气悬架举升与装卸模式（同时兼容“空气悬挂最高/最低、悬架/空悬/底盘”）
            if (containsAny(c, new String[] { "装卸模式", "装载模式" })
                || (containsAny(c, new String[] { "悬架", "空悬", "底盘" }) && c.indexOf("最低") >= 0)) {
                return ext.setSuspensionLoading(!off);
            }
            if (containsAny(c, new String[] { "悬架", "空悬", "底盘" }) && c.indexOf("最高") >= 0) {
                return ext.setSuspensionLift(!off);
            }
            if (containsAny(c, new String[] { "悬架", "空悬", "底盘" })
                && containsAny(c, new String[] { "标准高度", "正常高度", "标准", "正常", "默认", "原来", "恢复" })) {
                return ext.restoreSuspensionStandard();
            }
            if (c.indexOf("降低悬架") >= 0 || (containsAny(c, new String[] { "悬架", "空悬", "底盘" }) && containsAny(c, new String[] { "降低", "调低", "降下", "降回" }))) {
                return ext.setSuspensionLift(false);
            }
            if (c.indexOf("悬架举升") >= 0
                || (containsAny(c, new String[] { "悬架", "空悬", "底盘" }) && containsAny(c, new String[] { "举升", "升高", "调高", "抬高", "升起", "打开", "开启", "关闭", "关掉" }))) {
                return ext.setSuspensionLift(!off);
            }

            // 0.6 驾驶模式（经济/ECO/节能/舒适/标准/运动/越野/雪地/个性化；“切换驾驶模式”循环下一个；“关闭运动/越野模式”退回标准）
            c = expandDriveModeShort(c);
            if (containsAny(c, new String[] { "运动模式", "动态模式", "舒适模式", "经济模式", "eco模式", "节能模式", "标准模式", "越野模式", "雪地模式", "个性化模式", "驾驶模式" })
                && c.indexOf("hud") < 0 && c.indexOf("抬头显示") < 0 && c.indexOf("空调") < 0) {
                if (off) return ext.setDriveMode("normal");
                if (!containsAny(c, new String[] { "切", "换", "打开", "开启", "设为", "调到", "调至", "进入", "恢复", "下一个", "下个", "循环", "来个" }) && !c.startsWith("开")) return NO_ACTION;
                if (c.indexOf("运动") >= 0 || c.indexOf("动态") >= 0) return ext.setDriveMode("sport");
                if (c.indexOf("越野") >= 0) return ext.setDriveMode("offroad");
                if (c.indexOf("雪地") >= 0) return ext.setDriveMode("snow");
                if (c.indexOf("舒适") >= 0) return ext.setDriveMode("comfort");
                if (c.indexOf("经济") >= 0 || c.indexOf("eco") >= 0 || c.indexOf("节能") >= 0) return ext.setDriveMode("eco");
                if (c.indexOf("个性") >= 0) return ext.setDriveMode("individual");
                if (c.indexOf("标准") < 0 && containsAny(c, new String[] { "切换", "换个", "下一个", "下个", "切一下", "换一下", "切驾驶", "循环" })) {
                    return ext.cycleDriveMode();
                }
                return ext.setDriveMode("normal");
            }

            // 0.7 W-HUD 抬头显示（亮度与高度均为 0..100 步进 5，对齐原厂 HUDSettingsController）
            if (c.indexOf("hud") >= 0 || c.indexOf("抬头显示") >= 0) {
                if (c.indexOf("雪地") >= 0 || c.indexOf("蓝色") >= 0 || c.indexOf("配色") >= 0) {
                    return ext.setHudSnowMode(!off);
                }
                boolean hasTo = containsAny(c, new String[] { "调到", "设为", "设到", "调为", "开到", "高到", "低到", "亮到", "暗到" });
                boolean isBright = (c.indexOf("亮度") >= 0)
                    || (c.indexOf("高度") < 0 && (c.indexOf("%") >= 0 || containsAny(c, new String[] { "调亮", "亮一点", "调暗", "暗一点", "最亮", "最暗",
                        "太亮", "太刺眼", "太暗", "开大", "调大", "大一点", "关小", "调小", "小一点", "关暗", "关弱" })));
                boolean isHeight = (c.indexOf("高度") >= 0)
                    || (!isBright && containsAny(c, new String[] { "调高", "高一点", "升高", "上调", "调低", "低一点", "降低", "下调", "最高", "最低", "居中" }));
                if (isHeight) {
                    if (containsAny(c, new String[] { "最高" })) return ext.setHudHeight(100);
                    if (containsAny(c, new String[] { "最低" })) return ext.setHudHeight(0);
                    if (containsAny(c, new String[] { "居中", "中间", "标准" })) return ext.setHudHeight(50);
                    boolean upRel = containsAny(c, new String[] { "调高", "高一点", "升高", "上调" });
                    boolean dnRel = containsAny(c, new String[] { "调低", "低一点", "降低", "下调" });
                    int explicit = extractSmallInt(c, 0, 100, -1);
                    if (!hasTo && upRel) {
                        int step = (explicit >= 5 && explicit <= 50) ? explicit : 15;
                        return ext.adjustHudHeightRelative(step);
                    }
                    if (!hasTo && dnRel) {
                        int step = (explicit >= 5 && explicit <= 50) ? explicit : 15;
                        return ext.adjustHudHeightRelative(-step);
                    }
                    return ext.setHudHeight(explicit >= 0 ? explicit : 50);
                }
                if (isBright) {
                    if (containsAny(c, new String[] { "最亮", "最大", "最高" })) return ext.setHudBrightness(100);
                    if (containsAny(c, new String[] { "最暗", "最小", "最低" })) return ext.setHudBrightness(15);
                    boolean upRel = containsAny(c, new String[] { "调亮", "亮一点", "调高", "高一点", "升高", "开大", "调大", "大一点", "太暗" });
                    boolean dnRel = containsAny(c, new String[] { "调暗", "暗一点", "调低", "低一点", "降低", "关小", "调小", "小一点", "关暗", "关低", "关弱", "太亮", "太刺眼" });
                    int explicit = extractSmallInt(c, 0, 100, -1);
                    if (!hasTo && upRel) {
                        int step = (explicit >= 5 && explicit <= 50) ? explicit : 20;
                        return ext.adjustHudBrightnessRelative(step);
                    }
                    if (!hasTo && dnRel) {
                        int step = (explicit >= 5 && explicit <= 50) ? explicit : 20;
                        return ext.adjustHudBrightnessRelative(-step);
                    }
                    return ext.setHudBrightness(explicit >= 0 ? explicit : 60);
                }
                return ext.setHudOn(!off);
            }

            // 0.8 丹拿音响 EQ / 声场
            if (containsAny(c, new String[] { "丹拿", "音响", "音效", "声场" })) {
                if (containsAny(c, new String[] { "声场", "聚焦", "全车", "前排", "后排", "主驾" })) {
                    if (c.indexOf("主驾") >= 0) return ext.setSoundPosition(1);
                    if (c.indexOf("前排") >= 0) return ext.setSoundPosition(2);
                    if (c.indexOf("后排") >= 0) return ext.setSoundPosition(3);
                    return ext.setSoundPosition(0);
                }
                if (c.indexOf("动感") >= 0 || c.indexOf("摇滚") >= 0) return ext.setSoundEq(1);
                if (c.indexOf("人声") >= 0 || c.indexOf("柔和") >= 0) return ext.setSoundEq(2);
                if (c.indexOf("纯净") >= 0 || c.indexOf("高保真") >= 0) return ext.setSoundEq(3);
                return ext.setSoundEq(0);
            }

            // 0.9 车窗/天窗/车门/后备箱只读闭锁状态查询（CR7 实车不支持软件弹开后备箱/遥控开关窗门）
            if (containsAny(c, OPENING_NOUNS)
                && !containsAny(c, new String[] { "除雾", "加热", "吹" })) {
                if (containsAny(c, new String[] {
                    "关了吗", "有没有关", "没关", "忘关", "闭锁", "查", "检查", "状态",
                    "开了吗", "开着吗", "开着没", "有没有开", "开没开", "是不是开"
                })) {
                    return ext.formatOpeningsReport(ctrl, c);
                }
                if (c.indexOf("后备箱") >= 0) {
                    return "本车未配备软件遥控开关后备箱，仅支持只读检测未关提醒（" + ext.formatOpeningsReport(ctrl) + "）";
                }
                if (c.indexOf("车门") >= 0 && c.indexOf("车窗") < 0 && c.indexOf("天窗") < 0) {
                    return "本车未配备软件遥控开关车门，仅支持只读检测未关提醒（" + ext.formatOpeningsReport(ctrl) + "）";
                }
                return "本车未配备软件遥控开关车窗天窗，仅支持只读检测未关提醒（" + ext.formatOpeningsReport(ctrl) + "）";
            }

            // 0.95 仪表盘地图切换（CarPlay ↔ 原车地图，写 /tmp/vwcn_toggle；双向支持切原车/切回CarPlay）
            if (containsAny(c, new String[] {
                "切换仪表地图", "切仪表地图", "切换仪表盘地图", "切原车地图", "切回原车地图",
                "换回原车地图", "仪表切地图", "仪表地图切换",
                "切回carplay", "切换carplay", "切carplay地图", "换回carplay"
            })) {
                return ext.toggleClusterMap();
            }
        }

        // 0.10 空调吹风风格（柔和 / 标准 / 强劲）
        if ((c.indexOf("空调") >= 0 || c.indexOf("吹风风格") >= 0) && containsAny(c, new String[] { "柔和", "轻柔", "强劲" })) {
            if (containsAny(c, new String[] { "柔和", "轻柔" })) return ctrl.setClimateStyle(0, "weak");
            if (c.indexOf("强劲") >= 0) return ctrl.setClimateStyle(0, "strong");
        }

        // 1) 播报当前空调状态
        if (containsAny(c, new String[] { "状态", "现在几度", "查一下", "查看空调", "多少度" })) {
            return ctrl.formatStatusSummary();
        }

        // 2) 方向盘加热（支持相对调高/调低、最高/最低、开大/关小、显式 1~3 档及关闭）
        if (c.indexOf("方向盘加热") >= 0 || (c.indexOf("方向盘") >= 0 && c.indexOf("加热") >= 0)) {
            int dir = gearDirection(c);
            boolean up = dir > 0, dn = dir < 0;
            if (up && !dn) {
                int step = extractSmallInt(c, 1, 3, 1);
                return ctrl.adjustSteeringWheelHeatRelative(step);
            }
            if (dn && !up) {
                int step = extractSmallInt(c, 1, 3, 1);
                return ctrl.adjustSteeringWheelHeatRelative(-step);
            }
            if (off) return ctrl.setSteeringWheelHeat(false, 0);
            int lvl = extractGearLevel(c, 1, 3, 3);
            return ctrl.setSteeringWheelHeat(true, lvl);
        }

        // 3) 座椅加热
        if (c.indexOf("座椅加热") >= 0) {
            return handleSeatControl(c, ctrl, true, off, dual, psg);
        }

        // 4) 座椅通风
        if (c.indexOf("座椅通风") >= 0) {
            return handleSeatControl(c, ctrl, false, off, dual, psg);
        }

        // 5) 关闭所有座椅（不含“加热/通风”字眼）
        if (c.indexOf("座椅") >= 0 && (off || c.indexOf("全关") >= 0)
            && containsAny(c, new String[] { "所有", "全部", "前后", "两个", "全关" })) {
            ctrl.setSeatHeat(1, 0);
            ctrl.setSeatHeat(2, 0);
            ctrl.setSeatVent(1, 0);
            ctrl.setSeatVent(2, 0);
            return "座椅加热和通风已全部关闭";
        }

        // 6) 除雾与后挡加热
        if (c.indexOf("前后除雾") >= 0 || c.indexOf("全车除雾") >= 0) {
            ctrl.setFrontDefrost(!off);
            ctrl.setRearDefrost(!off);
            return off ? "前后挡除雾已关闭" : "前后挡除雾已打开";
        }
        if (c.indexOf("后挡除雾") >= 0 || (c.indexOf("后") >= 0 && (c.indexOf("除雾") >= 0 || c.indexOf("加热") >= 0))) {
            return ctrl.setRearDefrost(!off);
        }
        if (c.indexOf("前挡除雾") >= 0 || (c.indexOf("前") >= 0 && c.indexOf("除雾") >= 0)) {
            return ctrl.setFrontDefrost(!off);
        }
        if (c.indexOf("除雾") >= 0) {
            if (off) {
                ctrl.setFrontDefrost(false);
                ctrl.setRearDefrost(false);
                return "前后挡除雾已关闭";
            }
            return ctrl.setFrontDefrost(true);
        }

        // 7) 吹风方向（吹脸/吹脚/吹玻璃/自动风向）
        if (containsAny(c, new String[] { "吹脸", "吹脚", "吹玻璃", "自动风向", "吹风方向" })) {
            int z = psg ? 2 : (isDrvExplicit(c) ? 1 : 0);
            if (c.indexOf("自动") >= 0) return ctrl.setAirDistribution(z, "auto");
            if (c.indexOf("吹脸") >= 0 && c.indexOf("吹脚") >= 0) return ctrl.setAirDistribution(z, "face_foot");
            if (c.indexOf("吹脸") >= 0) return ctrl.setAirDistribution(z, "face");
            if (c.indexOf("吹脚") >= 0) return ctrl.setAirDistribution(z, "foot");
            if (c.indexOf("吹玻璃") >= 0) return ctrl.setAirDistribution(z, "window");
        }

        // 8) 空调风速 / 风量（绝对 + 相对调大调小；动态适配实车 fanMaxSteps，如点火后 1~7 档）
        if (containsAny(c, new String[] { "风速", "风量", "风力", "吹风", "最大风", "最高风", "最小风", "最低风", "风大", "风小", "风调", "风关", "风开", "风不够" })) {
            if (off) return ctrl.setFanAbsolute(0);
            int maxFan = ctrl.getFanMaxSteps();
            int pct = extractPercent(c);
            if (pct >= 0) return ctrl.setFanAbsolute(pct == 0 ? 0 : Math.max(1, (pct * maxFan + 50) / 100));
            boolean hasTo = containsAny(c, new String[] { "调到", "开到", "设为", "设到", "高到", "低到", "大到", "小到" });
            boolean up = !hasTo && containsAny(c, new String[] { "调大", "调高", "大一点", "高一点", "加", "升", "风大", "开大" });
            boolean dn = !hasTo && containsAny(c, new String[] { "调小", "调低", "小一点", "低一点", "减", "降", "风小", "关小", "关低", "关弱" });
            if (up && !dn) {
                int step = extractSmallInt(c, 1, maxFan, 1);
                return ctrl.adjustFanRelative(step);
            }
            if (dn && !up) {
                int step = extractSmallInt(c, 1, maxFan, 1);
                return ctrl.adjustFanRelative(-step);
            }
            if (containsAny(c, new String[] { "最大", "最高", "强" })) return ctrl.setFanAbsolute(maxFan);
            if (containsAny(c, new String[] { "最小", "最低", "弱" })) return ctrl.setFanAbsolute(1);
            if (containsAny(c, new String[] { "中档", "中等", "适中" })) return ctrl.setFanAbsolute((maxFan + 1) / 2);
            int lvl = extractSmallInt(c, 0, maxFan, -1);
            if (lvl >= 0) return ctrl.setFanAbsolute(lvl);
            return ctrl.setFanAbsolute(2);
        }

        // 9) 空气净化（Air Care）
        if (c.indexOf("空气净化") >= 0 || c.indexOf("净化") >= 0) {
            return ctrl.setAirCare(!off);
        }

        // 10) 内外循环
        if (c.indexOf("外循环") >= 0) {
            return ctrl.setRecirc(false);
        }
        if (c.indexOf("内循环") >= 0) {
            return ctrl.setRecirc(!off);
        }

        // 11) 自动空调
        if (containsAny(c, new String[] { "自动空调", "自动模式", "auto" })) {
            return ctrl.setAutoClimate(!off);
        }

        // 12) 温区同步
        if (c.indexOf("同步") >= 0 || c.indexOf("sync") >= 0) {
            return ctrl.setSync(!off);
        }

        // 13) 最大制冷
        if (containsAny(c, new String[] { "最大制冷", "强冷", "极速制冷", "max" })) {
            return ctrl.setMaxAc(!off);
        }

        // 14) 节能空调
        if (containsAny(c, new String[] { "节能空调", "eco" })
            || (c.indexOf("空调") >= 0 && c.indexOf("节能") >= 0)) {
            return ctrl.setEcoAc(!off);
        }

        // 15) 独立 A/C 制冷开关
        if (c.indexOf("压缩机制冷") >= 0 || c.indexOf("制冷") >= 0) {
            return ctrl.setAc(!off);
        }

        // 15.5) 仅在明确出现悬架/底盘等词且带有动作词时才控制空气悬架高度；裸词“标准高度”及大灯/头枕/安全带/座椅高度一律零写入
        if (c.indexOf("高度") >= 0) {
            if (ext == null || containsAny(c, new String[] { "座", "方向盘", "屏", "大灯", "头枕", "安全带" })) return NO_ACTION;
            boolean hasSusp = containsAny(c, new String[] { "悬架", "底盘", "车身", "空气悬架", "空悬" });
            if (!hasSusp) return NO_ACTION;
            boolean hasRestoreVerb = containsAny(c, new String[] {
                "恢复", "降", "调低", "调回", "切回", "切换", "切到", "换回", "换到", "设", "调到", "调至", "调成", "退出", "关"
            });
            boolean hasLiftVerb = containsAny(c, new String[] { "升", "抬", "调高", "打开", "开启" });
            if (hasRestoreVerb && containsAny(c, new String[] { "标准", "正常", "默认", "原来", "恢复" })) {
                return ext.restoreSuspensionStandard();
            }
            if (hasRestoreVerb && containsAny(c, new String[] { "降", "低" })) {
                return ext.setSuspensionLift(false);
            }
            if (hasLiftVerb) return ext.setSuspensionLift(true);
            return NO_ACTION;
        }
        // “空调开大一点 / 关小一点” 调的是风量，不是总开关
        if (c.indexOf("空调") >= 0 && c.indexOf("度") < 0 && !rear) {
            if (containsAny(c, new String[] { "关小", "关低", "关弱", "调小", "小一点" })) return ctrl.adjustFanRelative(-1);
            if (containsAny(c, new String[] { "开大", "调大", "大一点" })) return ctrl.adjustFanRelative(1);
        }

        // 16) 绝对温度设置（15.0 ~ 30.0，支持半度；优先于相对调温，防止“把温度调高到24度”误判为+24度）
        if (!fullyExplained(c)) return null;
        int absTempX10 = extractTempX10(c);
        if (absTempX10 <= 0 && c.indexOf("度") >= 0) {
            int asked = extractSmallInt(c, 9, 99, -1);
            if (asked >= 0) return "温度只能调16到28度，没有执行";
        }
        if (absTempX10 > 0) {
            if (dual) {
                String r1 = ctrl.setTempAbsolute(1, absTempX10);
                String r2 = ctrl.setTempAbsolute(2, absTempX10);
                return r1 + "，" + r2;
            }
            if (rear) {
                String r3 = ctrl.setTempAbsolute(3, absTempX10);
                if (r3.indexOf("未配备") >= 0) return r3;
                ctrl.setTempAbsolute(4, absTempX10);
                return "后排温度已设为" + ClimateController.formatTempC(ClimateController.normalizeTempX10(absTempX10)) + "度";
            }
            if (psg) {
                return ctrl.setTempAbsolute(2, absTempX10);
            }
            // 带“度”字，或带“主驾/驾驶员/空调/温度/调到/调至/设为”
            if (c.indexOf("度") >= 0 || containsAny(c, new String[] { "主驾", "驾驶员", "左边", "左侧", "空调", "温度", "调到", "调至", "设为", "设到", "调为" })) {
                return ctrl.setTempAbsolute(1, absTempX10);
            }
        }

        // 17) 相对调温（调高两度 / 调低一度半 / 副驾高一点 / 低一点）
        boolean tempUp = containsAny(c, new String[] { "调高", "升高", "高一点", "高点", "暖和一点", "暖一点", "热一点", "加" })
            || (c.indexOf("高") >= 0 && (c.indexOf("度") >= 0 || c.indexOf("温度") >= 0 || c.indexOf("空调") >= 0 || psg || dual));
        boolean tempDn = containsAny(c, new String[] { "调低", "降低", "低一点", "低点", "凉一点", "凉快一点", "冷一点", "减" })
            || (c.indexOf("低") >= 0 && (c.indexOf("度") >= 0 || c.indexOf("温度") >= 0 || c.indexOf("空调") >= 0 || psg || dual));
        if (!tempUp && !tempDn && c.indexOf("温度") >= 0) {
            tempUp = containsAny(c, new String[] { "开大", "调大", "大一点" });
            tempDn = containsAny(c, new String[] { "关小", "关低", "调小", "小一点" });
        }
        if (tempUp ^ tempDn) {
            // “座椅调高一点 / 音量加大” 说的不是空调温度，没有对应接口就不执行
            if (containsAny(c, new String[] { "座椅", "座位", "音量", "声音", "屏幕", "亮度" })
                && c.indexOf("温度") < 0 && c.indexOf("空调") < 0) return NO_ACTION;
            int deltaX10 = extractRelativeTempDeltaX10(c, 10);
            int signed = tempUp ? deltaX10 : -deltaX10;
            if (dual) {
                return ctrl.adjustTempRelative(1, signed) + "，" + ctrl.adjustTempRelative(2, signed);
            }
            if (rear) {
                String r3 = ctrl.adjustTempRelative(3, signed);
                if (r3.indexOf("未配备") >= 0) return r3;
                ctrl.adjustTempRelative(4, signed);
                return r3;
            }
            return ctrl.adjustTempRelative(psg ? 2 : 1, signed);
        }

        // 18) 后排空调总开关
        if (rear && c.indexOf("空调") >= 0) {
            return ctrl.setRow2On(!off);
        }

        // 19) 前排空调总开关（兜底）
        if (c.indexOf("空调") >= 0) {
            return ctrl.setHvacOn(!off);
        }

        return null;
    }

    private static String handleSeatControl(String c, ClimateController ctrl, boolean isHeat,
                                            boolean off, boolean dual, boolean psg) {
        int dir = gearDirection(c);
        boolean up = dir > 0, dn = dir < 0;

        if (dual) {
            String r1 = execOneSeat(c, ctrl, isHeat, 1, off, up, dn);
            String r2 = execOneSeat(c, ctrl, isHeat, 2, off, up, dn);
            return r1 + "，" + r2;
        }
        return execOneSeat(c, ctrl, isHeat, psg ? 2 : 1, off, up, dn);
    }

    private static String execOneSeat(String c, ClimateController ctrl, boolean isHeat,
                                      int zone, boolean off, boolean up, boolean dn) {
        if (off) {
            return isHeat ? ctrl.setSeatHeat(zone, 0) : ctrl.setSeatVent(zone, 0);
        }
        if (up && !dn) {
            int step = extractSmallInt(c, 1, 3, 1);
            return isHeat ? ctrl.adjustSeatHeatRelative(zone, step) : ctrl.adjustSeatVentRelative(zone, step);
        }
        if (dn && !up) {
            int step = extractSmallInt(c, 1, 3, 1);
            return isHeat ? ctrl.adjustSeatHeatRelative(zone, -step) : ctrl.adjustSeatVentRelative(zone, -step);
        }
        int lvl = extractGearLevel(c, 0, 3, 3);
        return isHeat ? ctrl.setSeatHeat(zone, lvl) : ctrl.setSeatVent(zone, lvl);
    }

    /** 三档功能的相对升降：1 升，-1 降，0 不是相对说法（“升到二档”“降低为一档”“二档”按绝对档位处理）。 */
    private static int gearDirection(String c) {
        if (containsAny(c, new String[] {
            "到", "至", "成", "最高", "最低", "最大", "最小", "高档", "低档",
            "调为", "设为", "改为", "换为", "降为", "升为", "低为", "高为", "减为", "加为", "变为",
            "为0", "为1", "为2", "为3", "为低", "为中", "为高"
        })) return 0;
        // “加热”里的“加”不是加档
        String t = replaceAll(c, "加热", "");
        boolean up = containsAny(t, new String[] { "调高", "调大", "高", "升", "加", "开大", "大一", "大点", "热一点", "热点", "强一点", "强点" });
        boolean dn = containsAny(t, new String[] { "调低", "调小", "低", "降", "减", "小一", "小点", "关小", "关弱", "弱一点", "弱点", "凉一点" });
        return up == dn ? 0 : (up ? 1 : -1);
    }

    /** 说了具体档位但超出该功能范围时返回提示，否则返回 null。 */
    private static String gearOutOfRange(String c, ClimateController ctrl) {
        String name;
        int hi = 3;
        if (c.indexOf("方向盘") >= 0 && c.indexOf("加热") >= 0) name = "方向盘加热";
        else if (c.indexOf("座椅加热") >= 0) name = "座椅加热";
        else if (c.indexOf("座椅通风") >= 0) name = "座椅通风";
        else if (c.indexOf("按摩") >= 0) name = "座椅按摩";
        else if (containsAny(c, new String[] { "风速", "风量", "风力" })) {
            name = "空调风量";
            hi = ctrl.getFanMaxSteps();
        } else return null;
        int p = c.indexOf("档");
        int i = p;
        while (i > 0 && c.charAt(i - 1) >= '0' && c.charAt(i - 1) <= '9') i--;
        int v = (p > 0 && i < p) ? parseIntDigits(c.substring(i, p)) : -1;
        return v > hi ? (name + "只有1到" + hi + "档，没有执行") : null;
    }

    /**
     * 兜底分支（调温、空调总开关）只在整句都能解释时执行。
     * 去掉已知词后还有剩余（“降低速度”“导航去空调维修店”“今天外面24度”），说明说的是别的事。
     */
    private static boolean fullyExplained(String c) {
        String t = c;
        for (int i = 0; i < CLIMATE_WORDS.length; i++) t = replaceAll(t, CLIMATE_WORDS[i], " ");
        for (int i = 0; i < t.length(); i++) {
            char ch = t.charAt(i);
            if (ch != ' ' && ch != '.' && ch != '%' && (ch < '0' || ch > '9')) return false;
        }
        return true;
    }

    private static final String[] CLIMATE_WORDS = {
        "谢谢", "左右", "全车", "整车", "赶紧", "赶快", "快", "嘿", "打到", "可以", "不够", "没开", "没关", "特别", "这么", "那么", "主驾和副驾", "主副驾", "主驾驶", "副驾驶", "驾驶员", "主驾", "副驾", "第二排", "后排", "后座", "前排", "副座", "老婆", "媳妇", "我这边",
        "左边", "右边", "左侧", "右侧", "两边", "两个", "全部", "所有", "车里", "车内", "车上", "当前", "现在", "座位", "位置",
        "空调", "温度", "暖风", "冷风", "暖气", "冷气", "调整", "调节", "设置", "设为", "设到", "设成", "打开", "开启", "启用",
        "关闭", "关掉", "关上", "停掉", "停止", "退出", "升高", "降低", "升到", "降到", "暖和", "凉快", "一点", "一些", "一下",
        "有点", "稍微", "再", "帮我", "帮忙", "给我", "麻烦", "请", "我", "你", "想", "要", "把", "将", "给", "让", "在", "的",
        "都", "也", "就", "先", "调", "设", "开", "关", "高", "低", "升", "降", "加", "减", "热", "冷", "暖", "凉", "大", "小", "弱",
        "点", "些", "下", "到", "至", "成", "为", "和", "往", "上", "度", "半", "了", "吧", "啊", "呀", "哦", "嗯", "那", "是", "太", "好", "真", "很", "一", "两"
    };

    /* ======================== 4. 判定与数字提取纯字符串辅助 ======================== */

    private static boolean isOff(String c) {
        if (containsAny(c, new String[] { "关闭", "关掉", "关了", "停掉", "停止", "关上", "退出" })) {
            return true;
        }
        // 单独出现“关”字，且前面不是“开”（避开“开关”）
        int idx = 0;
        while ((idx = c.indexOf('关', idx)) >= 0) {
            // “关小 / 关低一点 / 关弱点” 是调小，不是关闭
            char next = (idx + 1 < c.length()) ? c.charAt(idx + 1) : 0;
            boolean less = next == '小' || next == '低' || next == '弱' || next == '暗';
            if (!less && (idx == 0 || c.charAt(idx - 1) != '开')) return true;
            idx++;
        }
        return false;
    }

    private static boolean isDualZone(String c) {
        return containsAny(c, new String[] {
            "主副驾", "主驾和副驾", "主驾驶和副驾驶", "前排", "两个", "两边", "全部", "所有"
        });
    }

    private static boolean isPsgZone(String c) {
        return containsAny(c, new String[] { "副驾", "副驾驶", "右边", "右侧", "副座", "老婆", "媳妇" });
    }

    private static boolean isDrvExplicit(String c) {
        return containsAny(c, new String[] { "主驾", "主驾驶", "左边", "左侧", "驾驶员", "我这边" });
    }

    private static boolean isRearZone(String c) {
        return containsAny(c, new String[] { "后排", "第二排", "后座" });
    }

    /** 句子指向后排座椅（“前后座椅”含后排，同样不猜）。“主驾和副驾座椅”不受影响。 */
    private static boolean isRearSeat(String c) {
        if (c.indexOf("座") < 0 && c.indexOf("按摩") < 0) return false;
        return isRearZone(c) || containsAny(c, new String[] { "左后", "右后", "后面", "前后", "后边" });
    }

    private static int extractGearLevel(String c, int lo, int hi, int defVal) {
        if (containsAny(c, new String[] { "最低", "最小", "低档", "弱" })) return Math.max(lo, 1);
        if (containsAny(c, new String[] { "中档", "中等", "适中" })) return Math.min(hi, 2);
        if (containsAny(c, new String[] { "最高", "最大", "高档", "强" })) return hi;
        return extractSmallInt(c, lo, hi, defVal);
    }

    /**
     * 提取 15.0 ~ 30.0 范围内的温度（放大 10 倍，如 23.5 -> 235）；找不到返回 -1。
     */
    private static int extractTempX10(String c) {
        int n = c.length();
        for (int i = 0; i < n; i++) {
            char ch = c.charAt(i);
            if (ch < '0' || ch > '9') continue;
            int j = i;
            while (j < n && c.charAt(j) >= '0' && c.charAt(j) <= '9') j++;
            int whole = parseIntDigits(c.substring(i, j));
            int frac = 0;
            if (j + 1 < n && c.charAt(j) == '.' && c.charAt(j + 1) >= '0' && c.charAt(j + 1) <= '9') {
                frac = c.charAt(j + 1) - '0';
                j += 2;
            }
            if (whole >= 15 && whole <= 30) {
                return whole * 10 + frac;
            }
            i = j - 1;
        }
        return -1;
    }

    /**
     * 提取相对调温步长（0.5 ~ 8.0 度，放大 10 倍）；找不到返回 defX10。
     */
    private static int extractRelativeTempDeltaX10(String c, int defX10) {
        int n = c.length();
        for (int i = 0; i < n; i++) {
            char ch = c.charAt(i);
            if (ch < '0' || ch > '9') continue;
            int j = i;
            while (j < n && c.charAt(j) >= '0' && c.charAt(j) <= '9') j++;
            int whole = parseIntDigits(c.substring(i, j));
            int frac = 0;
            if (j + 1 < n && c.charAt(j) == '.' && c.charAt(j + 1) >= '0' && c.charAt(j + 1) <= '9') {
                frac = c.charAt(j + 1) - '0';
                j += 2;
            }
            int x10 = whole * 10 + frac;
            if (x10 >= 5 && x10 <= 80) {
                return x10;
            }
            i = j - 1;
        }
        return defX10;
    }

    /** 提取 “N%”（0..100）；没有返回 -1。 */
    private static int extractPercent(String c) {
        int p = c.indexOf('%');
        int i = p;
        while (i > 0 && c.charAt(i - 1) >= '0' && c.charAt(i - 1) <= '9') i--;
        int v = (p > 0 && i < p) ? parseIntDigits(c.substring(i, p)) : -1;
        return (v >= 0 && v <= 100) ? v : -1;
    }

    private static int extractSmallInt(String c, int lo, int hi, int defVal) {
        int n = c.length();
        for (int i = 0; i < n; i++) {
            char ch = c.charAt(i);
            if (ch < '0' || ch > '9') continue;
            int j = i;
            while (j < n && c.charAt(j) >= '0' && c.charAt(j) <= '9') j++;
            int val = parseIntDigits(c.substring(i, j));
            if (val >= lo && val <= hi) return val;
            i = j - 1;
        }
        return defVal;
    }

    private static int parseIntDigits(String s) {
        try { return Integer.parseInt(s); } catch (Throwable ignored) { return -1; }
    }

    private static String replaceAll(String src, String from, String to) {
        if (src == null || from == null || from.length() == 0) return src;
        int pos = src.indexOf(from);
        if (pos < 0) return src;
        StringBuffer sb = new StringBuffer(src.length());
        int start = 0;
        while (pos >= 0) {
            sb.append(src.substring(start, pos));
            sb.append(to);
            start = pos + from.length();
            pos = src.indexOf(from, start);
        }
        sb.append(src.substring(start));
        return sb.toString();
    }

    private static boolean isAsciiLetter(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }

    private static String replaceStandaloneAsciiToken(String src, String token, String to) {
        if (src == null || token == null || token.length() == 0) return src;
        int pos = src.indexOf(token);
        if (pos < 0) return src;
        int tlen = token.length();
        int slen = src.length();
        StringBuffer sb = new StringBuffer(slen + 16);
        int start = 0;
        while (pos >= 0) {
            boolean leftOk = (pos == 0) || !isAsciiLetter(src.charAt(pos - 1));
            int after = pos + tlen;
            boolean rightOk = (after >= slen) || !isAsciiLetter(src.charAt(after));
            if (leftOk && rightOk) {
                sb.append(src.substring(start, pos));
                sb.append(to);
            } else {
                sb.append(src.substring(start, after));
            }
            start = after;
            pos = src.indexOf(token, start);
        }
        sb.append(src.substring(start));
        return sb.toString();
    }

    private static String replacePrefixNotFollowedBy(String src, String from, char forbiddenNext, String to) {
        int pos = src.indexOf(from);
        if (pos < 0) return src;
        StringBuffer sb = new StringBuffer(src.length() + 8);
        int start = 0;
        while (pos >= 0) {
            int after = pos + from.length();
            if (after < src.length() && src.charAt(after) == forbiddenNext) {
                sb.append(src.substring(start, after));
            } else {
                sb.append(src.substring(start, pos));
                sb.append(to);
            }
            start = after;
            pos = src.indexOf(from, start);
        }
        sb.append(src.substring(start));
        return sb.toString();
    }

    private static String stripSpacesBeforeUnits(String s) {
        StringBuffer sb = new StringBuffer(s.length());
        int n = s.length();
        for (int i = 0; i < n; i++) {
            char c = s.charAt(i);
            if (c == ' ' && sb.length() > 0 && i + 1 < n) {
                char prev = sb.charAt(sb.length() - 1);
                char next = s.charAt(i + 1);
                if (prev >= '0' && prev <= '9' && (next == '度' || next == '档' || next == '级' || next == '.')) {
                    continue;
                }
            }
            sb.append(c);
        }
        return sb.toString();
    }

    private static Vector splitByNewline(String s) {
        Vector v = new Vector();
        int start = 0;
        int pos;
        while ((pos = s.indexOf('\n', start)) >= 0) {
            v.addElement(s.substring(start, pos));
            start = pos + 1;
        }
        v.addElement(s.substring(start));
        return v;
    }

    private static boolean containsAny(String s, String[] words) {
        for (int i = 0; i < words.length; i++) {
            if (s.indexOf(words[i]) >= 0) return true;
        }
        return false;
    }

    private static boolean endsWithAny(String s, String[] words) {
        for (int i = 0; i < words.length; i++) {
            if (s.endsWith(words[i])) return true;
        }
        return false;
    }

    private static boolean startsWithAnyAt(String s, int off, String[] words) {
        for (int i = 0; i < words.length; i++) {
            if (s.startsWith(words[i], off)) return true;
        }
        return false;
    }

    private static String currentLineTail(StringBuffer sb) {
        int lastNl = sb.toString().lastIndexOf('\n');
        return (lastNl < 0) ? sb.toString() : sb.substring(lastNl + 1);
    }
}
