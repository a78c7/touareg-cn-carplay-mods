/* SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0 */
/*
 * hap_mdns.c - 途锐 CarPlay 多网卡双栈 (IPv4 + IPv6) Apple HAP R2 _hap._tcp.local. mDNS 广播与自愈应答器
 *
 * 关键加固点：
 *   1. 严格校验 getifaddrs / if_nametoindex / IP_ADD_MEMBERSHIP / IP_MULTICAST_IF 返回值，
 *      任何一项失败绝不伪报 Ready，立即释放套接字并返回失败，交由主循环用单调时钟重试；
 *   2. 默认 auto 模式自动发现所有 CarPlay 专用网卡（无线 bcm0/bcm1、有线 carplayX/ncmX），
 *      读取每张网卡的真实动态 IPv4 与掩码，严格排除 bcm2（外部热点）与 ecmX（4G 蜂窝）；
 *   3. 周期性 hap_mdns_refresh() 监控网卡上线/掉线/IP 变化/if_index 变化与 sendto 报错，
 *      车机冷启后 bcm0 延迟上线、hostapd 重启或插拔有线 CarPlay 均可秒级自愈重加组并宣告。
 */
#include "hap_mdns.h"
#include "third_party/monocypher-ed25519.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static void base64_encode_4(const uint8_t in[4], char out[9]) {
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    out[0] = tbl[(in[0] >> 2) & 0x3F];
    out[1] = tbl[((in[0] & 0x03) << 4) | ((in[1] >> 4) & 0x0F)];
    out[2] = tbl[((in[1] & 0x0F) << 2) | ((in[2] >> 6) & 0x03)];
    out[3] = tbl[in[2] & 0x3F];
    out[4] = tbl[(in[3] >> 2) & 0x3F];
    out[5] = tbl[(in[3] & 0x03) << 4];
    out[6] = '=';
    out[7] = '=';
    out[8] = '\0';
}

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)(v & 0xFF); }
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)(v & 0xFF);
}

static int is_carplay_iface_name(const char *name) {
    if (!name || !name[0]) return 0;
    /* 严格白名单：仅允许无线 CarPlay AP (bcm0/bcm1) 与有线 CarPlay 网卡 (carplayX/ncmX) */
    /* 明确排除 bcm2 (外部热点)、ecmX (4G 蜂窝)、mmxX、loX 等非 CarPlay 网卡 */
    if (strcmp(name, "bcm0") == 0 || strcmp(name, "bcm1") == 0) return 1;
    if (strncmp(name, "carplay", 7) == 0) return 1;
    if (strncmp(name, "ncm", 3) == 0) return 1;
    return 0;
}

static uint32_t default_mask_for_ip(uint32_t ip_be) {
    uint32_t h = ntohl(ip_be);
    uint8_t b0 = (uint8_t)((h >> 24) & 0xFF);
    uint8_t b1 = (uint8_t)((h >> 16) & 0xFF);
    if (b0 == 127) return htonl(0xFF000000u);
    if (b0 == 169 && b1 == 254) return htonl(0xFFFF0000u);
    return htonl(0xFFFFFF00u);
}

