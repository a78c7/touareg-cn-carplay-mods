/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * ota_util.h — Pure-C SHA-256, allowlisted POSIX tar offline OTA installer/rollback,
 * and sanitized diagnostic bundle helper for touareg_netd (MH2p QNX 6.6 ARMv7).
 *
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial License 1.0.0 + LICENSE.ADDITIONAL-TERMS.md
 * FREE & OPEN SOURCE — STRICTLY PROHIBITED FOR COMMERCIAL SALE.
 */
#ifndef TOUAREG_OTA_UTIL_H
#define TOUAREG_OTA_UTIL_H

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ed25519_verify.h"
#include "ota_pubkey.h"

/* ==================== Minimal Pure-C SHA-256 (FIPS 180-4) ==================== */

typedef struct {
    uint32_t h[8];
    uint64_t bits;
    uint8_t  buf[64];
    size_t   idx;
} t_sha256_t;

static const uint32_t T_SHA_K[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};

static inline uint32_t t_rotr32(uint32_t x, unsigned n) { return (x >> n) | (x << (32u - n)); }

static void t_sha256_block(t_sha256_t *s, const uint8_t b[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)b[i * 4] << 24) | ((uint32_t)b[i * 4 + 1] << 16) |
               ((uint32_t)b[i * 4 + 2] << 8) | (uint32_t)b[i * 4 + 3];
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = t_rotr32(w[i - 15], 7) ^ t_rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = t_rotr32(w[i - 2], 17) ^ t_rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = s->h[0], bb = s->h[1], c = s->h[2], d = s->h[3];
    uint32_t e = s->h[4], f = s->h[5], g = s->h[6], hh = s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = t_rotr32(e, 6) ^ t_rotr32(e, 11) ^ t_rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = hh + S1 + ch + T_SHA_K[i] + w[i];
        uint32_t S0 = t_rotr32(a, 2) ^ t_rotr32(a, 13) ^ t_rotr32(a, 22);
        uint32_t maj = (a & bb) ^ (a & c) ^ (bb & c);
        uint32_t t2 = S0 + maj;
        hh = g; g = f; f = e; e = d + t1;
        d = c; c = bb; bb = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += bb; s->h[2] += c; s->h[3] += d;
    s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += hh;
}

static void t_sha256_init(t_sha256_t *s) {
    s->h[0] = 0x6a09e667u; s->h[1] = 0xbb67ae85u; s->h[2] = 0x3c6ef372u; s->h[3] = 0xa54ff53au;
    s->h[4] = 0x510e527fu; s->h[5] = 0x9b05688cu; s->h[6] = 0x1f83d9abu; s->h[7] = 0x5be0cd19u;
    s->bits = 0; s->idx = 0;
}

static void t_sha256_update(t_sha256_t *s, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    s->bits += (uint64_t)len * 8ULL;
    while (len > 0) {
        size_t take = 64 - s->idx;
        if (take > len) take = len;
        memcpy(s->buf + s->idx, p, take);
        s->idx += take; p += take; len -= take;
        if (s->idx == 64) { t_sha256_block(s, s->buf); s->idx = 0; }
    }
}

static void t_sha256_final_hex(t_sha256_t *s, char out_hex[65]) {
    s->buf[s->idx++] = 0x80;
    if (s->idx > 56) {
        memset(s->buf + s->idx, 0, 64 - s->idx);
        t_sha256_block(s, s->buf);
        s->idx = 0;
    }
    memset(s->buf + s->idx, 0, 56 - s->idx);
    for (int i = 0; i < 8; i++) s->buf[56 + i] = (uint8_t)(s->bits >> (56 - i * 8));
    t_sha256_block(s, s->buf);
    static const char hx[] = "0123456789abcdef";
    for (int i = 0; i < 8; i++) {
        for (int j = 7; j >= 0; j--) {
            out_hex[i * 8 + (7 - j)] = hx[(s->h[i] >> (j * 4)) & 0xFu];
        }
    }
    out_hex[64] = '\0';
}

static ssize_t ota_read_eintr(int fd, void *buf, size_t n) {
    ssize_t r;
    do {
        r = read(fd, buf, n);
    } while (r < 0 && errno == EINTR);
    return r;
}

static ssize_t ota_read_exact(int fd, void *buf, size_t n) {
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < n) {
        ssize_t r = ota_read_eintr(fd, p + got, n - got);
        if (r < 0) return -1;
        if (r == 0) return (got == 0) ? 0 : -1;
        got += (size_t)r;
    }
    return (ssize_t)got;
}

static int t_sha256_file(const char *path, char out_hex[65]) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    t_sha256_t st;
    t_sha256_init(&st);
    uint8_t buf[8192];
    ssize_t r;
    while ((r = ota_read_eintr(fd, buf, sizeof(buf))) > 0) t_sha256_update(&st, buf, (size_t)r);
    close(fd);
    if (r < 0) return -1;
    t_sha256_final_hex(&st, out_hex);
    return 0;
}

/* ==================== Allowlisted Offline OTA (.tar) Engine ==================== */

#define OTA_MAX_BYTES (6u * 1024u * 1024u)

typedef struct {
    const char *name;     /* exact entry name inside OTA .tar */
    const char *rel_dst;  /* relative path under app_root (default "/mnt/app") */
    mode_t      mode;
} ota_slot_t;

static const ota_slot_t OTA_ALLOWLIST[] = {
    { "cl_render",          "eso/bin/apps/cluster/cl_render",      0755 },
    { "clusterd",           "eso/bin/apps/cluster/clusterd",       0755 },
    { "cl_probe.so",        "eso/bin/apps/cluster/cl_probe.so",    0755 },
    { "touareg_netd",       "eso/bin/apps/wifi_dev/touareg_netd",  0755 },
    { "VWClusterNav_v6.jar","eso/hmi/lsd/jars/VWClusterNav_v6.jar",0644 },
    { "VWPopupFilter.jar",  "eso/hmi/lsd/jars/VWPopupFilter.jar",  0644 },
    { "VWVoiceClimate.jar","eso/hmi/lsd/jars/VWVoiceClimate.jar",0644 },
    { "vw_homekit",        "eso/bin/vw_homekit",                 0755 },
    { NULL, NULL, 0 }
};

#define OTA_MAX_SLOTS (sizeof(OTA_ALLOWLIST) / sizeof(OTA_ALLOWLIST[0]))

/* 已退役的历史 A/B 排查及旧版方向盘按键标志文件白名单（无 8080 UI 入口，OTA 落盘及开机迁移自动清理防残留污染；
 * 绝不纳入仍在 8080 UI 使用或用户自主配置的现役开关，如 v23_rate10 / v23_fps20 /
 * v23_mode / v23_idle / dash_overlay / offroad_auto / v23_rate60 / v23_no_white_shield / auto_ss_off / turn_360_on / radar_360_on /
 * siri_short / disable / safe_mode） */
static const char *const OTA_RETIRED_CLUSTER_FLAGS[] = {
    "v23_always_clear",
    "v23_gl_finish",
    "v23_no_gl_finish",
    "v23_map_rgba32",
    "v23_force_zerocopy",
    "v23_no_zerocopy",
    "v23_map_roi",
    "v23_nvwsi_fifo",
    "v23_no_nvwsi_fifo",
    "v23_no_fifo",
    "v23_force_vis0",
    "v23_keep_vis1",
    "gles60_mode",
    "zoom_flip",
    "switch_off",
    "ud_theme",
    NULL
};

/* 清理 cluster/ 目录下已退役的历史排查开关，返回实际删除的文件数；
 * 若老版本（v24.x）同时开启了 v23_mode 与旧版 gles60_mode 且尚未建立 v23_idle，
 * 在删除 gles60_mode 前静默迁移生成 v23_idle（Issue #32），确保无流待机皮肤平滑过渡不丢失。 */
static int ota_cleanup_retired_flags(const char *app_root) {
    if (!app_root || !app_root[0]) return 0;
    {
        char p_v23[512], p_old[512], p_idle[512];
        int n1 = snprintf(p_v23, sizeof(p_v23), "%s/eso/bin/apps/cluster/v23_mode", app_root);
        int n2 = snprintf(p_old, sizeof(p_old), "%s/eso/bin/apps/cluster/gles60_mode", app_root);
        int n3 = snprintf(p_idle, sizeof(p_idle), "%s/eso/bin/apps/cluster/v23_idle", app_root);
        if (n1 > 0 && (size_t)n1 < sizeof(p_v23) &&
            n2 > 0 && (size_t)n2 < sizeof(p_old) &&
            n3 > 0 && (size_t)n3 < sizeof(p_idle) &&
            access(p_v23, F_OK) == 0 &&
            access(p_old, F_OK) == 0 &&
            access(p_idle, F_OK) != 0) {
            int ifd = open(p_idle, O_WRONLY | O_CREAT | O_EXCL, 0644);
            if (ifd >= 0) close(ifd);
        }
    }
    int removed = 0;
    for (int i = 0; OTA_RETIRED_CLUSTER_FLAGS[i]; i++) {
        char path[512];
        int n = snprintf(path, sizeof(path), "%s/eso/bin/apps/cluster/%s",
                         app_root, OTA_RETIRED_CLUSTER_FLAGS[i]);
        if (n > 0 && (size_t)n < sizeof(path) && unlink(path) == 0) {
            removed++;
        }
    }
    return removed;
}

static int ota_copy_atomic(const char *src, const char *dst, mode_t mode) {
    int sfd = open(src, O_RDONLY);
    if (sfd < 0) return -1;
    char tmp[512];
    int tn = snprintf(tmp, sizeof(tmp), "%s.new", dst);
    if (tn <= 0 || (size_t)tn >= sizeof(tmp)) { close(sfd); return -1; }
    int dfd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (dfd < 0) { close(sfd); return -1; }
    uint8_t buf[8192];
    ssize_t r;
    int ok = 1;
    while ((r = ota_read_eintr(sfd, buf, sizeof(buf))) > 0) {
        size_t off = 0;
        while (off < (size_t)r) {
            ssize_t w = write(dfd, buf + off, (size_t)r - off);
            if (w < 0) {
                if (errno == EINTR) continue;
                ok = 0; break;
            }
            if (w == 0) { ok = 0; break; }
            off += (size_t)w;
        }
        if (!ok) break;
    }
    if (r < 0) ok = 0;
    if (ok) {
        if (fchmod(dfd, mode) != 0 || fsync(dfd) != 0) ok = 0;
    }
    close(sfd);
    if (close(dfd) != 0) ok = 0;
    if (!ok) { unlink(tmp); return -1; }
    if (rename(tmp, dst) != 0) { unlink(tmp); return -1; }
    return 0;
}

static int ota_write_atomic(const char *dst, const void *data, size_t len, mode_t mode) {
    char tmp[512];
    int tn = snprintf(tmp, sizeof(tmp), "%s.new", dst);
    if (tn <= 0 || (size_t)tn >= sizeof(tmp)) return -1;
    int dfd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (dfd < 0) return -1;
    const uint8_t *p = (const uint8_t *)data;
    size_t off = 0;
    int ok = 1;
    while (off < len) {
        ssize_t w = write(dfd, p + off, len - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            ok = 0; break;
        }
        if (w == 0) { ok = 0; break; }
        off += (size_t)w;
    }
    if (ok) {
        if (fchmod(dfd, mode) != 0 || fsync(dfd) != 0) ok = 0;
    }
    if (close(dfd) != 0) ok = 0;
    if (!ok) { unlink(tmp); return -1; }
    if (rename(tmp, dst) != 0) { unlink(tmp); return -1; }
    return 0;
}

