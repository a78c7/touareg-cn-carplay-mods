/* SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0 */
/*
 * car_bridge.c - 本机 127.0.0.1:6001 轻量 HTTP 桥接客户端 v2.0（支持 /caps、/ac 与 POST /ext）
 */
#include "car_bridge.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

void car_bridge_init(car_state_t *st, int mock_mode, uint16_t backend_port) {
    memset(st, 0, sizeof(*st));
    st->mock_mode = mock_mode;
    st->backend_port = backend_port ? backend_port : 6001;
    st->ready = mock_mode ? 1 : 0;
    st->view_opts_ready = mock_mode ? 1 : 0;
    st->ext_view_opts_ready = mock_mode ? 1 : 0;

    st->has_row2 = 0;
    st->has_drv_seat_heat = 1;
    st->has_psg_seat_heat = 1;
    st->has_drv_seat_vent = 1;
    st->has_psg_seat_vent = 1;
    st->has_swh = 0;
    st->has_aircare = 1;
    st->fan_max_steps = 7;

    /* v2.1 扩展硬件选装标志：mock 模式全开以跑全量回归；实车模式默认 0，等待 /caps 原厂 ViewOptions 精确赋能 */
    int ext_def = mock_mode ? 1 : 0;
    st->has_ambient = ext_def;
    st->has_drv_massage = ext_def;
    st->has_psg_massage = ext_def;
    st->has_drive_mode = ext_def;
    st->has_eco_mode = ext_def;
    st->has_comfort_mode = ext_def;
    st->has_normal_mode = ext_def;
    st->has_sport_mode = ext_def;
    st->has_offroad_mode = ext_def;
    st->has_snow_mode = ext_def;
    st->has_individual_mode = ext_def;
    st->has_air_suspension = ext_def;
    st->has_start_stop = ext_def;
    st->has_hud = ext_def;
    st->has_hud_snow = ext_def;
    st->has_dynaudio = ext_def;
    st->has_boot = ext_def;
    st->has_cabin_sensor = ext_def;
    st->has_outside_sensor = ext_def;
    st->has_oil_sensor = ext_def;
    st->has_fuel_sensor = ext_def;
    st->has_parked_sensor = ext_def;

    st->hvac_on = 1;
    st->row2_on = 0;
    st->ac_on = 1;
    st->drv_temp_c = 22.0;
    st->psg_temp_c = 22.0;
    st->rear_temp_c = 22.0;
    st->fan_level = 2;

    /* v2.0 全车扩展默认初始值 */
    st->ambient_on = 1;
    st->ambient_brightness = 70;
    st->ambient_hue = 200.0;
    st->ambient_sat = 65.0;
    st->drv_massage_on = 0;
    st->psg_massage_on = 0;
    snprintf(st->drive_mode, sizeof(st->drive_mode), "normal");
    st->suspension_lift_on = 0;
    st->suspension_loading_on = 0;
    st->start_stop_off = 0;
    st->hud_on = 1;
    st->hud_snow_mode = 0;

    st->cabin_temp_c = mock_mode ? 22.5 : 20.0;
    st->outside_temp_c = mock_mode ? 18.0 : 20.0;
    st->oil_temp_c = mock_mode ? 88.0 : 0.0;
    st->fuel_pct = mock_mode ? 72 : 0;
    st->parked = 1;
}

