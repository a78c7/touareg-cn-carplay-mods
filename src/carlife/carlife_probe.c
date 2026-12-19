/*
 * carlife_probe.c — 途锐 CR7 (MH2p / QNX 6.6 ARMv7) 原厂 /carlife/carlife
 *                   LD_PRELOAD 增强探针 v4.0-zcopy（含「零二次硬解」仪表同屏）
 *
 * 一、完整继承阶段一正式版核心能力：
 *   1. 原生点对点满屏（1664x736@20fps，16px 宏块对齐，0x00018052 + settleReinit）。
 *   2. 真帧率控制（0x0001800C / /tmp/carlife_fps_req）+ 实时视频/码率/触控遥测。
 *   3. 2016 原厂 SDK 防崩护盾（Hook CConnectManager::readCmdData）+ 0x00010030 wire 解析。
 *   4. 挡风玻璃 HUD 导航（0x18043 -> 0x10044 -> 0x18045，74 项转向码 -> /tmp/cluster_cp.state）。
 *   5. 触控坐标默认直通 + 屏蔽原厂仪表「导航已在移动设备上激活」弹窗。
 *   6. 防蓝牙抢焦点开关 bt_audio_lock（默认关闭，保护 VW BT 同时保留 USB PCM 播报）。
 *
 * 二、新增阶段二「零二次硬解（Zero-Double-Decode）」纯硬件 VIC 仪表同屏（默认关闭）：
 *   1. 零额外 NVDEC、零 SHM 拷流、零 GLES/EGL/QuickJS：
 *      直接在 /carlife/carlife 进程内 Hook QNX Screen 建窗与送显链路，捕获原厂
 *      screen_context_t 与中控窗口；在每次 orig_screen_post_window() 放行（确保中控
 *      0 延迟）后，直接将原厂已硬解并 SurfaceLock/Unlock 完毕的现成 YV12 screen_buffer_t
 *      交给 Tegra K1 硬件 2D 引擎 screen_blit，一步完成 YV12->RGBX8888 + 偶数裁切去 Dock
 *      （126,38,1538,512 -> 1920x639，支持 full/自定义）+ 贴到同上下文仪表 Window 58
 *      三缓冲并送显，同时通知 VWClusterNav_v6.jar 切 [58, 33]。
 *   2. 安全与互锁红线：
 *      - 默认关闭，零闪存热测：/tmp/carlife_mirror_on（支持 always / nav_only）、
 *        /tmp/carlife_mirror_off（最高优秒关并立即恢复原厂 [33]）；
 *      - 绝不触碰 /cluster_h264_shm；只读检测 CarPlay 活跃或 /tmp/vwcn_user_native 时
 *        自动让出 Window 58、零开销旁路（让位 CarPlay 时绝不发 unhold）；
 *      - 连续失败 >= 3 次打印源缓冲 format/usage/size/stride/ptr 与 errno 并自动熔断，
 *        写入 /tmp/carlife_mirror_fused 并恢复原厂 [33]，绝不连累中控 CarLife；
 *      - 支持 /tmp/carlife_mirror_fps 热调限帧与触控避让、/tmp/carlife_mirror_crop 热切裁切；
 *      - 每 5 秒输出中控帧率、仪表送显帧率、screen_blit 平均/最大微秒耗时与触控避让状态；
 *      - 扩展抗 SIGKILL 独立守护子进程（SPAWN_SETSID | SPAWN_NOZOMBIE），拔线 1 秒内同时
 *        清理 HUD 与恢复原厂仪表 [33]。
 *
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/mman.h>
#ifdef __QNXNTO__
#include <spawn.h>
#include <screen/screen.h>
#endif
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifdef __QNXNTO__
#include "aeabi_shim.h"
#endif

#ifndef TOUAREG_VERSION
#define TOUAREG_VERSION "v25.4.3"
#endif

#define EXPORT __attribute__((visibility("default")))

/* ---- QNX Screen 兼容性兜底与主机单测桩声明 ---- */
#ifdef __QNXNTO__
#ifndef SCREEN_FORMAT_YV12
#define SCREEN_FORMAT_YV12 13
#endif
#ifndef SCREEN_PROPERTY_RENDER_BUFFER_COUNT
#define SCREEN_PROPERTY_RENDER_BUFFER_COUNT 53
#endif
#ifndef SCREEN_PROPERTY_COLOR
#define SCREEN_PROPERTY_COLOR 93
#endif
#ifndef SCREEN_PROPERTY_CONTEXT
#define SCREEN_PROPERTY_CONTEXT 95
#endif
#else /* HOST_PROBE_TEST 或非 QNX 主机测试环境 */
typedef struct _screen_context *screen_context_t;
typedef struct _screen_window  *screen_window_t;
typedef struct _screen_buffer  *screen_buffer_t;

#define SCREEN_APPLICATION_CONTEXT          0
#define SCREEN_WAIT_IDLE                    (1 << 0)
#define SCREEN_PROPERTY_BUFFER_SIZE         5
#define SCREEN_PROPERTY_FORMAT              14
#define SCREEN_PROPERTY_ID_STRING           20
#define SCREEN_PROPERTY_POINTER             34
#define SCREEN_PROPERTY_RENDER_BUFFERS      37
#define SCREEN_PROPERTY_SIZE                40
#define SCREEN_PROPERTY_SOURCE_SIZE         42
#define SCREEN_PROPERTY_STRIDE              44
#define SCREEN_PROPERTY_TRANSPARENCY        46
#define SCREEN_PROPERTY_USAGE               48
#define SCREEN_PROPERTY_VISIBLE             51
#define SCREEN_PROPERTY_RENDER_BUFFER_COUNT 53
#define SCREEN_PROPERTY_COLOR               93
#define SCREEN_PROPERTY_CONTEXT             95

#define SCREEN_FORMAT_RGBA8888              8
#define SCREEN_FORMAT_RGBX8888              9
#define SCREEN_FORMAT_YV12                  13

#define SCREEN_USAGE_READ                   (1 << 1)
#define SCREEN_USAGE_WRITE                  (1 << 2)
#define SCREEN_USAGE_NATIVE                 (1 << 3)
#define SCREEN_USAGE_OPENGL_ES2             (1 << 5)
#define SCREEN_USAGE_VIDEO                  (1 << 7)
#define SCREEN_USAGE_OVERLAY                (1 << 10)

#define SCREEN_TRANSPARENCY_NONE            4

#define SCREEN_BLIT_END                     0
#define SCREEN_BLIT_SOURCE_X                1
#define SCREEN_BLIT_SOURCE_Y                2
#define SCREEN_BLIT_SOURCE_WIDTH            3
#define SCREEN_BLIT_SOURCE_HEIGHT           4
#define SCREEN_BLIT_DESTINATION_X           5
#define SCREEN_BLIT_DESTINATION_Y           6
#define SCREEN_BLIT_DESTINATION_WIDTH       7
#define SCREEN_BLIT_DESTINATION_HEIGHT      8
#define SCREEN_BLIT_SCALE_QUALITY           11
#define SCREEN_BLIT_COLOR                   12
#define SCREEN_QUALITY_NORMAL               0
#define SCREEN_QUALITY_FASTEST              1
#endif /* __QNXNTO__ */

/* ---- 路径与热调开关（支持 HOST_PROBE_TEST 覆写以便本机单元测试）---- */
#ifndef MOD_DIR
#define MOD_DIR                 "/mnt/app/eso/bin/apps/carlife_mod"
#endif
#ifndef DISABLE_PERM
#define DISABLE_PERM            MOD_DIR "/disable"
#endif
#ifndef DISABLE_TMP
#define DISABLE_TMP             "/tmp/carlife_probe_off"
#endif
#ifndef RES_CONF_PERM
#define RES_CONF_PERM           MOD_DIR "/res.conf"
#endif
#ifndef RES_CONF_TMP
#define RES_CONF_TMP            "/tmp/carlife_res.conf"
#endif
#ifndef FORCE_TOUCH_SCALE_TMP
#define FORCE_TOUCH_SCALE_TMP   "/tmp/carlife_force_touch_scale"
#endif
#ifndef HUD_OFF_TMP
#define HUD_OFF_TMP             "/tmp/carlife_hud_off"
#endif
#ifndef ALLOW_NAVI_POPUP_TMP
#define ALLOW_NAVI_POPUP_TMP    "/tmp/carlife_allow_navi_popup"
#endif
#ifndef NO_RES_PASSTHROUGH_TMP
#define NO_RES_PASSTHROUGH_TMP  "/tmp/carlife_no_res_passthrough"
#endif
#ifndef NO_REINIT_TMP
#define NO_REINIT_TMP           "/tmp/carlife_no_reinit"
#endif
#ifndef FPS_REQ_TMP
#define FPS_REQ_TMP             "/tmp/carlife_fps_req"
#endif
#ifndef BT_LOCK_PERM
#define BT_LOCK_PERM            MOD_DIR "/bt_audio_lock"
#endif
#ifndef BT_LOCK_TMP
#define BT_LOCK_TMP             "/tmp/carlife_bt_audio_lock"
#endif
#ifndef SKIN3_INFO_PATH
#define SKIN3_INFO_PATH         "/mnt/app/eso/hmi/lsd/Resources/skin3/info.txt"
#endif
#ifndef STATE_PATH
#define STATE_PATH              "/tmp/cluster_cp.state"
#endif
#ifndef MEDIA_STATE_PATH
#define MEDIA_STATE_PATH        "/tmp/carlife_media.state"
#endif
#ifndef LOG_PATH
#define LOG_PATH                "/tmp/carlife_probe.log"
#endif
#define LOG_MAX_BYTES           (256u * 1024u)

/* ---- 阶段二零二次硬解仪表镜像开关与互锁路径 ---- */
#ifndef MIRROR_ON_PERM
#define MIRROR_ON_PERM          MOD_DIR "/mirror_on"
#endif
#ifndef MIRROR_ON_TMP
#define MIRROR_ON_TMP           "/tmp/carlife_mirror_on"
#endif
#ifndef MIRROR_OFF_TMP
#define MIRROR_OFF_TMP          "/tmp/carlife_mirror_off"
#endif
#ifndef MIRROR_FUSED_TMP
#define MIRROR_FUSED_TMP        "/tmp/carlife_mirror_fused"
#endif
#ifndef MIRROR_CROP_PERM
#define MIRROR_CROP_PERM        MOD_DIR "/mirror_crop"
#endif
#ifndef MIRROR_CROP_TMP
#define MIRROR_CROP_TMP         "/tmp/carlife_mirror_crop"
#endif
#ifndef MIRROR_FPS_TMP
#define MIRROR_FPS_TMP          "/tmp/carlife_mirror_fps"
#endif
#ifndef MIRROR_USAGE_FIX_TMP
#define MIRROR_USAGE_FIX_TMP    "/tmp/carlife_mirror_usage_fix"
#endif
#ifndef MIRROR_PREBLIT_TMP
#define MIRROR_PREBLIT_TMP      "/tmp/carlife_mirror_preblit"
#endif
#ifndef IFRAME_IV_TMP
#define IFRAME_IV_TMP           "/tmp/carlife_iframe_iv"
#endif
#ifndef MIRROR_ACTIVE_TMP
#define MIRROR_ACTIVE_TMP       "/tmp/carlife_mirror_active"
#endif
#ifndef VWCN_REBIND_PATH
#define VWCN_REBIND_PATH        "/tmp/vwcn_rebind"
#endif
#ifndef VWCN_USER_NATIVE_PATH
#define VWCN_USER_NATIVE_PATH   "/tmp/vwcn_user_native"
#endif
#ifndef CARPLAY_SHM_NAME
#define CARPLAY_SHM_NAME        "/cluster_h264_shm"
#endif
#define CARPLAY_SHM_MAGIC       0x48323634u /* "H264" */

/* 途锐 12 寸全液晶仪表 Window 58 固定逻辑分辨率与四缓冲数（4 缓冲在 30fps 下环深 133ms，覆盖主屏整分 70~100ms WFD 阻塞窗防单帧黑闪） */
#define CLUSTER_OUT_W           1920
#define CLUSTER_OUT_H           639
#define CLUSTER_DISP_ID         58
#define MIRROR_POST_BUFFERS     4
#define MIRROR_MAX_RENDER_BUFS  16
#define MIRROR_FUSE_ERR_THRESH  3
#define CARPLAY_TEARDOWN_CD_MS  4500ULL

/* CarLife 控制通道消息号（大端 8B 帧头: [len_hi, len_lo, 0, 0, type_b3..b0]） */
#define MSG_CMD_VIDEO_ENCODER_FRAME_RATE_CHANGE 0x0001800Cu
#define MSG_CMD_CARLIFE_DATA_SUBSCRIBE          0x00018043u
#define MSG_CMD_CARLIFE_DATA_SUBSCRIBE_START    0x00018045u
#define MSG_CMD_HU_FEATURE_CONFIG_RESPONSE      0x00018052u
#define MSG_CMD_NAVI_NEXT_TURN_INFO             0x00010030u

/* ---- DWARF / CommonUtil.h 核实的结构体布局 ---- */

typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t frameRate;
} cl_video_enc_t;

typedef struct {
    uint32_t frameRate;
} cl_fps_change_t;

typedef struct {
    uint32_t sampleRate;
    uint32_t channelConfig;
    uint32_t sampleFormat;
} cl_audio_init_t;

typedef struct {
    uint32_t action;
    uint32_t x;
    uint32_t y;
} cl_touch_action_t;

typedef struct {
    uint32_t x;
    uint32_t y;
} cl_touch_pt_t;

/* QNX libcpp-ne.so.5 Dinkumware std::string 真实内存布局 (24B) */
typedef struct {
    union {
        char buf[16];
        const char *ptr;
    } bx;
    uint32_t mysize; /* +0x10 */
    uint32_t myres;  /* +0x14: <= 15 为 SSO 内联 buf, > 15 为堆指针 ptr */
} qnx_dinkum_string_t;

typedef struct cl_feature_config {
    qnx_dinkum_string_t key;
    uint32_t value;
    struct cl_feature_config *pNext;
} cl_feature_config_t;

typedef struct {
    uint32_t cnt;
    cl_feature_config_t *pFeatureConfig;
} cl_feature_config_list_t;

typedef struct cl_mod_status {
    uint32_t moduleID;
    uint32_t statusID;
    struct cl_mod_status *next;
} cl_mod_status_t;

typedef struct {
    uint32_t cnt;
    cl_mod_status_t *moduleStatus;
} cl_mod_status_list_t;

typedef struct cl_sub_info {
    uint32_t moduleID;
    uint8_t supportFlag;
    uint8_t pad[3];
    uint32_t frequency;
    struct cl_sub_info *pNext;
} cl_sub_info_t;

typedef struct {
    uint32_t cnt;
    cl_sub_info_t *pMobileCarLifeInfo;
} cl_sub_info_list_t;

typedef struct {
    uint32_t action;
    uint32_t nextTurn;
    qnx_dinkum_string_t roadName;
    uint32_t totalDistance;
    uint32_t remainDistance;
    uint32_t time;
} cl_navi_turn_t;

typedef struct {
    uint32_t action;
    uint32_t assistantType;
    uint32_t trafficSignType;
    uint32_t totalDistance;
    uint32_t remainDistance;
    uint32_t cameraSpeed;
} cl_navi_assist_t;

typedef struct {
    char source[256];
    char song[128];
    char artist[128];
    char album[128];
    char albumArt[128];
    uint32_t duration;
    uint32_t playlistNum;
    char songId[128];
    uint32_t mode;
} cl_media_info_t;

/* CarPlay 最小只读头部视图（仅用于检测 CarPlay 仪表通道是否活跃，绝不写入） */
typedef struct {
    volatile uint32_t magic;
    volatile uint32_t write_pos;
    volatile uint32_t total_bytes;
    volatile uint32_t flags;
} carplay_shm_head_t;

/* ---- 仪表镜像配置与算法类型 ---- */

typedef enum {
    MIRROR_MODE_OFF      = 0, /* 默认关闭 */
    MIRROR_MODE_NAV_ONLY = 1, /* 仅百度导航激活时上仪表 */
    MIRROR_MODE_ALWAYS   = 2  /* 连上 CarLife 即上仪表 */
} mirror_mode_t;

#define MIRROR_CROP_CENTER        0 /* 默认定案：整屏零裁切、对齐 CarPlay 黄金侧翼 (x=300..1620) 与顶栏下沿 (y=154) -> (300,154,1320,485) */
#define MIRROR_CROP_CENTER_FIT    1 /* 严守原比例居中零裁切 (0,0,1664,736 -> 412,154,1096,485) */
#define MIRROR_CROP_CENTER_NODOCK 2 /* 居中去左侧 Dock 且零上下裁切 (126,0,1538,736 -> 452,154,1016,485) */
#define MIRROR_CROP_CENTER_BOX    3 /* 居中去 Dock 大框（保顶边 sy=0，126,0,1538,664 -> 398,154,1124,485） */
#define MIRROR_CROP_CENTER_WIDE   4 /* 居中去 Dock 加宽框（保顶边 sy=0，126,0,1538,612 -> 350,154,1220,485） */
#define MIRROR_CROP_WIDE          5 /* 全宽去 Dock 铺满 1920x639（126,38,1538,512 -> 0,0,1920,639） */
#define MIRROR_CROP_FULL          6 /* 全宽含 Dock 铺满 1920x639（0,8,1664,554 -> 0,0,1920,639） */
#define MIRROR_CROP_CUSTOM        7 /* 自定义源框（及可选 ->目标框） */

typedef struct {
    int x;
    int y;
    int w;
    int h;
} mirror_rect_t;

typedef struct {
    mirror_mode_t mode;
    int crop_mode;
    int crop_x;
    int crop_y;
    int crop_w;
    int crop_h;
    int has_custom_dst;
    int dst_x;
    int dst_y;
    int dst_w;
    int dst_h;
    int max_fps;       /* 0 = 跟随中控原帧率（默认 20fps），1..60 = 限帧 */
    int touch_fps;     /* 0 = 触控不降频，1..60 = 触控避让限帧 */
    int touch_hold_ms; /* 默认 500ms */
    int preblit;       /* 0 = 默认先放行中控 post 再 blit；1 = 兜底诊断预 blit */
} mirror_conf_t;

typedef struct {
    uint32_t last_total;
    uint32_t last_hb;
    uint64_t last_change_ms;
    uint64_t last_active_ms;
    int      initialized;
    int      was_active;
} mirror_cp_watch_t;

/* ---- 全局状态 ---- */

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_cmd_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_screen_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_rebind_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_reaper_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_nav_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_state_lock = PTHREAD_MUTEX_INITIALIZER;

static volatile uint32_t g_win_w = 1673u;
static volatile uint32_t g_win_h = 748u;
static volatile uint32_t g_req_w = 1664u;
static volatile uint32_t g_req_h = 736u;
static volatile uint32_t g_req_fps = 20u;
/* Known aftermarket view. Keep the phone and host display negotiation intact. */
static int g_keep_view;
static volatile uint32_t g_enc_w = 0u;
static volatile uint32_t g_enc_h = 0u;
static volatile uint32_t g_enc_fps = 0u;

static volatile int g_inited = 0;
static int g_we_own_state = 0;
static int g_nav_active = 0;
static uint64_t g_last_navi_ms = 0;
static uint64_t g_last_touch_ms = 0;
static volatile int g_feat_sent_passthrough = 0;
static volatile int g_worker_started = 0;
static volatile int g_session_gen = 0;
static volatile int g_sub_done_received = 0;
static volatile uint32_t g_sub_supported_mask = 0x1u; /* 默认只订 module 0 (NaviNextTurnInfo) */
static volatile int g_reinit_done = 0;
static volatile int g_reaper_spawned = 0;

/* is_disabled() 1 秒单调缓存（由 g_state_lock 保护） */
static int g_disabled_cache = -1;
static uint64_t g_disabled_last_ms = 0;

/* readCmdData 防崩护盾状态（仅由单线程 cmdReceiveThread 访问） */
static uint32_t g_pass_body_rem = 0;
static uint32_t g_shield_log_cnt = 0;
static uint8_t  g_cmd_scratch[40960];

static volatile uint32_t g_touch_log_cnt = 0;
static volatile uint32_t g_navi_log_cnt = 0;
static volatile uint32_t g_assist_log_cnt = 0;
static volatile uint32_t g_video_pkt_cnt = 0;

/* 实时视频/触控采样计数器 */
static volatile uint32_t g_stat_pkts = 0;
static volatile uint32_t g_stat_frames = 0;
static volatile uint32_t g_stat_idrs = 0;
static volatile uint32_t g_stat_bytes = 0;
static volatile uint32_t g_stat_max_pkt = 0;
static volatile uint32_t g_stat_moves = 0;
static uint64_t g_stat_last_ms = 0;

static void (*g_orig_enc_done_cb)(cl_video_enc_t *) = NULL;
static void (*g_orig_fps_done_cb)(cl_fps_change_t *) = NULL;
static void (*g_orig_navi_cb)(cl_navi_turn_t *) = NULL;
static void (*g_orig_media_cb)(cl_media_info_t *) = NULL;
static void (*g_orig_mod_status_cb)(cl_mod_status_list_t *) = NULL;
static void (*g_orig_video_cb)(unsigned char *, unsigned int) = NULL;
static void (*g_orig_media_init_cb)(cl_audio_init_t *) = NULL;
static void (*g_orig_media_resume_cb)(void) = NULL;
static void *g_carlife_lib_self = NULL;