static int ota_tar_octal(const uint8_t *p, size_t n, size_t *out) {
    size_t v = 0;
    size_t i = 0;
    while (i < n && (p[i] == ' ' || p[i] == '\0')) i++;
    if (i == n) { *out = 0; return 0; }
    for (; i < n && p[i] != '\0' && p[i] != ' '; i++) {
        if (p[i] < '0' || p[i] > '7') return -1;
        if (v > (SIZE_MAX >> 3)) return -1; /* Prevent 32-bit size_t wraparound on ARMv7 */
        v = (v << 3) | (size_t)(p[i] - '0');
    }
    *out = v;
    return 0;
}

static int ota_tar_chksum_ok(const uint8_t hdr[512]) {
    size_t want = 0;
    if (ota_tar_octal(hdr + 148, 8, &want) != 0) return 0;
    size_t usum = 0;
    for (int i = 0; i < 512; i++) usum += (i >= 148 && i < 156) ? ' ' : (size_t)hdr[i];
    return usum == want;
}

static int ota_manifest_lookup(const char *manifest, const char *name, char want_hex[65]) {
    const char *p = manifest;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t ll = nl ? (size_t)(nl - p) : strlen(p);
        if (ll > 65) {
            int okhex = 1;
            for (int i = 0; i < 64; i++) {
                if (!isxdigit((unsigned char)p[i])) { okhex = 0; break; }
            }
            if (okhex && (p[64] == ' ' || p[64] == '\t')) {
                const char *fn = p + 64;
                while (fn < p + ll && (*fn == ' ' || *fn == '\t' || *fn == '*')) fn++;
                size_t fnl = (size_t)(p + ll - fn);
                while (fnl > 0 && (fn[fnl - 1] == '\r' || fn[fnl - 1] == ' ')) fnl--;
                if (fnl == strlen(name) && memcmp(fn, name, fnl) == 0) {
                    for (int i = 0; i < 64; i++) want_hex[i] = (char)tolower((unsigned char)p[i]);
                    want_hex[64] = '\0';
                    return 1;
                }
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    return 0;
}

static int ota_hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int ota_parse_sig_hex(const char *txt, size_t len, uint8_t sig[64]) {
    size_t i = 0;
    while (i < len && (txt[i] == ' ' || txt[i] == '\t' || txt[i] == '\r' || txt[i] == '\n')) i++;
    if (len - i < 128) return -1;
    for (int b = 0; b < 64; b++) {
        int hi = ota_hex_nibble(txt[i + (size_t)b * 2]);
        int lo = ota_hex_nibble(txt[i + (size_t)b * 2 + 1]);
        if (hi < 0 || lo < 0) return -1;
        sig[b] = (uint8_t)((hi << 4) | lo);
    }
    i += 128;
    while (i < len) {
        if (txt[i] != ' ' && txt[i] != '\t' && txt[i] != '\r' && txt[i] != '\n') return -1;
        i++;
    }
    return 0;
}

typedef struct {
    char   manifest[8192];
    size_t manifest_len;
    char   ver_txt[64];
    size_t ver_len;
    int    has_ver;
    int    signed_ok;
    int    present[OTA_MAX_SLOTS];
    int    count_files;
} ota_verified_meta_t;

static int ota_pubkey_is_nonzero(const uint8_t pk[32]) {
    uint8_t acc = 0;
    for (int i = 0; i < 32; i++) acc |= pk[i];
    return acc != 0;
}

static int ota_verify_sig_with_keys(const uint8_t sig_raw[64],
                                    const uint8_t *manifest, size_t manifest_len,
                                    const ota_pubkey_slot_t *keys, size_t nkeys) {
    if (!keys || nkeys == 0) return -1;
    for (size_t i = 0; i < nkeys; i++) {
        if (!keys[i].active) continue;
        if (!ota_pubkey_is_nonzero(keys[i].pubkey)) continue;
        if (t_ed25519_verify(sig_raw, manifest, manifest_len, keys[i].pubkey) == 0) {
            return 0;
        }
    }
    return -1;
}

/* 阶段 1（纯内存零写 eMMC 验签与完整性校验）：
 *   - Pass 1：校验 tar 头校验和、禁止目录/符号链接/路径穿越/白名单外/重复项，读取元数据到内存；
 *   - Pass 1.5：校验多槽 Ed25519 签名（或本机 allow_unsigned_ota 调试标记）、manifest 非空无 NUL、
 *               version.txt SHA-256 及各白名单组件哈希存在性；
 *   - Pass 1.6：在内存中流式校验每个待装组件的 SHA-256（全程 0 字节写入 eMMC，且不删除 tar_path）。
 * 返回 0 表示通过（若 out_meta 非 NULL 则回填解析出的元数据）；失败返回负错误码。 */
static int ota_verify_tar_internal(const char *app_root, const char *tar_path,
                                   const ota_pubkey_slot_t *keys, size_t nkeys,
                                   ota_verified_meta_t *meta, char *msg, size_t msz) {
    if (!app_root || !tar_path || !meta || !msg || msz == 0) return -1;
    memset(meta, 0, sizeof(*meta));

    int fd = open(tar_path, O_RDONLY);
    if (fd < 0) { snprintf(msg, msz, "无法打开升级包"); return -1; }
    struct stat tar_st;
    if (fstat(fd, &tar_st) != 0 || !S_ISREG(tar_st.st_mode)) {
        close(fd);
        snprintf(msg, msz, "无法读取升级包属性");
        return -1;
    }
    if (tar_st.st_size < 0 || (uint64_t)tar_st.st_size > (uint64_t)OTA_MAX_BYTES) {
        close(fd);
        snprintf(msg, msz, "升级包体积超过限制（上限 6 MB）");
        return -4;
    }
    size_t tar_size = (size_t)tar_st.st_size;

    int has_manifest = 0;
    char sig_txt[256];
    size_t sig_len = 0;
    int has_sig = 0;
    sig_txt[0] = '\0';

    uint8_t hdr[512];
    uint8_t io_buf[8192];
    int err = 0;
    size_t pos = 0;

    /* Pass 1: tar 结构校验 + 读取元数据到内存（0 字节写盘） */
    for (;;) {
        ssize_t r = ota_read_exact(fd, hdr, 512);
        if (r == 0) break;
        if (r != 512) { snprintf(msg, msz, "升级包格式损坏（头截断）"); err = -2; break; }
        pos += 512;
        int all_zero = 1;
        for (int i = 0; i < 512; i++) if (hdr[i] != 0) { all_zero = 0; break; }
        if (all_zero) break;
        if (!ota_tar_chksum_ok(hdr)) { snprintf(msg, msz, "升级包 tar 校验和无效"); err = -3; break; }

        char raw_name[101];
        memcpy(raw_name, hdr, 100);
        raw_name[100] = '\0';
        const char *name = raw_name;
        if (strncmp(name, "./", 2) == 0) name += 2;
        uint8_t tf = hdr[156];
        size_t fsz = 0;
        if (ota_tar_octal(hdr + 124, 12, &fsz) != 0 || fsz > OTA_MAX_BYTES) {
            snprintf(msg, msz, "升级包文件大小非法"); err = -4; break;
        }
        if (tf == '5') {
            if (strcmp(name, ".") != 0 && strcmp(name, "./") != 0 && name[0] != '\0') {
                snprintf(msg, msz, "升级包不允许包含子目录：%s", name); err = -5; break;
            }
            continue;
        }
        if (tf != '0' && tf != '\0') {
            snprintf(msg, msz, "升级包拒绝非普通文件（禁止符号链接/特殊节点）"); err = -6; break;
        }
        if (!name[0] || strchr(name, '/') != NULL || strstr(name, "..") != NULL) {
            snprintf(msg, msz, "升级包包含非法路径：%s", name); err = -7; break;
        }

        int slot_idx = -1;
        int is_manifest = (strcmp(name, "manifest.sha256") == 0);
        int is_sig = (strcmp(name, "manifest.sha256.sig") == 0);
        int is_ver = (strcmp(name, "version.txt") == 0);
        if (!is_manifest && !is_sig && !is_ver) {
            for (int i = 0; OTA_ALLOWLIST[i].name; i++) {
                if (strcmp(OTA_ALLOWLIST[i].name, name) == 0) { slot_idx = i; break; }
            }
            if (slot_idx < 0) {
                snprintf(msg, msz, "升级包包含未授权白名单外文件：%s", name); err = -8; break;
            }
            if (meta->present[slot_idx]) {
                snprintf(msg, msz, "升级包包含重复组件：%s", name); err = -8; break;
            }
        } else if ((is_manifest && has_manifest) || (is_sig && has_sig) || (is_ver && meta->has_ver)) {
            snprintf(msg, msz, "升级包包含重复元数据：%s", name); err = -8; break;
        }

        size_t pad = (512 - (fsz & 511u)) & 511u;
        if (pos > tar_size || fsz + pad > tar_size - pos) {
            snprintf(msg, msz, "升级包截断"); err = -14; break;
        }

        if (is_manifest || is_sig || is_ver) {
            char *dstb = is_manifest ? meta->manifest : (is_sig ? sig_txt : meta->ver_txt);
            size_t cap = is_manifest ? sizeof(meta->manifest) : (is_sig ? sizeof(sig_txt) : sizeof(meta->ver_txt));
            if (fsz >= cap) { snprintf(msg, msz, "清单或签名文件过大"); err = -9; break; }
            size_t got = 0;
            while (got < fsz) {
                ssize_t k = ota_read_eintr(fd, dstb + got, fsz - got);
                if (k <= 0) { err = -10; break; }
                got += (size_t)k;
            }
            dstb[got] = '\0';
            if (err) { snprintf(msg, msz, "读取清单或签名失败"); break; }
            if (pad > 0) {
                uint8_t skip[512];
                if (ota_read_exact(fd, skip, pad) != (ssize_t)pad) { snprintf(msg, msz, "升级包截断"); err = -14; break; }
            }
            if (is_manifest) { meta->manifest_len = got; has_manifest = 1; }
            else if (is_sig) { sig_len = got; has_sig = 1; }
            else { meta->ver_len = got; meta->has_ver = 1; }
        } else {
            if (lseek(fd, (off_t)(fsz + pad), SEEK_CUR) == (off_t)-1) {
                snprintf(msg, msz, "升级包定位失败"); err = -14; break;
            }
            meta->present[slot_idx] = 1;
            meta->count_files++;
        }
        pos += fsz + pad;
    }

    if (!err && meta->count_files == 0) { snprintf(msg, msz, "升级包中无任何可更新组件"); err = -15; }
    if (!err && (!has_manifest || meta->manifest_len == 0)) { snprintf(msg, msz, "升级包缺少 manifest.sha256 校验清单"); err = -16; }

    /* Pass 1.5: 多槽 Ed25519 验签 + manifest / version.txt 完整性校验（0 字节写 eMMC） */
    if (!err) {
        char dev_flag[384];
        snprintf(dev_flag, sizeof(dev_flag), "%s/eso/bin/apps/wifi_dev/allow_unsigned_ota", app_root);
        struct stat dst_dev;
        int allow_unsigned = (stat(dev_flag, &dst_dev) == 0 && S_ISREG(dst_dev.st_mode));
        if (!allow_unsigned || has_sig) {
            uint8_t sig_raw[64];
            if (!has_sig || sig_len == 0) {
                snprintf(msg, msz, "升级包缺少官方 Ed25519 签名（manifest.sha256.sig）");
                err = -21;
            } else if (ota_parse_sig_hex(sig_txt, sig_len, sig_raw) != 0) {
                snprintf(msg, msz, "升级包签名格式非法");
                err = -22;
            } else if (ota_verify_sig_with_keys(sig_raw, (const uint8_t *)meta->manifest,
                                                meta->manifest_len, keys, nkeys) != 0) {
                snprintf(msg, msz, "升级包 Ed25519 签名校验失败（非官方包或已被篡改）");
                err = -23;
            } else {
                meta->signed_ok = 1;
            }
        }
    }
    if (!err && memchr(meta->manifest, '\0', meta->manifest_len) != NULL) {
        snprintf(msg, msz, "manifest.sha256 包含非法空字节");
        err = -16;
    }
    if (!err && meta->has_ver) {
        char want_vhex[65], got_vhex[65];
        if (!ota_manifest_lookup(meta->manifest, "version.txt", want_vhex)) {
            snprintf(msg, msz, "manifest.sha256 缺少 version.txt 哈希");
            err = -17;
        } else {
            t_sha256_t vst;
            t_sha256_init(&vst);
            t_sha256_update(&vst, meta->ver_txt, meta->ver_len);
            t_sha256_final_hex(&vst, got_vhex);
            if (strcmp(want_vhex, got_vhex) != 0) {
                snprintf(msg, msz, "version.txt SHA-256 校验不匹配");
                err = -18;
            }
        }
    }
    if (!err) {
        for (int i = 0; OTA_ALLOWLIST[i].name; i++) {
            char want_hex[65];
            if (!meta->present[i]) {
                if (ota_manifest_lookup(meta->manifest, OTA_ALLOWLIST[i].name, want_hex)) {
                    snprintf(msg,msz,"升级包缺少签名清单中的组件"); err=-17; break;
                }
                continue;
            }
            if (!ota_manifest_lookup(meta->manifest, OTA_ALLOWLIST[i].name, want_hex)) {
                snprintf(msg, msz, "manifest.sha256 缺少 %s 哈希", OTA_ALLOWLIST[i].name);
                err = -17; break;
            }
        }
    }

    /* Pass 1.6: 内存中流式核对全部白名单组件 SHA-256，确保损坏/被篡改的二进制绝不触发 mount rw / 写 eMMC */
    if (!err) {
        if (lseek(fd, 0, SEEK_SET) == (off_t)-1) {
            snprintf(msg, msz, "无法重读升级包"); err = -12;
        }
    }
    if (!err) {
        for (;;) {
            ssize_t r = ota_read_exact(fd, hdr, 512);
            if (r == 0) break;
            if (r != 512) { snprintf(msg, msz, "升级包格式损坏（头截断）"); err = -2; break; }
            int all_zero = 1;
            for (int i = 0; i < 512; i++) if (hdr[i] != 0) { all_zero = 0; break; }
            if (all_zero) break;

            char raw_name[101];
            memcpy(raw_name, hdr, 100);
            raw_name[100] = '\0';
            const char *name = raw_name;
            if (strncmp(name, "./", 2) == 0) name += 2;
            uint8_t tf = hdr[156];
            size_t fsz = 0;
            if (ota_tar_octal(hdr + 124, 12, &fsz) != 0 || fsz > OTA_MAX_BYTES) {
                snprintf(msg, msz, "升级包文件大小非法"); err = -4; break;
            }
            if (tf == '5') continue;
            size_t pad = (512 - (fsz & 511u)) & 511u;

            int slot_idx = -1;
            for (int i = 0; OTA_ALLOWLIST[i].name; i++) {
                if (strcmp(OTA_ALLOWLIST[i].name, name) == 0) { slot_idx = i; break; }
            }
            if (slot_idx < 0) {
                if (lseek(fd, (off_t)(fsz + pad), SEEK_CUR) == (off_t)-1) {
                    snprintf(msg, msz, "升级包定位失败"); err = -14; break;
                }
                continue;
            }

            t_sha256_t cst;
            t_sha256_init(&cst);
            size_t rem = fsz;
            while (rem > 0) {
                size_t want = rem < sizeof(io_buf) ? rem : sizeof(io_buf);
                ssize_t k = ota_read_eintr(fd, io_buf, want);
                if (k <= 0) { err = -12; break; }
                t_sha256_update(&cst, io_buf, (size_t)k);
                rem -= (size_t)k;
            }
            if (err) { snprintf(msg, msz, "校验升级包内容失败"); break; }
            if (pad > 0) {
                uint8_t skip[512];
                if (ota_read_exact(fd, skip, pad) != (ssize_t)pad) { snprintf(msg, msz, "升级包截断"); err = -14; break; }
            }

            char want_hex[65], got_hex[65];
            t_sha256_final_hex(&cst, got_hex);
            if (!ota_manifest_lookup(meta->manifest, OTA_ALLOWLIST[slot_idx].name, want_hex)) {
                snprintf(msg, msz, "manifest.sha256 缺少 %s 哈希", OTA_ALLOWLIST[slot_idx].name);
                err = -17; break;
            }
            if (strcmp(want_hex, got_hex) != 0) {
                snprintf(msg, msz, "%s SHA-256 校验不匹配（包可能损坏或被篡改）", OTA_ALLOWLIST[slot_idx].name);
                err = -18; break;
            }
        }
    }

    close(fd);
    return err;
}

/* 独立公开接口：在内存盘完成 tar 结构、双槽 Ed25519 签名、manifest 与逐文件 SHA-256 校验，
 * 全程 0 字节写入 eMMC 且不删除 tar_path，供 touareg_netd 在 mount_app_rw() 前先验签。 */
OTA_MAYBE_UNUSED static int ota_verify_tar_with_keys(const char *app_root, const char *tar_path,
                                                     const ota_pubkey_slot_t *keys, size_t nkeys,
                                                     char *msg, size_t msz) {
    ota_verified_meta_t *meta = (ota_verified_meta_t *)calloc(1, sizeof(*meta));
    if (!meta) {
        if (msg && msz > 0) snprintf(msg, msz, "内存不足");
        return -1;
    }
    int rc = ota_verify_tar_internal(app_root, tar_path, keys, nkeys, meta, msg, msz);
    free(meta);
    if (rc == 0 && msg && msz > 0) snprintf(msg, msz, "升级包验签通过");
    return rc;
}

/* Append-only slot indices preserve the six-member legacy TAR layout. */
enum { OTA_VOICE = 6, OTA_HOME = 7 };
static int ota_installed(const char *root, int idx) {
    char path[512];
    int n=snprintf(path,sizeof(path),"%s/%s",root,OTA_ALLOWLIST[idx].rel_dst);
    struct stat st;
    return n>0 && (size_t)n<sizeof(path) && !lstat(path,&st) && S_ISREG(st.st_mode) && st.st_size>0;
}

/* Never replace slot 99 if files are left over from an interrupted or third-party install. */
static int ota_voice_registered(const char *root) {
    char path[512], line[2048];
    snprintf(path,sizeof(path),"%s/eso/hmi/lsd/config/bundles.properties",root);
    FILE *fp=fopen(path,"r");
    if (!fp) return 0;
    int name=0, activator=0, startup=0, bad=0;
    while (fgets(line,sizeof(line),fp)) {
        if (!strchr(line,'\n') && !feof(fp)) { bad=1; break; }
        char *w=line;
        for (const char *r=line; *r; r++) if (!isspace((unsigned char)*r)) *w++=*r;
        *w=0;
        if (!strncmp(line,"Bundle.Name.99=",15)) {
            name++;
            if (strcmp(line+15,"VWVoiceClimate") && strcmp(line+15,"VWVoiceClimate.jar")) bad=1;
        } else if (!strncmp(line,"Bundle.Activator.99=",20)) {
            activator++;
            if (strcmp(line+20,"vwvc.Activator")) bad=1;
        } else if (!strncmp(line,"Bundle.Startup.Lateload=",24)) {
            const char *v=line+24;
            while (*v) {
                size_t len=strcspn(v,",");
                if (len==2 && v[0]=='9' && v[1]=='9') startup++;
                v+=len;
                if (*v) v++;
            }
        }
    }
    if (ferror(fp)) bad=1;
    fclose(fp);
    return !bad && name==1 && activator==1 && startup==1;
}

static int ota_pair_ready(const char *root) {
    return ota_installed(root,OTA_VOICE) && ota_installed(root,OTA_HOME) && ota_voice_registered(root);
}

static int ota_pair_check(const char *root, const int *present, char *msg, size_t msz) {
    if (!present[OTA_VOICE] && !present[OTA_HOME]) return 0;
    if (present[OTA_VOICE] && present[OTA_HOME] && ota_pair_ready(root)) return 0;
    snprintf(msg,msz,"Siri 和家庭控车需要成套安装，未改动。请核对完整 U 盘安装或选择兼容包");
    return -26;
}

/* 判断该白名单槽位是否允许在本机覆盖更新：
 *   1) 仅覆盖车机已安装的普通文件（不越权新增未装组件）；
 *   2) 保护单装弹窗屏蔽（未装 VWClusterNav_v6.jar）的车主：v25.0 起弹窗屏蔽已并入 Bundle 97，
 *      OTA 包内的 VWPopupFilter.jar 为过渡空壳；仅当车机已装 VWClusterNav_v6.jar 时才允许覆盖。 */
static int ota_slot_eligible(const char *app_root, const ota_verified_meta_t *meta, int idx) {
    if (!app_root || !meta || !meta->present[idx]) return 0;
    char dst[512];
    int dn = snprintf(dst, sizeof(dst), "%s/%s", app_root, OTA_ALLOWLIST[idx].rel_dst);
    if (dn <= 0 || (size_t)dn >= sizeof(dst)) return 0;
    struct stat dst_st;
    if (lstat(dst, &dst_st) != 0 || !S_ISREG(dst_st.st_mode)) return 0;
    if (strcmp(OTA_ALLOWLIST[idx].name, "VWPopupFilter.jar") == 0) {
        char nav_dst[512];
        int nn = snprintf(nav_dst, sizeof(nav_dst), "%s/eso/hmi/lsd/jars/VWClusterNav_v6.jar", app_root);
        if (nn <= 0 || (size_t)nn >= sizeof(nav_dst)) return 0;
        struct stat nav_st;
        if (stat(nav_dst, &nav_st) != 0 || !S_ISREG(nav_st.st_mode)) return 0;
    }
    return 1;
}

/* 清理单个 OTA 备份目录（按白名单文件名逐一删除再 rmdir，绝不触碰目录外文件） */
static void ota_cleanup_dir(const char *dir) {
    if (!dir || !dir[0]) return;
    char p[540];
    snprintf(p, sizeof(p), "%s/backup.manifest", dir);
    unlink(p);
    snprintf(p, sizeof(p), "%s/backup.manifest.new", dir);
    unlink(p);
    for (int i = 0; OTA_ALLOWLIST[i].name; i++) {
        snprintf(p, sizeof(p), "%s/%s", dir, OTA_ALLOWLIST[i].name);
        unlink(p);
        snprintf(p, sizeof(p), "%s/%s.new", dir, OTA_ALLOWLIST[i].name);
        unlink(p);
    }
    rmdir(dir);
}

/* The journal names one immutable preimage (backup for update, undo for rollback).
 * Never write the live set until every member of the preimage has been verified. */
typedef struct {
    int selected[OTA_MAX_SLOTS];
    char digest[OTA_MAX_SLOTS][65];
    char version[64];
    int set_version;
} ota_set_t;

static int ota_pending(const char *root) {
    char p[512];
    snprintf(p, sizeof(p), "%s/eso/bin/apps/.ota_pending", root);
    return access(p, F_OK) == 0 || errno != ENOENT;
}

static int ota_load_set(const char *dir, ota_set_t *set, int recovery);

static int ota_save_set(const char *root, const char *dir, const int *selected) {
    char path[512], dest[512], manifest[2048], version[64] = "";
    snprintf(path, sizeof(path), "%s/eso/bin/apps/wifi_dev/ota_version", root);
    FILE *fp = fopen(path, "r");
    if (fp) {
        int ok = fgets(version, sizeof(version), fp) != NULL && !ferror(fp);
        fclose(fp);
        if (!ok || strlen(version) == sizeof(version)-1) return -1;
        version[strcspn(version, "\r\n")] = 0;
    } else if (errno != ENOENT) return -1;
    ota_cleanup_dir(dir);
    if (mkdir(dir, 0755) != 0) return -1;
    int len = snprintf(manifest, sizeof(manifest), "prev_version=%s\nformat=2\n", version);
    int count = 0;
    for (int i = 0; OTA_ALLOWLIST[i].name; ++i) {
        if (!selected[i]) continue;
        const ota_slot_t *slot = &OTA_ALLOWLIST[i];
        char before[65], after[65];
        snprintf(path, sizeof(path), "%s/%s", root, slot->rel_dst);
        snprintf(dest, sizeof(dest), "%s/%s", dir, slot->name);
        if (t_sha256_file(path, before) || ota_copy_atomic(path, dest, slot->mode) ||
            t_sha256_file(dest, after) || strcmp(before, after)) return -1;
        int n = snprintf(manifest + len, sizeof(manifest)-len, "%s\nsha256=%s\n", slot->name, after);
        if (n <= 0 || (size_t)n >= sizeof(manifest)-len) return -1;
        len += n;
        count++;
    }
    if (!count) return -1;
    int n = snprintf(manifest + len, sizeof(manifest)-len, "count=%d\n", count);
    if (n <= 0 || (size_t)n >= sizeof(manifest)-len) return -1;
    snprintf(dest, sizeof(dest), "%s/backup.manifest", dir);
    if (ota_write_atomic(dest, manifest, (size_t)(len+n), 0644)) return -1;
    ota_set_t check;
    return ota_load_set(dir, &check, 1) == count ? 0 : -1;
}

static int ota_load_set(const char *dir, ota_set_t *set, int recovery) {
    char path[512], line[128];
    memset(set, 0, sizeof(*set));
    snprintf(path, sizeof(path), "%s/backup.manifest", dir);
    FILE *fp = fopen(path, "r");
    if (!fp && (recovery || errno != ENOENT)) return -1;
    int hashed = 0, count = 0, expected = -1, last = -1, bad = 0;
    if (fp) {
        while (fgets(line, sizeof(line), fp)) {
            if (!strchr(line, '\n') || expected >= 0) { bad = 1; break; }
            line[strcspn(line, "\r\n")] = 0;
            if (!strncmp(line, "prev_version=", 13) && !set->set_version && !count && strlen(line+13)<sizeof(set->version)) {
                strcpy(set->version, line+13);
                set->set_version = 1;
            } else if (!strcmp(line,"format=2") && !hashed && !count) {
                hashed = 1;
            } else if (hashed && !strncmp(line,"sha256=",7) && last >= 0 && strlen(line+7)==64) {
                memcpy(set->digest[last], line+7, 65);
                last = -1;
            } else if (hashed && !strncmp(line, "count=", 6) && line[6] >= '1' && line[6] <= '9') {
                char *ep = NULL;
                long v = strtol(line + 6, &ep, 10);
                if (!ep || *ep || v < 1 || v > 32) { bad = 1; break; }
                expected = (int)v;
            } else {
                int i = 0;
                while (OTA_ALLOWLIST[i].name && strcmp(line, OTA_ALLOWLIST[i].name)) i++;
                if (!OTA_ALLOWLIST[i].name || set->selected[i] || (hashed && last >= 0)) { bad=1; break; }
                set->selected[i] = 1;
                last = i;
                count++;
            }
        }
        if (ferror(fp)) bad = 1;
        fclose(fp);
        if (bad || !count || !set->set_version || (recovery && !hashed) ||
            (hashed && (last >= 0 || count != expected))) return -1;
    }
    /* Pre-manifest installations only have allowlisted regular files. */
    for (int i = 0; OTA_ALLOWLIST[i].name; ++i) {
        struct stat st;
        snprintf(path, sizeof(path), "%s/%s", dir, OTA_ALLOWLIST[i].name);
        if (!set->set_version && stat(path,&st)==0 && S_ISREG(st.st_mode)) {
            set->selected[i]=1;
            count++;
        }
        if (!set->selected[i]) continue;
        char digest[65];
        if (stat(path,&st) || !S_ISREG(st.st_mode) || st.st_size<=0 ||
            t_sha256_file(path, digest) || (hashed && strcmp(digest,set->digest[i]))) return -1;
        memcpy(set->digest[i], digest, 65);
    }
    return count ? count : -1;
}

static int ota_restore_set(const char *root, const char *dir, const ota_set_t *set) {
    char src[512], dst[512], hash[65];
    for (int i=0; OTA_ALLOWLIST[i].name; ++i) {
        if (!set->selected[i]) continue;
        snprintf(src,sizeof(src),"%s/%s",dir,OTA_ALLOWLIST[i].name);
        snprintf(dst,sizeof(dst),"%s/%s",root,OTA_ALLOWLIST[i].rel_dst);
        if (t_sha256_file(dst,hash)==0 && !strcmp(hash,set->digest[i])) continue;
        if (ota_copy_atomic(src,dst,OTA_ALLOWLIST[i].mode) || t_sha256_file(dst,hash) ||
            strcmp(hash,set->digest[i])) return -1;
    }
    if (!set->set_version) return 0;
    snprintf(dst,sizeof(dst),"%s/eso/bin/apps/wifi_dev/ota_version",root);
    if (!set->version[0]) return unlink(dst)==0 || errno==ENOENT ? 0 : -1;
    FILE *fp=fopen(dst,"r");
    if (fp) {
        char current[66];
        int same=fgets(current,sizeof(current),fp) && !strcmp(set->version,current);
        fclose(fp);
        if (same) return 0;
    }
    return ota_write_atomic(dst,set->version,strlen(set->version),0644);
}

static int ota_journal(const char *root, const char *kind) {
    char p[512];
    snprintf(p,sizeof(p),"%s/eso/bin/apps/.ota_pending",root);
    sync();
    int rc = kind ? ota_write_atomic(p,kind,strlen(kind),0600) : unlink(p);
    sync();
    return rc;
}

/* Failed attempts must not consume the last usable rollback. No component is
 * changed here. A stranded previous directory can be selected on the next retry. */
static int ota_reinstate_backup(const char *root) {
    char active[384], prev[400], discarded[400];
    snprintf(active,sizeof(active),"%s/eso/bin/apps/.ota_backup",root);
    snprintf(prev,sizeof(prev),"%s.prev",active);
    snprintf(discarded,sizeof(discarded),"%s.new",active);
    if (access(prev,F_OK)!=0) return errno==ENOENT ? 0 : -1;
    ota_cleanup_dir(discarded);
    int moved=rename(active,discarded)==0;
    if (!moved && errno!=ENOENT) return -1;
    if (rename(prev,active)) {
        if (moved) (void)rename(discarded,active);
        return -1;
    }
    if (moved) ota_cleanup_dir(discarded);
    return 0;
}

/* Recovery is idempotent. If storage still fails, retain the journal and block new updates. */
static int ota_recover(const char *root) {
    char p[512], kind[16];
    snprintf(p,sizeof(p),"%s/eso/bin/apps/.ota_pending",root);
    FILE *fp=fopen(p,"r");
    if (!fp) return -1;
    int ok=fgets(kind,sizeof(kind),fp)!=NULL;
    fclose(fp);
    if (!ok || (strcmp(kind,"backup") && strcmp(kind,"undo"))) return -1;
    snprintf(p,sizeof(p),"%s/eso/bin/apps/.ota_%s",root,kind);
    ota_set_t old;
    if (ota_load_set(p,&old,1)<0 || ota_restore_set(root,p,&old) || ota_journal(root,NULL)) return -1;
    if (!strcmp(kind,"undo")) ota_cleanup_dir(p);
    else if (ota_reinstate_backup(root)) return -1;
    return 0;
}

/* 验签并原子安装多槽公钥签名保护的离线 OTA .tar 升级包：
 *   Pass 1/1.5/1.6：纯内存验签与逐文件 SHA-256 校验（失败 0 字节写 eMMC）；
 *   目标预检：至少匹配 1 个车机已安装组件，否则拒绝返回 -24（绝不清空旧备份或误写 ota_version）；
 *   Pass 2：解包至 .ota_stage 并复核落盘 SHA-256；
 *   Phase 3：在临时 .ota_backup.new/ 完整备份本批目标并原子写 backup.manifest 后再切换覆盖 .ota_backup/
 *            （备份中途失败不毁原有合法回滚备份） -> 逐个原子替换，若任一组件替换失败自动回滚并原子落盘 ota_version。
 * Caller is responsible for mounting app_root rw before and ro after. */
static int ota_apply_tar_with_keys(const char *app_root, const char *tar_path,
                                   const ota_pubkey_slot_t *keys, size_t nkeys,
                                   char *msg, size_t msz) {
    ota_verified_meta_t *meta = (ota_verified_meta_t *)calloc(1, sizeof(*meta));
    if (!meta) {
        if (msg && msz > 0) snprintf(msg, msz, "内存不足");
        unlink(tar_path);
        return -1;
    }

    int err = ota_verify_tar_internal(app_root, tar_path, keys, nkeys, meta, msg, msz);
    if (err != 0) {
        free(meta);
        unlink(tar_path);
        return err;
    }

    if (ota_pending(app_root)) {
        snprintf(msg, msz, "检测到未完成的更新，请先在停车后点回滚恢复");
        free(meta);
        unlink(tar_path);
        return -25;
    }
    if (ota_pair_check(app_root,meta->present,msg,msz)) {
        free(meta); unlink(tar_path); return -26;
    }
    /* 目标存在性预检：若包内全部组件在车机均未安装（或仅含需受保护跳过的过渡空壳），立即拒绝返回 -24 */
    int match_count = 0;
    for (int i = 0; OTA_ALLOWLIST[i].name; i++) {
        if (ota_slot_eligible(app_root, meta, i)) match_count++;
    }
    if (match_count == 0) {
        snprintf(msg, msz, "升级包未匹配到车机已安装组件，未执行更新");
        free(meta);
        unlink(tar_path);
        return -24;
    }

    char stage_dir[320], bak_dir[320];
    snprintf(stage_dir, sizeof(stage_dir), "%s/eso/bin/apps/.ota_stage", app_root);
    snprintf(bak_dir, sizeof(bak_dir), "%s/eso/bin/apps/.ota_backup", app_root);

    /* Pass 2: 验签通过后解包到 .ota_stage 并复核落盘 SHA-256 */
    mkdir(stage_dir, 0755);
    int fd = open(tar_path, O_RDONLY);
    if (fd < 0) {
        snprintf(msg, msz, "无法重读升级包");
        err = -12;
    }
    if (!err) {
        uint8_t hdr[512];
        uint8_t io_buf[8192];
        for (;;) {
            ssize_t r = ota_read_exact(fd, hdr, 512);
            if (r == 0) break;
            if (r != 512) { snprintf(msg, msz, "升级包格式损坏（头截断）"); err = -2; break; }
            int all_zero = 1;
            for (int i = 0; i < 512; i++) if (hdr[i] != 0) { all_zero = 0; break; }
            if (all_zero) break;

            char raw_name[101];
            memcpy(raw_name, hdr, 100);
            raw_name[100] = '\0';
            const char *name = raw_name;
            if (strncmp(name, "./", 2) == 0) name += 2;
            uint8_t tf = hdr[156];
            size_t fsz = 0;
            if (ota_tar_octal(hdr + 124, 12, &fsz) != 0 || fsz > OTA_MAX_BYTES) {
                snprintf(msg, msz, "升级包文件大小非法"); err = -4; break;
            }
            if (tf == '5') continue;
            size_t pad = (512 - (fsz & 511u)) & 511u;

            int slot_idx = -1;
            for (int i = 0; OTA_ALLOWLIST[i].name; i++) {
                if (strcmp(OTA_ALLOWLIST[i].name, name) == 0) { slot_idx = i; break; }
            }
            if (slot_idx < 0) {
                if (lseek(fd, (off_t)(fsz + pad), SEEK_CUR) == (off_t)-1) {
                    snprintf(msg, msz, "升级包定位失败"); err = -14; break;
                }
                continue;
            }

            char outp[512];
            snprintf(outp, sizeof(outp), "%s/%s", stage_dir, name);
            int ofd = open(outp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
            if (ofd < 0) { snprintf(msg, msz, "无法创建暂存文件"); err = -11; break; }
            size_t rem = fsz;
            while (rem > 0) {
                size_t want = rem < sizeof(io_buf) ? rem : sizeof(io_buf);
                ssize_t k = ota_read_eintr(fd, io_buf, want);
                if (k <= 0) { err = -12; break; }
                size_t woff = 0;
                while (woff < (size_t)k) {
                    ssize_t w = write(ofd, io_buf + woff, (size_t)k - woff);
                    if (w < 0) {
                        if (errno == EINTR) continue;
                        err = -13; break;
                    }
                    if (w == 0) { err = -13; break; }
                    woff += (size_t)w;
                }
                if (err) break;
                rem -= (size_t)k;
            }
            if (close(ofd) != 0 && !err) err = -13;
            if (err) { unlink(outp); snprintf(msg, msz, "解包暂存失败"); break; }
            if (pad > 0) {
                uint8_t skip[512];
                if (ota_read_exact(fd, skip, pad) != (ssize_t)pad) { snprintf(msg, msz, "升级包截断"); err = -14; break; }
            }
        }
        close(fd);
    }

    if (!err) {
        for (int i = 0; OTA_ALLOWLIST[i].name; i++) {
            if (!meta->present[i]) continue;
            char want_hex[65], got_hex[65], sp[512];
            if (!ota_manifest_lookup(meta->manifest, OTA_ALLOWLIST[i].name, want_hex)) {
                snprintf(msg, msz, "manifest.sha256 缺少 %s 哈希", OTA_ALLOWLIST[i].name);
                err = -17; break;
            }
            snprintf(sp, sizeof(sp), "%s/%s", stage_dir, OTA_ALLOWLIST[i].name);
            if (t_sha256_file(sp, got_hex) != 0 || strcmp(want_hex, got_hex) != 0) {
                snprintf(msg, msz, "%s SHA-256 校验不匹配（包可能损坏或被篡改）", OTA_ALLOWLIST[i].name);
                err = -18; break;
            }
        }
    }

    /* Pass 3. Publish a complete, verified snapshot before touching the live files. */
    int selected[OTA_MAX_SLOTS] = {0};
    int installed = 0;
    if (!err) {
        char next[352], prev[352];
        snprintf(next,sizeof(next),"%s.new",bak_dir);
        snprintf(prev,sizeof(prev),"%s.prev",bak_dir);
        for (int i=0; OTA_ALLOWLIST[i].name; i++) {
            selected[i]=ota_slot_eligible(app_root,meta,i);
            installed += selected[i];
        }
        if (installed != match_count || ota_save_set(app_root,next,selected)) {
            err = -19;
        } else {
            /* Rescue a previous interrupted directory swap before retiring it. */
            if (access(bak_dir,F_OK)!=0 && access(prev,F_OK)==0 && rename(prev,bak_dir)) err=-19;
            if (!err) {
                ota_cleanup_dir(prev);
                int had = rename(bak_dir,prev)==0;
                if ((!had && errno!=ENOENT) || rename(next,bak_dir)) {
                    if (had) (void)rename(prev,bak_dir);
                    err=-19;
                }
            }
        }
        if (err || ota_journal(app_root,"backup")) {
            if (!err) (void)ota_reinstate_backup(app_root);
            ota_cleanup_dir(next);
            snprintf(msg,msz,"无法准备完整备份或恢复记录，未替换车机组件");
            err=-19;
        } else {
            for (int i=0; OTA_ALLOWLIST[i].name; i++) {
                if (!selected[i]) continue;
                char src[512], dst[512], want[65], got[65];
                snprintf(src,sizeof(src),"%s/%s",stage_dir,OTA_ALLOWLIST[i].name);
                snprintf(dst,sizeof(dst),"%s/%s",app_root,OTA_ALLOWLIST[i].rel_dst);
                if (ota_copy_atomic(src,dst,OTA_ALLOWLIST[i].mode) ||
                    !ota_manifest_lookup(meta->manifest,OTA_ALLOWLIST[i].name,want) ||
                    t_sha256_file(dst,got) || strcmp(want,got)) {
                    err=-20;
                    break;
                }
            }
            if (!err && meta->ver_txt[0]) {
                char vp[512];
                snprintf(vp,sizeof(vp),"%s/eso/bin/apps/wifi_dev/ota_version",app_root);
                meta->ver_txt[strcspn(meta->ver_txt,"\r\n")]=0;
                if (!meta->ver_txt[0] || ota_write_atomic(vp,meta->ver_txt,strlen(meta->ver_txt),0644))
                    err=-20;
            }
            if (!err && ota_journal(app_root,NULL)) err=-20;
            if (err) {
                int recovered = ota_recover(app_root)==0;
                snprintf(msg,msz,"%s",recovered ? "组件或版本写入失败，已自动回滚" :
                         "写入失败，恢复尚未完成。请保持停车并重试回滚，勿重启");
            } else {
                ota_cleanup_dir(prev);
            }
        }
    }

    int cleaned_flags = 0;
    if (!err && installed > 0) {
        cleaned_flags = ota_cleanup_retired_flags(app_root);
    }

    /* 清理 .ota_stage 暂存文件与升级包 */
    for (int i = 0; OTA_ALLOWLIST[i].name; i++) {
        char sp[512];
        snprintf(sp, sizeof(sp), "%s/%s", stage_dir, OTA_ALLOWLIST[i].name);
        unlink(sp);
    }
    unlink(tar_path);

    if (!err) {
        if (cleaned_flags > 0) {
            snprintf(msg, msz, "升级成功（更新 %d 项%s%s，已清理 %d 项旧排查开关），原版已自动备份，请点「软重启车机」生效",
                     installed, meta->ver_txt[0] ? " · 版本 " : "", meta->ver_txt, cleaned_flags);
        } else {
            snprintf(msg, msz, "升级成功（更新 %d 项%s%s），原版已自动备份，请点「软重启车机」生效",
                     installed, meta->ver_txt[0] ? " · 版本 " : "", meta->ver_txt);
        }
    }
    free(meta);
    return err;
}

OTA_MAYBE_UNUSED static int ota_apply_tar_with_key(const char *app_root, const char *tar_path,
                                                   const uint8_t pubkey[32], char *msg, size_t msz) {
    if (!pubkey) {
        return ota_apply_tar_with_keys(app_root, tar_path, NULL, 0, msg, msz);
    }
    ota_pubkey_slot_t single;
    single.key_id = 1u;
    single.active = 1;
    memcpy(single.pubkey, pubkey, 32);
    return ota_apply_tar_with_keys(app_root, tar_path, &single, 1, msg, msz);
}

OTA_MAYBE_UNUSED static int ota_apply_tar(const char *app_root, const char *tar_path, char *msg, size_t msz) {
    return ota_apply_tar_with_keys(app_root, tar_path,
                                   OTA_TRUSTED_PUBKEYS, OTA_PUBKEY_SLOT_COUNT, msg, msz);
}

static int ota_rollback_backup(const char *app_root, char *msg, size_t msz) {
    if (ota_pending(app_root)) {
        if (ota_recover(app_root)) {
            snprintf(msg,msz,"上次操作恢复失败，保留现场。请勿重启，检查存储和备份");
            return -1;
        }
        snprintf(msg,msz,"已撤销上次未完成的操作，请确认组件版本后再继续");
        return 0;
    }
    char backup[384], undo[384];
    snprintf(backup,sizeof(backup),"%s/eso/bin/apps/.ota_backup",app_root);
    snprintf(undo,sizeof(undo),"%s/eso/bin/apps/.ota_undo",app_root);
    if (access(backup,F_OK)!=0 && errno==ENOENT) (void)ota_reinstate_backup(app_root);
    ota_set_t target;
    int n = ota_load_set(backup,&target,0);
    if (n < 0) {
        snprintf(msg,msz,"备份缺失、清单不完整或校验失败，未执行回滚");
        return -3;
    }
    if (ota_pair_check(app_root,target.selected,msg,msz)) return -26;
    if (ota_save_set(app_root,undo,target.selected) || ota_journal(app_root,"undo")) {
        snprintf(msg,msz,"无法保存当前组件，已取消回滚");
        return -1;
    }
    if (ota_restore_set(app_root,backup,&target) || ota_journal(app_root,NULL)) {
        int ok=ota_recover(app_root)==0;
        snprintf(msg,msz,"%s",ok ? "回滚失败，已恢复操作前的组件和版本" :
                 "回滚未完成，请保持停车并重试回滚，勿重启");
        return -1;
    }
    ota_cleanup_dir(undo);
    snprintf(msg,msz,"已回滚 %d 个核心组件%s%s，请点「软重启车机」生效",
             n,target.version[0] ? " · 恢复版本 " : "",target.version);
    return 0;
}

/* ==================== Sanitized Diagnostic Line Filter ==================== */

/* Case-insensitive helpers (portable pure C99 across QNX / macOS / Linux) */
static int diag_starts_ci(const char *s, const char *pfx) {
    while (*pfx) {
        if (tolower((unsigned char)*s) != tolower((unsigned char)*pfx)) return 0;
        s++; pfx++;
    }
    return 1;
}

static const char *diag_find_ci(const char *hay, const char *ndl) {
    size_t nl = strlen(ndl);
    if (!nl) return hay;
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)ndl[i])) i++;
        if (i == nl) return p;
    }
    return NULL;
}

