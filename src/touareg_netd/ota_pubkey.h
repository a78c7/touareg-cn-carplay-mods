/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial License 1.0.0 + LICENSE.ADDITIONAL-TERMS.md
 *
 * ota_pubkey.h — Official Ed25519 public key table (dual-slot rotation) for
 * verifying offline OTA packages.
 *
 * The corresponding private signing key is kept strictly outside this repository
 * (GitHub Actions Secret: OTA_SIGNING_KEY) and is NEVER committed to git.
 */
#ifndef TOUAREG_OTA_PUBKEY_H
#define TOUAREG_OTA_PUBKEY_H

#include <stdint.h>

#if defined(__GNUC__) || defined(__clang__)
#define OTA_MAYBE_UNUSED __attribute__((unused))
#else
#define OTA_MAYBE_UNUSED
#endif

/* 向后兼容旧引用：官方主发布公钥 (hex: fa295b4f1c20cb6b5e7bfad327dcf4ba65e7f2fca09e84c3dc10d878a77cffdb) */
OTA_MAYBE_UNUSED static const uint8_t OTA_OFFICIAL_PUBKEY[32] = {
    0xfa, 0x29, 0x5b, 0x4f, 0x1c, 0x20, 0xcb, 0x6b,
    0x5e, 0x7b, 0xfa, 0xd3, 0x27, 0xdc, 0xf4, 0xba,
    0x65, 0xe7, 0xf2, 0xfc, 0xa0, 0x9e, 0x84, 0xc3,
    0xdc, 0x10, 0xd8, 0x78, 0xa7, 0x7c, 0xff, 0xdb
};

/* 双槽公钥轮换结构：支持平滑密钥轮换与冷备公钥预埋（仅 active != 0 的槽位参与验签） */
typedef struct {
    uint32_t key_id;
    int      active;
    uint8_t  pubkey[32];
} ota_pubkey_slot_t;

#define OTA_PUBKEY_SLOT_COUNT 2

OTA_MAYBE_UNUSED static const ota_pubkey_slot_t OTA_TRUSTED_PUBKEYS[OTA_PUBKEY_SLOT_COUNT] = {
    {
        1u, 1,
        {
            0xfa, 0x29, 0x5b, 0x4f, 0x1c, 0x20, 0xcb, 0x6b,
            0x5e, 0x7b, 0xfa, 0xd3, 0x27, 0xdc, 0xf4, 0xba,
            0x65, 0xe7, 0xf2, 0xfc, 0xa0, 0x9e, 0x84, 0xc3,
            0xdc, 0x10, 0xd8, 0x78, 0xa7, 0x7c, 0xff, 0xdb
        }
    },
    {
        2u, 0,
        { 0 } /* 预留离线冷备轮换公钥槽（启用时填入 32B 公钥并置 active=1） */
    }
};

#endif /* TOUAREG_OTA_PUBKEY_H */