typedef int (*fn_enc_init_t)(void *, cl_video_enc_t *);
typedef void *(*fn_get_inst_t)(void);
typedef int (*fn_rw_cmd_t)(void *, unsigned char *, unsigned int);
typedef void (*fn_reg_sub_done_t)(void *, void (*)(cl_sub_info_list_t *));
typedef void (*fn_reg_assist_t)(void *, void (*)(cl_navi_assist_t *));
typedef void (*fn_reg_fps_done_t)(void *, void (*)(cl_fps_change_t *));

static fn_enc_init_t g_real_enc_init = NULL;

/* ---- QNX Screen 真实函数指针（彻底隔离 Hook 导出与内部调用，杜绝递归）---- */
typedef int (*fn_scr_create_ctx_t)(screen_context_t *, int);
typedef int (*fn_scr_destroy_ctx_t)(screen_context_t);
typedef int (*fn_scr_create_win_t)(screen_window_t *, screen_context_t);
typedef int (*fn_scr_create_win_type_t)(screen_window_t *, screen_context_t, int);
typedef int (*fn_scr_destroy_win_t)(screen_window_t);
typedef int (*fn_scr_set_win_iv_t)(screen_window_t, int, const int *);
typedef int (*fn_scr_set_win_cv_t)(screen_window_t, int, int, const char *);
typedef int (*fn_scr_get_win_iv_t)(screen_window_t, int, int *);
typedef int (*fn_scr_get_win_pv_t)(screen_window_t, int, void **);
typedef int (*fn_scr_create_win_bufs_t)(screen_window_t, int);
typedef int (*fn_scr_post_win_t)(screen_window_t, screen_buffer_t, int, const int *, int);
typedef int (*fn_scr_get_buf_iv_t)(screen_buffer_t, int, int *);
typedef int (*fn_scr_get_buf_pv_t)(screen_buffer_t, int, void **);
typedef int (*fn_scr_blit_t)(screen_context_t, screen_buffer_t, screen_buffer_t, const int *);
typedef int (*fn_scr_fill_t)(screen_context_t, screen_buffer_t, const int *);
typedef int (*fn_scr_flush_t)(screen_context_t, int);

typedef struct {
    fn_scr_create_ctx_t      create_context;
    fn_scr_destroy_ctx_t     destroy_context;
    fn_scr_create_win_t      create_window;
    fn_scr_create_win_type_t create_window_type;
    fn_scr_destroy_win_t     destroy_window;
    fn_scr_set_win_iv_t      set_window_iv;
    fn_scr_set_win_cv_t      set_window_cv;
    fn_scr_get_win_iv_t      get_window_iv;
    fn_scr_get_win_pv_t      get_window_pv;
    fn_scr_create_win_bufs_t create_window_buffers;
    fn_scr_post_win_t        post_window;
    fn_scr_get_buf_iv_t      get_buffer_iv;
    fn_scr_get_buf_pv_t      get_buffer_pv;
    fn_scr_blit_t            blit;
    fn_scr_fill_t            fill;
    fn_scr_flush_t           flush_blits;
    fn_scr_flush_t           flush_context;
    int                      resolved;
} scr_real_api_t;

static scr_real_api_t g_scr;

/* ---- 零二次硬解仪表镜像全局状态（由 g_screen_lock 保护画面/句柄字段）---- */
typedef struct {
    screen_context_t    oem_ctx;
    screen_window_t     oem_win;
    screen_window_t     video_win;           /* 锁定的真实视频主窗口，隔离辅助/UI窗口 */
    int                 oem_fmt;
    int                 oem_usage;
    int                 oem_win_w;
    int                 oem_win_h;
    int                 oem_src_w;
    int                 oem_src_h;

    screen_window_t     win58;
    screen_buffer_t     post_bufs[MIRROR_MAX_RENDER_BUFS];
    int                 post_buf_count;
    int                 post_buf_idx;
    screen_buffer_t     last_posted_buf;
    mirror_rect_t       last_dst_rect;       /* 目标框变动时按后台缓冲逐块清黑，零黑闪杜绝旧画残影 */
    int                 has_last_dst_rect;
    uint32_t            clear_buf_mask;

    volatile int        rebound_active;      /* 1 = 已向 vwcn_rebind 发送 hold58,33 */
    volatile int        need_teardown;       /* 非渲染线程请求渲染线程安全销毁 win58 */
    volatile int        shutting_down;       /* 进程退出中 */
    volatile int        fused;               /* 连续错误 >= 3 次触发熔断 */
    int                 fused_file_created;  /* 1 = 熔断标记已写盘，删掉该文件可热复位 */
    volatile int        preblit_cached;      /* MIRROR_PREBLIT_TMP 500ms 缓存 */
    int                 consec_err;
    int                 logged_first_ok;
    int                 logged_yield_reason; /* 避免让位原因重复刷屏 */

    /* 配置与互锁缓存（按 500ms 刷新） */
    mirror_conf_t       conf;
    uint64_t            last_conf_ms;
    int                 cached_user_native;
    int                 cached_carplay_active;
    uint64_t            last_cp_attach_ms;
    const carplay_shm_head_t *cp_shm;
    int                 cp_shm_mapped;
    mirror_cp_watch_t   cp_watch;

    /* 限帧与 5 秒微秒遥测 */
    uint64_t            last_mirror_post_ms;
    int                 prev_touch_yield;
    uint64_t            stat_window_ms;
    uint32_t            stat_center_frames;
    uint32_t            stat_mirror_frames;
    uint32_t            stat_skip_frames;
    uint32_t            stat_err_frames;
    uint32_t            stat_blit_cnt;
    uint64_t            stat_blit_sum_us;
    uint32_t            stat_blit_max_us;
    int                 stat_last_touch_active;
    int                 stat_last_touch_yield;
    uint32_t            rebind_seq;
} zcopy_mirror_t;

static zcopy_mirror_t g_mirror;

/* ---- 时间与日志工具 ---- */

static uint64_t mono_ms(void) {
    struct timespec ts;
    memset(&ts, 0, sizeof(ts));
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000UL);
}

static uint64_t mono_us(void) {
    struct timespec ts;
    memset(&ts, 0, sizeof(ts));
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000UL);
}

static int file_exists(const char *p) {
    struct stat st;
    return stat(p, &st) == 0;
}

static int is_disabled(void) {
    uint64_t now = mono_ms();
    pthread_mutex_lock(&g_state_lock);
    int cached = g_disabled_cache;
    uint64_t last = g_disabled_last_ms;
    if (cached >= 0 && now < last + 1000ULL) {
        pthread_mutex_unlock(&g_state_lock);
        return cached;
    }
    pthread_mutex_unlock(&g_state_lock);

    int d = (file_exists(DISABLE_PERM) || file_exists(DISABLE_TMP)) ? 1 : 0;
    pthread_mutex_lock(&g_state_lock);
    g_disabled_last_ms = now;
    g_disabled_cache = d;
    pthread_mutex_unlock(&g_state_lock);
    return d;
}

static void set_last_touch_ms(uint64_t now) {
    pthread_mutex_lock(&g_state_lock);
    g_last_touch_ms = now;
    pthread_mutex_unlock(&g_state_lock);
}

static uint64_t get_last_touch_ms(void) {
    pthread_mutex_lock(&g_state_lock);
    uint64_t v = g_last_touch_ms;
    pthread_mutex_unlock(&g_state_lock);
    return v;
}

static void mirror_strerror(int err, char *out, size_t cap) {
    if (!out || cap == 0u) return;
    out[0] = '\0';
#if defined(__GLIBC__) && defined(_GNU_SOURCE)
    const char *p = strerror_r(err, out, cap);
    if (p && p != out) snprintf(out, cap, "%s", p);
#else
    if (strerror_r(err, out, cap) != 0) snprintf(out, cap, "errno=%d", err);
#endif
    if (out[0] == '\0') snprintf(out, cap, "errno=%d", err);
}

static int is_bt_audio_locked(void) {
    return !g_keep_view && (file_exists(BT_LOCK_PERM) || file_exists(BT_LOCK_TMP));
}

static void plog(const char *fmt, ...) {
    char buf[640];
    struct timespec ts;
    memset(&ts, 0, sizeof(ts));
    clock_gettime(CLOCK_MONOTONIC, &ts);
    int n = snprintf(buf, sizeof(buf), "[%lu.%03lu] ",
                     (unsigned long)ts.tv_sec, (unsigned long)(ts.tv_nsec / 1000000UL));
    if (n < 0) n = 0;
    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(buf + n, sizeof(buf) - (size_t)n - 2u, fmt, ap);
    va_end(ap);
    if (m > 0) n += m;
    if ((size_t)n >= sizeof(buf) - 2u) n = (int)sizeof(buf) - 2;
    buf[n++] = '\n';
    buf[n] = '\0';

    pthread_mutex_lock(&g_log_lock);
    struct stat st;
    int flags = O_WRONLY | O_CREAT | O_APPEND;
    /* QNX /tmp 位于 /dev/shmem RAMFS：满 256 KB 原地 O_TRUNC 滚动截断，绝不调用 rename() */
    if (stat(LOG_PATH, &st) == 0 && st.st_size >= (off_t)LOG_MAX_BYTES) {
        flags = O_WRONLY | O_CREAT | O_TRUNC;
    }
    int fd = open(LOG_PATH, flags, 0666);
    if (fd >= 0) {
        fchmod(fd, 0666);
        if (write(fd, buf, (size_t)n) < 0) {}
        close(fd);
    }
    pthread_mutex_unlock(&g_log_lock);
}

static void sanitize_str(char *dst, size_t cap, const char *src, size_t max_in) {
    if (!dst || cap == 0) return;
    dst[0] = '\0';
    if (!src) return;
    size_t o = 0;
    for (size_t i = 0; i < max_in && src[i] != '\0' && o + 1 < cap; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '\r' || c == '\n' || c == '\t') {
            dst[o++] = ' ';
        } else if (c >= 0x20u) {
            dst[o++] = (char)c;
        }
    }
    dst[o] = '\0';
}

static void read_dinkum_string(const qnx_dinkum_string_t *s, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!s) return;
    uint32_t sz = s->mysize;
    if (sz == 0 || sz > 4096u) return;
    const char *raw = (s->myres <= 15u) ? s->bx.buf : s->bx.ptr;
    if (!raw) return;
    size_t lim = sz;
    if (s->myres <= 15u && lim > 15u) lim = 15u;
    if (lim > cap - 1u) lim = cap - 1u;
    sanitize_str(out, cap, raw, lim);
}

static void load_skin_win_size(void) {
    FILE *f = fopen(SKIN3_INFO_PATH, "r");
    if (!f) return;
    char line[256];
    uint32_t w = 0, h = 0;
    while (fgets(line, sizeof(line), f)) {
        unsigned v = 0;
        if (sscanf(line, "Layout.CarLife.Canvas_Dimension.width=%u", &v) == 1 && v >= 320 && v <= 3840) {
            w = v;
        } else if (sscanf(line, "Layout.CarLife.Canvas_Dimension.height=%u", &v) == 1 && v >= 240 && v <= 2160) {
            h = v;
        }
    }
    fclose(f);
    if (w && h) {
        g_win_w = w;
        g_win_h = h;
    }
}

static void load_res_conf(void) {
    const char *paths[2] = { RES_CONF_TMP, RES_CONF_PERM };
    for (int i = 0; i < 2; i++) {
        FILE *f = fopen(paths[i], "r");
        if (!f) continue;
        unsigned w = 0, h = 0, fps = 0;
        int n = fscanf(f, "%u %u %u", &w, &h, &fps);
        fclose(f);
        if (n >= 2) {
            g_req_w = w;
            g_req_h = h;
            g_req_fps = (n == 3 && fps >= 3 && fps <= 60) ? fps : 20u;
            return;
        }
    }
}

/* ---- 底层控制通道发送（大端 8B 帧头 + Protobuf 载荷）---- */

static int send_raw_cmd(uint32_t msg_type, const uint8_t *payload, uint32_t len) {
    static fn_get_inst_t cm_get_inst = NULL;
    static fn_rw_cmd_t cm_write = NULL;
    if (!cm_get_inst) cm_get_inst = (fn_get_inst_t)dlsym(RTLD_DEFAULT, "_ZN15CConnectManager11getInstanceEv");
    if (!cm_write) cm_write = (fn_rw_cmd_t)dlsym(RTLD_DEFAULT, "_ZN15CConnectManager12writeCmdDataEPhj");
    if (!cm_get_inst || !cm_write) return -1;
    void *cm = cm_get_inst();
    if (!cm) return -1;

    uint8_t frame[512];
    if (len + 8u > sizeof(frame)) return -1;
    frame[0] = (uint8_t)((len >> 8) & 0xFFu);
    frame[1] = (uint8_t)(len & 0xFFu);
    frame[2] = 0;
    frame[3] = 0;
    frame[4] = (uint8_t)((msg_type >> 24) & 0xFFu);
    frame[5] = (uint8_t)((msg_type >> 16) & 0xFFu);
    frame[6] = (uint8_t)((msg_type >> 8) & 0xFFu);
    frame[7] = (uint8_t)(msg_type & 0xFFu);
    if (len > 0 && payload) memcpy(frame + 8, payload, len);

    pthread_mutex_lock(&g_cmd_lock);
    int ok = cm_write(cm, frame, len + 8u);
    pthread_mutex_unlock(&g_cmd_lock);
    return ok ? 0 : -1;
}

static size_t pb_varint(uint8_t *dst, uint32_t v) {
    size_t n = 0;
    do {
        uint8_t b = (uint8_t)(v & 0x7Fu);
        v >>= 7;
        if (v) b |= 0x80u;
        dst[n++] = b;
    } while (v);
    return n;
}

static size_t pb_append_feature_kv(uint8_t *dst, size_t cap, const char *key, uint32_t val) {
    size_t klen = strlen(key);
    uint8_t inner[96];
    size_t il = 0;
    if (klen + 16u >= sizeof(inner)) return 0;
    inner[il++] = 0x0Au;
    il += pb_varint(inner + il, (uint32_t)klen);
    memcpy(inner + il, key, klen);
    il += klen;
    inner[il++] = 0x10u;
    il += pb_varint(inner + il, val);

    if (il > sizeof(inner) || il + 4u > cap) return 0;
    size_t ol = 0;
    dst[ol++] = 0x12u;
    ol += pb_varint(dst + ol, (uint32_t)il);
    memcpy(dst + ol, inner, il);
    ol += il;
    return ol;
}

/* 计算 I_FRAME_INTERVAL（支持 /tmp/carlife_iframe_iv 热覆盖；25/30fps 自动放宽至 ~2s GOP 防每秒大 I 帧冲爆码率与手机热节流） */
static uint32_t compute_iframe_interval(uint32_t req_fps) {
    FILE *f = fopen(IFRAME_IV_TMP, "r");
    if (f) {
        unsigned iv = 0;
        int n = fscanf(f, "%u", &iv);
        fclose(f);
        if (n == 1 && iv >= 10u && iv <= 300u) return iv;
    }
    if (req_fps >= 25u) {
        uint32_t iv = req_fps * 2u;
        if (iv > 120u) iv = 120u;
        return iv;
    }
    return 30u;
}

static void send_passthrough_feature_config(void) {
    if (file_exists(NO_RES_PASSTHROUGH_TMP)) return;
    uint32_t iframe_iv = compute_iframe_interval(g_req_fps);
    uint8_t pb[160];
    size_t n = 0;
    pb[n++] = 0x08u; /* cnt = 2 */
    pb[n++] = 0x02u;
    n += pb_append_feature_kv(pb + n, sizeof(pb) - n, "DISABLE_RESOLUTION_OPTION", 1u);
    n += pb_append_feature_kv(pb + n, sizeof(pb) - n, "I_FRAME_INTERVAL", iframe_iv);
    int r = send_raw_cmd(MSG_CMD_HU_FEATURE_CONFIG_RESPONSE, pb, (uint32_t)n);
    g_feat_sent_passthrough = 1;
    plog("sent FeatureConfig(DISABLE_RESOLUTION_OPTION=1, I_FRAME_INTERVAL=%u) ret=%d", iframe_iv, r);
}

static int send_hud_subscribe_cmd(uint32_t msg_type, uint32_t mask) {
    uint8_t pb[32];
    uint32_t cnt = 0;
    uint32_t ids[2];
    if (mask & 1u) ids[cnt++] = 0u;
    if (mask & 2u) ids[cnt++] = 1u;
    if (cnt == 0) return 0;

    size_t n = 0;
    pb[n++] = 0x08u;
    pb[n++] = (uint8_t)cnt;
    for (uint32_t i = 0; i < cnt; i++) {
        pb[n++] = 0x12u;
        pb[n++] = 0x04u;
        pb[n++] = 0x08u;
        pb[n++] = (uint8_t)ids[i];
        pb[n++] = 0x10u;
        pb[n++] = 0x01u;
    }
    int r = send_raw_cmd(msg_type, pb, (uint32_t)n);
    plog("sent HUD cmd 0x%08x mask=0x%x (cnt=%u) ret=%d", msg_type, mask, cnt, r);
    return r;
}

static int send_fps_change(uint32_t fps) {
    if (fps < 3u) fps = 3u;
    if (fps > 60u) fps = 60u;
    uint8_t pb[8];
    size_t n = 0;
    pb[n++] = 0x08u;
    n += pb_varint(pb + n, fps);
    int r = send_raw_cmd(MSG_CMD_VIDEO_ENCODER_FRAME_RATE_CHANGE, pb, (uint32_t)n);
    plog("sent VIDEO_ENCODER_FRAME_RATE_CHANGE (98316) fps=%u ret=%d", fps, r);
    return r;
}

/* ---- CarLife raw nextTurn (1..76) -> iAP2 ManeuverType (0..53) 实证映射 ---- */
static void map_carlife_turn_to_iap2(uint32_t raw, uint32_t *out_type, uint32_t *out_jtype, const char **out_desc) {
    uint32_t t = 0u;
    uint32_t jt = 0u;
    const char *desc = "直行";
    switch (raw) {
        case 1: case 13: case 14: case 15: case 16: case 17: case 22:
        case 32: case 33: case 34: case 35: case 36: case 37: case 38:
        case 40: case 42: case 43: case 44: case 45: case 46: case 47: case 48: case 49:
            t = 0u; desc = "直行"; break;
        case 2: case 12: case 19: case 21: case 41: case 55: case 57: case 58: case 62:
            t = 14u; desc = "靠右"; break;
        case 3: case 56: case 63:
            t = 2u; desc = "右转"; break;
        case 4: case 59:
            t = 48u; desc = "右后方"; break;
        case 5: case 64: case 65: case 66: case 67: case 68:
            t = 4u; desc = "掉头"; break;
        case 6: case 52:
            t = 47u; desc = "左后方"; break;
        case 7: case 50: case 60:
            t = 1u; desc = "左转"; break;
        case 8: case 11: case 18: case 20: case 39: case 51: case 53: case 54: case 61:
            t = 13u; desc = "靠左"; break;
        case 9: case 69: case 70: case 71: case 72: case 73: case 74: case 75: case 76:
            t = 6u; jt = 1u; desc = "进入环岛"; break;
        case 10:
            t = 7u; jt = 1u; desc = "驶出环岛"; break;
        case 24: case 25: case 26: case 27: case 28: case 31:
            t = 12u; desc = "到达"; break;
        default:
            /* A missing or unrecognised CarLife instruction has no known direction. */
            t = 255u; desc = "方向未知"; break;
    }
    *out_type = t;
    *out_jtype = jt;
    *out_desc = desc;
}