static int diag_contains_ci(const char *hay, const char *ndl) {
    return diag_find_ci(hay, ndl) != NULL;
}

static int diag_is_mac17_sep(const char *s, char sep) {
    for (int k = 0; k < 17; k++) {
        unsigned char c = (unsigned char)s[k];
        if (!c) return 0;
        if ((k % 3) == 2) {
            if (c != (unsigned char)sep) return 0;
        } else {
            if (!isxdigit(c)) return 0;
        }
    }
    return 1;
}

/* 若超长单行截断落在 UTF-8 多字节字符中间，回退到完整字符边界 */
static size_t diag_utf8_trim_incomplete(const char *s, size_t n) {
    if (n == 0) return 0;
    size_t i = n;
    while (i > 0 && (((unsigned char)s[i - 1]) & 0xC0u) == 0x80u) i--;
    if (i == 0) return n;
    unsigned char lead = (unsigned char)s[i - 1];
    size_t need = 1;
    if ((lead & 0x80u) == 0) need = 1;
    else if ((lead & 0xE0u) == 0xC0u) need = 2;
    else if ((lead & 0xF0u) == 0xE0u) need = 3;
    else if ((lead & 0xF8u) == 0xF0u) need = 4;
    if (n - (i - 1) < need) return i - 1;
    return n;
}

