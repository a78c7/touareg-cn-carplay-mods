/*
 * tests/test_ota.c — Host unit tests for SHA-256, RFC 8032 Ed25519 signature verification,
 * Ed25519-signed allowlisted OTA installation & rollback, and diagnostic redaction.
 */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "src/touareg_netd/ota_util.h"

static void unhex(const char *h, uint8_t *out, size_t n) {
    for (size_t i = 0; i < n; i++) {
        unsigned v = 0;
        assert(sscanf(h + i * 2, "%2x", &v) == 1);
        out[i] = (uint8_t)v;
    }
}

static void mkdir_p(const char *path) {
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

static void write_file_str(const char *path, const char *data, size_t len) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    assert(fd >= 0);
    assert(write(fd, data, len) == (ssize_t)len);
    close(fd);
}

static void read_file_str(const char *path, char *out, size_t cap) {
    int fd = open(path, O_RDONLY);
    assert(fd >= 0);
    ssize_t n = read(fd, out, cap - 1);
    assert(n >= 0);
    out[n] = '\0';
    close(fd);
}

/* Minimal POSIX ustar builder for unit tests */
static void tar_append_entry(int fd, const char *name, char typeflag, const void *data, size_t len) {
    uint8_t hdr[512];
    memset(hdr, 0, sizeof(hdr));
    snprintf((char *)hdr, 100, "%s", name);
    snprintf((char *)hdr + 100, 8, "%07o", 0644);
    snprintf((char *)hdr + 108, 8, "%07o", 0);
    snprintf((char *)hdr + 116, 8, "%07o", 0);
    snprintf((char *)hdr + 124, 12, "%011lo", (unsigned long)len);
    snprintf((char *)hdr + 136, 12, "%011lo", 1700000000UL);
    memset(hdr + 148, ' ', 8);
    hdr[156] = (uint8_t)typeflag;
    memcpy(hdr + 257, "ustar", 6);
    memcpy(hdr + 263, "00", 2);

    size_t sum = 0;
    for (int i = 0; i < 512; i++) sum += hdr[i];
    snprintf((char *)hdr + 148, 8, "%06lo", (unsigned long)sum);
    hdr[155] = ' ';

    assert(write(fd, hdr, 512) == 512);
    if (len > 0) {
        assert(write(fd, data, len) == (ssize_t)len);
        size_t pad = (512 - (len & 511u)) & 511u;
        if (pad > 0) {
            uint8_t z[512];
            memset(z, 0, pad);
            assert(write(fd, z, pad) == (ssize_t)pad);
        }
    }
}

static void tar_finish(int fd) {
    uint8_t z[1024];
    memset(z, 0, sizeof(z));
    assert(write(fd, z, sizeof(z)) == (ssize_t)sizeof(z));
}

static void test_sha256_and_ed25519_vectors(void) {
    char tmpdir[] = "/tmp/touareg_sha_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    char fpath[256];
    snprintf(fpath, sizeof(fpath), "%s/abc.bin", tmpdir);
    write_file_str(fpath, "abc", 3);
    char hex[65];
    assert(t_sha256_file(fpath, hex) == 0);
    assert(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);
    unlink(fpath);
    rmdir(tmpdir);

    /* RFC 8032 Section 7.1 TEST 1 (empty message) */
    uint8_t pk1[32], sig1[64];
    unhex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", pk1, 32);
    unhex("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
          "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b", sig1, 64);
    assert(t_ed25519_verify(sig1, (const uint8_t *)"", 0, pk1) == 0);
    sig1[10] ^= 0x01;
    assert(t_ed25519_verify(sig1, (const uint8_t *)"", 0, pk1) != 0);

    /* RFC 8032 Section 7.1 TEST 2 (0x72) */
    uint8_t pk2[32], sig2[64], m2[1] = { 0x72 };
    unhex("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c", pk2, 32);
    unhex("92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
          "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00", sig2, 64);
    assert(t_ed25519_verify(sig2, m2, 1, pk2) == 0);
    /* Non-canonical S >= L must be rejected */
    uint8_t bad_s[64];
    memcpy(bad_s, sig2, 64);
    memcpy(bad_s + 32, T_ED_L, 32);
    assert(t_ed25519_verify(bad_s, m2, 1, pk2) != 0);

    /* RFC 8032 Section 7.1 TEST 3 (0xaf, 0x82) */
    uint8_t pk3[32], sig3[64], m3[2] = { 0xaf, 0x82 };
    unhex("fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025", pk3, 32);
    unhex("6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac"
          "18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a", sig3, 64);
    assert(t_ed25519_verify(sig3, m3, 2, pk3) == 0);
}