static int http_req_local(
    uint16_t port,
    const char *method,
    const char *path,
    const char *post_body,
    char *out_body,
    size_t out_cap
) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct timeval tv;
    tv.tv_sec = 1;
    tv.tv_usec = 500000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    int nodelay = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        close(fd);
        return -1;
    }

    char req[768];
    int rlen;
    if (post_body && post_body[0]) {
        size_t blen = strlen(post_body);
        rlen = snprintf(req, sizeof(req),
                        "%s %s HTTP/1.1\r\n"
                        "Host: 127.0.0.1\r\n"
                        "Content-Type: application/json\r\n"
                        "Content-Length: %u\r\n"
                        "Connection: close\r\n\r\n%s",
                        method, path, (unsigned)blen, post_body);
    } else {
        rlen = snprintf(req, sizeof(req),
                        "%s %s HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n",
                        method, path);
    }
    if (rlen <= 0 || (size_t)rlen >= sizeof(req) || send(fd, req, (size_t)rlen, 0) != rlen) {
        close(fd);
        return -1;
    }

    char buf[8192];
    size_t total = 0;
    while (total + 1 < sizeof(buf)) {
        ssize_t n = recv(fd, buf + total, sizeof(buf) - 1 - total, 0);
        if (n <= 0) break;
        total += (size_t)n;
    }
    close(fd);
    buf[total] = '\0';

    const char *sep = strstr(buf, "\r\n\r\n");
    if (!sep) return -1;
    /* 严格校验 HTTP 响应首行状态码，非 2xx（如 400/409/500/503）一律判失败 */
    if (strncmp(buf, "HTTP/1.", 7) != 0) return -1;
    const char *sp = strchr(buf, ' ');
    if (!sp || sp >= sep) return -1;
    int http_code = atoi(sp + 1);
    const char *body = sep + 4;
    if (out_body && out_cap > 0) {
        snprintf(out_body, out_cap, "%s", body);
    }
    return (http_code >= 200 && http_code < 300) ? 0 : -1;
}

static int json_get_bool(const char *json, const char *key, int defval) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char *p = strstr(json, pat);
    if (!p) return defval;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t') p++;
    if (strncmp(p, "true", 4) == 0) return 1;
    if (strncmp(p, "false", 5) == 0) return 0;
    return defval;
}

static int json_get_int(const char *json, const char *key, int defval) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char *p = strstr(json, pat);
    if (!p) return defval;
    p += strlen(pat);
    return atoi(p);
}

static double json_get_double(const char *json, const char *key, double defval) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char *p = strstr(json, pat);
    if (!p) return defval;
    p += strlen(pat);
    char *end = NULL;
    double v = strtod(p, &end);
    return end == p ? defval : v;
}

static void json_get_str(const char *json, const char *key, char *out, size_t cap) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\":\"", key);
    const char *p = strstr(json, pat);
    if (!p) return;
    p += strlen(pat);
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < cap) {
        out[i++] = *p++;
    }
    out[i] = '\0';
}