static void write_state_atomic(const char *path, const char *buf, size_t len) {
    /* QNX /tmp (/dev/shmem) 不支持 rename()；禁止先 O_TRUNC 清零，循环写满后再 ftruncate() 防短写截断 */
    int fd = open(path, O_WRONLY | O_CREAT, 0666);
    if (fd >= 0) {
        fchmod(fd, 0666);
        size_t off = 0;
        while (off < len) {
            ssize_t wn = write(fd, buf + off, len - off);
            if (wn < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (wn == 0) break;
            off += (size_t)wn;
        }
        if (off == len) {
            if (ftruncate(fd, (off_t)len) < 0) {}
        }
        close(fd);
    }
}

/* ============================================================================
 *  零二次硬解（Zero-Double-Decode）纯逻辑算法与状态机（共享于车机与本机单测）
 * ============================================================================ */

static void mirror_conf_defaults(mirror_conf_t *c) {
    if (!c) return;
    memset(c, 0, sizeof(*c));
    c->mode          = MIRROR_MODE_OFF; /* 绝对默认关闭 */
    c->crop_mode     = MIRROR_CROP_CENTER;
    c->crop_x        = 0;
    c->crop_y        = 0;
    c->crop_w        = 1664;
    c->crop_h        = 736;
    c->max_fps       = 0;   /* 0 = 跟随中控原帧率（默认 20fps） */
    c->touch_fps     = 0;   /* 0 = 默认触控不限帧 */
    c->touch_hold_ms = 500;
}

static int mirror_clamp_i(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void mirror_parse_switch_mode(mirror_conf_t *cfg,
                                     int has_off, int has_fused,
                                     int has_on, const char *on_text) {
    if (!cfg) return;
    if (has_off || has_fused) {
        cfg->mode = MIRROR_MODE_OFF;
        return;
    }
    if (!has_on) {
        cfg->mode = MIRROR_MODE_OFF;
        return;
    }
    if (on_text) {
        char buf[64];
        size_t n = strlen(on_text);
        if (n >= sizeof(buf)) n = sizeof(buf) - 1u;
        memcpy(buf, on_text, n);
        buf[n] = '\0';
        while (n > 0u && (buf[n - 1u] == '\n' || buf[n - 1u] == '\r' ||
                          buf[n - 1u] == ' ' || buf[n - 1u] == '\t')) {
            buf[--n] = '\0';
        }
        const char *s = buf;
        while (*s == ' ' || *s == '\t') s++;
        if (strcmp(s, "0") == 0 || strcmp(s, "off") == 0 ||
            strcmp(s, "false") == 0 || strcmp(s, "disable") == 0 ||
            strcmp(s, "disabled") == 0) {
            cfg->mode = MIRROR_MODE_OFF;
            return;
        }
        if (strstr(s, "nav") != NULL) {
            cfg->mode = MIRROR_MODE_NAV_ONLY;
            return;
        }
    }
    cfg->mode = MIRROR_MODE_ALWAYS;
}

static void mirror_parse_crop_text(const char *text, mirror_conf_t *cfg) {
    if (!text || !cfg) return;
    char buf[128];
    size_t n = strlen(text);
    if (n >= sizeof(buf)) n = sizeof(buf) - 1u;
    memcpy(buf, text, n);
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ' || buf[n - 1] == '\t')) {
        buf[--n] = '\0';
    }
    const char *s = buf;
    while (*s == ' ' || *s == '\t') s++;
    cfg->has_custom_dst = 0;
    if (*s == '\0' || strcmp(s, "auto") == 0 || strcmp(s, "center") == 0 ||
        strcmp(s, "dial") == 0 || strcmp(s, "center_full") == 0 || strcmp(s, "hicar") == 0) {
        cfg->crop_mode = MIRROR_CROP_CENTER;
        return;
    }
    if (strcmp(s, "center_fit") == 0 || strcmp(s, "fit") == 0) {
        cfg->crop_mode = MIRROR_CROP_CENTER_FIT;
        return;
    }
    if (strcmp(s, "center_nodock") == 0 || strcmp(s, "nodock") == 0) {
        cfg->crop_mode = MIRROR_CROP_CENTER_NODOCK;
        return;
    }
    if (strcmp(s, "center_box") == 0) {
        cfg->crop_mode = MIRROR_CROP_CENTER_BOX;
        return;
    }
    if (strcmp(s, "center_wide") == 0) {
        cfg->crop_mode = MIRROR_CROP_CENTER_WIDE;
        return;
    }
    if (strcmp(s, "wide") == 0 || strcmp(s, "dockfree") == 0) {
        cfg->crop_mode = MIRROR_CROP_WIDE;
        return;
    }
    if (strcmp(s, "full") == 0) {
        cfg->crop_mode = MIRROR_CROP_FULL;
        return;
    }
    int cx = 0, cy = 0, cw = 0, ch = 0;
    int dx = 0, dy = 0, dw = 0, dh = 0;
    const char *arrow = strstr(s, "->");
    if (arrow) {
        if (sscanf(s, "%d,%d,%d,%d", &cx, &cy, &cw, &ch) == 4 &&
            sscanf(arrow + 2, "%d,%d,%d,%d", &dx, &dy, &dw, &dh) == 4 &&
            cw >= 64 && ch >= 64 && dw >= 64 && dh >= 64) {
            cfg->crop_mode = MIRROR_CROP_CUSTOM;
            cfg->crop_x = cx; cfg->crop_y = cy; cfg->crop_w = cw; cfg->crop_h = ch;
            cfg->has_custom_dst = 1;
            cfg->dst_x = dx; cfg->dst_y = dy; cfg->dst_w = dw; cfg->dst_h = dh;
        }
        return;
    }
    if (sscanf(s, "%d,%d,%d,%d", &cx, &cy, &cw, &ch) == 4 && cw >= 64 && ch >= 64) {
        cfg->crop_mode = MIRROR_CROP_CUSTOM;
        cfg->crop_x = cx;
        cfg->crop_y = cy;
        cfg->crop_w = cw;
        cfg->crop_h = ch;
    }
}

static const char *mirror_find_kv_val(const char *buf, const char *key) {
    if (!buf || !key) return NULL;
    size_t klen = strlen(key);
    const char *p = buf;
    while ((p = strstr(p, key)) != NULL) {
        if (p == buf || p[-1] == ' ' || p[-1] == '\t' || p[-1] == ',' ||
            p[-1] == ';' || p[-1] == '\n' || p[-1] == '\r') {
            return p + klen;
        }
        p += klen;
    }
    return NULL;
}

/*
 * 解析 /tmp/carlife_mirror_fps 热调策略：
 *   - "0" 或空：跟随中控原帧率（默认）
 *   - "12"：限帧 12fps
 *   - "20 4" 或 "fps=20 touch_fps=4"：常态 20fps（或 0 跟随），中控触控时 4fps 避让
 */
static void mirror_parse_fps_text(const char *text, mirror_conf_t *cfg) {
    if (!text || !cfg) return;
    char buf[128];
    size_t n = strlen(text);
    if (n >= sizeof(buf)) n = sizeof(buf) - 1u;
    memcpy(buf, text, n);
    buf[n] = '\0';

    int p1 = -1, p2 = -1;
    const char *vf = mirror_find_kv_val(buf, "fps=");
    const char *vt = mirror_find_kv_val(buf, "touch_fps=");
    if (!vt) vt = mirror_find_kv_val(buf, "touch=");
    const char *vh = mirror_find_kv_val(buf, "hold=");

    if (vf || vt || vh) {
        if (vf) cfg->max_fps = mirror_clamp_i(atoi(vf), 0, 60);
        if (vt) cfg->touch_fps = mirror_clamp_i(atoi(vt), 0, 60);
        if (vh) cfg->touch_hold_ms = mirror_clamp_i(atoi(vh), 100, 3000);
    } else {
        int cnt = sscanf(buf, "%d %d", &p1, &p2);
        if (cnt >= 1) cfg->max_fps = mirror_clamp_i(p1, 0, 60);
        if (cnt >= 2) cfg->touch_fps = mirror_clamp_i(p2, 0, 60);
    }
}

/*
 * 计算 Tegra VIC YV12 4:2:0 全偶数裁剪矩形 + 仪表目标投放框：
 *   - 保证 src_out->{x,y,w,h} 均为偶数，且完全落在 [0..src_w, 0..src_h] 内；
 *   - CENTER（默认定案 / hicar / auto）：100% 整屏零裁切，严格对齐 CLUSTER_LAYOUT_SPEC.md
 *     左翼信息框 (5..300)、右翼信息框 (1620..1915) 与顶栏下沿 (y=154) -> (300,154,1320,485)；
 *   - CENTER_FIT（fit）：严守原比例居中零裁切 -> (412,154,1096,485)；
 *   - CENTER_NODOCK：去左侧 126px Dock、上下零裁切 -> (452,154,1016,485)；
 *   - CENTER_BOX：去 Dock 且保顶边 sy=0，贴双表大框 (126,0,1538,664) -> (398,154,1124,485)；
 *   - CENTER_WIDE：去 Dock 且保顶边 sy=0，撑满双表加宽框 (126,0,1538,612) -> (350,154,1220,485)；
 *   - WIDE：全宽去 Dock 铺满 1920x639 (126,38,1538,512) -> (0,0,1920,639)；
 *   - FULL：全宽含 Dock 铺满 1920x639 (0,8,1664,554) -> (0,0,1920,639)；
 *   - CUSTOM：支持 sx,sy,sw,sh 或 sx,sy,sw,sh->dx,dy,dw,dh。
 */
static int mirror_compute_crop_rect(int src_w, int src_h,
                                    int dst_w, int dst_h,
                                    const mirror_conf_t *cfg,
                                    mirror_rect_t *src_out,
                                    mirror_rect_t *dst_out) {
    if (!src_out || !dst_out || src_w < 16 || src_h < 16 ||
        src_w > 8192 || src_h > 8192 || dst_w < 64 || dst_h < 64) {
        return -1;
    }
    int mode = cfg ? cfg->crop_mode : MIRROR_CROP_CENTER;
    int sx = 0, sy = 0, sw = src_w, sh = src_h;
    int dx = 0, dy = 0, dw = dst_w, dh = dst_h;

    if (mode == MIRROR_CROP_CUSTOM && cfg && cfg->crop_w >= 64 && cfg->crop_h >= 64) {
        sx = cfg->crop_x;
        sy = cfg->crop_y;
        sw = cfg->crop_w;
        sh = cfg->crop_h;
        if (cfg->has_custom_dst && cfg->dst_w >= 64 && cfg->dst_h >= 64) {
            dx = cfg->dst_x; dy = cfg->dst_y; dw = cfg->dst_w; dh = cfg->dst_h;
        }
    } else if (mode == MIRROR_CROP_CENTER || mode == MIRROR_CROP_CENTER_FIT ||
               mode == MIRROR_CROP_CENTER_NODOCK ||
               mode == MIRROR_CROP_CENTER_BOX || mode == MIRROR_CROP_CENTER_WIDE) {
        /* 途锐 12 寸仪表居中开窗：实车验证原车导航顶栏下沿 y=154，底达 y=639 (高 485px)，黄金侧翼 5..300 / 1620..1915 */
        int box_y = (dst_h == CLUSTER_OUT_H) ? 154 : (dst_h * 154) / CLUSTER_OUT_H;
        int box_h = dst_h - box_y;
        int box_w = (mode == MIRROR_CROP_CENTER)
                    ? ((dst_w * 1320) / CLUSTER_OUT_W)
                    : ((mode == MIRROR_CROP_CENTER_WIDE)
                       ? ((dst_w * 1220) / CLUSTER_OUT_W)
                       : ((dst_w * 1124) / CLUSTER_OUT_W));
        int box_x = (dst_w - box_w) / 2;

        if (mode == MIRROR_CROP_CENTER) {
            /* 100% 整屏零裁切，精确贴合双黄金侧翼中间净区 (300,154,1320,485) */
            sx = 0; sy = 0; sw = src_w; sh = src_h;
            dx = box_x; dy = box_y; dw = box_w; dh = box_h;
        } else if (mode == MIRROR_CROP_CENTER_FIT) {
            sx = 0; sy = 0; sw = src_w; sh = src_h;
            /* 在 [box_x..box_x+box_w, box_y..box_y+box_h] 内严格等比居中投放（1664x736 -> 412,154,1096,485） */
            int fit_w = (int)(((uint32_t)box_h * (uint32_t)sw + (uint32_t)sh / 2u) / (uint32_t)sh);
            int fit_h = box_h;
            if (fit_w > box_w) {
                fit_w = box_w;
                fit_h = (int)(((uint32_t)box_w * (uint32_t)sh + (uint32_t)sw / 2u) / (uint32_t)sw);
            }
            fit_w &= ~1;
            if (fit_w < 2) fit_w = 2;
            dx = ((dst_w - fit_w) / 2) & ~1;
            dy = box_y + (box_h - fit_h) / 2;
            dw = fit_w;
            dh = fit_h;
        } else if (mode == MIRROR_CROP_CENTER_NODOCK) {
            if (src_w == 1664 && src_h == 736 && dst_w == CLUSTER_OUT_W && dst_h == CLUSTER_OUT_H) {
                sx = 126; sy = 0; sw = 1538; sh = 736;
                dx = 452; dy = 154; dw = 1016; dh = 485;
            } else {
                int dock = (src_w >= 800) ? ((src_w * 126) / 1664) : 0;
                dock &= ~1;
                sx = dock; sy = 0; sw = src_w - dock; sh = src_h;
                int fit_w = (int)(((uint32_t)box_h * (uint32_t)sw + (uint32_t)sh / 2u) / (uint32_t)sh);
                int fit_h = box_h;
                if (fit_w > box_w) {
                    fit_w = box_w;
                    fit_h = (int)(((uint32_t)box_w * (uint32_t)sh + (uint32_t)sw / 2u) / (uint32_t)sw);
                }
                fit_w &= ~1;
                if (fit_w < 2) fit_w = 2;
                dx = ((dst_w - fit_w) / 2) & ~1;
                dy = box_y + (box_h - fit_h) / 2;
                dw = fit_w;
                dh = fit_h;
            }
        } else if (mode == MIRROR_CROP_CENTER_BOX &&
                   src_w == 1664 && src_h == 736 && dst_w == CLUSTER_OUT_W && dst_h == CLUSTER_OUT_H) {
            sx = 126; sy = 0; sw = 1538; sh = 664;
            dx = 398; dy = 154; dw = 1124; dh = 485;
        } else if (mode == MIRROR_CROP_CENTER_WIDE &&
                   src_w == 1664 && src_h == 736 && dst_w == CLUSTER_OUT_W && dst_h == CLUSTER_OUT_H) {
            sx = 126; sy = 0; sw = 1538; sh = 612;
            dx = 350; dy = 154; dw = 1220; dh = 485;
        } else {
            int dock = (src_w >= 800) ? ((src_w * 126) / 1664) : 0;
            dock &= ~1;
            int avail_w = src_w - dock;
            sx = dock;
            sw = avail_w;
            if ((uint32_t)avail_w * (uint32_t)box_h <= (uint32_t)src_h * (uint32_t)box_w) {
                sh = (int)(((uint32_t)avail_w * (uint32_t)box_h + (uint32_t)box_w / 2u) / (uint32_t)box_w);
                if (sh > src_h) sh = src_h;
                sy = 0; /* 保顶边导航卡片，仅裁底边余量 */
            } else {
                sy = 0; sh = src_h;
                sw = (int)(((uint32_t)src_h * (uint32_t)box_w + (uint32_t)box_h / 2u) / (uint32_t)box_h);
                if (sw > avail_w) sw = avail_w;
                sx = dock + (avail_w - sw) / 2;
            }
            dx = box_x; dy = box_y; dw = box_w; dh = box_h;
        }
    } else if (mode == MIRROR_CROP_FULL) {
        const uint32_t out_w = (uint32_t)dst_w;
        const uint32_t out_h = (uint32_t)dst_h;
        if (src_w == 1664 && src_h == 736 && dst_w == CLUSTER_OUT_W && dst_h == CLUSTER_OUT_H) {
            sx = 0; sy = 8; sw = 1664; sh = 554;
        } else if ((uint32_t)src_w * out_h <= (uint32_t)src_h * out_w) {
            sx = 0;
            sw = src_w;
            sh = (int)(((uint32_t)src_w * out_h + out_w / 2u) / out_w);
            if (sh > src_h) sh = src_h;
            sy = (src_h - sh) / 8;
        } else {
            sy = 0;
            sh = src_h;
            sw = (int)(((uint32_t)src_h * out_w + out_h / 2u) / out_h);
            if (sw > src_w) sw = src_w;
            sx = (src_w - sw) / 2;
        }
    } else { /* MIRROR_CROP_WIDE */
        const uint32_t out_w = (uint32_t)dst_w;
        const uint32_t out_h = (uint32_t)dst_h;
        if (src_w == 1664 && src_h == 736 && dst_w == CLUSTER_OUT_W && dst_h == CLUSTER_OUT_H) {
            sx = 126; sy = 38; sw = 1538; sh = 512;
        } else {
            int dock = (src_w >= 800) ? ((src_w * 126) / 1664) : 0;
            dock &= ~1;
            int avail_w = src_w - dock;
            if ((uint32_t)avail_w * out_h <= (uint32_t)src_h * out_w) {
                sx = dock;
                sw = avail_w;
                sh = (int)(((uint32_t)sw * out_h + out_w / 2u) / out_w);
                if (sh > src_h) sh = src_h;
                sy = ((src_h - sh) * 38) / 224;
            } else {
                sy = 0;
                sh = src_h;
                sw = (int)(((uint32_t)src_h * out_w + out_h / 2u) / out_h);
                if (sw > avail_w) sw = avail_w;
                sx = dock + (avail_w - sw) / 2;
            }
        }
    }

    int max_w = src_w & ~1;
    int max_h = src_h & ~1;
    if (max_w < 2 || max_h < 2) return -1;

    if (sx < 0) sx = 0;
    if (sy < 0) sy = 0;
    sx &= ~1;
    sy &= ~1;
    if (sx > max_w - 2) sx = max_w - 2;
    if (sy > max_h - 2) sy = max_h - 2;

    if (sw < 2) sw = 2;
    if (sh < 2) sh = 2;
    if (sx + sw > max_w) sw = max_w - sx;
    if (sy + sh > max_h) sh = max_h - sy;
    sw &= ~1;
    sh &= ~1;
    if (sw < 2) {
        sw = 2;
        if (sx + sw > max_w) sx = max_w - 2;
    }
    if (sh < 2) {
        sh = 2;
        if (sy + sh > max_h) sy = max_h - 2;
    }

    /* 夹紧目标投放框到 [0..dst_w, 0..dst_h] */
    if (dx < 0) dx = 0;
    if (dy < 0) dy = 0;
    if (dx > dst_w - 2) dx = dst_w - 2;
    if (dy > dst_h - 2) dy = dst_h - 2;
    if (dw < 2) dw = 2;
    if (dh < 2) dh = 2;
    if (dx + dw > dst_w) dw = dst_w - dx;
    if (dy + dh > dst_h) dh = dst_h - dy;

    src_out->x = sx;
    src_out->y = sy;
    src_out->w = sw;
    src_out->h = sh;

    dst_out->x = dx;
    dst_out->y = dy;
    dst_out->w = dw;
    dst_out->h = dh;
    return 0;
}

/*
 * 仪表送显帧率节流与触控避让裁决：
 *   - 默认 max_fps == 0 且 touch_fps == 0：完全跟随中控原帧率（每帧皆允许）；
 *   - 若配置了 touch_fps > 0 且距最近中控触控 < touch_hold_ms：进入触控避让限帧；
 *   - 抬手离开触控避让期瞬间立即放行 1 帧保证仪表画面跟手无延迟。
 */
static int mirror_throttle_decide(uint64_t *io_last_post_ms,
                                  int *io_prev_touch_yield,
                                  uint64_t now_ms,
                                  uint64_t last_touch_ms,
                                  const mirror_conf_t *cfg,
                                  int *out_touch_active,
                                  int *out_touch_yield) {
    int touch_active = (last_touch_ms > 0ULL &&
                        now_ms >= last_touch_ms &&
                        (now_ms - last_touch_ms) < (uint64_t)(cfg ? cfg->touch_hold_ms : 500)) ? 1 : 0;
    int yielding = (touch_active && cfg && cfg->touch_fps > 0) ? 1 : 0;
    if (out_touch_active) *out_touch_active = touch_active;
    if (out_touch_yield) *out_touch_yield = yielding;

    int eff_fps = 0;
    if (yielding) {
        eff_fps = cfg->touch_fps;
        if (cfg->max_fps > 0 && eff_fps > cfg->max_fps) eff_fps = cfg->max_fps;
    } else if (cfg && cfg->max_fps > 0) {
        eff_fps = cfg->max_fps;
    }

    int prev_y = io_prev_touch_yield ? *io_prev_touch_yield : 0;
    if (io_prev_touch_yield) *io_prev_touch_yield = yielding;

    if (eff_fps <= 0) {
        if (io_last_post_ms) *io_last_post_ms = now_ms;
        return 1;
    }
    if (!io_last_post_ms || *io_last_post_ms == 0ULL || (prev_y && !yielding)) {
        if (io_last_post_ms) *io_last_post_ms = now_ms;
        return 1;
    }
    uint64_t min_iv = (uint64_t)(1000u / (uint32_t)eff_fps);
    if (min_iv < 10ULL) min_iv = 10ULL;
    /* 减去 3ms 容差，避免 20fps (50ms) 下因帧间抖动 48ms 被误杀成 10fps */
    uint64_t tol = (min_iv > 6ULL) ? 3ULL : 0ULL;
    if (now_ms >= *io_last_post_ms && (now_ms - *io_last_post_ms) >= (min_iv - tol)) {
        *io_last_post_ms = now_ms;
        return 1;
    }
    return 0;
}

/* 只读探测 CarPlay /cluster_h264_shm 活跃状态（10s 无心跳变化视为停滞；停流后保底退让 4.5s 等待 clusterd unhold） */
static int mirror_carplay_is_active(const carplay_shm_head_t *cp,
                                    mirror_cp_watch_t *w,
                                    uint64_t now_ms,
                                    uint64_t stall_ms,
                                    uint64_t cooldown_ms,
                                    const char *rebind_text) {
    if (!w) return 0;
    int live = 0;
    if (cp) {
        uint32_t magic = cp->magic;
        if (magic != CARPLAY_SHM_MAGIC) {
            w->initialized = 0;
        } else {
            uint32_t flags = cp->flags;
            uint32_t total = cp->total_bytes;
            uint32_t hb = flags >> 8;
            if (!w->initialized || total != w->last_total || hb != w->last_hb) {
                w->initialized = 1;
                w->last_total = total;
                w->last_hb = hb;
                w->last_change_ms = now_ms;
            }
            if ((flags & 1u) != 0u &&
                (stall_ms == 0ULL || now_ms <= w->last_change_ms + stall_ms)) {
                live = 1;
            }
        }
    }
    if (live) {
        w->was_active = 1;
        w->last_active_ms = now_ms;
        return 1;
    }
    if (w->was_active) {
        /* 一旦 clusterd 已主动写出 unhold 退场，立刻解除冷却并允许接管 */
        if (rebind_text && strstr(rebind_text, "unhold") != NULL) {
            w->was_active = 0;
            return 0;
        }
        if (cooldown_ms > 0ULL && now_ms < w->last_active_ms + cooldown_ms) {
            return 1;
        }
        w->was_active = 0;
    }
    return 0;
}

/*
 * 格式化发往 VWClusterNav_v6.jar (/tmp/vwcn_rebind) 的切屏/恢复指令：
 *   - 持有时下发 hold58,33;rate30;st 并追加 CarLife 专属标签 #clzhold-<pid>-<seq>（Display 4 匹配 30Hz）
 *   - 释放时下发 unhold;33;vis1;rate10;st 并追加 #clzunhold-<pid>-<seq>（恢复原厂 10Hz）
 * 独立收尸进程据此精确判断当前仪表是否仍由本 CarLife 会话持有，绝不误踢 CarPlay 或新会话！
 */
static int mirror_format_rebind_cmd(char *out, size_t cap,
                                    int restore_oem, int disp_id,
                                    uint32_t pid, uint32_t seq) {
    if (!out || cap < 48u) return -1;
    int n;
    if (restore_oem) {
        n = snprintf(out, cap, "unhold;33;vis1;rate10;st;#clzunhold-%u-%u",
                     (unsigned)pid, (unsigned)seq);
    } else {
        n = snprintf(out, cap, "hold%d,33;rate30;st;#clzhold-%u-%u",
                     disp_id, (unsigned)pid, (unsigned)seq);
    }
    if (n < 0 || (size_t)n >= cap) return -1;
    return n;
}

/* 构造拔线抗 SIGKILL 独立收尸进程指令（按精确 $P 校验持有人，绝不误杀重启后的新 PID） */
static int mirror_format_reaper_cmd(char *out, size_t cap, uint32_t pid) {
    if (!out || cap < 256u) return -1;
    int n = snprintf(out, cap,
        "PATH=/bin:/usr/bin:/sbin:/usr/sbin; P=%u; "
        "while kill -0 $P 2>/dev/null; do sleep 1; done; "
        "if grep '百度CarLife' %s >/dev/null 2>&1; then "
        "(echo '@cluster_cp'; echo 'session_active:b:false'; echo 'route_state:n:0'; "
        "echo 'source_name:s:百度CarLife'; echo 'source_supports_rg:n:1'; "
        "echo 'slot_count:n:0'; echo 'current_slot:n:-1'; echo 'lane_active:b:false') > %s; "
        "fi; "
        "if grep '#clzhold-'$P'-' %s >/dev/null 2>&1; then "
        "echo \"unhold;33;vis1;rate10;st;#clzreap-$P\" > %s; "
        "fi; "
        "if grep '^'$P'$' %s >/dev/null 2>&1; then rm -f %s; fi",
        (unsigned)pid, STATE_PATH, STATE_PATH,
        VWCN_REBIND_PATH, VWCN_REBIND_PATH,
        MIRROR_ACTIVE_TMP, MIRROR_ACTIVE_TMP);
    if (n < 0 || (size_t)n >= cap) return -1;
    return n;
}

/* ---- 仪表镜像运行时控制与 QNX Screen 交互层 ---- */

static void mirror_read_small_file(const char *path, char *buf, size_t cap) {
    if (!buf || cap == 0) return;
    buf[0] = '\0';
    int fd = open(path, O_RDONLY);
    if (fd < 0) return;
    ssize_t n = read(fd, buf, cap - 1u);
    close(fd);
    if (n > 0) buf[n] = '\0';
}

static void mirror_load_conf_cached(uint64_t now_ms) {
    if (g_mirror.last_conf_ms > 0ULL && now_ms < g_mirror.last_conf_ms + 500ULL) {
        return;
    }
    g_mirror.last_conf_ms = now_ms;

    mirror_conf_t cfg;
    mirror_conf_defaults(&cfg);

    int has_off = file_exists(MIRROR_OFF_TMP);
    int has_fused = file_exists(MIRROR_FUSED_TMP);
    if (has_fused) {
        g_mirror.fused = 1;
        g_mirror.fused_file_created = 1;
    } else if (g_mirror.fused && g_mirror.fused_file_created) {
        /* 车机热运维删掉 /tmp/carlife_mirror_fused 后允许直接复位重试 */
        g_mirror.fused = 0;
        g_mirror.fused_file_created = 0;
        g_mirror.consec_err = 0;
    }

    int has_on = 0;
    char on_buf[64];
    on_buf[0] = '\0';
    if (!has_off && !has_fused) {
        const char *on_paths[2] = { MIRROR_ON_TMP, MIRROR_ON_PERM };
        for (int i = 0; i < 2; i++) {
            int fd = open(on_paths[i], O_RDONLY);
            if (fd < 0) continue;
            has_on = 1;
            ssize_t n = read(fd, on_buf, sizeof(on_buf) - 1u);
            close(fd);
            if (n > 0) on_buf[n] = '\0';
            break;
        }
    }
    mirror_parse_switch_mode(&cfg, has_off, has_fused || g_mirror.fused, has_on, on_buf);

    char crop_buf[128];
    crop_buf[0] = '\0';
    mirror_read_small_file(MIRROR_CROP_TMP, crop_buf, sizeof(crop_buf));
    if (crop_buf[0] == '\0') {
        mirror_read_small_file(MIRROR_CROP_PERM, crop_buf, sizeof(crop_buf));
    }
    if (crop_buf[0] != '\0') mirror_parse_crop_text(crop_buf, &cfg);

    char fps_buf[128];
    mirror_read_small_file(MIRROR_FPS_TMP, fps_buf, sizeof(fps_buf));
    if (fps_buf[0] != '\0') mirror_parse_fps_text(fps_buf, &cfg);
    cfg.preblit = file_exists(MIRROR_PREBLIT_TMP) ? 1 : 0;

    g_mirror.conf = cfg;
    g_mirror.preblit_cached = cfg.preblit;
    g_mirror.cached_user_native = file_exists(VWCN_USER_NATIVE_PATH) ? 1 : 0;
}

/* 从已打开的 fd 安全映射只读 CarPlay SHM：严格检查 fstat >= struct size 防止 0 字节冷启动 SIGBUS */
static int mirror_try_map_carplay_fd(int fd) {
    if (fd < 0) return -1;
    struct stat st;
    memset(&st, 0, sizeof(st));
    if (fstat(fd, &st) != 0 || st.st_size < 0 ||
        (size_t)st.st_size < sizeof(carplay_shm_head_t)) {
        close(fd);
        return -1;
    }
    void *p = mmap(NULL, sizeof(carplay_shm_head_t), PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) return -1;
    g_mirror.cp_shm = (const carplay_shm_head_t *)p;
    g_mirror.cp_shm_mapped = 1;
    return 0;
}

static void mirror_attach_carplay_shm_lazy(uint64_t now_ms) {
#ifdef __QNXNTO__
    if (g_mirror.cp_shm) return;
    if (g_mirror.last_cp_attach_ms > 0ULL && now_ms < g_mirror.last_cp_attach_ms + 1000ULL) {
        return;
    }
    g_mirror.last_cp_attach_ms = now_ms;
    int fd = shm_open(CARPLAY_SHM_NAME, O_RDONLY, 0);
    if (fd >= 0) {
        mirror_try_map_carplay_fd(fd);
    }
#else
    (void)now_ms;
#endif
}

static int mirror_is_carplay_active_now(uint64_t now_ms) {
    mirror_attach_carplay_shm_lazy(now_ms);
    char rebind_buf[256];
    const char *rb = NULL;
    if (g_mirror.cp_watch.was_active) {
        mirror_read_small_file(VWCN_REBIND_PATH, rebind_buf, sizeof(rebind_buf));
        rb = rebind_buf;
    }
    int act = mirror_carplay_is_active(g_mirror.cp_shm, &g_mirror.cp_watch,
                                       now_ms, 10000ULL, CARPLAY_TEARDOWN_CD_MS, rb);
    g_mirror.cached_carplay_active = act;
    return act;
}

static void ensure_exit_reaper(void) {
#ifdef __QNXNTO__
    pthread_mutex_lock(&g_reaper_lock);
    if (g_reaper_spawned) {
        pthread_mutex_unlock(&g_reaper_lock);
        return;
    }
    char cmd[1024];
    if (mirror_format_reaper_cmd(cmd, sizeof(cmd), (uint32_t)getpid()) <= 0) {
        pthread_mutex_unlock(&g_reaper_lock);
        plog("failed to format exit reaper command");
        return;
    }
    struct inheritance inh;
    memset(&inh, 0, sizeof(inh));
    inh.flags = SPAWN_SETSID | SPAWN_NOZOMBIE;
    char *argv[4] = { (char *)"sh", (char *)"-c", cmd, NULL };
    char *clean_env[2] = { (char *)"PATH=/bin:/usr/bin:/sbin:/usr/sbin", NULL };
    pid_t rp = spawn("/bin/sh", 0, NULL, &inh, argv, clean_env);
    if (rp > 0) g_reaper_spawned = 1;
    pthread_mutex_unlock(&g_reaper_lock);
    plog("spawned SIGKILL-proof HUD+Mirror exit reaper pid=%d for carlife=%d", (int)rp, (int)getpid());
#endif
}

static void mirror_send_rebind(int restore_oem, const carplay_shm_head_t *cp_shm_opt, int *out_need_reaper) {
    pthread_mutex_lock(&g_rebind_lock);
    if (restore_oem) {
        /* 双重安全门禁：只要 CarPlay 活跃 或 /tmp/vwcn_rebind 已不归 CarLife(#clzhold-) 持有，绝不下发 unhold 误踢 CarPlay */
        if (cp_shm_opt && cp_shm_opt->magic == CARPLAY_SHM_MAGIC && (cp_shm_opt->flags & 1u) != 0u) {
            g_mirror.rebound_active = 0;
            unlink(MIRROR_ACTIVE_TMP);
            pthread_mutex_unlock(&g_rebind_lock);
            return;
        }
        char cur[256];
        mirror_read_small_file(VWCN_REBIND_PATH, cur, sizeof(cur));
        if (cur[0] != '\0' && strstr(cur, "#clzhold-") == NULL) {
            g_mirror.rebound_active = 0;
            unlink(MIRROR_ACTIVE_TMP);
            pthread_mutex_unlock(&g_rebind_lock);
            return;
        }
    }

    uint32_t seq = ++g_mirror.rebind_seq;
    uint32_t pid = (uint32_t)getpid();
    char cmd[128];
    int n = mirror_format_rebind_cmd(cmd, sizeof(cmd), restore_oem, CLUSTER_DISP_ID, pid, seq);
    if (n <= 0) {
        pthread_mutex_unlock(&g_rebind_lock);
        return;
    }

    if (!restore_oem) {
        if (out_need_reaper) *out_need_reaper = 1;
        char pid_buf[24];
        int pn = snprintf(pid_buf, sizeof(pid_buf), "%u\n", (unsigned)pid);
        if (pn > 0) write_state_atomic(MIRROR_ACTIVE_TMP, pid_buf, (size_t)pn);
    } else {
        unlink(MIRROR_ACTIVE_TMP);
    }

    write_state_atomic(VWCN_REBIND_PATH, cmd, (size_t)n);
    g_mirror.rebound_active = restore_oem ? 0 : 1;
    pthread_mutex_unlock(&g_rebind_lock);
    plog("MirrorRebind -> %s", cmd);
}

#ifndef HOST_PROBE_TEST
static pthread_once_t g_scr_resolve_once = PTHREAD_ONCE_INIT;
#endif

#ifdef __QNXNTO__
static void *mirror_dlsym_screen(void *hlib, const char *name) {
    void *fn = dlsym(RTLD_NEXT, name);
    if (!fn && hlib) fn = dlsym(hlib, name);
    return fn;
}
#endif

static void mirror_resolve_screen_api_once(void) {
#ifdef __QNXNTO__
    /* 不把 libscreen.so.1 写进 DT_NEEDED，杜绝 QNX ldqnx.so.2 调整 LD_PRELOAD 符号抢占顺序；
     * 全部 Screen API 经 RTLD_NEXT（兜底 dlopen("libscreen.so.1")）动态解析。 */
    void *hlib = dlopen("libscreen.so.1", RTLD_LAZY | RTLD_NOLOAD);
    if (!hlib) hlib = dlopen("libscreen.so.1", RTLD_LAZY);
    g_scr.create_context        = (fn_scr_create_ctx_t)mirror_dlsym_screen(hlib, "screen_create_context");
    g_scr.destroy_context       = (fn_scr_destroy_ctx_t)mirror_dlsym_screen(hlib, "screen_destroy_context");
    g_scr.create_window         = (fn_scr_create_win_t)mirror_dlsym_screen(hlib, "screen_create_window");
    g_scr.create_window_type    = (fn_scr_create_win_type_t)mirror_dlsym_screen(hlib, "screen_create_window_type");
    g_scr.destroy_window        = (fn_scr_destroy_win_t)mirror_dlsym_screen(hlib, "screen_destroy_window");
    g_scr.set_window_iv         = (fn_scr_set_win_iv_t)mirror_dlsym_screen(hlib, "screen_set_window_property_iv");
    g_scr.create_window_buffers = (fn_scr_create_win_bufs_t)mirror_dlsym_screen(hlib, "screen_create_window_buffers");
    g_scr.post_window           = (fn_scr_post_win_t)mirror_dlsym_screen(hlib, "screen_post_window");
    g_scr.set_window_cv         = (fn_scr_set_win_cv_t)mirror_dlsym_screen(hlib, "screen_set_window_property_cv");
    g_scr.get_window_iv         = (fn_scr_get_win_iv_t)mirror_dlsym_screen(hlib, "screen_get_window_property_iv");
    g_scr.get_window_pv         = (fn_scr_get_win_pv_t)mirror_dlsym_screen(hlib, "screen_get_window_property_pv");
    g_scr.get_buffer_iv         = (fn_scr_get_buf_iv_t)mirror_dlsym_screen(hlib, "screen_get_buffer_property_iv");
    g_scr.get_buffer_pv         = (fn_scr_get_buf_pv_t)mirror_dlsym_screen(hlib, "screen_get_buffer_property_pv");
    g_scr.blit                  = (fn_scr_blit_t)mirror_dlsym_screen(hlib, "screen_blit");
    g_scr.fill                  = (fn_scr_fill_t)mirror_dlsym_screen(hlib, "screen_fill");
    g_scr.flush_blits           = (fn_scr_flush_t)mirror_dlsym_screen(hlib, "screen_flush_blits");
    g_scr.flush_context         = (fn_scr_flush_t)mirror_dlsym_screen(hlib, "screen_flush_context");
    g_scr.resolved              = 1;
    plog("ScreenAPI resolved(h=%p): ctx=%p win_t=%p set_iv=%p bufs=%p post=%p blit=%p fill=%p fblits=%p fctx=%p",
         hlib, (void *)g_scr.create_context, (void *)g_scr.create_window_type,
         (void *)g_scr.set_window_iv, (void *)g_scr.create_window_buffers,
         (void *)g_scr.post_window, (void *)g_scr.blit, (void *)g_scr.fill,
         (void *)g_scr.flush_blits, (void *)g_scr.flush_context);
#endif
}

static void mirror_resolve_screen_api(void) {
#ifdef HOST_PROBE_TEST
    if (g_scr.resolved) return;
    mirror_resolve_screen_api_once();
#else
    pthread_once(&g_scr_resolve_once, mirror_resolve_screen_api_once);
#endif
}

static void mirror_destroy_win58_locked(const char *reason, int ctx_still_valid) {
    if (g_mirror.win58) {
        if (ctx_still_valid && g_scr.destroy_window) {
            g_scr.destroy_window(g_mirror.win58);
            if (g_scr.flush_context && g_mirror.oem_ctx) {
                g_scr.flush_context(g_mirror.oem_ctx, 0);
            }
        }
        plog("Mirror win58 destroyed (%s)", reason ? reason : "cleanup");
    }
    g_mirror.win58 = NULL;
    memset(g_mirror.post_bufs, 0, sizeof(g_mirror.post_bufs));
    g_mirror.post_buf_count = 0;
    g_mirror.post_buf_idx = 0;
    g_mirror.last_posted_buf = NULL;
    g_mirror.has_last_dst_rect = 0;
    g_mirror.clear_buf_mask = 0u;
    g_mirror.need_teardown = 0;
}

static int mirror_fill_rect_black_locked(screen_buffer_t b, int x, int y, int w, int h) {
    if (!g_mirror.oem_ctx || !b || w <= 0 || h <= 0) return 0;
    if (g_scr.fill) {
        int fill_attribs[] = {
            SCREEN_BLIT_DESTINATION_X,      x,
            SCREEN_BLIT_DESTINATION_Y,      y,
            SCREEN_BLIT_DESTINATION_WIDTH,  w,
            SCREEN_BLIT_DESTINATION_HEIGHT, h,
            SCREEN_BLIT_COLOR,              (int)0xff000000u,
            SCREEN_BLIT_END
        };
        if (g_scr.fill(g_mirror.oem_ctx, b, fill_attribs) == 0) {
            return 1;
        }
    }
    return 0;
}

static int mirror_clear_single_buf_black_locked(screen_buffer_t b) {
    if (!g_mirror.oem_ctx || !b) return 0;
    int fill_attribs[] = {
        SCREEN_BLIT_COLOR, (int)0xff000000u,
        SCREEN_BLIT_END
    };
    if (g_scr.fill && g_scr.fill(g_mirror.oem_ctx, b, fill_attribs) == 0) {
        return 1;
    }
    if (g_scr.get_buffer_pv && g_scr.get_buffer_iv) {
        void *ptr = NULL;
        int stride = 0, bsz[2] = {0, 0};
        if (g_scr.get_buffer_pv(b, SCREEN_PROPERTY_POINTER, &ptr) == 0 && ptr &&
            g_scr.get_buffer_iv(b, SCREEN_PROPERTY_STRIDE, &stride) == 0 && stride > 0 &&
            g_scr.get_buffer_iv(b, SCREEN_PROPERTY_BUFFER_SIZE, bsz) == 0 && bsz[1] > 0) {
            memset(ptr, 0, (size_t)stride * (size_t)bsz[1]);
        }
    }
    return 0;
}

/* 运行期热切目标框时，仅清目标框外的 4 条黑边（上/下/左/右），不刷黑画面主体，零黑闪无残影 */
static void mirror_clear_buf_margins_locked(screen_buffer_t b, const mirror_rect_t *dr) {
    if (!b || !dr) return;
    if (!g_scr.fill) {
        mirror_clear_single_buf_black_locked(b);
        return;
    }
    int used = 0;
    if (dr->y > 0) {
        used |= mirror_fill_rect_black_locked(b, 0, 0, CLUSTER_OUT_W, dr->y);
    }
    if (dr->y + dr->h < CLUSTER_OUT_H) {
        used |= mirror_fill_rect_black_locked(b, 0, dr->y + dr->h, CLUSTER_OUT_W, CLUSTER_OUT_H - (dr->y + dr->h));
    }
    if (dr->x > 0) {
        used |= mirror_fill_rect_black_locked(b, 0, dr->y, dr->x, dr->h);
    }
    if (dr->x + dr->w < CLUSTER_OUT_W) {
        used |= mirror_fill_rect_black_locked(b, dr->x + dr->w, dr->y, CLUSTER_OUT_W - (dr->x + dr->w), dr->h);
    }
    (void)used;
}

static void mirror_clear_post_bufs_black_locked(void) {
    if (!g_mirror.oem_ctx || g_mirror.post_buf_count <= 0) return;
    int used_hw = 0;
    for (int i = 0; i < g_mirror.post_buf_count && i < MIRROR_MAX_RENDER_BUFS; i++) {
        if (mirror_clear_single_buf_black_locked(g_mirror.post_bufs[i])) {
            used_hw = 1;
        }
    }
    if (used_hw) {
        if (g_scr.flush_blits) {
            int frc;
            do { frc = g_scr.flush_blits(g_mirror.oem_ctx, SCREEN_WAIT_IDLE); } while (frc < 0 && errno == EINTR);
        } else if (g_scr.flush_context) {
            int frc;
            do { frc = g_scr.flush_context(g_mirror.oem_ctx, SCREEN_WAIT_IDLE); } while (frc < 0 && errno == EINTR);
        }
    }
    g_mirror.clear_buf_mask = 0u;
}

static void mirror_log_src_diag(const char *tag, screen_window_t win, screen_buffer_t buf,
                                const mirror_rect_t *sr, const mirror_rect_t *dr, int rc, int err) {
    int b_fmt = -1, b_stride = -1, b_sz[2] = {0, 0};
    int w_fmt = -1, w_usage = -1, w_sz[2] = {0, 0}, w_ssz[2] = {0, 0};
    void *b_ptr = NULL;
    if (buf && g_scr.get_buffer_iv) {
        g_scr.get_buffer_iv(buf, SCREEN_PROPERTY_FORMAT, &b_fmt);
        g_scr.get_buffer_iv(buf, SCREEN_PROPERTY_STRIDE, &b_stride);
        g_scr.get_buffer_iv(buf, SCREEN_PROPERTY_BUFFER_SIZE, b_sz);
    }
    if (buf && g_scr.get_buffer_pv) {
        g_scr.get_buffer_pv(buf, SCREEN_PROPERTY_POINTER, &b_ptr);
    }
    if (win && g_scr.get_window_iv) {
        g_scr.get_window_iv(win, SCREEN_PROPERTY_FORMAT, &w_fmt);
        g_scr.get_window_iv(win, SCREEN_PROPERTY_USAGE, &w_usage);
        g_scr.get_window_iv(win, SCREEN_PROPERTY_BUFFER_SIZE, w_sz);
        g_scr.get_window_iv(win, SCREEN_PROPERTY_SOURCE_SIZE, w_ssz);
    }
    char errbuf[64];
    mirror_strerror(err, errbuf, sizeof(errbuf));
    plog("MirrorDiag[%s]: rc=%d errno=%d(%s) src_buf(fmt=%d size=%dx%d stride=%d ptr=%p) "
         "src_win(fmt=%d usage=0x%x bsz=%dx%d src_sz=%dx%d) crop=(%d,%d,%d,%d)->(%d,%d,%d,%d)",
         tag, rc, err, errbuf,
         b_fmt, b_sz[0], b_sz[1], b_stride, b_ptr,
         w_fmt, (unsigned)w_usage, w_sz[0], w_sz[1], w_ssz[0], w_ssz[1],
         sr ? sr->x : 0, sr ? sr->y : 0, sr ? sr->w : 0, sr ? sr->h : 0,
         dr ? dr->x : 0, dr ? dr->y : 0, dr ? dr->w : 0, dr ? dr->h : 0);
}

static void mirror_trip_fuse_locked(const char *reason) {
    g_mirror.fused = 1;
    char msg[256];
    int n = snprintf(msg, sizeof(msg), "fused: %s\n", reason ? reason : "error");
    if (n > 0) write_state_atomic(MIRROR_FUSED_TMP, msg, (size_t)n);
    g_mirror.fused_file_created = file_exists(MIRROR_FUSED_TMP) ? 1 : 0;
    mirror_destroy_win58_locked("fuse tripped", g_mirror.oem_ctx != NULL);
    if (g_mirror.rebound_active) {
        mirror_send_rebind(1, g_mirror.cp_shm, NULL);
    }
    plog("MIRROR FUSE TRIPPED (%s) -> disabled cluster mirror, OEM [33] restored",
         reason ? reason : "unknown");
}

static int mirror_ensure_win58_locked(void) {
    if (g_mirror.win58) return 0;
    if (!g_mirror.oem_ctx || !g_scr.set_window_iv || !g_scr.set_window_cv ||
        !g_scr.create_window_buffers || !g_scr.get_window_pv) {
        return -1;
    }

    screen_window_t w = NULL;
    int rc = -1;
    if (g_scr.create_window_type) {
        rc = g_scr.create_window_type(&w, g_mirror.oem_ctx, 0);
    } else if (g_scr.create_window) {
        rc = g_scr.create_window(&w, g_mirror.oem_ctx);
    }
    if (rc != 0 || !w) {
        plog("MirrorErr: create_window(58) failed rc=%d errno=%d", rc, errno);
        return -1;
    }

    int win_sz[2] = { CLUSTER_OUT_W, CLUSTER_OUT_H };
    int pfmt = SCREEN_FORMAT_RGBX8888;
    int pusage = SCREEN_USAGE_NATIVE | SCREEN_USAGE_WRITE | SCREEN_USAGE_OPENGL_ES2;
    int transp = SCREEN_TRANSPARENCY_NONE;
    int bg_col = (int)0xff000000u;
    int vis = 1;
    char did_str[16];
    snprintf(did_str, sizeof(did_str), "%d", CLUSTER_DISP_ID);

    g_scr.set_window_iv(w, SCREEN_PROPERTY_SIZE, win_sz);
    g_scr.set_window_iv(w, SCREEN_PROPERTY_BUFFER_SIZE, win_sz);
    g_scr.set_window_iv(w, SCREEN_PROPERTY_FORMAT, &pfmt);
    g_scr.set_window_iv(w, SCREEN_PROPERTY_USAGE, &pusage);
    g_scr.set_window_iv(w, SCREEN_PROPERTY_TRANSPARENCY, &transp);
    g_scr.set_window_iv(w, SCREEN_PROPERTY_COLOR, &bg_col);
    g_scr.set_window_cv(w, SCREEN_PROPERTY_ID_STRING, (int)strlen(did_str), did_str);
    g_scr.set_window_iv(w, SCREEN_PROPERTY_VISIBLE, &vis);
    if (g_scr.flush_context) g_scr.flush_context(g_mirror.oem_ctx, 0);

    do {
        rc = g_scr.create_window_buffers(w, MIRROR_POST_BUFFERS);
    } while (rc < 0 && errno == EINTR);
    if (rc != 0) {
        plog("MirrorErr: create_window_buffers(58, %d) failed rc=%d errno=%d",
             MIRROR_POST_BUFFERS, rc, errno);
        if (g_scr.destroy_window) g_scr.destroy_window(w);
        return -1;
    }

    memset(g_mirror.post_bufs, 0, sizeof(g_mirror.post_bufs));
    int got_cnt = MIRROR_POST_BUFFERS;
    if (!g_scr.get_window_iv ||
        g_scr.get_window_iv(w, SCREEN_PROPERTY_RENDER_BUFFER_COUNT, &got_cnt) != 0) {
        got_cnt = MIRROR_POST_BUFFERS;
    }
    if (got_cnt < 1 || got_cnt > MIRROR_MAX_RENDER_BUFS) {
        plog("MirrorErr: invalid RENDER_BUFFER_COUNT=%d (max=%d)", got_cnt, MIRROR_MAX_RENDER_BUFS);
        if (g_scr.destroy_window) g_scr.destroy_window(w);
        return -1;
    }
    if (g_scr.get_window_pv(w, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)g_mirror.post_bufs) != 0 ||
        !g_mirror.post_bufs[0]) {
        plog("MirrorErr: get RENDER_BUFFERS(58) failed errno=%d", errno);
        if (g_scr.destroy_window) g_scr.destroy_window(w);
        return -1;
    }

    g_mirror.win58 = w;
    g_mirror.post_buf_count = got_cnt;
    g_mirror.post_buf_idx = 0;
    g_mirror.last_posted_buf = NULL;
    g_mirror.has_last_dst_rect = 0;
    mirror_clear_post_bufs_black_locked();
    plog("Mirror win58 ready: %dx%d fmt=RGBX8888 usage=0x%x bufs=%d id='%s'",
         win_sz[0], win_sz[1], (unsigned)pusage, got_cnt, did_str);
    return 0;
}