static int scan_target_interfaces(const hap_mdns_t *m, hap_mdns_if_t out[], int max_out) {
    struct ifaddrs *ifap = NULL;
    if (getifaddrs(&ifap) < 0 || !ifap) {
        return -1;
    }

    int have_req_ip = 0;
    uint32_t req_ip_be = 0;
    if (!m->auto_mode && m->req_ip[0] && strcmp(m->req_ip, "auto") != 0) {
        struct in_addr a;
        if (inet_aton(m->req_ip, &a) != 0) {
            have_req_ip = 1;
            req_ip_be = a.s_addr;
        } else {
            freeifaddrs(ifap);
            return 0;
        }
    }

    int cnt = 0;
    /* 第一遍：采集所有匹配的 IPv4 网卡（保持既有优先级与单网卡去重行为） */
    for (struct ifaddrs *ifa = ifap; ifa != NULL && cnt < max_out; ifa = ifa->ifa_next) {
        if (!ifa->ifa_name || !ifa->ifa_addr) continue;
        if (ifa->ifa_addr->sa_family != AF_INET) continue;
        if ((ifa->ifa_flags & IFF_UP) == 0) continue;

        if (m->auto_mode) {
            if (!is_carplay_iface_name(ifa->ifa_name)) continue;
        } else {
            if (strcmp(ifa->ifa_name, m->req_iface) != 0) continue;
        }

        const struct sockaddr_in *sin = (const struct sockaddr_in *)ifa->ifa_addr;
        uint32_t ip_be = sin->sin_addr.s_addr;
        uint32_t ip_h = ntohl(ip_be);
        uint8_t b0 = (uint8_t)((ip_h >> 24) & 0xFF);
        if (ip_be == 0) continue;
        if (m->auto_mode && b0 == 127) continue;
        if (have_req_ip && ip_be != req_ip_be) continue;

        unsigned int idx = if_nametoindex(ifa->ifa_name);
        if (idx == 0) continue;

        /* 去重同一 (name, ip_be) */
        int dup = 0;
        for (int k = 0; k < cnt; k++) {
            if (out[k].has_v4 && out[k].ip_be == ip_be && strcmp(out[k].name, ifa->ifa_name) == 0) {
                dup = 1;
                break;
            }
        }
        if (dup) continue;

        hap_mdns_if_t *dst = &out[cnt];
        memset(dst, 0, sizeof(*dst));
        snprintf(dst->name, sizeof(dst->name), "%s", ifa->ifa_name);
        dst->has_v4 = 1;
        dst->ip_be = ip_be;
        dst->if_idx = idx;
        if (ifa->ifa_netmask && ifa->ifa_netmask->sa_family == AF_INET) {
            const struct sockaddr_in *nm = (const struct sockaddr_in *)ifa->ifa_netmask;
            dst->mask_be = nm->sin_addr.s_addr ? nm->sin_addr.s_addr : default_mask_for_ip(ip_be);
        } else {
            dst->mask_be = default_mask_for_ip(ip_be);
        }
        inet_ntop(AF_INET, &sin->sin_addr, dst->ip_str, sizeof(dst->ip_str));
        cnt++;
    }

    /* 第二遍：为已有 CarPlay 网卡补充链路本地 IPv6（fe80::），并收录纯 IPv6 有线 CarPlay 网卡（无 IPv4） */
    if (!have_req_ip) {
        for (struct ifaddrs *ifa = ifap; ifa != NULL; ifa = ifa->ifa_next) {
            if (!ifa->ifa_name || !ifa->ifa_addr) continue;
            if (ifa->ifa_addr->sa_family != AF_INET6) continue;
            if ((ifa->ifa_flags & IFF_UP) == 0) continue;

            if (m->auto_mode) {
                if (!is_carplay_iface_name(ifa->ifa_name)) continue;
            } else {
                if (strcmp(ifa->ifa_name, m->req_iface) != 0) continue;
            }

            const struct sockaddr_in6 *sin6 = (const struct sockaddr_in6 *)ifa->ifa_addr;
            if (!IN6_IS_ADDR_LINKLOCAL(&sin6->sin6_addr)) continue;

            unsigned int idx = if_nametoindex(ifa->ifa_name);
            if (idx == 0) continue;

            uint8_t clean6[16];
            memcpy(clean6, sin6->sin6_addr.s6_addr, 16);
            /* BSD/QNX/macOS KAME 内核会在链路本地地址 byte[2..3] 嵌入 scope_id，写入 DNS AAAA 前必须清零 */
            clean6[2] = 0;
            clean6[3] = 0;

            int matched = -1;
            for (int k = 0; k < cnt; k++) {
                if (strcmp(out[k].name, ifa->ifa_name) == 0) {
                    matched = k;
                    break;
                }
            }
            if (matched >= 0) {
                if (!out[matched].has_v6) {
                    out[matched].has_v6 = 1;
                    memcpy(out[matched].ip6, clean6, 16);
                    struct in6_addr tmp6;
                    memcpy(tmp6.s6_addr, clean6, 16);
                    inet_ntop(AF_INET6, &tmp6, out[matched].ip6_str, sizeof(out[matched].ip6_str));
                }
            } else if (cnt < max_out) {
                hap_mdns_if_t *dst = &out[cnt];
                memset(dst, 0, sizeof(*dst));
                snprintf(dst->name, sizeof(dst->name), "%s", ifa->ifa_name);
                dst->has_v6 = 1;
                dst->if_idx = idx;
                memcpy(dst->ip6, clean6, 16);
                struct in6_addr tmp6;
                memcpy(tmp6.s6_addr, clean6, 16);
                inet_ntop(AF_INET6, &tmp6, dst->ip6_str, sizeof(dst->ip6_str));
                cnt++;
            }
        }
    }

    freeifaddrs(ifap);
    return cnt;
}

static int iface_sets_equal(const hap_mdns_if_t *a, int na, const hap_mdns_if_t *b, int nb) {
    if (na != nb) return 0;
    for (int i = 0; i < na; i++) {
        int found = 0;
        for (int j = 0; j < nb; j++) {
            if (a[i].has_v4 == b[j].has_v4
                && a[i].ip_be == b[j].ip_be
                && a[i].mask_be == b[j].mask_be
                && a[i].has_v6 == b[j].has_v6
                && memcmp(a[i].ip6, b[j].ip6, 16) == 0
                && a[i].if_idx == b[j].if_idx
                && strcmp(a[i].name, b[j].name) == 0) {
                found = 1;
                break;
            }
        }
        if (!found) return 0;
    }
    return 1;
}

static void close_sockets_only(hap_mdns_t *m) {
    if (m->u4_fd >= 0) { close(m->u4_fd); m->u4_fd = -1; }
    if (m->u6_fd >= 0) { close(m->u6_fd); m->u6_fd = -1; }
    m->num_ifs = 0;
    m->if_idx = 0;
    m->ip_be = 0;
    m->ip_str[0] = '\0';
    m->enabled = 0;
    m->needs_refresh = 0;
}

