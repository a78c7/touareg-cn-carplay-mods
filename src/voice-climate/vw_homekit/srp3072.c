/* SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0 */
/*
 * srp3072.c - RFC 5054 3072-bit SRP-6a (SHA-512) 服务端实现
 * 严格遵循 Apple HAP R2 (HomeKitADK HAPMbedTLS.c) 字节填充与去前导零规则：
 *   - k = SHA512(N_3072[384] || PAD_384(g=5))
 *   - u = SHA512(PAD_384(A) || PAD_384(B))
 *   - K = SHA512(strip_leading_zeros(S))
 *   - M1 = SHA512((SHA512(N) ^ SHA512(0x05)) || SHA512(I) || salt || strip(A) || strip(B) || K)
 *   - M2 = SHA512(PAD_384(A) || M1 || K)
 */
#include "srp3072.h"
#include "third_party/monocypher.h"
#include "third_party/monocypher-ed25519.h"

#include <string.h>

#define LIMBS 96

/* RFC 5054 3072-bit prime N (384 bytes, big-endian) */
static const uint8_t N_3072_BE[SRP_PRIME_BYTES] = {
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xc9, 0x0f, 0xda, 0xa2, 0x21, 0x68, 0xc2, 0x34,
    0xc4, 0xc6, 0x62, 0x8b, 0x80, 0xdc, 0x1c, 0xd1, 0x29, 0x02, 0x4e, 0x08, 0x8a, 0x67, 0xcc, 0x74,
    0x02, 0x0b, 0xbe, 0xa6, 0x3b, 0x13, 0x9b, 0x22, 0x51, 0x4a, 0x08, 0x79, 0x8e, 0x34, 0x04, 0xdd,
    0xef, 0x95, 0x19, 0xb3, 0xcd, 0x3a, 0x43, 0x1b, 0x30, 0x2b, 0x0a, 0x6d, 0xf2, 0x5f, 0x14, 0x37,
    0x4f, 0xe1, 0x35, 0x6d, 0x6d, 0x51, 0xc2, 0x45, 0xe4, 0x85, 0xb5, 0x76, 0x62, 0x5e, 0x7e, 0xc6,
    0xf4, 0x4c, 0x42, 0xe9, 0xa6, 0x37, 0xed, 0x6b, 0x0b, 0xff, 0x5c, 0xb6, 0xf4, 0x06, 0xb7, 0xed,
    0xee, 0x38, 0x6b, 0xfb, 0x5a, 0x89, 0x9f, 0xa5, 0xae, 0x9f, 0x24, 0x11, 0x7c, 0x4b, 0x1f, 0xe6,
    0x49, 0x28, 0x66, 0x51, 0xec, 0xe4, 0x5b, 0x3d, 0xc2, 0x00, 0x7c, 0xb8, 0xa1, 0x63, 0xbf, 0x05,
    0x98, 0xda, 0x48, 0x36, 0x1c, 0x55, 0xd3, 0x9a, 0x69, 0x16, 0x3f, 0xa8, 0xfd, 0x24, 0xcf, 0x5f,
    0x83, 0x65, 0x5d, 0x23, 0xdc, 0xa3, 0xad, 0x96, 0x1c, 0x62, 0xf3, 0x56, 0x20, 0x85, 0x52, 0xbb,
    0x9e, 0xd5, 0x29, 0x07, 0x70, 0x96, 0x96, 0x6d, 0x67, 0x0c, 0x35, 0x4e, 0x4a, 0xbc, 0x98, 0x04,
    0xf1, 0x74, 0x6c, 0x08, 0xca, 0x18, 0x21, 0x7c, 0x32, 0x90, 0x5e, 0x46, 0x2e, 0x36, 0xce, 0x3b,
    0xe3, 0x9e, 0x77, 0x2c, 0x18, 0x0e, 0x86, 0x03, 0x9b, 0x27, 0x83, 0xa2, 0xec, 0x07, 0xa2, 0x8f,
    0xb5, 0xc5, 0x5d, 0xf0, 0x6f, 0x4c, 0x52, 0xc9, 0xde, 0x2b, 0xcb, 0xf6, 0x95, 0x58, 0x17, 0x18,
    0x39, 0x95, 0x49, 0x7c, 0xea, 0x95, 0x6a, 0xe5, 0x15, 0xd2, 0x26, 0x18, 0x98, 0xfa, 0x05, 0x10,
    0x15, 0x72, 0x8e, 0x5a, 0x8a, 0xaa, 0xc4, 0x2d, 0xad, 0x33, 0x17, 0x0d, 0x04, 0x50, 0x7a, 0x33,
    0xa8, 0x55, 0x21, 0xab, 0xdf, 0x1c, 0xba, 0x64, 0xec, 0xfb, 0x85, 0x04, 0x58, 0xdb, 0xef, 0x0a,
    0x8a, 0xea, 0x71, 0x57, 0x5d, 0x06, 0x0c, 0x7d, 0xb3, 0x97, 0x0f, 0x85, 0xa6, 0xe1, 0xe4, 0xc7,
    0xab, 0xf5, 0xae, 0x8c, 0xdb, 0x09, 0x33, 0xd7, 0x1e, 0x8c, 0x94, 0xe0, 0x4a, 0x25, 0x61, 0x9d,
    0xce, 0xe3, 0xd2, 0x26, 0x1a, 0xd2, 0xee, 0x6b, 0xf1, 0x2f, 0xfa, 0x06, 0xd9, 0x8a, 0x08, 0x64,
    0xd8, 0x76, 0x02, 0x73, 0x3e, 0xc8, 0x6a, 0x64, 0x52, 0x1f, 0x2b, 0x18, 0x17, 0x7b, 0x20, 0x0c,
    0xbb, 0xe1, 0x17, 0x57, 0x7a, 0x61, 0x5d, 0x6c, 0x77, 0x09, 0x88, 0xc0, 0xba, 0xd9, 0x46, 0xe2,
    0x08, 0xe2, 0x4f, 0xa0, 0x74, 0xe5, 0xab, 0x31, 0x43, 0xdb, 0x5b, 0xfc, 0xe0, 0xfd, 0x10, 0x8e,
    0x4b, 0x82, 0xd1, 0x20, 0xa9, 0x3a, 0xd2, 0xca, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff
};

