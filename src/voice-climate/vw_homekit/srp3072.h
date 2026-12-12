/* SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0 */
/*
 * srp3072.h - Apple HAP R2 专用 RFC 5054 3072-bit SRP-6a (SHA-512) 服务端实现
 * 零外部大数库依赖，仅使用 Monocypher SHA-512 与固定 3072 位 Montgomery 模乘。
 */
#ifndef VW_SRP3072_H
#define VW_SRP3072_H

#include <stddef.h>
#include <stdint.h>

#define SRP_PRIME_BYTES  384
#define SRP_SALT_BYTES   16
#define SRP_PRIV_BYTES   32
#define SRP_HASH_BYTES   64

typedef struct {
    uint8_t salt[SRP_SALT_BYTES];
    uint8_t verifier[SRP_PRIME_BYTES];
    uint8_t priv_b[SRP_PRIV_BYTES];
    uint8_t pub_B[SRP_PRIME_BYTES];
    uint8_t session_key[SRP_HASH_BYTES];
    int has_session_key;
} srp_server_ctx_t;

/* 初始化 Montgomery 常量（启动时调用一次，也可重复安全调用） */
void srp3072_global_init(void);

/*
 * M1 -> M2：给定配对码（格式 "XXX-XX-XXX"）与 16B 随机盐、32B 随机私钥 b，
 * 生成 verifier v 与服务端公钥 B（384 字节大端）。
 */
void srp3072_start(
    srp_server_ctx_t *ctx,
    const char *username,
    const char *setup_code,
    const uint8_t salt[SRP_SALT_BYTES],
    const uint8_t rand_b[SRP_PRIV_BYTES]
);

/*
 * M3 -> M4：验证客户端公钥 A（384B 或更短大端）与证明 M1（64B），
 * 成功返回 0 并写入服务端证明 M2（64B）与会话密钥 ctx->session_key（64B）；
 * 验证失败返回 -1。
 */
int srp3072_verify_m3(
    srp_server_ctx_t *ctx,
    const char *username,
    const uint8_t *client_A,
    size_t client_A_len,
    const uint8_t client_M1[SRP_HASH_BYTES],
    uint8_t out_M2[SRP_HASH_BYTES]
);

/* 底层模幂自测接口：out = (base ^ exp) mod N_3072 */
void srp3072_modexp_test(
    uint8_t out[SRP_PRIME_BYTES],
    const uint8_t *base, size_t base_len,
    const uint8_t *exp, size_t exp_len
);

#endif /* VW_SRP3072_H */