static int bind_and_join_candidates(hap_mdns_t *m, const hap_mdns_if_t cand[], int ncand) {
    close_sockets_only(m);
    if (ncand <= 0) return -1;

    uint16_t mport = m->mdns_port ? m->mdns_port : 5353;
    int yes = 1;

    int any_v4_cand = 0;
    for (int i = 0; i < ncand; i++) {
        if (cand[i].has_v4) any_v4_cand = 1;
    }

    int u4 = -1;
    int joined_v4 = 0;
    int v4_ok[HAP_MDNS_MAX_IFS];
    memset(v4_ok, 0, sizeof(v4_ok));

    if (any_v4_cand) {
        u4 = socket(AF_INET, SOCK_DGRAM, 0);
        if (u4 < 0) {
            printf("[MDNS] socket(AF_INET) failed: %s\n", strerror(errno));
        } else {
            if (setsockopt(u4, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) < 0) {
                printf("[MDNS] v4 SO_REUSEADDR failed: %s\n", strerror(errno));
            }
#ifdef SO_REUSEPORT
            if (setsockopt(u4, SOL_SOCKET, SO_REUSEPORT, &yes, sizeof(yes)) < 0) {
                printf("[MDNS] v4 SO_REUSEPORT failed: %s\n", strerror(errno));
            }
#endif
            struct sockaddr_in b4;
            memset(&b4, 0, sizeof(b4));
            b4.sin_family = AF_INET;
            b4.sin_port = htons(mport);
            b4.sin_addr.s_addr = htonl(INADDR_ANY);
            if (bind(u4, (struct sockaddr *)&b4, sizeof(b4)) < 0) {
                printf("[MDNS] v4 bind(*:%u) failed: %s\n", (unsigned)mport, strerror(errno));
                close(u4);
                u4 = -1;
            } else {
                unsigned char ttl = 255;
                if (setsockopt(u4, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl)) < 0) {
                    printf("[MDNS] v4 IP_MULTICAST_TTL failed: %s\n", strerror(errno));
                }
                struct in_addr mcast4;
                inet_aton("224.0.0.251", &mcast4);

                for (int i = 0; i < ncand && i < HAP_MDNS_MAX_IFS; i++) {
                    if (!cand[i].has_v4) continue;
                    struct in_addr if_addr;
                    if_addr.s_addr = cand[i].ip_be;

                    struct ip_mreq mr;
                    memset(&mr, 0, sizeof(mr));
                    mr.imr_multiaddr = mcast4;
                    mr.imr_interface = if_addr;

                    if (setsockopt(u4, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mr, sizeof(mr)) < 0) {
                        printf("[MDNS] IP_ADD_MEMBERSHIP failed on %s (%s): %s\n",
                               cand[i].name, cand[i].ip_str, strerror(errno));
                        continue;
                    }
                    if (setsockopt(u4, IPPROTO_IP, IP_MULTICAST_IF, &if_addr, sizeof(if_addr)) < 0) {
                        printf("[MDNS] IP_MULTICAST_IF failed on %s (%s): %s\n",
                               cand[i].name, cand[i].ip_str, strerror(errno));
                        continue;
                    }
                    v4_ok[i] = 1;
                    joined_v4++;
                }
                if (joined_v4 == 0) {
                    close(u4);
                    u4 = -1;
                }
            }
        }
    }

    /* 开启 IPv6 ff02::fb 监听（适配纯 IPv6 有线 CarPlay 及无线双栈 iPhone） */
    int u6 = -1;
    int joined_v6 = 0;
    int v6_ok[HAP_MDNS_MAX_IFS];
    memset(v6_ok, 0, sizeof(v6_ok));

    int fd6 = socket(AF_INET6, SOCK_DGRAM, 0);
    if (fd6 >= 0) {
        setsockopt(fd6, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
#ifdef SO_REUSEPORT
        setsockopt(fd6, SOL_SOCKET, SO_REUSEPORT, &yes, sizeof(yes));
#endif
        int v6only = 1;
        setsockopt(fd6, IPPROTO_IPV6, IPV6_V6ONLY, &v6only, sizeof(v6only));
#ifdef IPV6_MULTICAST_HOPS
        int hops = 255;
        setsockopt(fd6, IPPROTO_IPV6, IPV6_MULTICAST_HOPS, &hops, sizeof(hops));
#endif
        struct sockaddr_in6 b6;
        memset(&b6, 0, sizeof(b6));
        b6.sin6_family = AF_INET6;
        b6.sin6_port = htons(mport);
        if (bind(fd6, (struct sockaddr *)&b6, sizeof(b6)) == 0) {
            for (int i = 0; i < ncand && i < HAP_MDNS_MAX_IFS; i++) {
                if (cand[i].if_idx == 0) continue;
                if (!v4_ok[i] && !cand[i].has_v6) continue;
                struct ipv6_mreq mr6;
                memset(&mr6, 0, sizeof(mr6));
                inet_pton(AF_INET6, "ff02::fb", &mr6.ipv6mr_multiaddr);
                mr6.ipv6mr_interface = cand[i].if_idx;
                if (setsockopt(fd6, IPPROTO_IPV6, IPV6_JOIN_GROUP, &mr6, sizeof(mr6)) == 0) {
                    v6_ok[i] = 1;
                    joined_v6++;
                } else {
                    printf("[MDNS] IPV6_JOIN_GROUP skipped on %s (idx=%u): %s\n",
                           cand[i].name, cand[i].if_idx, strerror(errno));
                }
            }
            if (joined_v6 > 0) {
                u6 = fd6;
            } else {
                close(fd6);
            }
        } else {
            printf("[MDNS] v6 bind([::]:%u) skipped: %s\n", (unsigned)mport, strerror(errno));
            close(fd6);
        }
    }

    int out_cnt = 0;
    for (int i = 0; i < ncand && i < HAP_MDNS_MAX_IFS && out_cnt < HAP_MDNS_MAX_IFS; i++) {
        if (!v4_ok[i] && !v6_ok[i]) continue;
        m->ifs[out_cnt] = cand[i];
        m->ifs[out_cnt].v4_joined = v4_ok[i];
        m->ifs[out_cnt].v6_joined = v6_ok[i];
        out_cnt++;
    }

    if (out_cnt == 0) {
        if (u4 >= 0) close(u4);
        if (u6 >= 0) close(u6);
        return -1;
    }

    m->u4_fd = u4;
    m->u6_fd = u6;
    m->num_ifs = out_cnt;
    m->if_idx = m->ifs[0].if_idx;
    m->ip_be = m->ifs[0].ip_be;
    snprintf(m->ip_str, sizeof(m->ip_str), "%s",
             m->ifs[0].has_v4 ? m->ifs[0].ip_str : m->ifs[0].ip6_str);

    m->enabled = 1;
    m->needs_refresh = 0;
    m->log_wait_suppressed = 0;

    char summary[384];
    size_t pos = 0;
    summary[0] = '\0';
    for (int i = 0; i < m->num_ifs && pos + 80 < sizeof(summary); i++) {
        const char *addr_lbl = m->ifs[i].has_v4 ? m->ifs[i].ip_str : m->ifs[i].ip6_str;
        pos += (size_t)snprintf(summary + pos, sizeof(summary) - pos,
                                "%s%s=%s%s%s(idx=%u,v4=%d,v6=%d)",
                                i > 0 ? ", " : "",
                                m->ifs[i].name, addr_lbl,
                                (m->ifs[i].has_v4 && m->ifs[i].has_v6) ? "+" : "",
                                (m->ifs[i].has_v4 && m->ifs[i].has_v6) ? m->ifs[i].ip6_str : "",
                                m->ifs[i].if_idx, m->ifs[i].v4_joined, m->ifs[i].v6_joined);
    }
    printf("[MDNS] Ready (count=%d port=%u): [%s] hap=%u id=%s sh=%s sf=%d c#=%u\n",
           m->num_ifs, (unsigned)mport, summary, (unsigned)m->hap_port,
           m->device_id, m->setup_hash, m->paired ? 0 : 1, (unsigned)m->config_num);
    return 0;
}

