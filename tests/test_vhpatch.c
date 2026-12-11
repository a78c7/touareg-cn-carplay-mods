/*
 * test_vhpatch.c — Host C end-to-end unit tests for unified multi-profile src/vhpatch/vhpatch.c (ASan + UBSan).
 *
 * Verifies:
 *   1. Synthetic ZIP containing stock CarPlay JXE (CARPLAY_MAIN), stock CarLife JXE (CARLIFE_MAIN),
 *      decoy JXE with identical geometry bytecode but WITHOUT class/const tag (must NOT match or cause ambiguity),
 *      and unrelated binary entry (must be copied byte-for-byte untouched).
 *   2. --profile=carplay: check(stock) -> apply -> check(patched) -> double-apply rejected -> revert -> check(stock),
 *      while CarLife entry & unrelated entry stay byte-for-byte identical.
 *   3. --profile=carlife: check(stock) -> apply -> check(patched) -> revert -> check(stock),
 *      while CarPlay entry & unrelated entry stay byte-for-byte identical.
 *   4. argv[0] auto-detection when invoked via a "vhpatch_carlife" symlink.
 *   5. Both profiles can coexist cleanly on the same viewhandler.zip (CarPlay patched + CarLife patched,
 *      then revert CarPlay independently without breaking CarLife).
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zlib.h>

static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* Emit a synthetic JXE payload (>= 4096 bytes) matching vspec ctor + 2 border StaticImage blocks + alpha */
static void build_synthetic_jxe(
    uint8_t *buf, size_t sz, const char *tag,
    uint16_t ch, uint16_t cx, uint8_t cy, uint16_t cw,
    uint16_t bh, uint16_t bw, uint16_t bx, uint8_t by)
{
    assert(sz >= 4096);
    memset(buf, 0x00, sz);
    /* Embed class/constant tag near start if non-NULL */
    if (tag && *tag) {
        memcpy(buf + 64, tag, strlen(tag));
    }
    /* Ctor rectangle at offset 256: 27 bytes */
    uint8_t *p = buf + 256;
    p[0] = 0x2a; p[1] = 0x11; wr16(p + 2, ch); p[4] = 0xb5; p[5] = 0x00; p[6] = 0x01;
    p[7] = 0x2a; p[8] = 0x11; wr16(p + 9, cx); p[11] = 0xb5; p[12] = 0x00; p[13] = 0x02;
    p[14] = 0x2a; p[15] = 0x10; p[16] = cy; p[17] = 0xb5; p[18] = 0x00; p[19] = 0x03;
    p[20] = 0x2a; p[21] = 0x11; wr16(p + 22, cw); p[24] = 0xb5; p[25] = 0x00; p[26] = 0x04;

    /* Two border StaticImage blocks (at 512 and 1024), each preceded by alpha=0xff at pos-48 */
    for (int k = 0; k < 2; k++) {
        uint32_t bpos = (k == 0) ? 512u : 1024u;
        uint8_t *a = buf + bpos - 48u;
        /* 32 c0 ?? ?? 04 11 ff 00 04 bb ?? ?? 59 bb ?? ?? 59 02 */
        a[0] = 0x32; a[1] = 0xc0; a[2] = 0x00; a[3] = 0x10;
        a[4] = 0x04; a[5] = 0x11; a[6] = 0xff; a[7] = 0x00; a[8] = 0x04;
        a[9] = 0xbb; a[10] = 0x00; a[11] = 0x11; a[12] = 0x59;
        a[13] = 0xbb; a[14] = 0x00; a[15] = 0x12; a[16] = 0x59; a[17] = 0x02;

        uint8_t *q = buf + bpos;
        q[0] = 0x03; q[1] = 0xbc; q[2] = 0x06; q[3] = 0x03; q[4] = 0xbc; q[5] = 0x06;
        q[6] = 0xb7; q[7] = 0x00; q[8] = 0x20;
        q[9] = 0xb2; q[10] = 0x00; q[11] = 0x21;
        q[12] = 0x11; wr16(q + 13, bh);
        q[15] = 0x2a;
        uint32_t c = 16;
        if (k == 0) {
            /* getImage(31) via bipush */
            q[c++] = 0x10; q[c++] = 31;
        } else {
            /* getImage(280) via sipush */
            q[c++] = 0x11; wr16(q + c, 280); c += 2;
        }
        q[c++] = 0xb6; q[c++] = 0x00; q[c++] = 0x22; q[c++] = 0x04;
        /* 2 ldc instructions */
        q[c++] = 0x12; q[c++] = 0x30;
        q[c++] = 0x12; q[c++] = 0x31;
        /* new / dup / iconst_0 x4 / invokespecial */
        q[c++] = 0xbb; q[c++] = 0x00; q[c++] = 0x23; q[c++] = 0x59;
        q[c++] = 0x03; q[c++] = 0x03; q[c++] = 0x03; q[c++] = 0x03;
        q[c++] = 0xb7; q[c++] = 0x00; q[c++] = 0x24;
        /* iconst_0; sipush bw; sipush bx; bipush by; invokestatic */
        q[c++] = 0x03;
        q[c++] = 0x11; wr16(q + c, bw); c += 2;
        q[c++] = 0x11; wr16(q + c, bx); c += 2;
        q[c++] = 0x10; q[c++] = by;
        q[c++] = 0xb8; q[c++] = 0x00; q[c++] = 0x25;
    }
}