static void test_diag_sanitize(void) {
    char san[512];
    diag_sanitize_line("psk=\"MySecretPass123\" pin=889900\n", san, sizeof(san));
    assert(strstr(san, "MySecretPass123") == NULL && strstr(san, "889900") == NULL);
    diag_sanitize_line("GET /api/diag?pin=654321 HTTP/1.1\n", san, sizeof(san));
    assert(strstr(san, "654321") == NULL);
    diag_sanitize_line("GET /api/dl?type=log&name=a.log&pin=839201 HTTP/1.1\n", san, sizeof(san));
    assert(strstr(san, "839201") == NULL);
    diag_sanitize_line("X-Pin: 987654\n", san, sizeof(san));
    assert(strstr(san, "987654") == NULL);
    diag_sanitize_line("-----BEGIN OPENSSH PRIVATE KEY-----\n", san, sizeof(san));
    assert(strstr(san, "OPENSSH") == NULL);
    diag_sanitize_line("vin=WVGZZZCRZPD012345\n", san, sizeof(san));
    assert(strstr(san, "WVGZZZCRZPD012345") == NULL);
    diag_sanitize_line("car WVGZZZCRZPD012345 tel 13812345678 ok\n", san, sizeof(san));
    assert(strstr(san, "WVGZZZCRZPD012345") == NULL && strstr(san, "13812345678") == NULL);
    diag_sanitize_line("Dec 09 01:00:00 wpa_supplicant associated ssid=MyHomeWiFi5G ok\n", san, sizeof(san));
    assert(strstr(san, "MyHomeWiFi5G") == NULL);
    diag_sanitize_line("t=1700000000 spd=86.5 rpm=2100\n", san, sizeof(san));
    assert(strcmp(san, "t=1700000000 spd=86.5 rpm=2100\n") == 0);

    /* P1-1 正例：cl_probe.log SessionSetup 的 "name" : "..."、"deviceID" 与 MAC 地址脱敏 */
    diag_sanitize_line("    \"name\" : \"张三的 iPhone\"\n", san, sizeof(san));
    assert(strcmp(san, "    \"name\" : \"[REDACTED]\"\n") == 0);
    diag_sanitize_line("    \"name\" : \"张三的 iPhone\",\n", san, sizeof(san));
    assert(strcmp(san, "    \"name\" : \"[REDACTED]\",\n") == 0);
    diag_sanitize_line("    \"deviceID\" : \"02:00:00:00:03:33\"\n", san, sizeof(san));
    assert(strcmp(san, "    \"deviceID\" : \"[REDACTED]\"\n") == 0);
    diag_sanitize_line("    \"deviceID\":\"AA:BB:CC:DD:EE:FF\",\n", san, sizeof(san));
    assert(strcmp(san, "    \"deviceID\" : \"[REDACTED]\",\n") == 0);
    diag_sanitize_line("    \"macAddress\" : \"00:00:22:44:66:88\"\n", san, sizeof(san));
    assert(strcmp(san, "    \"macAddress\" : \"[REDACTED]\"\n") == 0);
    diag_sanitize_line("    \"macAddress\" : \"1472A1C07100\",\n", san, sizeof(san));
    assert(strcmp(san, "    \"macAddress\" : \"[REDACTED]\",\n") == 0);
    diag_sanitize_line("12:00:01 resumed guidance: next maneuver now \"文景路\" side -1\n", san, sizeof(san));
    assert(strcmp(san, "12:00:01 resumed guidance: next maneuver now \"[REDACTED]\" side -1\n") == 0);
    diag_sanitize_line("resumed guidance: next maneuver now \"A \"B\" Rd\" side 1\n", san, sizeof(san));
    assert(strstr(san, "Rd") == NULL && strstr(san, "[REDACTED]") != NULL);
    diag_sanitize_line("resumed guidance: next maneuver now \"超长被截断的路名\n", san, sizeof(san));
    assert(strcmp(san, "resumed guidance: next maneuver now \"[REDACTED]\"\n") == 0);
    diag_sanitize_line("resumed guidance: next maneuver now \"\" side 0\n", san, sizeof(san));
    assert(strcmp(san, "resumed guidance: next maneuver now \"\" side 0\n") == 0);
    diag_sanitize_line("peer=a1:B2:c3:D4:e5:F6 connected bssid=11:22:33:44:55:66\n", san, sizeof(san));
    assert(strcmp(san, "peer=[REDACTED] connected bssid=[REDACTED]\n") == 0);

    /* P1-1 反例：严禁误伤 theme_status.json 紧凑皮肤名、3 段时间戳及常规十六进制日志 */
    const char *theme_line =
        "{\"ok\":true,\"mode\":\"v23_gles60\",\"theme_name\":\"双表巡航 · 地图中置\","
        "\"themes\":[{\"id\":\"twin_gauge_map\",\"name\":\"双表巡航 · 地图中置\"}]}\n";
    diag_sanitize_line(theme_line, san, sizeof(san));
    assert(strcmp(san, theme_line) == 0);
    diag_sanitize_line("    \"name\":\"双表巡航 · 地图中置\",\n", san, sizeof(san));
    assert(strcmp(san, "    \"name\":\"双表巡航 · 地图中置\",\n") == 0);

    const char *ts_line = "[00:01:53] sendToSession[259]: sid=1 msgid=0x5201 (RG_Update)\n";
    diag_sanitize_line(ts_line, san, sizeof(san));
    assert(strcmp(san, ts_line) == 0);

    const char *hex_line = "    in_payload (RG) (144 bytes): 40 40 00 90 52 01 00 06 00 00\n";
    diag_sanitize_line(hex_line, san, sizeof(san));
    assert(strstr(san, "in_payload (RG) [REDACTED]") && !strstr(san, "40 40"));
    const char *sensitive[] = {"position \"Alice\"", "turnTo street=\"Alice\"", "NaviNextTurn road='Alice'",
                               "VOICE reply=Alice", "VOICE [local] q=Alice", "slot_12_exit_info:s:Alice",
                               "777 mediabridge: track [carplay] title=Alice in Wonderland artist=Alice dur=123",
                               "mediabridge: track [usb] Alice", "title=Alice", "ARTIST=Alice", "album=Alice", "song='Alice'",
                               "mediabridge: cover [carplay] path=/ramdisks/Alice.jpg cseq=2",
                               "mediabridge: flushed (udp, active=1 cover=/ramdisks/Alice.jpg)",
                               "mediabridge: wired carplay session token changed (Alice) -> cleared cache"};
    const char *media_event="mediabridge: track changed [carplay] count=3\n";
    diag_sanitize_line(media_event,san,sizeof(san));
    assert(!strcmp(san,media_event));
    for (size_t i=0;i<sizeof(sensitive)/sizeof(*sensitive);++i) {
        diag_sanitize_line(sensitive[i],san,sizeof(san));
        assert(!strstr(san,"Alice"));
    }
    for (int slot=0;slot<6;slot++) {
        char line[100];
        snprintf(line,sizeof(line),"slot_%d_road:s:测试街\n",slot);
        diag_sanitize_line(line,san,sizeof(san));
        assert(!strstr(san,"测试街") && strstr(san,"[REDACTED]"));
    }

    /* 7 段冒号序列及超长首尾段不得误判为 6 段 MAC */
    const char *non_mac = "ext=aa:bb:cc:dd:ee:ff:00 bad1=012:34:56:78:9a:bc bad2=11:22:33:44:55:667\n";
    diag_sanitize_line(non_mac, san, sizeof(san));
    assert(strcmp(san, non_mac) == 0);

    /* Bonjour .local with spaces & parens (preserve preceding log labels, touareg.local, bare _svc._tcp.local.) */
    diag_sanitize_line("resolved to: Zhang San's iPhone._carplay-ctrl._tcp.local. via touareg.local svc _hap._tcp.local.\n", san, sizeof(san));
    assert(strcmp(san, "resolved to: [REDACTED]._carplay-ctrl._tcp.local. via touareg.local svc _hap._tcp.local.\n") == 0);
    diag_sanitize_line("Zhang San's iPhone._carplay-ctrl._tcp.local.\n", san, sizeof(san));
    assert(strcmp(san, "[REDACTED]._carplay-ctrl._tcp.local.\n") == 0);
    diag_sanitize_line("Bonjour found Zhang San (Work) iPhone._airplay._tcp.local. port=7000\n", san, sizeof(san));
    assert(strcmp(san, "Bonjour found [REDACTED]._airplay._tcp.local. port=7000\n") == 0);
    diag_sanitize_line("2026-12-23 12:00:01 Zhang San's iPhone (2)._carplay-ctrl._tcp.local.\n", san, sizeof(san));
    assert(strcmp(san, "2026-12-23 12:00:01 [REDACTED]._carplay-ctrl._tcp.local.\n") == 0);
    diag_sanitize_line("Bonjour service 'Zhang San's iPhone._carplay-ctrl._tcp.local.' added\n", san, sizeof(san));
    assert(strcmp(san, "Bonjour service '[REDACTED]._carplay-ctrl._tcp.local.' added\n") == 0);
    diag_sanitize_line("peer host MyCarPhone.local. ok\n", san, sizeof(san));
    assert(strcmp(san, "peer host [REDACTED].local. ok\n") == 0);
    diag_sanitize_line("foo bar MyPhone.local. ok\n", san, sizeof(san));
    assert(strcmp(san, "foo bar [REDACTED].local. ok\n") == 0);
    diag_sanitize_line("peer host Zhang San's iPhone.local. ok\n", san, sizeof(san));
    assert(strcmp(san, "peer host [REDACTED].local. ok\n") == 0);
    diag_sanitize_line("use .local domains and touareg.local and _hap._tcp.local.\n", san, sizeof(san));
    assert(strcmp(san, "use .local domains and touareg.local and _hap._tcp.local.\n") == 0);

    /* Inline/compact JSON macAddress / btMacAddress / deviceID */
    diag_sanitize_line("payload={\"macAddress\":\"1472A1C07100\",\"btMacAddress\":\"aabbccddeeff\",\"deviceID\":\"02:00:00:00:03:33\",\"ok\":true}\n", san, sizeof(san));
    assert(strcmp(san, "payload={\"macAddress\":\"[REDACTED]\",\"btMacAddress\":\"[REDACTED]\",\"deviceID\":\"[REDACTED]\",\"ok\":true}\n") == 0);
    diag_sanitize_line("    \"btMacAddress\" : \"1472A1C07100\",\n", san, sizeof(san));
    assert(strcmp(san, "    \"btMacAddress\" : \"[REDACTED]\",\n") == 0);

    /* Hyphen-separated MACs (without touching 7-segment chains or ISO dates) */
    diag_sanitize_line("peer=AA-BB-CC-DD-EE-FF ok\n", san, sizeof(san));
    assert(strcmp(san, "peer=[REDACTED] ok\n") == 0);
    diag_sanitize_line("nonmac=aa-bb-cc-dd-ee-ff-00 date=2026-12-23\n", san, sizeof(san));
    assert(strcmp(san, "nonmac=aa-bb-cc-dd-ee-ff-00 date=2026-12-23\n") == 0);

    /* Lowercase 17-char VINs (excluding I/O/Q, hex literals, and ordinary 17-char words) */
    diag_sanitize_line("car wvgzzzcrzpd012345 ok\n", san, sizeof(san));
    assert(strcmp(san, "car [REDACTED] ok\n") == 0);
    const char *non_vin = "word characterizations hex 0x123456789abcdef badvin wvgzzziqzpd012345 ok\n";
    diag_sanitize_line(non_vin, san, sizeof(san));
    assert(strcmp(san, non_vin) == 0);

    /* Escaped quotes in name="..." & unquoted hostname= */
    diag_sanitize_line("Bonjour name=\"Zhang \\\"Big\\\" San's iPhone\" hostname=ZhangPhone-16 ok\n", san, sizeof(san));
    assert(strcmp(san, "Bonjour name=\"[REDACTED]\" hostname=[REDACTED] ok\n") == 0);

    /* Cookie / Set-Cookie headers & NMEA $GPGGA / $GNGGA / $BDGGA / $GPRMC GPS lines */
    const char *extra_sens[] = {
        "Cookie: sid=secret123\n",
        "Set-Cookie: auth=xyz; HttpOnly\n",
        "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47\n",
        "$GNGGA,001043.00,3113.822,N,12128.422,E,1,10,0.8,12.3,M,,M,,*5A\n",
        "$BDGGA,001043.00,3113.822,N,12128.422,E,1,10,0.8,12.3,M,,M,,*5A\n",
        "$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A\n",
    };
    for (size_t i = 0; i < sizeof(extra_sens) / sizeof(extra_sens[0]); ++i) {
        diag_sanitize_line(extra_sens[i], san, sizeof(san));
        assert(strcmp(san, "[REDACTED SENSITIVE LINE]\n") == 0);
    }

    /* Issue #70 / CNB#2 / CNB#4: iAP2 hex dumps, out_payload, stream/session IDs, clusterd auto va app, odo */
    diag_sanitize_line("    out_payload (0x4e0b, 29 bytes): 40 40 00 1d 4e 0b 00 08 00 00\n", san, sizeof(san));
    assert(strstr(san, "[REDACTED]") && !strstr(san, "40 40"));
    diag_sanitize_line("[00:00:26] 0xaa03 (138 bytes): 40 40 00 8a aa 03 12 34 56 78\n", san, sizeof(san));
    assert(strstr(san, "[REDACTED]") && !strstr(san, "12 34 56 78"));
    diag_sanitize_line("[00:00:26] 0xaa01 cert: 30 82 04 a0 30 82 03 88\n", san, sizeof(san));
    assert(strstr(san, "[REDACTED]") && !strstr(san, "30 82"));
    diag_sanitize_line("[00:00:26] 0x4e09 devname: 40 40 00 1a 4e 09 5a 68 61 6e\n", san, sizeof(san));
    assert(strstr(san, "[REDACTED]") && !strstr(san, "5a 68"));
    diag_sanitize_line("[00:00:26] 0x4e0e transport: 40 40 00 22 4e 0e 11 22 33 44\n", san, sizeof(san));
    assert(strstr(san, "[REDACTED]") && !strstr(san, "11 22"));
    diag_sanitize_line("[00:00:26] 0x1d01 tag0003: 0123456789abcdef0123456789abcdef\n", san, sizeof(san));
    assert(strstr(san, "[REDACTED]") && !strstr(san, "0123456789abcdef"));
    /* Non-hex metadata lines for 0x4e09/0x1d01 must remain intact */
    diag_sanitize_line("rx[5] msgid=0x4e09 len=32\n", san, sizeof(san));
    assert(strcmp(san, "rx[5] msgid=0x4e09 len=32\n") == 0);
    /* streamConnectionID / sessionCorrelationUUID / long session= & pairing= (preserve session=1 / pairings=1) */
    diag_sanitize_line("    \"streamConnectionID\" : \"ABCDEF1234567890\",\n", san, sizeof(san));
    assert(strstr(san, "\"streamConnectionID\" : \"[REDACTED]\",") && !strstr(san, "ABCDEF1234567890"));
    diag_sanitize_line("{\"streamConnectionID\":\"99887766aabb\",\"sessionCorrelationUUID\":\"112233445566\",\"ok\":1}\n", san, sizeof(san));
    assert(!strstr(san, "99887766aabb") && !strstr(san, "112233445566") && strstr(san, "\"ok\":1"));
    diag_sanitize_line("Identify: session=1 pairings=1 ok\n", san, sizeof(san));
    assert(strcmp(san, "Identify: session=1 pairings=1 ok\n") == 0);
    diag_sanitize_line("AirPlay session=a1b2c3d4e5f6 pairing=998877665544 ok\n", san, sizeof(san));
    assert(strcmp(san, "AirPlay session=[REDACTED] pairing=[REDACTED] ok\n") == 0);
    /* clusterd.log auto va hides nav app name while keeping slot index & nav flag */
    diag_sanitize_line("[1700000000] auto va 0 (app=高德地图 nav=1)\n", san, sizeof(san));
    assert(strcmp(san, "[1700000000] auto va 0 (app=[REDACTED] nav=1)\n") == 0);
    /* Odometer redaction in dash.state and vwcn.log */
    diag_sanitize_line("n=10 spd=0.0 odo=41234.5 tpst=0\n", san, sizeof(san));
    assert(strcmp(san, "n=10 spd=0.0 odo=[REDACTED] tpst=0\n") == 0);
    diag_sanitize_line("12345 dash: odometer 41234.5\n", san, sizeof(san));
    assert(strcmp(san, "12345 dash: odometer [REDACTED]\n") == 0);

    /* Near-cap [REDACTED] expansion preserves trailing \n and never splits UTF-8 codepoints */
    {
        char tiny[40];
        const char *utf8_line = "mac=112233445566 中文测试字符串汉字结尾\n";
        diag_sanitize_line(utf8_line, tiny, sizeof(tiny));
        size_t tl = strlen(tiny);
        assert(tl > 0 && tl < sizeof(tiny) && tiny[tl - 1] == '\n');
        assert(strstr(tiny, "112233445566") == NULL && strstr(tiny, "[REDACTED]") != NULL);
        /* Verify entire output before \n is valid UTF-8 (no truncated trailing sequence) */
        assert(diag_utf8_trim_incomplete(tiny, tl - 1) == tl - 1);
    }
}