static int write_labels(uint8_t *buf, int off, int cap, const char *name) {
    if (off < 0 || cap < 0 || !buf || !name) return -1;
    const char *p = name;
    while (*p) {
        const char *dot = strchr(p, '.');
        size_t len = dot ? (size_t)(dot - p) : strlen(p);
        if (len == 0) {
            if (!dot) break;
            p = dot + 1;
            continue;
        }
        if (len > 63 || (int)len + 1 >= cap - off) return -1;
        buf[off++] = (uint8_t)len;
        memcpy(buf + off, p, len);
        off += (int)len;
        if (!dot) break;
        p = dot + 1;
    }
    if (off >= cap) return -1;
    buf[off++] = 0;
    return off;
}

static int write_txt_kv(uint8_t *buf, int off, int cap, const char *kv) {
    if (off < 0 || cap < 0 || !buf || !kv) return -1;
    size_t len = strlen(kv);
    if (len > 255 || (int)len + 1 > cap - off) return -1;
    buf[off++] = (uint8_t)len;
    memcpy(buf + off, kv, len);
    return off + (int)len;
}

static int build_hap_mdns_packet(const hap_mdns_t *m, const hap_mdns_if_t *lif, int include_v6, uint8_t *buf, int cap, uint16_t txid) {
    if (!m || !lif) return -1;
    int emit_v4 = lif->has_v4 ? 1 : 0;
    int emit_v6 = (include_v6 && lif->has_v6) ? 1 : ((!emit_v4 && lif->has_v6) ? 1 : 0);
    if (!emit_v4 && !emit_v6) return -1;

    char fq_svc[128], fq_host[128];
    snprintf(fq_svc, sizeof(fq_svc), "%s._hap._tcp.local", m->instance_name);
    snprintf(fq_host, sizeof(fq_host), "%s.local", m->host_label);
    /* 同时为有线 CarPlay 纯 IPv6 场景补发 touareg.local 的 A / AAAA 记录，
     * 解决 QNX IBM J9 MdnsResponder 无法发现纯 IPv6 carplay0 接口导致 http://touareg.local:6001/ 一直转圈的问题 */
    int emit_alias = (strcmp(fq_host, "touareg.local") != 0);
    int extra_recs = emit_alias ? (emit_v4 + emit_v6) : 0;

    memset(buf, 0, 12);
    put16(buf + 0, txid);
    put16(buf + 2, 0x8400); /* Response + Authoritative */
    put16(buf + 4, 0);      /* QDCOUNT */
    put16(buf + 6, (uint16_t)(3 + emit_v4 + emit_v6 + extra_recs)); /* ANCOUNT: PTR, SRV, TXT + host/alias A & AAAA */
    put16(buf + 8, 0);
    put16(buf + 10, 0);

    int off = 12;

    /* 1. PTR: _hap._tcp.local -> <instance>._hap._tcp.local */
    off = write_labels(buf, off, cap, "_hap._tcp.local");
    if (off < 0 || off + 10 > cap) return -1;
    put16(buf + off, 12); off += 2;    /* PTR */
    put16(buf + off, 1);  off += 2;    /* IN (shared, no cache-flush) */
    put32(buf + off, 4500); off += 4;
    int rdlen_pos = off; off += 2;
    int rstart = off;
    off = write_labels(buf, off, cap, fq_svc);
    if (off < 0) return -1;
    put16(buf + rdlen_pos, (uint16_t)(off - rstart));

    /* 2. SRV: <instance>._hap._tcp.local -> <host>.local:<port> */
    off = write_labels(buf, off, cap, fq_svc);
    if (off < 0 || off + 16 > cap) return -1;
    put16(buf + off, 33);     off += 2; /* SRV */
    put16(buf + off, 0x8001); off += 2; /* IN + cache-flush */
    put32(buf + off, 120);    off += 4;
    rdlen_pos = off; off += 2;
    rstart = off;
    put16(buf + off, 0); off += 2; /* priority */
    put16(buf + off, 0); off += 2; /* weight */
    put16(buf + off, m->hap_port); off += 2;
    off = write_labels(buf, off, cap, fq_host);
    if (off < 0) return -1;
    put16(buf + rdlen_pos, (uint16_t)(off - rstart));

    /* 3. TXT: HAP R2 必选键值 */
    off = write_labels(buf, off, cap, fq_svc);
    if (off < 0 || off + 10 > cap) return -1;
    put16(buf + off, 16);     off += 2; /* TXT */
    put16(buf + off, 0x8001); off += 2; /* IN + cache-flush */
    put32(buf + off, 4500);   off += 4;
    rdlen_pos = off; off += 2;
    rstart = off;

    char kv[96];
    snprintf(kv, sizeof(kv), "c#=%u", (unsigned)m->config_num);
    off = write_txt_kv(buf, off, cap, kv);
    off = write_txt_kv(buf, off, cap, "ff=0");
    snprintf(kv, sizeof(kv), "id=%s", m->device_id);
    off = write_txt_kv(buf, off, cap, kv);
    snprintf(kv, sizeof(kv), "md=%s", m->instance_name);
    off = write_txt_kv(buf, off, cap, kv);
    off = write_txt_kv(buf, off, cap, "pv=1.1");
    snprintf(kv, sizeof(kv), "s#=%u", (unsigned)m->state_num);
    off = write_txt_kv(buf, off, cap, kv);
    snprintf(kv, sizeof(kv), "sf=%d", m->paired ? 0 : 1);
    off = write_txt_kv(buf, off, cap, kv);
    snprintf(kv, sizeof(kv), "ci=%d", m->category_id);
    off = write_txt_kv(buf, off, cap, kv);
    if (m->setup_hash[0]) {
        snprintf(kv, sizeof(kv), "sh=%s", m->setup_hash);
        off = write_txt_kv(buf, off, cap, kv);
    }
    if (off < 0) return -1;
    put16(buf + rdlen_pos, (uint16_t)(off - rstart));

    /* 4. A: <host>.local -> 本网卡真实 IPv4（若存在） */
    if (emit_v4) {
        off = write_labels(buf, off, cap, fq_host);
        if (off < 0 || off + 14 > cap) return -1;
        put16(buf + off, 1);      off += 2; /* A */
        put16(buf + off, 0x8001); off += 2; /* IN + cache-flush */
        put32(buf + off, 120);    off += 4;
        put16(buf + off, 4);      off += 2;
        memcpy(buf + off, &lif->ip_be, 4);
        off += 4;
    }

    /* 5. AAAA: <host>.local -> 本网卡链路本地 IPv6（用于纯 IPv6 有线 CarPlay 与 IPv6 应答） */
    if (emit_v6) {
        off = write_labels(buf, off, cap, fq_host);
        if (off < 0 || off + 26 > cap) return -1;
        put16(buf + off, 28);     off += 2; /* AAAA */
        put16(buf + off, 0x8001); off += 2; /* IN + cache-flush */
        put32(buf + off, 120);    off += 4;
        put16(buf + off, 16);     off += 2;
        memcpy(buf + off, lif->ip6, 16);
        off += 16;
    }

    /* 6. touareg.local 别名 A / AAAA（直连 :6001 网页与快捷指令，兼容纯 IPv6 carplay0） */
    if (emit_alias && emit_v4) {
        off = write_labels(buf, off, cap, "touareg.local");
        if (off < 0 || off + 14 > cap) return -1;
        put16(buf + off, 1);      off += 2; /* A */
        put16(buf + off, 0x8001); off += 2; /* IN + cache-flush */
        put32(buf + off, 120);    off += 4;
        put16(buf + off, 4);      off += 2;
        memcpy(buf + off, &lif->ip_be, 4);
        off += 4;
    }
    if (emit_alias && emit_v6) {
        off = write_labels(buf, off, cap, "touareg.local");
        if (off < 0 || off + 26 > cap) return -1;
        put16(buf + off, 28);     off += 2; /* AAAA */
        put16(buf + off, 0x8001); off += 2; /* IN + cache-flush */
        put32(buf + off, 120);    off += 4;
        put16(buf + off, 16);     off += 2;
        memcpy(buf + off, lif->ip6, 16);
        off += 16;
    }

    return off;
}