int car_bridge_refresh(car_state_t *st) {
    if (st->mock_mode) return 0;
    /* 单次采样有效性不可从上次继承。已配对的配件目录由 HAP 掩码独立保留。 */
    st->has_cabin_sensor = st->has_outside_sensor = st->has_oil_sensor = 0;
    st->has_fuel_sensor = st->has_parked_sensor = 0;
    char body[6144];
    if (http_req_local(st->backend_port, "GET", "/caps", NULL, body, sizeof(body)) != 0) {
        return -1;
    }
    st->ready = json_get_bool(body, "ready", st->ready);
    st->view_opts_ready = json_get_bool(body, "viewOptsReady", st->view_opts_ready);
    st->ext_view_opts_ready = json_get_bool(body, "extViewOptsReady", st->ext_view_opts_ready);
    st->has_row2 = json_get_bool(body, "hasRow2", st->has_row2);
    st->has_drv_seat_heat = json_get_bool(body, "hasDrvSeatHeat", st->has_drv_seat_heat);
    st->has_psg_seat_heat = json_get_bool(body, "hasPsgSeatHeat", st->has_psg_seat_heat);
    st->has_drv_seat_vent = json_get_bool(body, "hasDrvSeatVent", st->has_drv_seat_vent);
    st->has_psg_seat_vent = json_get_bool(body, "hasPsgSeatVent", st->has_psg_seat_vent);
    st->has_swh = json_get_bool(body, "hasSteeringWheelHeat", st->has_swh);
    st->has_aircare = json_get_bool(body, "hasAirCare", st->has_aircare);
    int fms = json_get_int(body, "fanMaxSteps", st->fan_max_steps);
    if (fms >= 3 && fms <= 12) st->fan_max_steps = fms;

    /* v2.1 扩展模块原厂选装能力标志（低配车自动屏蔽未装配件） */
    st->has_ambient = json_get_bool(body, "hasAmbient", st->has_ambient);
    st->has_drv_massage = json_get_bool(body, "hasDrvMassage", st->has_drv_massage);
    st->has_psg_massage = json_get_bool(body, "hasPsgMassage", st->has_psg_massage);
    st->has_drive_mode = json_get_bool(body, "hasDriveMode", st->has_drive_mode);
    st->has_eco_mode = json_get_bool(body, "hasEcoMode", st->has_drive_mode ? st->has_eco_mode : 0);
    st->has_comfort_mode = json_get_bool(body, "hasComfortMode", st->has_drive_mode ? st->has_comfort_mode : 0);
    st->has_normal_mode = json_get_bool(body, "hasNormalMode", st->has_drive_mode ? st->has_normal_mode : 0);
    st->has_sport_mode = json_get_bool(body, "hasSportMode", st->has_drive_mode ? st->has_sport_mode : 0);
    st->has_offroad_mode = json_get_bool(body, "hasOffroadMode", st->has_drive_mode ? st->has_offroad_mode : 0);
    st->has_snow_mode = json_get_bool(body, "hasSnowMode", st->has_drive_mode ? st->has_snow_mode : 0);
    st->has_individual_mode = json_get_bool(body, "hasIndividualMode", st->has_drive_mode ? st->has_individual_mode : 0);
    st->has_air_suspension = json_get_bool(body, "hasAirSuspension", st->has_air_suspension);
    st->has_start_stop = json_get_bool(body, "hasStartStop", st->has_start_stop);
    st->has_hud = json_get_bool(body, "hasHud", st->has_hud);
    st->has_hud_snow = json_get_bool(body, "hasHudSnow", st->has_hud ? st->has_hud_snow : 0);
    st->has_dynaudio = json_get_bool(body, "hasDynaudio", st->has_dynaudio);
    st->has_boot = json_get_bool(body, "hasBoot", st->has_boot);


    st->hvac_on = json_get_bool(body, "hvacOn", st->hvac_on);
    st->row2_on = json_get_bool(body, "row2On", st->row2_on);
    st->ac_on = json_get_bool(body, "acOn", st->ac_on);
    double dt = json_get_double(body, "drvTempC", st->drv_temp_c);
    if (dt >= 15.0 && dt <= 31.0) st->drv_temp_c = dt;
    double pt = json_get_double(body, "psgTempC", st->psg_temp_c);
    if (pt >= 15.0 && pt <= 31.0) st->psg_temp_c = pt;
    double rt = json_get_double(body, "rearTempC", st->rear_temp_c);
    if (rt >= 15.0 && rt <= 31.0) st->rear_temp_c = rt;
    st->fan_level = json_get_int(body, "fanLevel", st->fan_level);
    st->fan_auto = json_get_bool(body, "fanAuto", st->fan_auto);
    st->drv_seat_heat = json_get_int(body, "drvSeatHeat", st->drv_seat_heat);
    st->psg_seat_heat = json_get_int(body, "psgSeatHeat", st->psg_seat_heat);
    st->drv_seat_vent = json_get_int(body, "drvSeatVent", st->drv_seat_vent);
    st->psg_seat_vent = json_get_int(body, "psgSeatVent", st->psg_seat_vent);
    st->swh_level = json_get_int(body, "swhLevel", st->swh_level);
    st->defrost_on = json_get_bool(body, "defrostOn", st->defrost_on);
    st->rear_defrost_on = json_get_bool(body, "rearDefrostOn", st->rear_defrost_on);
    st->recirc_on = json_get_bool(body, "recircOn", st->recirc_on);
    st->auto_on = json_get_bool(body, "autoOn", st->auto_on);
    st->aircare_on = json_get_bool(body, "airCareOn", st->aircare_on);

    /* v2.0 扩展与传感器字段 */
    st->ambient_on = json_get_bool(body, "ambientOn", st->ambient_on);
    st->ambient_brightness = json_get_int(body, "ambientBrightness", st->ambient_brightness);
    st->ambient_hue = json_get_double(body, "ambientHue", st->ambient_hue);
    st->ambient_sat = json_get_double(body, "ambientSat", st->ambient_sat);
    st->drv_massage_on = json_get_bool(body, "drvMassageOn", st->drv_massage_on);
    st->psg_massage_on = json_get_bool(body, "psgMassageOn", st->psg_massage_on);
    json_get_str(body, "driveMode", st->drive_mode, sizeof(st->drive_mode));
    st->suspension_lift_on = json_get_bool(body, "suspensionLiftOn", st->suspension_lift_on);
    st->suspension_loading_on = json_get_bool(body, "suspensionLoadingOn", st->suspension_loading_on);
    st->start_stop_off = json_get_bool(body, "startStopOff", st->start_stop_off);
    st->hud_on = json_get_bool(body, "hudOn", st->hud_on);
    st->hud_snow_mode = json_get_bool(body, "hudSnowMode", st->hud_snow_mode);

    double ct = json_get_double(body, "cabinTempC", -999.0);
    double ot = json_get_double(body, "outsideTempC", -999.0);
    double oil = json_get_double(body, "oilTempC", -999.0);
    double fp = json_get_double(body, "fuelPct", -1.0);
    int parked = json_get_bool(body, "parked", -1);
    st->has_cabin_sensor = json_get_bool(body, "hasCabinSensor", 0) && ct >= -40.0 && ct <= 90.0;
    st->has_outside_sensor = json_get_bool(body, "hasOutsideSensor", 0) && ot >= -40.0 && ot <= 90.0;
    st->has_oil_sensor = json_get_bool(body, "hasOilSensor", 0) && oil >= -40.0 && oil <= 200.0;
    st->has_fuel_sensor = json_get_bool(body, "hasFuelSensor", 0) && fp >= 0 && fp <= 100;
    st->has_parked_sensor = json_get_bool(body, "hasParkedSensor", 0) && parked >= 0;
    if (st->has_cabin_sensor) st->cabin_temp_c = ct;
    if (st->has_outside_sensor) st->outside_temp_c = ot;
    if (st->has_oil_sensor) st->oil_temp_c = oil;
    if (st->has_fuel_sensor) st->fuel_pct = (int)fp;
    if (st->has_parked_sensor) st->parked = parked;
    return 0;
}