static screen_buffer_t mirror_pick_render_buf_locked(void) {
    if (!g_mirror.win58) return NULL;
    screen_buffer_t rbufs[MIRROR_MAX_RENDER_BUFS];
    memset(rbufs, 0, sizeof(rbufs));
    int qcnt = g_mirror.post_buf_count > 0 ? g_mirror.post_buf_count : MIRROR_POST_BUFFERS;
    if (g_scr.get_window_iv &&
        g_scr.get_window_iv(g_mirror.win58, SCREEN_PROPERTY_RENDER_BUFFER_COUNT, &qcnt) == 0 &&
        qcnt > 0 && qcnt <= MIRROR_MAX_RENDER_BUFS &&
        g_scr.get_window_pv &&
        g_scr.get_window_pv(g_mirror.win58, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)rbufs) == 0 &&
        rbufs[0] != NULL) {
        /* 严格服从 QNX Screen 归还次序：优先直取队首空闲后台缓冲 rbufs[0]（杜绝绕过 rbufs[0] 写穿仍在 LVDS scanout 的缓冲引发单帧黑闪） */
        screen_buffer_t chosen = rbufs[0];
        if (g_mirror.last_posted_buf && chosen == g_mirror.last_posted_buf) {
            for (int r = 1; r < qcnt && rbufs[r] != NULL; r++) {
                if (rbufs[r] != g_mirror.last_posted_buf) {
                    chosen = rbufs[r];
                    break;
                }
            }
        }
        int n = g_mirror.post_buf_count > 0 ? g_mirror.post_buf_count : qcnt;
        if (n > MIRROR_MAX_RENDER_BUFS) n = MIRROR_MAX_RENDER_BUFS;
        for (int i = 0; i < n; i++) {
            if (g_mirror.post_bufs[i] == chosen) {
                g_mirror.post_buf_idx = (i + 1) % n;
                break;
            }
        }
        return chosen;
    }
    int n = g_mirror.post_buf_count > 0 ? g_mirror.post_buf_count : MIRROR_POST_BUFFERS;
    if (n > MIRROR_MAX_RENDER_BUFS) n = MIRROR_MAX_RENDER_BUFS;
    int idx = g_mirror.post_buf_idx % n;
    if (g_mirror.post_bufs[idx] == g_mirror.last_posted_buf && n > 1) {
        idx = (idx + 1) % n;
    }
    g_mirror.post_buf_idx = (idx + 1) % n;
    return g_mirror.post_bufs[idx];
}