static int parse_qname(const uint8_t *pkt, int pkt_len, int off, char *out, int out_cap) {
    int pos = off, olen = 0, jumped = 0, orig_end = -1;
    for (int guard = 0; guard < 40 && pos < pkt_len; guard++) {
        uint8_t l = pkt[pos];
        if (l == 0) {
            if (!jumped) orig_end = pos + 1;
            break;
        }
        if ((l & 0xC0) == 0xC0) {
            if (pos + 1 >= pkt_len) return -1;
            int ptr = ((l & 0x3F) << 8) | pkt[pos + 1];
            if (!jumped) orig_end = pos + 2;
            jumped = 1;
            pos = ptr;
            continue;
        }
        pos++;
        if (pos + l > pkt_len) return -1;
        if (olen > 0 && olen + 1 < out_cap) out[olen++] = '.';
        for (int i = 0; i < l && olen + 1 < out_cap; i++) {
            out[olen++] = (char)tolower((unsigned char)pkt[pos + i]);
        }
        pos += l;
    }
    if (olen < out_cap) out[olen] = '\0';
    return orig_end;
}

static int query_matches_hap(const hap_mdns_t *m, const uint8_t *rx, int n, int *want_unicast) {
    if (n < 12) return 0;
    uint16_t flags = (uint16_t)((rx[2] << 8) | rx[3]);
    if (flags & 0x8000) return 0; /* 忽略响应包，只响应查询 */
    uint16_t qdcount = (uint16_t)((rx[4] << 8) | rx[5]);
    if (qdcount == 0 || qdcount > 24) return 0;

    char inst_lc[64], host_lc[64];
    inst_lc[0] = '\0';
    host_lc[0] = '\0';
    for (size_t i = 0; i < sizeof(inst_lc) - 1 && m->instance_name[i]; i++) {
        inst_lc[i] = (char)tolower((unsigned char)m->instance_name[i]);
        inst_lc[i + 1] = '\0';
    }
    for (size_t i = 0; i < sizeof(host_lc) - 1 && m->host_label[i]; i++) {
        host_lc[i] = (char)tolower((unsigned char)m->host_label[i]);
        host_lc[i + 1] = '\0';
    }

    int off = 12;
    int matched = 0;
    *want_unicast = 0;
    for (int q = 0; q < qdcount && off > 0 && off + 4 <= n; q++) {
        char qname[256];
        qname[0] = '\0';
        int next = parse_qname(rx, n, off, qname, (int)sizeof(qname));
        if (next < 0 || next + 4 > n) break;
        uint16_t qclass = (uint16_t)((rx[next + 2] << 8) | rx[next + 3]);
        off = next + 4;

        if (strstr(qname, "_hap._tcp") != NULL
            || strstr(qname, "_services._dns-sd._udp") != NULL
            || strcmp(qname, "touareg.local") == 0
            || (inst_lc[0] && strstr(qname, inst_lc) != NULL)
            || (host_lc[0] && strstr(qname, host_lc) != NULL)) {
            matched = 1;
            if (qclass & 0x8000) *want_unicast = 1;
        }
    }
    return matched;
}

