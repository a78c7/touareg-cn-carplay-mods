/*
 * tests/test_netd.c — Host unit tests for touareg_netd HTTP auth (fail-closed PIN),
 * per-IP exponential-backoff rate limiting, query-PIN rejection, CSRF header check,
 * download path allowlist, OTA upload rejection, and mDNS name parsing.
 */
#define _GNU_SOURCE
#define TOUAREG_NETD_NO_MAIN

#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "src/touareg_netd/touareg_netd.c"

typedef struct {
    int   fd;
    char *buf;
    size_t cap;
    size_t got;
} reader_arg_t;

static void *reader_thread(void *arg) {
    reader_arg_t *ra = (reader_arg_t *)arg;
    size_t got = 0;
    while (got + 1 < ra->cap) {
        ssize_t r = read(ra->fd, ra->buf + got, ra->cap - 1 - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    ra->buf[got] = '\0';
    ra->got = got;
    return NULL;
}

typedef struct {
    int         fd;
    const char *buf;
    size_t      len;
} writer_arg_t;

static void *writer_thread(void *arg) {
    writer_arg_t *wa = (writer_arg_t *)arg;
    size_t off = 0;
    while (off < wa->len) {
        ssize_t w = write(wa->fd, wa->buf + off, wa->len - off);
        if (w <= 0) break;
        off += (size_t)w;
    }
    shutdown(wa->fd, SHUT_WR);
    return NULL;
}

static void run_http_req(const char *raw_req, size_t req_len, uint32_t peer_ip, char *resp, size_t rcap) {
    int fds[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);

    writer_arg_t wa = { fds[0], raw_req, req_len };
    reader_arg_t ra = { fds[0], resp, rcap, 0 };
    pthread_t th_w, th_r;
    assert(pthread_create(&th_w, NULL, writer_thread, &wa) == 0);
    assert(pthread_create(&th_r, NULL, reader_thread, &ra) == 0);

    handle_http_client(fds[1], htonl(0xC0A82B01u), peer_ip);
    close(fds[1]);

    pthread_join(th_w, NULL);
    pthread_join(th_r, NULL);
    close(fds[0]);
}

static void write_pin_file(const char *path, const char *content) {
    FILE *fp = fopen(path, "wb");
    assert(fp != NULL);
    if (content && content[0]) assert(fwrite(content, 1, strlen(content), fp) == strlen(content));
    fclose(fp);
}

static void test_dns_read_name(void) {
    /* Valid: 7 touareg 5 local 0 */
    const unsigned char pkt[] = {
        7, 'T','o','u','a','r','e','g', 5, 'L','O','C','A','L', 0
    };
    size_t pos = 0;
    char out[128];
    assert(dns_read_name(pkt, sizeof(pkt), &pos, out, sizeof(out)) == 0);
    assert(strcmp(out, "touareg.local") == 0);
    assert(pos == sizeof(pkt));

    /* Malicious self-referential compression pointer loop must fail cleanly */
    const unsigned char loop_pkt[] = { 0xc0, 0x00 };
    pos = 0;
    assert(dns_read_name(loop_pkt, sizeof(loop_pkt), &pos, out, sizeof(out)) == -1);
}

static void test_http_security_and_routing(void) {
    g_dry_test = 1;
    char tmpdir[] = "/tmp/touareg_netd_test_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);

    char pin_path[256], setup_pin_path[256];
    snprintf(pin_path, sizeof(pin_path), "%s/web.pin", tmpdir);
    snprintf(setup_pin_path, sizeof(setup_pin_path), "%s/touareg_setup_pin", tmpdir);
    assert(setenv("NETD_PIN_FILE", pin_path, 1) == 0);
    assert(setenv("NETD_SETUP_PIN_FILE", setup_pin_path, 1) == 0);
    assert(setenv("NETD_APP_ROOT", tmpdir, 1) == 0);

    uint32_t ip_owner    = htonl(0xC0A82B02u); /* 192.168.43.2 */
    uint32_t ip_attacker = htonl(0xC0A82B63u); /* 192.168.43.99 */
    char resp[131072];

    /* 1) Landing page "/" does not require PIN and serves v24.3.3 UI with Discussion #19 OK-key copy */
    const char *req_home = "GET / HTTP/1.1\r\nHost: touareg.local\r\n\r\n";
    run_http_req(req_home, strlen(req_home), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(strstr(resp, "MH2p") != NULL);
    assert(strstr(resp, "v24.3.3") != NULL);
    assert(strstr(resp, "专注切皮肤模式") != NULL);
    assert(strstr(resp, "关闭 OK 双击切地图") == NULL);
    assert(strstr(resp, "内置默认经典") != NULL);
    assert(strstr(resp, "官方默认经典") == NULL);

    /* 1.5) Unified dash.conf defaults: car_up=35, acc_up=55 (sum=90 <= 90) */
    {
        dash_cfg_t dc;
        parse_dash_conf(&dc);
        assert(dc.car_up == 35);
        assert(dc.acc_up == 55);
        assert(dc.car_up + dc.acc_up <= 90);
        assert(dc.tank_l == 90);
    }

    /* 2) Missing web.pin -> MUST fail-closed (503 pin_unconfigured), never allow access */
    pin_reset_rate_limit();
    const char *req_status_nopin = "GET /api/status HTTP/1.1\r\nHost: touareg.local\r\n\r\n";
    run_http_req(req_status_nopin, strlen(req_status_nopin), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 503") != NULL);
    assert(strstr(resp, "\"pin_unconfigured\":true") != NULL);

    /* 3) Empty web.pin -> MUST also fail-closed (503) */
    write_pin_file(pin_path, "\n");
    run_http_req(req_status_nopin, strlen(req_status_nopin), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 503") != NULL);

    /* 3.5) Boot auto-generation: generates random 6-digit PIN + 0600 setup_pin + .unconfirmed,
     *      writes setup_pin IN-PLACE (no .new, no rename() for QNX /dev/shmem safety),
     *      survives reboot before first login (re-populates setup_pin), then clears both after
     *      first successful login so subsequent boots stay silent with zero flash writes */
    unlink(pin_path);
    unlink(setup_pin_path);
    char unconf_path[384], setup_pin_new[384];
    get_pin_unconfirmed_path(pin_path, unconf_path, sizeof(unconf_path));
    snprintf(setup_pin_new, sizeof(setup_pin_new), "%s.new", setup_pin_path);
    unlink(unconf_path);
    /* Pre-create <setup_pin>.new as a directory: if ensure_web_pin_boot() ever used
     * atomic_write_file() (.new + rename), open(O_WRONLY) would fail with EISDIR! */
    assert(mkdir(setup_pin_new, 0755) == 0);

    assert(ensure_web_pin_boot() == 1);
    char gen_pin[64], screen_pin[64];
    assert(read_valid_pin_file(pin_path, gen_pin, sizeof(gen_pin)));
    assert(read_valid_pin_file(setup_pin_path, screen_pin, sizeof(screen_pin)));
    assert(strlen(gen_pin) == 6 && gen_pin[0] != '0' && strcmp(gen_pin, screen_pin) == 0);
    assert(file_exists(unconf_path));
    struct stat sp_st;
    assert(stat(setup_pin_path, &sp_st) == 0 && (sp_st.st_mode & 0777) == 0600);

    /* Simulate reboot before first login (/tmp cleared): setup_pin must be restored IN-PLACE with same PIN */
    unlink(setup_pin_path);
    assert(!file_exists(setup_pin_path));
    assert(ensure_web_pin_boot() == 1);
    assert(read_valid_pin_file(setup_pin_path, screen_pin, sizeof(screen_pin)));
    assert(strcmp(gen_pin, screen_pin) == 0);
    assert(stat(setup_pin_path, &sp_st) == 0 && (sp_st.st_mode & 0777) == 0600);
    assert(rmdir(setup_pin_new) == 0);
    assert(!file_exists(setup_pin_new));

    /* Verify write_tmp_file_inplace error path returns -1 without crashing */
    assert(write_tmp_file_inplace("/nonexistent_touareg_dir_xyz/pin", "123456\n", 7, 0600) == -1);

    /* First valid login clears both setup_pin and .unconfirmed permanently */
    char req_boot_pin[256];
    snprintf(req_boot_pin, sizeof(req_boot_pin),
        "GET /api/status HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: %s\r\n\r\n", gen_pin);
    run_http_req(req_boot_pin, strlen(req_boot_pin), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(!file_exists(setup_pin_path));
    assert(!file_exists(unconf_path));

    /* Subsequent reboot with confirmed web.pin must be a silent no-op (return 0, no setup_pin) */
    assert(ensure_web_pin_boot() == 0);
    assert(!file_exists(setup_pin_path));

    /* 4) Configure valid PIN; URL query ?pin=... MUST be rejected (401) */
    write_pin_file(pin_path, "839201\n");
    pin_reset_rate_limit();
    const char *req_query_pin = "GET /api/status?pin=839201 HTTP/1.1\r\nHost: touareg.local\r\n\r\n";
    run_http_req(req_query_pin, strlen(req_query_pin), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 401") != NULL);
    assert(strstr(resp, "\"need_pin\":true") != NULL);

    /* 5) Valid X-Pin header -> 200 OK */
    const char *req_ok = "GET /api/status HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n\r\n";
    run_http_req(req_ok, strlen(req_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(strstr(resp, "\"ok\":true") != NULL);

    /* 6) Per-IP rate limiting + anti-DoS + exponential backoff (30s -> 120s) */
    pin_reset_rate_limit();
    const char *req_wrong = "GET /api/status HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 000000\r\n\r\n";
    for (int i = 0; i < 4; i++) {
        run_http_req(req_wrong, strlen(req_wrong), ip_attacker, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 401") != NULL);
    }
    /* 5th failure locks ip_attacker for 30s */
    run_http_req(req_wrong, strlen(req_wrong), ip_attacker, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 429") != NULL);
    assert(strstr(resp, "30") != NULL);

    /* While ip_attacker is locked, even the right PIN from ip_attacker is blocked */
    run_http_req(req_ok, strlen(req_ok), ip_attacker, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 429") != NULL);

    /* Meanwhile, owner on ip_owner MUST NOT be locked out (fixes global DoS) */
    run_http_req(req_ok, strlen(req_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);

    /* Advance simulated clock past 30s; another 5 failures escalates lockout to 120s */
    g_test_now_offset += 31;
    for (int i = 0; i < 4; i++) {
        run_http_req(req_wrong, strlen(req_wrong), ip_attacker, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 401") != NULL);
    }
    run_http_req(req_wrong, strlen(req_wrong), ip_attacker, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 429") != NULL);
    assert(strstr(resp, "120") != NULL);

    /* Advance simulated clock > 1 hour (3600s) with no failures: lock_level decays back to 0 (30s) */
    g_test_now_offset += 3800;
    for (int i = 0; i < 4; i++) {
        run_http_req(req_wrong, strlen(req_wrong), ip_attacker, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 401") != NULL);
    }
    run_http_req(req_wrong, strlen(req_wrong), ip_attacker, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 429") != NULL);
    assert(strstr(resp, "30") != NULL);

    /* After 30s expires, valid PIN succeeds and resets lock level */
    g_test_now_offset += 31;
    run_http_req(req_ok, strlen(req_ok), ip_attacker, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);

    /* 6.5) 16-slot anti-eviction test: when all 16 slots are actively locked, a 17th IP is rejected (429)
     *      and previously locked IP #1 is NOT evicted */
    pin_reset_rate_limit();
    for (int s = 0; s < PIN_MAX_BUCKETS; s++) {
        uint32_t sip = htonl(0x0A000001u + (uint32_t)s);
        for (int k = 0; k < 5; k++) run_http_req(req_wrong, strlen(req_wrong), sip, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 429") != NULL);
    }
    uint32_t ip_17th = htonl(0x0A000099u);
    run_http_req(req_ok, strlen(req_ok), ip_17th, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 429") != NULL);
    /* IP #1 must still be locked */
    run_http_req(req_ok, strlen(req_ok), htonl(0x0A000001u), resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 429") != NULL);
    /* Reset rate limit table before remaining routing tests */
    pin_reset_rate_limit();

    /* 7) CSRF guard on POST write endpoints */
    const char *req_post_nocsrf =
        "POST /api/action HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
        "Content-Length: 14\r\n\r\nact=toggle_map";
    run_http_req(req_post_nocsrf, strlen(req_post_nocsrf), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);

    const char *req_post_ok =
        "POST /api/action HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 14\r\n\r\nact=toggle_map";
    run_http_req(req_post_ok, strlen(req_post_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);

    /* 8) Download path traversal & non-allowlist rejection */
    const char *req_dl_trav =
        "GET /api/dl?type=log&name=../etc/passwd HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n\r\n";
    run_http_req(req_dl_trav, strlen(req_dl_trav), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 400") != NULL);

    const char *req_dl_bad =
        "GET /api/dl?type=log&name=secret.key HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n\r\n";
    run_http_req(req_dl_bad, strlen(req_dl_bad), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 404") != NULL);

    /* 9) OTA upload verifies in RAM (/tmp) BEFORE touching eMMC:
     *    forged/garbage/unsigned packages MUST NOT create app_root/eso/bin/apps/.ota_stage
     *    and MUST clean up NETD_OTA_TMP_PATH; also verify has_ota_backup_files() honors get_app_root() */
    {
        char apps_dir[320], stage_dir[384], ota_tmp[384], bak_dir[384], bak_file[448];
        snprintf(apps_dir, sizeof(apps_dir), "%s/eso/bin/apps", tmpdir);
        snprintf(stage_dir, sizeof(stage_dir), "%s/.ota_stage", apps_dir);
        snprintf(ota_tmp, sizeof(ota_tmp), "%s/ota_ram_pkg.tar", tmpdir);
        snprintf(bak_dir, sizeof(bak_dir), "%s/.ota_backup", apps_dir);
        snprintf(bak_file, sizeof(bak_file), "%s/touareg_netd", bak_dir);
        char mkcmd[384];
        snprintf(mkcmd, sizeof(mkcmd), "mkdir -p %s", apps_dir);
        assert(system(mkcmd) == 0);
        setenv("NETD_OTA_TMP_PATH", ota_tmp, 1);

        assert(!file_exists(stage_dir));
        const char *req_ota_bad =
            "POST /api/ota/upload HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 16\r\n\r\nNOT_A_VALID_TAR!";
        run_http_req(req_ota_bad, strlen(req_ota_bad), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 400") != NULL);
        assert(!file_exists(stage_dir));
        assert(!file_exists(ota_tmp));

        /* Structurally valid unsigned tar (2048 B: touareg_netd + EOF zero blocks) -> rejected before eMMC */
        unsigned char raw_tar[2048];
        memset(raw_tar, 0, sizeof(raw_tar));
        snprintf((char *)raw_tar, 100, "touareg_netd");
        snprintf((char *)raw_tar + 100, 8, "%07o", 0755);
        snprintf((char *)raw_tar + 108, 8, "%07o", 0);
        snprintf((char *)raw_tar + 116, 8, "%07o", 0);
        snprintf((char *)raw_tar + 124, 12, "%011lo", 4UL);
        snprintf((char *)raw_tar + 136, 12, "%011lo", 1700000000UL);
        memset(raw_tar + 148, ' ', 8);
        raw_tar[156] = '0';
        memcpy(raw_tar + 257, "ustar", 6);
        memcpy(raw_tar + 263, "00", 2);
        size_t csum = 0;
        for (int ci = 0; ci < 512; ci++) csum += raw_tar[ci];
        snprintf((char *)raw_tar + 148, 8, "%06lo", (unsigned long)csum);
        raw_tar[155] = ' ';
        memcpy(raw_tar + 512, "FAKE", 4);

        char ota_req[2560];
        int oh = snprintf(ota_req, sizeof(ota_req),
            "POST /api/ota/upload HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: %zu\r\n\r\n",
            sizeof(raw_tar));
        assert(oh > 0 && (size_t)oh + sizeof(raw_tar) <= sizeof(ota_req));
        memcpy(ota_req + oh, raw_tar, sizeof(raw_tar));
        run_http_req(ota_req, (size_t)oh + sizeof(raw_tar), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 400") != NULL);
        assert(!file_exists(stage_dir));
        assert(!file_exists(ota_tmp));

        /* Verify has_ota_backup_files() honors get_app_root() instead of hardcoded /mnt/app */
        assert(has_ota_backup_files() == 0);
        assert(mkdir(bak_dir, 0755) == 0);
        write_pin_file(bak_file, "OLD_BAK");
        assert(has_ota_backup_files() == 1);
        const char *req_st_bak = "GET /api/status HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_st_bak, strlen(req_st_bak), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "\"version\":\"v24.3.3\"") != NULL);
        assert(strstr(resp, "\"has_ota_backup\":1") != NULL);
        unlink(bak_file);
        rmdir(bak_dir);
        unsetenv("NETD_OTA_TMP_PATH");
    }

    /* 10) v23 streaming theme upload (32 KB > old 4 KB limit) + 140 KB oversize 413 reject + status */
    {
        char live_path[320];
        snprintf(live_path, sizeof(live_path), "%s/theme_live.js", tmpdir);
        setenv("NETD_THEME_LIVE_PATH", live_path, 1);

        size_t body_len = 32768;
        char *big_req = (char *)malloc(body_len + 512);
        assert(big_req != NULL);
        int hlen = snprintf(big_req, 512,
            "POST /api/theme/live HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: %lu\r\n\r\n",
            (unsigned long)body_len);
        memset(big_req + hlen, 'A', body_len);
        run_http_req(big_req, (size_t)hlen + body_len, ip_owner, resp, sizeof(resp));
        free(big_req);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        struct stat st_live;
        assert(stat(live_path, &st_live) == 0 && (size_t)st_live.st_size == body_len);

        const char *req_over =
            "POST /api/theme/live HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 140000\r\n\r\n";
        run_http_req(req_over, strlen(req_over), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 413") != NULL);

        const char *req_tst =
            "GET /api/theme/status HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_tst, strlen(req_tst), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        unsetenv("NETD_THEME_LIVE_PATH");
    }

    /* 11) v23.5 GET /api/live returns raw dash.state telemetry + accent (PIN protected) */
    {
        char st_path[320];
        snprintf(st_path, sizeof(st_path), "%s/dash.state", tmpdir);
        FILE *sf = fopen(st_path, "w");
        assert(sf != NULL);
        fputs("n=7 pok=0 tqok=0 spd=86.0 rspd=83.1 yaw=6.2 cab=24.5 wfl=83.2 cf=9\n", sf);
        fclose(sf);
        setenv("NETD_DASH_STATE_PATH", st_path, 1);

        const char *req_live_nopin = "GET /api/live HTTP/1.1\r\nHost: touareg.local\r\n\r\n";
        run_http_req(req_live_nopin, strlen(req_live_nopin), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 401") != NULL);

        const char *req_live_ok = "GET /api/live HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_live_ok, strlen(req_live_ok), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "\"live\":true") != NULL);
        assert(strstr(resp, "rspd=83.1") != NULL);
        assert(strstr(resp, "cab=24.5") != NULL);
        assert(strstr(resp, "\"accent\":\"#22d3ee\"") != NULL);
        unsetenv("NETD_DASH_STATE_PATH");
    }

    /* 12) v24.2 HTTP/1.1 Keep-Alive reuse (defeats QNX pf max-src-conn 8 on bcm0:8080)
     *     + on-demand temp_dev_on / temp_dev_off + status telemetry fields */
    {
        char td_on[320], td_off[320], td_rem[320];
        snprintf(td_on, sizeof(td_on), "%s/temp_on", tmpdir);
        snprintf(td_off, sizeof(td_off), "%s/temp_off", tmpdir);
        snprintf(td_rem, sizeof(td_rem), "%s/temp_rem", tmpdir);
        setenv("NETD_TEMP_ON_PATH", td_on, 1);
        setenv("NETD_TEMP_OFF_PATH", td_off, 1);
        setenv("NETD_TEMP_REM_PATH", td_rem, 1);

        int fds[2];
        assert(socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
        uint32_t bcm2_none = 0;

        /* Request #1 on persistent socket: POST temp_dev_on with HTTP/1.1 Keep-Alive */
        const char *ka1 =
            "POST /api/action HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 15\r\n\r\nact=temp_dev_on";
        assert(write(fds[0], ka1, strlen(ka1)) == (ssize_t)strlen(ka1));
        assert(handle_http_one_req(fds[1], bcm2_none, ip_owner, 1) == 1);
        ssize_t n1 = read(fds[0], resp, sizeof(resp) - 1);
        assert(n1 > 0);
        resp[n1] = '\0';
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "Connection: keep-alive") != NULL);
        assert(file_exists(td_on));
        assert(file_exists(td_rem));

        /* Request #2 on THE SAME socket: GET /api/status must see temp_dev_active=1 & bcm0_ip */
        const char *ka2 =
            "GET /api/status HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n\r\n";
        assert(write(fds[0], ka2, strlen(ka2)) == (ssize_t)strlen(ka2));
        assert(handle_http_one_req(fds[1], bcm2_none, ip_owner, 1) == 1);
        ssize_t n2 = read(fds[0], resp, sizeof(resp) - 1);
        assert(n2 > 0);
        resp[n2] = '\0';
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "Connection: keep-alive") != NULL);
        assert(strstr(resp, "\"bcm0_ip\":\"10.174.189.1\"") != NULL);
        assert(strstr(resp, "\"temp_dev_active\":1") != NULL);
        assert(strstr(resp, "\"temp_dev_remain\":1800") != NULL);

        /* Request #3 on THE SAME socket: POST temp_dev_off with Connection: close */
        const char *ka3 =
            "POST /api/action HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nConnection: close\r\nContent-Length: 16\r\n\r\nact=temp_dev_off";
        assert(write(fds[0], ka3, strlen(ka3)) == (ssize_t)strlen(ka3));
        assert(handle_http_one_req(fds[1], bcm2_none, ip_owner, 1) == 0);
        ssize_t n3 = read(fds[0], resp, sizeof(resp) - 1);
        assert(n3 > 0);
        resp[n3] = '\0';
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "Connection: close") != NULL);
        assert(!file_exists(td_on));
        assert(file_exists(td_off));

        close(fds[0]);
        close(fds[1]);
        unsetenv("NETD_TEMP_ON_PATH");
        unsetenv("NETD_TEMP_OFF_PATH");
        unsetenv("NETD_TEMP_REM_PATH");
    }

    /* 13) auto_bcm2_on / auto_bcm2_off 持久化开关（含空热点防误开）+ stock_wpa 状态透出 */
    {
        char td_on[320], td_off[320], td_rem[320], wpa_p[320], auto_p[320];
        snprintf(td_on, sizeof(td_on), "%s/t13_on", tmpdir);
        snprintf(td_off, sizeof(td_off), "%s/t13_off", tmpdir);
        snprintf(td_rem, sizeof(td_rem), "%s/t13_rem", tmpdir);
        snprintf(wpa_p, sizeof(wpa_p), "%s/t13_wpa.conf", tmpdir);
        snprintf(auto_p, sizeof(auto_p), "%s/t13_auto_bcm2", tmpdir);
        setenv("NETD_TEMP_ON_PATH", td_on, 1);
        setenv("NETD_TEMP_OFF_PATH", td_off, 1);
        setenv("NETD_TEMP_REM_PATH", td_rem, 1);
        setenv("NETD_WPA_CONF_PATH", wpa_p, 1);
        setenv("NETD_AUTO_BCM2_PATH", auto_p, 1);
        setenv("NETD_TEST_STOCK_WPA", "1", 1);

        /* 无热点配置时，禁止开启 auto_bcm2 */
        const char *req_on =
            "POST /api/action HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 16\r\n\r\nact=auto_bcm2_on";
        run_http_req(req_on, strlen(req_on), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 400") != NULL);
        assert(!file_exists(auto_p));

        /* 写入 1 个热点后开启 auto_bcm2 必须成功，并在 /api/status 暴露 auto_bcm2=1 & stock_wpa=1 */
        FILE *wfp = fopen(wpa_p, "w");
        assert(wfp != NULL);
        fputs("ctrl_interface=/var/run/wpa_supplicant\nnetwork={\n  ssid=\"MyPhone\"\n  psk=\"12345678\"\n}\n", wfp);
        fclose(wfp);

        run_http_req(req_on, strlen(req_on), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(file_exists(auto_p));

        const char *req_st = "GET /api/status HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_st, strlen(req_st), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "\"auto_bcm2\":1") != NULL);
        assert(strstr(resp, "\"stock_wpa\":1") != NULL);
        assert(strstr(resp, "\"temp_dev_active\":1") != NULL);

        /* 关闭 auto_bcm2 必须删掉持久化标记并写 temp_off 立即恢复零干扰 */
        const char *req_off =
            "POST /api/action HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 17\r\n\r\nact=auto_bcm2_off";
        run_http_req(req_off, strlen(req_off), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(!file_exists(auto_p));
        assert(file_exists(td_off));

        unsetenv("NETD_TEMP_ON_PATH");
        unsetenv("NETD_TEMP_OFF_PATH");
        unsetenv("NETD_TEMP_REM_PATH");
        unsetenv("NETD_WPA_CONF_PATH");
        unsetenv("NETD_AUTO_BCM2_PATH");
        unsetenv("NETD_TEST_STOCK_WPA");
    }

    /* 14) v23_rate10 / v23_fps20 新白闪排查开关 + 旧开关兼容 + no_online_main_user 弹窗开关（status + diag 同步） */
    {
        char cl_dir[320], pf_dir[320], f_ac[384], f_r10[384], f_20[384], f_gl[384], f_rg[384], f_pf[384];
        snprintf(cl_dir, sizeof(cl_dir), "%s/cl_toggles", tmpdir);
        snprintf(pf_dir, sizeof(pf_dir), "%s/pf_toggles", tmpdir);
        assert(mkdir(cl_dir, 0755) == 0);
        snprintf(f_ac, sizeof(f_ac), "%s/v23_always_clear", cl_dir);
        snprintf(f_r10, sizeof(f_r10), "%s/v23_rate10", cl_dir);
        snprintf(f_20, sizeof(f_20), "%s/v23_fps20", cl_dir);
        snprintf(f_gl, sizeof(f_gl), "%s/v23_gl_finish", cl_dir);
        snprintf(f_rg, sizeof(f_rg), "%s/v23_map_rgba32", cl_dir);
        snprintf(f_pf, sizeof(f_pf), "%s/no_online_main_user", pf_dir);
        setenv("NETD_CLUSTER_DIR", cl_dir, 1);
        setenv("NETD_POPUP_FILTER_DIR", pf_dir, 1);

        /* 默认全部关闭 */
        const char *req_st = "GET /api/status HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_st, strlen(req_st), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "\"v23_always_clear\":0") != NULL);
        assert(strstr(resp, "\"v23_rate10\":0") != NULL);
        assert(strstr(resp, "\"v23_fps20\":0") != NULL);
        assert(strstr(resp, "\"v23_gl_finish\":0") != NULL);
        assert(strstr(resp, "\"v23_map_rgba32\":0") != NULL);
        assert(strstr(resp, "\"no_online_main_user\":0") != NULL);

        /* 依次开启新旧白闪开关与弹窗开关（pf_dir 不存在时应自动 mkdir） */
        const char *req_ac =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 27\r\n\r\nname=v23_always_clear&val=1";
        run_http_req(req_ac, strlen(req_ac), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(f_ac));

        const char *req_r10 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 21\r\n\r\nname=v23_rate10&val=1";
        run_http_req(req_r10, strlen(req_r10), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(f_r10));

        const char *req_20 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 20\r\n\r\nname=v23_fps20&val=1";
        run_http_req(req_20, strlen(req_20), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(f_20));

        const char *req_gl =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 24\r\n\r\nname=v23_gl_finish&val=1";
        run_http_req(req_gl, strlen(req_gl), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(f_gl));

        const char *req_rg =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 25\r\n\r\nname=v23_map_rgba32&val=1";
        run_http_req(req_rg, strlen(req_rg), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(f_rg));

        const char *req_pf =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 30\r\n\r\nname=no_online_main_user&val=1";
        run_http_req(req_pf, strlen(req_pf), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(f_pf));

        /* /api/status 与 /api/diag 均必须实时反映全部开关=1 */
        run_http_req(req_st, strlen(req_st), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "\"v23_always_clear\":1") != NULL);
        assert(strstr(resp, "\"v23_rate10\":1") != NULL);
        assert(strstr(resp, "\"v23_fps20\":1") != NULL);
        assert(strstr(resp, "\"v23_gl_finish\":1") != NULL);
        assert(strstr(resp, "\"v23_map_rgba32\":1") != NULL);
        assert(strstr(resp, "\"no_online_main_user\":1") != NULL);

        const char *req_diag = "GET /api/diag HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_diag, strlen(req_diag), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "v23_always_clear=1 v23_rate10=1 v23_fps20=1 v23_gl_finish=1 v23_map_rgba32=1 no_online_main_user=1") != NULL);

        /* 依次关闭并核验文件删除 */
        const char *req_ac0 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 27\r\n\r\nname=v23_always_clear&val=0";
        run_http_req(req_ac0, strlen(req_ac0), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(f_ac));

        const char *req_r100 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 21\r\n\r\nname=v23_rate10&val=0";
        run_http_req(req_r100, strlen(req_r100), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(f_r10));

        const char *req_200 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 20\r\n\r\nname=v23_fps20&val=0";
        run_http_req(req_200, strlen(req_200), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(f_20));

        const char *req_gl0 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 24\r\n\r\nname=v23_gl_finish&val=0";
        run_http_req(req_gl0, strlen(req_gl0), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(f_gl));

        const char *req_rg0 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 25\r\n\r\nname=v23_map_rgba32&val=0";
        run_http_req(req_rg0, strlen(req_rg0), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(f_rg));

        const char *req_pf0 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 30\r\n\r\nname=no_online_main_user&val=0";
        run_http_req(req_pf0, strlen(req_pf0), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(f_pf));

        unsetenv("NETD_CLUSTER_DIR");
        unsetenv("NETD_POPUP_FILTER_DIR");
    }

    /* 15) /api/theme/live 原地覆写不调 rename + 递增 seq；/api/theme/save 原子写并保留旧文件防截断 */
    {
        char eso_dir[320], bin_dir[352], apps_dir[384], cl_root[400], th_dir[416], saved_js[448], live_js[448], live_new[460], live_seq[460], new_js[460];
        snprintf(eso_dir, sizeof(eso_dir), "%s/eso", tmpdir);
        snprintf(bin_dir, sizeof(bin_dir), "%s/bin", eso_dir);
        snprintf(apps_dir, sizeof(apps_dir), "%s/apps", bin_dir);
        snprintf(cl_root, sizeof(cl_root), "%s/cluster", apps_dir);
        snprintf(th_dir, sizeof(th_dir), "%s/themes_user", cl_root);
        snprintf(saved_js, sizeof(saved_js), "%s/my_theme.js", th_dir);
        snprintf(live_js, sizeof(live_js), "%s/live_theme.js", tmpdir);
        snprintf(live_new, sizeof(live_new), "%s.new", live_js);
        snprintf(live_seq, sizeof(live_seq), "%s/live_theme_seq", tmpdir);
        snprintf(new_js, sizeof(new_js), "%s.new", saved_js);
        assert(mkdir(eso_dir, 0755) == 0 || errno == EEXIST);
        assert(mkdir(bin_dir, 0755) == 0 || errno == EEXIST);
        assert(mkdir(apps_dir, 0755) == 0 || errno == EEXIST);
        assert(mkdir(cl_root, 0755) == 0 || errno == EEXIST);
        setenv("NETD_THEME_LIVE_PATH", live_js, 1);
        setenv("NETD_THEME_LIVE_SEQ_PATH", live_seq, 1);
        setenv("NETD_CLUSTER_DIR", cl_root, 1);

        /* 捕获 stderr 校验 /api/theme/live、/api/theme/save、/api/theme/select(reset) 状态日志（零皮肤正文泄漏） */
        char log_cap[460];
        snprintf(log_cap, sizeof(log_cap), "%s/theme_netd_stderr.log", tmpdir);
        fflush(stderr);
        int saved_stderr = dup(STDERR_FILENO);
        assert(saved_stderr >= 0);
        int cap_fd = open(log_cap, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        assert(cap_fd >= 0);
        assert(dup2(cap_fd, STDERR_FILENO) >= 0);
        close(cap_fd);

        /* 先热试跑写入 live_js（内存收齐单次落盘、不建 .new、不调 rename，且写入递增 seq） */
        const char *live_body = "const THEME={name:'LIVE_SECRET_BODY_TOKEN'};";
        char req_live[512];
        int n_live = snprintf(req_live, sizeof(req_live),
            "POST /api/theme/live HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: %zu\r\n\r\n%s",
            strlen(live_body), live_body);
        assert(n_live > 0 && (size_t)n_live < sizeof(req_live));
        run_http_req(req_live, (size_t)n_live, ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(live_js) && !file_exists(live_new));
        assert(file_exists(live_seq));
        char seq1[32] = {0}, seq2[32] = {0}, seq_after_trunc[32] = {0};
        FILE *qfp = fopen(live_seq, "r");
        assert(qfp != NULL && fgets(seq1, sizeof(seq1), qfp) != NULL);
        fclose(qfp);
        run_http_req(req_live, (size_t)n_live, ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(live_new));
        qfp = fopen(live_seq, "r");
        assert(qfp != NULL && fgets(seq2, sizeof(seq2), qfp) != NULL);
        fclose(qfp);
        assert(atoi(seq2) > atoi(seq1));

        /* 模拟 /api/theme/live 慢网中途断流（声明 Content-Length=100 但仅传 10B）：
         * 必须返回 400、不破坏原有 live_js 内容且不递增 live_seq（证明已收齐内存后再落盘） */
        const char *req_live_trunc =
            "POST /api/theme/live HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 100\r\n\r\nconst HALF";
        run_http_req(req_live_trunc, strlen(req_live_trunc), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 400") != NULL && file_exists(live_js));
        char live_chk[128];
        FILE *lfp = fopen(live_js, "rb");
        assert(lfp != NULL);
        size_t ln = fread(live_chk, 1, sizeof(live_chk) - 1, lfp);
        live_chk[ln] = '\0';
        fclose(lfp);
        assert(strcmp(live_chk, live_body) == 0);
        qfp = fopen(live_seq, "r");
        assert(qfp != NULL && fgets(seq_after_trunc, sizeof(seq_after_trunc), qfp) != NULL);
        fclose(qfp);
        assert(atoi(seq_after_trunc) == atoi(seq2));

        /* 再固化保存到 saved_js：成功必须原子替换并清理 live_js 与 live_seq，无残留 .new */
        const char *save_body = "const THEME={name:'SAVED_V1_SECRET_BODY'};";
        char req_save[512];
        int n_save = snprintf(req_save, sizeof(req_save),
            "POST /api/theme/save HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: %zu\r\n\r\n%s",
            strlen(save_body), save_body);
        assert(n_save > 0 && (size_t)n_save < sizeof(req_save));
        run_http_req(req_save, (size_t)n_save, ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(file_exists(saved_js) && !file_exists(live_js) && !file_exists(live_seq) && !file_exists(new_js));

        /* 模拟半截断上传（声明 Content-Length=100 但实际只发 10B）：必须返回 400 且保留原有 SAVED_V1 不被损坏 */
        const char *req_trunc =
            "POST /api/theme/save HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 100\r\n\r\nconst BAD=";
        run_http_req(req_trunc, strlen(req_trunc), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 400") != NULL && !file_exists(new_js));
        char check_buf[128];
        FILE *sfp = fopen(saved_js, "rb");
        assert(sfp != NULL);
        size_t sn = fread(check_buf, 1, sizeof(check_buf) - 1, sfp);
        check_buf[sn] = '\0';
        fclose(sfp);
        assert(strcmp(check_buf, save_body) == 0);

        /* 验证 /api/theme/select (act=reset) 清理 saved_js 并打简洁状态日志 */
        const char *req_reset =
            "POST /api/theme/select HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 9\r\n\r\nact=reset";
        run_http_req(req_reset, strlen(req_reset), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(saved_js) && !file_exists(live_js));

        fflush(stderr);
        assert(dup2(saved_stderr, STDERR_FILENO) >= 0);
        close(saved_stderr);

        char log_txt[2048];
        FILE *lgf = fopen(log_cap, "rb");
        assert(lgf != NULL);
        size_t lgn = fread(log_txt, 1, sizeof(log_txt) - 1, lgf);
        log_txt[lgn] = '\0';
        fclose(lgf);
        assert(strstr(log_txt, "theme live ok: bytes=") != NULL);
        assert(strstr(log_txt, "theme save ok: bytes=") != NULL);
        assert(strstr(log_txt, "theme reset ok: reverted to builtin") != NULL);
        assert(strstr(log_txt, "LIVE_SECRET_BODY_TOKEN") == NULL);
        assert(strstr(log_txt, "SAVED_V1_SECRET_BODY") == NULL);

        unsetenv("NETD_THEME_LIVE_PATH");
        unsetenv("NETD_THEME_LIVE_SEQ_PATH");
        unsetenv("NETD_CLUSTER_DIR");
    }

    /* 16) /api/diag 脱敏 media_state 状态摘要：含 active/playing/source/app/title_len/cover_set/cseq/seq 且零歌名/歌手明文 */
    {
        char mpath[320];
        snprintf(mpath, sizeof(mpath), "%s/media.state", tmpdir);
        setenv("NETD_MEDIA_STATE_PATH", mpath, 1);

        FILE *mfp = fopen(mpath, "wb");
        assert(mfp != NULL);
        fputs("active=1\nplaying=1\nsource=carplay\napp=QQ音乐\n"
              "title=SecretSong\nartist=SecretSinger\nalbum=SecretAlbum\n"
              "pos=12000\ndur=240000\ncover=/ramdisks/sys/si/carplay_cover_art_1.jpg\n"
              "cseq=3\nseq=42\nEND=1\n", mfp);
        fclose(mfp);

        const char *req_diag = "GET /api/diag HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_diag, strlen(req_diag), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "media_state: present=1 active=1 playing=1 source=carplay app=QQ音乐 title_len=10 cover_set=1 cseq=3 seq=42") != NULL);
        assert(strstr(resp, "SecretSong") == NULL);
        assert(strstr(resp, "SecretSinger") == NULL);
        assert(strstr(resp, "SecretAlbum") == NULL);

        /* 核验 /tmp/v23_cover.log 与 /tmp/carlife_probe.log 均已纳入 SYS_LOG_ALLOW（同步进入 /api/diag 与 /api/dl 白名单） */
        int found_cover_log = 0, found_carlife_log = 0;
        for (int i = 0; SYS_LOG_ALLOW[i]; i++) {
            if (strcmp(SYS_LOG_ALLOW[i], "v23_cover.log") == 0) found_cover_log = 1;
            if (strcmp(SYS_LOG_ALLOW[i], "carlife_probe.log") == 0) found_carlife_log = 1;
        }
        assert(found_cover_log == 1 && found_carlife_log == 1);

        unsetenv("NETD_MEDIA_STATE_PATH");
    }

    /* 17) /api/action act=toggle_map 写入递增序号 + 0666 权限（防非 root J9 delete 失败死循环，Issue #32） */
    {
        char tpath[320], b1[64], b2[64];
        snprintf(tpath, sizeof(tpath), "%s/vwcn_toggle", tmpdir);
        setenv("NETD_TOGGLE_PATH", tpath, 1);

        const char *req_tg =
            "POST /api/action HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 14\r\n\r\nact=toggle_map";
        run_http_req(req_tg, strlen(req_tg), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(tpath));
        FILE *tf1 = fopen(tpath, "rb");
        assert(tf1 != NULL);
        size_t n1 = fread(b1, 1, sizeof(b1) - 1, tf1);
        b1[n1] = '\0';
        fclose(tf1);
        assert(strncmp(b1, "seq=1 ", 6) == 0);
        struct stat st_tg;
        assert(stat(tpath, &st_tg) == 0 && (st_tg.st_mode & 0666) == 0666);

        run_http_req(req_tg, strlen(req_tg), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        FILE *tf2 = fopen(tpath, "rb");
        assert(tf2 != NULL);
        size_t n2 = fread(b2, 1, sizeof(b2) - 1, tf2);
        b2[n2] = '\0';
        fclose(tf2);
        assert(strncmp(b2, "seq=2 ", 6) == 0);
        assert(strcmp(b1, b2) != 0);

        unsetenv("NETD_TOGGLE_PATH");
    }

    /* 18) /tmp/netd_alive 0644 存活哨兵（原地写不建 .new / 不调 rename，且显式 chmod 0644 抵抗严格 umask） */
    {
        char alive_p[320], alive_new[336], abuf[64], exp_pid[32];
        snprintf(alive_p, sizeof(alive_p), "%s/netd_alive", tmpdir);
        snprintf(alive_new, sizeof(alive_new), "%s.new", alive_p);
        setenv("NETD_ALIVE_PATH", alive_p, 1);
        assert(mkdir(alive_new, 0755) == 0); /* 阻塞 .new 证明绝不依赖 rename() */

        mode_t prev_um = umask(0077);
        int arc = write_netd_alive_sentinel();
        umask(prev_um);
        assert(arc == 0);
        struct stat st_al;
        assert(stat(alive_p, &st_al) == 0 && (st_al.st_mode & 0777) == 0644);
        FILE *afp = fopen(alive_p, "rb");
        assert(afp != NULL);
        size_t an = fread(abuf, 1, sizeof(abuf) - 1, afp);
        abuf[an] = '\0';
        fclose(afp);
        snprintf(exp_pid, sizeof(exp_pid), "%ld\n", (long)getpid());
        assert(strcmp(abuf, exp_pid) == 0);
        assert(rmdir(alive_new) == 0);
        unlink(alive_p);
        unsetenv("NETD_ALIVE_PATH");
    }

    /* Cleanup */
    char rmcmd[384];
    snprintf(rmcmd, sizeof(rmcmd), "rm -rf %s", tmpdir);
    if (system(rmcmd) != 0) {}
}

typedef struct {
    int  fd;
    volatile int stop;
    int  next_id;
    int  added_cnt;
    int  enabled_cnt;
    int  removed_cnt;
    int  disconnect_cnt;
    int  scan_iv_5_cnt;
    int  reconnect_cnt;
    int  reassociate_cnt;
    int  ap_scan_val;
    int  ap_scan_set_1_cnt;
    int  ap_scan_restore_0_cnt;
    int  filter_ssids_val;
    int  filter_ssids_cleared;
    int  filter_ssids_restored;
    char freq_list_val[64];
    int  freq_list_cleared;
    int  freq_list_restored;
    int  ssid_quoted_fix_cnt;
    int  wpa2_proto_cnt;
    int  wpa2_pmf0_cnt;
    volatile int attach_cnt;
    volatile int detach_cnt;
    int  has_mon;
    struct sockaddr_un mon_peer;
    socklen_t mon_plen;
    int  stock_net0_removed;
    int  status_calls;
} mock_wpa_srv_t;

static void *mock_wpa_thread(void *arg) {
    mock_wpa_srv_t *s = (mock_wpa_srv_t *)arg;
    while (!s->stop) {
        struct pollfd pfd;
        pfd.fd = s->fd;
        pfd.events = POLLIN;
        if (poll(&pfd, 1, 50) <= 0) continue;
        char buf[512];
        struct sockaddr_un peer;
        socklen_t plen = sizeof(peer);
        ssize_t n = recvfrom(s->fd, buf, sizeof(buf) - 1, 0, (struct sockaddr *)&peer, &plen);
        if (n <= 0) continue;
        buf[n] = '\0';
        char rep[512];
        if (strcmp(buf, "PING") == 0) {
            snprintf(rep, sizeof(rep), "PONG\n");
        } else if (strcmp(buf, "GET ap_scan") == 0) {
            snprintf(rep, sizeof(rep), "%d\n", s->ap_scan_val);
        } else if (strcmp(buf, "GET country") == 0) {
            snprintf(rep, sizeof(rep), "CN\n");
        } else if (strcmp(buf, "GET filter_ssids") == 0) {
            snprintf(rep, sizeof(rep), "%d\n", s->filter_ssids_val);
        } else if (strcmp(buf, "SET filter_ssids 0") == 0) {
            s->filter_ssids_val = 0;
            s->filter_ssids_cleared++;
            snprintf(rep, sizeof(rep), "OK\n");
        } else if (strcmp(buf, "SET filter_ssids 1") == 0) {
            s->filter_ssids_val = 1;
            s->filter_ssids_restored++;
            snprintf(rep, sizeof(rep), "OK\n");
        } else if (strcmp(buf, "GET freq_list") == 0) {
            snprintf(rep, sizeof(rep), "%s\n", s->freq_list_val);
        } else if (strncmp(buf, "SET freq_list ", 14) == 0) {
            if (buf[14] == '\0') {
                s->freq_list_val[0] = '\0';
                s->freq_list_cleared++;
            } else {
                snprintf(s->freq_list_val, sizeof(s->freq_list_val), "%.63s", buf + 14);
                s->freq_list_restored++;
            }
            snprintf(rep, sizeof(rep), "OK\n");
        } else if (strcmp(buf, "GET pmf") == 0) {
            snprintf(rep, sizeof(rep), "1\n");
        } else if (strncmp(buf, "AP_SCAN ", 8) == 0) {
            int v = atoi(buf + 8);
            s->ap_scan_val = v;
            if (v == 1) s->ap_scan_set_1_cnt++;
            else if (v == 0) s->ap_scan_restore_0_cnt++;
            snprintf(rep, sizeof(rep), "OK\n");
        } else if (strcmp(buf, "ADD_NETWORK") == 0) {
            int nid = s->next_id++;
            s->added_cnt++;
            snprintf(rep, sizeof(rep), "%d\n", nid);
        } else if (strncmp(buf, "GET_NETWORK 1 ssid", 18) == 0) {
            /* 模拟 wpa_supplicant-2.5-wapi 误把十六进制当成字面量字符串返回，验证自动回退引号 ASCII */
            snprintf(rep, sizeof(rep), "\"41495f5a54455f4d494649\"\n");
        } else if (strncmp(buf, "GET_NETWORK 2 ssid", 18) == 0) {
            snprintf(rep, sizeof(rep), "\"PhoneHotspot\"\n");
        } else if (strncmp(buf, "SET_NETWORK ", 12) == 0) {
            if (strstr(buf, "1 ssid \"AI_ZTE_MIFI\"") != NULL) s->ssid_quoted_fix_cnt++;
            if (strstr(buf, " proto RSN WPA") != NULL) s->wpa2_proto_cnt++;
            if (strstr(buf, " ieee80211w 0") != NULL) s->wpa2_pmf0_cnt++;
            snprintf(rep, sizeof(rep), "OK\n");
        } else if (strncmp(buf, "ENABLE_NETWORK ", 15) == 0) {
            s->enabled_cnt++;
            snprintf(rep, sizeof(rep), "OK\n");
        } else if (strncmp(buf, "DISABLE_NETWORK ", 16) == 0) {
            snprintf(rep, sizeof(rep), "OK\n");
        } else if (strncmp(buf, "REMOVE_NETWORK ", 15) == 0) {
            int nid = atoi(buf + 15);
            if (nid == 0) s->stock_net0_removed = 1;
            s->removed_cnt++;
            snprintf(rep, sizeof(rep), "OK\n");
        } else if (strcmp(buf, "SCAN_INTERVAL 5") == 0) {
            s->scan_iv_5_cnt++;
            snprintf(rep, sizeof(rep), "OK\n");
        } else if (strcmp(buf, "RECONNECT") == 0) {
            s->reconnect_cnt++;
            snprintf(rep, sizeof(rep), "OK\n");
        } else if (strncmp(buf, "SELECT_NETWORK ", 15) == 0) {
            snprintf(rep, sizeof(rep), "OK\n");
        } else if (strcmp(buf, "REASSOCIATE") == 0) {
            s->reassociate_cnt++;
            snprintf(rep, sizeof(rep), "OK\n");
            if (s->has_mon) {
                const char *ev1 = "<3>Trying to associate with aa:bb:cc:dd:ee:ff (SSID='AI_ZTE_MIFI' freq=2462 MHz)";
                const char *ev2 = "<3>CTRL-EVENT-ASSOC-REJECT bssid=aa:bb:cc:dd:ee:ff status_code=1";
                const char *ev3 = "<3>CTRL-EVENT-CONNECTED - Connection to aa:bb:cc:dd:ee:ff completed [id=1]";
                (void)sendto(s->fd, ev1, strlen(ev1), 0, (struct sockaddr *)&s->mon_peer, s->mon_plen);
                (void)sendto(s->fd, ev2, strlen(ev2), 0, (struct sockaddr *)&s->mon_peer, s->mon_plen);
                (void)sendto(s->fd, ev3, strlen(ev3), 0, (struct sockaddr *)&s->mon_peer, s->mon_plen);
            }
        } else if (strcmp(buf, "ATTACH") == 0) {
            s->attach_cnt++;
            s->has_mon = 1;
            s->mon_peer = peer;
            s->mon_plen = plen;
            snprintf(rep, sizeof(rep), "OK\n");
        } else if (strcmp(buf, "DETACH") == 0) {
            s->detach_cnt++;
            s->has_mon = 0;
            snprintf(rep, sizeof(rep), "OK\n");
        } else if (strcmp(buf, "SCAN") == 0) {
            snprintf(rep, sizeof(rep), "OK\n");
        } else if (strcmp(buf, "DISCONNECT") == 0) {
            s->disconnect_cnt++;
            snprintf(rep, sizeof(rep), "OK\n");
        } else if (strcmp(buf, "STATUS") == 0) {
            s->status_calls++;
            if (s->status_calls == 1) {
                snprintf(rep, sizeof(rep), "wpa_state=SCANNING\naddress=ce:30:79:ef:db:b6\n");
            } else {
                snprintf(rep, sizeof(rep), "bssid=5c:7d:ae:69:24:36\nssid=TEST_MIFI\nwpa_state=COMPLETED\n");
            }
        } else {
            snprintf(rep, sizeof(rep), "FAIL\n");
        }
        (void)sendto(s->fd, rep, strlen(rep), 0, (struct sockaddr *)&peer, plen);
    }
    return NULL;
}

static void test_wpa_ctrl_zero_kill(void) {
    char tmpdir[] = "/tmp/netd_wpa_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);

    char conf_path[128], ids_path[128], state_path[128], srv_path[104];
    snprintf(conf_path, sizeof(conf_path), "%s/wpa.conf", tmpdir);
    snprintf(ids_path, sizeof(ids_path), "%s/netids", tmpdir);
    snprintf(state_path, sizeof(state_path), "%s/state", tmpdir);
    snprintf(srv_path, sizeof(srv_path), "%s/bcm2", tmpdir);

    FILE *fp = fopen(conf_path, "wb");
    assert(fp != NULL);
    fputs("ctrl_interface=/var/run/wpa_supplicant\n"
          "network={\n"
          "    ssid=41495f5a54455f4d494649\n"
          "    scan_ssid=1\n"
          "    psk=\"TestPass1234\"\n"
          "    key_mgmt=WPA-PSK\n"
          "}\n"
          "network={\n"
          "    ssid=\"PhoneHotspot\"\n"
          "    psk=\"AnotherPass88\"\n"
          "}\n", fp);
    fclose(fp);

    wpa_net_cfg_t parsed[WPA_MAX_NETS];
    int pn = parse_wpa_conf_file(conf_path, parsed, WPA_MAX_NETS);
    assert(pn == 2);
    assert(strcmp(parsed[0].ssid, "41495f5a54455f4d494649") == 0);
    assert(strcmp(parsed[0].psk, "\"TestPass1234\"") == 0);
    assert(strcmp(parsed[0].key_mgmt, "WPA-PSK") == 0);
    assert(parsed[0].scan_ssid == 1);
    assert(strcmp(parsed[1].ssid, "\"PhoneHotspot\"") == 0);
    assert(strcmp(parsed[1].key_mgmt, "WPA-PSK") == 0);

    int sfd = socket(AF_UNIX, SOCK_DGRAM, 0);
    assert(sfd >= 0);
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, srv_path, sizeof(sa.sun_path) - 1);
    assert(bind(sfd, (struct sockaddr *)&sa, (socklen_t)sizeof(sa)) == 0);

    mock_wpa_srv_t srv;
    memset(&srv, 0, sizeof(srv));
    srv.fd = sfd;
    srv.next_id = 1;     /* 预留 id=0 模拟原厂既有网络，断言绝不误删 */
    srv.ap_scan_val = 0; /* 模拟原厂默认 ap_scan=0，验证注入升至 1 且清理恢复为 0 */
    srv.filter_ssids_val = 1;
    snprintf(srv.freq_list_val, sizeof(srv.freq_list_val), "2412 2437 2462");
    pthread_t th;
    assert(pthread_create(&th, NULL, mock_wpa_thread, &srv) == 0);

    /* 1) 零杀进程注入 2 条网络（验证 AP_SCAN 1、filter_ssids/freq_list 清空、SSID 引号回退与 WPA2 参数） */
    int added = wpa_ctrl_inject_from_file(srv_path, tmpdir, conf_path, ids_path);
    assert(added == 2);
    assert(g_ctrl_injected_cnt == 2);
    assert(g_ctrl_ids[0] == 1 && g_ctrl_ids[1] == 2);
    assert(g_ctrl_orig_ap_scan == 0);
    assert(srv.added_cnt == 2 && srv.enabled_cnt == 2 && srv.scan_iv_5_cnt == 1);
    assert(srv.reconnect_cnt == 1 && srv.reassociate_cnt == 1 && srv.ap_scan_set_1_cnt == 1);
    assert(srv.filter_ssids_cleared == 1 && srv.freq_list_cleared == 1);
    assert(srv.ssid_quoted_fix_cnt == 1);
    assert(srv.wpa2_proto_cnt == 2 && srv.wpa2_pmf0_cnt == 2);
    assert(strstr(g_ctrl_last_inject_info, "ap_scan=0->1(OK)") != NULL);
    assert(strstr(g_ctrl_last_inject_info, "country=CN") != NULL);
    assert(strstr(g_ctrl_last_inject_info, "ssid_chk=1/1/0") != NULL);
    assert(file_exists(ids_path));

    /* 1b) 原厂 conf 路径提取、脱敏全局读取与实时 ATTACH 事件抓包（零隐私断言） */
    {
        char cp1[128], cp2[128];
        assert(wpa_extract_conf_path("/armle/usr/sbin/wpa_supplicant-2.5-wapi -tdd -D qwdi -ibcm2 -c/ramdisks/sys/connect/wpa_supplicant.conf", cp1, sizeof(cp1)) == 0);
        assert(strcmp(cp1, "/ramdisks/sys/connect/wpa_supplicant.conf") == 0);
        assert(wpa_extract_conf_path("wpa_supplicant -i bcm2 -c /tmp/alt.conf", cp2, sizeof(cp2)) == 0);
        assert(strcmp(cp2, "/tmp/alt.conf") == 0);

        char stock_conf[128], sc_sum[256];
        snprintf(stock_conf, sizeof(stock_conf), "%s/stock.conf", tmpdir);
        FILE *sfp = fopen(stock_conf, "wb");
        assert(sfp != NULL);
        fputs("ctrl_interface=/var/run/wpa_supplicant\n"
              "ap_scan=1\n"
              "p2p_disabled=1\n"
              "freq_list=2412 2462\n"
              "sae_password=NeverLeakMe\n"
              "network={\n"
              "    ssid=\"StockHiddenSSID\"\n"
              "    psk=\"StockSecretKey\"\n"
              "}\n", sfp);
        fclose(sfp);
        int snets = -1;
        assert(wpa_summarize_stock_conf(stock_conf, sc_sum, sizeof(sc_sum), &snets) == 0);
        assert(snets == 1);
        assert(strstr(sc_sum, "p2p_disabled=1") != NULL);
        assert(strstr(sc_sum, "freq_list=2412 2462") != NULL);
        assert(strstr(sc_sum, "NeverLeakMe") == NULL);
        assert(strstr(sc_sum, "StockHiddenSSID") == NULL);
        assert(strstr(sc_sum, "StockSecretKey") == NULL);

        char ev_buf[512], r_sel[24], r_ra[24];
        int ec = wpa_ctrl_capture_select_events(srv_path, tmpdir, 1, ev_buf, sizeof(ev_buf),
                                                r_sel, sizeof(r_sel), r_ra, sizeof(r_ra));
        assert(ec == 3);
        assert(strcmp(r_sel, "OK") == 0 && strcmp(r_ra, "OK") == 0);
        assert(srv.attach_cnt == 1 && srv.detach_cnt == 1);
        assert(strstr(ev_buf, "CTRL-EVENT-ASSOC-REJECT") != NULL);
        assert(strstr(ev_buf, "status_code=1") != NULL);
        assert(strstr(ev_buf, "freq=2462 MHz") != NULL);
        assert(strstr(ev_buf, "aa:bb:cc") == NULL);
        assert(strstr(ev_buf, "AI_ZTE_MIFI") == NULL);
    }

    /* 2) 零隐私诊断解析器断言：绝不输出 SSID/BSSID，准确识别禁用状态与 2.4G/5G 命中 */
    {
        char ln_out[128];
        int pres = 0, dis = 0;
        const char *mock_ln =
            "network id / ssid / bssid / flags\n"
            "0\tSecretStockSSID\tany\t[DISABLED]\n"
            "1\tAI_ZTE_MIFI\tany\t[TEMP-DISABLED]\n"
            "2\tPhoneHotspot\tany\t\n";
        wpa_format_list_networks(mock_ln, g_ctrl_ids, g_ctrl_injected_cnt, ln_out, sizeof(ln_out), &pres, &dis);
        assert(pres == 2 && dis == 1);
        assert(strstr(ln_out, "0:[DISABLED]") != NULL);
        assert(strstr(ln_out, "1*:[TEMP-DISABLED]") != NULL);
        assert(strstr(ln_out, "2*:[ENABLED]") != NULL);
        assert(strstr(ln_out, "SecretStockSSID") == NULL);
        assert(strstr(ln_out, "AI_ZTE_MIFI") == NULL);
        assert(strstr(ln_out, "PhoneHotspot") == NULL);

        const char *mock_scan =
            "bssid / frequency / signal level / flags / ssid\n"
            "11:22:33:44:55:66\t2437\t-60\t[WPA2-PSK-CCMP][ESS]\tNeighbor24G\n"
            "aa:bb:cc:dd:ee:ff\t5745\t-46\t[WPA2-PSK-CCMP][ESS]\tAI_ZTE_MIFI\n"
            "77:88:99:aa:bb:cc\t5180\t-72\t[WPA2-PSK-CCMP][ESS]\t\\xe9\\x80\\x94\\xe9\\x94\\x90\n";
        wpa_scan_diag_t sd;
        wpa_analyze_scan_results(mock_scan, g_ctrl_ids,
                                 (const uint8_t (*)[32])g_ctrl_ssid_raw,
                                 g_ctrl_ssid_len, g_ctrl_injected_cnt, &sd);
        assert(sd.total == 3 && sd.n_2g == 1 && sd.n_5g == 2);
        assert(sd.target_hit == 1 && sd.hit_nid == 1 && sd.hit_freq == 5745 && sd.hit_rssi == -46);
        assert(strstr(sd.hit_flags, "WPA2-PSK") != NULL);
        assert(strstr(sd.hit_flags, "AI_ZTE_MIFI") == NULL);
        assert(strstr(sd.hit_flags, "aa:bb") == NULL);

        /* 验证 UTF-8 十六进制 SSID 与 SCAN_RESULTS \xNN 转义还原完全一致 */
        uint8_t utf8_conf[32], utf8_scan[32];
        size_t l1 = wpa_decode_conf_ssid("e98094e99490", utf8_conf, sizeof(utf8_conf));
        size_t l2 = wpa_decode_scan_ssid("\\xe9\\x80\\x94\\xe9\\x94\\x90", 24, utf8_scan, sizeof(utf8_scan));
        assert(l1 == 6 && l2 == 6 && memcmp(utf8_conf, utf8_scan, 6) == 0);

        /* 验证原厂命令行脱敏（正常参数保留，敏感字段打码） */
        char cmd_san[128];
        sanitize_wpa_cmdline("wpa_supplicant-2.5-wapi -D qwdi -i bcm2 -c /tmp/wpa.conf psk=TopSecret123\n",
                             cmd_san, sizeof(cmd_san));
        assert(strstr(cmd_san, "-D qwdi -i bcm2 -c /tmp/wpa.conf") != NULL);
        assert(strstr(cmd_san, "TopSecret123") == NULL);
        assert(strstr(cmd_san, "[REDACTED]") != NULL);
    }

    /* 3) 轮询 STATUS：先 SCANNING(0)，再 COMPLETED(1) */
    char stbuf[32];
    assert(wpa_ctrl_poll_status(srv_path, tmpdir, stbuf, sizeof(stbuf)) == 0);
    assert(strcmp(stbuf, "SCANNING") == 0);
    assert(wpa_ctrl_poll_status(srv_path, tmpdir, stbuf, sizeof(stbuf)) == 1);
    assert(strcmp(stbuf, "COMPLETED") == 0);

    /* 4) 关闭清理：仅删我们注入的 #1/#2，绝不动原厂 #0，且无损还原 ap_scan / filter_ssids / freq_list */
    write_tmp_text_inplace(state_path, "CONNECTED\n");
    wpa_ctrl_cleanup(srv_path, tmpdir, ids_path, state_path);
    assert(g_ctrl_injected_cnt == 0);
    assert(srv.removed_cnt == 2);
    assert(srv.disconnect_cnt == 1);
    assert(srv.ap_scan_restore_0_cnt == 1);
    assert(srv.filter_ssids_restored == 1);
    assert(srv.freq_list_restored == 1);
    assert(strcmp(srv.freq_list_val, "2412 2437 2462") == 0);
    assert(srv.stock_net0_removed == 0);
    assert(!file_exists(ids_path));
    assert(!file_exists(state_path));

    srv.stop = 1;
    pthread_join(th, NULL);
    close(sfd);
    unlink(srv_path);
    char rmcmd[256];
    snprintf(rmcmd, sizeof(rmcmd), "rm -rf %s", tmpdir);
    if (system(rmcmd) != 0) {}
}

/* 严格校验字符串为合法 UTF-8，防止日志截断劈开中文多字节字符 */
static int is_valid_utf8(const char *s, size_t n) {
    size_t i = 0;
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x80u) { i++; continue; }
        size_t need = 0;
        if ((c & 0xE0u) == 0xC0u) need = 2;
        else if ((c & 0xF0u) == 0xE0u) need = 3;
        else if ((c & 0xF8u) == 0xF0u) need = 4;
        else return 0;
        if (i + need > n) return 0;
        for (size_t k = 1; k < need; k++) {
            if (((unsigned char)s[i + k] & 0xC0u) != 0x80u) return 0;
        }
        i += need;
    }
    return 1;
}

static void test_diag_bundle_head_tail_and_fold(void) {
    char tmpdir[] = "/tmp/touareg_diag_p1_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);

    char pin_path[256], log_dir[256];
    snprintf(pin_path, sizeof(pin_path), "%s/web_pin", tmpdir);
    snprintf(log_dir, sizeof(log_dir), "%s/logs", tmpdir);
    assert(mkdir(log_dir, 0755) == 0);
    write_pin_file(pin_path, "839201\n");

    setenv("NETD_PIN_FILE", pin_path, 1);
    setenv("NETD_SYS_LOG_DIR", log_dir, 1);
    setenv("NETD_FORCE_SPEED_KMH", "0", 1);
    pin_reset_rate_limit();

    uint32_t ip_owner = htonl(0xC0A82B02u);
    size_t rcap = 300u * 1024u;
    char *resp = (char *)malloc(rcap);
    assert(resp != NULL);

    /* 1) >12KB cl_probe.log：前 4KB 握手头 + 省略分隔 + 后 10KB 尾部 + UTF-8/行边界完整 + 隐私脱敏 */
    {
        char p[320];
        snprintf(p, sizeof(p), "%s/cl_probe.log", log_dir);
        FILE *fp = fopen(p, "wb");
        assert(fp != NULL);
        fputs("[0.100] SessionSetup COLD_BOOT_HEAD_MARKER\n", fp);
        fputs("{\n", fp);
        fputs("    \"deviceID\" : \"20:0e:2b:98:34:44\"\n", fp);
        fputs("    \"macAddress\" : \"00:00:22:44:66:88\"\n", fp);
        fputs("    \"name\" : \"张三的iPhone\"\n", fp);
        fputs("}\n", fp);
        /* 中间填充约 28 KB 含中文 UTF-8 行，确保触发 >12KB 拆分且 tail_off 极可能落在中文字符中 */
        for (int i = 0; i < 420; i++) {
            fprintf(fp, "[%03d.123] MID_LINE_%04d 仪表画面中文测试数据_途锐全屏导航流_rx_ok\n", i + 1, i);
        }
        fputs("[998.000] SessionSetup TAIL_RECONNECT_MARKER\n", fp);
        fputs("    \"name\" : \"李四的CarPlay\"\n", fp);
        fputs("    \"deviceID\" : \"aa:bb:cc:dd:ee:ff\"\n", fp);
        fputs("[999.999] TAIL_FINAL_HEARTBEAT_OK\n", fp);
        fclose(fp);
    }

    /* 2) 13 KB 边界文件（12KB < fsz < 14KB）：头尾重叠区应无缝衔接、零重复、无 omitted 分隔行 */
    {
        char p[320];
        snprintf(p, sizeof(p), "%s/vwcn.log", log_dir);
        FILE *fp = fopen(p, "wb");
        assert(fp != NULL);
        for (int i = 0; i < 180; i++) {
            fprintf(fp, "[00:00:%02d] VWCN_OVERLAP_LINE_%04d payload=0123456789abcdef0123456789abcdef\n",
                    i % 60, i);
        }
        fclose(fp);
    }

    /* 3) >100 KB dio_cluster.log：头段 Identify/INJECT: 0x5200 保留 + 真实交替 RG_Update/in_payload 折叠
     *    + 纯连续 in_payload (RG) 折叠 + 尾部最新事件保留 */
    {
        char p[320];
        snprintf(p, sizeof(p), "%s/dio_cluster.log", log_dir);
        FILE *fp = fopen(p, "wb");
        assert(fp != NULL);
        fputs("[00:00:26] Identify: session=1 ok\n", fp);
        fputs("[00:00:27] INJECT: 0x5200 StartRouteGuidanceUpdates ok\n", fp);
        for (int i = 0; i < 220; i++) {
            fprintf(fp, "[00:%02d:%02d] sendToSession[%d]: sid=1 msgid=0x5201 (RG_Update)\n",
                    (i / 60) + 1, i % 60, i + 10);
            fprintf(fp, "    in_payload (RG) (144 bytes): 40 40 00 90 52 01 00 06 00 00 00 10 00 05 00 01 "
                        "01 00 11 00 04 e6 9c aa e7 9f a5 e4 bd 8d e7 bd ae 00 00 0c 00 00 00 00 00 %02x\n",
                    i & 0xff);
        }
        fputs("[00:06:00] DIO_RECONNECT_MID_EVENT_MARKER\n", fp);
        for (int i = 0; i < 15; i++) {
            fprintf(fp, "    in_payload (RG) (64 bytes): 40 40 00 40 52 01 seq=%02d\n", i);
        }
        fputs("[00:06:30] DIO_TAIL_FINAL_OK\n", fp);
        fclose(fp);
    }

    /* 4) theme_status.json：紧凑单行皮肤名绝不能被脱敏误伤 */
    {
        char p[320];
        snprintf(p, sizeof(p), "%s/theme_status.json", log_dir);
        FILE *fp = fopen(p, "wb");
        assert(fp != NULL);
        fputs("{\"ok\":true,\"mode\":\"v23_gles60\",\"theme_name\":\"双表巡航 · 地图中置\","
              "\"themes\":[{\"id\":\"twin_gauge_map\",\"name\":\"双表巡航 · 地图中置\"},"
              "{\"id\":\"classic\",\"name\":\"经典原厂风\"}]}\n", fp);
        fclose(fp);
    }

    const char *req_diag = "GET /api/diag HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n\r\n";
    run_http_req(req_diag, strlen(req_diag), ip_owner, resp, rcap);
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    const char *body = strstr(resp, "\r\n\r\n");
    assert(body != NULL);
    body += 4;
    assert(is_valid_utf8(body, strlen(body)) == 1);

    /* 核验 cl_probe.log：头尾保留 + omitted 分隔 + 隐私脱敏零泄露 */
    const char *sec_probe = strstr(body, "--- /tmp/cl_probe.log (sanitized head+tail,");
    assert(sec_probe != NULL);
    const char *sec_probe_end = strstr(sec_probe + 10, "\n--- /tmp/");
    assert(sec_probe_end != NULL);
    size_t probe_len = (size_t)(sec_probe_end - sec_probe);
    char *probe_txt = (char *)malloc(probe_len + 1u);
    assert(probe_txt != NULL);
    memcpy(probe_txt, sec_probe, probe_len);
    probe_txt[probe_len] = '\0';
    assert(strstr(probe_txt, "COLD_BOOT_HEAD_MARKER") != NULL);
    assert(strstr(probe_txt, "... [omitted ") != NULL);
    assert(strstr(probe_txt, "TAIL_RECONNECT_MARKER") != NULL);
    assert(strstr(probe_txt, "TAIL_FINAL_HEARTBEAT_OK") != NULL);
    assert(strstr(probe_txt, "张三的iPhone") == NULL);
    assert(strstr(probe_txt, "李四的CarPlay") == NULL);
    assert(strstr(probe_txt, "20:0e:2b:98:34:44") == NULL);
    assert(strstr(probe_txt, "00:00:22:44:66:88") == NULL);
    assert(strstr(probe_txt, "aa:bb:cc:dd:ee:ff") == NULL);
    assert(strstr(probe_txt, "\"name\" : \"[REDACTED]\"") != NULL);
    assert(strstr(probe_txt, "\"deviceID\" : \"[REDACTED]\"") != NULL);
    assert(strstr(probe_txt, "\"macAddress\" : \"[REDACTED]\"") != NULL);
    free(probe_txt);

    /* 核验 vwcn.log（13 KB 重叠区）：无 omitted，头尾完整，无重复行 */
    const char *sec_vwcn = strstr(body, "--- /tmp/vwcn.log (sanitized head+tail,");
    assert(sec_vwcn != NULL);
    const char *sec_vwcn_end = strstr(sec_vwcn + 10, "\n--- /tmp/");
    assert(sec_vwcn_end != NULL);
    size_t vwcn_len = (size_t)(sec_vwcn_end - sec_vwcn);
    char *vwcn_txt = (char *)malloc(vwcn_len + 1u);
    assert(vwcn_txt != NULL);
    memcpy(vwcn_txt, sec_vwcn, vwcn_len);
    vwcn_txt[vwcn_len] = '\0';
    assert(strstr(vwcn_txt, "... [omitted ") == NULL);
    assert(strstr(vwcn_txt, "VWCN_OVERLAP_LINE_0000") != NULL);
    assert(strstr(vwcn_txt, "VWCN_OVERLAP_LINE_0179") != NULL);
    const char *dup_chk = strstr(vwcn_txt, "VWCN_OVERLAP_LINE_0055");
    assert(dup_chk != NULL && strstr(dup_chk + 1, "VWCN_OVERLAP_LINE_0055") == NULL);
    free(vwcn_txt);

    /* 核验 dio_cluster.log：头部 Identify/INJECT 保留 + 两种 RG 折叠生效 + 尾部完整 */
    const char *sec_dio = strstr(body, "--- /tmp/dio_cluster.log (sanitized head+tail,");
    assert(sec_dio != NULL);
    const char *sec_dio_end = strstr(sec_dio + 10, "\n--- /tmp/");
    assert(sec_dio_end != NULL);
    size_t dio_len = (size_t)(sec_dio_end - sec_dio);
    char *dio_txt = (char *)malloc(dio_len + 1u);
    assert(dio_txt != NULL);
    memcpy(dio_txt, sec_dio, dio_len);
    dio_txt[dio_len] = '\0';
    assert(strstr(dio_txt, "Identify: session=1 ok") != NULL);
    assert(strstr(dio_txt, "INJECT: 0x5200 StartRouteGuidanceUpdates ok") != NULL);
    assert(strstr(dio_txt, "collapsed ") != NULL);
    assert(strstr(dio_txt, "repeated in_payload (RG) lines") != NULL);
    assert(strstr(dio_txt, "DIO_RECONNECT_MID_EVENT_MARKER") != NULL);
    assert(strstr(dio_txt, "seq=00") != NULL);
    assert(strstr(dio_txt, "seq=14") != NULL);
    assert(strstr(dio_txt, "seq=07") == NULL); /* 中间纯连续 RG 行已折叠 */
    assert(strstr(dio_txt, "DIO_TAIL_FINAL_OK") != NULL);
    assert(dio_len < 6000u); /* >45 KB 原始 RG 刷屏经折叠压至远小于 6 KB */
    free(dio_txt);

    /* 核验 theme_status.json 完整未误伤 */
    assert(strstr(body, "\"theme_name\":\"双表巡航 · 地图中置\"") != NULL);
    assert(strstr(body, "\"name\":\"双表巡航 · 地图中置\"") != NULL);
    assert(strstr(body, "\"name\":\"经典原厂风\"") != NULL);

    /* 5) CAP = 256 KB 全局上限压测：填满全部 21 个白名单日志各 30 KB，确保严格 <= CAP 且无越界 */
    for (int i = 0; SYS_LOG_ALLOW[i]; i++) {
        char p[320];
        snprintf(p, sizeof(p), "%s/%s", log_dir, SYS_LOG_ALLOW[i]);
        FILE *fp = fopen(p, "wb");
        assert(fp != NULL);
        for (int ln = 0; ln < 450; ln++) {
            fprintf(fp, "[%02d:%02d:%02d] LOG_%d_LINE_%04d padding_0123456789abcdef0123456789abcdef\n",
                    (ln / 60) % 24, ln % 60, i % 60, i, ln);
        }
        fclose(fp);
    }
    run_http_req(req_diag, strlen(req_diag), ip_owner, resp, rcap);
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    const char *cl_hdr = strstr(resp, "Content-Length: ");
    assert(cl_hdr != NULL);
    unsigned long cl_val = strtoul(cl_hdr + 16, NULL, 10);
    body = strstr(resp, "\r\n\r\n");
    assert(body != NULL);
    body += 4;
    assert(cl_val > 200000u && cl_val < 256u * 1024u);
    assert(strlen(body) == (size_t)cl_val);

    /* 6) sloginfo 脱敏过滤采集测试（Issue #14）：关键词命中、隐私脱敏、最新尾段保留、超时不阻塞与缺省静默跳过 */
    {
        char mock_ok[320], mock_hang[320];
        snprintf(mock_ok, sizeof(mock_ok), "%s/mock_sloginfo.sh", tmpdir);
        snprintf(mock_hang, sizeof(mock_hang), "%s/mock_sloginfo_hang.sh", tmpdir);

        FILE *sf = fopen(mock_ok, "wb");
        assert(sf != NULL);
        fputs("#!/bin/sh\n"
              "echo 'Dec 09 01:00:00  1  1000  unrelated noise line should be filtered out'\n"
              "i=1\n"
              "while [ $i -le 130 ]; do\n"
              "  echo \"Dec 09 01:01:00  2  2000  screen WFD_COMMIT_ENTIRE_DEVICE seq=$i peer=11:22:33:44:55:66\"\n"
              "  i=$((i + 1))\n"
              "done\n"
              "echo 'Dec 09 01:02:00  2  2000  displaymanager nvmap dio_manager car WVGZZZCRZPD012345 tel 13812345678'\n"
              "echo 'Dec 09 01:02:01  2  2000  dumper: /mnt/crashlogs/core/dio_manager.0088.core.gz psk=TopSecret999'\n", sf);
        fclose(sf);
        assert(chmod(mock_ok, 0755) == 0);

        FILE *hf = fopen(mock_hang, "wb");
        assert(hf != NULL);
        fputs("#!/bin/sh\n"
              "echo 'Dec 09 01:03:00  2  2000  screen hang_before_sleep_marker'\n"
              "sleep 5\n", hf);
        fclose(hf);
        assert(chmod(mock_hang, 0755) == 0);

        /* 6a) 正常采集：仅保留关键词行、保留最新尾段（seq=130 在、seq=1 被环形挤出）、全部隐私脱敏 */
        setenv("NETD_SLOGINFO_CMD", mock_ok, 1);
        run_http_req(req_diag, strlen(req_diag), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        const char *sec_slog = strstr(resp, "--- sloginfo (sanitized filtered tail,");
        assert(sec_slog != NULL);
        const char *sec_slog_end = strstr(sec_slog + 10, "\n--- /tmp/");
        assert(sec_slog_end != NULL);
        size_t slen = (size_t)(sec_slog_end - sec_slog);
        assert(slen < 13000u); /* 单块严守 12 KB 上限 + 标题 */
        char *stxt = (char *)malloc(slen + 1u);
        assert(stxt != NULL);
        memcpy(stxt, sec_slog, slen);
        stxt[slen] = '\0';
        assert(strstr(stxt, "unrelated noise line") == NULL);
        assert(strstr(stxt, "seq=1 ") == NULL);
        assert(strstr(stxt, "seq=130 ") != NULL);
        assert(strstr(stxt, "11:22:33:44:55:66") == NULL);
        assert(strstr(stxt, "WVGZZZCRZPD012345") == NULL);
        assert(strstr(stxt, "13812345678") == NULL);
        assert(strstr(stxt, "TopSecret999") == NULL);
        assert(strstr(stxt, "[REDACTED]") != NULL);
        assert(strstr(stxt, "displaymanager nvmap dio_manager") != NULL);
        assert(is_valid_utf8(stxt, slen) == 1);
        free(stxt);

        /* 6b) 挂起进程硬超时保护（400ms）：不阻塞 8080 且正常返回 200 OK 并标注 timeout */
        setenv("NETD_SLOGINFO_CMD", mock_hang, 1);
        setenv("NETD_SLOGINFO_TIMEOUT_MS", "400", 1);
        uint64_t t0_ms = diag_mono_ms();
        run_http_req(req_diag, strlen(req_diag), ip_owner, resp, rcap);
        uint64_t dt_ms = diag_mono_ms() - t0_ms;
        assert(dt_ms < 2000ULL);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "timeout") != NULL);
        assert(strstr(resp, "hang_before_sleep_marker") != NULL);
        unsetenv("NETD_SLOGINFO_TIMEOUT_MS");

        /* 6c) 不可用 / 非 QNX 缺省路径：静默跳过，绝不报错、不污染诊断包 */
        setenv("NETD_SLOGINFO_CMD", "/nonexistent/path/sloginfo_missing", 1);
        run_http_req(req_diag, strlen(req_diag), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "--- sloginfo ") == NULL);

        unsetenv("NETD_SLOGINFO_CMD");
    }

    /* 7) 防回归守卫：纯原厂中控 WLAN (mode=stock) 严禁写入 /tmp/wpa_bcm2_ctrl_state（Discussion #35） */
    {
        FILE *nf = fopen("src/touareg_netd/touareg_netd.c", "rb");
        assert(nf != NULL);
        int has_guard = 0;
        char ln[512];
        while (fgets(ln, sizeof(ln), nf)) {
            if (strstr(ln, "if (st_rc == 1 && our_managed)")) { has_guard = 1; break; }
        }
        fclose(nf);
        assert(has_guard == 1);
    }

    free(resp);
    unsetenv("NETD_SYS_LOG_DIR");
    unsetenv("NETD_PIN_FILE");
    unsetenv("NETD_FORCE_SPEED_KMH");

    char rmcmd[256];
    snprintf(rmcmd, sizeof(rmcmd), "rm -rf %s", tmpdir);
    if (system(rmcmd) != 0) {}
}

int main(void) {
    test_dns_read_name();
    test_http_security_and_routing();
    test_diag_bundle_head_tail_and_fold();
    test_wpa_ctrl_zero_kill();
    puts("test_netd: ALL PASSED");
    return 0;
}