static const char *mirror_mode_str(mirror_mode_t m) {
    if (m == MIRROR_MODE_ALWAYS) return "always";
    if (m == MIRROR_MODE_NAV_ONLY) return "nav_only";
    return "off";
}

static void mirror_maybe_log_stats_locked(uint64_t now_ms, int active, const char *reason) {
    if (g_mirror.stat_window_ms == 0ULL) {
        g_mirror.stat_window_ms = now_ms;
        return;
    }
    if (now_ms < g_mirror.stat_window_ms + 5000ULL) return;
    uint64_t dt = now_ms - g_mirror.stat_window_ms;
    uint32_t cf = g_mirror.stat_center_frames;
    uint32_t mf = g_mirror.stat_mirror_frames;
    uint32_t sf = g_mirror.stat_skip_frames;
    uint32_t ef = g_mirror.stat_err_frames;
    uint32_t bc = g_mirror.stat_blit_cnt;
    uint64_t bsum = g_mirror.stat_blit_sum_us;
    uint32_t bmax = g_mirror.stat_blit_max_us;
    int ta = g_mirror.stat_last_touch_active;
    int ty = g_mirror.stat_last_touch_yield;

    g_mirror.stat_window_ms = now_ms;
    g_mirror.stat_center_frames = 0;
    g_mirror.stat_mirror_frames = 0;
    g_mirror.stat_skip_frames = 0;
    g_mirror.stat_err_frames = 0;
    g_mirror.stat_blit_cnt = 0;
    g_mirror.stat_blit_sum_us = 0;
    g_mirror.stat_blit_max_us = 0;

    /* 当镜像关闭且未发生任何镜像或错误活动时，保持原有静默不额外刷屏 */
    if (g_mirror.conf.mode == MIRROR_MODE_OFF && mf == 0u && ef == 0u && !g_mirror.fused) {
        return;
    }

    uint32_t cf10 = (uint32_t)((uint64_t)cf * 10000ULL / dt);
    uint32_t mf10 = (uint32_t)((uint64_t)mf * 10000ULL / dt);
    uint32_t avg_us = (bc > 0u) ? (uint32_t)(bsum / bc) : 0u;
    plog("MirrorStats(5s): mode=%s active=%d reason=%s center_fps=%u.%u mirror_fps=%u.%u "
         "blit_us_avg=%u blit_us_max=%u touch_active=%d touch_yield=%d skip=%u err=%u",
         mirror_mode_str(g_mirror.conf.mode), active, reason ? reason : "ok",
         cf10 / 10u, cf10 % 10u, mf10 / 10u, mf10 % 10u,
         avg_us, bmax, ta, ty, sf, ef);
}

static int is_nav_active_safe(void) {
    pthread_mutex_lock(&g_nav_lock);
    int v = g_nav_active;
    pthread_mutex_unlock(&g_nav_lock);
    return v;
}

static void mirror_handle_post_frame(screen_window_t win, screen_buffer_t src_buf) {
    uint64_t now_ms = mono_ms();
    int nav_act = is_nav_active_safe();
    int dis_act = is_disabled();
    uint64_t last_touch = get_last_touch_ms();
    int need_reaper = 0;

    pthread_mutex_lock(&g_screen_lock);
    if (g_mirror.shutting_down) {
        pthread_mutex_unlock(&g_screen_lock);
        return;
    }

    /* 1. 多窗口与非视频过滤（YV12 视频窗直接锁定为 video_win，避免 HMI/UI 小窗混淆裁切与触发熔断） */
    int b_fmt = -1;
    int b_sz[2] = {0, 0};
    int w_ssz[2] = {0, 0};
    if (g_scr.get_buffer_iv) {
        g_scr.get_buffer_iv(src_buf, SCREEN_PROPERTY_FORMAT, &b_fmt);
        g_scr.get_buffer_iv(src_buf, SCREEN_PROPERTY_BUFFER_SIZE, b_sz);
    }
    if (g_scr.get_window_iv) {
        g_scr.get_window_iv(win, SCREEN_PROPERTY_SOURCE_SIZE, w_ssz);
    }
    if (b_fmt == SCREEN_FORMAT_YV12) {
        g_mirror.video_win = win;
    } else if (g_mirror.video_win != NULL && win != g_mirror.video_win) {
        pthread_mutex_unlock(&g_screen_lock);
        return;
    } else if (g_mirror.video_win == NULL && b_fmt >= 0 && b_fmt != SCREEN_FORMAT_YV12) {
        int guess_w = (w_ssz[0] >= 64) ? w_ssz[0] : b_sz[0];
        int guess_h = (w_ssz[1] >= 64) ? w_ssz[1] : b_sz[1];
        if (guess_w < 640 || guess_h < 360) {
            pthread_mutex_unlock(&g_screen_lock);
            return;
        }
    }

    /* 自动绑定/补拿原厂 context 与中控窗口句柄（若 YV12 窗属于新 context，平滑迁出旧 win58 后换绑） */
    if (!g_mirror.oem_win || (g_mirror.video_win == win && g_mirror.oem_win != win)) {
        g_mirror.oem_win = win;
    }
    if (g_scr.get_window_pv) {
        void *c = NULL;
        if (g_scr.get_window_pv(win, SCREEN_PROPERTY_CONTEXT, &c) == 0 && c) {
            if (!g_mirror.oem_ctx) {
                g_mirror.oem_ctx = (screen_context_t)c;
            } else if ((screen_context_t)c != g_mirror.oem_ctx && b_fmt == SCREEN_FORMAT_YV12) {
                if (g_mirror.win58) mirror_destroy_win58_locked("switch video ctx", 1);
                g_mirror.oem_ctx = (screen_context_t)c;
            }
        }
    }

    g_mirror.stat_center_frames++;
    mirror_load_conf_cached(now_ms);
    int cp_act = mirror_is_carplay_active_now(now_ms);

    if (g_mirror.need_teardown) {
        mirror_destroy_win58_locked("teardown requested", g_mirror.oem_ctx != NULL);
    }

    /* 互锁与开关状态裁决 */
    const char *yield_reason = NULL;
    int yield_code = 0;
    int is_carplay_yield = 0;
    if (dis_act) {
        yield_reason = "probe_disabled"; yield_code = 1;
    } else if (g_mirror.fused) {
        yield_reason = "fused"; yield_code = 2;
    } else if (cp_act) {
        yield_reason = "carplay_active"; yield_code = 3; is_carplay_yield = 1;
    } else if (g_mirror.conf.mode == MIRROR_MODE_OFF) {
        yield_reason = "mirror_off"; yield_code = 4;
    } else if (g_mirror.conf.mode == MIRROR_MODE_NAV_ONLY && !nav_act) {
        yield_reason = "nav_inactive"; yield_code = 5;
    } else if (g_mirror.cached_user_native) {
        yield_reason = "user_native"; yield_code = 6;
    }

    if (yield_reason) {
        if (g_mirror.logged_yield_reason != yield_code && (g_mirror.win58 || g_mirror.rebound_active || cp_act)) {
            plog("Mirror standby/yield: reason=%s", yield_reason);
            g_mirror.logged_yield_reason = yield_code;
        }
        if (is_carplay_yield) {
            /* 必须让位给 CarPlay：只撤自己的 Window 58，绝不发 unhold 踢掉 CarPlay 的 [58,33]！ */
            if (g_mirror.win58) mirror_destroy_win58_locked("yield carplay", g_mirror.oem_ctx != NULL);
            g_mirror.rebound_active = 0;
        } else if (yield_code == 6) {
            /* 车主按方向盘 OK 切到原车地图：仅零开销旁路，不主动 unhold 破坏 Rebind 的 streamHold 切换能力 */
        } else {
            if (g_mirror.rebound_active) mirror_send_rebind(1, g_mirror.cp_shm, NULL);
            if (g_mirror.win58) mirror_destroy_win58_locked(yield_reason, g_mirror.oem_ctx != NULL);
        }
        mirror_maybe_log_stats_locked(now_ms, 0, yield_reason);
        pthread_mutex_unlock(&g_screen_lock);
        return;
    }

    g_mirror.logged_yield_reason = 0;

    /* 查询真实有效源图像分辨率（每帧读取 BUFFER_SIZE 与 SOURCE_SIZE 兼容动态分辨率，绝不使用 dirty_rects） */
    int sw = 0, sh = 0;
    if (b_sz[0] >= 64 && b_sz[1] >= 64) {
        sw = b_sz[0];
        sh = b_sz[1];
        if (w_ssz[0] >= 64 && w_ssz[1] >= 64 && w_ssz[0] <= b_sz[0] && w_ssz[1] <= b_sz[1]) {
            sw = w_ssz[0];
            sh = w_ssz[1];
        }
    } else if (w_ssz[0] >= 64 && w_ssz[1] >= 64) {
        sw = w_ssz[0];
        sh = w_ssz[1];
    } else if (g_enc_w >= 64u && g_enc_h >= 64u) {
        sw = (int)g_enc_w;
        sh = (int)g_enc_h;
    } else if (g_mirror.oem_win_w >= 64 && g_mirror.oem_win_h >= 64) {
        sw = g_mirror.oem_win_w;
        sh = g_mirror.oem_win_h;
    }
    g_mirror.oem_src_w = sw;
    g_mirror.oem_src_h = sh;

    mirror_rect_t sr, dr;
    if (mirror_compute_crop_rect(sw, sh, CLUSTER_OUT_W, CLUSTER_OUT_H, &g_mirror.conf, &sr, &dr) != 0) {
        g_mirror.stat_err_frames++;
        g_mirror.consec_err++;
        mirror_log_src_diag("bad_crop", win, src_buf, NULL, NULL, -1, EINVAL);
        if (g_mirror.consec_err >= MIRROR_FUSE_ERR_THRESH) {
            mirror_trip_fuse_locked("invalid source crop geometry");
        }
        mirror_maybe_log_stats_locked(now_ms, 0, "bad_crop");
        pthread_mutex_unlock(&g_screen_lock);
        return;
    }

    /* 帧率节流与触控避让判定 */
    int ta = 0, ty = 0;
    int allow = mirror_throttle_decide(&g_mirror.last_mirror_post_ms, &g_mirror.prev_touch_yield,
                                       now_ms, last_touch, &g_mirror.conf, &ta, &ty);
    g_mirror.stat_last_touch_active = ta;
    g_mirror.stat_last_touch_yield = ty;
    if (!allow) {
        g_mirror.stat_skip_frames++;
        mirror_maybe_log_stats_locked(now_ms, 1, ty ? "touch_yield" : "fps_cap");
        pthread_mutex_unlock(&g_screen_lock);
        return;
    }

    /* 惰性创建仪表 Window 58 */
    if (!g_mirror.win58 && mirror_ensure_win58_locked() != 0) {
        g_mirror.stat_err_frames++;
        g_mirror.consec_err++;
        mirror_log_src_diag("win58_init", win, src_buf, &sr, &dr, -1, errno);
        if (g_mirror.consec_err >= MIRROR_FUSE_ERR_THRESH) {
            mirror_trip_fuse_locked("win58 creation failed x3");
        }
        mirror_maybe_log_stats_locked(now_ms, 0, "win58_fail");
        pthread_mutex_unlock(&g_screen_lock);
        return;
    }

    /* 若热切投放区域 (dr) 变化，标记所有三缓冲需后台清黑（每帧只清将写入的后台块，零黑闪无残影） */
    if (g_mirror.has_last_dst_rect &&
        (g_mirror.last_dst_rect.x != dr.x || g_mirror.last_dst_rect.y != dr.y ||
         g_mirror.last_dst_rect.w != dr.w || g_mirror.last_dst_rect.h != dr.h)) {
        int nbuf = g_mirror.post_buf_count;
        if (nbuf <= 0 || nbuf > MIRROR_MAX_RENDER_BUFS) nbuf = MIRROR_POST_BUFFERS;
        g_mirror.clear_buf_mask = (1u << (unsigned)nbuf) - 1u;
        plog("Mirror dst rect changed -> (%d,%d,%d,%d), scheduled clean clear for %d bufs",
             dr.x, dr.y, dr.w, dr.h, nbuf);
    }
    g_mirror.last_dst_rect = dr;
    g_mirror.has_last_dst_rect = 1;

    screen_buffer_t dst_buf = mirror_pick_render_buf_locked();
    if (!dst_buf || !g_scr.blit || !g_scr.post_window) {
        g_mirror.stat_err_frames++;
        g_mirror.consec_err++;
        if (g_mirror.consec_err >= MIRROR_FUSE_ERR_THRESH) {
            mirror_trip_fuse_locked("missing screen_blit/dst_buf");
        }
        mirror_maybe_log_stats_locked(now_ms, 0, "no_buf");
        pthread_mutex_unlock(&g_screen_lock);
        return;
    }

    if (g_mirror.clear_buf_mask != 0u) {
        int matched = 0;
        for (int i = 0; i < g_mirror.post_buf_count && i < MIRROR_MAX_RENDER_BUFS; i++) {
            if (g_mirror.post_bufs[i] == dst_buf) {
                matched = 1;
                if ((g_mirror.clear_buf_mask & (1u << (unsigned)i)) != 0u) {
                    mirror_clear_buf_margins_locked(dst_buf, &dr);
                    g_mirror.clear_buf_mask &= ~(1u << (unsigned)i);
                }
                break;
            }
        }
        if (!matched) {
            mirror_clear_buf_margins_locked(dst_buf, &dr);
        }
    }

    int attribs[] = {
        SCREEN_BLIT_SOURCE_X,           sr.x,
        SCREEN_BLIT_SOURCE_Y,           sr.y,
        SCREEN_BLIT_SOURCE_WIDTH,       sr.w,
        SCREEN_BLIT_SOURCE_HEIGHT,      sr.h,
        SCREEN_BLIT_DESTINATION_X,      dr.x,
        SCREEN_BLIT_DESTINATION_Y,      dr.y,
        SCREEN_BLIT_DESTINATION_WIDTH,  dr.w,
        SCREEN_BLIT_DESTINATION_HEIGHT, dr.h,
        SCREEN_BLIT_SCALE_QUALITY,      SCREEN_QUALITY_NORMAL,
        SCREEN_BLIT_END
    };

    uint64_t t0 = mono_us();
    int brc = g_scr.blit(g_mirror.oem_ctx, dst_buf, src_buf, attribs);
    int blit_err = errno;
    int frc = 0;
    if (brc == 0) {
        if (g_scr.flush_blits) {
            do { frc = g_scr.flush_blits(g_mirror.oem_ctx, SCREEN_WAIT_IDLE); } while (frc < 0 && errno == EINTR);
        } else if (g_scr.flush_context) {
            do { frc = g_scr.flush_context(g_mirror.oem_ctx, SCREEN_WAIT_IDLE); } while (frc < 0 && errno == EINTR);
        }
        if (frc != 0) blit_err = errno;
    }
    uint64_t t1 = mono_us();

    if (brc != 0 || frc != 0) {
        g_mirror.stat_err_frames++;
        g_mirror.consec_err++;
        mirror_log_src_diag(brc != 0 ? "screen_blit" : "flush_blits",
                            win, src_buf, &sr, &dr, brc != 0 ? brc : frc, blit_err);
        if (g_mirror.consec_err >= MIRROR_FUSE_ERR_THRESH) {
            mirror_trip_fuse_locked(brc != 0 ? "screen_blit failed x3" : "flush_blits failed x3");
        }
        mirror_maybe_log_stats_locked(now_ms, 0, "blit_err");
        pthread_mutex_unlock(&g_screen_lock);
        return;
    }

    uint32_t bus = (t1 >= t0) ? (uint32_t)(t1 - t0) : 0u;
    g_mirror.stat_blit_cnt++;
    g_mirror.stat_blit_sum_us += bus;
    if (bus > g_mirror.stat_blit_max_us) g_mirror.stat_blit_max_us = bus;

    int dd[4] = { 0, 0, CLUSTER_OUT_W, CLUSTER_OUT_H };
    int prc = g_scr.post_window(g_mirror.win58, dst_buf, 1, dd, 0);
    if (prc != 0) {
        int perr = errno;
        g_mirror.stat_err_frames++;
        g_mirror.consec_err++;
        mirror_log_src_diag("post_win58", win, src_buf, &sr, &dr, prc, perr);
        if (g_mirror.consec_err >= MIRROR_FUSE_ERR_THRESH) {
            mirror_trip_fuse_locked("screen_post_window(58) failed x3");
        }
        mirror_maybe_log_stats_locked(now_ms, 0, "post_err");
        pthread_mutex_unlock(&g_screen_lock);
        return;
    }
    if (g_scr.flush_context) g_scr.flush_context(g_mirror.oem_ctx, 0);

    g_mirror.last_posted_buf = dst_buf;
    g_mirror.consec_err = 0;
    g_mirror.stat_mirror_frames++;

    if (!g_mirror.logged_first_ok) {
        g_mirror.logged_first_ok = 1;
        mirror_log_src_diag("first_frame_ok", win, src_buf, &sr, &dr, 0, 0);
    }
    /* 确保首帧渲染画面已入显后再下发 hold58,33;rate30 切屏，杜绝黑屏或加载失败弹窗 */
    if (!g_mirror.rebound_active) {
        mirror_send_rebind(0, NULL, &need_reaper);
    }

    mirror_maybe_log_stats_locked(now_ms, 1, "ok");
    pthread_mutex_unlock(&g_screen_lock);
    if (need_reaper) ensure_exit_reaper();
}