static int find_if_for_peer_v4(const hap_mdns_t *m, uint32_t peer_be) {
    for (int i = 0; i < m->num_ifs; i++) {
        if (!m->ifs[i].has_v4 || !m->ifs[i].v4_joined) continue;
        if ((peer_be & m->ifs[i].mask_be) == (m->ifs[i].ip_be & m->ifs[i].mask_be)) {
            return i;
        }
    }
    return -1;
}

int hap_mdns_peer_allowed(const hap_mdns_t *m, uint32_t peer_ip_be) {
    if (!m || m->num_ifs <= 0) return 0;
    return find_if_for_peer_v4(m, peer_ip_be) >= 0 ? 1 : 0;
}

int hap_mdns_peer_allowed_v6(const hap_mdns_t *m, const struct sockaddr_in6 *peer) {
    if (!peer) return 0;
    if (IN6_IS_ADDR_LOOPBACK(&peer->sin6_addr)) return 1;
    if (IN6_IS_ADDR_V4MAPPED(&peer->sin6_addr)) {
        uint32_t v4_be = 0;
        memcpy(&v4_be, peer->sin6_addr.s6_addr + 12, 4);
        if (m && hap_mdns_peer_allowed(m, v4_be)) return 1;
        uint32_t h = ntohl(v4_be);
        uint8_t b0 = (uint8_t)((h >> 24) & 0xFF);
        uint8_t b1 = (uint8_t)((h >> 16) & 0xFF);
        uint8_t b2 = (uint8_t)((h >> 8) & 0xFF);
        if (b0 == 127) return 1;
        if (b0 == 10 && (b1 == 174 || b1 == 173) && b2 == 189) return 1;
        if (b0 == 169 && b1 == 254) return 1;
        return 0;
    }
    if (IN6_IS_ADDR_LINKLOCAL(&peer->sin6_addr)) {
        unsigned int scope = peer->sin6_scope_id;
        if (scope != 0) {
            if (m) {
                for (int i = 0; i < m->num_ifs; i++) {
                    if (m->ifs[i].if_idx == scope) return 1;
                }
            }
            char ifname[IF_NAMESIZE];
            if (if_indextoname(scope, ifname) != NULL && is_carplay_iface_name(ifname)) {
                return 1;
            }
        }
        return 0;
    }
    return 0;
}