static void test_ota_octal_overflow(void) {
    size_t v = 0;
    /* Valid octal parses cleanly */
    const uint8_t ok_oct[] = "00000001234";
    assert(ota_tar_octal(ok_oct, 11, &v) == 0 && v == 01234u);
    /* Non-octal digit must fail */
    const uint8_t bad_oct[] = "00000000089";
    assert(ota_tar_octal(bad_oct, 11, &v) != 0);
    /* 23 octal '7' digits (= 69 bits) overflows both 32-bit and 64-bit size_t */
    const uint8_t huge_oct[] = "77777777777777777777777";
    assert(ota_tar_octal(huge_oct, sizeof(huge_oct) - 1, &v) != 0);
}

static void test_ota_signature_and_security(void) {
    /* Throwaway test-only Ed25519 public key and precomputed valid signature over manifest */
    uint8_t test_pk[32];
    unhex("f0229a72ad95331515c1e27ca0703473e6bd96b8bf316c669312bda4977430a8", test_pk, 32);
    const char *good_sig =
        "cbf522000025b4d834cb1f9e1a3d66f0b280bcc7aef42fca81cc22f0b7354fbf"
        "fd04b5bbec57c8fcdc1b0afe044f5cea4847efad9a057148514a93b2a9082405\n";
    const char *payload_netd = "NEW_NETD_BINARY_V2202";
    const char *payload_ver  = "v22.02-test\n";
    const char *good_manifest =
        "8e18e5ba4fc1dfc95a39c4e7ee1a6364a76b5f992aeb34118435e27b9a4fdf9e  touareg_netd\n"
        "1e6426cb1099ac94b420d32a61c53c5d621f95b2d5932cb703cc0f2c51f376e4  version.txt\n";

    char root[] = "/tmp/touareg_ota_test_XXXXXX";
    assert(mkdtemp(root) != NULL);

    char wifi_dir[384], live_netd[448], ver_path[448], tar_path[448], msg[256], buf[128];
    snprintf(wifi_dir, sizeof(wifi_dir), "%s/eso/bin/apps/wifi_dev", root);
    mkdir_p(wifi_dir);
    snprintf(live_netd, sizeof(live_netd), "%s/touareg_netd", wifi_dir);
    snprintf(ver_path, sizeof(ver_path), "%s/ota_version", wifi_dir);
    snprintf(tar_path, sizeof(tar_path), "%s/pkg.tar", root);

    write_file_str(live_netd, "OLD_NETD_V2201", strlen("OLD_NETD_V2201"));

    /* 1) Unsigned package MUST be rejected by default */
    int tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "touareg_netd", '0', payload_netd, strlen(payload_netd));
    tar_append_entry(tfd, "version.txt", '0', payload_ver, strlen(payload_ver));
    tar_append_entry(tfd, "manifest.sha256", '0', good_manifest, strlen(good_manifest));
    tar_finish(tfd);
    close(tfd);
    assert(ota_apply_tar_with_key(root, tar_path, test_pk, msg, sizeof(msg)) == -21);
    read_file_str(live_netd, buf, sizeof(buf));
    assert(strcmp(buf, "OLD_NETD_V2201") == 0);

    /* 2) Forged manifest + forged signature (attacker recomputes sha256) MUST be rejected */
    char bad_sig[140];
    snprintf(bad_sig, sizeof(bad_sig), "%s", good_sig);
    bad_sig[0] = (bad_sig[0] == 'c') ? 'd' : 'c';
    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "touareg_netd", '0', payload_netd, strlen(payload_netd));
    tar_append_entry(tfd, "version.txt", '0', payload_ver, strlen(payload_ver));
    tar_append_entry(tfd, "manifest.sha256", '0', good_manifest, strlen(good_manifest));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', bad_sig, strlen(bad_sig));
    tar_finish(tfd);
    close(tfd);
    assert(ota_apply_tar_with_key(root, tar_path, test_pk, msg, sizeof(msg)) == -23);
    read_file_str(live_netd, buf, sizeof(buf));
    assert(strcmp(buf, "OLD_NETD_V2201") == 0);
    /* Verify two-pass guarantee: signature failure MUST NOT create .ota_stage directory or write extracted bytes */
    char stage_chk[448];
    snprintf(stage_chk, sizeof(stage_chk), "%s/eso/bin/apps/.ota_stage", root);
    struct stat st_chk;
    assert(stat(stage_chk, &st_chk) != 0);

    /* 3) Valid signature over manifest, but tampered binary -> SHA-256 mismatch MUST be rejected */
    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "touareg_netd", '0', "EVIL_BINARY_TAMPERED!", 21);
    tar_append_entry(tfd, "version.txt", '0', payload_ver, strlen(payload_ver));
    tar_append_entry(tfd, "manifest.sha256", '0', good_manifest, strlen(good_manifest));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', good_sig, strlen(good_sig));
    tar_finish(tfd);
    close(tfd);
    assert(ota_apply_tar_with_key(root, tar_path, test_pk, msg, sizeof(msg)) == -18);

    /* 4) Valid signature, tampered version.txt -> MUST be rejected */
    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "touareg_netd", '0', payload_netd, strlen(payload_netd));
    tar_append_entry(tfd, "version.txt", '0', "v99.99-fake\n", 12);
    tar_append_entry(tfd, "manifest.sha256", '0', good_manifest, strlen(good_manifest));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', good_sig, strlen(good_sig));
    tar_finish(tfd);
    close(tfd);
    assert(ota_apply_tar_with_key(root, tar_path, test_pk, msg, sizeof(msg)) == -18);

    /* 5) Path traversal, symlink, duplicate entry, non-allowlisted file MUST be rejected */
    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    tar_append_entry(tfd, "../pwn", '0', "x", 1);
    tar_finish(tfd); close(tfd);
    assert(ota_apply_tar_with_key(root, tar_path, test_pk, msg, sizeof(msg)) == -7);

    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    tar_append_entry(tfd, "touareg_netd", '2', "", 0);
    tar_finish(tfd); close(tfd);
    assert(ota_apply_tar_with_key(root, tar_path, test_pk, msg, sizeof(msg)) == -6);

    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    tar_append_entry(tfd, "evil.sh", '0', "rm -rf /", 8);
    tar_finish(tfd); close(tfd);
    assert(ota_apply_tar_with_key(root, tar_path, test_pk, msg, sizeof(msg)) == -8);

    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    tar_append_entry(tfd, "touareg_netd", '0', payload_netd, strlen(payload_netd));
    tar_append_entry(tfd, "touareg_netd", '0', "DUP", 3);
    tar_finish(tfd); close(tfd);
    assert(ota_apply_tar_with_key(root, tar_path, test_pk, msg, sizeof(msg)) == -8);

    /* 6) Valid signed OTA package -> succeeds, updates binary & version, backs up old file, rollback restores old */
    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "touareg_netd", '0', payload_netd, strlen(payload_netd));
    tar_append_entry(tfd, "version.txt", '0', payload_ver, strlen(payload_ver));
    tar_append_entry(tfd, "manifest.sha256", '0', good_manifest, strlen(good_manifest));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', good_sig, strlen(good_sig));
    tar_finish(tfd);
    close(tfd);
    assert(ota_apply_tar_with_key(root, tar_path, test_pk, msg, sizeof(msg)) == 0);
    read_file_str(live_netd, buf, sizeof(buf));
    assert(strcmp(buf, payload_netd) == 0);
    read_file_str(ver_path, buf, sizeof(buf));
    assert(strcmp(buf, "v22.02-test") == 0);

    assert(ota_rollback_backup(root, msg, sizeof(msg)) == 0);
    read_file_str(live_netd, buf, sizeof(buf));
    assert(strcmp(buf, "OLD_NETD_V2201") == 0);

    /* 7) Local SSH opt-in flag allow_unsigned_ota allows unsigned package with valid SHA-256 */
    char dev_flag[448];
    snprintf(dev_flag, sizeof(dev_flag), "%s/allow_unsigned_ota", wifi_dir);
    write_file_str(dev_flag, "", 0);
    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    tar_append_entry(tfd, "touareg_netd", '0', payload_netd, strlen(payload_netd));
    tar_append_entry(tfd, "version.txt", '0', payload_ver, strlen(payload_ver));
    tar_append_entry(tfd, "manifest.sha256", '0', good_manifest, strlen(good_manifest));
    tar_finish(tfd);
    close(tfd);
    assert(ota_apply_tar_with_key(root, tar_path, test_pk, msg, sizeof(msg)) == 0);
    read_file_str(live_netd, buf, sizeof(buf));
    assert(strcmp(buf, payload_netd) == 0);

    /* 8) Nonexistent root & rollback errors */
    assert(ota_apply_tar("/tmp/nonexistent_ota_root_xyz", "/tmp/no_such.tar", msg, sizeof(msg)) != 0);
    assert(ota_rollback_backup("/tmp/nonexistent_ota_root_xyz", msg, sizeof(msg)) != 0);

    /* Best-effort cleanup */
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", root);
    if (system(cmd) != 0) {}
}