static uint32_t g_N[LIMBS];
static uint32_t g_R1[LIMBS]; /* R mod N */
static uint32_t g_R2[LIMBS]; /* R^2 mod N */
static int g_inited = 0;

static void big_zero(uint32_t a[LIMBS]) {
    memset(a, 0, LIMBS * sizeof(uint32_t));
}

static void big_copy(uint32_t dst[LIMBS], const uint32_t src[LIMBS]) {
    memcpy(dst, src, LIMBS * sizeof(uint32_t));
}

static int big_cmp(const uint32_t a[LIMBS], const uint32_t b[LIMBS]) {
    for (int i = LIMBS - 1; i >= 0; i--) {
        if (a[i] != b[i]) return (a[i] > b[i]) ? 1 : -1;
    }
    return 0;
}

static int big_is_zero(const uint32_t a[LIMBS]) {
    uint32_t acc = 0;
    for (int i = 0; i < LIMBS; i++) acc |= a[i];
    return acc == 0;
}

/* r = a - b (假定结果非负或由外层处理借位) */
static uint32_t big_sub_raw(uint32_t r[LIMBS], const uint32_t a[LIMBS], const uint32_t b[LIMBS]) {
    uint64_t borrow = 0;
    for (int i = 0; i < LIMBS; i++) {
        uint64_t diff = (uint64_t)a[i] - (uint64_t)b[i] - borrow;
        r[i] = (uint32_t)diff;
        borrow = (diff >> 63) & 1;
    }
    return (uint32_t)borrow;
}

/* r = (a + b) mod N，要求 a < N, b < N */
static void big_add_mod(uint32_t r[LIMBS], const uint32_t a[LIMBS], const uint32_t b[LIMBS]) {
    uint64_t carry = 0;
    for (int i = 0; i < LIMBS; i++) {
        uint64_t sum = (uint64_t)a[i] + (uint64_t)b[i] + carry;
        r[i] = (uint32_t)sum;
        carry = sum >> 32;
    }
    if (carry || big_cmp(r, g_N) >= 0) {
        big_sub_raw(r, r, g_N);
    }
}

/* 从大端字节数组载入（长度 <= 384），并在需要时做一次 mod N */
static void big_from_be_mod(uint32_t out[LIMBS], const uint8_t *in, size_t len) {
    uint8_t padded[SRP_PRIME_BYTES];
    memset(padded, 0, sizeof(padded));
    if (len > SRP_PRIME_BYTES) {
        in += (len - SRP_PRIME_BYTES);
        len = SRP_PRIME_BYTES;
    }
    memcpy(padded + (SRP_PRIME_BYTES - len), in, len);
    for (int i = 0; i < LIMBS; i++) {
        size_t off = (size_t)(LIMBS - 1 - i) * 4;
        out[i] = ((uint32_t)padded[off] << 24)
               | ((uint32_t)padded[off + 1] << 16)
               | ((uint32_t)padded[off + 2] << 8)
               | ((uint32_t)padded[off + 3]);
    }
    if (big_cmp(out, g_N) >= 0) {
        big_sub_raw(out, out, g_N);
    }
}