static int announce_on_iface(hap_mdns_t *m, int idx, uint16_t txid) {
    if (idx < 0 || idx >= m->num_ifs) return -1;
    const hap_mdns_if_t *lif = &m->ifs[idx];
    uint16_t mport = m->mdns_port ? m->mdns_port : 5353;

    int sent_ok = 0;
    if (m->u4_fd >= 0 && lif->v4_joined && lif->has_v4) {
        uint8_t pkt4[768];
        int len4 = build_hap_mdns_packet(m, lif, 0, pkt4, (int)sizeof(pkt4), txid);
        if (len4 > 0) {
            struct in_addr if_addr;
            if_addr.s_addr = lif->ip_be;
            if (setsockopt(m->u4_fd, IPPROTO_IP, IP_MULTICAST_IF, &if_addr, sizeof(if_addr)) == 0) {
                struct sockaddr_in dst4;
                memset(&dst4, 0, sizeof(dst4));
                dst4.sin_family = AF_INET;
                dst4.sin_port = htons(mport);
                inet_aton("224.0.0.251", &dst4.sin_addr);
                if (sendto(m->u4_fd, pkt4, (size_t)len4, 0, (struct sockaddr *)&dst4, sizeof(dst4)) >= 0) {
                    sent_ok = 1;
                }
            }
        }
    }
    if (m->u6_fd >= 0 && lif->v6_joined && lif->if_idx > 0) {
        uint8_t pkt6[768];
        int len6 = build_hap_mdns_packet(m, lif, 1, pkt6, (int)sizeof(pkt6), txid);
        if (len6 > 0) {
            unsigned int if_idx = lif->if_idx;
            if (setsockopt(m->u6_fd, IPPROTO_IPV6, IPV6_MULTICAST_IF, &if_idx, sizeof(if_idx)) == 0) {
                struct sockaddr_in6 dst6;
                memset(&dst6, 0, sizeof(dst6));
                dst6.sin6_family = AF_INET6;
                dst6.sin6_port = htons(mport);
                inet_pton(AF_INET6, "ff02::fb", &dst6.sin6_addr);
                dst6.sin6_scope_id = lif->if_idx;
                if (sendto(m->u6_fd, pkt6, (size_t)len6, 0, (struct sockaddr *)&dst6, sizeof(dst6)) >= 0) {
                    sent_ok = 1;
                }
            }
        }
    }
    return sent_ok ? 0 : -1;
}

int hap_mdns_init(
    hap_mdns_t *m,
    const char *iface_name,
    const char *ip_str,
    uint16_t hap_port,
    uint16_t mdns_port,
    const char *instance_name,
    const char *device_id,
    const char *setup_id,
    int category_id,
    uint32_t config_num,
    int paired
) {
    memset(m, 0, sizeof(*m));
    m->u4_fd = -1;
    m->u6_fd = -1;
    m->hap_port = hap_port;
    m->mdns_port = mdns_port ? mdns_port : 5353;
    m->category_id = category_id;
    m->config_num = config_num;
    m->state_num = 1;
    m->paired = paired ? 1 : 0;
    snprintf(m->instance_name, sizeof(m->instance_name), "%s", instance_name);
    snprintf(m->host_label, sizeof(m->host_label), "touareg-hk");
    snprintf(m->device_id, sizeof(m->device_id), "%s", device_id);
    snprintf(m->setup_id, sizeof(m->setup_id), "%s", setup_id ? setup_id : "TR7K");
    snprintf(m->req_iface, sizeof(m->req_iface), "%s", iface_name ? iface_name : "none");
    snprintf(m->req_ip, sizeof(m->req_ip), "%s", ip_str ? ip_str : "auto");

    /* 计算 HAP Setup Hash: sh = base64(SHA512(SetupID || DeviceID)[0..3]) */
    {
        char concat[64];
        snprintf(concat, sizeof(concat), "%s%s", m->setup_id, m->device_id);
        uint8_t digest[64];
        crypto_sha512(digest, (const uint8_t *)concat, strlen(concat));
        base64_encode_4(digest, m->setup_hash);
    }

    if (!iface_name || strcmp(iface_name, "none") == 0) {
        m->enabled = 0;
        return 0;
    }

    m->auto_mode = (strcmp(iface_name, "auto") == 0) ? 1 : 0;

    hap_mdns_if_t cand[HAP_MDNS_MAX_IFS];
    int ncand = scan_target_interfaces(m, cand, HAP_MDNS_MAX_IFS);
    if (ncand <= 0) {
        if (m->auto_mode) {
            printf("[MDNS] Waiting for CarPlay interface (bcm0/bcm1/carplay*/ncm*), none UP yet (err=%d)\n",
                   ncand < 0 ? errno : 0);
        } else {
            printf("[MDNS] Target interface %s (ip=%s) not UP/matched yet (if_idx=%u)\n",
                   m->req_iface, m->req_ip, if_nametoindex(m->req_iface));
        }
        m->enabled = 0;
        return -1;
    }

    if (bind_and_join_candidates(m, cand, ncand) != 0) {
        printf("[MDNS] Multicast join failed for all %d candidate interface(s), will retry\n", ncand);
        return -1;
    }
    return 0;
}

int hap_mdns_refresh(hap_mdns_t *m) {
    if (!m || strcmp(m->req_iface, "none") == 0) return 0;

    hap_mdns_if_t cand[HAP_MDNS_MAX_IFS];
    int ncand = scan_target_interfaces(m, cand, HAP_MDNS_MAX_IFS);
    if (ncand <= 0) {
        if (m->enabled) {
            printf("[MDNS] All CarPlay interfaces went down; pausing mDNS until interface returns\n");
            close_sockets_only(m);
        } else if (!m->log_wait_suppressed) {
            printf("[MDNS] Still waiting for %s interface...\n",
                   m->auto_mode ? "CarPlay (bcm0/bcm1/carplay*/ncm*)" : m->req_iface);
            m->log_wait_suppressed = 1;
        }
        return 0;
    }

    if (m->enabled && !m->needs_refresh && iface_sets_equal(m->ifs, m->num_ifs, cand, ncand)) {
        return 0;
    }

    printf("[MDNS] Interface change detected (was_enabled=%d needs_refresh=%d cand=%d), rebinding...\n",
           m->enabled, m->needs_refresh, ncand);
    if (bind_and_join_candidates(m, cand, ncand) == 0) {
        return 1;
    }
    return 0;
}

