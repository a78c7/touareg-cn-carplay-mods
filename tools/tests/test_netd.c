/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial License 1.0.0 + LICENSE.ADDITIONAL-TERMS.md
 *
 * tests/test_netd.c — Host unit tests for touareg_netd HTTP auth (fail-closed PIN),
 * per-IP exponential-backoff rate limiting, query-PIN rejection, CSRF header check,
 * download path allowlist, OTA upload rejection, dash.conf clamp (#44), sloginfo
 * keyword filter (#14), and mDNS name parsing.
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
#include <utime.h>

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
    static char resp[262144];

    /* 1) Landing page "/" does not require PIN and serves v25.4.4 UI with steering-wheel defaults and optional zoom */
    const char *req_home = "GET / HTTP/1.1\r\nHost: touareg.local\r\n\r\n";
    run_http_req(req_home, strlen(req_home), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(strstr(resp, "MH2p") != NULL);
    assert(strstr(resp, "v25.4.4") != NULL);
    assert(strstr(resp, "上下键默认切皮肤，可在下方改为缩放 CarPlay 地图") != NULL);
    assert(strstr(resp, "专注切皮肤模式") == NULL);
    assert(strstr(resp, "关闭 OK 双击切地图") == NULL);
    assert(strstr(resp, "内置默认经典") != NULL);
    assert(strstr(resp, "官方默认经典") == NULL);
    assert(strstr(resp, "apple-mobile-web-app-capable") != NULL);
    assert(strstr(resp, "途锐中控") != NULL);
    assert(strstr(resp, "apple-touch-icon") != NULL);
    assert(strstr(resp, "/api/car/caps") != NULL);
    assert(strstr(resp, "dash_overlay_native") != NULL);
    assert(strstr(resp, "高级与排障") != NULL);

    /* 1.5) Unified dash.conf defaults: car_up=35, acc_up=55 (sum=90 <= 90) */
    {
        dash_cfg_t dc;
        parse_dash_conf(&dc);
        assert(dc.car_up == 35);
        assert(dc.acc_up == 55);
        assert(dc.car_up + dc.acc_up <= 90);
        assert(dc.tank_l == 90);
        assert(dc.x == 5 && dc.right == 300 && dc.max_h == 308);
        assert(dc.r_x == 1620 && dc.r_right == 1915 && dc.r_max_h == 308);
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

    /* Update discovery is authenticated, local and read-only, even for Shortcuts. */
    {
        const char *plan = "GET /api/ota/plan HTTP/1.1\r\nHost: touareg.local\r\n"
            "X-Pin: 839201\r\nX-OTA-Version: v999.0\r\nX-OTA-Package: plus\r\n\r\n";
        run_http_req(plan,strlen(plan),ip_owner,resp,sizeof(resp));
        assert(strstr(resp,"\"package\":\"base\"") && strstr(resp,"\"ok\":true"));
        const char *anon="GET /api/ota/plan HTTP/1.1\r\nHost: touareg.local\r\n\r\n";
        run_http_req(anon,strlen(anon),ip_attacker,resp,sizeof(resp));
        assert(strstr(resp,"401") && !strstr(resp,"\"package\""));
        run_http_req("GET /api/status HTTP/1.1\r\nX-Pin: 839201\r\n\r\n",strlen("GET /api/status HTTP/1.1\r\nX-Pin: 839201\r\n\r\n"),ip_owner,resp,sizeof(resp));
        assert(strstr(resp,"\"ota_protocol\":2") && strstr(resp,"\"ota_components\":[]"));
        assert(strstr(resp,"\"ota_restart_required\":0"));
        char msg[256];
        assert(!ota_plan(tmpdir,"v1.0","base",msg,sizeof(msg)));
        assert(!ota_plan(tmpdir,NETD_VERSION,"plus",msg,sizeof(msg)));
        assert(!ota_plan(tmpdir,"v999.0-junk","base",msg,sizeof(msg)));
        assert(!ota_plan(tmpdir,"v999.0","other",msg,sizeof(msg)));
        g_ota_restart_required=1;
        assert(!ota_plan(tmpdir,"v999.0","base",msg,sizeof(msg)));
        g_ota_restart_required=0;
    }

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
        /* Unknown speed without X-Confirm-Parked MUST be rejected with 403 (Fail-Safe driving lock) */
        const char *req_ota_unconfirmed =
            "POST /api/ota/upload HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 16\r\n\r\nNOT_A_VALID_TAR!";
        run_http_req(req_ota_unconfirmed, strlen(req_ota_unconfirmed), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 403") != NULL);
        assert(!file_exists(stage_dir));
        assert(!file_exists(ota_tmp));

        const char *req_ota_bad =
            "POST /api/ota/upload HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nX-Confirm-Parked: 1\r\nContent-Length: 16\r\n\r\nNOT_A_VALID_TAR!";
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
            "X-Requested-With: touareg-webui\r\nX-Confirm-Parked: 1\r\nContent-Length: %zu\r\n\r\n",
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
        assert(strstr(resp, "\"version\":\"v25.4.4\"") != NULL);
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

        /* 11b) Discussion #35: 1970->2026 GPS 授时跳变导致 st_mtime 严重落后 now 时，
         *      凭借 CLOCK_MONOTONIC 追踪帧号 n= 进度仍准确判活；真正停更陈旧文件仍判离线。 */
        {
            struct utimbuf ut;
            ut.actime = (time_t)100;
            ut.modtime = (time_t)100;
            assert(utime(st_path, &ut) == 0);
            /* 刚经历跳变的宽限期内：仍应判活 */
            run_http_req(req_live_ok, strlen(req_live_ok), ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "\"live\":true") != NULL);
            assert(strstr(resp, "rspd=83.1") != NULL);

            /* 生产者写入新帧 n=8 且文件 mtime 仍停在 1970：观测到 n 递增，继续判活 */
            sf = fopen(st_path, "w");
            assert(sf != NULL);
            fputs("n=8 pok=0 tqok=0 spd=52.0 rspd=50.4 yaw=1.1 cab=23.0\n", sf);
            fclose(sf);
            ut.actime = (time_t)101;
            ut.modtime = (time_t)101;
            assert(utime(st_path, &ut) == 0);
            run_http_req(req_live_ok, strlen(req_live_ok), ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "\"live\":true") != NULL);
            assert(strstr(resp, "rspd=50.4") != NULL);

            /* 全新路径上真正陈旧的离线文件（mtime=now-60 且 n 不变）：两次请求均必须判离线 */
            char stale_path[320];
            snprintf(stale_path, sizeof(stale_path), "%s/dash_stale.state", tmpdir);
            sf = fopen(stale_path, "w");
            assert(sf != NULL);
            fputs("n=500 spd=0.0 rspd=0.0\n", sf);
            fclose(sf);
            ut.actime = time(NULL) - 60;
            ut.modtime = ut.actime;
            assert(utime(stale_path, &ut) == 0);
            setenv("NETD_DASH_STATE_PATH", stale_path, 1);
            run_http_req(req_live_ok, strlen(req_live_ok), ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "\"live\":false") != NULL);
            assert(strstr(resp, "\"raw\":\"\"") != NULL);
            run_http_req(req_live_ok, strlen(req_live_ok), ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "\"live\":false") != NULL);
            assert(strstr(resp, "\"raw\":\"\"") != NULL);

            /* 反例 1：14s 陈旧文件经 /api/live (15s窗) 读取后，绝不可污染 driving_lock_state (5s窗) */
            char old14_path[320];
            snprintf(old14_path, sizeof(old14_path), "%s/dash_old14.state", tmpdir);
            sf = fopen(old14_path, "w");
            assert(sf != NULL);
            fputs("n=100 spd=0.0 rspd=0.0 alt=120\n", sf);
            fclose(sf);
            ut.actime = time(NULL) - 14;
            ut.modtime = ut.actime;
            assert(utime(old14_path, &ut) == 0);
            setenv("NETD_DASH_STATE_PATH", old14_path, 1);
            run_http_req(req_live_ok, strlen(req_live_ok), ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "\"live\":true") != NULL);
            assert(strstr(resp, "alt=") == NULL);
            assert(driving_lock_state() == -1);
            sf = fopen(old14_path, "w");
            assert(sf != NULL);
            fputs("n=101 spd=0.0 rspd=0.0 alt=0\n", sf);
            fclose(sf);
            run_http_req(req_live_ok, strlen(req_live_ok), ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "alt=0") != NULL);

            /* 反例 2：先前观测过 n=8 后经历超窗盲区（模拟 SHM 切回或长暂停），遇到停更 60s 的 n=50 必须判离线 */
            setenv("NETD_DASH_STATE_PATH", st_path, 1);
            sf = fopen(st_path, "w");
            assert(sf != NULL);
            fputs("n=8 spd=0.0 rspd=0.0\n", sf);
            fclose(sf);
            run_http_req(req_live_ok, strlen(req_live_ok), ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "\"live\":true") != NULL);
            assert(g_dash_mon_last_obs_ms > 20000ULL);
            g_dash_mon_last_obs_ms -= 20000ULL;
            sf = fopen(st_path, "w");
            assert(sf != NULL);
            fputs("n=50 spd=0.0 rspd=0.0\n", sf);
            fclose(sf);
            ut.actime = time(NULL) - 60;
            ut.modtime = ut.actime;
            assert(utime(st_path, &ut) == 0);
            run_http_req(req_live_ok, strlen(req_live_ok), ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "\"live\":false") != NULL);
            assert(strstr(resp, "\"raw\":\"\"") != NULL);
            assert(driving_lock_state() == -1);

            /* 反例 3：未来时间戳（mtime = now + 3600）下，n 不变必判离线，窗口内 n 递增则判活 */
            char fut_path[320];
            snprintf(fut_path, sizeof(fut_path), "%s/dash_future.state", tmpdir);
            sf = fopen(fut_path, "w");
            assert(sf != NULL);
            fputs("n=200 spd=10.0 rspd=10.0\n", sf);
            fclose(sf);
            ut.actime = time(NULL) + 3600;
            ut.modtime = ut.actime;
            assert(utime(fut_path, &ut) == 0);
            setenv("NETD_DASH_STATE_PATH", fut_path, 1);
            run_http_req(req_live_ok, strlen(req_live_ok), ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "\"live\":false") != NULL);
            run_http_req(req_live_ok, strlen(req_live_ok), ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "\"live\":false") != NULL);
            sf = fopen(fut_path, "w");
            assert(sf != NULL);
            fputs("n=201 spd=12.0 rspd=12.0\n", sf);
            fclose(sf);
            assert(utime(fut_path, &ut) == 0);
            run_http_req(req_live_ok, strlen(req_live_ok), ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "\"live\":true") != NULL);
            assert(strstr(resp, "rspd=12.0") != NULL);
        }
        /* A fresh packet without a usable speed is not evidence of a stop. */
        setenv("NETD_DASH_STATE_PATH", st_path, 1);
        const char *bad[] = {"n=1", "spd=", "spd=NaN", "spd=0bad", "spd=0 spd=0", "rspd=0", "spd=-1"};
        for (size_t k = 0; k < sizeof(bad)/sizeof(bad[0]); k++) {
            dash_tele_t tele;
            parse_dash_tele(bad[k], &tele);
            assert(tele.spd < 0);
        }
        sf = fopen(st_path, "w"); assert(sf); fputs("n=301 spd=0.0\n", sf); fclose(sf);
        assert(maintenance_allowed(0));
        sf = fopen(st_path, "w"); assert(sf); fputs("n=302 pok=1\n", sf); fclose(sf);
        assert(settings_locked() && !maintenance_allowed(1));
        sf = fopen(st_path, "w"); assert(sf); fputs("n=303 spd=0 rspd=12\n", sf); fclose(sf);
        assert(settings_locked() && !maintenance_allowed(1));
        sf = fopen(st_path, "w"); assert(sf); fputs("n=304 spd=1\n", sf); fclose(sf);
        assert(!maintenance_allowed(1));
        write_pin_file(st_path, "n=305 spd=3.0 rspd=3.5\n");
        assert(settings_locked() && !maintenance_allowed(1));
        write_pin_file(st_path, "n=306 spd=0");
        assert(settings_locked() && !maintenance_allowed(1));
        write_pin_file(st_path, "n=307 spd=0\nn=308 spd=5\n");
        assert(settings_locked() && !maintenance_allowed(1));
        write_pin_file(st_path, "n=309 spd=3.0 rspd=2.5\n");
        assert(!settings_locked() && !maintenance_allowed(1));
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

    /* 14) v25.0 开关矩阵：保留 v23_rate10 / v23_fps20，新增 auto_ss_off / turn_360_on，拒绝已退役僵尸开关，同步 status + diag + Fail-Safe 行车锁 */
    {
        char cl_dir[320], pf_dir[320], f_r10[384], f_20[384], f_ss[384], f_360[384], f_r360[384], f_v23[384], f_idle[384], f_ov[384], f_pf[384];
        snprintf(cl_dir, sizeof(cl_dir), "%s/cl_toggles", tmpdir);
        snprintf(pf_dir, sizeof(pf_dir), "%s/pf_toggles", tmpdir);
        assert(mkdir(cl_dir, 0755) == 0);
        char f_offr[384], f_offr_force[384], f_g60[384];
        snprintf(f_r10, sizeof(f_r10), "%s/v23_rate10", cl_dir);
        snprintf(f_20, sizeof(f_20), "%s/v23_fps20", cl_dir);
        snprintf(f_ss, sizeof(f_ss), "%s/auto_ss_off", cl_dir);
        snprintf(f_360, sizeof(f_360), "%s/turn_360_on", cl_dir);
        snprintf(f_r360, sizeof(f_r360), "%s/radar_360_on", cl_dir);
        snprintf(f_v23, sizeof(f_v23), "%s/v23_mode", cl_dir);
        snprintf(f_idle, sizeof(f_idle), "%s/v23_idle", cl_dir);
        snprintf(f_ov, sizeof(f_ov), "%s/dash_overlay", cl_dir);
        snprintf(f_offr, sizeof(f_offr), "%s/offroad_auto", cl_dir);
        snprintf(f_offr_force, sizeof(f_offr_force), "%s/offroad_force", tmpdir);
        snprintf(f_g60, sizeof(f_g60), "%s/gles60_mode", cl_dir);
        snprintf(f_pf, sizeof(f_pf), "%s/no_online_main_user", pf_dir);
        setenv("NETD_CLUSTER_DIR", cl_dir, 1);
        setenv("NETD_POPUP_FILTER_DIR", pf_dir, 1);
        setenv("NETD_OFFROAD_FORCE_PATH", f_offr_force, 1);

        const char *req_st = "GET /api/status HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_st, strlen(req_st), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "\"v23_mode\":0") != NULL);
        assert(strstr(resp, "\"v23_idle\":0") != NULL);
        assert(strstr(resp, "\"dash_overlay\":0") != NULL);
        assert(strstr(resp, "\"offroad_auto\":0") != NULL);
        assert(strstr(resp, "\"offroad_preview\":0") != NULL);
        assert(strstr(resp, "\"offroad_fused\":0") != NULL);
        assert(strstr(resp, "\"v23_rate10\":0") != NULL);
        assert(strstr(resp, "\"v23_fps20\":0") != NULL);
        assert(strstr(resp, "\"auto_ss_off\":0") != NULL);
        assert(strstr(resp, "\"turn_360_on\":0") != NULL);
        assert(strstr(resp, "\"radar_360_on\":0") != NULL);
        assert(strstr(resp, "\"no_online_main_user\":0") != NULL);

        const char *req_dead =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 27\r\n\r\nname=v23_always_clear&val=1";
        run_http_req(req_dead, strlen(req_dead), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 400") != NULL);

        const char *req_dead2 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 22\r\n\r\nname=gles60_mode&val=1";
        run_http_req(req_dead2, strlen(req_dead2), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 400") != NULL);

        const char *req_dead3 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 21\r\n\r\nname=switch_off&val=1";
        run_http_req(req_dead3, strlen(req_dead3), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 400") != NULL);

        const char *req_dead4 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 19\r\n\r\nname=ud_theme&val=1";
        run_http_req(req_dead4, strlen(req_dead4), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 400") != NULL);

        const char *req_dead5 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 20\r\n\r\nname=zoom_flip&val=1";
        run_http_req(req_dead5, strlen(req_dead5), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 400") != NULL);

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

        const char *req_ss =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 22\r\n\r\nname=auto_ss_off&val=1";
        run_http_req(req_ss, strlen(req_ss), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(f_ss));

        const char *req_360 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 22\r\n\r\nname=turn_360_on&val=1";
        run_http_req(req_360, strlen(req_360), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(f_360));

        const char *req_r360 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 23\r\n\r\nname=radar_360_on&val=1";
        run_http_req(req_r360, strlen(req_r360), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(f_r360));

        /* Issue #32: 开启 v23_idle 时若 v23_mode 未开必须顺手联动创建 v23_mode 并返回 auto_enabled_v23:true；
         * 关闭 v23_idle 仅删除 v23_idle 保留 v23_mode；再开 v23_idle 返回 auto_enabled_v23:false */
        const char *req_idle_on =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 19\r\n\r\nname=v23_idle&val=1";
        assert(!file_exists(f_v23) && !file_exists(f_idle));
        run_http_req(req_idle_on, strlen(req_idle_on), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(f_idle) && file_exists(f_v23));
        assert(strstr(resp, "\"auto_enabled_v23\":true") != NULL);

        /* 关闭 v23_idle 时若存在残留旧版 gles60_mode 必须顺手清理，防止下次开机误迁回 */
        write_pin_file(f_g60, "1\n");
        assert(file_exists(f_g60));
        const char *req_idle_off =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 19\r\n\r\nname=v23_idle&val=0";
        run_http_req(req_idle_off, strlen(req_idle_off), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(f_idle) && file_exists(f_v23) && !file_exists(f_g60));

        run_http_req(req_idle_on, strlen(req_idle_on), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(f_idle) && file_exists(f_v23));
        assert(strstr(resp, "\"auto_enabled_v23\":false") != NULL);

        /* Discussion #48: 开启/关闭原车地图透明叠加信息框（dash_overlay） */
        const char *req_ov_on =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 23\r\n\r\nname=dash_overlay&val=1";
        run_http_req(req_ov_on, strlen(req_ov_on), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(f_ov));

        /* Item 6: 开启全屏越野仪表（offroad_auto）及停车预览开关（offroad_preview_on/off） */
        const char *req_offr_on =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 23\r\n\r\nname=offroad_auto&val=1";
        run_http_req(req_offr_on, strlen(req_offr_on), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(f_offr));

        const char *req_prev_on =
            "POST /api/action HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 22\r\n\r\nact=offroad_preview_on";
        run_http_req(req_prev_on, strlen(req_prev_on), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(f_offr_force));

        const char *req_pf =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 30\r\n\r\nname=no_online_main_user&val=1";
        run_http_req(req_pf, strlen(req_pf), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(f_pf));

        run_http_req(req_st, strlen(req_st), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "\"v23_mode\":1") != NULL);
        assert(strstr(resp, "\"v23_idle\":1") != NULL);
        assert(strstr(resp, "\"dash_overlay\":1") != NULL);
        assert(strstr(resp, "\"offroad_auto\":1") != NULL);
        assert(strstr(resp, "\"offroad_preview\":1") != NULL);
        assert(strstr(resp, "\"v23_rate10\":1") != NULL);
        assert(strstr(resp, "\"v23_fps20\":1") != NULL);
        assert(strstr(resp, "\"auto_ss_off\":1") != NULL);
        assert(strstr(resp, "\"turn_360_on\":1") != NULL);
        assert(strstr(resp, "\"radar_360_on\":1") != NULL);
        assert(strstr(resp, "\"no_online_main_user\":1") != NULL);

        const char *req_diag = "GET /api/diag HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_diag, strlen(req_diag), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "offroad_fused=0") != NULL);
        assert(strstr(resp, "v23_mode=1 v23_idle=1 dash_overlay=1 v23_rate10=1 v23_fps20=1 auto_ss_off=1 turn_360_on=1 radar_360_on=1 no_online_main_user=1 offroad_auto=1") != NULL);
        assert(strstr(resp, "offroad: preview=1") != NULL);

        const char *req_prev_off =
            "POST /api/action HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 23\r\n\r\nact=offroad_preview_off";
        run_http_req(req_prev_off, strlen(req_prev_off), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(f_offr_force));

        const char *req_rb_no =
            "POST /api/action HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 13\r\n\r\nact=reboot_hu";
        run_http_req(req_rb_no, strlen(req_rb_no), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 403") != NULL);

        const char *req_rb_ok =
            "POST /api/action HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nX-Confirm-Parked: 1\r\nContent-Length: 13\r\n\r\nact=reboot_hu";
        run_http_req(req_rb_ok, strlen(req_rb_ok), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);

        /* P1-1 regression: truncated POST form body MUST return 400 and NEVER overwrite dash.conf */
        {
            char dconf[384];
            snprintf(dconf, sizeof(dconf), "%s/dash.conf", get_cluster_dir());
            write_pin_file(dconf, "items=rpm,speed\nr_show=1\ncar_up=42\n"
                                  "info_x=41\nright=300\nmax_h=272 # left\n"
                                  "r_info_x=1655\nr_right=0\nr_max_h=271\n");
            const char *req_trunc =
                "POST /api/dash HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
                "X-Requested-With: touareg-webui\r\nContent-Length: 48\r\n\r\nshow=0&bars=";
            run_http_req(req_trunc, strlen(req_trunc), ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "HTTP/1.1 400") != NULL);
            FILE *df = fopen(dconf, "r");
            assert(df != NULL);
            char dbuf[128];
            size_t dn = fread(dbuf, 1, sizeof(dbuf) - 1, df);
            fclose(df);
            dbuf[dn] = '\0';
            assert(strstr(dbuf, "car_up=42") != NULL);

            /* Issue #44: POST /api/dash 强钳位 car_up ∈ [0,150]、acc_up ∈ [0,90] 且合计 <= 150（保留 car_up、裁切 acc_up） */
            const char *b_clamp1 = "items=tiremap%2Coil&show=1&r_items=oil%2Ctiremap&r_show=1&car_up=135&acc_up=40";
            char req_d1[512];
            int n_d1 = snprintf(req_d1, sizeof(req_d1),
                "POST /api/dash HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
                "X-Requested-With: touareg-webui\r\nContent-Length: %zu\r\n\r\n%s",
                strlen(b_clamp1), b_clamp1);
            assert(n_d1 > 0 && (size_t)n_d1 < sizeof(req_d1));
            run_http_req(req_d1, (size_t)n_d1, ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
            char dbuf2[1024];
            df = fopen(dconf, "r");
            assert(df != NULL);
            dn = fread(dbuf2, 1, sizeof(dbuf2) - 1, df);
            fclose(df);
            dbuf2[dn] = '\0';
            assert(strstr(dbuf2, "car_up=135\n") != NULL);
            assert(strstr(dbuf2, "acc_up=15\n") != NULL);
            assert(strstr(dbuf2, "items=tiremap,oil\n") != NULL);
            assert(strstr(dbuf2, "r_items=oil,tiremap\n") != NULL);
            run_http_req(req_st, strlen(req_st), ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "\"items\":\"tiremap,oil\"") != NULL);
            assert(strstr(resp, "\"r_items\":\"oil,tiremap\"") != NULL);
            assert(strstr(resp, "\"car_up\":135,\"acc_up\":15") != NULL);

            /* AGENTS.md:23: 含 tiremap 时单侧超过 2 项或重复 tiremap 返回 HTTP 400 */
            const char *b_bad_map1 = "items=tiremap%2Coil%2Crpm&show=1&r_items=&r_show=0";
            int n_bm1 = snprintf(req_d1, sizeof(req_d1),
                "POST /api/dash HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
                "X-Requested-With: touareg-webui\r\nContent-Length: %zu\r\n\r\n%s",
                strlen(b_bad_map1), b_bad_map1);
            assert(n_bm1 > 0 && (size_t)n_bm1 < sizeof(req_d1));
            run_http_req(req_d1, (size_t)n_bm1, ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "HTTP/1.1 400") != NULL);
            const char *b_bad_map2 = "items=oil&show=1&r_items=tiremap%2Ctiremap&r_show=1";
            int n_bm2 = snprintf(req_d1, sizeof(req_d1),
                "POST /api/dash HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
                "X-Requested-With: touareg-webui\r\nContent-Length: %zu\r\n\r\n%s",
                strlen(b_bad_map2), b_bad_map2);
            assert(n_bm2 > 0 && (size_t)n_bm2 < sizeof(req_d1));
            run_http_req(req_d1, (size_t)n_bm2, ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "HTTP/1.1 400") != NULL);

            /* Issue #44: 非法大数 car_up=180&acc_up=95 -> 钳位为 150, 0 */
            const char *b_clamp2 = "items=rpm,speed&show=1&r_items=&r_show=0&car_up=180&acc_up=95";
            char req_d2[512];
            int n_d2 = snprintf(req_d2, sizeof(req_d2),
                "POST /api/dash HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
                "X-Requested-With: touareg-webui\r\nContent-Length: %zu\r\n\r\n%s",
                strlen(b_clamp2), b_clamp2);
            assert(n_d2 > 0 && (size_t)n_d2 < sizeof(req_d2));
            run_http_req(req_d2, (size_t)n_d2, ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
            df = fopen(dconf, "r");
            assert(df != NULL);
            dn = fread(dbuf2, 1, sizeof(dbuf2) - 1, df);
            fclose(df);
            dbuf2[dn] = '\0';
            assert(strstr(dbuf2, "car_up=150\n") != NULL);
            assert(strstr(dbuf2, "acc_up=0\n") != NULL);
            run_http_req(req_st, strlen(req_st), ip_owner, resp, sizeof(resp));
            assert(strstr(resp, "\"car_up\":150,\"acc_up\":0") != NULL);
            /* Hand-edited dimensions survive both dashboard saves and reach the phone. */
            assert(strstr(resp, "\"x\":41,\"right\":300,\"max_h\":272") != NULL);
            assert(strstr(resp, "\"r_x\":1655,\"r_right\":0,\"r_max_h\":271") != NULL);

            /* Issue #44: parse_dash_conf 读取手工篡改的超限配置时亦强钳位 */
            write_pin_file(dconf, "items=rpm,speed\ncar_up=135\nacc_up=40\n");
            invalidate_dash_conf_cache();
            dash_cfg_t dc_clamped;
            parse_dash_conf(&dc_clamped);
            assert(dc_clamped.car_up == 135 && dc_clamped.acc_up == 15);
            write_pin_file(dconf, "items=rpm,speed\ncar_up=200\nacc_up=95\n");
            invalidate_dash_conf_cache();
            parse_dash_conf(&dc_clamped);
            assert(dc_clamped.car_up == 150 && dc_clamped.acc_up == 0);

            /* v24.3.3 OTA 开机迁移回归测试：migrate_retired_flags_on_boot() */
            {
                char mroot[320], md1[384], md2[384], md3[384], md4[384];
                snprintf(mroot, sizeof(mroot), "%s/boot_mig_root", tmpdir);
                snprintf(md1, sizeof(md1), "%s/eso", mroot);
                snprintf(md2, sizeof(md2), "%s/eso/bin", mroot);
                snprintf(md3, sizeof(md3), "%s/eso/bin/apps", mroot);
                snprintf(md4, sizeof(md4), "%s/eso/bin/apps/cluster", mroot);
                mkdir(mroot, 0755); mkdir(md1, 0755); mkdir(md2, 0755); mkdir(md3, 0755); mkdir(md4, 0755);
                char mp_v23[448], mp_g60[448], mp_idle[448], mp_safe[448];
                snprintf(mp_v23, sizeof(mp_v23), "%s/v23_mode", md4);
                snprintf(mp_g60, sizeof(mp_g60), "%s/gles60_mode", md4);
                snprintf(mp_idle, sizeof(mp_idle), "%s/v23_idle", md4);
                snprintf(mp_safe, sizeof(mp_safe), "%s/safe_mode", md4);
                setenv("NETD_APP_ROOT", mroot, 1);
                /* 1) 安全模式下绝不触碰 */
                write_pin_file(mp_v23, "1\n");
                write_pin_file(mp_g60, "1\n");
                write_pin_file(mp_safe, "1\n");
                assert(migrate_retired_flags_on_boot() == 0);
                assert(file_exists(mp_g60) && !file_exists(mp_idle));
                /* 2) 解除安全模式后首次启动自动迁出 v23_idle 并清理 gles60_mode */
                unlink(mp_safe);
                assert(migrate_retired_flags_on_boot() == 1);
                assert(file_exists(mp_idle) && !file_exists(mp_g60) && file_exists(mp_v23));
                /* 3) 再次调用零操作 */
                assert(migrate_retired_flags_on_boot() == 0);
                setenv("NETD_APP_ROOT", tmpdir, 1);
            }

            unlink(dconf);
            invalidate_dash_conf_cache();
            unsetenv("NETD_OFFROAD_FORCE_PATH");
        }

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

        const char *req_ss0 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 22\r\n\r\nname=auto_ss_off&val=0";
        run_http_req(req_ss0, strlen(req_ss0), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(f_ss));

        const char *req_3600 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 22\r\n\r\nname=turn_360_on&val=0";
        run_http_req(req_3600, strlen(req_3600), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(f_360));

        const char *req_r3600 =
            "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 23\r\n\r\nname=radar_360_on&val=0";
        run_http_req(req_r3600, strlen(req_r3600), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(f_r360));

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

    /* 15b) 8080 上传皮肤自动开启 v23_mode 防呆：
     *      ① v23_mode 未开时 /api/theme/live 绝不误建 v23_mode，返回 v23_mode_off:true 清晰提示；
     *      ② v23_mode 未开时 /api/theme/save 同窗口自动创建 v23_mode 并返回 auto_enabled_v23:true；
     *      ③ v23_mode 已开时 /api/theme/save 返回 auto_enabled_v23:false；
     *      ④ v23_mode 已开时 /api/theme/live 返回 v23_mode_off:false。 */
    {
        char cl_root[400], v23_flag[448], live_js[448], live_seq[460];
        snprintf(cl_root, sizeof(cl_root), "%s/eso/bin/apps/cluster", tmpdir);
        snprintf(v23_flag, sizeof(v23_flag), "%s/v23_mode", cl_root);
        snprintf(live_js, sizeof(live_js), "%s/live_guard.js", tmpdir);
        snprintf(live_seq, sizeof(live_seq), "%s/live_guard_seq", tmpdir);
        setenv("NETD_CLUSTER_DIR", cl_root, 1);
        setenv("NETD_THEME_LIVE_PATH", live_js, 1);
        setenv("NETD_THEME_LIVE_SEQ_PATH", live_seq, 1);
        unlink(v23_flag);
        assert(!file_exists(v23_flag));

        const char *js_body = "const THEME={name:'GuardTest'};";
        char req_th[512];
        int n_th = snprintf(req_th, sizeof(req_th),
            "POST /api/theme/live HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: %zu\r\n\r\n%s",
            strlen(js_body), js_body);
        assert(n_th > 0 && (size_t)n_th < sizeof(req_th));

        /* ① v23_mode 未开时热试跑：必须返回 v23_mode_off:true 且绝不创建 v23_mode */
        run_http_req(req_th, (size_t)n_th, ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "\"v23_mode_off\":true") != NULL);
        assert(!file_exists(v23_flag));

        /* ② v23_mode 未开时固化保存：自动创建 v23_mode，返回 auto_enabled_v23:true，且 /api/status 反映开启 */
        n_th = snprintf(req_th, sizeof(req_th),
            "POST /api/theme/save HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: %zu\r\n\r\n%s",
            strlen(js_body), js_body);
        assert(n_th > 0 && (size_t)n_th < sizeof(req_th));
        run_http_req(req_th, (size_t)n_th, ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "\"auto_enabled_v23\":true") != NULL);
        assert(file_exists(v23_flag));

        const char *req_st_v23 = "GET /api/status HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_st_v23, strlen(req_st_v23), ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "\"v23_mode\":1") != NULL);

        /* ③ v23_mode 已开时再次固化保存：返回 auto_enabled_v23:false，保持标志存在 */
        run_http_req(req_th, (size_t)n_th, ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "\"auto_enabled_v23\":false") != NULL);
        assert(file_exists(v23_flag));

        /* ④ v23_mode 已开时热试跑：返回 v23_mode_off:false */
        n_th = snprintf(req_th, sizeof(req_th),
            "POST /api/theme/live HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: %zu\r\n\r\n%s",
            strlen(js_body), js_body);
        assert(n_th > 0 && (size_t)n_th < sizeof(req_th));
        run_http_req(req_th, (size_t)n_th, ip_owner, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "\"v23_mode_off\":false") != NULL);

        unlink(v23_flag);
        unlink(live_js);
        unlink(live_seq);
        unsetenv("NETD_THEME_LIVE_PATH");
        unsetenv("NETD_THEME_LIVE_SEQ_PATH");
        unsetenv("NETD_CLUSTER_DIR");
    }

    /* 16) /api/diag 脱敏 media_state 状态摘要：仅保留 active/playing/source/title_set/cover_set/cseq/seq，严禁泄露 app 名、歌名/歌手或标题长度 */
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
        assert(strstr(resp, "media_state: present=1 active=1 playing=1 source=carplay title_set=1 cover_set=1 cseq=3 seq=42") != NULL);
        assert(strstr(resp, "QQ音乐") == NULL);
        assert(strstr(resp, "title_len=") == NULL);
        assert(strstr(resp, "SecretSong") == NULL);
        assert(strstr(resp, "SecretSinger") == NULL);
        assert(strstr(resp, "SecretAlbum") == NULL);

        /* 核验 wifi_dev_persist.log 与 touareg_netd.log 置顶防 /api/diag 截断，且 cover/carlife/voice/homekit 日志均在白名单 */
        assert(strcmp(SYS_LOG_ALLOW[0], "wifi_dev_persist.log") == 0);
        assert(strcmp(SYS_LOG_ALLOW[1], "touareg_netd.log") == 0);
        int found_cover_log = 0, found_carlife_log = 0, found_vc_log = 0, found_hk_log = 0;
        for (int i = 0; SYS_LOG_ALLOW[i]; i++) {
            if (strcmp(SYS_LOG_ALLOW[i], "v23_cover.log") == 0) found_cover_log = 1;
            if (strcmp(SYS_LOG_ALLOW[i], "carlife_probe.log") == 0) found_carlife_log = 1;
            if (strcmp(SYS_LOG_ALLOW[i], "vw_voice_climate.log") == 0) found_vc_log = 1;
            if (strcmp(SYS_LOG_ALLOW[i], "vw_homekit.log") == 0) found_hk_log = 1;
        }
        assert(found_cover_log == 1 && found_carlife_log == 1 && found_vc_log == 1 && found_hk_log == 1);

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
            snprintf(rep, sizeof(rep), "\"544553545f44454d4f5f4d494649\"\n");
        } else if (strncmp(buf, "GET_NETWORK 2 ssid", 18) == 0) {
            snprintf(rep, sizeof(rep), "\"PhoneHotspot\"\n");
        } else if (strncmp(buf, "SET_NETWORK ", 12) == 0) {
            if (strstr(buf, "1 ssid \"TEST_DEMO_MIFI\"") != NULL) s->ssid_quoted_fix_cnt++;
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
                const char *ev1 = "<3>Trying to associate with aa:bb:cc:dd:ee:ff (SSID='TEST_DEMO_MIFI' freq=2462 MHz)";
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
                snprintf(rep, sizeof(rep), "wpa_state=SCANNING\naddress=02:00:00:00:01:11\n");
            } else {
                snprintf(rep, sizeof(rep), "bssid=02:00:00:00:02:22\nssid=TEST_MIFI\nwpa_state=COMPLETED\n");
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
          "    ssid=544553545f44454d4f5f4d494649\n"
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
    assert(strcmp(parsed[0].ssid, "544553545f44454d4f5f4d494649") == 0);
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
    assert(file_exists(ids_path));

    /* 2) 验证十六进制 SSID 解码一致性 */
    {
        uint8_t utf8_conf[32];
        size_t l1 = wpa_decode_conf_ssid("e98094e99490", utf8_conf, sizeof(utf8_conf));
        assert(l1 == 6 && memcmp(utf8_conf, "\xe9\x80\x94\xe9\x94\x90", 6) == 0);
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

    const char *event = "[48256] DISPLAY_EVT sample_hold wall_ms=1797380589000 pid=123 "
                        "frame=87 seq=51 slot=2 rc=-1 err=5 n=1\n";
    char display_path[320];
    snprintf(display_path, sizeof display_path, "%s/cl_render_dbg", log_dir);
    write_pin_file(display_path, event);

    /* 1) >12KB cl_probe.log：前 4KB 握手头 + 省略分隔 + 后 10KB 尾部 + UTF-8/行边界完整 + 隐私脱敏 */
    {
        char p[320];
        snprintf(p, sizeof(p), "%s/cl_probe.log", log_dir);
        FILE *fp = fopen(p, "wb");
        assert(fp != NULL);
        fputs("[0.100] SessionSetup COLD_BOOT_HEAD_MARKER\n", fp);
        fputs("{\n", fp);
        fputs("    \"deviceID\" : \"02:00:00:00:03:33\"\n", fp);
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

    {
        char voice[512];
        snprintf(voice,sizeof(voice),"%s/vw_voice_climate.log",get_sys_log_dir());
        write_pin_file(voice,"VOICE [local] q=PrivateText\nUnlabelledPrivateContinuation\n");
        const char *anon="GET /api/diag HTTP/1.1\r\nHost: touareg.local\r\n\r\n";
        run_http_req(anon,strlen(anon),ip_owner,resp,rcap);
        assert(strstr(resp,"HTTP/1.1 401") && !strstr(resp,"Diagnostic Bundle"));
    }
    const char *req_diag = "GET /api/diag HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 839201\r\n\r\n";
    run_http_req(req_diag, strlen(req_diag), ip_owner, resp, rcap);
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    const char *body = strstr(resp, "\r\n\r\n");
    assert(body != NULL);
    body += 4;
    assert(is_valid_utf8(body, strlen(body)) == 1);

    assert(!strstr(body,"PrivateText") && !strstr(body,"UnlabelledPrivateContinuation"));
    assert(strstr(body,"voice log omitted") && !strstr(body,"40 40 00 90 52 01"));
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
    assert(strstr(probe_txt, "02:00:00:00:03:33") == NULL);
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

    assert(strstr(body, event) != NULL);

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

        /* 6b) 挂起进程硬超时保护（700ms）：不阻塞 8080 且正常返回 200 OK 并标注 timeout */
        setenv("NETD_SLOGINFO_CMD", mock_hang, 1);
        setenv("NETD_SLOGINFO_TIMEOUT_MS", "700", 1);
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

        /* 6d) Issue #14 回归：4 类 1Hz/5s 高频常规心跳必须被过滤，绝不能顶出早期真实异常；
         *     含 error/fail 的异常行不可被心跳黑名单误杀；命中读取上限须在头行标注 read_capped */
        {
            char mock_hb[320];
            snprintf(mock_hb, sizeof(mock_hb), "%s/mock_sloginfo_hb.sh", tmpdir);
            FILE *hbf = fopen(mock_hb, "wb");
            assert(hbf != NULL);
            fputs("#!/bin/sh\n"
                  "echo 'Jan 01 00:07:30    2 10208     0 /sbin/screen WFD_COMMIT_ENTIRE_DEVICE early_real_event_marker'\n"
                  "echo 'Jan 01 00:07:31    2 10208     0 displaymanager nvmap early_glitch_marker'\n"
                  "echo 'Jan 01 00:07:32 LVDS link lost old_marker'\n"
                  "echo 'Jan 01 00:07:33 LvDs unlock alert_a'\n"
                  "echo 'Jan 01 00:07:34 LVDS timeout alert_b'\n"
                  "i=1\n"
                  "while [ $i -le 120 ]; do\n"
                  "  echo \"Jan 01 00:24:43 screen lvds poll_$i\"\n"
                  "  echo \"Jan 01 00:24:43    4 10208     0 [CQNXScreenRenderDM] [operator()]<SCREEN_RENDER> Frames: $i | buffer: 78b96ba0\"\n"
                  "  echo \"Jan 01 00:24:43    4 10208     0 [AirPlayReceiverSessionScreen] [operator()]<SCREEN> Frames (total: $i / Video Frames: $i) | type= kAirPlayScreenOpCode_VideoFrame, len = 4467\"\n"
                  "  echo \"Jan 01 00:24:44    4 10208     0 [AirPlayReceiverSessionScreen] [operator()]<SCREEN> Frames (total: $i / Video Frames: $i) | type= kAirPlayScreenOpCode_KeepAliveWithBody, len = 376\"\n"
                  "  echo \"Jan 01 00:24:44    3 10208     0 [AirPlay] [_UpdateEstimatedRate]<AUDIO> Main: Estimated rate: 47999.109\"\n"
                  "  echo \"Jan 01 00:24:46    5 10113     1 HB: mnt/app/eso/bin/apps/cluster/cl_render (3494019) 24.52%: unnamed thread (2) 14.30% [9]\"\n"
                  "  i=$((i + 1))\n"
                  "done\n"
                  "echo 'Jan 01 00:25:00    2 10208     0 [CQNXScreenRenderDM] [operator()]<SCREEN_RENDER> Frames: error=-11 escape_valve_marker'\n"
                  "echo 'Jan 01 00:25:01    2 10208     0 [AirPlayReceiverSessionScreen] [operator()]<SCREEN> Frames (total: 999) timeout_escape_marker'\n"
                  "printf 'Jan 01 00:25:02 lvds link down alert_c 00:11:22:33:44:55'", hbf);
            fclose(hbf);
            assert(chmod(mock_hb, 0755) == 0);

            setenv("NETD_SLOGINFO_CMD", mock_hb, 1);
            run_http_req(req_diag, strlen(req_diag), ip_owner, resp, rcap);
            assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
            const char *hs = strstr(resp, "--- sloginfo (sanitized filtered tail, matched=4 kept=4) ---");
            assert(hs != NULL);
            const char *he = strstr(hs + 10, "\n--- /tmp/");
            assert(he != NULL);
            size_t hlen = (size_t)(he - hs);
            char *htxt = (char *)malloc(hlen + 1u);
            assert(htxt != NULL);
            memcpy(htxt, hs, hlen);
            htxt[hlen] = '\0';
            assert(strstr(htxt, "early_real_event_marker") != NULL);
            assert(strstr(htxt, "early_glitch_marker") != NULL);
            assert(strstr(htxt, "escape_valve_marker") != NULL);
            assert(strstr(htxt, "timeout_escape_marker") != NULL);
            assert(strstr(htxt, "LVDS (sanitized samples, total=124 suspect=4)") != NULL);
            assert(!strstr(htxt, "old_marker") && !strstr(htxt, "poll_119"));
            assert(strstr(htxt, "poll_120") && strstr(htxt, "alert_a"));
            assert(strstr(htxt, "alert_b") && strstr(htxt, "alert_c"));
            assert(!strstr(htxt, "00:11:22:33:44:55"));
            assert(strstr(htxt, "kAirPlayScreenOpCode_VideoFrame") == NULL);
            assert(strstr(htxt, "kAirPlayScreenOpCode_KeepAliveWithBody") == NULL);
            assert(strstr(htxt, "_UpdateEstimatedRate") == NULL);
            assert(strstr(htxt, "HB: mnt/app") == NULL);
            free(htxt);

            /* 命中读取上限时必须在头行透明标注 read_capped */
            setenv("NETD_SLOGINFO_MAX_READ", "2048", 1);
            run_http_req(req_diag, strlen(req_diag), ip_owner, resp, rcap);
            assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
            assert(strstr(resp, "read_capped") != NULL);
            unsetenv("NETD_SLOGINFO_MAX_READ");
        }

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

    /* 8) Issue #14: diag_slog_line_match() 分层关键词单测（命中低/中风险白闪关键词，且纯 lvds 不误匹配） */
    {
        /* 低风险补充关键词 */
        assert(diag_slog_line_match("Dec 09 01:02:00 2 1000 tegradc: FIFO UNDERRUN on head 1") == 1);
        assert(diag_slog_line_match("Dec 09 01:02:01 2 1000 display pipeline underflow detected") == 1);
        /* 中风险补充关键词（Tegra K1 驱动栈） */
        assert(diag_slog_line_match("Dec 09 01:02:02 2 1000 nvhost_syncpt_wait_timeout_ext") == 1);
        assert(diag_slog_line_match("Dec 09 01:02:03 2 1000 NvRmChannelSubmit rc=0x00000001") == 1);
        assert(diag_slog_line_match("Dec 09 01:02:04 2 1000 nvdc: flip failed head=0") == 1);
        assert(diag_slog_line_match("Dec 09 01:02:05 2 1000 NVWSI swap buffer stalled") == 1);
        /* LVDS 在独立缓冲中限量采样，不占用常规日志环形槽位 */
        assert(diag_slog_line_match("Dec 09 01:02:06 5 1000 lvds link status ok") == 0);
        assert(diag_slog_line_match("Dec 09 01:02:07 5 1000 LVDS serializer periodic poll") == 0);
        /* 普通无关行与常规心跳噪声仍返回 0 */
        assert(diag_slog_line_match("Dec 09 01:02:08 5 1000 audio mixer volume=12") == 0);
        assert(diag_slog_line_match("Jan 01 00:24:43 4 10208 0 [CQNXScreenRenderDM] <SCREEN_RENDER> Frames: 42 | buffer: 78b96ba0") == 0);
        /* Issue #14 (diag 8): 常规 CarPlay/AirPlay/ScreenStream/AudioStream/SI 握手与切流状态行必须过滤，释放 96 行尾窗 */
        assert(diag_slog_line_match("Jan 01 00:47:10 3 10208 0 [AirPlay] Session started wired carplay") == 0);
        assert(diag_slog_line_match("Jan 01 00:47:11 3 10208 0 [ScreenStream] Start main screen 1680x752") == 0);
        assert(diag_slog_line_match("Jan 01 00:47:12 3 10208 0 [AudioStream] Main audio active sampleRate=48000") == 0);
        assert(diag_slog_line_match("Jan 01 00:47:13 3 10208 0 [SI] CarPlay mode changed screen=host") == 0);
        assert(diag_slog_line_match("Jan 01 00:47:13 3 10208 0 [AirPlay] plugin installed ok") == 0);
        assert(diag_slog_line_match("Jan 01 00:47:13 3 10208 0 [AudioStream] call hangup completed err=0") == 0);
        assert(diag_slog_line_match("Jan 01 00:47:13 4 10208 0 [CQNXScreenRenderDM] Surface reconfigured 1920x639") == 0);
        /* 逃生阀与底层驱动词豁免：含异常词（含 err=- / ### / timed out）或显示驱动词（含 tegradc）的流日志绝不能误杀 */
        assert(diag_slog_line_match("Dec 09 01:02:05 2 1000 tegradc: flip retry on head 1") == 1);
        assert(diag_slog_line_match("Jan 01 00:47:14 2 10208 0 [AudioStream] codec write error rc=-5") == 1);
        assert(diag_slog_line_match("Jan 01 00:47:14 2 10208 0 [SI] ### transport reset err=-6722") == 1);
        assert(diag_slog_line_match("Jan 01 00:47:14 2 10208 0 [iAP2] session timed out waiting ack") == 1);
        assert(diag_slog_line_match("Jan 01 00:47:14 2 10208 0 [ScreenStream] decode failed err=-6722") == 1);
        assert(diag_slog_line_match("Jan 01 00:47:14 2 10208 0 [ScreenStream] pipeline stalled waiting frame") == 1);
        assert(diag_slog_line_match("Jan 01 00:47:14 2 10208 0 [AirPlay] session hang detected") == 1);
        assert(diag_slog_line_match("Jan 01 00:47:15 2 10208 0 [AirPlay] control socket timeout") == 1);
        assert(diag_slog_line_match("Jan 01 00:47:16 2 10208 0 [SI] CarPlay crash detected") == 1);
        assert(diag_slog_line_match("Jan 01 00:47:17 2 10208 0 [ScreenStream] nvhost syncpt wait expired") == 1);
        assert(diag_slog_line_match("Jan 01 00:47:17 2 10208 0 [AirPlay] WFD commit stalled") == 1);
        /* 词边界守卫：default 绝不误命中 fault、zoom/room 绝不误命中 oom；真实 fault/segfault/oom 必命中 */
        assert(diag_slog_line_match("Jan 01 00:47:18 4 10208 0 QWDI: using default value for param 3") == 0);
        assert(diag_slog_line_match("Jan 01 00:47:18 4 10208 0 map zoom level 5 room=1") == 0);
        assert(diag_slog_line_match("Jan 01 00:47:19 2 10208 0 kernel: page fault at 0x00000000") == 1);
        assert(diag_slog_line_match("Jan 01 00:47:19 2 10208 0 gpu_fault detected on channel 2") == 1);
        assert(diag_slog_line_match("Jan 01 00:47:19 2 10208 0 segfault in worker thread") == 1);
        assert(diag_slog_line_match("Jan 01 00:47:20 2 10208 0 kernel: OOM killer invoked") == 1);
    }

    free(resp);
    unsetenv("NETD_SYS_LOG_DIR");
    unsetenv("NETD_PIN_FILE");
    unsetenv("NETD_FORCE_SPEED_KMH");

    char rmcmd[256];
    snprintf(rmcmd, sizeof(rmcmd), "rm -rf %s", tmpdir);
    if (system(rmcmd) != 0) {}
}

typedef struct {
    int          lfd;
    volatile int stop;
    volatile int hang_mode;
    volatile int req_count;
    char         last_req_line[256];
    char         last_body[256];
} mock_car_srv_t;

static void *mock_car_thread(void *arg) {
    mock_car_srv_t *s = (mock_car_srv_t *)arg;
    while (!s->stop) {
        struct pollfd pfd;
        pfd.fd = s->lfd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        if (poll(&pfd, 1, 30) <= 0) continue;
        int cfd = accept(s->lfd, NULL, NULL);
        if (cfd < 0) continue;

        char buf[2048];
        size_t got = 0;
        char *hend = NULL;
        size_t clen = 0;
        uint64_t dl = diag_mono_ms() + 800ULL;
        while (got + 1 < sizeof(buf) && diag_mono_ms() < dl) {
            struct pollfd rp;
            rp.fd = cfd;
            rp.events = POLLIN;
            rp.revents = 0;
            if (poll(&rp, 1, 50) <= 0) {
                if (hend && got >= (size_t)(hend - buf) + 4 + clen) break;
                continue;
            }
            ssize_t r = recv(cfd, buf + got, sizeof(buf) - 1 - got, 0);
            if (r <= 0) break;
            got += (size_t)r;
            buf[got] = '\0';
            if (!hend) {
                hend = strstr(buf, "\r\n\r\n");
                if (hend) {
                    const char *clh = strcasestr(buf, "Content-Length:");
                    if (clh && clh < hend) clen = (size_t)strtoul(clh + 15, NULL, 10);
                }
            }
            if (hend && got >= (size_t)(hend - buf) + 4 + clen) break;
        }
        buf[got] = '\0';
        s->req_count++;
        char *eol = strstr(buf, "\r\n");
        if (eol) {
            size_t rl = (size_t)(eol - buf);
            if (rl >= sizeof(s->last_req_line)) rl = sizeof(s->last_req_line) - 1;
            memcpy(s->last_req_line, buf, rl);
            s->last_req_line[rl] = '\0';
        }
        s->last_body[0] = '\0';
        if (hend && clen > 0) {
            size_t bl = got - ((size_t)(hend - buf) + 4);
            if (bl >= sizeof(s->last_body)) bl = sizeof(s->last_body) - 1;
            memcpy(s->last_body, hend + 4, bl);
            s->last_body[bl] = '\0';
        }

        if (s->hang_mode) {
            uint64_t end_ms = diag_mono_ms() + 900ULL;
            while (!s->stop && diag_mono_ms() < end_ms) usleep(20000);
            close(cfd);
            continue;
        }

        const char *out = NULL;
        char out_buf[1024];
        if (strncmp(buf, "GET /caps ", 10) == 0) {
            const char *jb = "{\"ok\":true,\"drvTempC\":22.5,\"psgTempC\":23.0,\"zones\":4}";
            snprintf(out_buf, sizeof(out_buf),
                "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\n"
                "Content-Length: %zu\r\nConnection: close\r\n\r\n%s", strlen(jb), jb);
            out = out_buf;
        } else if (strncmp(buf, "GET /snapshot ", 14) == 0) {
            const char *jb = "{\"ok\":true,\"fuelPct\":72,\"warn\":false}";
            snprintf(out_buf, sizeof(out_buf),
                "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\n"
                "Content-Length: %zu\r\nConnection: close\r\n\r\n%s", strlen(jb), jb);
            out = out_buf;
        } else if (strncmp(buf, "GET /status ", 12) == 0) {
            const char *tb = "VWVoiceClimate OK";
            snprintf(out_buf, sizeof(out_buf),
                "HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\n"
                "Content-Length: %zu\r\nConnection: close\r\n\r\n%s", strlen(tb), tb);
            out = out_buf;
        } else if (strncmp(buf, "GET /ac?", 8) == 0) {
            const char *tb = "主驾调高1度";
            snprintf(out_buf, sizeof(out_buf),
                "HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\n"
                "Content-Length: %zu\r\nConnection: close\r\n\r\n%s", strlen(tb), tb);
            out = out_buf;
        } else if (strncmp(buf, "POST /ext ", 10) == 0) {
            const char *jb = "{\"ok\":true,\"key\":\"sunshade\",\"reply\":\"遮阳帘已关闭\"}";
            snprintf(out_buf, sizeof(out_buf),
                "HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\n"
                "Content-Length: %zu\r\nConnection: close\r\n\r\n%s", strlen(jb), jb);
            out = out_buf;
        } else if (strncmp(buf, "POST /voice ", 12) == 0) {
            const char *tb = "已调至24度";
            snprintf(out_buf, sizeof(out_buf),
                "HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\n"
                "Content-Length: %zu\r\nConnection: close\r\n\r\n%s", strlen(tb), tb);
            out = out_buf;
        } else if (strncmp(buf, "GET /shortcut/check ", 20) == 0) {
            const char *bin = "AEA1MOCKCHECKSC";
            snprintf(out_buf, sizeof(out_buf),
                "HTTP/1.1 200 OK\r\nContent-Type: application/x-apple-shortcut\r\n"
                "Content-Disposition: attachment; filename=\"touareg_check_car.shortcut\"\r\n"
                "Content-Length: %zu\r\nConnection: close\r\n\r\n%s", strlen(bin), bin);
            out = out_buf;
        } else if (strncmp(buf, "GET /shortcut/ai ", 17) == 0) {
            const char *bin = "AEA1MOCKSHORTCUT";
            snprintf(out_buf, sizeof(out_buf),
                "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\n"
                "Content-Disposition: attachment; filename=\"touareg_ai_control.shortcut\"\r\n"
                "Content-Length: %zu\r\nConnection: close\r\n\r\n%s", strlen(bin), bin);
            out = out_buf;
        } else {
            const char *nf = "not found";
            snprintf(out_buf, sizeof(out_buf),
                "HTTP/1.1 404 Not Found\r\nContent-Type: text/plain\r\n"
                "Content-Length: %zu\r\nConnection: close\r\n\r\n%s", strlen(nf), nf);
            out = out_buf;
        }
        size_t olen = strlen(out);
        size_t sent = 0;
        while (sent < olen) {
            ssize_t w = send(cfd, out + sent, olen - sent, 0);
            if (w <= 0) break;
            sent += (size_t)w;
        }
        close(cfd);
    }
    return NULL;
}

static void test_unified_portal_and_dash_overlay_native(void) {
    g_dry_test = 1;
    char tmpdir[] = "/tmp/touareg_portal_test_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);

    char pin_path[256], cl_dir[256], f_ov[320], f_ovn[320], dstate[320];
    snprintf(pin_path, sizeof(pin_path), "%s/web.pin", tmpdir);
    snprintf(cl_dir, sizeof(cl_dir), "%s/cl", tmpdir);
    snprintf(f_ov, sizeof(f_ov), "%s/dash_overlay", cl_dir);
    snprintf(f_ovn, sizeof(f_ovn), "%s/dash_overlay_native", cl_dir);
    snprintf(dstate, sizeof(dstate), "%s/dash.state", tmpdir);
    assert(mkdir(cl_dir, 0755) == 0);
    write_pin_file(pin_path, "839201\n");
    write_pin_file(dstate, "n=1 spd=0.0 rspd=0.0\n");

    setenv("NETD_PIN_FILE", pin_path, 1);
    setenv("NETD_APP_ROOT", tmpdir, 1);
    setenv("NETD_CLUSTER_DIR", cl_dir, 1);
    setenv("NETD_DASH_STATE_PATH", dstate, 1);
    pin_reset_rate_limit();

    uint32_t ip_owner = htonl(0xC0A82B02u);
    size_t rcap = 65536u;
    char *resp = (char *)malloc(rcap);
    assert(resp != NULL);

    /* 1) dash_overlay_native 开关联动 dash_overlay + /api/status + /api/diag 透出 */
    {
        const char *req_st = "GET /api/status HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_st, strlen(req_st), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "\"has_voice_climate\":0") != NULL);
        assert(strstr(resp, "\"dash_overlay\":0") != NULL);
        assert(strstr(resp, "\"dash_overlay_native\":0") != NULL);

        const char *req_ovn_on =
            "POST /api/toggle HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 30\r\n\r\nname=dash_overlay_native&val=1";
        run_http_req(req_ovn_on, strlen(req_ovn_on), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "\"auto_enabled_dash_overlay\":true") != NULL);
        assert(file_exists(f_ovn) && file_exists(f_ov));

        run_http_req(req_st, strlen(req_st), ip_owner, resp, rcap);
        assert(strstr(resp, "\"dash_overlay\":1") != NULL);
        assert(strstr(resp, "\"dash_overlay_native\":1") != NULL);

        const char *req_diag = "GET /api/diag HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_diag, strlen(req_diag), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "dash_overlay_native=1") != NULL);

        /* 再次开启应返回 auto_enabled_dash_overlay:false */
        run_http_req(req_ovn_on, strlen(req_ovn_on), ip_owner, resp, rcap);
        assert(strstr(resp, "\"auto_enabled_dash_overlay\":false") != NULL);

        /* 关闭 dash_overlay_native 仅移除自身，保留 dash_overlay */
        const char *req_ovn_off =
            "POST /api/toggle HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 30\r\n\r\nname=dash_overlay_native&val=0";
        run_http_req(req_ovn_off, strlen(req_ovn_off), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(!file_exists(f_ovn) && file_exists(f_ov));
    }

    /* 2) /api/car/ 离线降级（port=0 与未监听端口 ECONNREFUSED 均快速优雅返回 installed:false） */
    {
        setenv("NETD_CAR_PORT", "0", 1);
        const char *req_caps = "GET /api/car/caps HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_caps, strlen(req_caps), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "\"installed\":false") != NULL);

        const char *req_ac =
            "POST /api/car/ac HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 21\r\n\r\nk=drv_temp_delta&v=1.";
        run_http_req(req_ac, strlen(req_ac), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 503") != NULL);
        assert(strstr(resp, "\"installed\":false") != NULL);

        /* 申请临时端口后立刻关闭，测试真实 TCP 拒绝连接时的非阻塞降级 */
        int probe_fd = socket(AF_INET, SOCK_STREAM, 0);
        assert(probe_fd >= 0);
        struct sockaddr_in psa;
        memset(&psa, 0, sizeof(psa));
        psa.sin_family = AF_INET;
        psa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        psa.sin_port = 0;
        assert(bind(probe_fd, (struct sockaddr *)&psa, sizeof(psa)) == 0);
        socklen_t plen = sizeof(psa);
        assert(getsockname(probe_fd, (struct sockaddr *)&psa, &plen) == 0);
        int closed_port = (int)ntohs(psa.sin_port);
        close(probe_fd);

        char pbuf[16];
        snprintf(pbuf, sizeof(pbuf), "%d", closed_port);
        setenv("NETD_CAR_PORT", pbuf, 1);
        uint64_t t0 = diag_mono_ms();
        run_http_req(req_caps, strlen(req_caps), ip_owner, resp, rcap);
        assert(diag_mono_ms() - t0 < 800ULL);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "\"installed\":false") != NULL);
        run_http_req(req_ac, strlen(req_ac), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 503") != NULL);
        assert(strstr(resp, "\"installed\":false") != NULL);
    }

    /* 3) /api/car/ 实跑环回反代 + 鉴权/CSRF/行车锁分层 + 白名单/防注入 + 短超时不阻塞 */
    {
        int lfd = socket(AF_INET, SOCK_STREAM, 0);
        assert(lfd >= 0);
        int yes = 1;
        (void)setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        struct sockaddr_in lsa;
        memset(&lsa, 0, sizeof(lsa));
        lsa.sin_family = AF_INET;
        lsa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        lsa.sin_port = 0;
        assert(bind(lfd, (struct sockaddr *)&lsa, sizeof(lsa)) == 0);
        assert(listen(lfd, 8) == 0);
        socklen_t llen = sizeof(lsa);
        assert(getsockname(lfd, (struct sockaddr *)&lsa, &llen) == 0);
        int car_port = (int)ntohs(lsa.sin_port);

        mock_car_srv_t srv;
        memset(&srv, 0, sizeof(srv));
        srv.lfd = lfd;
        pthread_t th;
        assert(pthread_create(&th, NULL, mock_car_thread, &srv) == 0);

        char pbuf[16];
        snprintf(pbuf, sizeof(pbuf), "%d", car_port);
        setenv("NETD_CAR_PORT", pbuf, 1);
        setenv("NETD_CAR_TIMEOUT_MS", "250", 1);

        /* 3a) 无 X-Pin -> 401 */
        const char *req_nopin = "GET /api/car/caps HTTP/1.1\r\nHost: touareg.local:8080\r\n\r\n";
        run_http_req(req_nopin, strlen(req_nopin), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 401") != NULL);

        /* 3b) 有 PIN 但写操作缺 X-Requested-With -> 403 */
        const char *req_ext_nocsrf =
            "POST /api/car/ext HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n"
            "Content-Type: application/json\r\nContent-Length: 28\r\n\r\n{\"k\":\"sunshade\",\"v\":\"close\"}";
        run_http_req(req_ext_nocsrf, strlen(req_ext_nocsrf), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 403") != NULL);

        /* 3c) 非白名单路径 -> 404；含空白非法参数 -> 400 */
        const char *req_bad_sub = "GET /api/car/probe_all_vo HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_bad_sub, strlen(req_bad_sub), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 404") != NULL);

        const char *req_bad_q =
            "POST /api/car/ac HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 19\r\n\r\nk=t&v=1 HTTP/1.1\r\nX";
        run_http_req(req_bad_q, strlen(req_bad_q), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 400") != NULL);

        /* 3d) 正常反代 caps / snapshot / status / shortcut */
        const char *req_caps = "GET /api/car/caps HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_caps, strlen(req_caps), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "\"drvTempC\":22.5") != NULL);

        const char *req_snap = "GET /api/car/snapshot HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_snap, strlen(req_snap), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "\"fuelPct\":72") != NULL);

        const char *req_sc_chk = "GET /api/car/shortcut/check HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_sc_chk, strlen(req_sc_chk), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "Content-Disposition: attachment; filename=\"touareg_check_car.shortcut\"") != NULL);
        assert(strstr(resp, "AEA1MOCKCHECKSC") != NULL);

        const char *req_sc = "GET /api/car/shortcut/ai HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n\r\n";
        run_http_req(req_sc, strlen(req_sc), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "Content-Disposition: attachment; filename=\"touareg_ai_control.shortcut\"") != NULL);
        assert(strstr(resp, "AEA1MOCKSHORTCUT") != NULL);

        /* 3e) 行车锁分层验证：车速 65 km/h 时系统配置(/api/toggle, /api/dash)必须 403 锁死，
         *     但已鉴权控车反代(/api/car/ac, /api/car/ext, /api/car/voice)必须放行 200 OK！ */
        write_pin_file(dstate, "n=2 spd=65.0 rspd=64.0\n");

        const char *req_sys_drv =
            "POST /api/toggle HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 30\r\n\r\nname=dash_overlay_native&val=1";
        run_http_req(req_sys_drv, strlen(req_sys_drv), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 403") != NULL);

        const char *req_dash_drv =
            "POST /api/dash HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 18\r\n\r\nitems=rpm&show=1&x=0";
        run_http_req(req_dash_drv, strlen(req_dash_drv), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 403") != NULL);

        const char *req_ac_drv =
            "POST /api/car/ac HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Length: 22\r\n\r\nk=drv_temp_delta&v=1.0";
        run_http_req(req_ac_drv, strlen(req_ac_drv), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "主驾调高1度") != NULL);
        assert(strstr(srv.last_req_line, "GET /ac?k=drv_temp_delta&v=1.0") != NULL);

        const char *req_ext_drv =
            "POST /api/car/ext HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Type: application/json; charset=utf-8\r\n"
            "Content-Length: 28\r\n\r\n{\"k\":\"sunshade\",\"v\":\"close\"}";
        run_http_req(req_ext_drv, strlen(req_ext_drv), ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "遮阳帘已关闭") != NULL);
        assert(strstr(srv.last_body, "\"sunshade\"") != NULL);

        const char *vbody = "{\"q\":\"主驾24度\"}";
        char req_voice_drv[512];
        int vn = snprintf(req_voice_drv, sizeof(req_voice_drv),
            "POST /api/car/voice HTTP/1.1\r\nHost: touareg.local:8080\r\nX-Pin: 839201\r\n"
            "X-Requested-With: touareg-webui\r\nContent-Type: application/json\r\n"
            "Content-Length: %zu\r\n\r\n%s", strlen(vbody), vbody);
        assert(vn > 0 && (size_t)vn < sizeof(req_voice_drv));
        run_http_req(req_voice_drv, (size_t)vn, ip_owner, resp, rcap);
        assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
        assert(strstr(resp, "已调至24度") != NULL);

        /* 3f) 上游卡顿超时保护：250ms 超时返回 504 timeout:true，绝不阻塞 8080 主循环 */
        srv.hang_mode = 1;
        uint64_t t0 = diag_mono_ms();
        run_http_req(req_caps, strlen(req_caps), ip_owner, resp, rcap);
        uint64_t dt = diag_mono_ms() - t0;
        assert(dt >= 180ULL && dt < 750ULL);
        assert(strstr(resp, "HTTP/1.1 504") != NULL);
        assert(strstr(resp, "\"timeout\":true") != NULL);

        srv.stop = 1;
        pthread_join(th, NULL);
        close(lfd);
    }

    free(resp);
    unsetenv("NETD_CAR_PORT");
    unsetenv("NETD_CAR_TIMEOUT_MS");
    unsetenv("NETD_DASH_STATE_PATH");
    unsetenv("NETD_CLUSTER_DIR");
    unsetenv("NETD_APP_ROOT");
    unsetenv("NETD_PIN_FILE");

    char rmcmd[320];
    snprintf(rmcmd, sizeof(rmcmd), "rm -rf %s", tmpdir);
    if (system(rmcmd) != 0) {}
}