static void big_to_be(uint8_t out[SRP_PRIME_BYTES], const uint32_t in[LIMBS]) {
    for (int i = 0; i < LIMBS; i++) {
        size_t off = (size_t)(LIMBS - 1 - i) * 4;
        uint32_t w = in[i];
        out[off]     = (uint8_t)(w >> 24);
        out[off + 1] = (uint8_t)(w >> 16);
        out[off + 2] = (uint8_t)(w >> 8);
        out[off + 3] = (uint8_t)(w);
    }
}

/*
 * CIOS Montgomery 乘法: r = a * b * R^{-1} mod N
 * 利用 RFC 5054 N_3072 的性质：N[0] == 0xFFFFFFFF => n0' = -N[0]^{-1} mod 2^32 == 1
 */
static void mont_mul(uint32_t r[LIMBS], const uint32_t a[LIMBS], const uint32_t b[LIMBS]) {
    uint32_t t[LIMBS + 2];
    memset(t, 0, sizeof(t));

    for (int i = 0; i < LIMBS; i++) {
        uint64_t carry = 0;
        uint64_t ai = a[i];
        for (int j = 0; j < LIMBS; j++) {
            uint64_t prod = ai * (uint64_t)b[j] + (uint64_t)t[j] + carry;
            t[j] = (uint32_t)prod;
            carry = prod >> 32;
        }
        uint64_t sum = (uint64_t)t[LIMBS] + carry;
        t[LIMBS] = (uint32_t)sum;
        t[LIMBS + 1] = (uint32_t)(sum >> 32);

        /* m = t[0] * 1 mod 2^32 = t[0] */
        uint64_t m = t[0];
        uint64_t c2 = (m * (uint64_t)g_N[0] + (uint64_t)t[0]) >> 32;
        for (int j = 1; j < LIMBS; j++) {
            uint64_t prod = m * (uint64_t)g_N[j] + (uint64_t)t[j] + c2;
            t[j - 1] = (uint32_t)prod;
            c2 = prod >> 32;
        }
        uint64_t s2 = (uint64_t)t[LIMBS] + c2;
        t[LIMBS - 1] = (uint32_t)s2;
        t[LIMBS] = t[LIMBS + 1] + (uint32_t)(s2 >> 32);
        t[LIMBS + 1] = 0;
    }

    if (t[LIMBS] != 0 || big_cmp(t, g_N) >= 0) {
        big_sub_raw(t, t, g_N);
    }
    big_copy(r, t);
}

static void to_mont(uint32_t r[LIMBS], const uint32_t a[LIMBS]) {
    mont_mul(r, a, g_R2);
}

static void from_mont(uint32_t r[LIMBS], const uint32_t a[LIMBS]) {
    uint32_t one[LIMBS];
    big_zero(one);
    one[0] = 1;
    mont_mul(r, a, one);
}

/* r = (base ^ exp_be) mod N_3072 */
static void big_modexp_be(uint32_t r[LIMBS], const uint32_t base[LIMBS], const uint8_t *exp_be, size_t exp_len) {
    uint32_t acc[LIMBS];
    uint32_t b_m[LIMBS];
    big_copy(acc, g_R1);
    to_mont(b_m, base);

    /* 跳过指数前导零字节加速计算 */
    size_t idx = 0;
    while (idx < exp_len && exp_be[idx] == 0) idx++;

    for (; idx < exp_len; idx++) {
        uint8_t byte = exp_be[idx];
        for (int bit = 7; bit >= 0; bit--) {
            mont_mul(acc, acc, acc);
            if ((byte >> bit) & 1) {
                mont_mul(acc, acc, b_m);
            }
        }
    }
    from_mont(r, acc);
}

/* r = (a * b) mod N */
static void big_mul_mod(uint32_t r[LIMBS], const uint32_t a[LIMBS], const uint32_t b[LIMBS]) {
    uint32_t am[LIMBS], bm[LIMBS], rm[LIMBS];
    to_mont(am, a);
    to_mont(bm, b);
    mont_mul(rm, am, bm);
    from_mont(r, rm);
}

