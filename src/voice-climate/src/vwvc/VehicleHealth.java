// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
package vwvc;

/**
 * Read-only DSI query cache. Copy primitives inside each callback, never hold
 * vendor objects or compare a new reading with an earlier tire/load profile.
 * All callers hold VehicleExtController.stateLock.
 */
final class VehicleHealth {
    private static final String[] FIELDS = {"frontLeft", "frontRight", "rearLeft", "rearRight"};
    private static final String[] WHEELS = {"左前", "右前", "左后", "右后"};
    private static final long SAMPLE_MS = 60000L;
    // SIA is an event-based service countdown in days and distance, not a live sensor.
    private static final long SERVICE_MS = 3600000L;
    private final int[] pressure = new int[4], target = new int[4], state = new int[4];
    private long tireTime, oilTime;
    private boolean tireSeen, oilSeen;
    private boolean oilDisabled;
    private int tireGeneration, oilGeneration;

    int generation(boolean tire) { return tire ? tireGeneration : oilGeneration; }

    String status(boolean tire, long now) {
        if (tire ? !tireSeen : !oilSeen) return "missing";
        long time = tire ? tireTime : oilTime;
        if (time <= 0) return !tire && oilDisabled ? "unavailable" : "invalid";
        if (now < time) return "clock";
        return recent(now, time, SAMPLE_MS) ? "fresh" : "expired";
    }

    private String unknown(boolean tire, long now) {
        String reason = status(tire, now);
        String prefix = tire ? "胎压和原车目标未知，" : "机油液位未知，";
        if ("missing".equals(reason)) return prefix + "暂未收到原车数据";
        if ("unavailable".equals(reason)) return prefix + "原车暂不提供液位";
        if ("clock".equals(reason)) return prefix + "时间异常，请稍后再查";
        if ("expired".equals(reason)) return prefix + "上次记录已过期，暂未收到新数据";
        return prefix + "原车数据无效，暂未收到有效新数据";
    }
    private int warning, level;
    private boolean bargraph;
    private final Service oilChange = new Service(), inspection = new Service();

    private static boolean recent(long now, long stamp, long limit) {
        return stamp > 0L && now >= stamp && now - stamp <= limit;
    }

    private static int value(Object obj, String key) {
        Object v = VehicleExtController.readObjField(obj, key);
        return v instanceof Integer ? ((Integer) v).intValue() : -1;
    }

    private static boolean flag(Object obj, String key) {
        return Boolean.TRUE.equals(VehicleExtController.readObjField(obj, key));
    }

    private static final class Service {
        private long stamp;
        private int distance, distanceStatus, unit, days, timeStatus;

        void update(Object data, long now) {
            stamp = 0;
            if (data == null) return;
            distance = value(data, "distance");
            distanceStatus = value(data, "distanceStatus");
            unit = value(data, "distanceUnit");
            days = value(data, "time");
            timeStatus = value(data, "timeStatus");
            stamp = now;
        }

        boolean isFresh(long now) { return recent(now, stamp, SERVICE_MS); }

        boolean hasDist(long now) {
            return isFresh(now) && (distanceStatus == 2 || distanceStatus == 3) && (unit == 0 || unit == 1)
                && distance >= 0 && distance < 100000 && distance != 32767 && distance != 32768 && distance != 65535;
        }

        boolean hasTime(long now) {
            return isFresh(now) && (timeStatus == 2 || timeStatus == 3) && days >= 0 && days <= 3650;
        }

        boolean hasAny(long now) { return hasDist(now) || hasTime(now); }

        // DSICarKombi SIADISTANCESTATUS / SIATIMESTATUS: 2 SERVICE_IN, 3 SERVICE_AGO.
        // Never interpret an uncalculated value as due or silently convert miles to km.
        String report(long now) {
            if (!isFresh(now)) return "剩余里程和时间未知";
            boolean dist = hasDist(now);
            boolean time = hasTime(now);
            String d = dist ? (distanceStatus == 2 ? "还剩" : "已超出") + distance + (unit == 0 ? "公里" : "英里") : "里程未知";
            String t = time ? (timeStatus == 2 ? "还剩" : "已超期") + days + "天" : "时间未知";
            return d + "，" + t;
        }

        void appendJson(StringBuffer sb, long now) {
            boolean dist = hasDist(now);
            boolean time = hasTime(now);
            boolean fresh = dist || time;
            sb.append("{\"fresh\":").append(fresh)
              .append(",\"dist\":").append(dist ? distance : -1)
              .append(",\"distOverdue\":").append(dist && distanceStatus == 3)
              .append(",\"unit\":\"").append(dist ? (unit == 0 ? "km" : "mi") : "")
              .append("\",\"days\":").append(time ? days : -1)
              .append(",\"daysOverdue\":").append(time && timeStatus == 3)
              .append("}");
        }
    }

    void update(String name, Object[] args, long now) {
        Object data = args.length == 2 && args[1] instanceof Integer && ((Integer) args[1]).intValue() == 1 ? args[0] : null;
        if ("updateRDKTireDisplay".equals(name)) {
            tireSeen = true; tireGeneration++;
            tireTime = 0;
            if (data == null) return;
            Object states = VehicleExtController.readObjField(data, "wheelStates");
            Object actual = VehicleExtController.readObjField(data, "wheelPressures");
            Object required = VehicleExtController.readObjField(data, "requiredWheelPressures");
            for (int i = 0; i < 4; i++) {
                state[i] = value(states, FIELDS[i]);
                pressure[i] = tenths(actual, FIELDS[i]);
                target[i] = tenths(required, FIELDS[i]);
            }
            tireTime = now;
        } else if ("updateOilLevelData".equals(name)) {
            oilTime = 0;
            oilSeen = true; oilGeneration++;
            oilDisabled = data != null && Boolean.FALSE.equals(VehicleExtController.readObjField(data, "oilsystem"));
            if (data == null || !flag(data, "oilsystem")) return;
            warning = value(data, "warnings");
            level = value(data, "level");
            bargraph = flag(data, "bargraph");
            oilTime = now;
        } else if ("updateSIAOilInspection".equals(name)) {
            oilChange.update(data, now);
        } else if ("updateSIAServiceData".equals(name)) {
            inspection.update(data, now);
        }
    }