static void test_ota_dual_pubkey_and_zero_write(void) {
    /* Verify production dual-slot key table invariants */
    assert(OTA_PUBKEY_SLOT_COUNT == 2);
    assert(OTA_TRUSTED_PUBKEYS[0].key_id == 1u && OTA_TRUSTED_PUBKEYS[0].active == 1);
    assert(memcmp(OTA_TRUSTED_PUBKEYS[0].pubkey, OTA_OFFICIAL_PUBKEY, 32) == 0);
    assert(OTA_TRUSTED_PUBKEYS[1].key_id == 2u && OTA_TRUSTED_PUBKEYS[1].active == 0);

    /* Throwaway test-only Ed25519 keypairs for dual-slot rotation tests */
    uint8_t pk0[32], pk1[32];
    unhex("d04ab232742bb4ab3a1368bd4615e4e6d0224ab71a016baf8520a332c9778737", pk0, 32);
    unhex("a09aa5f47a6759802ff955f8dc2d2a14a5c99d23be97f864127ff9383455a4f0", pk1, 32);

    const char *payload_netd = "NETD_DUAL_V2433";
    const char *payload_ver  = "v24.3.3-dual\n";
    const char *man_dual =
        "48da29e78c235484f99cfd6fe26be24550dc9a9e04ac7c79b2bb36a8983d1345  touareg_netd\n"
        "9d0cf25c31d5dfc26f25b0273e13a4bf62f74e249da58688c8c76a1d9eb98b89  version.txt\n";
    const char *sig_slot0 =
        "05ea8fd81093e88f3242ae8682fca9f267aee72a124bdf94d07ed392a37a0ce1"
        "133c430a957933793865c1695b169c4b8f00cb5ed7651843a10d24a3caad3407\n";
    const char *sig_slot1 =
        "0da1cc6aeca4f1ed908cf4065f9cc98ce0b890d76d9756eff63d8714ff318542"
        "4411e9eafccf8f574610d26b515c587a0a7b292250974f8f47e2eb6c5e72d007\n";

    char root[] = "/tmp/touareg_ota_dual_XXXXXX";
    assert(mkdtemp(root) != NULL);
    char ramdir[] = "/tmp/touareg_ota_ram_XXXXXX";
    assert(mkdtemp(ramdir) != NULL);

    char wifi_dir[384], live_netd[448], tar_path[448], stage_dir[448], bak_dir[448], msg[256], buf[128];
    snprintf(wifi_dir, sizeof(wifi_dir), "%s/eso/bin/apps/wifi_dev", root);
    mkdir_p(wifi_dir);
    snprintf(live_netd, sizeof(live_netd), "%s/touareg_netd", wifi_dir);
    snprintf(tar_path, sizeof(tar_path), "%s/ram_pkg.tar", ramdir);
    snprintf(stage_dir, sizeof(stage_dir), "%s/eso/bin/apps/.ota_stage", root);
    snprintf(bak_dir, sizeof(bak_dir), "%s/eso/bin/apps/.ota_backup", root);
    write_file_str(live_netd, "OLD_NETD_ORIG", strlen("OLD_NETD_ORIG"));

    ota_pubkey_slot_t slots[2];
    slots[0].key_id = 1u; slots[0].active = 1; memcpy(slots[0].pubkey, pk0, 32);
    slots[1].key_id = 2u; slots[1].active = 0; memcpy(slots[1].pubkey, pk1, 32);

    /* 1) Slot 0 (primary active=1) passes in-memory verification with ZERO eMMC writes */
    int tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "touareg_netd", '0', payload_netd, strlen(payload_netd));
    tar_append_entry(tfd, "version.txt", '0', payload_ver, strlen(payload_ver));
    tar_append_entry(tfd, "manifest.sha256", '0', man_dual, strlen(man_dual));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', sig_slot0, strlen(sig_slot0));
    tar_finish(tfd);
    close(tfd);

    struct stat st_chk;
    assert(ota_verify_tar_with_keys(root, tar_path, slots, 2, msg, sizeof(msg)) == 0);
    assert(stat(stage_dir, &st_chk) != 0);
    assert(stat(bak_dir, &st_chk) != 0);
    assert(stat(tar_path, &st_chk) == 0); /* verify-only must NOT unlink tar_path */

    /* 2) Package signed by Slot 1 MUST be rejected while Slot 1 active==0 (zero eMMC writes) */
    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "touareg_netd", '0', payload_netd, strlen(payload_netd));
    tar_append_entry(tfd, "version.txt", '0', payload_ver, strlen(payload_ver));
    tar_append_entry(tfd, "manifest.sha256", '0', man_dual, strlen(man_dual));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', sig_slot1, strlen(sig_slot1));
    tar_finish(tfd);
    close(tfd);

    assert(ota_verify_tar_with_keys(root, tar_path, slots, 2, msg, sizeof(msg)) == -23);
    assert(stat(stage_dir, &st_chk) != 0);
    assert(stat(bak_dir, &st_chk) != 0);

    /* 3) Valid signature but tampered binary -> in-memory verify rejects (-18) with ZERO eMMC writes */
    char bad_tar[448];
    snprintf(bad_tar, sizeof(bad_tar), "%s/tampered.tar", ramdir);
    tfd = open(bad_tar, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "touareg_netd", '0', "TAMPERED_BINARY", 15);
    tar_append_entry(tfd, "version.txt", '0', payload_ver, strlen(payload_ver));
    tar_append_entry(tfd, "manifest.sha256", '0', man_dual, strlen(man_dual));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', sig_slot0, strlen(sig_slot0));
    tar_finish(tfd);
    close(tfd);
    assert(ota_verify_tar_with_keys(root, bad_tar, slots, 2, msg, sizeof(msg)) == -18);
    assert(stat(stage_dir, &st_chk) != 0);
    unlink(bad_tar);

    /* 4) Enable Slot 1 (active=1): Slot 1 signed package verifies AND installs cleanly */
    slots[1].active = 1;
    assert(ota_verify_tar_with_keys(root, tar_path, slots, 2, msg, sizeof(msg)) == 0);
    assert(ota_apply_tar_with_keys(root, tar_path, slots, 2, msg, sizeof(msg)) == 0);
    read_file_str(live_netd, buf, sizeof(buf));
    assert(strcmp(buf, payload_netd) == 0);

    /* 5) Disable Slot 0 (active=0) during key rotation: Slot 0 pkg rejected (-23) */
    slots[0].active = 0;
    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "touareg_netd", '0', payload_netd, strlen(payload_netd));
    tar_append_entry(tfd, "version.txt", '0', payload_ver, strlen(payload_ver));
    tar_append_entry(tfd, "manifest.sha256", '0', man_dual, strlen(man_dual));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', sig_slot0, strlen(sig_slot0));
    tar_finish(tfd);
    close(tfd);
    assert(ota_verify_tar_with_keys(root, tar_path, slots, 2, msg, sizeof(msg)) == -23);
    unlink(tar_path);

    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf %s %s", root, ramdir);
    if (system(cmd) != 0) {}
}