void srp3072_global_init(void) {
    if (g_inited) return;
    /* 直接载入 N（不要 mod N） */
    for (int i = 0; i < LIMBS; i++) {
        size_t off = (size_t)(LIMBS - 1 - i) * 4;
        g_N[i] = ((uint32_t)N_3072_BE[off] << 24)
               | ((uint32_t)N_3072_BE[off + 1] << 16)
               | ((uint32_t)N_3072_BE[off + 2] << 8)
               | ((uint32_t)N_3072_BE[off + 3]);
    }
    /* 通过模倍增计算 R mod N 与 R^2 mod N */
    uint32_t cur[LIMBS];
    big_zero(cur);
    cur[0] = 1;
    for (int i = 0; i < 3072; i++) {
        big_add_mod(cur, cur, cur);
    }
    big_copy(g_R1, cur);
    for (int i = 0; i < 3072; i++) {
        big_add_mod(cur, cur, cur);
    }
    big_copy(g_R2, cur);
    g_inited = 1;
}

static size_t count_leading_zeros(const uint8_t *buf, size_t len) {
    size_t z = 0;
    while (z < len && buf[z] == 0) z++;
    return z;
}

static void calc_k(uint32_t k_out[LIMBS]) {
    uint8_t pad_g[SRP_PRIME_BYTES];
    memset(pad_g, 0, sizeof(pad_g));
    pad_g[SRP_PRIME_BYTES - 1] = 0x05;

    crypto_sha512_ctx h;
    uint8_t k_hash[SRP_HASH_BYTES];
    crypto_sha512_init(&h);
    crypto_sha512_update(&h, N_3072_BE, SRP_PRIME_BYTES);
    crypto_sha512_update(&h, pad_g, SRP_PRIME_BYTES);
    crypto_sha512_final(&h, k_hash);
    big_from_be_mod(k_out, k_hash, SRP_HASH_BYTES);
}

void srp3072_start(
    srp_server_ctx_t *ctx,
    const char *username,
    const char *setup_code,
    const uint8_t salt[SRP_SALT_BYTES],
    const uint8_t rand_b[SRP_PRIV_BYTES]
) {
    srp3072_global_init();
    memset(ctx, 0, sizeof(*ctx));
    memcpy(ctx->salt, salt, SRP_SALT_BYTES);
    memcpy(ctx->priv_b, rand_b, SRP_PRIV_BYTES);

    /* x = SHA512(salt || SHA512(username || ":" || setup_code)) */
    crypto_sha512_ctx h;
    uint8_t inner[SRP_HASH_BYTES];
    uint8_t x_bytes[SRP_HASH_BYTES];
    crypto_sha512_init(&h);
    crypto_sha512_update(&h, (const uint8_t *)username, strlen(username));
    crypto_sha512_update(&h, (const uint8_t *)":", 1);
    crypto_sha512_update(&h, (const uint8_t *)setup_code, strlen(setup_code));
    crypto_sha512_final(&h, inner);

    crypto_sha512_init(&h);
    crypto_sha512_update(&h, salt, SRP_SALT_BYTES);
    crypto_sha512_update(&h, inner, SRP_HASH_BYTES);
    crypto_sha512_final(&h, x_bytes);

    /* v = g^x mod N */
    uint32_t g_val[LIMBS], v_val[LIMBS];
    big_zero(g_val);
    g_val[0] = 5;
    big_modexp_be(v_val, g_val, x_bytes, SRP_HASH_BYTES);
    big_to_be(ctx->verifier, v_val);

    /* B = (k * v + g^b) mod N */
    uint32_t k_val[LIMBS], kv[LIMBS], gb[LIMBS], B_val[LIMBS];
    calc_k(k_val);
    big_mul_mod(kv, k_val, v_val);
    big_modexp_be(gb, g_val, rand_b, SRP_PRIV_BYTES);
    big_add_mod(B_val, kv, gb);
    big_to_be(ctx->pub_B, B_val);

    crypto_wipe(inner, sizeof(inner));
    crypto_wipe(x_bytes, sizeof(x_bytes));
}