static void diag_finalize_line(char *dst, size_t cap, size_t di, int had_nl) {
    if (cap == 0) return;
    if (di >= cap) di = cap - 1;
    di = diag_utf8_trim_incomplete(dst, di);
    if (had_nl && (di == 0 || dst[di - 1] != '\n')) {
        if (di + 1 >= cap && cap >= 2) {
            di = diag_utf8_trim_incomplete(dst, cap - 2);
        }
        if (di + 1 < cap) {
            dst[di++] = '\n';
        }
    }
    dst[di] = '\0';
}

static int diag_is_bonjour_hard_stop(unsigned char c) {
    return c == '\n' || c == '\r' || c == '\t' ||
           c == ':' || c == '=' || c == ';' || c == ',' ||
           c == '[' || c == ']' || c == '<' || c == '>' ||
           c == '"' || c == '|' || c == '/' || c == '{' || c == '}';
}

static int diag_is_bonjour_stopword(const char *w, size_t len) {
    static const char *const stops[] = {
        "resolved", "to", "from", "for", "on", "in", "at", "via", "host", "peer",
        "service", "svc", "found", "added", "removed", "registered", "browsing",
        "connecting", "connected", "query", "answer", "ptr", "srv", "txt",
        "mdns", "bonjour", "airplay", "carplay", "client", "server", "device",
        "target", "name", "of", "with", "by", "is", "was", "as", NULL
    };
    for (int i = 0; stops[i]; i++) {
        size_t sl = strlen(stops[i]);
        if (sl == len) {
            size_t k = 0;
            while (k < len && tolower((unsigned char)w[k]) == (unsigned char)stops[i][k]) k++;
            if (k == len) return 1;
        }
    }
    return 0;
}