static void test_ota_batch_rollback_and_tx_safety(void) {
    uint8_t pk0[32];
    unhex("d04ab232742bb4ab3a1368bd4615e4e6d0224ab71a016baf8520a332c9778737", pk0, 32);

    const char *man_full_v2 =
        "494f0f8eb33fc7ac4e33a321d99a9313d682cdfaab266c0b8a70a29b0b573570  cl_render\n"
        "8f20d05a57ecd94e5b7988cc3d6f21493d6a0b8ac3b510bbcd8ee4a28cbdd611  touareg_netd\n"
        "a232c9c06948c5449c29acac1d8c050dc24a73e399488d707f46b87abdf03e25  version.txt\n";
    const char *sig_full_v2 =
        "bf36a5860eb4e7d344594dd454355f94c048922396605299ce4bb10954c24dab"
        "c8f56c45283dc9e11b5f4b8625ae617821745699a572bb4ae1bc8b93c5061f01\n";

    const char *man_targeted_v3 =
        "8dd72f2189af740d8ab8c00cd61e63ae8fb4da1969fb8cb927949523911f9b9c  touareg_netd\n"
        "d4fe6641bbc7fa1abe0cc2e78e161c1b81786949ea35927326b564004a691b75  version.txt\n";
    const char *sig_targeted_v3 =
        "9f2af7ba61cc74d99f83a6dcbdf48d1f9f476feb4af8d0a2deff4050da052272"
        "9485e8fb47d556fde5dd9fd4769da679028c7f3d1986d29e124987b2eaabf00e\n";

    const char *man_midfail =
        "d8abca7bc72b1fa3d18bae5c22310408e3dbe853150c802c647ec542c922c721  cl_render\n"
        "c90a12f0f8fcde455745bb64a8a7e11319f6a9a710ce6ee3f67b7ab1c3712a1b  touareg_netd\n"
        "5f1e4ec510090441a2808f9fe8ae39243920be1e99d058d1b48083f2a2227397  version.txt\n";
    const char *sig_midfail =
        "ad3d811d191fd6f4509e9e6f3b6363ab0696beab319f35f024bd424b08f83ef1"
        "88beb3757ef2e8fd5b60ac5af2b46247b0a745838173a674636e8f3b54d53a07\n";

    const char *man_unmatched =
        "98434cfb274523a5c4cdac77d217b840b9e35d4112385e69d414a227e3916cc6  VWPopupFilter.jar\n"
        "6633bd807a3215ac467b02d4c96b673a0d67749c36d2f9d0d398a113976ad441  version.txt\n";
    const char *sig_unmatched =
        "9a2704625022c89af3bac42fc630d79f38a8decff4a391b7c0e1bdf40cd8481c"
        "a1feeb769790a7069b8c2c34a4451c5352dfcd81b936fb1541384b4cd6fe5108\n";

    char root[] = "/tmp/touareg_ota_tx_XXXXXX";
    assert(mkdtemp(root) != NULL);

    char cl_dir[384], wifi_dir[384], live_cl[448], live_netd[448], ver_path[448];
    char bak_dir[384], bak_cl[448], bak_netd[448], bak_man[448], tar_path[448];
    char msg[256], buf[256];
    snprintf(cl_dir, sizeof(cl_dir), "%s/eso/bin/apps/cluster", root);
    snprintf(wifi_dir, sizeof(wifi_dir), "%s/eso/bin/apps/wifi_dev", root);
    mkdir_p(cl_dir);
    mkdir_p(wifi_dir);
    snprintf(live_cl, sizeof(live_cl), "%s/cl_render", cl_dir);
    snprintf(live_netd, sizeof(live_netd), "%s/touareg_netd", wifi_dir);
    snprintf(ver_path, sizeof(ver_path), "%s/ota_version", wifi_dir);
    snprintf(bak_dir, sizeof(bak_dir), "%s/eso/bin/apps/.ota_backup", root);
    snprintf(bak_cl, sizeof(bak_cl), "%s/cl_render", bak_dir);
    snprintf(bak_netd, sizeof(bak_netd), "%s/touareg_netd", bak_dir);
    snprintf(bak_man, sizeof(bak_man), "%s/backup.manifest", bak_dir);
    snprintf(tar_path, sizeof(tar_path), "%s/pkg.tar", root);

    write_file_str(live_cl, "CL_RENDER_V1", strlen("CL_RENDER_V1"));
    write_file_str(live_netd, "NETD_V1", strlen("NETD_V1"));
    write_file_str(ver_path, "v24.3.1", strlen("v24.3.1"));

    /* 1) Full OTA (v24.3.1 -> v24.3.2): updates both cl_render & touareg_netd */
    int tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "cl_render", '0', "CL_RENDER_V2", strlen("CL_RENDER_V2"));
    tar_append_entry(tfd, "touareg_netd", '0', "NETD_V2", strlen("NETD_V2"));
    tar_append_entry(tfd, "version.txt", '0', "v24.3.2\n", strlen("v24.3.2\n"));
    tar_append_entry(tfd, "manifest.sha256", '0', man_full_v2, strlen(man_full_v2));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', sig_full_v2, strlen(sig_full_v2));
    tar_finish(tfd);
    close(tfd);

    assert(ota_apply_tar_with_key(root, tar_path, pk0, msg, sizeof(msg)) == 0);
    read_file_str(live_cl, buf, sizeof(buf)); assert(strcmp(buf, "CL_RENDER_V2") == 0);
    read_file_str(live_netd, buf, sizeof(buf)); assert(strcmp(buf, "NETD_V2") == 0);
    read_file_str(ver_path, buf, sizeof(buf)); assert(strcmp(buf, "v24.3.2") == 0);
    read_file_str(bak_man, buf, sizeof(buf));
    assert(strstr(buf, "prev_version=v24.3.1\n") != NULL);
    assert(strstr(buf, "cl_render\n") != NULL);
    assert(strstr(buf, "touareg_netd\n") != NULL);

    /* Inject failure after the first component, then after both (version commit). */
    char obstruction[512];
    snprintf(obstruction,sizeof(obstruction),"%s.new",live_netd);
    assert(mkdir(obstruction,0755)==0);
    assert(ota_rollback_backup(root,msg,sizeof(msg))!=0 && !ota_pending(root));
    assert(rmdir(obstruction)==0);
    read_file_str(live_cl,buf,sizeof(buf)); assert(!strcmp(buf,"CL_RENDER_V2"));
    read_file_str(live_netd,buf,sizeof(buf)); assert(!strcmp(buf,"NETD_V2"));
    snprintf(obstruction,sizeof(obstruction),"%s.new",ver_path);
    assert(mkdir(obstruction,0755)==0);
    assert(ota_rollback_backup(root,msg,sizeof(msg))!=0 && !ota_pending(root));
    assert(rmdir(obstruction)==0);
    read_file_str(live_cl,buf,sizeof(buf)); assert(!strcmp(buf,"CL_RENDER_V2"));
    read_file_str(live_netd,buf,sizeof(buf)); assert(!strcmp(buf,"NETD_V2"));
    read_file_str(ver_path,buf,sizeof(buf)); assert(!strcmp(buf,"v24.3.2"));

    /* A damaged backup must not touch any live component. */
    write_file_str(bak_netd,"BROKEN",6);
    assert(ota_rollback_backup(root,msg,sizeof(msg))<0);
    read_file_str(live_cl,buf,sizeof(buf)); assert(!strcmp(buf,"CL_RENDER_V2"));
    write_file_str(bak_netd,"NETD_V1",7);

    /* Model a restart after replacing only one target. Recovery must be retryable. */
    assert(ota_journal(root,"backup")==0);
    snprintf(obstruction,sizeof(obstruction),"%s.new",live_cl);
    assert(mkdir(obstruction,0755)==0);
    assert(ota_rollback_backup(root,msg,sizeof(msg))<0 && ota_pending(root));
    assert(rmdir(obstruction)==0);
    assert(ota_rollback_backup(root,msg,sizeof(msg))==0 && !ota_pending(root));
    read_file_str(live_cl,buf,sizeof(buf)); assert(!strcmp(buf,"CL_RENDER_V1"));
    read_file_str(live_netd,buf,sizeof(buf)); assert(!strcmp(buf,"NETD_V1"));
    read_file_str(ver_path,buf,sizeof(buf)); assert(!strcmp(buf,"v24.3.1"));

    /* The version file is part of the update transaction too. */
    snprintf(obstruction,sizeof(obstruction),"%s.new",ver_path);
    assert(mkdir(obstruction,0755)==0);
    for (int attempt=0; attempt<2; ++attempt) {
        tfd = open(tar_path, O_WRONLY|O_CREAT|O_TRUNC,0600);
        assert(tfd>=0);
        tar_append_entry(tfd,"cl_render",'0',"CL_RENDER_V2",12);
        tar_append_entry(tfd,"touareg_netd",'0',"NETD_V2",7);
        tar_append_entry(tfd,"version.txt",'0',"v24.3.2\n",8);
        tar_append_entry(tfd,"manifest.sha256",'0',man_full_v2,strlen(man_full_v2));
        tar_append_entry(tfd,"manifest.sha256.sig",'0',sig_full_v2,strlen(sig_full_v2));
        tar_finish(tfd); close(tfd);
        int result=ota_apply_tar_with_key(root,tar_path,pk0,msg,sizeof(msg));
        if (!attempt) {
            assert(result==-20 && !ota_pending(root));
            read_file_str(live_cl,buf,sizeof(buf)); assert(!strcmp(buf,"CL_RENDER_V1"));
            read_file_str(live_netd,buf,sizeof(buf)); assert(!strcmp(buf,"NETD_V1"));
            read_file_str(ver_path,buf,sizeof(buf)); assert(!strcmp(buf,"v24.3.1"));
            assert(rmdir(obstruction)==0);
        } else assert(result==0);
    }

    /* Simulate a failed journal write and a zero-byte preimage. Neither may
     * consume the previous rollback, even after the staging directory swap. */
    snprintf(obstruction,sizeof(obstruction),"%s/eso/bin/apps/.ota_pending.new",root);
    assert(mkdir(obstruction,0755)==0);
    for (int k=0;k<2;k++) {
        if (k) {
            assert(rmdir(obstruction)==0);
            write_file_str(live_netd,"",0);
        }
        tfd = open(tar_path,O_WRONLY|O_CREAT|O_TRUNC,0600);
        assert(tfd>=0);
        tar_append_entry(tfd,"touareg_netd",'0',"NETD_V3",7);
        tar_append_entry(tfd,"version.txt",'0',"v24.3.3\n",8);
        tar_append_entry(tfd,"manifest.sha256",'0',man_targeted_v3,strlen(man_targeted_v3));
        tar_append_entry(tfd,"manifest.sha256.sig",'0',sig_targeted_v3,strlen(sig_targeted_v3));
        tar_finish(tfd); close(tfd);
        assert(ota_apply_tar_with_key(root,tar_path,pk0,msg,sizeof(msg))==-19);
        read_file_str(bak_netd,buf,sizeof(buf)); assert(!strcmp(buf,"NETD_V1"));
        read_file_str(bak_cl,buf,sizeof(buf)); assert(!strcmp(buf,"CL_RENDER_V1"));
        assert(!ota_pending(root));
    }
    write_file_str(live_netd,"NETD_V2",7);

    /* 2) Targeted OTA (v24.3.2 -> v24.3.3, touareg_netd ONLY):
     *    MUST wipe stale cl_render backup, write batch-only backup.manifest, and rollback MUST NOT
     *    downgrade cl_render back to V1 (no cross-generation Frankenstein mix). */
    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "touareg_netd", '0', "NETD_V3", strlen("NETD_V3"));
    tar_append_entry(tfd, "version.txt", '0', "v24.3.3\n", strlen("v24.3.3\n"));
    tar_append_entry(tfd, "manifest.sha256", '0', man_targeted_v3, strlen(man_targeted_v3));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', sig_targeted_v3, strlen(sig_targeted_v3));
    tar_finish(tfd);
    close(tfd);

    assert(ota_apply_tar_with_key(root, tar_path, pk0, msg, sizeof(msg)) == 0);
    read_file_str(live_cl, buf, sizeof(buf)); assert(strcmp(buf, "CL_RENDER_V2") == 0);
    read_file_str(live_netd, buf, sizeof(buf)); assert(strcmp(buf, "NETD_V3") == 0);
    read_file_str(ver_path, buf, sizeof(buf)); assert(strcmp(buf, "v24.3.3") == 0);
    struct stat st_bak;
    assert(stat(bak_cl, &st_bak) != 0); /* Old cl_render backup MUST be purged */
    assert(stat(bak_netd, &st_bak) == 0);
    read_file_str(bak_man, buf, sizeof(buf));
    assert(strstr(buf, "prev_version=v24.3.2\n") != NULL);
    assert(strstr(buf, "touareg_netd\n") != NULL);
    assert(strstr(buf, "cl_render") == NULL);

    /* Rollback restores ONLY touareg_netd to V2 and ota_version to v24.3.2; cl_render stays V2 */
    assert(ota_rollback_backup(root, msg, sizeof(msg)) == 0);
    read_file_str(live_netd, buf, sizeof(buf)); assert(strcmp(buf, "NETD_V2") == 0);
    read_file_str(live_cl, buf, sizeof(buf)); assert(strcmp(buf, "CL_RENDER_V2") == 0);
    read_file_str(ver_path, buf, sizeof(buf)); assert(strcmp(buf, "v24.3.2") == 0);

    /* 3) Unmatched package (installed==0): MUST fail (-24), MUST NOT update ota_version or wipe backup */
    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "VWPopupFilter.jar", '0', "POPUP_JAR_NEW", strlen("POPUP_JAR_NEW"));
    tar_append_entry(tfd, "version.txt", '0', "v24.3.9-unmatched\n", strlen("v24.3.9-unmatched\n"));
    tar_append_entry(tfd, "manifest.sha256", '0', man_unmatched, strlen(man_unmatched));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', sig_unmatched, strlen(sig_unmatched));
    tar_finish(tfd);
    close(tfd);

    assert(ota_apply_tar_with_key(root, tar_path, pk0, msg, sizeof(msg)) == -24);
    read_file_str(ver_path, buf, sizeof(buf)); assert(strcmp(buf, "v24.3.2") == 0);
    assert(stat(bak_man, &st_bak) == 0);
    char pf_jar[448];
    snprintf(pf_jar, sizeof(pf_jar), "%s/eso/hmi/lsd/jars/VWPopupFilter.jar", root);
    assert(stat(pf_jar, &st_bak) != 0);

    /* 4) Mid-install replacement failure -> transactional auto-rollback of already-replaced cl_render */
    char blocker[460];
    snprintf(blocker, sizeof(blocker), "%s.new", live_netd);
    assert(mkdir(blocker, 0755) == 0); /* Forces EISDIR on touareg_netd replacement after cl_render succeeds */

    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "cl_render", '0', "CL_RENDER_NEW", strlen("CL_RENDER_NEW"));
    tar_append_entry(tfd, "touareg_netd", '0', "NETD_NEW", strlen("NETD_NEW"));
    tar_append_entry(tfd, "version.txt", '0', "v24.3.3-fail\n", strlen("v24.3.3-fail\n"));
    tar_append_entry(tfd, "manifest.sha256", '0', man_midfail, strlen(man_midfail));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', sig_midfail, strlen(sig_midfail));
    tar_finish(tfd);
    close(tfd);

    assert(ota_apply_tar_with_key(root, tar_path, pk0, msg, sizeof(msg)) == -20);
    assert(strstr(msg, "自动回滚") != NULL);
    assert(rmdir(blocker) == 0);
    /* Both targets and ota_version MUST remain intact at V2 */
    read_file_str(live_cl, buf, sizeof(buf)); assert(strcmp(buf, "CL_RENDER_V2") == 0);
    read_file_str(live_netd, buf, sizeof(buf)); assert(strcmp(buf, "NETD_V2") == 0);
    read_file_str(ver_path, buf, sizeof(buf)); assert(strcmp(buf, "v24.3.2") == 0);

    /* 5) Legacy rollback fallback when backup.manifest is absent */
    unlink(bak_man);
    unlink(bak_netd);
    write_file_str(bak_cl, "CL_RENDER_LEGACY", strlen("CL_RENDER_LEGACY"));
    assert(ota_rollback_backup(root, msg, sizeof(msg)) == 0);
    read_file_str(live_cl, buf, sizeof(buf)); assert(strcmp(buf, "CL_RENDER_LEGACY") == 0);

    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", root);
    if (system(cmd) != 0) {}
}