int srp3072_verify_m3(
    srp_server_ctx_t *ctx,
    const char *username,
    const uint8_t *client_A,
    size_t client_A_len,
    const uint8_t client_M1[SRP_HASH_BYTES],
    uint8_t out_M2[SRP_HASH_BYTES]
) {
    srp3072_global_init();
    if (!client_A || client_A_len == 0 || client_A_len > SRP_PRIME_BYTES) {
        return -1;
    }

    /* 构造 384 字节左补零的 PAD(A) */
    uint8_t pub_A[SRP_PRIME_BYTES];
    memset(pub_A, 0, sizeof(pub_A));
    memcpy(pub_A + (SRP_PRIME_BYTES - client_A_len), client_A, client_A_len);

    /* 安全检查：RFC 5054 要求 A mod N != 0 */
    uint32_t A_val[LIMBS];
    big_from_be_mod(A_val, pub_A, SRP_PRIME_BYTES);
    if (big_is_zero(A_val)) {
        return -1;
    }

    /* u = SHA512(PAD_384(A) || PAD_384(B)) */
    crypto_sha512_ctx h;
    uint8_t u_bytes[SRP_HASH_BYTES];
    crypto_sha512_init(&h);
    crypto_sha512_update(&h, pub_A, SRP_PRIME_BYTES);
    crypto_sha512_update(&h, ctx->pub_B, SRP_PRIME_BYTES);
    crypto_sha512_final(&h, u_bytes);

    /* S = ((A * v^u) mod N)^b mod N */
    uint32_t v_val[LIMBS], vu[LIMBS], Avu[LIMBS], S_val[LIMBS];
    big_from_be_mod(v_val, ctx->verifier, SRP_PRIME_BYTES);
    big_modexp_be(vu, v_val, u_bytes, SRP_HASH_BYTES);
    big_mul_mod(Avu, A_val, vu);
    big_modexp_be(S_val, Avu, ctx->priv_b, SRP_PRIV_BYTES);

    uint8_t S_be[SRP_PRIME_BYTES];
    big_to_be(S_be, S_val);

    /* K = SHA512(strip_leading_zeros(S)) */
    size_t z_S = count_leading_zeros(S_be, SRP_PRIME_BYTES);
    crypto_sha512(ctx->session_key, S_be + z_S, SRP_PRIME_BYTES - z_S);

    /* M1 = SHA512((H(N) ^ H(0x05)) || H(I) || salt || strip(A) || strip(B) || K) */
    uint8_t H_N[SRP_HASH_BYTES], H_g[SRP_HASH_BYTES], H_Ng[SRP_HASH_BYTES], H_I[SRP_HASH_BYTES];
    const uint8_t g_byte = 0x05;
    crypto_sha512(H_N, N_3072_BE, SRP_PRIME_BYTES);
    crypto_sha512(H_g, &g_byte, 1);
    for (int i = 0; i < SRP_HASH_BYTES; i++) H_Ng[i] = H_N[i] ^ H_g[i];
    crypto_sha512(H_I, (const uint8_t *)username, strlen(username));

    size_t z_A = count_leading_zeros(pub_A, SRP_PRIME_BYTES);
    size_t z_B = count_leading_zeros(ctx->pub_B, SRP_PRIME_BYTES);

    uint8_t expected_M1[SRP_HASH_BYTES];
    crypto_sha512_init(&h);
    crypto_sha512_update(&h, H_Ng, SRP_HASH_BYTES);
    crypto_sha512_update(&h, H_I, SRP_HASH_BYTES);
    crypto_sha512_update(&h, ctx->salt, SRP_SALT_BYTES);
    crypto_sha512_update(&h, pub_A + z_A, SRP_PRIME_BYTES - z_A);
    crypto_sha512_update(&h, ctx->pub_B + z_B, SRP_PRIME_BYTES - z_B);
    crypto_sha512_update(&h, ctx->session_key, SRP_HASH_BYTES);
    crypto_sha512_final(&h, expected_M1);

    crypto_wipe(S_be, sizeof(S_be));
    if (crypto_verify64(expected_M1, client_M1) != 0) {
        crypto_wipe(ctx->session_key, sizeof(ctx->session_key));
        ctx->has_session_key = 0;
        return -1;
    }

    /* M2 = SHA512(PAD_384(A) || M1 || K) */
    crypto_sha512_init(&h);
    crypto_sha512_update(&h, pub_A, SRP_PRIME_BYTES);
    crypto_sha512_update(&h, client_M1, SRP_HASH_BYTES);
    crypto_sha512_update(&h, ctx->session_key, SRP_HASH_BYTES);
    crypto_sha512_final(&h, out_M2);

    ctx->has_session_key = 1;
    return 0;
}

void srp3072_modexp_test(
    uint8_t out[SRP_PRIME_BYTES],
    const uint8_t *base, size_t base_len,
    const uint8_t *exp, size_t exp_len
) {
    srp3072_global_init();
    uint32_t b[LIMBS], r[LIMBS];
    big_from_be_mod(b, base, base_len);
    big_modexp_be(r, b, exp, exp_len);
    big_to_be(out, r);
}