/* ---- 进程门禁：绝不误伤非 /carlife/carlife 进程 ---- */
#ifndef HOST_PROBE_TEST
static int is_carlife_process(void) {
    static volatile int g_proc_checked = -1;
    int cached = g_proc_checked;
    if (cached >= 0) return cached;
    char exe[256];
    int fd = open("/proc/self/exefile", O_RDONLY);
    if (fd < 0) return 1;
    ssize_t n = read(fd, exe, sizeof(exe) - 1u);
    close(fd);
    if (n <= 0) return 1;
    exe[n] = '\0';
    const char *base = strrchr(exe, '/');
    base = base ? (base + 1) : exe;
    int ok = (strcmp(base, "carlife") == 0) ? 1 : 0;
    g_proc_checked = ok;
    return ok;
}
#else
static int is_carlife_process(void) { return 1; }
#endif

/* ---- QNX Screen PLT Hook 导出函数（共 8 个，仅观测与零开销旁路抄帧）---- */

EXPORT int screen_create_context(screen_context_t *pctx, int flags) {
    mirror_resolve_screen_api();
    if (!g_scr.create_context) return -1;
    int rc = g_scr.create_context(pctx, flags);
    if (rc == 0 && pctx && *pctx && is_carlife_process()) {
        pthread_mutex_lock(&g_screen_lock);
        if (!g_mirror.oem_ctx) g_mirror.oem_ctx = *pctx;
        g_mirror.shutting_down = 0;
        pthread_mutex_unlock(&g_screen_lock);
        plog("Hook screen_create_context: ctx=%p flags=%d", (void *)*pctx, flags);
    }
    return rc;
}

EXPORT int screen_destroy_context(screen_context_t ctx) {
    mirror_resolve_screen_api();
    if (!g_scr.destroy_context) return -1;
    if (ctx && is_carlife_process()) {
        plog("Hook screen_destroy_context: ctx=%p", (void *)ctx);
        pthread_mutex_lock(&g_screen_lock);
        if (ctx == g_mirror.oem_ctx) {
            if (g_mirror.win58) mirror_destroy_win58_locked("oem_ctx destroying", 1);
            if (g_mirror.rebound_active) mirror_send_rebind(1, g_mirror.cp_shm, NULL);
            g_mirror.oem_ctx = NULL;
            g_mirror.oem_win = NULL;
            g_mirror.video_win = NULL;
            g_mirror.oem_fmt = 0;
            g_mirror.oem_usage = 0;
            g_mirror.oem_win_w = 0;
            g_mirror.oem_win_h = 0;
            g_mirror.oem_src_w = 0;
            g_mirror.oem_src_h = 0;
        }
        pthread_mutex_unlock(&g_screen_lock);
    }
    return g_scr.destroy_context(ctx);
}

EXPORT int screen_create_window_type(screen_window_t *pwin, screen_context_t ctx, int type) {
    mirror_resolve_screen_api();
    if (!g_scr.create_window_type) {
        plog("Hook screen_create_window_type ERR: real fn NULL");
        return -1;
    }
    int rc = g_scr.create_window_type(pwin, ctx, type);
    if (is_carlife_process()) {
        if (rc == 0 && pwin && *pwin) {
            pthread_mutex_lock(&g_screen_lock);
            if (!g_mirror.oem_ctx && ctx) g_mirror.oem_ctx = ctx;
            if (!g_mirror.oem_win) g_mirror.oem_win = *pwin;
            pthread_mutex_unlock(&g_screen_lock);
            plog("Hook screen_create_window_type: win=%p ctx=%p type=%d", (void *)*pwin, (void *)ctx, type);
        } else {
            plog("Hook screen_create_window_type FAIL: rc=%d errno=%d ctx=%p type=%d", rc, errno, (void *)ctx, type);
        }
    }
    return rc;
}

EXPORT int screen_create_window(screen_window_t *pwin, screen_context_t ctx) {
    mirror_resolve_screen_api();
    if (!g_scr.create_window) return -1;
    int rc = g_scr.create_window(pwin, ctx);
    if (rc == 0 && pwin && *pwin && is_carlife_process()) {
        pthread_mutex_lock(&g_screen_lock);
        if (!g_mirror.oem_ctx && ctx) g_mirror.oem_ctx = ctx;
        if (!g_mirror.oem_win) g_mirror.oem_win = *pwin;
        pthread_mutex_unlock(&g_screen_lock);
        plog("Hook screen_create_window: win=%p ctx=%p", (void *)*pwin, (void *)ctx);
    }
    return rc;
}

EXPORT int screen_destroy_window(screen_window_t win) {
    mirror_resolve_screen_api();
    if (!g_scr.destroy_window) return -1;
    if (win && is_carlife_process()) {
        pthread_mutex_lock(&g_screen_lock);
        int is_main = (win == g_mirror.video_win || (g_mirror.video_win == NULL && win == g_mirror.oem_win));
        if (win == g_mirror.oem_win) g_mirror.oem_win = NULL;
        if (win == g_mirror.video_win) g_mirror.video_win = NULL;
        if (is_main) {
            if (g_mirror.win58) mirror_destroy_win58_locked("oem_win destroying", g_mirror.oem_ctx != NULL);
            if (g_mirror.rebound_active) mirror_send_rebind(1, g_mirror.cp_shm, NULL);
            g_mirror.oem_fmt = 0;
            g_mirror.oem_usage = 0;
            g_mirror.oem_win_w = 0;
            g_mirror.oem_win_h = 0;
            g_mirror.oem_src_w = 0;
            g_mirror.oem_src_h = 0;
        }
        pthread_mutex_unlock(&g_screen_lock);
    }
    return g_scr.destroy_window(win);
}

EXPORT int screen_set_window_property_iv(screen_window_t win, int pname, const int *param) {
    mirror_resolve_screen_api();
    if (!g_scr.set_window_iv) return -1;

    int is_carlife = is_carlife_process();
    if (!is_carlife) {
        return g_scr.set_window_iv(win, pname, param);
    }

    int mod_val = 0;
    const int *use_param = param;
    char ubuf[32];
    ubuf[0] = '\0';
    int want_usage_fix = (win && param && pname == SCREEN_PROPERTY_USAGE && file_exists(MIRROR_USAGE_FIX_TMP));
    if (want_usage_fix) {
        mirror_read_small_file(MIRROR_USAGE_FIX_TMP, ubuf, sizeof(ubuf));
    }

    pthread_mutex_lock(&g_screen_lock);
    int not_win58 = (win != NULL && win != g_mirror.win58);
    if (not_win58 && want_usage_fix) {
        mod_val = *param;
        if (strstr(ubuf, "read") != NULL && strstr(ubuf, "native") == NULL) {
            mod_val |= SCREEN_USAGE_READ;
        } else if (strstr(ubuf, "native") != NULL && strstr(ubuf, "read") == NULL) {
            mod_val |= SCREEN_USAGE_NATIVE;
        } else {
            mod_val |= (SCREEN_USAGE_READ | SCREEN_USAGE_NATIVE);
        }
        use_param = &mod_val;
    }

    int rc = g_scr.set_window_iv(win, pname, use_param);
    if (rc == 0 && not_win58 && use_param) {
        if (pname == SCREEN_PROPERTY_FORMAT && *use_param == SCREEN_FORMAT_YV12) {
            g_mirror.video_win = win;
            g_mirror.oem_win = win;
        }
        int track = (win == g_mirror.video_win || (g_mirror.video_win == NULL && win == g_mirror.oem_win));
        if (track) {
            if (pname == SCREEN_PROPERTY_USAGE) g_mirror.oem_usage = *use_param;
            else if (pname == SCREEN_PROPERTY_FORMAT) g_mirror.oem_fmt = *use_param;
            else if (pname == SCREEN_PROPERTY_BUFFER_SIZE || pname == SCREEN_PROPERTY_SIZE) {
                g_mirror.oem_win_w = use_param[0];
                g_mirror.oem_win_h = use_param[1];
            } else if (pname == SCREEN_PROPERTY_SOURCE_SIZE) {
                if (use_param[0] >= 64 && use_param[1] >= 64) {
                    g_mirror.oem_src_w = use_param[0];
                    g_mirror.oem_src_h = use_param[1];
                }
            }
        }
    }
    pthread_mutex_unlock(&g_screen_lock);

    if (rc == 0 && not_win58 && want_usage_fix && param) {
        plog("Hook USAGE override on win=%p: 0x%x -> 0x%x",
             (void *)win, (unsigned)*param, (unsigned)mod_val);
    }
    return rc;
}

EXPORT int screen_create_window_buffers(screen_window_t win, int count) {
    mirror_resolve_screen_api();
    if (!g_scr.create_window_buffers) return -1;
    if (!is_carlife_process()) return g_scr.create_window_buffers(win, count);

    pthread_mutex_lock(&g_screen_lock);
    int rc = g_scr.create_window_buffers(win, count);
    int not_win58 = (win != NULL && win != g_mirror.win58);
    int fmt = g_mirror.oem_fmt;
    int usage = g_mirror.oem_usage;
    int ww = g_mirror.oem_win_w;
    int wh = g_mirror.oem_win_h;
    pthread_mutex_unlock(&g_screen_lock);

    if (rc == 0 && not_win58) {
        plog("Hook screen_create_window_buffers: win=%p count=%d fmt=%d usage=0x%x size=%dx%d",
             (void *)win, count, fmt, (unsigned)usage, ww, wh);
    }
    return rc;
}

static void mirror_pre_post_snapshot(screen_window_t win, int *out_is_win58, int *out_preblit) {
    pthread_mutex_lock(&g_screen_lock);
    *out_is_win58 = (win != NULL && win == g_mirror.win58) ? 1 : 0;
    *out_preblit = g_mirror.preblit_cached;
    pthread_mutex_unlock(&g_screen_lock);
}

EXPORT int screen_post_window(screen_window_t win, screen_buffer_t buf, int count,
                              const int *dirty_rects, int flags) {
    mirror_resolve_screen_api();
    if (!g_scr.post_window) return -1;
    if (!is_carlife_process()) {
        return g_scr.post_window(win, buf, count, dirty_rects, flags);
    }

    int is_win58 = 0, preblit = 0;
    mirror_pre_post_snapshot(win, &is_win58, &preblit);
    if (is_win58) {
        return g_scr.post_window(win, buf, count, dirty_rects, flags);
    }

    if (preblit && win && buf && count > 0) {
        mirror_handle_post_frame(win, buf);
        return g_scr.post_window(win, buf, count, dirty_rects, flags);
    }

    /* 第一红线：先放行原厂提交中控画面，确保中控 0 延迟 */
    int rc = g_scr.post_window(win, buf, count, dirty_rects, flags);
    if (rc != 0 || !win || !buf || count <= 0) {
        return rc;
    }

    mirror_handle_post_frame(win, buf);
    return rc;
}

/* ---- 阶段一原有业务：HUD 状态写入、Protobuf 护盾与回调 ---- */

static void publish_carlife_nav_locked(int active, uint32_t iap_type, uint32_t jtype,
                                       const char *desc, const char *road,
                                       uint32_t dist_to_man, uint32_t dist_rem, uint32_t time_rem) {
    g_nav_active = active ? 1 : 0;
    g_last_navi_ms = active ? mono_ms() : 0ULL;
    if (file_exists(HUD_OFF_TMP)) return;
    char buf[2048];
    int n = 0;
    if (!active) {
        n = snprintf(buf, sizeof(buf),
            "@cluster_cp\n"
            "session_active:b:false\n"
            "route_state:n:0\n"
            "source_name:s:百度CarLife\n"
            "source_supports_rg:n:1\n"
            "slot_count:n:0\n"
            "current_slot:n:-1\n"
            "lane_active:b:false\n");
    } else {
        n = snprintf(buf, sizeof(buf),
            "@cluster_cp\n"
            "session_active:b:true\n"
            "route_state:n:1\n"
            "destination:s:\n"
            "current_road:s:\n"
            "source_name:s:百度CarLife\n"
            "distance_remaining:n:%u\n"
            "time_remaining:n:%u\n"
            "eta:n:0\n"
            "distance_units:n:0\n"
            "source_supports_rg:n:1\n"
            "dist_to_maneuver:n:%u\n"
            "dist_to_maneuver_units:n:0\n"
            "lane_guidance_showing:n:0\n"
            "slot_0_iap_idx:n:0\n"
            "slot_0_type:n:%u\n"
            "slot_0_description:s:%s\n"
            "slot_0_road:s:%s\n"
            "slot_0_distance:n:%u\n"
            "slot_0_driving_side:n:0\n"
            "slot_0_junction_type:n:%u\n"
            "slot_0_exit_angle:n:1000\n"
            "slot_0_exit_info:s:\n"
            "slot_0_junction_angles:s:\n"
            "slot_count:n:1\n"
            "current_slot:n:0\n"
            "lane_active:b:false\n",
            (unsigned)dist_rem, (unsigned)time_rem, (unsigned)dist_to_man,
            (unsigned)iap_type, desc ? desc : "", road ? road : "",
            (unsigned)dist_to_man, (unsigned)jtype);
    }
    if (n > 0 && (size_t)n < sizeof(buf)) {
        write_state_atomic(STATE_PATH, buf, (size_t)n);
        g_we_own_state = active ? 1 : 0;
    }
}

static void publish_carlife_nav(int active, uint32_t iap_type, uint32_t jtype,
                                const char *desc, const char *road,
                                uint32_t dist_to_man, uint32_t dist_rem, uint32_t time_rem) {
    int need_reaper = 0;
    pthread_mutex_lock(&g_nav_lock);
    publish_carlife_nav_locked(active, iap_type, jtype, desc, road, dist_to_man, dist_rem, time_rem);
    if (active && !file_exists(HUD_OFF_TMP)) need_reaper = 1;
    pthread_mutex_unlock(&g_nav_lock);
    if (need_reaper) ensure_exit_reaper();
}

/* ---- 零崩溃原生 Protobuf Wire 解析器：直接解析 0x00010030 (NaviNextTurnInfo) ---- */

static int pb_read_varint(const uint8_t *buf, uint32_t len, uint32_t *pos, uint64_t *out) {
    uint64_t val = 0;
    unsigned shift = 0;
    while (*pos < len && shift < 64u) {
        uint8_t b = buf[(*pos)++];
        val |= (uint64_t)(b & 0x7Fu) << shift;
        if ((b & 0x80u) == 0) {
            *out = val;
            return 1;
        }
        shift += 7u;
    }
    return 0;
}

