/* SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0 */
/*
 * hap_tlv.c - Apple HAP R2 TLV8 编解码实现
 */
#include "hap_tlv.h"
#include <string.h>

void tlv_writer_init(tlv_writer_t *w, uint8_t *buf, size_t cap) {
    w->buf = buf;
    w->cap = cap;
    w->len = 0;
    w->overflow = 0;
}

void tlv_write_bytes(tlv_writer_t *w, uint8_t type, const uint8_t *data, size_t len) {
    if (len == 0) {
        if (w->len + 2 > w->cap) { w->overflow = 1; return; }
        w->buf[w->len++] = type;
        w->buf[w->len++] = 0;
        return;
    }
    size_t off = 0;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > 255) chunk = 255;
        if (w->len + 2 + chunk > w->cap) { w->overflow = 1; return; }
        w->buf[w->len++] = type;
        w->buf[w->len++] = (uint8_t)chunk;
        memcpy(w->buf + w->len, data + off, chunk);
        w->len += chunk;
        off += chunk;
    }
}

void tlv_write_u8(tlv_writer_t *w, uint8_t type, uint8_t val) {
    tlv_write_bytes(w, type, &val, 1);
}

void tlv_write_str(tlv_writer_t *w, uint8_t type, const char *s) {
    tlv_write_bytes(w, type, (const uint8_t *)s, strlen(s));
}

void tlv_write_separator(tlv_writer_t *w) {
    tlv_write_bytes(w, TLV_SEPARATOR, NULL, 0);
}

int tlv_find(const uint8_t *in, size_t in_len, uint8_t tag, uint8_t *out, size_t out_cap) {
    size_t pos = 0;
    int found = 0;
    size_t total = 0;

    while (pos + 2 <= in_len) {
        uint8_t t = in[pos];
        uint8_t l = in[pos + 1];
        if (pos + 2 + l > in_len) break;
        const uint8_t *v = in + pos + 2;
        pos += 2 + l;

        if (t == tag) {
            found = 1;
            if (out) {
                if (total + l > out_cap) return -2;
                if (l > 0) memcpy(out + total, v, l);
            }
            total += l;
        } else if (found) {
            /* 相邻分片结束，遇到其他 tag 立即停止 */
            break;
        }
    }
    return found ? (int)total : -1;
}

int tlv_find_u8(const uint8_t *in, size_t in_len, uint8_t tag, uint8_t *out_val) {
    uint8_t b = 0;
    int n = tlv_find(in, in_len, tag, &b, 1);
    if (n != 1) return -1;
    *out_val = b;
    return 0;
}