static int ac_reply_is_error(const char *reply) {
    if (!reply || !reply[0]) return 0;
    return strstr(reply, "\"ok\":false") != NULL
        || strstr(reply, "失败") != NULL
        || strstr(reply, "未配备") != NULL
        || strstr(reply, "尚未就绪") != NULL
        || strstr(reply, "不支持") != NULL
        || strstr(reply, "不兼容") != NULL
        || strstr(reply, "未适配") != NULL
        || strstr(reply, "拦截") != NULL;
}

int car_bridge_set(car_state_t *st, const char *key, const char *val) {
    car_state_t prev = *st;
    /* 先乐观更新本地缓存，若后端断连/非2xx/业务拒绝则立即回滚，绝不推伪 EVENT 或留脏状态 */
    if (strcmp(key, "hvac_on") == 0) {
        st->hvac_on = (atoi(val) != 0);
        if (!st->hvac_on) st->fan_level = 0;
    } else if (strcmp(key, "row2_on") == 0) {
        st->row2_on = (atoi(val) != 0);
    } else if (strcmp(key, "drv_temp_c") == 0) {
        st->drv_temp_c = strtod(val, NULL);
        st->hvac_on = 1;
    } else if (strcmp(key, "psg_temp_c") == 0) {
        st->psg_temp_c = strtod(val, NULL);
        st->hvac_on = 1;
    } else if (strcmp(key, "rear_temp_c") == 0) {
        st->rear_temp_c = strtod(val, NULL);
        st->row2_on = 1;
    } else if (strcmp(key, "fan_level") == 0) {
        int lv = atoi(val);
        st->fan_level = lv;
        st->hvac_on = (lv > 0);
        st->fan_auto = 0;
    } else if (strcmp(key, "drv_seat_heat") == 0) st->drv_seat_heat = atoi(val);
    else if (strcmp(key, "psg_seat_heat") == 0) st->psg_seat_heat = atoi(val);
    else if (strcmp(key, "drv_seat_vent") == 0) st->drv_seat_vent = atoi(val);
    else if (strcmp(key, "psg_seat_vent") == 0) st->psg_seat_vent = atoi(val);
    else if (strcmp(key, "swh") == 0) st->swh_level = atoi(val);
    else if (strcmp(key, "defrost") == 0) st->defrost_on = (atoi(val) != 0);
    else if (strcmp(key, "rear_defrost") == 0) st->rear_defrost_on = (atoi(val) != 0);
    else if (strcmp(key, "recirc") == 0) st->recirc_on = (atoi(val) != 0);
    else if (strcmp(key, "auto_climate") == 0) { st->auto_on = (atoi(val) != 0); if (st->auto_on) st->hvac_on = 1; }
    else if (strcmp(key, "ac") == 0) { st->ac_on = (atoi(val) != 0); if (st->ac_on) st->hvac_on = 1; }
    else if (strcmp(key, "aircare") == 0) st->aircare_on = (atoi(val) != 0);

    if (st->mock_mode) {
        printf("[CAR_MOCK] /ac?k=%s&v=%s -> OK\n", key, val);
        return 0;
    }

    char path[128], reply[512];
    reply[0] = '\0';
    snprintf(path, sizeof(path), "/ac?k=%s&v=%s", key, val);
    int rc = http_req_local(st->backend_port, "GET", path, NULL, reply, sizeof(reply));
    printf("[CAR] GET %s -> rc=%d reply=%s\n", path, rc, reply);
    if (rc != 0 || ac_reply_is_error(reply)) {
        *st = prev;
        return -1;
    }
    return 0;
}