/* 回溯吸收 Bonjour DNS-SD 设备名含空格/括号前缀（如 "Zhang San's " / "Zhang San (Work) "），
 * 严守日志分隔符、时间戳/IP 与常见日志动词词边界，避免误伤前置日志标签。 */
static size_t diag_rewind_bonjour_prefix(const char *dst, size_t di, int has_svc) {
    size_t cur = di;
    size_t floor_pos = (di > 128u) ? (di - 128u) : 0u;
    int words = 0;
    while (cur > floor_pos && words < 6) {
        size_t p = cur;
        while (p > floor_pos && dst[p - 1] == ' ') p--;
        if (p == floor_pos) break;
        if (dst[p - 1] == ')') {
            size_t q = p - 1;
            int found_open = 0;
            while (q > floor_pos) {
                q--;
                unsigned char c = (unsigned char)dst[q];
                if (c == '(') { found_open = 1; break; }
                if (diag_is_bonjour_hard_stop(c) || c == ')') break;
            }
            if (!found_open) break;
            cur = q;
            words++;
            continue;
        }
        if (diag_is_bonjour_hard_stop((unsigned char)dst[p - 1]) || dst[p - 1] == '(') break;
        size_t we = p;
        if (dst[we - 1] == '\'' &&
            (we == 1 || dst[we - 2] == ' ' || diag_is_bonjour_hard_stop((unsigned char)dst[we - 2]))) {
            break;
        }
        size_t ws = we;
        int has_non_ascii = 0, has_apos = 0, has_upper = 0, has_alpha = 0, has_dot_or_dash = 0;
        while (ws > floor_pos) {
            unsigned char c = (unsigned char)dst[ws - 1];
            if (c == ' ' || c == '(' || c == ')' || diag_is_bonjour_hard_stop(c)) break;
            if (c == '\'') {
                if (ws - 1 == floor_pos || dst[ws - 2] == ' ' ||
                    dst[ws - 2] == '(' || diag_is_bonjour_hard_stop((unsigned char)dst[ws - 2])) {
                    break;
                }
                has_apos = 1;
            }
            if (c >= 0x80) has_non_ascii = 1;
            if (isupper(c)) has_upper = 1;
            if (isalpha(c)) has_alpha = 1;
            if (c == '.' || c == '-') has_dot_or_dash = 1;
            ws--;
        }
        size_t wlen = we - ws;
        if (wlen == 0) break;
        /* 不吞时间戳残片（12:00:01）、日期（2026-12-23）或纯数字 IP（10.174.189.1） */
        if (!has_alpha && !has_non_ascii &&
            (has_dot_or_dash || (ws > floor_pos && dst[ws - 1] == ':'))) {
            break;
        }
        if (diag_is_bonjour_stopword(dst + ws, wlen)) break;
        if (!has_svc && words == 0 && !has_apos && !has_non_ascii && !has_upper) break;
        cur = ws;
        words++;
    }
    while (cur < di && dst[cur] == ' ') cur++;
    return cur;
}

