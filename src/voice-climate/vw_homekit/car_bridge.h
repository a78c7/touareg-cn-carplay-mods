/* SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0 */
/*
 * car_bridge.h - 本机 127.0.0.1:6001 (VWVoiceClimate.jar v2.0) 全车控车与遥测状态桥接
 */
#ifndef VW_CAR_BRIDGE_H
#define VW_CAR_BRIDGE_H

#include <stdint.h>

typedef struct {
    int mock_mode;
    uint16_t backend_port;
    int ready;
    int view_opts_ready;
    int ext_view_opts_ready;

    /* 硬件配置自动探测结果（原厂空调/座椅 ViewOptions） */
    int has_row2;
    int has_drv_seat_heat;
    int has_psg_seat_heat;
    int has_drv_seat_vent;
    int has_psg_seat_vent;
    int has_swh;
    int has_aircare;
    int fan_max_steps;

    /* v2.1 硬件选装自适应探测结果（原厂各扩展模块 ViewOptions 与遥测有效性） */
    int has_ambient;
    int has_drv_massage;
    int has_psg_massage;
    int has_drive_mode;
    int has_eco_mode;
    int has_comfort_mode;
    int has_normal_mode;
    int has_sport_mode;
    int has_offroad_mode;
    int has_snow_mode;
    int has_individual_mode;
    int has_air_suspension;
    int has_start_stop;
    int has_hud;
    int has_hud_snow;
    int has_dynaudio;
    int has_boot;
    int has_cabin_sensor;
    int has_outside_sensor;
    int has_oil_sensor;
    int has_fuel_sensor;
    int has_parked_sensor;

    /* 空调/座椅实时状态缓存 */
    int hvac_on;
    int row2_on;
    int ac_on;          /* 独立 A/C 压缩机制冷开关（与 hvac_on 解耦） */
    double drv_temp_c;
    double psg_temp_c;
    double rear_temp_c;
    int fan_level;
    int fan_auto;
    int drv_seat_heat;  /* 0..3 */
    int psg_seat_heat;  /* 0..3 */
    int drv_seat_vent;  /* 0..3 */
    int psg_seat_vent;  /* 0..3 */
    int swh_level;      /* 0..3 */
    int defrost_on;
    int rear_defrost_on;
    int recirc_on;
    int auto_on;
    int aircare_on;

    /* v2.0 全车扩展状态（氛围灯 / 按摩 / 驾驶模式 / 空悬 / 自动启停 / HUD / 传感器） */
    int ambient_on;
    int ambient_brightness; /* 0..100 */
    double ambient_hue;     /* 0..360 */
    double ambient_sat;     /* 0..100 */
    int drv_massage_on;
    int psg_massage_on;
    char drive_mode[24];    /* eco/comfort/normal/sport/offroad/snow/individual */
    int suspension_lift_on;
    int suspension_loading_on;
    int start_stop_off;
    int hud_on;
    int hud_snow_mode;

    /* 全车传感器状态 */
    double cabin_temp_c;
    double outside_temp_c;
    double oil_temp_c;
    int fuel_pct;           /* 0..100 */
    int parked;             /* 1 = P挡且车速为0 */
} car_state_t;

void car_bridge_init(car_state_t *st, int mock_mode, uint16_t backend_port);

/* 从 127.0.0.1:6001/caps 同步车机实时状态与全车扩展/传感器状态 */
int car_bridge_refresh(car_state_t *st);

/* 调用 127.0.0.1:6001/ac?k=<key>&v=<val> 执行空调/座椅控制 */
int car_bridge_set(car_state_t *st, const char *key, const char *val);

/* 调用 127.0.0.1:6001/ext (POST JSON) 执行全车扩展控制（氛围灯/按摩/驾驶模式/空悬/启停/HUD） */
int car_bridge_set_ext(car_state_t *st, const char *key, const char *val);

#endif /* VW_CAR_BRIDGE_H */