static void test_ota_cleanup_retired_flags(void) {
    /* 核验退役白名单精确为 16 项（含 gles60_mode 与退役的方向盘旧开关 zoom_flip/switch_off/ud_theme），绝不包含任何现役开关 */
    static const char *const retired_flags[] = {
        "v23_always_clear",
        "v23_gl_finish", "v23_no_gl_finish", "v23_map_rgba32",
        "v23_force_zerocopy", "v23_no_zerocopy", "v23_map_roi",
        "v23_nvwsi_fifo", "v23_no_nvwsi_fifo", "v23_no_fifo",
        "v23_force_vis0", "v23_keep_vis1",
        "gles60_mode",
        "zoom_flip", "switch_off", "ud_theme"
    };
    static const char *const preserved_flags[] = {
        "v23_fps20", "v23_mode", "v23_idle", "dash_overlay", "offroad_auto", "auto_ss_off", "turn_360_on", "radar_360_on",
        "v23_rate10", "v23_rate60", "v23_no_white_shield",
        "siri_short", "ka_off", "disable", "safe_mode"
    };
    const size_t n_retired = sizeof(retired_flags) / sizeof(retired_flags[0]);
    const size_t n_preserved = sizeof(preserved_flags) / sizeof(preserved_flags[0]);
    assert(sizeof(OTA_RETIRED_CLUSTER_FLAGS) / sizeof(OTA_RETIRED_CLUSTER_FLAGS[0]) - 1 == n_retired);

    uint8_t pk0[32];
    unhex("d04ab232742bb4ab3a1368bd4615e4e6d0224ab71a016baf8520a332c9778737", pk0, 32);

    const char *man_targeted_v3 =
        "8dd72f2189af740d8ab8c00cd61e63ae8fb4da1969fb8cb927949523911f9b9c  touareg_netd\n"
        "d4fe6641bbc7fa1abe0cc2e78e161c1b81786949ea35927326b564004a691b75  version.txt\n";
    const char *sig_targeted_v3 =
        "9f2af7ba61cc74d99f83a6dcbdf48d1f9f476feb4af8d0a2deff4050da052272"
        "9485e8fb47d556fde5dd9fd4769da679028c7f3d1986d29e124987b2eaabf00e\n";

    const char *man_unmatched =
        "98434cfb274523a5c4cdac77d217b840b9e35d4112385e69d414a227e3916cc6  VWPopupFilter.jar\n"
        "6633bd807a3215ac467b02d4c96b673a0d67749c36d2f9d0d398a113976ad441  version.txt\n";
    const char *sig_unmatched =
        "9a2704625022c89af3bac42fc630d79f38a8decff4a391b7c0e1bdf40cd8481c"
        "a1feeb769790a7069b8c2c34a4451c5352dfcd81b936fb1541384b4cd6fe5108\n";

    const char *man_midfail =
        "d8abca7bc72b1fa3d18bae5c22310408e3dbe853150c802c647ec542c922c721  cl_render\n"
        "c90a12f0f8fcde455745bb64a8a7e11319f6a9a710ce6ee3f67b7ab1c3712a1b  touareg_netd\n"
        "5f1e4ec510090441a2808f9fe8ae39243920be1e99d058d1b48083f2a2227397  version.txt\n";
    const char *sig_midfail =
        "ad3d811d191fd6f4509e9e6f3b6363ab0696beab319f35f024bd424b08f83ef1"
        "88beb3757ef2e8fd5b60ac5af2b46247b0a745838173a674636e8f3b54d53a07\n";

    char root[] = "/tmp/touareg_ota_clean_XXXXXX";
    assert(mkdtemp(root) != NULL);

    char cl_dir[384], wifi_dir[384], live_cl[448], live_netd[448], tar_path[448];
    char fpath[448], msg[256], buf[64];
    struct stat st;
    snprintf(cl_dir, sizeof(cl_dir), "%s/eso/bin/apps/cluster", root);
    snprintf(wifi_dir, sizeof(wifi_dir), "%s/eso/bin/apps/wifi_dev", root);
    mkdir_p(cl_dir);
    mkdir_p(wifi_dir);
    snprintf(live_cl, sizeof(live_cl), "%s/cl_render", cl_dir);
    snprintf(live_netd, sizeof(live_netd), "%s/touareg_netd", wifi_dir);
    snprintf(tar_path, sizeof(tar_path), "%s/pkg.tar", root);

    write_file_str(live_cl, "CL_RENDER_OLD", strlen("CL_RENDER_OLD"));
    write_file_str(live_netd, "NETD_OLD", strlen("NETD_OLD"));

    for (size_t i = 0; i < n_retired; i++) {
        snprintf(fpath, sizeof(fpath), "%s/%s", cl_dir, retired_flags[i]);
        write_file_str(fpath, "RETIRED", 7);
    }
    for (size_t i = 0; i < n_preserved; i++) {
        snprintf(fpath, sizeof(fpath), "%s/%s", cl_dir, preserved_flags[i]);
        write_file_str(fpath, "KEEP", 4);
    }

    /* 1) 验签失败（-23）：所有退役开关与保留开关均绝不能被误删 */
    char bad_sig[140];
    snprintf(bad_sig, sizeof(bad_sig), "%s", sig_targeted_v3);
    bad_sig[0] = (bad_sig[0] == '9') ? '8' : '9';
    int tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "touareg_netd", '0', "NETD_V3", strlen("NETD_V3"));
    tar_append_entry(tfd, "version.txt", '0', "v24.3.3\n", strlen("v24.3.3\n"));
    tar_append_entry(tfd, "manifest.sha256", '0', man_targeted_v3, strlen(man_targeted_v3));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', bad_sig, strlen(bad_sig));
    tar_finish(tfd);
    close(tfd);
    assert(ota_apply_tar_with_key(root, tar_path, pk0, msg, sizeof(msg)) == -23);
    for (size_t i = 0; i < n_retired; i++) {
        snprintf(fpath, sizeof(fpath), "%s/%s", cl_dir, retired_flags[i]);
        assert(stat(fpath, &st) == 0);
    }
    for (size_t i = 0; i < n_preserved; i++) {
        snprintf(fpath, sizeof(fpath), "%s/%s", cl_dir, preserved_flags[i]);
        assert(stat(fpath, &st) == 0);
    }

    /* 2) installed == 0 未匹配已装组件（-24）：退役开关绝不能被误删 */
    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "VWPopupFilter.jar", '0', "POPUP_JAR_NEW", strlen("POPUP_JAR_NEW"));
    tar_append_entry(tfd, "version.txt", '0', "v24.3.9-unmatched\n", strlen("v24.3.9-unmatched\n"));
    tar_append_entry(tfd, "manifest.sha256", '0', man_unmatched, strlen(man_unmatched));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', sig_unmatched, strlen(sig_unmatched));
    tar_finish(tfd);
    close(tfd);
    assert(ota_apply_tar_with_key(root, tar_path, pk0, msg, sizeof(msg)) == -24);
    for (size_t i = 0; i < n_retired; i++) {
        snprintf(fpath, sizeof(fpath), "%s/%s", cl_dir, retired_flags[i]);
        assert(stat(fpath, &st) == 0);
    }

    /* 3) 替换中途失败并自动回滚（-20）：退役开关绝不能被误删 */
    char blocker[460];
    snprintf(blocker, sizeof(blocker), "%s.new", live_netd);
    assert(mkdir(blocker, 0755) == 0);
    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "cl_render", '0', "CL_RENDER_NEW", strlen("CL_RENDER_NEW"));
    tar_append_entry(tfd, "touareg_netd", '0', "NETD_NEW", strlen("NETD_NEW"));
    tar_append_entry(tfd, "version.txt", '0', "v24.3.3-fail\n", strlen("v24.3.3-fail\n"));
    tar_append_entry(tfd, "manifest.sha256", '0', man_midfail, strlen(man_midfail));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', sig_midfail, strlen(sig_midfail));
    tar_finish(tfd);
    close(tfd);
    assert(ota_apply_tar_with_key(root, tar_path, pk0, msg, sizeof(msg)) == -20);
    assert(rmdir(blocker) == 0);
    for (size_t i = 0; i < n_retired; i++) {
        snprintf(fpath, sizeof(fpath), "%s/%s", cl_dir, retired_flags[i]);
        assert(stat(fpath, &st) == 0);
    }

    /* 4) 真实 OTA 升级成功落盘（0）：13 个退役开关全部自动删除，现役与用户开关 100% 完好保留 */
    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "touareg_netd", '0', "NETD_V3", strlen("NETD_V3"));
    tar_append_entry(tfd, "version.txt", '0', "v24.3.3\n", strlen("v24.3.3\n"));
    tar_append_entry(tfd, "manifest.sha256", '0', man_targeted_v3, strlen(man_targeted_v3));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', sig_targeted_v3, strlen(sig_targeted_v3));
    tar_finish(tfd);
    close(tfd);
    assert(ota_apply_tar_with_key(root, tar_path, pk0, msg, sizeof(msg)) == 0);
    assert(strstr(msg, "升级成功") != NULL);
    assert(strstr(msg, "已清理 16 项旧排查开关") != NULL);
    for (size_t i = 0; i < n_retired; i++) {
        snprintf(fpath, sizeof(fpath), "%s/%s", cl_dir, retired_flags[i]);
        assert(stat(fpath, &st) != 0);
    }
    for (size_t i = 0; i < n_preserved; i++) {
        snprintf(fpath, sizeof(fpath), "%s/%s", cl_dir, preserved_flags[i]);
        assert(stat(fpath, &st) == 0);
        read_file_str(fpath, buf, sizeof(buf));
        assert(strcmp(buf, "KEEP") == 0);
    }

    /* 5) 无旧排查开关残留时再次升级：成功提示保持清爽，不附多余清理文案 */
    tfd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(tfd >= 0);
    tar_append_entry(tfd, "touareg_netd", '0', "NETD_V3", strlen("NETD_V3"));
    tar_append_entry(tfd, "version.txt", '0', "v24.3.3\n", strlen("v24.3.3\n"));
    tar_append_entry(tfd, "manifest.sha256", '0', man_targeted_v3, strlen(man_targeted_v3));
    tar_append_entry(tfd, "manifest.sha256.sig", '0', sig_targeted_v3, strlen(sig_targeted_v3));
    tar_finish(tfd);
    close(tfd);
    assert(ota_apply_tar_with_key(root, tar_path, pk0, msg, sizeof(msg)) == 0);
    assert(strstr(msg, "升级成功") != NULL);

    /* 6) Issue #32 平滑迁移：v24.x 同时开着 v23_mode + gles60_mode 时自动迁出 v23_idle；
     *    仅有 gles60_mode 而无 v23_mode 时绝不盲目迁出 v23_idle */
    {
        char f_v23[448], f_old[448], f_idle[448];
        snprintf(f_v23, sizeof(f_v23), "%s/v23_mode", cl_dir);
        snprintf(f_old, sizeof(f_old), "%s/gles60_mode", cl_dir);
        snprintf(f_idle, sizeof(f_idle), "%s/v23_idle", cl_dir);

        /* 6a) v23_mode + gles60_mode（无 v23_idle） -> 自动迁出 v23_idle 并清理 gles60_mode */
        unlink(f_idle);
        write_file_str(f_v23, "1\n", 2);
        write_file_str(f_old, "1\n", 2);
        assert(ota_cleanup_retired_flags(root) == 1);
        assert(stat(f_old, &st) != 0);
        assert(stat(f_idle, &st) == 0);

        /* 6b) 仅 gles60_mode（无 v23_mode、无 v23_idle） -> 仅清理 gles60_mode，不建 v23_idle */
        unlink(f_v23);
        unlink(f_idle);
        write_file_str(f_old, "1\n", 2);
        assert(ota_cleanup_retired_flags(root) == 1);
        assert(stat(f_old, &st) != 0);
        assert(stat(f_idle, &st) != 0);
    }
    assert(strstr(msg, "已清理") == NULL);

    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", root);
    if (system(cmd) != 0) {}
}