static void handle_raw_navi_next_turn(const uint8_t *buf, uint32_t len) {
    uint32_t pos = 0;
    uint32_t action = 0, next_turn = 0, total_dist = 0, rem_dist = 0, time_rem = 0;
    uint32_t field_cnt = 0;
    uint32_t icon_len = 0;
    char road[192];
    road[0] = '\0';

    while (pos < len) {
        uint64_t tag = 0;
        if (!pb_read_varint(buf, len, &pos, &tag)) break;
        uint32_t fnum = (uint32_t)(tag >> 3);
        uint32_t wire = (uint32_t)(tag & 7u);
        field_cnt++;

        if (wire == 0u) {
            uint64_t v = 0;
            if (!pb_read_varint(buf, len, &pos, &v)) break;
            if (fnum == 1u) action = (uint32_t)v;
            else if (fnum == 2u) next_turn = (uint32_t)v;
            else if (fnum == 4u) total_dist = (uint32_t)v;
            else if (fnum == 5u) rem_dist = (uint32_t)v;
            else if (fnum == 6u) time_rem = (uint32_t)v;
        } else if (wire == 2u) {
            uint64_t slen = 0;
            if (!pb_read_varint(buf, len, &pos, &slen)) break;
            if (slen > (uint64_t)(len - pos)) break;
            if (fnum == 3u) {
                sanitize_str(road, sizeof(road), (const char *)(buf + pos), (size_t)slen);
            } else if (fnum == 6u) {
                icon_len = (uint32_t)slen;
            }
            pos += (uint32_t)slen;
        } else if (wire == 1u) {
            if (len - pos < 8u) break;
            pos += 8u;
        } else if (wire == 5u) {
            if (len - pos < 4u) break;
            pos += 4u;
        } else {
            break;
        }
    }

    uint32_t iap_type = 0, jtype = 0;
    const char *desc = "";
    map_carlife_turn_to_iap2(next_turn, &iap_type, &jtype, &desc);

    uint32_t dist_to_man = (rem_dist > 0u) ? rem_dist : total_dist;
    uint32_t dist_rem = (total_dist >= dist_to_man) ? total_dist : dist_to_man;

    if (g_navi_log_cnt < 80u || action == 1u || action == 3u) {
        g_navi_log_cnt++;
        plog("NaviNextTurn(raw %uB): act=%u rawTurn=%u->iap2=%u(jt=%u) road='%s' f4=%um f5=%um t=%us icon=%uB",
             len, action, next_turn, iap_type, jtype, road, total_dist, rem_dist, time_rem, icon_len);
    }

    int ended = (action == 3u && field_cnt == 1u) ||
                (action == 3u && next_turn == 0u && dist_to_man == 0u) ||
                (next_turn == 24u && dist_to_man == 0u);
    if (ended) {
        publish_carlife_nav(0, 0, 0, "", "", 0, 0, 0);
    } else {
        publish_carlife_nav(1, iap_type, jtype, desc, road, dist_to_man, dist_rem, time_rem);
    }
}

static int clear_owned_nav_if_needed(void) {
    int cleared = 0;
    pthread_mutex_lock(&g_nav_lock);
    if (g_we_own_state || g_nav_active) {
        publish_carlife_nav_locked(0, 0, 0, "", "", 0, 0, 0);
        cleared = 1;
    }
    pthread_mutex_unlock(&g_nav_lock);
    return cleared;
}

/* 断线/退导航时立即清空本库写入的 HUD 导航状态与仪表镜像占用 */
static void clear_owned_outputs(const char *reason) {
    if (clear_owned_nav_if_needed()) {
        plog("cleared HUD/cluster nav state (%s)", reason);
    }
    pthread_mutex_lock(&g_screen_lock);
    g_mirror.need_teardown = 1;
    if (strcmp(reason, "process exit") == 0) {
        g_mirror.shutting_down = 1;
        if (g_mirror.win58) {
            mirror_destroy_win58_locked(reason, g_mirror.oem_ctx != NULL);
        }
    }
    if (g_mirror.rebound_active) {
        mirror_send_rebind(1, g_mirror.cp_shm, NULL);
    }
    pthread_mutex_unlock(&g_screen_lock);
}

/* 启动时若 /tmp/cluster_cp.state 或 /tmp/vwcn_rebind 残留上次被 SIGKILL 的 CarLife 状态，主动清掉（绝不碰 CarPlay） */
static void clear_stale_carlife_state_on_boot(void) {
    pthread_mutex_lock(&g_nav_lock);
    FILE *f = fopen(STATE_PATH, "r");
    if (f) {
        char buf[1024];
        size_t n = fread(buf, 1, sizeof(buf) - 1u, f);
        fclose(f);
        buf[n] = '\0';
        if (strstr(buf, "百度CarLife") != NULL && strstr(buf, "session_active:b:true") != NULL) {
            publish_carlife_nav_locked(0, 0, 0, "", "", 0, 0, 0);
            plog("cleared stale CarLife HUD state left from previous session");
        }
    }
    pthread_mutex_unlock(&g_nav_lock);

    char rbuf[256];
    mirror_read_small_file(VWCN_REBIND_PATH, rbuf, sizeof(rbuf));
    if (strstr(rbuf, "#clzhold-") != NULL) {
        mirror_send_rebind(1, NULL, NULL);
        plog("cleared stale CarLife #clzhold rebind state on boot");
    }
    unlink(MIRROR_ACTIVE_TMP);
}

/* 判断该控制通道消息号是否属于 2016 libcarlifevehicle.so 绝对安全可解析的白名单 */
static int is_safe_legacy_cmd(uint32_t type) {
    switch (type) {
        case 0x00010002u: /* PROTOCOL_VERSION_MATCH_STATUS */
        case 0x00010004u: /* MD_INFO */
        case 0x00010006u: /* MD_BT_PAIR_INFO */
        case 0x00010008u: /* VIDEO_ENCODER_INIT_DONE */
        case 0x0001000Du: /* VIDEO_ENCODER_FRAME_RATE_CHANGE_DONE */
        case 0x00010014u: /* TELE_INCOMING */
        case 0x00010015u: /* TELE_OUTGOING */
        case 0x00010016u: /* TELE_IDLE */
        case 0x00010017u: /* TELE_INCALLING */
        case 0x00010018u: /* SCREEN_ON */
        case 0x00010019u: /* SCREEN_OFF */
        case 0x0001001Au: /* SCREEN_USERPRESENT */
        case 0x0001001Bu: /* FOREGROUND */
        case 0x0001001Cu: /* BACKGROUND */
        case 0x00010021u: /* GO_TO_DESKTOP */
        case 0x00010022u: /* MIC_RECORD_WAKEUP_START */
        case 0x00010023u: /* MIC_RECORD_END */
        case 0x00010024u: /* MIC_RECORD_RECOG_START */
        case 0x00010026u: /* MODULE_STATUS */
        case 0x00010035u: /* MEDIA_INFO */
        case 0x00010036u: /* MEDIA_PROGRESS_BAR */
        case 0x00010037u: /* CONNECT_EXCEPTION */
        case 0x00010038u: /* REQUEST_GO_TO_FOREGROUND */
        case 0x00010039u: /* UI_ACTION_SOUND */
        case 0x00010040u: /* BT_HFP_REQUEST */
        case 0x00010044u: /* CARLIFE_DATA_SUBSCRIBE_DONE */
        case 0x00010047u: /* NAVI_ASSITANTGUIDE_INFO */
        case 0x00010049u: /* MD_AUTHEN_RESPONSE */
        case 0x0001004Bu: /* MD_AUTHEN_RESULT */
        case 0x0001004Cu: /* GO_TO_FOREGROUND_RESPONSE */
        case 0x0001004Du: /* START_BT_AUTOPAIR_REQUEST */
        case 0x0001004Fu: /* BT_HFP_STATUS_REQUEST */
        case 0x00010051u: /* MD_FEATURE_CONFIG_REQUEST */
        case 0x00010054u: /* BT_IDENTIFY_RESULT_IND */
            return 1;
        default:
            return 0;
    }
}

/* 2016 libcarlifevehicle.so 控制通道防崩护盾 */
EXPORT int _ZN15CConnectManager11readCmdDataEPhj(void *self, unsigned char *buf, unsigned int len) {
    static fn_rw_cmd_t real_fn = NULL;
    if (!real_fn) real_fn = (fn_rw_cmd_t)dlsym(RTLD_NEXT, "_ZN15CConnectManager11readCmdDataEPhj");
    if (!real_fn) return 0;

    if (is_disabled()) {
        return real_fn(self, buf, len);
    }

    if (g_pass_body_rem > 0u) {
        int ok = real_fn(self, buf, len);
        if (!ok) {
            g_pass_body_rem = 0u;
            clear_owned_outputs("cmd body disconnect");
            return 0;
        }
        g_pass_body_rem = (len >= g_pass_body_rem) ? 0u : (g_pass_body_rem - len);
        return 1;
    }

    if (len != 8u || !buf) {
        int ok = real_fn(self, buf, len);
        if (!ok) clear_owned_outputs("cmd raw disconnect");
        return ok;
    }

    for (;;) {
        int ok = real_fn(self, buf, 8u);
        if (!ok) {
            clear_owned_outputs("cmd head disconnect");
            return 0;
        }

        uint32_t sz = ((uint32_t)buf[0] << 8) | (uint32_t)buf[1];
        uint32_t type = ((uint32_t)buf[4] << 24) | ((uint32_t)buf[5] << 16) |
                        ((uint32_t)buf[6] << 8)  | (uint32_t)buf[7];

        if (is_safe_legacy_cmd(type) && sz <= sizeof(g_cmd_scratch)) {
            g_pass_body_rem = sz;
            return 1;
        }

        if (sz > 0u) {
            if (sz <= sizeof(g_cmd_scratch)) {
                if (!real_fn(self, g_cmd_scratch, sz)) {
                    clear_owned_outputs("cmd shield body disconnect");
                    return 0;
                }
            } else {
                uint32_t rem = sz;
                while (rem > 0u) {
                    uint32_t chunk = (rem > sizeof(g_cmd_scratch)) ? (uint32_t)sizeof(g_cmd_scratch) : rem;
                    if (!real_fn(self, g_cmd_scratch, chunk)) {
                        clear_owned_outputs("cmd shield chunk disconnect");
                        return 0;
                    }
                    rem -= chunk;
                }
            }
        }

        if (type == MSG_CMD_NAVI_NEXT_TURN_INFO && sz > 0u && sz <= sizeof(g_cmd_scratch)) {
            handle_raw_navi_next_turn(g_cmd_scratch, sz);
        } else if (g_shield_log_cnt < 30u) {
            g_shield_log_cnt++;
            plog("CmdShield absorbed msg=0x%08x len=%u (head=%02x %02x %02x %02x)",
                 type, sz,
                 sz > 0 ? g_cmd_scratch[0] : 0, sz > 1 ? g_cmd_scratch[1] : 0,
                 sz > 2 ? g_cmd_scratch[2] : 0, sz > 3 ? g_cmd_scratch[3] : 0);
        }
    }
}

/* ---- 后台会话辅助线程：帧率解锁 + HUD 订阅 + 热调监控 + 镜像停播兜底 ---- */

static void wrapped_sub_done(cl_sub_info_list_t *list) {
    if (!list) return;
    uint32_t mask = 0;
    cl_sub_info_t *cur = list->pMobileCarLifeInfo;
    for (uint32_t i = 0; i < list->cnt && cur && i < 16u; i++) {
        plog("CarLifeDataSubscribeDone[%u]: moduleID=%u support=%u freq=%u",
             i, cur->moduleID, (unsigned)cur->supportFlag, cur->frequency);
        if (cur->supportFlag && cur->moduleID < 32u) {
            mask |= (1u << cur->moduleID);
        }
        cur = cur->pNext;
    }
    if (mask != 0) g_sub_supported_mask = mask;
    g_sub_done_received = 1;
}

static void wrapped_navi_assist(cl_navi_assist_t *p) {
    if (!p || is_disabled()) return;
    if (g_assist_log_cnt < 30u) {
        g_assist_log_cnt++;
        plog("NaviAssist: action=%u type=%u sign=%u rem=%um tot=%um speed=%u",
             p->action, p->assistantType, p->trafficSignType,
             p->remainDistance, p->totalDistance, p->cameraSpeed);
    }
}

static void wrapped_fps_done(cl_fps_change_t *p) {
    if (p) {
        plog("VideoEncoderFrameRateChangeDone from phone: %ufps", p->frameRate);
    }
    if (g_orig_fps_done_cb) g_orig_fps_done_cb(p);
}

static void register_extra_callbacks(void) {
    static fn_get_inst_t cl_get_inst = NULL;
    static fn_reg_sub_done_t reg_sub = NULL;
    static fn_reg_assist_t reg_assist = NULL;
    static fn_reg_fps_done_t reg_fps = NULL;
    if (!cl_get_inst) cl_get_inst = (fn_get_inst_t)dlsym(RTLD_DEFAULT, "_ZN11CCarLifeLib11getInstanceEv");
    if (!reg_sub) reg_sub = (fn_reg_sub_done_t)dlsym(RTLD_DEFAULT, "_ZN11CCarLifeLib35cmdRegisterCarLifeDataSubscribeDoneEPFvP30SubscribeMobileCarLifeInfoListE");
    if (!reg_assist) reg_assist = (fn_reg_assist_t)dlsym(RTLD_DEFAULT, "_ZN11CCarLifeLib33cmdRegisterNaviAssistantGuideInfoEPFvP21NaviAssitantGuideInfoE");
    if (!reg_fps) reg_fps = (fn_reg_fps_done_t)dlsym(RTLD_DEFAULT, "_ZN11CCarLifeLib42cmdRegisterVideoEncoderFrameRateChangeDoneEPFvP31VideoEncoderFrameRateChangeDoneE");
    void *inst = g_carlife_lib_self ? g_carlife_lib_self : (cl_get_inst ? cl_get_inst() : NULL);
    if (!inst) return;
    if (reg_sub) reg_sub(inst, wrapped_sub_done);
    if (reg_assist) reg_assist(inst, wrapped_navi_assist);
    if (reg_fps && !g_orig_fps_done_cb) reg_fps(inst, wrapped_fps_done);
}

static void mirror_worker_tick(void) {
    uint64_t now = mono_ms();
    int nav_act = is_nav_active_safe();
    int dis_act = is_disabled();
    pthread_mutex_lock(&g_screen_lock);
    if (g_mirror.rebound_active || g_mirror.win58) {
        g_mirror.last_conf_ms = 0ULL;
        mirror_load_conf_cached(now);
        int cp_act = mirror_is_carplay_active_now(now);
        if (cp_act) {
            g_mirror.rebound_active = 0;
            g_mirror.need_teardown = 1;
            plog("worker: CarPlay active -> yielded mirror without unhold");
        } else if (dis_act || g_mirror.fused ||
                   g_mirror.conf.mode == MIRROR_MODE_OFF ||
                   (g_mirror.conf.mode == MIRROR_MODE_NAV_ONLY && !nav_act)) {
            g_mirror.need_teardown = 1;
            if (g_mirror.rebound_active) {
                mirror_send_rebind(1, g_mirror.cp_shm, NULL);
            }
        }
    }
    pthread_mutex_unlock(&g_screen_lock);
}

static void *session_worker_thread(void *arg) {
    int my_gen = (int)(intptr_t)arg;
    plog("session_worker started (gen=%d)", my_gen);

    /* 1. 编码器稳定后下发真帧率指令 98316 */
    usleep(500000);
    if (g_session_gen != my_gen || is_disabled()) return NULL;
    if (!g_keep_view && g_req_fps >= 3u) {
        send_fps_change(g_req_fps);
    }

    /* 2. 发起 HUD 导航数据订阅：0x18043 -> 0x10044 -> 0x18045 */
    if (!file_exists(HUD_OFF_TMP)) {
        usleep(300000);
        if (g_session_gen != my_gen || is_disabled()) return NULL;
        g_sub_done_received = 0;
        g_sub_supported_mask = 0x1u;
        send_hud_subscribe_cmd(MSG_CMD_CARLIFE_DATA_SUBSCRIBE, 0x3u);

        for (int i = 0; i < 20; i++) {
            usleep(100000);
            if (g_session_gen != my_gen || is_disabled()) return NULL;
            if (g_sub_done_received) break;
        }
        plog("HUD subscribe reply received=%d mask=0x%x -> sending START",
             g_sub_done_received, g_sub_supported_mask);
        send_hud_subscribe_cmd(MSG_CMD_CARLIFE_DATA_SUBSCRIBE_START, g_sub_supported_mask);
    }

    /* 3. 若首轮仍被降档则补发一次无痛二次初始化 */
    usleep(1200000);
    if (!g_keep_view && g_session_gen == my_gen && !is_disabled() && !g_reinit_done && !file_exists(NO_REINIT_TMP)) {
        if (g_req_w >= 640 && g_req_h >= 360 && (g_enc_w != g_req_w || g_enc_h != g_req_h)) {
            g_reinit_done = 1;
            plog("settleReinit: enc=%ux%u != req=%ux%u -> re-sending FeatureConfig + VideoEncoderInit",
                 g_enc_w, g_enc_h, g_req_w, g_req_h);
            send_passthrough_feature_config();
            usleep(350000);
            if (g_session_gen == my_gen && g_real_enc_init && g_carlife_lib_self) {
                cl_video_enc_t mod;
                mod.width = g_req_w;
                mod.height = g_req_h;
                mod.frameRate = g_req_fps;
                pthread_mutex_lock(&g_cmd_lock);
                g_real_enc_init(g_carlife_lib_self, &mod);
                pthread_mutex_unlock(&g_cmd_lock);
                usleep(400000);
                send_fps_change(g_req_fps);
            }
        }
    }

    /* 4. 常驻轮询 /tmp/carlife_fps_req 热切帧率 + 导航心跳超时清理 + 仪表开关秒关兜底 */
    time_t last_fps_mtime = 0;
    while (g_session_gen == my_gen) {
        sleep(1);
        if (!is_disabled()) {
            int wd_cleared = 0;
            uint64_t now = mono_ms();
            pthread_mutex_lock(&g_nav_lock);
            if ((g_we_own_state || g_nav_active) &&
                g_last_navi_ms > 0ULL && now > g_last_navi_ms + 10000ULL) {
                publish_carlife_nav_locked(0, 0, 0, "", "", 0, 0, 0);
                wd_cleared = 1;
            }
            pthread_mutex_unlock(&g_nav_lock);
            if (wd_cleared) {
                plog("HUD nav watchdog timeout (>10s no update) -> cleared nav state");
            }
        }
        mirror_worker_tick();
        if (is_disabled()) continue;

        struct stat fst;
        if (!g_keep_view && stat(FPS_REQ_TMP, &fst) == 0 && fst.st_mtime != last_fps_mtime) {
            last_fps_mtime = fst.st_mtime;
            FILE *f = fopen(FPS_REQ_TMP, "r");
            if (f) {
                unsigned fps = 0;
                int n = fscanf(f, "%u", &fps);
                fclose(f);
                unlink(FPS_REQ_TMP);
                if (n == 1 && fps >= 3 && fps <= 60) {
                    g_req_fps = fps;
                    send_passthrough_feature_config();
                    send_fps_change(fps);
                }
            }
        }
    }
    return NULL;
}

static void launch_session_worker(void) {
    pthread_mutex_lock(&g_lock);
    int gen = ++g_session_gen;
    g_worker_started = 1;
    pthread_mutex_unlock(&g_lock);

    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &attr, session_worker_thread, (void *)(intptr_t)gen) != 0) {
        plog("failed to spawn session_worker");
    }
    pthread_attr_destroy(&attr);
}

/* ---- 包装回调函数 ---- */

static void wrapped_enc_done(cl_video_enc_t *p) {
    if (p) {
        g_enc_w = p->width;
        g_enc_h = p->height;
        g_enc_fps = p->frameRate;
        plog("VideoEncoderInitDone from phone: %ux%u@%ufps (HMI win=%ux%u)",
             p->width, p->height, p->frameRate, g_win_w, g_win_h);
    }
    if (g_orig_enc_done_cb) g_orig_enc_done_cb(p);
    if (!is_disabled() && !g_worker_started) {
        register_extra_callbacks();
        launch_session_worker();
    }
}

static void wrapped_navi_turn(cl_navi_turn_t *p) {
    if (p && !is_disabled()) {
        char road[192];
        read_dinkum_string(&p->roadName, road, sizeof(road));
        uint32_t iap_type = 0, jtype = 0;
        const char *desc = "";
        map_carlife_turn_to_iap2(p->nextTurn, &iap_type, &jtype, &desc);
        uint32_t dist_to_man = (p->remainDistance > 0u) ? p->remainDistance : p->totalDistance;
        uint32_t dist_rem = (p->totalDistance >= dist_to_man) ? p->totalDistance : dist_to_man;
        plog("NaviNextTurn(cb): act=%u rawTurn=%u road='%s' rem=%um tot=%um",
             p->action, p->nextTurn, road, p->remainDistance, p->totalDistance);
        int ended = (p->action == 3u && p->nextTurn == 0u && dist_to_man == 0u) ||
                    (p->nextTurn == 24u && dist_to_man == 0u);
        if (ended) {
            publish_carlife_nav(0, 0, 0, "", "", 0, 0, 0);
        } else {
            publish_carlife_nav(1, iap_type, jtype, desc, road, dist_to_man, dist_rem, p->time);
        }
    }
    if (g_orig_navi_cb) g_orig_navi_cb(p);
}

static void wrapped_mod_status(cl_mod_status_list_t *list) {
    if (list && !is_disabled()) {
        cl_mod_status_t *cur = list->moduleStatus;
        for (uint32_t i = 0; i < list->cnt && cur && i < 16u; i++) {
            plog("ModuleStatus: moduleID=%u statusID=%u", cur->moduleID, cur->statusID);
            if (cur->moduleID == 2u && cur->statusID == 0u) {
                if (clear_owned_nav_if_needed()) {
                    plog("ModuleStatus: NAVI=0 -> cleared HUD/cluster nav state");
                }
            } else if (cur->moduleID == 2u && cur->statusID == 1u) {
                pthread_mutex_lock(&g_nav_lock);
                g_nav_active = 1;
                pthread_mutex_unlock(&g_nav_lock);
                if (!file_exists(ALLOW_NAVI_POPUP_TMP)) {
                    cur->statusID = 0u;
                    plog("ModuleStatus: masked NAVI=1 -> 0 to suppress OEM cluster popup");
                }
            } else if (cur->moduleID == 3u && cur->statusID == 1u && is_bt_audio_locked()) {
                /* 支线 C2：阻止手机端 MUSIC=RUNNING 触发 acquireAudioResource 抢占蓝牙音源 */
                cur->statusID = 0u;
                plog("ModuleStatus: masked MUSIC=1 -> 0 (bt_audio_lock active)");
            }
            cur = cur->next;
        }
    }
    if (g_orig_mod_status_cb) g_orig_mod_status_cb(list);
}

