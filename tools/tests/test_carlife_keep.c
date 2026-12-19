// Simulated SDK callbacks. Run only in a private temporary working directory.
#define HOST_PROBE_TEST 1
#define MOD_DIR "."
#define STATE_PATH "./nav"
#define MEDIA_STATE_PATH "./media"
#define LOG_PATH "./probe.log"
#define HUD_OFF_TMP "./hud_off"
#define DISABLE_TMP "./disable_tmp"
#define FORCE_TOUCH_SCALE_TMP "./force_scale"
#define BT_LOCK_TMP "./bt_lock"
#define RES_CONF_TMP "./resolution"
#define NO_RES_PASSTHROUGH_TMP "./no_override"
#include "../../src/carlife/carlife_probe.c"
#include <assert.h>

static cl_video_enc_t observed;
static int mock_encoder(void *self, cl_video_enc_t *p) {
    (void)self;
    observed = *p;
    return 42;
}

static void check_state(const char *field) {
    char buf[2048] = {0};
    FILE *fp = fopen(STATE_PATH, "rb");
    assert(fp && fread(buf, 1, sizeof(buf) - 1, fp) > 0);
    fclose(fp);
    assert(strstr(buf, field));
}

int main(void) {
    g_keep_view = 1;
    g_real_enc_init = mock_encoder;
    cl_video_enc_t input = {1680, 760, 25};
    assert(_ZN11CCarLifeLib19cmdVideoEncoderInitEP16VideoEncoderInit(NULL, &input) == 42);
    assert(observed.width == 1680 && observed.height == 760 && observed.frameRate == 25);
    assert(!g_feat_sent_passthrough);
    g_win_w = 1680; g_win_h = 760;
    g_enc_w = 840; g_enc_h = 380;
    uint32_t x = 800, y = 400;
    FILE *flag = fopen(FORCE_TOUCH_SCALE_TMP, "w");
    assert(flag);
    fclose(flag);
    flag = fopen(BT_LOCK_TMP, "w");
    assert(flag);
    fclose(flag);
    scale_touch_xy("D", &x, &y);
    assert(x == 800 && y == 400 && !is_bt_audio_locked());

    uint8_t msg[] = {8, 1, 16, 3, 40, 60};
    handle_raw_navi_next_turn(msg, sizeof(msg));
    check_state("slot_0_type:n:2\n");
    check_state("dist_to_maneuver:n:60\n");
    msg[3] = 99;
    handle_raw_navi_next_turn(msg, sizeof(msg));
    check_state("slot_0_type:n:255\n");
    check_state("slot_0_description:s:方向未知\n");
    handle_raw_navi_next_turn(msg, 2);
    check_state("slot_0_type:n:255\n");
    cl_navi_turn_t turn = {0};
    turn.nextTurn = 7;
    turn.remainDistance = 80;
    wrapped_navi_turn(&turn);
    check_state("slot_0_type:n:1\n");
    turn.nextTurn = 999;
    wrapped_navi_turn(&turn);
    check_state("slot_0_type:n:255\n");
    msg[1] = 3;
    handle_raw_navi_next_turn(msg, 2);
    check_state("session_active:b:false\n");

    g_keep_view = 0;
    scale_touch_xy("D", &x, &y);
    assert(x == 400 && y == 200 && is_bt_audio_locked());

    /* Verify zero-copy mirror defaults (OFF + center 300,154,1320x485) and persistent MIRROR_CROP_PERM */
    mirror_conf_t mc;
    mirror_conf_defaults(&mc);
    assert(mc.mode == MIRROR_MODE_OFF && mc.crop_mode == MIRROR_CROP_CENTER);
    mirror_rect_t sr, dr;
    assert(mirror_compute_crop_rect(1664, 736, 1920, 639, &mc, &sr, &dr) == 0);
    assert(dr.x == 300 && dr.y == 154 && dr.w == 1320 && dr.h == 485);
    FILE *cf = fopen(MIRROR_CROP_PERM, "w");
    assert(cf);
    fputs("center_wide\n", cf);
    fclose(cf);
    mirror_load_conf_cached(10000ULL);
    assert(g_mirror.conf.mode == MIRROR_MODE_OFF && g_mirror.conf.crop_mode == MIRROR_CROP_CENTER_WIDE);
    unlink(MIRROR_CROP_PERM);

    puts("CarLife host SDK: passthrough, touch, audio lock, navigation, unknown and stop passed");
    return 0;
}