    // CN captures use PRESSUREUNIT_BAR = 0 and tenths. Do not guess scales
    // from magnitude, including unsupported units, sentinel and spare-wheel values.
    private static int tenths(Object data, String field) {
        int raw = value(data, field);
        return value(data, "pressureUnit") == 0 && raw >= 5 && raw <= 55 ? raw : -1;
    }

    private static String bar(int n) { return (n / 10) + "." + (n % 10); }

    String tires(long now) {
        if (!tireSeen) return null; // An older installation may only have dash.state.
        if (!recent(now, tireTime, SAMPLE_MS)) return unknown(true, now);
        StringBuffer out = new StringBuffer(128);
        boolean stored = true;
        for (int i = 0; i < 4; i++) if (state[i] != 23) stored = false;
        out.append(stored ? "胎压存值，非实时，单位巴。" : "原车胎压，单位巴。");
        for (int i = 0; i < 4; i++) {
            if (i > 0) out.append("；");
            out.append(WHEELS[i]);
            int s = state[i];
            if (s == 2 || s == 3 || s == 4 || s == 22) out.append("原车警告，");
            if (pressure[i] < 0 || !(s == 0 || s == 2 || s == 3 || s == 4 || s == 22 || s == 23)) {
                out.append("未知");
                continue;
            }
            if (!stored && s == 23) out.append("存值");
            out.append(bar(pressure[i]));
            if (target[i] < 0) out.append("，目标未知");
            else {
                int delta = pressure[i] - target[i];
                out.append("，目标").append(bar(target[i]));
                if (delta == 0) out.append("，相同");
                else out.append(delta < 0 ? "，低" : "，高").append(bar(delta < 0 ? -delta : delta));
            }
        }
        return out.toString();
    }

    String service(long now, boolean change, boolean check) {
        return (change ? "机油保养" + oilChange.report(now) : "") + (change && check ? "；" : "")
            + (check ? "整车检查" + inspection.report(now) : "");
    }

    String oil(long now) {
        if (!recent(now, oilTime, SAMPLE_MS)) return unknown(false, now);
        // DSICarVehicleStates.OILLEVELWARNINGS_*. Only OILOK permits a
        // normal scale reading. Never infer volume from temperature or refillVolume.
        switch (warning) {
        case 0: return "原车提示机油达到最低液位，请查看仪表";
        case 1: return "原车提示机油不足，请查看仪表";
        case 2: return "原车提示机油过多，请查看仪表";
        case 3: return "机油液位未知，原车提示传感器异常";
        case 4:
            return "原车显示机油液位正常" + (bargraph && level >= 0 && level <= 8
                ? "，原车刻度" + level + "，最高刻度8" : "，刻度未知");
        case 5: return "原车提示检查机油，液位未知";
        case 6: return "车辆倾斜，机油液位未知";
        case 7: return "未达到热车测量条件，机油液位未知";
        case 8: return "发动机运转中，机油液位未知";
        case 11: return "机油液位未知，原车提示系统异常";
        default: return "机油液位未知，请查看原车显示";
        }
    }

    private String oilShortLabel() {
        switch (warning) {
        case 0: return "最低液位";
        case 1: return "机油不足";
        case 2: return "机油过多";
        case 3: return "传感器异常";
        case 4: return (bargraph && level >= 0 && level <= 8) ? ("正常 " + level + "/8") : "正常";
        case 5: return "请检查机油";
        case 6: return "车辆倾斜";
        case 7: return "未达热车条件";
        case 8: return "运转中暂不可测";
        case 11: return "系统异常";
        default: return "请看仪表";
        }
    }

    String oilSummary(long now) {
        return recent(now, oilTime, SAMPLE_MS) ? oilShortLabel() : null;
    }

    String serviceSummary(long now) {
        boolean oc = oilChange.hasAny(now);
        boolean ins = inspection.hasAny(now);
        if (!oc && !ins) return null;
        return service(now, oc, ins);
    }

    void appendSnapshotJson(StringBuffer sb, long now) {
        String st = status(false, now);
        boolean oilFresh = recent(now, oilTime, SAMPLE_MS);
        int oilWarnCode = oilFresh ? warning : -1;
        int oilLvl = (oilFresh && warning == 4 && bargraph && level >= 0 && level <= 8) ? level : -1;
        boolean oilWarn = oilFresh && (warning == 0 || warning == 1 || warning == 2
            || warning == 3 || warning == 5 || warning == 11);
        String oilLabel = oilFresh ? oilShortLabel() : "";
        sb.append(",\"oilLevel\":{\"fresh\":").append(oilFresh)
          .append(",\"status\":\"").append(VehicleExtController.escapeJson(st))
          .append("\",\"warning\":").append(oilWarnCode)
          .append(",\"level\":").append(oilLvl)
          .append(",\"max\":8,\"warn\":").append(oilWarn)
          .append(",\"label\":\"").append(VehicleExtController.escapeJson(oilLabel))
          .append("\"}");
        sb.append(",\"service\":{\"oilChange\":");
        oilChange.appendJson(sb, now);
        sb.append(",\"inspection\":");
        inspection.appendJson(sb, now);
        sb.append("}");
    }
}