static void test_ota_backup_manifest_count_limits(void) {
    char root[] = "/tmp/touareg_ota_cnt_XXXXXX";
    assert(mkdtemp(root) != NULL);

    char man_path[448], fpath[448], sha[65], buf[2048];
    snprintf(man_path, sizeof(man_path), "%s/backup.manifest", root);
    ota_set_t set;

    /* Populate valid backed-up files for every slot in OTA_ALLOWLIST */
    int n_slots = 0;
    int len = snprintf(buf, sizeof(buf), "prev_version=v25.4\nformat=2\n");
    for (int i = 0; OTA_ALLOWLIST[i].name; ++i) {
        snprintf(fpath, sizeof(fpath), "%s/%s", root, OTA_ALLOWLIST[i].name);
        write_file_str(fpath, "SLOT_DATA", 9);
        assert(t_sha256_file(fpath, sha) == 0);
        len += snprintf(buf + len, sizeof(buf) - (size_t)len, "%s\nsha256=%s\n", OTA_ALLOWLIST[i].name, sha);
        n_slots++;
    }
    len += snprintf(buf + len, sizeof(buf) - (size_t)len, "count=%d\n", n_slots);

    /* 1) Valid full-allowlist manifest (all slots) fits comfortably in 2048 B buffer */
    write_file_str(man_path, buf, (size_t)len);
    assert(ota_load_set(root, &set, 1) == n_slots);

    /* 2) Valid 1-slot manifest succeeds */
    snprintf(buf, sizeof(buf), "prev_version=v25.4\nformat=2\ntouareg_netd\nsha256=%s\ncount=1\n", sha);
    write_file_str(man_path, buf, strlen(buf));
    assert(ota_load_set(root, &set, 1) == 1);

    /* 3) Multi-digit count=10..32 parses cleanly (rejected only for mismatched slot count, no overflow)
     *    and malformed / out-of-range values are strictly rejected. */
    const char *bad_counts[] = {"0", "01", "-1", "33", "2x", "10", "32", "999999999999999999", ""};
    for (size_t i = 0; i < sizeof(bad_counts) / sizeof(bad_counts[0]); ++i) {
        snprintf(buf, sizeof(buf), "prev_version=v25.4\nformat=2\ntouareg_netd\nsha256=%s\ncount=%s\n",
                 sha, bad_counts[i]);
        write_file_str(man_path, buf, strlen(buf));
        assert(ota_load_set(root, &set, 1) == -1);
    }

    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", root);
    if (system(cmd) != 0) {}
}

static void test_ota_oversized_tar_rejected(void) {
    char root[] = "/tmp/touareg_ota_big_XXXXXX";
    assert(mkdtemp(root) != NULL);
    char tar_path[448], msg[256];
    snprintf(tar_path, sizeof(tar_path), "%s/huge.tar", root);
    int fd = open(tar_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(fd >= 0);
    assert(ftruncate(fd, (off_t)(OTA_MAX_BYTES + 512u)) == 0);
    close(fd);
    assert(ota_verify_tar_with_keys(root, tar_path, OTA_TRUSTED_PUBKEYS, OTA_PUBKEY_SLOT_COUNT, msg, sizeof(msg)) == -4);
    unlink(tar_path);
    rmdir(root);
}

int main(void) {
    test_sha256_and_ed25519_vectors();
    test_diag_sanitize();
    test_ota_octal_overflow();
    test_ota_oversized_tar_rejected();
    test_ota_signature_and_security();
    test_ota_dual_pubkey_and_zero_write();
    test_ota_batch_rollback_and_tx_safety();
    test_ota_cleanup_retired_flags();
    test_ota_backup_manifest_count_limits();
    puts("test_ota: ALL PASSED");
    return 0;
}
