/* SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0 */
/*
 * hap_tlv.h - Apple HAP R2 TLV8 编解码器（支持 >255 字节自动分片与重组）
 */
#ifndef VW_HAP_TLV_H
#define VW_HAP_TLV_H

#include <stddef.h>
#include <stdint.h>

/* HAP Table 4-6 TLV Types */
#define TLV_METHOD         0x00
#define TLV_IDENTIFIER     0x01
#define TLV_SALT           0x02
#define TLV_PUBLIC_KEY     0x03
#define TLV_PROOF          0x04
#define TLV_ENCRYPTED_DATA 0x05
#define TLV_STATE          0x06
#define TLV_ERROR          0x07
#define TLV_RETRY_DELAY    0x08
#define TLV_CERTIFICATE    0x09
#define TLV_SIGNATURE      0x0A
#define TLV_PERMISSIONS    0x0B
#define TLV_FRAGMENT_DATA  0x0C
#define TLV_FRAGMENT_LAST  0x0D
#define TLV_FLAGS          0x13
#define TLV_SEPARATOR      0xFF

/* HAP Table 4-4 Pairing Methods */
#define HAP_METHOD_PAIR_SETUP       0x00
#define HAP_METHOD_PAIR_SETUP_AUTH  0x01
#define HAP_METHOD_PAIR_VERIFY      0x02
#define HAP_METHOD_ADD_PAIRING      0x03
#define HAP_METHOD_REMOVE_PAIRING   0x04
#define HAP_METHOD_LIST_PAIRINGS    0x05

/* HAP Table 4-5 Error Codes */
#define HAP_ERR_UNKNOWN        0x01
#define HAP_ERR_AUTHENTICATION 0x02
#define HAP_ERR_BACKOFF        0x03
#define HAP_ERR_MAX_PEERS      0x04
#define HAP_ERR_MAX_TRIES      0x05
#define HAP_ERR_UNAVAILABLE    0x06
#define HAP_ERR_BUSY           0x07

typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t len;
    int overflow;
} tlv_writer_t;

void tlv_writer_init(tlv_writer_t *w, uint8_t *buf, size_t cap);
void tlv_write_bytes(tlv_writer_t *w, uint8_t type, const uint8_t *data, size_t len);
void tlv_write_u8(tlv_writer_t *w, uint8_t type, uint8_t val);
void tlv_write_str(tlv_writer_t *w, uint8_t type, const char *s);
void tlv_write_separator(tlv_writer_t *w);

/*
 * 从 TLV8 缓冲区提取指定 tag 的完整值（自动拼接相邻同 tag 的 >255B 分片）。
 * 找到返回 >= 0（实际写入 out 的长度，若 out==NULL 则仅返回所需长度）；未找到返回 -1；缓冲不足返回 -2。
 */
int tlv_find(const uint8_t *in, size_t in_len, uint8_t tag, uint8_t *out, size_t out_cap);

/* 读取单字节整数 tag，成功返回 0，否则 -1 */
int tlv_find_u8(const uint8_t *in, size_t in_len, uint8_t tag, uint8_t *out_val);

#endif /* VW_HAP_TLV_H */