static void test_safe_mode_and_recovery_locks(void) {
    char tmpdir[] = "/tmp/touareg_netd_safe_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);

    char pin_path[320], dash_path[320], cl_dir[320], hmi_sm[320], sm_clr[320];
    char td_on[320], td_off[320], td_rem[320], ota_tmp[320];
    char jar_dir[320], jar_path[384], wifi_dir[320], live_netd[384], bak_dir[384], bak_netd[448], bak_man[448], pend_path[384];
    snprintf(pin_path, sizeof(pin_path), "%s/pin", tmpdir);
    snprintf(dash_path, sizeof(dash_path), "%s/dash.state", tmpdir);
    snprintf(cl_dir, sizeof(cl_dir), "%s/eso/bin/apps/cluster", tmpdir);
    snprintf(hmi_sm, sizeof(hmi_sm), "%s/vw_hmi_safe_mode", tmpdir);
    snprintf(sm_clr, sizeof(sm_clr), "%s/vw_safe_mode_cleared", tmpdir);
    snprintf(td_on, sizeof(td_on), "%s/temp_on", tmpdir);
    snprintf(td_off, sizeof(td_off), "%s/temp_off", tmpdir);
    snprintf(td_rem, sizeof(td_rem), "%s/temp_rem", tmpdir);
    snprintf(ota_tmp, sizeof(ota_tmp), "%s/ota.tar", tmpdir);
    snprintf(jar_dir, sizeof(jar_dir), "%s/eso/hmi/lsd/jars", tmpdir);
    snprintf(jar_path, sizeof(jar_path), "%s/VWClusterNav_v6.jar", jar_dir);
    snprintf(wifi_dir, sizeof(wifi_dir), "%s/eso/bin/apps/wifi_dev", tmpdir);
    snprintf(live_netd, sizeof(live_netd), "%s/touareg_netd", wifi_dir);
    snprintf(bak_dir, sizeof(bak_dir), "%s/eso/bin/apps/.ota_backup", tmpdir);
    snprintf(bak_netd, sizeof(bak_netd), "%s/touareg_netd", bak_dir);
    snprintf(bak_man, sizeof(bak_man), "%s/backup.manifest", bak_dir);
    snprintf(pend_path, sizeof(pend_path), "%s/eso/bin/apps/.ota_pending", tmpdir);

    char mkcmd[2048];
    int mkn = snprintf(mkcmd, sizeof(mkcmd), "mkdir -p %s %s %s %s", cl_dir, jar_dir, wifi_dir, bak_dir);
    assert(mkn > 0 && (size_t)mkn < sizeof(mkcmd));
    assert(system(mkcmd) == 0);
    write_pin_file(pin_path, "839201\n");
    write_pin_file(jar_path, "JAR");
    write_pin_file(live_netd, "NEW_BIN");
    write_pin_file(bak_netd, "OLD_BIN");
    char bak_sha[65];
    assert(t_sha256_file(bak_netd, bak_sha) == 0);
    char man_buf[256];
    snprintf(man_buf, sizeof(man_buf), "prev_version=v25.4\nformat=2\ntouareg_netd\nsha256=%s\ncount=1\n", bak_sha);
    write_pin_file(bak_man, man_buf);

    g_dry_test = 1;
    g_ota_restart_required = 0;
    setenv("NETD_APP_ROOT", tmpdir, 1);
    setenv("NETD_CLUSTER_DIR", cl_dir, 1);
    setenv("NETD_PIN_FILE", pin_path, 1);
    setenv("NETD_DASH_STATE_PATH", dash_path, 1);
    setenv("NETD_HMI_SAFE_MODE_PATH", hmi_sm, 1);
    setenv("NETD_SAFE_CLEARED_PATH", sm_clr, 1);
    setenv("NETD_TEMP_ON_PATH", td_on, 1);
    setenv("NETD_TEMP_OFF_PATH", td_off, 1);
    setenv("NETD_TEMP_REM_PATH", td_rem, 1);
    setenv("NETD_OTA_TMP_PATH", ota_tmp, 1);

    uint32_t ip_owner = htonl(0xC0A82B02u);
    static char resp[65536];

    const char *req_status = "GET /api/status HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n\r\n";
    const char *req_disable_on =
        "POST /api/toggle HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 18\r\n\r\nname=disable&val=1";
    const char *req_safe_on =
        "POST /api/toggle HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 20\r\n\r\nname=safe_mode&val=1";
    const char *req_safe_off =
        "POST /api/toggle HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 20\r\n\r\nname=safe_mode&val=0";
    const char *req_clear_safe =
        "POST /api/action HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 19\r\n\r\nact=clear_safe_mode";
    const char *req_temp_on =
        "POST /api/action HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 15\r\n\r\nact=temp_dev_on";
    const char *req_temp_off =
        "POST /api/action HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 16\r\n\r\nact=temp_dev_off";
    const char *req_reboot_no =
        "POST /api/action HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 13\r\n\r\nact=reboot_hu";
    const char *req_reboot_ok =
        "POST /api/action HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
        "X-Requested-With: touareg-webui\r\nX-Confirm-Parked: 1\r\nContent-Length: 13\r\n\r\nact=reboot_hu";
    const char *req_rb_no =
        "POST /api/ota/rollback HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 0\r\n\r\n";
    const char *req_rb_ok =
        "POST /api/ota/rollback HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
        "X-Requested-With: touareg-webui\r\nX-Confirm-Parked: 1\r\nContent-Length: 0\r\n\r\n";
    const char *req_up_no =
        "POST /api/ota/upload HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 4\r\n\r\nJUNK";
    const char *req_up_ok =
        "POST /api/ota/upload HTTP/1.1\r\nHost: touareg.local\r\nX-Pin: 839201\r\n"
        "X-Requested-With: touareg-webui\r\nX-Confirm-Parked: 1\r\nContent-Length: 4\r\n\r\nJUNK";

    /* 1) No telemetry (dash.state missing), telemetry_expected()==1, NOT safe mode:
     *    ordinary settings & maintenance remain 403, while Tier-1 escape controls succeed. */
    assert(telemetry_expected() == 1);
    assert(settings_locked() == 1);
    assert(maintenance_allowed(1) == 0);
    run_http_req(req_disable_on, strlen(req_disable_on), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_reboot_ok, strlen(req_reboot_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_rb_ok, strlen(req_rb_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_up_ok, strlen(req_up_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);

    run_http_req(req_temp_on, strlen(req_temp_on), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && file_exists(td_on));
    run_http_req(req_temp_off, strlen(req_temp_off), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(td_on));
    run_http_req(req_clear_safe, strlen(req_clear_safe), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(sm_clr));
    run_http_req(req_safe_on, strlen(req_safe_on), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && dir_file_exists(cl_dir, "safe_mode"));

    /* 2) Manual safe_mode active + speed < 0: Tier-2 requires X-Confirm-Parked, Tier-3 stays 403 */
    assert(maintenance_allowed(0) == 0 && maintenance_allowed(1) == 1);
    run_http_req(req_disable_on, strlen(req_disable_on), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_reboot_no, strlen(req_reboot_no), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_reboot_ok, strlen(req_reboot_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    run_http_req(req_up_no, strlen(req_up_no), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_up_ok, strlen(req_up_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 400") != NULL); /* passed 403 lock, rejected as bad tar */
    run_http_req(req_rb_no, strlen(req_rb_no), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_rb_ok, strlen(req_rb_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    g_ota_restart_required = 0;

    /* 3) clear_safe_mode -> writes cleared_await_reboot -> reboot_hu stays unlocked;
     *    re-enabling safe_mode clears cleared_await_reboot; disabling safe_mode sets it again. */
    write_pin_file(hmi_sm, "1\n");
    run_http_req(req_clear_safe, strlen(req_clear_safe), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(!dir_file_exists(cl_dir, "safe_mode") && !file_exists(hmi_sm) && file_exists(sm_clr));
    run_http_req(req_status, strlen(req_status), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "\"manual\":0,\"hmi\":0") != NULL);
    assert(strstr(resp, "\"cleared_await_reboot\":1") != NULL);
    run_http_req(req_reboot_ok, strlen(req_reboot_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);

    run_http_req(req_safe_on, strlen(req_safe_on), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(sm_clr));
    run_http_req(req_status, strlen(req_status), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "\"manual\":1") != NULL && strstr(resp, "\"cleared_await_reboot\":0") != NULL);
    run_http_req(req_safe_off, strlen(req_safe_off), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !dir_file_exists(cl_dir, "safe_mode") && file_exists(sm_clr));
    unlink(sm_clr);

    /* 4) Interrupted OTA (ota_pending) with speed < 0 and NO safe mode:
     *    reboot blocked while pending, rollback succeeds & sets g_ota_restart_required, then reboot succeeds. */
    write_pin_file(live_netd, "HALF_WRITTEN");
    write_pin_file(pend_path, "backup");
    run_http_req(req_reboot_ok, strlen(req_reboot_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_rb_no, strlen(req_rb_no), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_rb_ok, strlen(req_rb_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(pend_path) && g_ota_restart_required == 1);
    run_http_req(req_reboot_no, strlen(req_reboot_no), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_reboot_ok, strlen(req_reboot_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    g_ota_restart_required = 0;

    /* 5) Hard red line: positive speed blocks even with safe_mode + hmi_safe_mode + X-Confirm-Parked */
    write_pin_file(hmi_sm, "1\n");
    run_http_req(req_safe_on, strlen(req_safe_on), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);

    write_pin_file(dash_path, "n=10 spd=10.0\n");
    assert(maintenance_allowed(1) == 0);
    run_http_req(req_safe_off, strlen(req_safe_off), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_clear_safe, strlen(req_clear_safe), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_temp_on, strlen(req_temp_on), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_temp_off, strlen(req_temp_off), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_reboot_ok, strlen(req_reboot_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_rb_ok, strlen(req_rb_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_up_ok, strlen(req_up_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);

    write_pin_file(dash_path, "n=11 spd=1.5\n");
    run_http_req(req_reboot_ok, strlen(req_reboot_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_rb_ok, strlen(req_rb_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_up_ok, strlen(req_up_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);

    write_pin_file(dash_path, "n=12 spd=0 rspd=12\n");
    run_http_req(req_clear_safe, strlen(req_clear_safe), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    run_http_req(req_reboot_ok, strlen(req_reboot_ok), ip_owner, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);

    unsetenv("NETD_OTA_TMP_PATH");
    unsetenv("NETD_TEMP_REM_PATH");
    unsetenv("NETD_TEMP_OFF_PATH");
    unsetenv("NETD_TEMP_ON_PATH");
    unsetenv("NETD_SAFE_CLEARED_PATH");
    unsetenv("NETD_HMI_SAFE_MODE_PATH");
    unsetenv("NETD_DASH_STATE_PATH");
    unsetenv("NETD_PIN_FILE");
    unsetenv("NETD_CLUSTER_DIR");
    unsetenv("NETD_APP_ROOT");
    char rmcmd[320];
    snprintf(rmcmd, sizeof(rmcmd), "rm -rf %s", tmpdir);
    if (system(rmcmd) != 0) {}
}

static void test_keys_zoom_hide_offroad_and_ext_nav_push(void) {
    char tmpdir[] = "/tmp/netd_extnav_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);

    char pin_path[256], cl_dir[256], dash_path[256], cp_path[256], oem_path[256];
    snprintf(pin_path,  sizeof(pin_path),  "%s/web.pin", tmpdir);
    snprintf(cl_dir,    sizeof(cl_dir),    "%s/cluster", tmpdir);
    snprintf(dash_path, sizeof(dash_path), "%s/dash.state", tmpdir);
    snprintf(cp_path,   sizeof(cp_path),   "%s/cluster_cp.state", tmpdir);
    snprintf(oem_path,  sizeof(oem_path),  "%s/vwcn_oem_nav", tmpdir);
    assert(mkdir(cl_dir, 0755) == 0);
    write_pin_file(pin_path, "123456\n");
    write_pin_file(dash_path, "n=1 spd=0.0\n");

    setenv("NETD_PIN_FILE", pin_path, 1);
    setenv("NETD_CLUSTER_DIR", cl_dir, 1);
    setenv("NETD_DASH_STATE_PATH", dash_path, 1);
    setenv("NETD_CLUSTER_CP_STATE_PATH", cp_path, 1);
    setenv("NETD_OEM_NAV_PATH", oem_path, 1);
    setenv("NETD_NAV_WATCHDOG_MS", "200", 1);
    g_dry_test = 1;
    ext_nav_reset_state();

    char resp[32768];
    uint32_t ip = htonl(0x0AAEBD69u);

    /* 1. keys_zoom 与 hide_offroad 开关读写 + /api/status + /api/diag 同步 */
    const char *req_kz =
        "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\n"
        "X-Pin: 123456\r\nX-Requested-With: touareg-webui\r\n"
        "Content-Length: 20\r\n\r\nname=keys_zoom&val=1";
    run_http_req(req_kz, strlen(req_kz), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(dir_file_exists(cl_dir, "keys_zoom") == 1);

    const char *req_ho =
        "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\n"
        "X-Pin: 123456\r\nX-Requested-With: touareg-webui\r\n"
        "Content-Length: 23\r\n\r\nname=hide_offroad&val=1";
    run_http_req(req_ho, strlen(req_ho), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(dir_file_exists(cl_dir, "hide_offroad") == 1);

    const char *req_st =
        "GET /api/status HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n\r\n";
    run_http_req(req_st, strlen(req_st), ip, resp, sizeof(resp));
    assert(strstr(resp, "\"keys_zoom\":1") != NULL);
    assert(strstr(resp, "\"hide_offroad\":1") != NULL);

    /* 2. POST /api/nav/push: 缺安全头 403、行车 spd=60 km/h 显式豁免、写入 @ext_nav + slots + lanes */
    write_pin_file(dash_path, "n=2 spd=60.0\n");
    const char *nav_body =
        "{\"session_active\":true,\"route_state\":1,\"source_supports_rg\":1,"
        "\"source_name\":\"AmapPhone\",\"dist_to_maneuver\":120,\"distance_remaining\":3500,"
        "\"time_remaining\":420,\"current_slot\":0,"
        "\"slots\":[{\"type\":1,\"road\":\"测试大道\",\"driving_side\":0,\"junction_type\":0,\"exit_angle\":0}],"
        "\"lane_active\":true,\"lanes\":[{\"pos\":0,\"dir\":1000,\"status\":2,\"angles\":\"0,-90\"}]}";
    char req_nav[2048];
    int rn = snprintf(req_nav, sizeof(req_nav),
        "POST /api/nav/push HTTP/1.1\r\nHost: 10.174.189.1:8080\r\n"
        "X-Pin: 123456\r\nContent-Type: application/json\r\nContent-Length: %zu\r\n\r\n%s",
        strlen(nav_body), nav_body);
    run_http_req(req_nav, (size_t)rn, ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);

    rn = snprintf(req_nav, sizeof(req_nav),
        "POST /api/nav/push HTTP/1.1\r\nHost: 10.174.189.1:8080\r\n"
        "X-Pin: 123456\r\nX-Requested-With: touareg-webui\r\n"
        "Content-Type: application/json\r\nContent-Length: %zu\r\n\r\n%s",
        strlen(nav_body), nav_body);
    run_http_req(req_nav, (size_t)rn, ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && strstr(resp, "\"active\":true") != NULL);

    char fbuf[4096];
    FILE *fp = fopen(cp_path, "rb");
    assert(fp != NULL);
    size_t fl = fread(fbuf, 1, sizeof(fbuf) - 1, fp);
    fclose(fp);
    fbuf[fl] = '\0';
    assert(strncmp(fbuf, "@ext_nav\n", 9) == 0);
    assert(strstr(fbuf, "slot_0_road:s:测试大道\n") != NULL);
    assert(strstr(fbuf, "lane_0_dir:n:0\n") != NULL); /* dir=1000 自动回退 angles[0]=0 */

    /* 3. 看门狗超时清屏 */
    assert(ext_nav_watchdog_tick(g_ext_nav_last_ms + 250ULL) == 1);
    fp = fopen(cp_path, "rb");
    assert(fp != NULL);
    fl = fread(fbuf, 1, sizeof(fbuf) - 1, fp);
    fclose(fp);
    fbuf[fl] = '\0';
    assert(strstr(fbuf, "@watchdog_clear\n") != NULL && strstr(fbuf, "session_active:b:false\n") != NULL);

    /* 4. 原生 CarPlay 导航活跃时返回 409 让权且不覆写文件 */
    write_pin_file(cp_path, "@cluster_cp\nsession_active:b:true\nroute_state:n:1\nsource_supports_rg:n:1\nsource_name:s:高德地图\ncurrent_slot:n:0\n");
    run_http_req(req_nav, (size_t)rn, ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 409") != NULL && strstr(resp, "\"owner\":\"carplay\"") != NULL);

    /* 5. 原车自带导航活跃时返回 409 oem_nav 让权 */
    write_pin_file(oem_path, "1\n");
    run_http_req(req_nav, (size_t)rn, ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 409") != NULL && strstr(resp, "\"owner\":\"oem_nav\"") != NULL);

    ext_nav_reset_state();
    unsetenv("NETD_NAV_WATCHDOG_MS");
    unsetenv("NETD_OEM_NAV_PATH");
    unsetenv("NETD_CLUSTER_CP_STATE_PATH");
    unsetenv("NETD_DASH_STATE_PATH");
    unsetenv("NETD_CLUSTER_DIR");
    unsetenv("NETD_PIN_FILE");
    char rmcmd[320];
    snprintf(rmcmd, sizeof(rmcmd), "rm -rf %s", tmpdir);
    if (system(rmcmd) != 0) {}
}

typedef struct {
    const char *req_path;
    const char *res_path;
} bc2_mock_args_t;

static void *bc2_mock_responder(void *arg) {
    bc2_mock_args_t *a = (bc2_mock_args_t *)arg;
    for (int i = 0; i < 60; i++) {
        FILE *f = fopen(a->req_path, "r");
        if (f) {
            char tok[64];
            size_t n = fread(tok, 1, sizeof(tok) - 1, f);
            fclose(f);
            tok[n] = '\0';
            char *nl = strchr(tok, '\n');
            if (nl) *nl = '\0';
            unlink(a->req_path);
            char out[128];
            snprintf(out, sizeof(out), "%s|1|OK_BC2_VAL2\n", tok);
            write_pin_file(a->res_path, out);
            return NULL;
        }
        usleep(10000);
    }
    return NULL;
}

static void test_bc2_maintenance_status_and_reset(void) {
    char tmpdir[] = "/tmp/netd_bc2_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    char pin_path[256], cl_dir[256], dash_path[256], req_path[256], res_path[256];
    snprintf(pin_path, sizeof(pin_path), "%s/web.pin", tmpdir);
    snprintf(cl_dir, sizeof(cl_dir), "%s/cluster", tmpdir);
    snprintf(dash_path, sizeof(dash_path), "%s/dash.state", tmpdir);
    snprintf(req_path, sizeof(req_path), "%s/bc2.req", tmpdir);
    snprintf(res_path, sizeof(res_path), "%s/bc2.res", tmpdir);
    mkdir(cl_dir, 0755);
    write_pin_file(pin_path, "123456\n");
    write_pin_file(dash_path, "n=1 spd=0.0 ld=3580.5 lt=3450 ls=62.3 cl=9.4 clu=0\n");

    setenv("NETD_PIN_FILE", pin_path, 1);
    setenv("NETD_CLUSTER_DIR", cl_dir, 1);
    setenv("NETD_DASH_STATE_PATH", dash_path, 1);
    setenv("NETD_BC2_RESET_REQ_PATH", req_path, 1);
    setenv("NETD_BC2_RESET_RES_PATH", res_path, 1);
    setenv("NETD_BC2_RESET_TIMEOUT_MS", "150", 1);

    uint32_t ip = ntohl(inet_addr("10.174.189.2"));
    char resp[16384];

    /* 1. GET /api/status exposes BC2 long-term telemetry */
    const char *req_st = "GET /api/status HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n\r\n";
    run_http_req(req_st, strlen(req_st), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(strstr(resp, "\"bc2\":{\"dist\":3580.5,\"min\":3450,\"spd\":62.3,\"cons\":9.4,\"cu\":0}") != NULL);

    /* 2. Missing confirm=1 rejected with 400 */
    const char *req_nocfm =
        "POST /api/action HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 13\r\n\r\nact=reset_bc2";
    run_http_req(req_nocfm, strlen(req_nocfm), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 400") != NULL);

    /* 3. Moving vehicle (spd=25.0) blocked with 403 */
    write_pin_file(dash_path, "n=2 spd=25.0 ld=3580.5 lt=3450\n");
    const char *req_ok =
        "POST /api/action HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 23\r\n\r\nact=reset_bc2&confirm=1";
    run_http_req(req_ok, strlen(req_ok), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);

    /* 4. Parked + timeout returns 503 and cleans up stale req_path */
    write_pin_file(dash_path, "n=3 spd=0.0 ld=3580.5 lt=3450\n");
    run_http_req(req_ok, strlen(req_ok), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 503") != NULL);
    assert(!file_exists(req_path));

    /* 5. Parked + Dash responder succeeds with 200 and cleans res_path */
    setenv("NETD_BC2_RESET_TIMEOUT_MS", "1000", 1);
    bc2_mock_args_t ma = { req_path, res_path };
    pthread_t th;
    assert(pthread_create(&th, NULL, bc2_mock_responder, &ma) == 0);
    run_http_req(req_ok, strlen(req_ok), ip, resp, sizeof(resp));
    pthread_join(th, NULL);
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && strstr(resp, "\"ok\":true") != NULL && strstr(resp, "OK_BC2_VAL2") != NULL);
    assert(!file_exists(res_path));

    unsetenv("NETD_BC2_RESET_TIMEOUT_MS");
    unsetenv("NETD_BC2_RESET_RES_PATH");
    unsetenv("NETD_BC2_RESET_REQ_PATH");
    unsetenv("NETD_DASH_STATE_PATH");
    unsetenv("NETD_CLUSTER_DIR");
    unsetenv("NETD_PIN_FILE");
    char rmcmd[320];
    snprintf(rmcmd, sizeof(rmcmd), "rm -rf %s", tmpdir);
    if (system(rmcmd) != 0) {}
}

static void test_carlife_mirror_toggle_and_crop(void) {
    char tmpdir[] = "/tmp/netd_clife_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    char pin_path[256], cl_dir[256], clife_dir[256], dash_path[256], probe_so[320];
    snprintf(pin_path, sizeof(pin_path), "%s/web.pin", tmpdir);
    snprintf(cl_dir, sizeof(cl_dir), "%s/cluster", tmpdir);
    snprintf(clife_dir, sizeof(clife_dir), "%s/carlife_mod", tmpdir);
    snprintf(dash_path, sizeof(dash_path), "%s/dash.state", tmpdir);
    snprintf(probe_so, sizeof(probe_so), "%s/carlife_probe.so", clife_dir);
    mkdir(cl_dir, 0755);
    mkdir(clife_dir, 0755);
    write_pin_file(pin_path, "123456\n");
    write_pin_file(dash_path, "n=1 spd=0.0\n");
    write_pin_file(probe_so, "ELF");

    setenv("NETD_PIN_FILE", pin_path, 1);
    setenv("NETD_CLUSTER_DIR", cl_dir, 1);
    setenv("NETD_CARLIFE_DIR", clife_dir, 1);
    setenv("NETD_DASH_STATE_PATH", dash_path, 1);

    uint32_t ip = ntohl(inet_addr("10.174.189.2"));
    char resp[16384];
    const char *req_st = "GET /api/status HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n\r\n";
    run_http_req(req_st, strlen(req_st), ip, resp, sizeof(resp));
    assert(strstr(resp, "\"has_carlife_mod\":1") != NULL);
    assert(strstr(resp, "\"carlife\":{\"mirror_on\":0,\"mirror_crop\":\"center\"") != NULL);

    /* Toggle ON */
    const char *req_on =
        "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 25\r\n\r\nname=carlife_mirror&val=1";
    run_http_req(req_on, strlen(req_on), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && dir_file_exists(clife_dir, "mirror_on"));

    /* Valid crop preset */
    const char *req_crop =
        "POST /api/carlife HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 23\r\n\r\nmirror_crop=center_wide";
    run_http_req(req_crop, strlen(req_crop), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);

    /* Invalid crop preset rejected with 400 */
    const char *req_bad =
        "POST /api/carlife HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 18\r\n\r\nmirror_crop=../bad";
    run_http_req(req_bad, strlen(req_bad), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 400") != NULL);

    run_http_req(req_st, strlen(req_st), ip, resp, sizeof(resp));
    assert(strstr(resp, "\"carlife\":{\"mirror_on\":1,\"mirror_crop\":\"center_wide\"") != NULL);

    /* Toggle OFF */
    const char *req_off =
        "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 25\r\n\r\nname=carlife_mirror&val=0";
    run_http_req(req_off, strlen(req_off), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !dir_file_exists(clife_dir, "mirror_on"));

    unsetenv("NETD_DASH_STATE_PATH");
    unsetenv("NETD_CARLIFE_DIR");
    unsetenv("NETD_CLUSTER_DIR");
    unsetenv("NETD_PIN_FILE");
    char rmcmd[320];
    snprintf(rmcmd, sizeof(rmcmd), "rm -rf %s", tmpdir);
    if (system(rmcmd) != 0) {}
}

static void test_v2544_switches(void) {
    char tmpdir[] = "/tmp/touareg_netd_v2544_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    char cl_dir[160], pf_dir[160], pin_path[160], dash_path[160];
    char log_dir[160];
    snprintf(cl_dir, sizeof(cl_dir), "%s/cluster", tmpdir);
    snprintf(pf_dir, sizeof(pf_dir), "%s/pf", tmpdir);
    snprintf(log_dir, sizeof(log_dir), "%s/logs", tmpdir);
    snprintf(pin_path, sizeof(pin_path), "%s/web.pin", tmpdir);
    snprintf(dash_path, sizeof(dash_path), "%s/dash.state", tmpdir);
    assert(mkdir(cl_dir, 0700) == 0 && mkdir(pf_dir, 0700) == 0 && mkdir(log_dir, 0700) == 0);
    write_pin_file(pin_path, "123456\n");
    write_pin_file(dash_path, "n=1 spd=0.0\n");

    setenv("NETD_PIN_FILE", pin_path, 1);
    setenv("NETD_CLUSTER_DIR", cl_dir, 1);
    setenv("NETD_POPUP_FILTER_DIR", pf_dir, 1);
    setenv("NETD_DASH_STATE_PATH", dash_path, 1);
    setenv("NETD_SYS_LOG_DIR", log_dir, 1);

    char resp[32768];
    uint32_t ip = htonl(0x0AAEBD69u);

    /* 1. 实验开关 win58_only / dash_overlay_opt / flash_ab / flash_low 均已移除：一律拒绝且不落文件 */
    static const char *const removed_toggles[] = {
        "win58_only", "dash_overlay_opt", "flash_ab", "flash_low", NULL
    };
    for (int i = 0; removed_toggles[i]; i++) {
        char body[64], req_rm[512];
        int bl = snprintf(body, sizeof(body), "name=%s&val=1", removed_toggles[i]);
        snprintf(req_rm, sizeof(req_rm),
                 "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n"
                 "X-Requested-With: touareg-webui\r\nContent-Length: %d\r\n\r\n%s",
                 bl, body);
        run_http_req(req_rm, strlen(req_rm), ip, resp, sizeof(resp));
        assert(strstr(resp, "HTTP/1.1 400") != NULL && dir_file_exists(cl_dir, removed_toggles[i]) == 0);
    }

    /* 2. 「刚闪了」标记接口已移除 */
    const char *req_mk =
        "POST /api/action HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 14\r\n\r\nact=flash_mark";
    write_pin_file(dash_path, "n=3 spd=0.0\n");
    run_http_req(req_mk, strlen(req_mk), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 400") != NULL);

    /* 3. /api/status 与 /api/diag 均不含已移除实验开关 */
    const char *req_st =
        "GET /api/status HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n\r\n";
    run_http_req(req_st, strlen(req_st), ip, resp, sizeof(resp));
    assert(strstr(resp, "win58_only") == NULL && strstr(resp, "dash_overlay_opt") == NULL &&
           strstr(resp, "flash_low") == NULL && strstr(resp, "flash_ab") == NULL);

    const char *req_diag =
        "GET /api/diag HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n\r\n";
    run_http_req(req_diag, strlen(req_diag), ip, resp, sizeof(resp));
    assert(strstr(resp, "dash_overlay_opt") == NULL && strstr(resp, "flash_low") == NULL &&
           strstr(resp, "flash_ab") == NULL && strstr(resp, "cl_flash_marks") == NULL);

    unsetenv("NETD_SYS_LOG_DIR");
    unsetenv("NETD_DASH_STATE_PATH");
    unsetenv("NETD_POPUP_FILTER_DIR");
    unsetenv("NETD_CLUSTER_DIR");
    unsetenv("NETD_PIN_FILE");
    char rmcmd[320];
    snprintf(rmcmd, sizeof(rmcmd), "rm -rf %s", tmpdir);
    if (system(rmcmd) != 0) {}
    puts("  [PASS] v25.4.4 removed experimental switches (win58_only/flash_mark/dash_overlay_opt/flash_ab/flash_low)");
}

typedef struct {
    const char *path;
    const char *payload;
    unsigned    delay_us;
} delayed_writer_arg_t;

static void *delayed_theme_status_writer(void *arg) {
    delayed_writer_arg_t *a = (delayed_writer_arg_t *)arg;
    usleep(a->delay_us);
    int fd = open(a->path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        if (write(fd, a->payload, strlen(a->payload)) < 0) {}
        close(fd);
    }
    return NULL;
}

static void test_v2544_reliability_fixes(void) {
    char tmpdir[] = "/tmp/touareg_netd_rel_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    char cl_dir[160], clife_dir[160], pin_path[160], dash_path[160];
    char theme_st[160], live_js[160], live_seq[160], cp_state[160];
    snprintf(cl_dir, sizeof(cl_dir), "%s/cluster", tmpdir);
    snprintf(clife_dir, sizeof(clife_dir), "%s/carlife", tmpdir);
    snprintf(pin_path, sizeof(pin_path), "%s/web.pin", tmpdir);
    snprintf(dash_path, sizeof(dash_path), "%s/dash.state", tmpdir);
    snprintf(theme_st, sizeof(theme_st), "%s/theme_status.json", tmpdir);
    snprintf(live_js, sizeof(live_js), "%s/theme_live.js", tmpdir);
    snprintf(live_seq, sizeof(live_seq), "%s/v23_theme_live_seq", tmpdir);
    snprintf(cp_state, sizeof(cp_state), "%s/cluster_cp.state", tmpdir);
    assert(mkdir(cl_dir, 0700) == 0 && mkdir(clife_dir, 0700) == 0);
    write_pin_file(pin_path, "123456\n");
    write_pin_file(dash_path, "n=1 spd=0.0\n");

    setenv("NETD_PIN_FILE", pin_path, 1);
    setenv("NETD_CLUSTER_DIR", cl_dir, 1);
    setenv("NETD_CARLIFE_DIR", clife_dir, 1);
    setenv("NETD_DASH_STATE_PATH", dash_path, 1);
    setenv("NETD_THEME_STATUS_PATH", theme_st, 1);
    setenv("NETD_THEME_LIVE_PATH", live_js, 1);
    setenv("NETD_THEME_LIVE_SEQ_PATH", live_seq, 1);
    setenv("NETD_CLUSTER_CP_STATE_PATH", cp_state, 1);

    char resp[32768];
    uint32_t ip = htonl(0x0AAEBD6Bu);

    /* 1) /api/theme/status: ENOENT -> v22_classic default; 0-byte & torn JSON -> 503; O_TRUNC race -> retries and returns 200 */
    const char *req_ts = "GET /api/theme/status HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n\r\n";
    run_http_req(req_ts, strlen(req_ts), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && strstr(resp, "\"mode\":\"v22_classic\"") != NULL);

    /* 0-byte empty file stays empty across 3 retries -> 503 (never empty 200) */
    write_pin_file(theme_st, "");
    run_http_req(req_ts, strlen(req_ts), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 503") != NULL);

    /* Half-written torn JSON (missing closing brace) -> 503 */
    write_pin_file(theme_st, "{\"ok\":true,\"load_id\":\"9-2\",\"themes\":[{\"id\":\"a\"}]");
    run_http_req(req_ts, strlen(req_ts), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 503") != NULL);

    /* O_TRUNC window recovery: starts 0 bytes, writer finishes 25ms later -> retry succeeds with 200 */
    write_pin_file(theme_st, "");
    delayed_writer_arg_t dw = {
        theme_st,
        "{\"ok\":true,\"mode\":\"v23_gles60\",\"load_id\":\"9-3\",\"source\":\"live_ram\",\"theme_name\":\"T\"}\n",
        25000u
    };
    pthread_t th;
    assert(pthread_create(&th, NULL, delayed_theme_status_writer, &dw) == 0);
    run_http_req(req_ts, strlen(req_ts), ip, resp, sizeof(resp));
    assert(pthread_join(th, NULL) == 0);
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && strstr(resp, "\"load_id\":\"9-3\"") != NULL);

    /* 2) s_theme_live_seq non-colliding seed (> 1024, strictly monotonic across uploads) */
    const char *theme_code = "const THEME={name:'t'};function render(){}";
    char req_live[512];
    snprintf(req_live, sizeof(req_live),
             "POST /api/theme/live HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n"
             "X-Requested-With: touareg-webui\r\nContent-Length: %u\r\n\r\n%s",
             (unsigned)strlen(theme_code), theme_code);
    run_http_req(req_live, strlen(req_live), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    unsigned long long seq1 = 0, seq2 = 0;
    FILE *sf = fopen(live_seq, "r");
    assert(sf != NULL && fscanf(sf, "%llu", &seq1) == 1);
    fclose(sf);
    assert(seq1 > 1024ULL);

    run_http_req(req_live, strlen(req_live), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    sf = fopen(live_seq, "r");
    assert(sf != NULL && fscanf(sf, "%llu", &seq2) == 1);
    fclose(sf);
    assert(seq2 == seq1 + 1ULL);

    /* 3) POST /api/carlife mirror_crop uses atomic .new + fsync + rename (no leftover .new, fresh inode) */
    const char *req_c1 =
        "POST /api/carlife HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 16\r\n\r\nmirror_crop=wide";
    run_http_req(req_c1, strlen(req_c1), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    char crop_path[200], crop_new[220];
    snprintf(crop_path, sizeof(crop_path), "%s/mirror_crop", clife_dir);
    snprintf(crop_new, sizeof(crop_new), "%s/mirror_crop.new", clife_dir);
    struct stat st1, st2;
    assert(stat(crop_path, &st1) == 0 && !file_exists(crop_new));
    /* Hold an open fd to old inode so rename() MUST allocate a distinct inode */
    int keep_fd = open(crop_path, O_RDONLY);
    assert(keep_fd >= 0);
    const char *req_c2 =
        "POST /api/carlife HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 16\r\n\r\nmirror_crop=full";
    run_http_req(req_c2, strlen(req_c2), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(stat(crop_path, &st2) == 0 && st2.st_ino != st1.st_ino && !file_exists(crop_new));
    close(keep_fd);

    /* 4) ext_nav_clear_on_shutdown() cleanly clears active @ext_nav on daemon exit, without overwriting native nav */
    const char *nav_body =
        "{\"session_active\":true,\"route_state\":1,\"source_supports_rg\":1,"
        "\"source_name\":\"AmapPhone\",\"dist_to_maneuver\":300,\"distance_remaining\":1200,"
        "\"time_remaining\":180,\"current_slot\":0,"
        "\"slots\":[{\"type\":1,\"road\":\"测试路\",\"driving_side\":0,\"junction_type\":0,\"exit_angle\":0}]}";
    char req_nav[1024];
    snprintf(req_nav, sizeof(req_nav),
             "POST /api/nav/push HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 123456\r\n"
             "X-Requested-With: touareg-webui\r\nContent-Type: application/json\r\nContent-Length: %u\r\n\r\n%s",
             (unsigned)strlen(nav_body), nav_body);
    run_http_req(req_nav, strlen(req_nav), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && g_ext_nav_active == 1);
    assert(file_starts_with_ext_nav(cp_state) == 1);
    ext_nav_clear_on_shutdown();
    assert(g_ext_nav_active == 0);
    FILE *cf = fopen(cp_state, "r");
    assert(cf != NULL);
    char cbuf[512];
    size_t cn = fread(cbuf, 1, sizeof(cbuf) - 1, cf);
    fclose(cf);
    cbuf[cn] = '\0';
    assert(strstr(cbuf, "session_active:b:false") != NULL);

    /* If native CarPlay overwrote cluster_cp.state before shutdown, ext_nav_clear_on_shutdown() must leave it untouched */
    write_pin_file(cp_state, "@carplay_native\nsession_active:b:true\n");
    g_ext_nav_active = 1;
    ext_nav_clear_on_shutdown();
    assert(g_ext_nav_active == 0);
    cf = fopen(cp_state, "r");
    assert(cf != NULL);
    cn = fread(cbuf, 1, sizeof(cbuf) - 1, cf);
    fclose(cf);
    cbuf[cn] = '\0';
    assert(strncmp(cbuf, "@carplay_native\n", 16) == 0);

    unsetenv("NETD_CLUSTER_CP_STATE_PATH");
    unsetenv("NETD_THEME_LIVE_SEQ_PATH");
    unsetenv("NETD_THEME_LIVE_PATH");
    unsetenv("NETD_THEME_STATUS_PATH");
    unsetenv("NETD_DASH_STATE_PATH");
    unsetenv("NETD_CARLIFE_DIR");
    unsetenv("NETD_CLUSTER_DIR");
    unsetenv("NETD_PIN_FILE");
    char rmcmd[320];
    snprintf(rmcmd, sizeof(rmcmd), "rm -rf %s", tmpdir);
    if (system(rmcmd) != 0) {}
    puts("  [PASS] v25.4.4 reliability fixes (theme_status O_TRUNC retry + live_seq seed + atomic mirror_crop + ext_nav shutdown)");
}

static void test_v2544_diag_sanitizer_and_cleared_flag(void) {
    char out[512];
    /* 1) Empty nav keys stay empty instead of misleading [REDACTED]; non-empty ones stay redacted */
    diag_sanitize_line("destination:s:\n", out, sizeof(out));
    assert(strcmp(out, "destination:s:\n") == 0);
    diag_sanitize_line("current_road:s:   \n", out, sizeof(out));
    assert(strcmp(out, "current_road:s:   \n") == 0);
    diag_sanitize_line("slot_0_road:s:\n", out, sizeof(out));
    assert(strcmp(out, "slot_0_road:s:\n") == 0);
    diag_sanitize_line("destination:s:人民广场\n", out, sizeof(out));
    assert(strcmp(out, "destination:s:[REDACTED]\n") == 0);
    diag_sanitize_line("slot_1_road:s:长安街\n", out, sizeof(out));
    assert(strcmp(out, "slot_1_road:s:[REDACTED]\n") == 0);

    /* 2) Wired CarPlay hex payload redaction (keep patched/skipped summary lines untouched) */
    diag_sanitize_line("[12.3] in_payload (first-seen) seq=42 40 40 00 90 52 01 aa bb\n", out, sizeof(out));
    assert(strstr(out, "in_payload (first-seen) [REDACTED] seq=42") != NULL && strstr(out, "aa bb") == NULL);
    diag_sanitize_line("[12.4] IDENTIFY(cinemo) orig (200 bytes): 40 40 00 03 11 22 33\n", out, sizeof(out));
    assert(strcmp(out, "IDENTIFY(cinemo) orig [REDACTED]\n") == 0);
    diag_sanitize_line("[12.5] IdentificationRejected (12 bytes): 40 40 ff 00\n", out, sizeof(out));
    assert(strcmp(out, "IdentificationRejected [REDACTED]\n") == 0);
    diag_sanitize_line("[12.6] IDENTIFY(cinemo) patched 200 -> 212 bytes (comp=0x0001)\n", out, sizeof(out));
    assert(strstr(out, "patched 200 -> 212") != NULL);

    /* 3) sloginfo / AirPlay / HomeKit / mDNS / IPv6 / colonless MAC leaks */
    diag_sanitize_line("Device (\"张三的iPhone 16 Pro\") connected!\n", out, sizeof(out));
    assert(strcmp(out, "Device (\"[REDACTED]\") connected!\n") == 0);
    diag_sanitize_line("connecting to iPhone: AlicePhone, iface=bcm0\n", out, sizeof(out));
    assert(strstr(out, "AlicePhone") == NULL && strstr(out, "iface=bcm0") != NULL);
    diag_sanitize_line("Bonjour name='John's iPhone' uniqueID='ABCD1234EFGH' addr='172.20.10.2' sessionUUID=12345678-1234-5678-9abc-def012345678\n", out, sizeof(out));
    assert(strstr(out, "John") == NULL && strstr(out, "iPhone") == NULL && strstr(out, "ABCD1234EFGH") == NULL &&
           strstr(out, "172.20.10.2") == NULL && strstr(out, "12345678-1234") == NULL);
    assert(strstr(out, "name='[REDACTED]'") != NULL && strstr(out, "uniqueID='[REDACTED]'") != NULL &&
           strstr(out, "addr='[REDACTED]'") != NULL && strstr(out, "sessionUUID=[REDACTED]") != NULL);
    diag_sanitize_line("fault addr=0xdeadbeef ok\n", out, sizeof(out));
    assert(strcmp(out, "fault addr=0xdeadbeef ok\n") == 0);
    diag_sanitize_line("[PAIR-VERIFY] Session UPGRADED for 11223344-5566-7788-99aa-bbccddeeff00\n", out, sizeof(out));
    assert(strcmp(out, "[PAIR-VERIFY] Session UPGRADED for [REDACTED]\n") == 0);
    diag_sanitize_line("[MDNS] Ready port=7100 sh=AbCdEf12== id=aa:bb:cc:dd:ee:ff\n", out, sizeof(out));
    assert(strstr(out, "AbCdEf12==") == NULL && strstr(out, "sh=[REDACTED]") != NULL &&
           strstr(out, "aa:bb:cc:dd:ee:ff") == NULL);
    /* dash.state sh= MUST NOT be touched */
    diag_sanitize_line("n=123 spd=0.0 sh=2 gm=1\n", out, sizeof(out));
    assert(strcmp(out, "n=123 spd=0.0 sh=2 gm=1\n") == 0);
    /* *.local hostnames redacted while preserving touareg.local, bare _svc._tcp.local., and DNS-SD service suffix */
    diag_sanitize_line("resolved to: Alice's-iPhone._carplay-ctrl._tcp.local. via touareg.local svc _hap._tcp.local.\n", out, sizeof(out));
    assert(strstr(out, "Alice") == NULL && strstr(out, "[REDACTED]._carplay-ctrl._tcp.local.") != NULL &&
           strstr(out, "via touareg.local") != NULL && strstr(out, "svc _hap._tcp.local.") != NULL);
    diag_sanitize_line("peer host MyCarPhone.local. ok\n", out, sizeof(out));
    assert(strcmp(out, "peer host [REDACTED].local. ok\n") == 0);
    /* IPv6 link-local fe80:: redacted while preserving %iface */
    diag_sanitize_line("bind fe80::1a2b:3c4d:5e6f:7890%carplay0 ok\n", out, sizeof(out));
    assert(strcmp(out, "bind fe80::[REDACTED]%carplay0 ok\n") == 0);
    /* Colonless MACs (unquoted and quoted) redacted */
    diag_sanitize_line("BTmacAddress=A1B2C3D4E5F6 usbdnet_mac=001122334455 mac=deadbeefcafe mac='112233445566' ok\n", out, sizeof(out));
    assert(strstr(out, "A1B2C3D4E5F6") == NULL && strstr(out, "001122334455") == NULL &&
           strstr(out, "deadbeefcafe") == NULL && strstr(out, "112233445566") == NULL &&
           strstr(out, "mac='[REDACTED]'") != NULL && strstr(out, " ok\n") != NULL);

    /* 4) /api/diag header exposes cleared_await_reboot=1 when cleared flag exists */
    char tmpdir[] = "/tmp/test_netd_v2544_san_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    char pin_path[256], cl_dir[256], pf_dir[256], ds_path[256], log_dir[256], sm_clr[256];
    snprintf(pin_path, sizeof(pin_path), "%s/web.pin", tmpdir);
    snprintf(cl_dir, sizeof(cl_dir), "%s/cluster", tmpdir);
    snprintf(pf_dir, sizeof(pf_dir), "%s/pf", tmpdir);
    snprintf(ds_path, sizeof(ds_path), "%s/dash.state", tmpdir);
    snprintf(log_dir, sizeof(log_dir), "%s/logs", tmpdir);
    snprintf(sm_clr, sizeof(sm_clr), "%s/vw_safe_mode_cleared", tmpdir);
    assert(mkdir(cl_dir, 0755) == 0 && mkdir(pf_dir, 0755) == 0 && mkdir(log_dir, 0755) == 0);
    write_pin_file(pin_path, "654321\n");
    write_pin_file(ds_path, "n=1 spd=0.0\n");
    write_pin_file(sm_clr, "1\n");
    setenv("NETD_PIN_FILE", pin_path, 1);
    setenv("NETD_CLUSTER_DIR", cl_dir, 1);
    setenv("NETD_POPUP_FILTER_DIR", pf_dir, 1);
    setenv("NETD_DASH_STATE_PATH", ds_path, 1);
    setenv("NETD_SYS_LOG_DIR", log_dir, 1);
    setenv("NETD_SAFE_CLEARED_PATH", sm_clr, 1);
    setenv("NETD_SLOGINFO_CMD", "/nonexistent/sloginfo", 1);
    char resp[32768];
    uint32_t ip = htonl(0x0aae0002u);
    const char *req = "GET /api/diag HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 654321\r\n\r\n";
    run_http_req(req, strlen(req), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(strstr(resp, "cleared_await_reboot=1") != NULL);
    unsetenv("NETD_SLOGINFO_CMD");
    unsetenv("NETD_SAFE_CLEARED_PATH");
    unsetenv("NETD_SYS_LOG_DIR");
    unsetenv("NETD_DASH_STATE_PATH");
    unsetenv("NETD_POPUP_FILTER_DIR");
    unsetenv("NETD_CLUSTER_DIR");
    unsetenv("NETD_PIN_FILE");
    char rmcmd[320];
    snprintf(rmcmd, sizeof(rmcmd), "rm -rf %s", tmpdir);
    if (system(rmcmd) != 0) {}
    puts("  [PASS] v25.4.4 diag sanitizer hardening + empty nav preservation + cleared_await_reboot");
}

static void test_v2544_homekit_reset(void) {
    char tmpdir[] = "/tmp/test_netd_hk_reset_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);

    char pin_path[256], app_root[256], eso_dir[288], bin_dir[304], cl_dir[320];
    char ds_path[256], hk_dir[256], hk_state[288], hk_tmp[304], hk_bin[320], sm_flag[352];
    snprintf(pin_path, sizeof(pin_path), "%s/web.pin", tmpdir);
    snprintf(app_root, sizeof(app_root), "%s/app", tmpdir);
    snprintf(eso_dir, sizeof(eso_dir), "%s/eso", app_root);
    snprintf(bin_dir, sizeof(bin_dir), "%s/bin", eso_dir);
    snprintf(cl_dir, sizeof(cl_dir), "%s/cluster", tmpdir);
    snprintf(ds_path, sizeof(ds_path), "%s/dash.state", tmpdir);
    snprintf(hk_dir, sizeof(hk_dir), "%s/hk", tmpdir);
    snprintf(hk_state, sizeof(hk_state), "%s/state.dat", hk_dir);
    snprintf(hk_tmp, sizeof(hk_tmp), "%s/state.dat.tmp", hk_dir);
    snprintf(hk_bin, sizeof(hk_bin), "%s/vw_homekit", bin_dir);
    snprintf(sm_flag, sizeof(sm_flag), "%s/safe_mode", cl_dir);
    assert(mkdir(app_root, 0755) == 0 && mkdir(eso_dir, 0755) == 0 &&
           mkdir(bin_dir, 0755) == 0 && mkdir(cl_dir, 0755) == 0 && mkdir(hk_dir, 0755) == 0);
    write_pin_file(pin_path, "246810\n");
    write_pin_file(ds_path, "n=1 spd=0.0\n");

    setenv("NETD_PIN_FILE", pin_path, 1);
    setenv("NETD_APP_ROOT", app_root, 1);
    setenv("NETD_CLUSTER_DIR", cl_dir, 1);
    setenv("NETD_DASH_STATE_PATH", ds_path, 1);
    setenv("NETD_HOMEKIT_STATE_PATH", hk_state, 1);

    char resp[32768];
    uint32_t ip = htonl(0x0aae0002u);
    const char *req_st = "GET /api/status HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 246810\r\n\r\n";

    /* 1) Missing confirm=1 -> 400 */
    const char *req_nocfm =
        "POST /api/action HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 246810\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 17\r\n\r\nact=reset_homekit";
    run_http_req(req_nocfm, strlen(req_nocfm), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 400") != NULL);

    /* 2) No module and no state.dat -> 404, and /api/status reports has_homekit_state:0 */
    run_http_req(req_st, strlen(req_st), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(strstr(resp, "\"has_homekit_state\":0") != NULL);

    const char *req_ok =
        "POST /api/action HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 246810\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 27\r\n\r\nact=reset_homekit&confirm=1";
    run_http_req(req_ok, strlen(req_ok), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 404") != NULL);

    /* 3) Install vw_homekit + state.dat + state.dat.tmp -> moving (10 km/h) MUST reject 403 and keep files */
    write_pin_file(hk_bin, "ELF");
    write_pin_file(hk_state, "PAIR_STATE_BYTES");
    write_pin_file(hk_tmp, "PAIR_TMP_BYTES");
    run_http_req(req_st, strlen(req_st), ip, resp, sizeof(resp));
    assert(strstr(resp, "\"has_homekit_state\":1") != NULL);

    write_pin_file(ds_path, "n=2 spd=10.0\n");
    run_http_req(req_ok, strlen(req_ok), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL);
    assert(file_exists(hk_state) && file_exists(hk_tmp));

    /* 4) Parked (spd=0.0) -> 200 OK and deletes both state.dat and state.dat.tmp */
    write_pin_file(ds_path, "n=3 spd=0.0\n");
    run_http_req(req_ok, strlen(req_ok), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    assert(!file_exists(hk_state) && !file_exists(hk_tmp));
    run_http_req(req_st, strlen(req_st), ip, resp, sizeof(resp));
    assert(strstr(resp, "\"has_homekit_state\":0") != NULL);

    /* 5) Second reset while module still installed is idempotent (200 OK) */
    run_http_req(req_ok, strlen(req_ok), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);

    /* 6) Unknown speed with telemetry expected (cluster mod) -> 403 unless safe_mode + X-Confirm-Parked: 1 */
    char cl_render_stub[352];
    snprintf(cl_render_stub, sizeof(cl_render_stub), "%s/cl_render", cl_dir);
    write_pin_file(cl_render_stub, "ELF");
    write_pin_file(hk_state, "PAIR_STATE_AGAIN");
    unlink(ds_path);
    run_http_req(req_ok, strlen(req_ok), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 403") != NULL && file_exists(hk_state));

    write_pin_file(sm_flag, "1\n");
    const char *req_safe_ok =
        "POST /api/action HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 246810\r\n"
        "X-Requested-With: touareg-webui\r\nX-Confirm-Parked: 1\r\n"
        "Content-Length: 27\r\n\r\nact=reset_homekit&confirm=1";
    run_http_req(req_safe_ok, strlen(req_safe_ok), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL && !file_exists(hk_state));

    /* 7) audio_bap_off toggle in /api/toggle + /api/status (hot off-switch for OEM cluster audio page) */
    write_pin_file(ds_path, "n=4 spd=0.0\n");
    const char *req_ab_on =
        "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 246810\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 24\r\n\r\nname=audio_bap_off&val=1";
    run_http_req(req_ab_on, strlen(req_ab_on), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    run_http_req(req_st, strlen(req_st), ip, resp, sizeof(resp));
    assert(strstr(resp, "\"audio_bap_off\":1") != NULL);
    const char *req_ab_off =
        "POST /api/toggle HTTP/1.1\r\nHost: 10.174.189.1:8080\r\nX-Pin: 246810\r\n"
        "X-Requested-With: touareg-webui\r\nContent-Length: 24\r\n\r\nname=audio_bap_off&val=0";
    run_http_req(req_ab_off, strlen(req_ab_off), ip, resp, sizeof(resp));
    assert(strstr(resp, "HTTP/1.1 200 OK") != NULL);
    run_http_req(req_st, strlen(req_st), ip, resp, sizeof(resp));
    assert(strstr(resp, "\"audio_bap_off\":0") != NULL);

    unsetenv("NETD_HOMEKIT_STATE_PATH");
    unsetenv("NETD_DASH_STATE_PATH");
    unsetenv("NETD_CLUSTER_DIR");
    unsetenv("NETD_APP_ROOT");
    unsetenv("NETD_PIN_FILE");
    char rmcmd[320];
    snprintf(rmcmd, sizeof(rmcmd), "rm -rf %s", tmpdir);
    if (system(rmcmd) != 0) {}
    puts("  [PASS] v25.4.4 reset_homekit (confirm/parked/moving/safe_mode/idempotent + has_homekit_state)");
}

int main(void) {
    test_dns_read_name();
    test_http_security_and_routing();
    test_unified_portal_and_dash_overlay_native();
    test_diag_bundle_head_tail_and_fold();
    test_wpa_ctrl_zero_kill();
    test_safe_mode_and_recovery_locks();
    test_keys_zoom_hide_offroad_and_ext_nav_push();
    test_bc2_maintenance_status_and_reset();
    test_carlife_mirror_toggle_and_crop();
    test_v2544_switches();
    test_v2544_reliability_fixes();
    test_v2544_diag_sanitizer_and_cleared_flag();
    test_v2544_homekit_reset();
    puts("test_netd: ALL PASSED");
    return 0;
}