static void wrapped_media_init(cl_audio_init_t *p) {
    if (!is_disabled() && is_bt_audio_locked()) {
        plog("bt_audio_lock: blocked mediaInit (sr=%u ch=%u bits=%u) to protect VW BT",
             p ? (unsigned)p->sampleRate : 0u,
             p ? (unsigned)p->channelConfig : 0u,
             p ? (unsigned)p->sampleFormat : 0u);
        return;
    }
    if (g_orig_media_init_cb) g_orig_media_init_cb(p);
}

static void wrapped_media_resume(void) {
    if (!is_disabled() && is_bt_audio_locked()) {
        plog("bt_audio_lock: blocked mediaResume to protect VW BT");
        return;
    }
    if (g_orig_media_resume_cb) g_orig_media_resume_cb();
}

static void wrapped_media_info(cl_media_info_t *p) {
    if (!g_keep_view && p && !is_disabled()) {
        char src[128], song[128], artist[128], album[128];
        sanitize_str(src, sizeof(src), p->source, sizeof(p->source));
        sanitize_str(song, sizeof(song), p->song, sizeof(p->song));
        sanitize_str(artist, sizeof(artist), p->artist, sizeof(p->artist));
        sanitize_str(album, sizeof(album), p->album, sizeof(p->album));
        char buf[768];
        int n = snprintf(buf, sizeof(buf),
                         "source=%s\nsong=%s\nartist=%s\nalbum=%s\nduration=%u\nmode=%u\n",
                         src, song, artist, album, (unsigned)p->duration, (unsigned)p->mode);
        if (n > 0 && (size_t)n < sizeof(buf)) {
            write_state_atomic(MEDIA_STATE_PATH, buf, (size_t)n);
        }
        plog("MediaInfo: song='%s' artist='%s' src='%s' dur=%u", song, artist, src, (unsigned)p->duration);
    }
    if (g_orig_media_cb) g_orig_media_cb(p);
}

static int h264_has_vcl_frame(const unsigned char *data, unsigned int len, int *out_is_idr) {
    int is_idr = 0;
    int has_vcl = 0;
    unsigned int scan = (len < 256u) ? len : 256u;
    for (unsigned int i = 0; i + 4u < scan; i++) {
        if (data[i] == 0x00u && data[i + 1] == 0x00u) {
            uint8_t nt = 0u;
            if (data[i + 2] == 0x01u) {
                nt = data[i + 3] & 0x1Fu;
            } else if (data[i + 2] == 0x00u && data[i + 3] == 0x01u && i + 4u < scan) {
                nt = data[i + 4] & 0x1Fu;
            }
            if (nt == 5u) {
                has_vcl = 1;
                is_idr = 1;
                break;
            } else if (nt == 1u) {
                has_vcl = 1;
            }
        }
    }
    if (!has_vcl && len > 256u) has_vcl = 1;
    if (out_is_idr) *out_is_idr = is_idr;
    return has_vcl;
}

static void wrapped_video_data(unsigned char *data, unsigned int len) {
    if (data && len > 0 && !is_disabled()) {
        if (g_video_pkt_cnt == 0u) {
            plog("first H.264 video packet received: len=%u head=%02x %02x %02x %02x %02x",
                 len, data[0], len > 1 ? data[1] : 0, len > 2 ? data[2] : 0,
                 len > 3 ? data[3] : 0, len > 4 ? data[4] : 0);
            g_stat_last_ms = mono_ms();
        }
        g_video_pkt_cnt++;
        g_stat_pkts++;
        g_stat_bytes += len;
        if (len > g_stat_max_pkt) g_stat_max_pkt = len;
        int is_idr = 0;
        if (h264_has_vcl_frame(data, len, &is_idr)) {
            g_stat_frames++;
            if (is_idr) g_stat_idrs++;
        }

        uint64_t now = mono_ms();
        if (g_stat_last_ms > 0 && now >= g_stat_last_ms + 2000ULL) {
            uint64_t dt = now - g_stat_last_ms;
            uint32_t pkts = g_stat_pkts;
            uint32_t frms = g_stat_frames;
            uint32_t idrs = g_stat_idrs;
            uint32_t bytes = g_stat_bytes;
            uint32_t maxp = g_stat_max_pkt;
            uint32_t moves = g_stat_moves;
            g_stat_pkts = 0;
            g_stat_frames = 0;
            g_stat_idrs = 0;
            g_stat_bytes = 0;
            g_stat_max_pkt = 0;
            g_stat_moves = 0;
            g_stat_last_ms = now;
            uint32_t fps10 = (uint32_t)((uint64_t)frms * 10000ULL / dt);
            uint32_t pkt10 = (uint32_t)((uint64_t)pkts * 10000ULL / dt);
            uint32_t kbps = (uint32_t)((uint64_t)bytes * 8ULL / dt);
            uint32_t mv10 = (uint32_t)((uint64_t)moves * 10000ULL / dt);
            plog("VideoStats: rx_fps=%u.%u pkt_hz=%u.%u kbps=%u max_kb=%u idr=%u enc=%ux%u@%u move_hz=%u.%u",
                 fps10 / 10u, fps10 % 10u, pkt10 / 10u, pkt10 % 10u,
                 kbps, (maxp + 512u) / 1024u, idrs, g_enc_w, g_enc_h, g_enc_fps, mv10 / 10u, mv10 % 10u);
        }
    }
    if (g_orig_video_cb) g_orig_video_cb(data, len);
}

/* ---- 触控坐标（默认直通 + 实时刷新触控避让时间戳）---- */

static void scale_touch_xy(const char *tag, uint32_t *px, uint32_t *py) {
    set_last_touch_ms(mono_ms());
    if (tag[0] == 'M') g_stat_moves++;
    if (g_keep_view || is_disabled() || !file_exists(FORCE_TOUCH_SCALE_TMP)) return;
    uint32_t ew = g_enc_w, eh = g_enc_h;
    uint32_t ww = g_win_w, wh = g_win_h;
    if (ew == 0 || eh == 0 || ww == 0 || wh == 0) return;
    if (ew == ww && eh == wh) return;
    uint32_t rx = *px, ry = *py;
    uint32_t sx = (uint32_t)(((uint64_t)rx * (uint64_t)ew + (uint64_t)(ww / 2u)) / (uint64_t)ww);
    uint32_t sy = (uint32_t)(((uint64_t)ry * (uint64_t)eh + (uint64_t)(wh / 2u)) / (uint64_t)wh);
    if (sx >= ew) sx = ew - 1u;
    if (sy >= eh) sy = eh - 1u;
    *px = sx;
    *py = sy;
    if (tag[0] != 'M' && g_touch_log_cnt < 20u) {
        g_touch_log_cnt++;
        plog("Touch %s: raw=(%u,%u) -> scaled=(%u,%u)", tag, rx, ry, sx, sy);
    }
}

/* ---- CarLife SDK PLT Hook 导出函数（共 15 个，100% 保留原有行为）---- */

EXPORT int _ZN11CCarLifeLib19cmdVideoEncoderInitEP16VideoEncoderInit(void *self, cl_video_enc_t *p) {
    if (!g_real_enc_init) {
        g_real_enc_init = (fn_enc_init_t)dlsym(RTLD_NEXT, "_ZN11CCarLifeLib19cmdVideoEncoderInitEP16VideoEncoderInit");
    }
    if (!g_real_enc_init) return -1;
    g_carlife_lib_self = self;

    if (!g_keep_view && p && !is_disabled()) {
        load_res_conf();
        if (!g_feat_sent_passthrough && !file_exists(NO_RES_PASSTHROUGH_TMP)) {
            send_passthrough_feature_config();
            usleep(200000);
        }
        cl_video_enc_t mod = *p;
        if (g_req_w >= 640 && g_req_h >= 360) {
            mod.width = g_req_w;
            mod.height = g_req_h;
            mod.frameRate = g_req_fps;
            plog("cmdVideoEncoderInit override: stock=%ux%u@%u -> req=%ux%u@%u",
                 p->width, p->height, p->frameRate, mod.width, mod.height, mod.frameRate);
            pthread_mutex_lock(&g_cmd_lock);
            int r = g_real_enc_init(self, &mod);
            pthread_mutex_unlock(&g_cmd_lock);
            return r;
        }
        plog("cmdVideoEncoderInit passthrough (res.conf=0): %ux%u@%u", p->width, p->height, p->frameRate);
    }
    return g_real_enc_init(self, p);
}

typedef int (*fn_feat_resp_t)(void *, cl_feature_config_list_t *);
EXPORT int _ZN11CCarLifeLib24cmdFeatureConfigResponseEP17FeatureConfigList(void *self, cl_feature_config_list_t *list) {
    static fn_feat_resp_t real_fn = NULL;
    if (!real_fn) real_fn = (fn_feat_resp_t)dlsym(RTLD_NEXT, "_ZN11CCarLifeLib24cmdFeatureConfigResponseEP17FeatureConfigList");
    if (!real_fn) return -1;
    g_carlife_lib_self = self;

    if (g_keep_view || !list || is_disabled() || file_exists(NO_RES_PASSTHROUGH_TMP)) {
        return real_fn(self, list);
    }

    uint8_t pb[480];
    size_t body_off = 2u;
    uint32_t total_cnt = 0;
    int has_disable_res = 0;
    int has_iframe = 0;

    cl_feature_config_t *cur = list->pFeatureConfig;
    for (uint32_t i = 0; i < list->cnt && cur && i < 24u; i++) {
        char kbuf[64];
        read_dinkum_string(&cur->key, kbuf, sizeof(kbuf));
        if (kbuf[0] != '\0') {
            plog("FeatureConfig(OEM): %s=%u", kbuf, cur->value);
            if (strcmp(kbuf, "DISABLE_RESOLUTION_OPTION") == 0) has_disable_res = 1;
            if (strcmp(kbuf, "I_FRAME_INTERVAL") == 0) has_iframe = 1;
            size_t added = pb_append_feature_kv(pb + body_off, sizeof(pb) - body_off, kbuf, cur->value);
            if (added > 0) { body_off += added; total_cnt++; }
        }
        cur = cur->pNext;
    }
    if (!has_disable_res) {
        size_t added = pb_append_feature_kv(pb + body_off, sizeof(pb) - body_off, "DISABLE_RESOLUTION_OPTION", 1u);
        if (added > 0) { body_off += added; total_cnt++; }
    }
    uint32_t iframe_iv = compute_iframe_interval(g_req_fps);
    if (!has_iframe) {
        size_t added = pb_append_feature_kv(pb + body_off, sizeof(pb) - body_off, "I_FRAME_INTERVAL", iframe_iv);
        if (added > 0) { body_off += added; total_cnt++; }
    }
    pb[0] = 0x08u;
    pb[1] = (uint8_t)total_cnt;
    g_feat_sent_passthrough = 1;
    int r = send_raw_cmd(MSG_CMD_HU_FEATURE_CONFIG_RESPONSE, pb, (uint32_t)body_off);
    plog("cmdFeatureConfigResponse augmented: total=%u (DISABLE_RESOLUTION_OPTION=1, I_FRAME_INTERVAL=%u) ret=%d",
         total_cnt, iframe_iv, r);
    return r;
}

typedef void (*fn_reg_enc_done_t)(void *, void (*)(cl_video_enc_t *));
EXPORT void _ZN11CCarLifeLib31cmdRegisterVideoEncoderInitDoneEPFvP20VideoEncoderInitDoneE(
    void *self, void (*cb)(cl_video_enc_t *)) {
    static fn_reg_enc_done_t real_fn = NULL;
    if (!real_fn) real_fn = (fn_reg_enc_done_t)dlsym(RTLD_NEXT, "_ZN11CCarLifeLib31cmdRegisterVideoEncoderInitDoneEPFvP20VideoEncoderInitDoneE");
    if (!real_fn) return;
    g_carlife_lib_self = self;
    g_orig_enc_done_cb = cb;
    real_fn(self, cb ? wrapped_enc_done : NULL);
}

EXPORT void _ZN11CCarLifeLib42cmdRegisterVideoEncoderFrameRateChangeDoneEPFvP31VideoEncoderFrameRateChangeDoneE(
    void *self, void (*cb)(cl_fps_change_t *)) {
    static fn_reg_fps_done_t real_fn = NULL;
    if (!real_fn) real_fn = (fn_reg_fps_done_t)dlsym(RTLD_NEXT, "_ZN11CCarLifeLib42cmdRegisterVideoEncoderFrameRateChangeDoneEPFvP31VideoEncoderFrameRateChangeDoneE");
    if (!real_fn) return;
    g_carlife_lib_self = self;
    g_orig_fps_done_cb = cb;
    real_fn(self, wrapped_fps_done);
}

typedef void (*fn_reg_mod_status_t)(void *, void (*)(cl_mod_status_list_t *));
EXPORT void _ZN11CCarLifeLib23cmdRegisterModuleStatusEPFvP22ModuleStatusListMobileE(
    void *self, void (*cb)(cl_mod_status_list_t *)) {
    static fn_reg_mod_status_t real_fn = NULL;
    if (!real_fn) real_fn = (fn_reg_mod_status_t)dlsym(RTLD_NEXT, "_ZN11CCarLifeLib23cmdRegisterModuleStatusEPFvP22ModuleStatusListMobileE");
    if (!real_fn) return;
    g_carlife_lib_self = self;
    g_orig_mod_status_cb = cb;
    real_fn(self, wrapped_mod_status);
}

typedef void (*fn_reg_navi_t)(void *, void (*)(cl_navi_turn_t *));
EXPORT void _ZN11CCarLifeLib27cmdRegisterNaviNextTurnInfoEPFvP16NaviNextTurnInfoE(
    void *self, void (*cb)(cl_navi_turn_t *)) {
    static fn_reg_navi_t real_fn = NULL;
    if (!real_fn) real_fn = (fn_reg_navi_t)dlsym(RTLD_NEXT, "_ZN11CCarLifeLib27cmdRegisterNaviNextTurnInfoEPFvP16NaviNextTurnInfoE");
    if (!real_fn) return;
    g_carlife_lib_self = self;
    g_orig_navi_cb = cb;
    plog("hooked cmdRegisterNaviNextTurnInfo (orig_cb=%p)", (void *)cb);
    real_fn(self, wrapped_navi_turn);
}

typedef void (*fn_reg_media_t)(void *, void (*)(cl_media_info_t *));
EXPORT void _ZN11CCarLifeLib20cmdRegisterMediaInfoEPFvP9MediaInfoE(
    void *self, void (*cb)(cl_media_info_t *)) {
    static fn_reg_media_t real_fn = NULL;
    if (!real_fn) real_fn = (fn_reg_media_t)dlsym(RTLD_NEXT, "_ZN11CCarLifeLib20cmdRegisterMediaInfoEPFvP9MediaInfoE");
    if (!real_fn) return;
    g_carlife_lib_self = self;
    g_orig_media_cb = cb;
    real_fn(self, wrapped_media_info);
}

typedef void (*fn_reg_media_init_t)(void *, void (*)(cl_audio_init_t *));
EXPORT void _ZN11CCarLifeLib17mediaRegisterInitEPFvP18AudioInitParameterE(
    void *self, void (*cb)(cl_audio_init_t *)) {
    static fn_reg_media_init_t real_fn = NULL;
    if (!real_fn) real_fn = (fn_reg_media_init_t)dlsym(RTLD_NEXT, "_ZN11CCarLifeLib17mediaRegisterInitEPFvP18AudioInitParameterE");
    if (!real_fn) return;
    g_carlife_lib_self = self;
    g_orig_media_init_cb = cb;
    real_fn(self, cb ? wrapped_media_init : NULL);
}

typedef void (*fn_reg_media_resume_t)(void *, void (*)(void));
EXPORT void _ZN11CCarLifeLib19mediaRegisterResumeEPFvvE(
    void *self, void (*cb)(void)) {
    static fn_reg_media_resume_t real_fn = NULL;
    if (!real_fn) real_fn = (fn_reg_media_resume_t)dlsym(RTLD_NEXT, "_ZN11CCarLifeLib19mediaRegisterResumeEPFvvE");
    if (!real_fn) return;
    g_carlife_lib_self = self;
    g_orig_media_resume_cb = cb;
    real_fn(self, cb ? wrapped_media_resume : NULL);
}

typedef void (*fn_reg_video_t)(void *, void (*)(unsigned char *, unsigned int));
EXPORT void _ZN11CCarLifeLib24videoRegisterDataReceiveEPFvPhjE(
    void *self, void (*cb)(unsigned char *, unsigned int)) {
    static fn_reg_video_t real_fn = NULL;
    if (!real_fn) real_fn = (fn_reg_video_t)dlsym(RTLD_NEXT, "_ZN11CCarLifeLib24videoRegisterDataReceiveEPFvPhjE");
    if (!real_fn) return;
    g_carlife_lib_self = self;
    g_orig_video_cb = cb;
    real_fn(self, cb ? wrapped_video_data : NULL);
}

typedef int (*fn_touch_pt_t)(void *, cl_touch_pt_t *);
EXPORT int _ZN11CCarLifeLib19ctrlTouchActionDownEP15TouchActionDown(void *self, cl_touch_pt_t *p) {
    static fn_touch_pt_t real_fn = NULL;
    if (!real_fn) real_fn = (fn_touch_pt_t)dlsym(RTLD_NEXT, "_ZN11CCarLifeLib19ctrlTouchActionDownEP15TouchActionDown");
    if (!real_fn) return -1;
    if (!p) return real_fn(self, p);
    cl_touch_pt_t mod = *p;
    scale_touch_xy("DOWN", &mod.x, &mod.y);
    return real_fn(self, &mod);
}

EXPORT int _ZN11CCarLifeLib19ctrlTouchActionMoveEP15TouchActionMove(void *self, cl_touch_pt_t *p) {
    static fn_touch_pt_t real_fn = NULL;
    if (!real_fn) real_fn = (fn_touch_pt_t)dlsym(RTLD_NEXT, "_ZN11CCarLifeLib19ctrlTouchActionMoveEP15TouchActionMove");
    if (!real_fn) return -1;
    if (!p) return real_fn(self, p);
    cl_touch_pt_t mod = *p;
    scale_touch_xy("MOVE", &mod.x, &mod.y);
    return real_fn(self, &mod);
}

EXPORT int _ZN11CCarLifeLib17ctrlTouchActionUpEP13TouchActionUp(void *self, cl_touch_pt_t *p) {
    static fn_touch_pt_t real_fn = NULL;
    if (!real_fn) real_fn = (fn_touch_pt_t)dlsym(RTLD_NEXT, "_ZN11CCarLifeLib17ctrlTouchActionUpEP13TouchActionUp");
    if (!real_fn) return -1;
    if (!p) return real_fn(self, p);
    cl_touch_pt_t mod = *p;
    scale_touch_xy("UP", &mod.x, &mod.y);
    return real_fn(self, &mod);
}

typedef int (*fn_touch_act_t)(void *, cl_touch_action_t *);
EXPORT int _ZN11CCarLifeLib15ctrlTouchActionEP11TouchAction(void *self, cl_touch_action_t *p) {
    static fn_touch_act_t real_fn = NULL;
    if (!real_fn) real_fn = (fn_touch_act_t)dlsym(RTLD_NEXT, "_ZN11CCarLifeLib15ctrlTouchActionEP11TouchAction");
    if (!real_fn) return -1;
    if (!p) return real_fn(self, p);
    cl_touch_action_t mod = *p;
    scale_touch_xy("ACT", &mod.x, &mod.y);
    return real_fn(self, &mod);
}

/* ---- 生命周期初始化与清理 ---- */

#ifndef HOST_PROBE_TEST
__attribute__((constructor))
static void carlife_probe_init(void) {
    if (!is_carlife_process()) return;
    pthread_mutex_lock(&g_lock);
    if (!g_inited) {
        g_inited = 1;
        g_keep_view = file_exists(MOD_DIR "/keep_view");
        mirror_conf_defaults(&g_mirror.conf);
        load_skin_win_size();
        if (g_keep_view) {
            g_req_w = g_req_h = g_req_fps = 0;
            plog("keep_view: preserve encoder, FPS, feature response and touch");
        } else {
            load_res_conf();
        }
        clear_stale_carlife_state_on_boot();
        plog("carlife_probe %s loaded (pid=%d disabled=%d win=%ux%u req=%ux%u@%u bt_lock=%d zcopy=1)",
             TOUAREG_VERSION, (int)getpid(), is_disabled(), g_win_w, g_win_h,
             g_req_w, g_req_h, g_req_fps, is_bt_audio_locked());
    }
    pthread_mutex_unlock(&g_lock);
}

__attribute__((destructor))
static void carlife_probe_fini(void) {
    if (!g_inited) return;
    g_session_gen++;
    clear_owned_outputs("process exit");
}
#endif