static int diag_is_uuid36(const char *s) {
    for (int k = 0; k < 36; k++) {
        unsigned char c = (unsigned char)s[k];
        if (!c) return 0;
        if (k == 8 || k == 13 || k == 18 || k == 23) {
            if (c != '-') return 0;
        } else {
            if (!isxdigit(c)) return 0;
        }
    }
    return 1;
}

static int diag_is_hex12(const char *s) {
    for (int k = 0; k < 12; k++) {
        unsigned char c = (unsigned char)s[k];
        if (!c || !isxdigit(c)) return 0;
    }
    return !isxdigit((unsigned char)s[12]);
}

static int diag_is_blank_rest(const char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    return *s == '\0';
}

static void diag_append_str(char *dst, size_t cap, size_t *di, const char *s) {
    for (size_t k = 0; s[k] && *di + 1 < cap; k++) dst[(*di)++] = s[k];
}

static int diag_is_word_delim(unsigned char c) {
    return !isalnum(c) && c != '_';
}

static int diag_is_local_host_char(unsigned char c) {
    return c >= 0x80 || isalnum(c) || c == '.' || c == '-' || c == '_' || c == '\\' || c == '\'';
}

/* 判断字符串是否包含 iAP2 原始十六进制字节流（4 组以上空格分隔字节，或 >=16 位连续 hex 串） */
static int diag_has_hex_dump(const char *s) {
    if (!s) return 0;
    int pairs = 0;
    for (size_t i = 0; s[i] && s[i] != '\n' && s[i] != '\r'; ) {
        if (s[i] == ' ' || s[i] == '\t') {
            i++;
            continue;
        }
        /* 跳过 0x... 标量字面量（如 cap_mask=0x...），不将其误判为原始载荷转储 */
        if (s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
            i += 2;
            while (isxdigit((unsigned char)s[i])) i++;
            pairs = 0;
            continue;
        }
        size_t j = i;
        while (isxdigit((unsigned char)s[j])) j++;
        size_t tok = j - i;
        int at_end = (!s[j] || s[j] == ' ' || s[j] == '\t' || s[j] == '\n' || s[j] == '\r' || s[j] == ',');
        if (tok == 2 && at_end) {
            pairs++;
            if (pairs >= 4) return 1;
            i = j;
            continue;
        }
        if (tok >= 16 && at_end) return 1;
        pairs = 0;
        i = (j > i) ? j : (i + 1);
    }
    return 0;
}

/* 脱敏 cl_probe.log SessionSetup pretty-print JSON 行中的 "deviceID" / "name" / 会话 UUID 等字段，
 * 避免误伤 theme_status.json 等紧凑单行 JSON 里的 "theme_name":"..." / "name":"..." 皮肤名。 */
static int diag_sanitize_json_kv_line(const char *line, const char *p, char *dst, size_t cap) {
    const char *key_out = NULL;
    const char *q = NULL;
    if (diag_starts_ci(p, "\"deviceID\"")) {
        q = p + 10;
        while (*q == ' ' || *q == '\t') q++;
        if (*q != ':') return 0;
        key_out = "deviceID";
    } else if (diag_starts_ci(p, "\"streamConnectionID\"")) {
        q = p + 20;
        while (*q == ' ' || *q == '\t') q++;
        if (*q != ':') return 0;
        key_out = "streamConnectionID";
    } else if (diag_starts_ci(p, "\"sessionCorrelationUUID\"")) {
        q = p + 24;
        while (*q == ' ' || *q == '\t') q++;
        if (*q != ':') return 0;
        key_out = "sessionCorrelationUUID";
    } else if (diag_starts_ci(p, "\"sessionUUID\"")) {
        q = p + 13;
        while (*q == ' ' || *q == '\t') q++;
        if (*q != ':') return 0;
        key_out = "sessionUUID";
    } else if (diag_starts_ci(p, "\"screenUUID\"")) {
        q = p + 12;
        while (*q == ' ' || *q == '\t') q++;
        if (*q != ':') return 0;
        key_out = "screenUUID";
    } else if (diag_starts_ci(p, "\"macAddress\"") || diag_starts_ci(p, "\"btMacAddress\"")) {
        /* 无冒号写法（1472A1C07100）不会命中下面的冒号 MAC 规则 */
        size_t kl = diag_starts_ci(p, "\"macAddress\"") ? 12 : 14;
        q = p + kl;
        while (*q == ' ' || *q == '\t') q++;
        if (*q != ':') return 0;
        q++;
        while (*q == ' ' || *q == '\t') q++;
        if (*q != '"' || !diag_is_hex12(q + 1)) return 0;
        key_out = (kl == 12) ? "macAddress" : "btMacAddress";
    } else if (diag_starts_ci(p, "\"name\"")) {
        /* 仅匹配独立缩进行且冒号前带空白的 Apple ASPrintF 风格 `"name" : "..."`，
         * 不碰紧凑 JSON `"name":"..."` 及 `"theme_name":"..."`。 */
        q = p + 6;
        if (*q != ' ' && *q != '\t') return 0;
        while (*q == ' ' || *q == '\t') q++;
        if (*q != ':') return 0;
        q++;
        while (*q == ' ' || *q == '\t') q++;
        if (*q != '"') return 0;
        key_out = "name";
    } else {
        return 0;
    }

    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r' ||
                       line[len - 1] == ' ' || line[len - 1] == '\t')) {
        len--;
    }
    int has_comma = (len > 0 && line[len - 1] == ',');
    int indent = (int)(p - line);
    if (indent > 64) indent = 64;
    snprintf(dst, cap, "%.*s\"%s\" : \"[REDACTED]\"%s\n",
             indent, line, key_out, has_comma ? "," : "");
    return 1;
}

/* Redact sensitive lines (Wi-Fi PSK/SSID, PIN, SSH keys, nav destination/road names,
 * AirPlay device name/deviceID/hostnames, HomeKit UUID/setup_hash, IPv6 fe80, MACs, VIN/phone)
 * into dst. Owners must still inspect exports before sharing. */