int car_bridge_set_ext(car_state_t *st, const char *key, const char *val) {
    car_state_t prev = *st;
    /* 乐观更新扩展缓存（若后端诚实拒绝则回滚） */
    if (strcmp(key, "ambient_on") == 0) {
        st->ambient_on = (atoi(val) != 0);
        if (st->ambient_on && st->ambient_brightness <= 0) st->ambient_brightness = 70;
    } else if (strcmp(key, "ambient_brightness") == 0) {
        int b = atoi(val);
        if (b < 0) b = 0;
        if (b > 100) b = 100;
        st->ambient_brightness = b;
        st->ambient_on = (b > 0);
    } else if (strcmp(key, "ambient_hs") == 0) {
        const char *cm = strchr(val, ',');
        if (cm) {
            st->ambient_hue = strtod(val, NULL);
            st->ambient_sat = strtod(cm + 1, NULL);
            st->ambient_on = 1;
        }
    } else if (strcmp(key, "ambient_hue") == 0) {
        st->ambient_hue = strtod(val, NULL);
        st->ambient_on = 1;
    } else if (strcmp(key, "ambient_sat") == 0) {
        st->ambient_sat = strtod(val, NULL);
        st->ambient_on = 1;
    } else if (strcmp(key, "drv_massage") == 0) {
        st->drv_massage_on = (atoi(val) != 0);
    } else if (strcmp(key, "psg_massage") == 0) {
        st->psg_massage_on = (atoi(val) != 0);
    } else if (strcmp(key, "drive_mode") == 0) {
        snprintf(st->drive_mode, sizeof(st->drive_mode), "%s", val);
    } else if (strcmp(key, "suspension_lift") == 0) {
        st->suspension_lift_on = (atoi(val) != 0);
    } else if (strcmp(key, "suspension_loading") == 0) {
        st->suspension_loading_on = (atoi(val) != 0);
    } else if (strcmp(key, "start_stop_off") == 0) {
        st->start_stop_off = (atoi(val) != 0);
    } else if (strcmp(key, "hud_on") == 0) {
        st->hud_on = (atoi(val) != 0);
    } else if (strcmp(key, "hud_snow") == 0) {
        st->hud_snow_mode = (atoi(val) != 0);
    }

    if (st->mock_mode) {
        printf("[CAR_MOCK] POST /ext k=%s v=%s -> OK\n", key, val);
        return 0;
    }

    char payload[256], reply[512];
    reply[0] = '\0';
    snprintf(payload, sizeof(payload), "{\"k\":\"%s\",\"v\":\"%s\"}", key, val);
    int rc = http_req_local(st->backend_port, "POST", "/ext", payload, reply, sizeof(reply));
    printf("[CAR] POST /ext %s -> rc=%d reply=%s\n", payload, rc, reply);
    if (rc != 0 || strstr(reply, "\"ok\":false") != NULL) {
        *st = prev;
        return -1;
    }
    return 0;
}