void hap_mdns_close(hap_mdns_t *m) {
    close_sockets_only(m);
}

void hap_mdns_announce(hap_mdns_t *m) {
    if (!m->enabled || m->num_ifs <= 0) return;
    int any_ok = 0;
    for (int i = 0; i < m->num_ifs; i++) {
        if (announce_on_iface(m, i, 0) == 0) {
            any_ok = 1;
        }
    }
    if (!any_ok) {
        printf("[MDNS] Announce sendto failed on all interfaces (errno=%d: %s); scheduling refresh\n",
               errno, strerror(errno));
        m->needs_refresh = 1;
    }
}

void hap_mdns_update_state(hap_mdns_t *m, int paired, uint32_t config_num) {
    m->paired = paired ? 1 : 0;
    m->config_num = config_num;
    printf("[MDNS] State updated: sf=%d c#=%u\n", m->paired ? 0 : 1, (unsigned)m->config_num);
    hap_mdns_announce(m);
}

void hap_mdns_handle_v4(hap_mdns_t *m) {
    if (m->u4_fd < 0 || !m->enabled) return;
    uint8_t rx[1500];
    struct sockaddr_in src;
    socklen_t slen = sizeof(src);
    ssize_t n = recvfrom(m->u4_fd, rx, sizeof(rx), 0, (struct sockaddr *)&src, &slen);
    if (n < 12) return;

    uint16_t mport = m->mdns_port ? m->mdns_port : 5353;
    int is_loopback_src = ((ntohl(src.sin_addr.s_addr) >> 24) & 0xFF) == 127;
    if (!is_loopback_src && ntohs(src.sin_port) == mport) {
        for (int i = 0; i < m->num_ifs; i++) {
            if (src.sin_addr.s_addr == m->ifs[i].ip_be) return;
        }
    }

    int want_uni = 0;
    if (!query_matches_hap(m, rx, (int)n, &want_uni)) return;

    /* 严格按子网匹配来包网卡，绝不把 TouaregAC 泄漏到 bcm2 (192.168.*) 或 ecm0 */
    int idx = find_if_for_peer_v4(m, src.sin_addr.s_addr);
    if (idx < 0) return;

    uint16_t txid = (uint16_t)((rx[0] << 8) | rx[1]);
    uint8_t rsp[768];
    int rlen = build_hap_mdns_packet(m, &m->ifs[idx], 0, rsp, (int)sizeof(rsp), want_uni ? txid : 0);
    if (rlen <= 0) return;

    struct in_addr if_addr;
    if_addr.s_addr = m->ifs[idx].ip_be;
    setsockopt(m->u4_fd, IPPROTO_IP, IP_MULTICAST_IF, &if_addr, sizeof(if_addr));

    struct sockaddr_in dst4;
    memset(&dst4, 0, sizeof(dst4));
    dst4.sin_family = AF_INET;
    dst4.sin_port = htons(mport);
    inet_aton("224.0.0.251", &dst4.sin_addr);
    if (sendto(m->u4_fd, rsp, (size_t)rlen, 0, (struct sockaddr *)&dst4, sizeof(dst4)) < 0) {
        m->needs_refresh = 1;
    }
    if (want_uni || ntohs(src.sin_port) != mport) {
        sendto(m->u4_fd, rsp, (size_t)rlen, 0, (struct sockaddr *)&src, slen);
    }
}

void hap_mdns_handle_v6(hap_mdns_t *m) {
    if (m->u6_fd < 0 || !m->enabled) return;
    uint8_t rx[1500];
    struct sockaddr_in6 src;
    socklen_t slen = sizeof(src);
    ssize_t n = recvfrom(m->u6_fd, rx, sizeof(rx), 0, (struct sockaddr *)&src, &slen);
    if (n < 12) return;

    int want_uni = 0;
    if (!query_matches_hap(m, rx, (int)n, &want_uni)) return;

    /* 若来包带 scope_id，精准在对应网卡双栈回发；否则在全部活跃 CarPlay 网卡双栈宣告 */
    int matched_idx = -1;
    if (src.sin6_scope_id != 0) {
        for (int i = 0; i < m->num_ifs; i++) {
            if (m->ifs[i].if_idx == src.sin6_scope_id) {
                matched_idx = i;
                break;
            }
        }
    }
    if (matched_idx >= 0) {
        announce_on_iface(m, matched_idx, 0);
        uint16_t mport = m->mdns_port ? m->mdns_port : 5353;
        if (want_uni || ntohs(src.sin6_port) != mport) {
            uint16_t txid = (uint16_t)((rx[0] << 8) | rx[1]);
            uint8_t rsp[768];
            int rlen = build_hap_mdns_packet(m, &m->ifs[matched_idx], 1, rsp, (int)sizeof(rsp), want_uni ? txid : 0);
            if (rlen > 0) {
                sendto(m->u6_fd, rsp, (size_t)rlen, 0, (struct sockaddr *)&src, slen);
            }
        }
    } else {
        hap_mdns_announce(m);
    }
}