static void diag_sanitize_line(const char *line, char *dst, size_t cap) {
    if (!cap) return;
    size_t in_len = strlen(line);
    int had_nl = (in_len > 0 && line[in_len - 1] == '\n');
    static const char *nav_empty_ok_prefixes[] = {
        "destination:s:", "current_road:s:", "slot_0_road:s:", "slot_0_description:s:", NULL
    };
    static const char *redact_prefixes[] = {
        "psk=", "ssid=", "password=", "pin=", "token=", "vin=", NULL
    };
    const char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    for (int i = 0; nav_empty_ok_prefixes[i]; i++) {
        if (diag_starts_ci(p, nav_empty_ok_prefixes[i])) {
            size_t plen = strlen(nav_empty_ok_prefixes[i]);
            if (diag_is_blank_rest(p + plen)) {
                snprintf(dst, cap, "%s", line);
                diag_finalize_line(dst, cap, strlen(dst), had_nl);
                return;
            }
            int indent = (int)(p - line);
            if (indent > 64) indent = 64;
            snprintf(dst, cap, "%.*s%s[REDACTED]\n", indent, line, nav_empty_ok_prefixes[i]);
            diag_finalize_line(dst, cap, strlen(dst), 1);
            return;
        }
    }
    for (int i = 0; redact_prefixes[i]; i++) {
        if (diag_starts_ci(p, redact_prefixes[i])) {
            int indent = (int)(p - line);
            if (indent > 64) indent = 64;
            snprintf(dst, cap, "%.*s%s[REDACTED]\n", indent, line, redact_prefixes[i]);
            diag_finalize_line(dst, cap, strlen(dst), 1);
            return;
        }
    }
    /* Routing text can be present in any maneuver slot and in historical logs.
     * Preserve empty slots untouched; redact non-empty free-form descriptions. */
    if (diag_starts_ci(p, "slot_")) {
        const char *q = p + 5;
        while (isdigit((unsigned char)*q)) q++;
        const char *sep = strchr(q, ':');
        if (q > p + 5 && *q == '_' && sep && sep - p < 48 && diag_starts_ci(sep, ":s:")) {
            if (diag_is_blank_rest(sep + 3)) {
                snprintf(dst, cap, "%s", line);
                diag_finalize_line(dst, cap, strlen(dst), had_nl);
                return;
            }
            int indent = (int)(p - line);
            if (indent > 64) indent = 64;
            snprintf(dst, cap, "%.*s%.*s[REDACTED]\n", indent, line, (int)(sep - p) + 3, p);
            diag_finalize_line(dst, cap, strlen(dst), 1);
            return;
        }
    }
    if (diag_contains_ci(line, "in_payload (RG)") || diag_contains_ci(line, "in_payload (first-seen)")) {
        const char *tag = diag_contains_ci(line, "in_payload (first-seen)")
            ? "in_payload (first-seen)" : "in_payload (RG)";
        const char *seq = strstr(line, "seq=");
        size_t n = seq ? strspn(seq + 4, "0123456789") : 0;
        if (n && n <= 8) snprintf(dst, cap, "%s [REDACTED] seq=%.*s\n", tag, (int)n, seq + 4);
        else snprintf(dst, cap, "%s [REDACTED]\n", tag);
        diag_finalize_line(dst, cap, strlen(dst), 1);
        return;
    }
    if (diag_contains_ci(line, "in_payload") || diag_contains_ci(line, "out_payload")) {
        const char *pl = diag_find_ci(line, "in_payload");
        if (!pl) pl = diag_find_ci(line, "out_payload");
        const char *colon = pl ? strchr(pl, ':') : NULL;
        if (colon && colon - line < 160) {
            snprintf(dst, cap, "%.*s: [REDACTED]\n", (int)(colon - line), line);
        } else {
            snprintf(dst, cap, "%s [REDACTED]\n",
                     diag_contains_ci(line, "out_payload") ? "out_payload" : "in_payload");
        }
        diag_finalize_line(dst, cap, strlen(dst), 1);
        return;
    }
    /* iAP2 敏感原始载荷十六进制转储：0x1d01(Identify) / 0xaa01(MFi 证书) / 0xaa03(认证签名)
     * / 0x4e09(手机名) / 0x4e0b(精确时间/时区) / 0x4e0e(MAC+24hex 标识)；保留不含 hex 载荷的元数据行 */
    {
        static const char *iap2_sens_ids[] = {
            "0x1d01", "0xaa01", "0xaa03", "0x4e09", "0x4e0b", "0x4e0e", NULL
        };
        for (int k = 0; iap2_sens_ids[k]; k++) {
            const char *hit = diag_find_ci(line, iap2_sens_ids[k]);
            if (hit) {
                const char *colon = strchr(hit, ':');
                if (colon && diag_has_hex_dump(colon + 1)) {
                    size_t pref = (size_t)(colon - line);
                    if (pref > 160) pref = 160;
                    snprintf(dst, cap, "%.*s: [REDACTED]\n", (int)pref, line);
                    diag_finalize_line(dst, cap, strlen(dst), 1);
                    return;
                }
            }
        }
    }
    if (diag_contains_ci(line, "IDENTIFY(cinemo) orig")) {
        snprintf(dst, cap, "IDENTIFY(cinemo) orig [REDACTED]\n");
        diag_finalize_line(dst, cap, strlen(dst), 1);
        return;
    }
    if (diag_contains_ci(line, "IdentificationRejected")) {
        snprintf(dst, cap, "IdentificationRejected [REDACTED]\n");
        diag_finalize_line(dst, cap, strlen(dst), 1);
        return;
    }
    if (diag_sanitize_json_kv_line(line, p, dst, cap)) {
        diag_finalize_line(dst, cap, strlen(dst), 1);
        return;
    }
    /* clusterd.log: [ts] auto va N (app=<导航App名> nav=M) 隐藏导航 App 明文 */
    {
        const char *av = diag_find_ci(line, "auto va ");
        const char *ap = av ? strstr(av, "(app=") : NULL;
        if (ap) {
            const char *val = ap + 5;
            const char *end = strstr(val, " nav=");
            if (!end) end = strchr(val, ')');
            if (end && end > val) {
                snprintf(dst, cap, "%.*s[REDACTED]%s", (int)(val - line), line, end);
                diag_finalize_line(dst, cap, strlen(dst), had_nl);
                return;
            }
        }
    }
    /* clusterd.log: resumed guidance: next maneuver now "<路名>" side N（保留日志前缀与 side） */
    {
        const char *m = line;
        while (*m && !diag_starts_ci(m, "next maneuver now \"")) m++;
        if (*m) {
            const char *road = m + 19;
            const char *end = diag_find_ci(road, "\" side ");
            size_t n = end ? strspn(end + 7, "-0123456789") : 0;
            if (end == road) {
                snprintf(dst, cap, "%s", line);
                diag_finalize_line(dst, cap, strlen(dst), had_nl);
            } else if (n) {
                snprintf(dst, cap, "%.*s[REDACTED]\" side %.*s\n", (int)(road - line), line, (int)n, end + 7);
                diag_finalize_line(dst, cap, strlen(dst), 1);
            } else {
                snprintf(dst, cap, "%.*s[REDACTED]\"\n", (int)(road - line), line);
                diag_finalize_line(dst, cap, strlen(dst), 1);
            }
            return;
        }
    }
    /* Redact inline sensitive markers (case-insensitive) */
    static const char *sensitive_ci[] = {
        "psk=", "pin=", "x-pin:", "password=", "token=", "private key", "ssh-ed25519", "chacha", "vin=",
        "street=", "road=", "road:s:", "description:s:", "destination:s:", "exit_info:s:",
        "position \"", "destination=", "position=", "turnto ", "voice [", "voice reply=",
        /* Older MediaBridge logs have bare values, spaces, and arbitrary file paths. */
        "mediabridge: track [", "mediabridge: cover [", "mediabridge: wired carplay session token changed",
        "song=", "artist=", "title=", "album=", " cover=/",
        "latitude=", "longitude=", "passphrase=", "authorization:",
        "cookie:", "set-cookie:", "$gpgga", "$gngga", "$bdgga", "$gbgga", "$gprmc", "$gnrmc", NULL
    };
    for (int i = 0; sensitive_ci[i]; i++) {
        if (diag_contains_ci(line, sensitive_ci[i])) {
            snprintf(dst, cap, "[REDACTED SENSITIVE LINE]\n");
            diag_finalize_line(dst, cap, strlen(dst), 1);
            return;
        }
    }
    /* 行内独立 ssid= 脱敏（词边界守卫，避免子串误伤 bssid=） */
    for (const char *sp = line; *sp; sp++) {
        if (diag_starts_ci(sp, "ssid=") &&
            (sp == line || (!isalnum((unsigned char)sp[-1]) && sp[-1] != '_'))) {
            snprintf(dst, cap, "[REDACTED SENSITIVE LINE]\n");
            diag_finalize_line(dst, cap, strlen(dst), 1);
            return;
        }
    }
    /* Copy line while masking inline identifiers without destroying diagnostic context:
     * - Inline/compact JSON "macAddress"/"btMacAddress"/"deviceID"
     * - Device ("...") / connecting to iPhone: <name>
     * - name='...' / name="..." / hostname= / uniqueID= / addr= / sessionUUID= / BTmacAddress= / usbdnet_mac= / mac=<12hex>
     * - [MDNS] setup hash sh=<base64> (never touching dash.state sh=)
     * - *.local / *.local. hostnames including space/paren Bonjour prefixes (preserving touareg.local)
     * - IPv6 link-local fe80::... (preserving optional %iface)
     * - 36-char RFC4122 UUIDs, 17-char colon/hyphen MACs, 17-char VINs (upper/lower), 11-digit CN phone numbers */
    int is_mdns_line = diag_contains_ci(line, "[MDNS]") || diag_contains_ci(line, "setup_hash");
    size_t di = 0;
    for (size_t i = 0; line[i] && di + 1 < cap; ) {
        /* 0) Inline/compact JSON "macAddress" / "btMacAddress" / "deviceID" / stream & session UUIDs : "..." */
        if (line[i] == '"') {
            size_t jkl = 0;
            if (diag_starts_ci(line + i, "\"macAddress\"")) jkl = 12;
            else if (diag_starts_ci(line + i, "\"btMacAddress\"")) jkl = 14;
            else if (diag_starts_ci(line + i, "\"deviceID\"")) jkl = 10;
            else if (diag_starts_ci(line + i, "\"streamConnectionID\"")) jkl = 20;
            else if (diag_starts_ci(line + i, "\"sessionCorrelationUUID\"")) jkl = 24;
            else if (diag_starts_ci(line + i, "\"sessionUUID\"")) jkl = 13;
            else if (diag_starts_ci(line + i, "\"screenUUID\"")) jkl = 12;
            if (jkl > 0) {
                size_t q = i + jkl;
                while (line[q] == ' ' || line[q] == '\t') q++;
                if (line[q] == ':') {
                    q++;
                    while (line[q] == ' ' || line[q] == '\t') q++;
                    if (line[q] == '"') {
                        for (size_t c = i; c <= q && di + 1 < cap; c++) dst[di++] = line[c];
                        diag_append_str(dst, cap, &di, "[REDACTED]");
                        size_t j = q + 1;
                        while (line[j] && line[j] != '\n' && line[j] != '\r') {
                            if (line[j] == '\\' && line[j + 1] && line[j + 1] != '\n' && line[j + 1] != '\r') {
                                j += 2;
                                continue;
                            }
                            if (line[j] == '"') {
                                if (di + 1 < cap) dst[di++] = '"';
                                j++;
                                break;
                            }
                            j++;
                        }
                        i = j;
                        continue;
                    }
                }
            }
        }
        /* 1) Device ("...") */
        if (diag_starts_ci(line + i, "Device (\"") &&
            (i == 0 || diag_is_word_delim((unsigned char)line[i - 1]))) {
            diag_append_str(dst, cap, &di, "Device (\"[REDACTED]\")");
            size_t j = i + 9;
            while (line[j] && line[j] != '\n' && line[j] != '\r') {
                if (line[j] == '\\' && line[j + 1] && line[j + 1] != '\n' && line[j + 1] != '\r') {
                    j += 2;
                    continue;
                }
                if (line[j] == '"' && line[j + 1] == ')') { j += 2; break; }
                j++;
            }
            i = j;
            continue;
        }
        /* 2) connecting to iPhone: <name> */
        if (diag_starts_ci(line + i, "connecting to iPhone:") &&
            (i == 0 || diag_is_word_delim((unsigned char)line[i - 1]))) {
            diag_append_str(dst, cap, &di, "connecting to iPhone: [REDACTED]");
            size_t j = i + 21;
            while (line[j] == ' ' || line[j] == '\t') j++;
            while (line[j] && line[j] != '\n' && line[j] != '\r' &&
                   line[j] != ',' && line[j] != ';' && line[j] != '(' && line[j] != ')') {
                j++;
            }
            i = j;
            continue;
        }
        /* 3) Key=value inline redactions (word-bounded) */
        if (i == 0 || diag_is_word_delim((unsigned char)line[i - 1])) {
            static const char *kv_keys[] = {
                "sessionCorrelationUUID=", "streamConnectionID=",
                "BTmacAddress=", "usbdnet_mac=", "sessionUUID=", "uniqueID=",
                "hostname=", "addr=", "name=", "odometer=", "odo=", NULL
            };
            int matched_kv = 0;
            for (int k = 0; kv_keys[k]; k++) {
                size_t kl = strlen(kv_keys[k]);
                if (diag_starts_ci(line + i, kv_keys[k])) {
                    /* name= 仅脱敏带引号的值（如 sloginfo name='...' / name="..."），避免误伤内部状态字段；
                     * addr=0x... 内存指针地址放行以保留崩溃排查线索。 */
                    const char *v = line + i + kl;
                    if (strcmp(kv_keys[k], "name=") == 0 && *v != '\'' && *v != '"') break;
                    if (strcmp(kv_keys[k], "addr=") == 0 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) break;
                    for (size_t c = 0; c < kl && di + 1 < cap; c++) dst[di++] = line[i + c];
                    size_t j = i + kl;
                    if (line[j] == '\'' || line[j] == '"') {
                        char qch = line[j++];
                        if (di + 1 < cap) dst[di++] = qch;
                        diag_append_str(dst, cap, &di, "[REDACTED]");
                        while (line[j] && line[j] != '\n' && line[j] != '\r') {
                            if (line[j] == '\\' && line[j + 1] && line[j + 1] != '\n' && line[j + 1] != '\r') {
                                j += 2;
                                continue;
                            }
                            if (line[j] == qch) {
                                /* 兼容英文设备名内部撇号（如 name='John's iPhone' / name='O'Neil'） */
                                if (qch == '\'' && isalnum((unsigned char)line[j + 1])) {
                                    j++;
                                    continue;
                                }
                                break;
                            }
                            j++;
                        }
                        if (line[j] == qch) {
                            if (di + 1 < cap) dst[di++] = qch;
                            j++;
                        }
                    } else {
                        diag_append_str(dst, cap, &di, "[REDACTED]");
                        while (line[j] && !isspace((unsigned char)line[j]) &&
                               line[j] != ',' && line[j] != ';' && line[j] != ')' && line[j] != ']') {
                            j++;
                        }
                    }
                    i = j;
                    matched_kv = 1;
                    break;
                }
            }
            if (matched_kv) continue;
            /* 3a) vwcn.log "dash: odometer <number>" (space-separated odometer value) */
            if (diag_starts_ci(line + i, "odometer ") && isdigit((unsigned char)line[i + 9])) {
                diag_append_str(dst, cap, &di, "odometer [REDACTED]");
                size_t j = i + 9;
                while (isdigit((unsigned char)line[j]) || line[j] == '.') j++;
                i = j;
                continue;
            }
            /* 3a2) session=<token>=6+ / pairing=<token>=6+（保留 session=1 等短整型状态） */
            if (diag_starts_ci(line + i, "session=") || diag_starts_ci(line + i, "pairing=")) {
                size_t kl = 8;
                size_t j = i + kl;
                if (line[j] == '\'' || line[j] == '"') {
                    char qch = line[j++];
                    size_t vs = j;
                    while (line[j] && line[j] != qch && line[j] != '\n' && line[j] != '\r') j++;
                    if (j - vs >= 6) {
                        for (size_t c = 0; c < kl && di + 1 < cap; c++) dst[di++] = line[i + c];
                        if (di + 1 < cap) dst[di++] = qch;
                        diag_append_str(dst, cap, &di, "[REDACTED]");
                        if (line[j] == qch) {
                            if (di + 1 < cap) dst[di++] = qch;
                            j++;
                        }
                        i = j;
                        continue;
                    }
                } else {
                    size_t vs = j;
                    while (line[j] && !isspace((unsigned char)line[j]) &&
                           line[j] != ',' && line[j] != ';' && line[j] != ')' && line[j] != ']') {
                        j++;
                    }
                    if (j - vs >= 6) {
                        for (size_t c = 0; c < kl && di + 1 < cap; c++) dst[di++] = line[i + c];
                        diag_append_str(dst, cap, &di, "[REDACTED]");
                        i = j;
                        continue;
                    }
                }
            }
            /* 3b) mac=<12-hex> / mac='<12-hex>' / mac="<12-hex>" colonless MAC */
            if (diag_starts_ci(line + i, "mac=")) {
                size_t j = i + 4;
                if (diag_is_hex12(line + j)) {
                    for (size_t c = 0; c < 4 && di + 1 < cap; c++) dst[di++] = line[i + c];
                    diag_append_str(dst, cap, &di, "[REDACTED]");
                    i = j + 12;
                    continue;
                }
                if ((line[j] == '\'' || line[j] == '"') && diag_is_hex12(line + j + 1) && line[j + 13] == line[j]) {
                    char qch = line[j];
                    for (size_t c = 0; c < 4 && di + 1 < cap; c++) dst[di++] = line[i + c];
                    if (di + 1 < cap) dst[di++] = qch;
                    diag_append_str(dst, cap, &di, "[REDACTED]");
                    if (di + 1 < cap) dst[di++] = qch;
                    i = j + 14;
                    continue;
                }
            }
            /* 3c) [MDNS] setup_hash sh=<token> (strictly scoped away from dash.state sh=) */
            if (is_mdns_line && diag_starts_ci(line + i, "sh=")) {
                for (size_t c = 0; c < 3 && di + 1 < cap; c++) dst[di++] = line[i + c];
                diag_append_str(dst, cap, &di, "[REDACTED]");
                size_t j = i + 3;
                while (line[j] && !isspace((unsigned char)line[j]) &&
                       line[j] != ',' && line[j] != ';' && line[j] != ')' && line[j] != ']') {
                    j++;
                }
                i = j;
                continue;
            }
            /* 3d) IPv6 link-local fe80:... (preserve optional %iface) */
            if (diag_starts_ci(line + i, "fe80:") &&
                (isxdigit((unsigned char)line[i + 5]) || line[i + 5] == ':')) {
                diag_append_str(dst, cap, &di, "fe80::[REDACTED]");
                size_t j = i + 5;
                while (isxdigit((unsigned char)line[j]) || line[j] == ':') j++;
                i = j;
                continue;
            }
        }
        /* 4) *.local / *.local. hostnames & Bonjour DNS-SD names (preserve touareg.local & bare _svc._tcp.local.) */
        if (diag_is_local_host_char((unsigned char)line[i]) && line[i] != '\'' && line[i] != '_' &&
            (i == 0 || !diag_is_local_host_char((unsigned char)line[i - 1]) || line[i - 1] == '\'')) {
            size_t j = i;
            while (line[j] && diag_is_local_host_char((unsigned char)line[j])) {
                /* 遇到闭合单引号（后面紧跟分隔符/结尾）时停止，不把外部包裹引号吃进主机名 */
                if (line[j] == '\'' && (!line[j + 1] || diag_is_word_delim((unsigned char)line[j + 1]))) break;
                j++;
            }
            size_t tlen = j - i;
            int has_dot_end = (tlen >= 7 && diag_starts_ci(line + j - 7, ".local."));
            int has_bare_end = (!has_dot_end && tlen >= 6 && diag_starts_ci(line + j - 6, ".local"));
            int paren_prefix = (line[i] == '.' && di > 0 && dst[di - 1] == ')');
            if ((has_dot_end || has_bare_end) &&
                (tlen > (size_t)(has_dot_end ? 7 : 6) || paren_prefix)) {
                int is_touareg = ((tlen == 13 && diag_starts_ci(line + i, "touareg.local")) ||
                                  (tlen == 14 && diag_starts_ci(line + i, "touareg.local.")));
                if (!is_touareg) {
                    /* Keep DNS-SD service suffix (e.g. ._carplay-ctrl._tcp.local.) for diagnostics */
                    const char *svc = NULL;
                    size_t s_start = paren_prefix ? i : (i + 1);
                    for (size_t s = s_start; s + 1 < j; s++) {
                        if (line[s] == '.' && line[s + 1] == '_') { svc = line + s; break; }
                    }
                    int has_owner_in_tok = (!paren_prefix && (!svc || svc > line + i));
                    size_t rewound = diag_rewind_bonjour_prefix(dst, di, svc != NULL);
                    if (has_owner_in_tok || rewound < di) {
                        di = rewound;
                        diag_append_str(dst, cap, &di, "[REDACTED]");
                        if (svc) {
                            for (const char *q = svc; q < line + j && di + 1 < cap; q++) dst[di++] = *q;
                        } else {
                            diag_append_str(dst, cap, &di, has_dot_end ? ".local." : ".local");
                        }
                        i = j;
                        continue;
                    }
                }
            }
        }
        /* 5) Standalone 36-char RFC4122 UUID */
        if (isxdigit((unsigned char)line[i]) &&
            (i == 0 || (!isxdigit((unsigned char)line[i - 1]) && line[i - 1] != '-')) &&
            diag_is_uuid36(line + i) &&
            !isxdigit((unsigned char)line[i + 36]) && line[i + 36] != '-') {
            diag_append_str(dst, cap, &di, "[REDACTED]");
            i += 36;
            continue;
        }
        /* 6) Standalone 17-char colon or hyphen MAC */
        if (isxdigit((unsigned char)line[i])) {
            int colon_mac = (i == 0 || (!isxdigit((unsigned char)line[i - 1]) && line[i - 1] != ':')) &&
                            diag_is_mac17_sep(line + i, ':') &&
                            !isxdigit((unsigned char)line[i + 17]) && line[i + 17] != ':';
            int hyphen_mac = !colon_mac &&
                             (i == 0 || (!isxdigit((unsigned char)line[i - 1]) && line[i - 1] != '-')) &&
                             diag_is_mac17_sep(line + i, '-') &&
                             !isxdigit((unsigned char)line[i + 17]) && line[i + 17] != '-';
            if (colon_mac || hyphen_mac) {
                diag_append_str(dst, cap, &di, "[REDACTED]");
                i += 17;
                continue;
            }
        }
        /* 7) 11-digit CN phone or 17-char VIN (uppercase or lowercase, excluding I/O/Q) */
        if (isalnum((unsigned char)line[i]) && (i == 0 || !isalnum((unsigned char)line[i - 1]))) {
            size_t j = i;
            int digits = 0, letters = 0, vin_bad = 0;
            while (isalnum((unsigned char)line[j])) {
                unsigned char c = (unsigned char)line[j];
                if (isdigit(c)) digits++;
                else if (isalpha(c)) {
                    letters++;
                    unsigned char lc = (unsigned char)tolower(c);
                    if (lc == 'i' || lc == 'o' || lc == 'q') vin_bad = 1;
                }
                j++;
            }
            size_t tok_len = j - i;
            int is_cn_phone = (tok_len == 11 && digits == 11 && line[i] == '1' && line[i + 1] >= '3' && line[i + 1] <= '9');
            int is_hex_lit = (tok_len >= 2 && line[i] == '0' && (line[i + 1] == 'x' || line[i + 1] == 'X'));
            int is_vin = (tok_len == 17 && !vin_bad && !is_hex_lit && letters >= 3 && digits >= 4 && (letters + digits == 17));
            if (is_cn_phone || is_vin) {
                diag_append_str(dst, cap, &di, "[REDACTED]");
                i = j;
                continue;
            }
        }
        dst[di++] = line[i++];
    }
    diag_finalize_line(dst, cap, di, had_nl);
}

#endif /* TOUAREG_OTA_UTIL_H */