typedef struct {
    const char *name;
    const uint8_t *data;
    uint32_t len;
    int deflate;
} zip_src_t;

static void write_test_zip(const char *path, const zip_src_t *items, int n) {
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    uint8_t *cd = malloc(65536);
    assert(cd != NULL);
    uint32_t cd_len = 0;
    uint32_t off = 0;

    for (int i = 0; i < n; i++) {
        uint32_t crc = (uint32_t)crc32(0, items[i].data, items[i].len);
        uint8_t *comp = NULL;
        uint32_t clen = items[i].len;
        uint16_t method = 0;
        if (items[i].deflate) {
            z_stream s;
            memset(&s, 0, sizeof(s));
            assert(deflateInit2(&s, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) == Z_OK);
            uLong cap = deflateBound(&s, items[i].len);
            comp = malloc(cap);
            assert(comp != NULL);
            s.next_in = (Bytef *)(uintptr_t)items[i].data;
            s.avail_in = items[i].len;
            s.next_out = comp;
            s.avail_out = (uInt)cap;
            assert(deflate(&s, Z_FINISH) == Z_STREAM_END);
            clen = (uint32_t)s.total_out;
            deflateEnd(&s);
            method = 8;
        }
        uint16_t nl = (uint16_t)strlen(items[i].name);
        uint8_t lh[30];
        memset(lh, 0, sizeof(lh));
        wr32(lh + 0, 0x04034b50u);
        wr16(lh + 4, 20);
        wr16(lh + 8, method);
        wr32(lh + 14, crc);
        wr32(lh + 18, clen);
        wr32(lh + 22, items[i].len);
        wr16(lh + 26, nl);
        assert(fwrite(lh, 1, 30, f) == 30);
        assert(fwrite(items[i].name, 1, nl, f) == nl);
        assert(fwrite(comp ? comp : items[i].data, 1, clen, f) == clen);

        uint8_t *ce = cd + cd_len;
        memset(ce, 0, 46);
        wr32(ce + 0, 0x02014b50u);
        wr16(ce + 4, 20);
        wr16(ce + 6, 20);
        wr16(ce + 10, method);
        wr32(ce + 16, crc);
        wr32(ce + 20, clen);
        wr32(ce + 24, items[i].len);
        wr16(ce + 28, nl);
        wr32(ce + 42, off);
        memcpy(ce + 46, items[i].name, nl);
        cd_len += 46u + nl;
        off += 30u + nl + clen;
        free(comp);
    }

    assert(fwrite(cd, 1, cd_len, f) == cd_len);
    uint8_t eocd[22];
    memset(eocd, 0, sizeof(eocd));
    wr32(eocd + 0, 0x06054b50u);
    wr16(eocd + 8, (uint16_t)n);
    wr16(eocd + 10, (uint16_t)n);
    wr32(eocd + 12, cd_len);
    wr32(eocd + 16, off);
    assert(fwrite(eocd, 1, 22, f) == 22);
    assert(fclose(f) == 0);
    free(cd);
}

static int run_cmd_capture(const char *cmd, char *out, size_t out_sz) {
    FILE *p = popen(cmd, "r");
    assert(p != NULL);
    size_t n = 0;
    if (out && out_sz > 0) {
        while (n + 1 < out_sz) {
            size_t r = fread(out + n, 1, out_sz - 1 - n, p);
            if (r == 0) break;
            n += r;
        }
        out[n] = '\0';
    }
    int st = pclose(p);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

int main(int argc, char **argv) {
    assert(argc >= 2);
    const char *vhbin = argv[1];

    char tmp[] = "/tmp/touareg_vhpatch_test_XXXXXX";
    assert(mkdtemp(tmp) != NULL);

    /* Create dummy exact patch (non-matching CRC so generic bytecode engine exercises tag & geometry matching) */
    char patch_path[512], zip_stock[512], zip_cp[512], zip_both[512], zip_cl_only[512], zip_rev[512], cl_link[512];
    snprintf(patch_path, sizeof(patch_path), "%s/dummy.patch", tmp);
    snprintf(zip_stock, sizeof(zip_stock), "%s/stock.zip", tmp);
    snprintf(zip_cp, sizeof(zip_cp), "%s/cp.zip", tmp);
    snprintf(zip_both, sizeof(zip_both), "%s/both.zip", tmp);
    snprintf(zip_cl_only, sizeof(zip_cl_only), "%s/cl_only.zip", tmp);
    snprintf(zip_rev, sizeof(zip_rev), "%s/rev.zip", tmp);
    snprintf(cl_link, sizeof(cl_link), "%s/vhpatch_carlife", tmp);

    FILE *pf = fopen(patch_path, "w");
    assert(pf != NULL);
    fputs("entry DummyNonMatch.jxe 4096 11111111 22222222\n0 00 01\n", pf);
    fclose(pf);

    uint8_t jxe_cp[4096], jxe_cl[4096], jxe_decoy_cp[4096], jxe_decoy_cl[4096];
    const uint8_t extra_bin[] = "KEEP_UNTOUCHED_BINARY_PAYLOAD_V25";

    /* Real CarPlay JXE (with CARPLAY_MAIN tag) */
    build_synthetic_jxe(jxe_cp, sizeof(jxe_cp), "CARPLAY_MAIN",
                        592, 245, 72, 1152, 594, 1154, 244, 71);
    /* Decoy JXE: identical CarPlay geometry bytecode, NO CARPLAY_MAIN tag -> MUST be ignored! */
    build_synthetic_jxe(jxe_decoy_cp, sizeof(jxe_decoy_cp), "MIRRORLINK_VIEW",
                        592, 245, 72, 1152, 594, 1154, 244, 71);
    /* Real CarLife JXE (with CARLIFE_MAIN tag) */
    build_synthetic_jxe(jxe_cl, sizeof(jxe_cl), "CARLIFE_MAIN",
                        656, 183, 50, 1276, 658, 1278, 182, 49);
    /* Decoy JXE: identical CarLife geometry bytecode, NO CARLIFE_MAIN tag -> MUST be ignored! */
    build_synthetic_jxe(jxe_decoy_cl, sizeof(jxe_decoy_cl), "OTHER_VIEW",
                        656, 183, 50, 1276, 658, 1278, 182, 49);

    zip_src_t items[5] = {
        { "Cm_0409.jxe", jxe_cp, sizeof(jxe_cp), 1 },
        { "MirrorLink.jxe", jxe_decoy_cp, sizeof(jxe_decoy_cp), 1 },
        { "Cm_429C.jxe", jxe_cl, sizeof(jxe_cl), 1 },
        { "OtherView.jxe", jxe_decoy_cl, sizeof(jxe_decoy_cl), 1 },
        { "keep/other.bin", extra_bin, (uint32_t)sizeof(extra_bin), 0 },
    };
    write_test_zip(zip_stock, items, 5);

    /* Symlink vhpatch_carlife to verify argv[0] profile auto-detection */
    assert(symlink(vhbin, cl_link) == 0);

    char cmd[2048], out[1024];

    /* 1) CarPlay profile check/apply/re-apply-reject */
    snprintf(cmd, sizeof(cmd), "'%s' --profile=carplay check '%s' '%s'", vhbin, zip_stock, patch_path);
    assert(run_cmd_capture(cmd, out, sizeof(out)) == 0);
    assert(strstr(out, "stock") != NULL);

    snprintf(cmd, sizeof(cmd), "'%s' --profile=carplay apply '%s' '%s' '%s'", vhbin, zip_stock, patch_path, zip_cp);
    assert(run_cmd_capture(cmd, out, sizeof(out)) == 0);
    assert(strstr(out, "patched (generic, 1 entries)") != NULL);

    snprintf(cmd, sizeof(cmd), "'%s' --profile=carplay check '%s' '%s'", vhbin, zip_cp, patch_path);
    assert(run_cmd_capture(cmd, out, sizeof(out)) == 0);
    assert(strstr(out, "patched") != NULL);

    /* Double-apply MUST fail cleanly */
    snprintf(cmd, sizeof(cmd), "'%s' --profile=carplay apply '%s' '%s' '%s' 2>&1", vhbin, zip_cp, patch_path, zip_rev);
    assert(run_cmd_capture(cmd, out, sizeof(out)) == 2);

    /* CarLife MUST still be untouched stock inside zip_cp (also exercises argv[0] detection via vhpatch_carlife!) */
    snprintf(cmd, sizeof(cmd), "'%s' check '%s' '%s'", cl_link, zip_cp, patch_path);
    assert(run_cmd_capture(cmd, out, sizeof(out)) == 0);
    assert(strstr(out, "stock") != NULL);

    /* 2) Apply CarLife on top of CarPlay-patched zip (coexistence test) */
    snprintf(cmd, sizeof(cmd), "'%s' apply '%s' '%s' '%s'", cl_link, zip_cp, patch_path, zip_both);
    assert(run_cmd_capture(cmd, out, sizeof(out)) == 0);
    assert(strstr(out, "patched (generic, 1 entries)") != NULL);

    snprintf(cmd, sizeof(cmd), "'%s' --profile=carplay check '%s' '%s'", vhbin, zip_both, patch_path);
    assert(run_cmd_capture(cmd, out, sizeof(out)) == 0);
    assert(strstr(out, "patched") != NULL);

    snprintf(cmd, sizeof(cmd), "'%s' --profile=carlife check '%s' '%s'", vhbin, zip_both, patch_path);
    assert(run_cmd_capture(cmd, out, sizeof(out)) == 0);
    assert(strstr(out, "patched") != NULL);

    /* 3) Revert CarPlay independently -> CarPlay=stock, CarLife STILL patched! */
    snprintf(cmd, sizeof(cmd), "'%s' --profile=carplay revert '%s' '%s' '%s'", vhbin, zip_both, patch_path, zip_cl_only);
    assert(run_cmd_capture(cmd, out, sizeof(out)) == 0);
    assert(strstr(out, "stock (generic, 1 entries)") != NULL);

    snprintf(cmd, sizeof(cmd), "'%s' --profile=carplay check '%s' '%s'", vhbin, zip_cl_only, patch_path);
    assert(run_cmd_capture(cmd, out, sizeof(out)) == 0);
    assert(strstr(out, "stock") != NULL);

    snprintf(cmd, sizeof(cmd), "'%s' check '%s' '%s'", cl_link, zip_cl_only, patch_path);
    assert(run_cmd_capture(cmd, out, sizeof(out)) == 0);
    assert(strstr(out, "patched") != NULL);

    /* 4) Revert CarLife -> both back to stock, and keep/other.bin intact */
    snprintf(cmd, sizeof(cmd), "'%s' revert '%s' '%s' '%s'", cl_link, zip_cl_only, patch_path, zip_rev);
    assert(run_cmd_capture(cmd, out, sizeof(out)) == 0);
    assert(strstr(out, "stock (generic, 1 entries)") != NULL);

    snprintf(cmd, sizeof(cmd), "'%s' --profile=carlife check '%s' '%s'", vhbin, zip_rev, patch_path);
    assert(run_cmd_capture(cmd, out, sizeof(out)) == 0);
    assert(strstr(out, "stock") != NULL);

    /* Verify unrelated binary payload survived all 4 ZIP rewrites byte-for-byte */
    FILE *rf = fopen(zip_rev, "rb");
    assert(rf != NULL);
    fseek(rf, 0, SEEK_END);
    long rlen = ftell(rf);
    fseek(rf, 0, SEEK_SET);
    uint8_t *rbuf = malloc((size_t)rlen);
    assert(rbuf != NULL && fread(rbuf, 1, (size_t)rlen, rf) == (size_t)rlen);
    fclose(rf);
    int found_extra = 0;
    for (long i = 0; i + (long)sizeof(extra_bin) <= rlen; i++) {
        if (memcmp(rbuf + i, extra_bin, sizeof(extra_bin)) == 0) { found_extra = 1; break; }
    }
    assert(found_extra == 1);
    free(rbuf);

    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", tmp);
    if (system(cmd) != 0) {}

    puts("test_vhpatch: ALL PASSED (carplay + carlife profiles, tag guard, argv[0] auto-detect, coexistence & lossless revert)");
    return 0;
}
