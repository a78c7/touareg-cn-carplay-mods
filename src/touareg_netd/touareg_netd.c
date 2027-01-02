/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial License 1.0.0 + LICENSE.ADDITIONAL-TERMS.md
 *
 * touareg_netd.c - MH2p (QNX 6.6 ARMv7) wireless console & mDNS daemon
 *
 * Features:
 *   1) RFC 6762 mDNS responder on CarPlay LAN (bcm0) & on-demand hotspot (bcm2): touareg.local -> interface IPv4
 *   2) Mobile HTTP console bound primarily to bcm0 (10.174.189.1:8080) + optional bcm2:8080 (never exposed on ecm0)
 *   3) PIN authentication (/mnt/app/eso/bin/apps/wifi_dev/web.pin), parked-only write lock (Seqlock SHM / /tmp/dash.state),
 *      strict input allowlists, and same-partition atomic file replacement (.new -> rename).
 *
 * Build dependencies: libc + libsocket only.
 */
#include "aeabi_shim.h"
#include "touareg_state_shm.h"
#ifdef __CPPCHECK__
#include <stddef.h>
#define OTA_VOICE_SHA "0000000000000000000000000000000000000000000000000000000000000000"
#define OTA_HOME_SHA  "0000000000000000000000000000000000000000000000000000000000000000"
static const unsigned char WEB_UI_HTML[] = { 0 };
static const size_t WEB_UI_HTML_LEN = 1;
#else
#include "web_ui_data.h"
#endif
#include "ota_util.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#ifndef __QNXNTO__
#include <sys/file.h>
#endif
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define IFACE_PRIMARY     "bcm0"
#define IFACE_HOTSPOT     "bcm2"
#define HTTP_PORT_DEFAULT 8080
#define MDNS_PORT         5353
#define MDNS_MCAST_IP     "224.0.0.251"
#define MDNS_HOST_LABEL   "touareg"

#define CLUSTER_DIR       "/mnt/app/eso/bin/apps/cluster"
#define CARLIFE_DIR       "/mnt/app/eso/bin/apps/carlife_mod"
#define POPUP_FILTER_DIR  "/mnt/app/eso/hmi/lsd/config/popup_filter"
#define POPUP_FILTER_JAR  "/mnt/app/eso/hmi/lsd/jars/VWPopupFilter.jar"
#define CLUSTER_NAV_JAR   "/mnt/app/eso/hmi/lsd/jars/VWClusterNav_v6.jar"
#define DASH_CONF_PATH    "/mnt/app/eso/bin/apps/cluster/dash.conf"
#define CL_CONF_PATH      "/mnt/app/eso/bin/apps/cluster/cl.conf"
#define WIFI_DIR          "/mnt/app/eso/bin/apps/wifi_dev"
#define WPA_CONF_PATH     "/mnt/app/eso/bin/apps/wifi_dev/wpa.conf"
#define WEB_PIN_PATH      "/mnt/app/eso/bin/apps/wifi_dev/web.pin"
#define SETUP_PIN_PATH    "/tmp/touareg_setup_pin"
#define DASH_STATE_PATH   "/tmp/dash.state"
#define APP_LOCK_PATH     "/var/run/touareg_app.lock"
#define TEMP_DEV_ON_PATH    "/tmp/wifi_dev_temp_on"
#define TEMP_DEV_OFF_PATH   "/tmp/wifi_dev_temp_off"
#define TEMP_DEV_REM_PATH   "/tmp/wifi_dev_temp_remain"
#define WPA_CTRL_STATE_PATH "/tmp/wpa_bcm2_ctrl_state"
#define WPA_CTRL_IDS_PATH   "/tmp/wpa_ctrl_netids"

#ifndef NETD_VERSION
#define NETD_VERSION "v25.4.4"
#endif

static int g_dry_test = 0;
static int g_conn_keepalive = 0;
static uint32_t g_bcm0_ip = 0;

static void advance_snprintf(size_t *l, size_t cap, int n) {
    if (!l || cap == 0 || n <= 0 || *l >= cap) return;
    if ((size_t)n >= cap - *l) *l = cap - 1;
    else *l += (size_t)n;
}

static size_t clamp_snprintf(int n, size_t cap) {
    if (n <= 0 || cap == 0) return 0;
    return ((size_t)n >= cap) ? (cap - 1) : (size_t)n;
}

static uint64_t diag_mono_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
    }
    return (uint64_t)time(NULL) * 1000ULL;
}

static void nlog(const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "[netd %lu] ", (unsigned long)time(NULL));
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

#ifndef TOUAREG_NETD_NO_MAIN
static volatile sig_atomic_t g_stop = 0;
static const char *g_iface = IFACE_PRIMARY;
static int g_http_port = HTTP_PORT_DEFAULT;

static void on_sig(int sig) { (void)sig; g_stop = 1; }

static uint32_t get_iface_ipv4(const char *ifname) {
    const char *override = getenv("NETD_BIND_ADDR");
    if (override && override[0] && strcmp(ifname, g_iface) == 0) {
        struct in_addr a;
        if (inet_aton(override, &a)) return a.s_addr;
    }
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return 0;
    struct ifreq ifr;
    memset(&ifr, 0, sizeof(ifr));
    strncpy(ifr.ifr_name, ifname, sizeof(ifr.ifr_name) - 1);
    uint32_t ip = 0;
    if (ioctl(fd, SIOCGIFADDR, &ifr) == 0) {
        struct sockaddr_in *sin = (struct sockaddr_in *)&ifr.ifr_addr;
        if (sin->sin_family == AF_INET) ip = sin->sin_addr.s_addr;
    }
    close(fd);
    return ip;
}
#endif

static void ip_to_str(uint32_t ip, char *buf, size_t sz) {
    struct in_addr a;
    a.s_addr = ip;
    const char *s = inet_ntoa(a);
    snprintf(buf, sz, "%s", s ? s : "0.0.0.0");
}

/* ==================== mDNS Responder (touareg.local) ==================== */

#ifndef TOUAREG_NETD_NO_MAIN
static void mdns_set_mcast_if(int fd, uint32_t if_ip, int add_membership) {
    if (fd < 0 || if_ip == 0) return;
    struct ip_mreq mreq;
    memset(&mreq, 0, sizeof(mreq));
    mreq.imr_multiaddr.s_addr = inet_addr(MDNS_MCAST_IP);
    mreq.imr_interface.s_addr = if_ip;
    if (add_membership > 0) {
        (void)setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq));
    } else if (add_membership < 0) {
        (void)setsockopt(fd, IPPROTO_IP, IP_DROP_MEMBERSHIP, &mreq, sizeof(mreq));
    }
}

static int open_mdns_sock(uint32_t if_ip) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
#ifdef SO_REUSEPORT
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &yes, sizeof(yes));
#endif
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(MDNS_PORT);
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        nlog("mdns bind 5353 failed: errno=%d", errno);
        close(fd);
        return -1;
    }
    if (if_ip != 0) {
        mdns_set_mcast_if(fd, if_ip, 1);
        struct in_addr out_if;
        out_if.s_addr = if_ip;
        setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &out_if, sizeof(out_if));
    }
    unsigned char ttl = 255, loop = 0;
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
    return fd;
}

static void send_mdns_reply(int fd, uint32_t ip_net, uint16_t txid, const struct sockaddr_in *unicast_to) {
    if (fd < 0 || ip_net == 0) return;
    struct in_addr out_if;
    out_if.s_addr = ip_net;
    (void)setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &out_if, sizeof(out_if));
    unsigned char pkt[64];
    size_t p = 0;
    pkt[p++] = (unsigned char)(txid >> 8);
    pkt[p++] = (unsigned char)(txid & 0xff);
    pkt[p++] = 0x84; pkt[p++] = 0x00;
    pkt[p++] = 0x00; pkt[p++] = 0x00;
    pkt[p++] = 0x00; pkt[p++] = 0x01;
    pkt[p++] = 0x00; pkt[p++] = 0x00;
    pkt[p++] = 0x00; pkt[p++] = 0x00;
    pkt[p++] = 7; memcpy(pkt + p, "touareg", 7); p += 7;
    pkt[p++] = 5; memcpy(pkt + p, "local", 5); p += 5;
    pkt[p++] = 0;
    pkt[p++] = 0x00; pkt[p++] = 0x01;
    pkt[p++] = 0x80; pkt[p++] = 0x01;
    pkt[p++] = 0x00; pkt[p++] = 0x00; pkt[p++] = 0x00; pkt[p++] = 120;
    pkt[p++] = 0x00; pkt[p++] = 0x04;
    memcpy(pkt + p, &ip_net, 4); p += 4;

    if (unicast_to) {
        sendto(fd, pkt, p, 0, (const struct sockaddr *)unicast_to, sizeof(*unicast_to));
    }
    pkt[0] = 0; pkt[1] = 0;
    struct sockaddr_in mcast;
    memset(&mcast, 0, sizeof(mcast));
    mcast.sin_family = AF_INET;
    mcast.sin_port = htons(MDNS_PORT);
    mcast.sin_addr.s_addr = inet_addr(MDNS_MCAST_IP);
    sendto(fd, pkt, p, 0, (const struct sockaddr *)&mcast, sizeof(mcast));
}

static void send_mdns_nodata(int fd, uint16_t txid, const struct sockaddr_in *unicast_to) {
    if (fd < 0 || !unicast_to) return;
    unsigned char pkt[12] = {
        (unsigned char)(txid >> 8), (unsigned char)(txid & 0xff),
        0x84, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    sendto(fd, pkt, sizeof(pkt), 0, (const struct sockaddr *)unicast_to, sizeof(*unicast_to));
}
#endif

static int dns_read_name(const unsigned char *buf, size_t len, size_t *pos, char *out, size_t out_sz) {
    size_t cur = *pos, o = 0;
    int jumped = 0, steps = 0;
    while (cur < len && steps++ < 32) {
        unsigned char c = buf[cur];
        if (c == 0) {
            if (!jumped) *pos = cur + 1;
            if (o > 0 && out[o - 1] == '.') o--;
            out[o] = '\0';
            return 0;
        }
        if ((c & 0xc0) == 0xc0) {
            if (cur + 1 >= len) return -1;
            size_t ptr = (size_t)(((c & 0x3f) << 8) | buf[cur + 1]);
            if (!jumped) { *pos = cur + 2; jumped = 1; }
            cur = ptr;
            continue;
        }
        if (c > 63 || cur + 1 + c > len || o + c + 2 >= out_sz) return -1;
        for (unsigned char i = 0; i < c; i++) out[o++] = (char)tolower(buf[cur + 1 + i]);
        out[o++] = '.';
        cur += 1 + c;
    }
    return -1;
}

#ifndef TOUAREG_NETD_NO_MAIN
static void handle_mdns_pkt(int fd, uint32_t bcm0_ip, uint32_t bcm2_ip) {
    unsigned char buf[1500];
    struct sockaddr_in from;
    socklen_t flen = sizeof(from);
    ssize_t n = recvfrom(fd, buf, sizeof(buf), 0, (struct sockaddr *)&from, &flen);
    if (n < 12 || (bcm0_ip == 0 && bcm2_ip == 0) || (buf[2] & 0x80)) return;
    /* 根据来源 IP 的 /24 网段精确选择回包接口（避免 bcm0/bcm2 双网卡串 IP） */
    uint32_t mask24 = htonl(0xFFFFFF00u);
    uint32_t reply_ip = 0;
    if (bcm2_ip != 0 && (from.sin_addr.s_addr & mask24) == (bcm2_ip & mask24)) {
        reply_ip = bcm2_ip;
    } else if (bcm0_ip != 0 && (from.sin_addr.s_addr & mask24) == (bcm0_ip & mask24)) {
        reply_ip = bcm0_ip;
    } else {
        reply_ip = (bcm0_ip != 0) ? bcm0_ip : bcm2_ip;
    }
    if (reply_ip == 0) return;

    uint16_t txid = (uint16_t)((buf[0] << 8) | buf[1]);
    uint16_t qdcount = (uint16_t)((buf[4] << 8) | buf[5]);
    size_t pos = 12;
    for (uint16_t i = 0; i < qdcount && i < 16; i++) {
        char name[256];
        if (dns_read_name(buf, (size_t)n, &pos, name, sizeof(name)) < 0 || pos + 4 > (size_t)n) return;
        uint16_t qtype = (uint16_t)((buf[pos] << 8) | buf[pos + 1]);
        uint16_t qclass = (uint16_t)((buf[pos + 2] << 8) | buf[pos + 3]);
        pos += 4;
        if (strcmp(name, "touareg.local") == 0) {
            int want_unicast = (qclass & 0x8000) || (ntohs(from.sin_port) != MDNS_PORT);
            if (qtype == 1 || qtype == 255) {
                send_mdns_reply(fd, reply_ip, want_unicast ? txid : 0, want_unicast ? &from : NULL);
                return;
            } else if (qtype == 28) {
                if (want_unicast) send_mdns_nodata(fd, txid, &from);
                send_mdns_reply(fd, reply_ip, 0, NULL);
                return;
            }
        }
    }
}
#endif

/* ==================== Auth, Safety & Config Helpers ==================== */

static int file_exists(const char *p) {
    struct stat st;
    return stat(p, &st) == 0;
}

/* Single-command cached process snapshot (replaces 3x pidin|grep fork storms on every 8s poll) */
static uint64_t g_ps_cache_ts = 0;
static int g_ps_clusterd = 0, g_ps_render = 0, g_ps_dio = 0, g_ps_wpa = 0, g_ps_stock_wpa = 0, g_ps_sshd = 0;

/* 零杀进程 wpa_ctrl 热注入状态（复用原厂 wpa_supplicant 控制套接字，避免 kill 原厂进程引发 connectionmanager 重载 devnp-qwdi） */
#define WPA_MAX_NETS 12
static int     g_ctrl_ids[WPA_MAX_NETS];
static int     g_ctrl_injected_cnt = 0;
static int     g_ctrl_connected = 0;
static int     g_ctrl_orig_ap_scan = -1;
static int     g_ctrl_orig_filter_ssids = -1;
static char    g_ctrl_orig_freq_list[128] = "";

static void refresh_proc_flags(int *out_clusterd, int *out_render, int *out_dio) {
    if (g_dry_test) {
        const char *tsw = getenv("NETD_TEST_STOCK_WPA");
        *out_clusterd = 1; *out_render = 1; *out_dio = 1;
        g_ps_wpa = 0; g_ps_stock_wpa = (tsw && tsw[0] == '1') ? 1 : 0; g_ps_sshd = 0;
        return;
    }
    struct timespec ts;
    uint64_t now = (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) ? (uint64_t)ts.tv_sec : (uint64_t)time(NULL);
    if (g_ps_cache_ts == 0 || now >= g_ps_cache_ts + 3) {
        g_ps_cache_ts = now;
        g_ps_clusterd = 0; g_ps_render = 0; g_ps_dio = 0; g_ps_wpa = 0; g_ps_stock_wpa = 0; g_ps_sshd = 0;
        if (system("pidin -F '%n %A' >/tmp/.netd_ps 2>/dev/null") == 0) {
            FILE *fp = fopen("/tmp/.netd_ps", "r");
            if (fp) {
                char line[512];
                while (fgets(line, sizeof(line), fp)) {
                    if (strstr(line, "clusterd")) g_ps_clusterd = 1;
                    else if (strstr(line, "cl_render")) g_ps_render = 1;
                    else if (strstr(line, "dio_manager")) g_ps_dio = 1;
                    else if (strstr(line, "wpa_supplicant")) {
                        if (strstr(line, "wifi_dev/wpa.conf")) g_ps_wpa = 1;
                        else g_ps_stock_wpa = 1;
                    }
                    else if (strstr(line, "sshd")) g_ps_sshd = 1;
                }
                fclose(fp);
            }
        }
    }
    *out_clusterd = g_ps_clusterd;
    *out_render = g_ps_render;
    *out_dio = g_ps_dio;
}

static const char *get_app_root(void) {
    const char *p = getenv("NETD_APP_ROOT");
    return (p && p[0]) ? p : "/mnt/app";
}

static const char *get_ota_tmp_tar_path(void) {
    const char *p = getenv("NETD_OTA_TMP_PATH");
    return (p && p[0]) ? p : "/tmp/touareg_ota_pkg.tar";
}

static const char *get_netd_alive_path(void) {
    const char *p = getenv("NETD_ALIVE_PATH");
    return (p && p[0]) ? p : "/tmp/netd_alive";
}

static const char *get_temp_dev_on_path(void) {
    const char *p = getenv("NETD_TEMP_ON_PATH");
    return (p && p[0]) ? p : TEMP_DEV_ON_PATH;
}

static const char *get_temp_dev_off_path(void) {
    const char *p = getenv("NETD_TEMP_OFF_PATH");
    return (p && p[0]) ? p : TEMP_DEV_OFF_PATH;
}

static const char *get_temp_dev_rem_path(void) {
    const char *p = getenv("NETD_TEMP_REM_PATH");
    return (p && p[0]) ? p : TEMP_DEV_REM_PATH;
}

static const char *get_wpa_conf_path(void) {
    const char *p = getenv("NETD_WPA_CONF_PATH");
    return (p && p[0]) ? p : WPA_CONF_PATH;
}

static const char *get_auto_bcm2_path(void) {
    const char *p = getenv("NETD_AUTO_BCM2_PATH");
    return (p && p[0]) ? p : (WIFI_DIR "/auto_bcm2");
}

static const char *get_cluster_dir(void) {
    const char *p = getenv("NETD_CLUSTER_DIR");
    return (p && p[0]) ? p : CLUSTER_DIR;
}

static const char *get_dash_conf_path(char *buf, size_t sz) {
    const char *dir = get_cluster_dir();
    if (strcmp(dir, CLUSTER_DIR) == 0) return DASH_CONF_PATH;
    int n = snprintf(buf, sz, "%s/dash.conf", dir);
    if (n <= 0 || (size_t)n >= sz) return DASH_CONF_PATH;
    return buf;
}

static void get_v23_mode_path(char *buf, size_t sz) {
    const char *cl_env = getenv("NETD_CLUSTER_DIR");
    if (cl_env && cl_env[0]) {
        snprintf(buf, sz, "%s/v23_mode", cl_env);
    } else {
        snprintf(buf, sz, "%s/eso/bin/apps/cluster/v23_mode", get_app_root());
    }
}

static const char *get_popup_filter_dir(void) {
    const char *p = getenv("NETD_POPUP_FILTER_DIR");
    return (p && p[0]) ? p : POPUP_FILTER_DIR;
}

static const char *get_carlife_dir(void) {
    const char *p = getenv("NETD_CARLIFE_DIR");
    return (p && p[0]) ? p : CARLIFE_DIR;
}

static int valid_carlife_crop(const char *s) {
    if (!s || !s[0]) return 0;
    return strcmp(s, "center") == 0 ||
           strcmp(s, "center_fit") == 0 ||
           strcmp(s, "center_nodock") == 0 ||
           strcmp(s, "center_wide") == 0 ||
           strcmp(s, "wide") == 0 ||
           strcmp(s, "full") == 0;
}

static void read_carlife_crop(char *out, size_t sz) {
    snprintf(out, sz, "center");
    char p[384];
    int n = snprintf(p, sizeof(p), "%s/mirror_crop", get_carlife_dir());
    if (n <= 0 || (size_t)n >= sizeof(p)) return;
    FILE *f = fopen(p, "r");
    if (!f) return;
    char buf[64];
    size_t r = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[r] = '\0';
    char *s = buf;
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r' || s[len - 1] == '\n')) s[--len] = '\0';
    if (valid_carlife_crop(s)) snprintf(out, sz, "%s", s);
}

static const char *get_media_state_path(void) {
    const char *p = getenv("NETD_MEDIA_STATE_PATH");
    return (p && p[0]) ? p : "/tmp/media.state";
}

static const char *get_homekit_state_path(void) {
    const char *p = getenv("NETD_HOMEKIT_STATE_PATH");
    return (p && p[0]) ? p : "/mnt/persist_new/vw_homekit/state.dat";
}

static const char *get_theme_live_seq_path(void) {
    const char *p = getenv("NETD_THEME_LIVE_SEQ_PATH");
    return (p && p[0]) ? p : "/tmp/v23_theme_live_seq";
}

static const char *get_theme_status_path(void) {
    const char *p = getenv("NETD_THEME_STATUS_PATH");
    return (p && p[0]) ? p : "/tmp/theme_status.json";
}

static const char *get_toggle_path(void) {
    const char *p = getenv("NETD_TOGGLE_PATH");
    return (p && p[0]) ? p : "/tmp/vwcn_toggle";
}

static const char *get_offroad_force_path(void) {
    const char *p = getenv("NETD_OFFROAD_FORCE_PATH");
    return (p && p[0]) ? p : "/tmp/offroad_force";
}

static const char *get_sys_log_dir(void) {
    const char *p = getenv("NETD_SYS_LOG_DIR");
    return (p && p[0]) ? p : "/tmp";
}

static int get_car_backend_port(void) {
    const char *p = getenv("NETD_CAR_PORT");
    if (!p || !p[0]) return 6001;
    int v = atoi(p);
    if (v <= 0 || v > 65535) return 0;
    return v;
}

static uint64_t get_car_backend_timeout_ms(void) {
    const char *p = getenv("NETD_CAR_TIMEOUT_MS");
    if (!p || !p[0]) return 1200ULL;
    long v = strtol(p, NULL, 10);
    if (v < 150L) v = 150L;
    if (v > 3000L) v = 3000L;
    return (uint64_t)v;
}

static const char *get_cluster_cp_state_path(void) {
    const char *p = getenv("NETD_CLUSTER_CP_STATE_PATH");
    return (p && p[0]) ? p : "/tmp/cluster_cp.state";
}

static const char *get_oem_nav_path(void) {
    const char *p = getenv("NETD_OEM_NAV_PATH");
    return (p && p[0]) ? p : "/tmp/vwcn_oem_nav";
}

static uint64_t get_nav_watchdog_ms(void) {
    const char *p = getenv("NETD_NAV_WATCHDOG_MS");
    if (!p || !p[0]) return 15000ULL;
    long v = strtol(p, NULL, 10);
    if (v < 100L) v = 100L;
    if (v > 60000L) v = 60000L;
    return (uint64_t)v;
}

/* 脱敏提炼 /tmp/media.state 状态摘要（绝不输出歌名/歌手/专辑/播放器名或标题长度，零隐私泄露） */
static size_t append_media_state_summary(char *dst, size_t cap) {
    FILE *fp = fopen(get_media_state_path(), "r");
    if (!fp) {
        return clamp_snprintf(snprintf(dst, cap, "media_state: present=0\n"), cap);
    }
    int active = 0, playing = 0, title_set = 0, cover_set = 0, cseq = 0, seq = 0;
    char source[33] = "-";
    char line[384];
    while (fgets(line, sizeof(line), fp)) {
        size_t ll = strlen(line);
        while (ll > 0 && (line[ll - 1] == '\n' || line[ll - 1] == '\r')) line[--ll] = '\0';
        if (strncmp(line, "active=", 7) == 0) active = atoi(line + 7);
        else if (strncmp(line, "playing=", 8) == 0) playing = atoi(line + 8);
        else if (strncmp(line, "cseq=", 5) == 0) cseq = atoi(line + 5);
        else if (strncmp(line, "seq=", 4) == 0) seq = atoi(line + 4);
        else if (strncmp(line, "title=", 6) == 0) title_set = (line[6] != '\0') ? 1 : 0;
        else if (strncmp(line, "cover=", 6) == 0) cover_set = (line[6] != '\0') ? 1 : 0;
        else if (strncmp(line, "source=", 7) == 0) {
            const char *v = line + 7;
            size_t oi = 0;
            for (size_t i = 0; v[i] && oi < 32; i++) {
                unsigned char ch = (unsigned char)v[i];
                if (ch >= 0x20 && ch != 0x7f) source[oi++] = (char)ch;
            }
            source[oi] = '\0';
            if (oi == 0) { source[0] = '-'; source[1] = '\0'; }
        }
    }
    fclose(fp);
    return clamp_snprintf(snprintf(dst, cap,
        "media_state: present=1 active=%d playing=%d source=%s title_set=%d cover_set=%d cseq=%d seq=%d\n",
        active, playing, source, title_set, cover_set, cseq, seq), cap);
}

static int dir_file_exists(const char *dir, const char *name) {
    char p[384];
    int n = snprintf(p, sizeof(p), "%s/%s", dir, name);
    if (n <= 0 || (size_t)n >= sizeof(p)) return 0;
    return file_exists(p);
}

static int get_temp_dev_remain_sec(void) {
    static int s_last_good_rem = 0;
    const char *onp = get_temp_dev_on_path();
    if (!file_exists(onp)) {
        s_last_good_rem = 0;
        return 0;
    }
    const char *remp = get_temp_dev_rem_path();
    /* /tmp 位于 QNX /dev/shmem（严禁 rename），install.sh 覆写瞬间可能短暂截断为 0 字节；
     * 若未读到完整换行行则短重试最多 3 次，避免偶发误报 1s。 */
    for (int attempt = 0; attempt < 3; attempt++) {
        FILE *fp = fopen(remp, "r");
        if (!fp) return s_last_good_rem > 0 ? s_last_good_rem : 1800;
        char buf[32];
        buf[0] = '\0';
        char *got = fgets(buf, sizeof(buf), fp);
        fclose(fp);
        if (got && strchr(buf, '\n') != NULL) {
            int v = atoi(buf);
            if (v > 0) {
                s_last_good_rem = v;
                return v;
            }
        }
        if (attempt < 2) usleep(2000);
    }
    return s_last_good_rem > 0 ? s_last_good_rem : 1;
}

typedef struct {
    double spd;      /* 限速判断取两路有效车速较大值 km/h，无表显=-1.0 */
    double odo;      /* 总里程 km，无遥测=-1.0 */
    double hdg;      /* 真航向角 0..359°，无遥测=-1.0 */
    int    ssok;     /* 1=配备自动启停，0=未配备，-1=未上报 */
    int    p360ok;   /* 1=配备原厂 360 全景，0=未配备，-1=未上报 */
    int    incok;    /* 1=配备空悬倾角传感器，0=未配备，-1=未上报 */
    double bc2_dist; /* 原车累计(BC2)里程 km，未上报=-1.0 */
    int    bc2_min;  /* 原车累计(BC2)驾驶时长 分钟，未上报=-1 */
    double bc2_spd;  /* 原车累计(BC2)均速 km/h，未上报=-1.0 */
    double bc2_cons; /* 原车累计(BC2)平均油耗，未上报=-1.0 */
    int    bc2_cu;   /* 原车累计(BC2)油耗单位 0=L/100km, 1=km/L */
} dash_tele_t;

static const touareg_state_shm_t *g_dash_shm = NULL;
static uint64_t g_dash_shm_last_try_ms = 0;

/* 懒加载映射 Seqlock 共享内存 /touareg_dash_shm（2s 退避防旧版无 SHM 时频繁 syscall） */
static const touareg_state_shm_t *get_dash_shm(void) {
    if (g_dash_shm) return g_dash_shm;
    uint64_t now_ms = diag_mono_ms();
    if (g_dash_shm_last_try_ms != 0 && now_ms < g_dash_shm_last_try_ms + 2000ULL) return NULL;
    g_dash_shm_last_try_ms = now_ms;
    const char *shm_name = getenv("NETD_DASH_SHM_NAME");
    if (!shm_name || !shm_name[0]) shm_name = TOUAREG_STATE_SHM_NAME;
    int sfd = shm_open(shm_name, O_RDONLY, 0);
    if (sfd < 0) return NULL;
    struct stat sst;
    if (fstat(sfd, &sst) != 0 || (size_t)sst.st_size < sizeof(touareg_state_shm_t)) {
        close(sfd);
        return NULL;
    }
    void *p = mmap(NULL, sizeof(touareg_state_shm_t), PROT_READ, MAP_SHARED, sfd, 0);
    close(sfd);
    if (p == MAP_FAILED) return NULL;
    g_dash_shm = (const touareg_state_shm_t *)p;
    return g_dash_shm;
}

static int parse_dash_seq_n(const char *s, long *out_n) {
    if (!s || !out_n) return 0;
    while (*s == ' ' || *s == '\t') s++;
    if (s[0] != 'n' || s[1] != '=') return 0;
    char *end = NULL;
    long v = strtol(s + 2, &end, 10);
    if (!end || end == s + 2) return 0;
    *out_n = v;
    return 1;
}

static char     g_dash_mon_path[256];
static long     g_dash_mon_last_n = -1;
static uint64_t g_dash_mon_change_ms = 0;
static uint64_t g_dash_mon_last_obs_ms = 0;
static int      g_dash_mon_has_n = 0;
static int      g_dash_mon_progress_ok = 0;

static void reset_dash_mon_state(void) {
    g_dash_mon_last_n = -1;
    g_dash_mon_change_ms = 0;
    g_dash_mon_last_obs_ms = 0;
    g_dash_mon_has_n = 0;
    g_dash_mon_progress_ok = 0;
}

/* 优先无锁读取 Seqlock SHM（以 mono_ms 判断新鲜度），未挂载/超时则自动回退 /tmp/dash.state
 * （对称差值防 QNX 32 位无符号 time_t 下溢，并结合 CLOCK_MONOTONIC 观测帧号 n= 进度免疫 1970->2026 授时跳变；
 *  严格约束观测间隔 <= max_age_ms 且扣除已知墙钟老化，杜绝盲区/SHM 切回后陈旧死文件误判存活或绕过行车锁）。
 * 若测试注入了 NETD_DASH_STATE_PATH，则直读该文件以便单元测试精准控制。 */
static int read_dash_state_raw(char *out, size_t out_cap, uint64_t max_age_ms, int *fresh_alt) {
    if (fresh_alt) *fresh_alt = 0;
    if (!out || out_cap < 2u) return 0;
    out[0] = '\0';
    const char *env_path = getenv("NETD_DASH_STATE_PATH");
    int has_env_path = (env_path && env_path[0]);

    if (!has_env_path) {
        const touareg_state_shm_t *shm = get_dash_shm();
        uint64_t mono_ms = 0;
        if (shm && touareg_shm_read_dash(shm, out, out_cap, &mono_ms, NULL)) {
            uint64_t now_ms = diag_mono_ms();
            uint64_t age_ms = (now_ms >= mono_ms) ? (now_ms - mono_ms) : (mono_ms - now_ms);
            if (mono_ms > 0 && age_ms <= max_age_ms) {
                char *nl = strpbrk(out, "\r\n");
                if (nl) *nl = '\0';
                if (out[0]) {
                    /* SHM 存活期间清空文件回退基线，防止后续 SHM 失效切回文件时拿过期 n 误判递增 */
                    reset_dash_mon_state();
                    if (fresh_alt) *fresh_alt = age_ms < 3000ULL;
                    return 1;
                }
            }
            out[0] = '\0';
        }
    }

    const char *st_path = has_env_path ? env_path : DASH_STATE_PATH;
    struct stat st;
    if (stat(st_path, &st) != 0 || st.st_size <= 0) {
        reset_dash_mon_state();
        return 0;
    }
    FILE *fp = fopen(st_path, "r");
    if (!fp) {
        reset_dash_mon_state();
        return 0;
    }
    size_t n = fread(out, 1, out_cap - 1u, fp);
    int complete = !ferror(fp) && n > 0 && out[n-1] == '\n' &&
                   !memchr(out, '\0', n) && !memchr(out, '\n', n-1);
    fclose(fp);
    /* Only the file mirror is newline-framed. SHM already has a length and seqlock. */
    if (!complete) {
        out[0] = '\0';
        reset_dash_mon_state();
        return 0;
    }
    out[n] = '\0';
    char *nl = strpbrk(out, "\r\n");
    if (nl) *nl = '\0';
    if (!out[0]) {
        reset_dash_mon_state();
        return 0;
    }

    if (strcmp(g_dash_mon_path, st_path) != 0) {
        snprintf(g_dash_mon_path, sizeof(g_dash_mon_path), "%s", st_path);
        reset_dash_mon_state();
    }

    long cur_n = -1;
    int has_n = parse_dash_seq_n(out, &cur_n);
    uint64_t now_ms = diag_mono_ms();
    int obs_fresh = (g_dash_mon_has_n &&
                     now_ms >= g_dash_mon_last_obs_ms &&
                     (now_ms - g_dash_mon_last_obs_ms) <= max_age_ms);

    time_t now = time(NULL);
    /* QNX 6.6 ARMv7 下 time_t 为 32 位无符号整型，须先比较大小做对称差值，避免无符号下溢 */
    time_t diff = (now >= st.st_mtime) ? (now - st.st_mtime) : (st.st_mtime - now);
    time_t max_sec = (time_t)(max_age_ms / 1000ULL);
    if (max_sec < 1) max_sec = 1;
    if (diff <= max_sec) {
        if (!has_n) {
            reset_dash_mon_state();
            return 1;
        }
        if (obs_fresh && cur_n != g_dash_mon_last_n) {
            uint64_t est_ms = g_dash_mon_last_obs_ms;
            int est_valid = 1;
            if (now >= st.st_mtime) {
                uint64_t age_ms = (uint64_t)(now - st.st_mtime) * 1000ULL;
                if (now_ms >= age_ms) {
                    uint64_t wall_est = now_ms - age_ms;
                    if (wall_est < est_ms) est_ms = wall_est;
                } else {
                    est_valid = 0;
                }
            }
            g_dash_mon_last_n = cur_n;
            g_dash_mon_change_ms = est_valid ? est_ms : 0;
            g_dash_mon_last_obs_ms = now_ms;
            g_dash_mon_has_n = 1;
            g_dash_mon_progress_ok = est_valid;
        } else if (!g_dash_mon_has_n || !obs_fresh) {
            g_dash_mon_last_n = cur_n;
            g_dash_mon_last_obs_ms = now_ms;
            g_dash_mon_has_n = 1;
            if (now >= st.st_mtime) {
                uint64_t age_ms = (uint64_t)(now - st.st_mtime) * 1000ULL;
                if (now_ms >= age_ms) {
                    g_dash_mon_change_ms = now_ms - age_ms;
                    g_dash_mon_progress_ok = 1;
                } else {
                    g_dash_mon_change_ms = 0;
                    g_dash_mon_progress_ok = 0;
                }
            } else {
                g_dash_mon_change_ms = 0;
                g_dash_mon_progress_ok = 0;
            }
        } else {
            /* 同一帧号持续观测：仅刷新观测时刻，绝不虚延 change_ms */
            g_dash_mon_last_obs_ms = now_ms;
            if (now >= st.st_mtime && g_dash_mon_progress_ok) {
                uint64_t age_ms = (uint64_t)(now - st.st_mtime) * 1000ULL;
                if (now_ms >= age_ms && (now_ms - age_ms) < g_dash_mon_change_ms) {
                    g_dash_mon_change_ms = now_ms - age_ms;
                }
            }
        }
        return 1;
    }

    /* 墙钟差超限时（如冷启 GPS 1970->2026 授时跳变），仅凭 CLOCK_MONOTONIC 观测到帧号 n= 真实推进判活 */
    if (!has_n) {
        reset_dash_mon_state();
        out[0] = '\0';
        return 0;
    }
    if (g_dash_mon_has_n && cur_n == g_dash_mon_last_n) {
        g_dash_mon_last_obs_ms = now_ms;
        if (g_dash_mon_progress_ok &&
            now_ms >= g_dash_mon_change_ms &&
            (now_ms - g_dash_mon_change_ms) <= max_age_ms) {
            return 1;
        }
        out[0] = '\0';
        return 0;
    }
    if (obs_fresh && cur_n != g_dash_mon_last_n) {
        uint64_t prev_obs_ms = g_dash_mon_last_obs_ms;
        g_dash_mon_last_n = cur_n;
        g_dash_mon_change_ms = prev_obs_ms;
        g_dash_mon_last_obs_ms = now_ms;
        g_dash_mon_progress_ok = 1;
        return 1;
    }
    /* 首次观测或观测盲区已超 max_age_ms：只锚定基线，待窗口内再次观测到推进才判活 */
    g_dash_mon_last_n = cur_n;
    g_dash_mon_change_ms = 0;
    g_dash_mon_last_obs_ms = now_ms;
    g_dash_mon_has_n = 1;
    g_dash_mon_progress_ok = 0;
    out[0] = '\0';
    return 0;
}

static void parse_dash_tele(const char *buf, dash_tele_t *t) {
    t->spd = -1.0;
    t->odo = -1.0;
    t->hdg = -1.0;
    t->ssok = -1;
    t->p360ok = -1;
    t->incok = -1;
    t->bc2_dist = -1.0;
    t->bc2_min = -1;
    t->bc2_spd = -1.0;
    t->bc2_cons = -1.0;
    t->bc2_cu = 0;
    if (!buf || !buf[0]) return;
    int seen_spd = 0;
    double real = -1.0;
    const char *s = buf;
    while (*s) {
        while (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t') s++;
        if (!*s) break;
        const char *eq = strchr(s, '=');
        if (!eq) break;
        size_t kl = (size_t)(eq - s);
        if ((kl == 3 && memcmp(s, "spd", 3) == 0) || (kl == 4 && memcmp(s, "rspd", 4) == 0)) {
            /* A malformed, missing or duplicate sample must not parse as parked. */
            char *end;
            double v = strtod(eq + 1, &end);
            if (!(eq[1] >= '0' && eq[1] <= '9' && v >= 0.0 && v <= 400.0 &&
                  (*end == '\0' || isspace((unsigned char)*end)))) v = -1.0;
            if (kl == 3) t->spd = (++seen_spd == 1) ? v : -1.0;
            else if (v > real) real = v;
        }
        else if (kl == 3 && memcmp(s, "odo", 3) == 0) t->odo = strtod(eq + 1, NULL);
        else if (kl == 3 && memcmp(s, "hdg", 3) == 0) t->hdg = strtod(eq + 1, NULL);
        else if (kl == 4 && memcmp(s, "ssok", 4) == 0) t->ssok = atoi(eq + 1) ? 1 : 0;
        else if (kl == 6 && memcmp(s, "p360ok", 6) == 0) t->p360ok = atoi(eq + 1) ? 1 : 0;
        else if (kl == 5 && memcmp(s, "incok", 5) == 0) t->incok = atoi(eq + 1) ? 1 : 0;
        else if (kl == 2 && memcmp(s, "ld", 2) == 0) {
            double v = strtod(eq + 1, NULL);
            if (v >= 0.0 && v <= 1e7) t->bc2_dist = v;
        }
        else if (kl == 2 && memcmp(s, "lt", 2) == 0) {
            int v = atoi(eq + 1);
            if (v >= 0 && v < 65532) t->bc2_min = v;
        }
        else if (kl == 2 && memcmp(s, "ls", 2) == 0) {
            double v = strtod(eq + 1, NULL);
            if (v >= 0.0 && v <= 400.0) t->bc2_spd = v;
        }
        else if (kl == 2 && memcmp(s, "cl", 2) == 0) {
            double v = strtod(eq + 1, NULL);
            if (v >= 0.0 && v <= 200.0) t->bc2_cons = v;
        }
        else if (kl == 3 && memcmp(s, "clu", 3) == 0) {
            t->bc2_cu = atoi(eq + 1);
        }
        while (*s && *s != ' ' && *s != '\n' && *s != '\r' && *s != '\t') s++;
    }
    /* A moving wheel-speed sample may veto zero, never invent a parked reading. */
    if (t->spd >= 0.0 && real > t->spd) t->spd = real;
}

static void read_dash_state_ext(dash_tele_t *t) {
    char buf[2048];
    if (read_dash_state_raw(buf, sizeof(buf), 5000ULL, NULL)) {
        parse_dash_tele(buf, t);
    } else {
        parse_dash_tele(NULL, t);
    }
}

static void read_dash_state(double *out_spd, double *out_odo) {
    dash_tele_t t;
    read_dash_state_ext(&t);
    if (out_spd) *out_spd = t.spd;
    if (out_odo) *out_odo = t.odo;
}

/* 返回：1=确认行驶中(spd>3.0)，0=未超过设置锁定阈值(0<=spd<=3.0)，-1=无车速信号/遥测超时 */
static int driving_lock_state(void) {
    double spd = -1.0, odo = -1.0;
    read_dash_state(&spd, &odo);
    if (spd < 0.0) return -1;
    return (spd > 3.0) ? 1 : 0;
}

static const char *get_hmi_safe_mode_path(void) {
    const char *p = getenv("NETD_HMI_SAFE_MODE_PATH");
    return (p && p[0]) ? p : "/tmp/vw_hmi_safe_mode";
}

static const char *get_safe_cleared_path(void) {
    const char *p = getenv("NETD_SAFE_CLEARED_PATH");
    return (p && p[0]) ? p : "/tmp/vw_safe_mode_cleared";
}

static const char *get_bc2_reset_req_path(void) {
    const char *p = getenv("NETD_BC2_RESET_REQ_PATH");
    return (p && p[0]) ? p : "/tmp/vwcn_bc2_reset";
}

static const char *get_bc2_reset_res_path(void) {
    const char *p = getenv("NETD_BC2_RESET_RES_PATH");
    return (p && p[0]) ? p : "/tmp/vwcn_bc2_res";
}

/* HMI 插件在手动安全模式、连续崩溃自动熔断，或刚清除安全模式待重启期间不会启动，
 * 此时无车速遥测；但只要读到任意正向车速（>0），下方逻辑仍严格拦截。 */
static int hmi_safe_mode_active(void) {
    return dir_file_exists(get_cluster_dir(), "safe_mode") ||
           file_exists(get_hmi_safe_mode_path()) ||
           file_exists(get_safe_cleared_path());
}

/* Standalone WiFi installs have no telemetry producer. Once installed,
 * neither a stale heartbeat nor a client confirmation can override signal loss,
 * unless HMI telemetry is intentionally suppressed by safe mode / recovery state. */
static int telemetry_expected(void) {
    char path[512];
    snprintf(path, sizeof(path), "%s/eso/hmi/lsd/jars/VWClusterNav_v6.jar", get_app_root());
    return getenv("NETD_DASH_STATE_PATH") != NULL || g_dash_shm != NULL ||
           file_exists(path) || file_exists(DASH_STATE_PATH);
}

static int settings_locked(void) {
    int state = driving_lock_state();
    return state > 0 || (state < 0 && telemetry_expected());
}

/* Flash and restart require actual zero, not the convenience UI's 3 km/h threshold. */
static int maintenance_allowed(int confirmed) {
    double speed;
    read_dash_state(&speed, NULL);
    return speed == 0.0 ||
           (speed < 0.0 && confirmed && (!telemetry_expected() || hmi_safe_mode_active()));
}

static int rollback_allowed(int confirmed, const char *app_root) {
    double speed;
    read_dash_state(&speed, NULL);
    return speed == 0.0 ||
           (speed < 0.0 && confirmed &&
            (!telemetry_expected() || hmi_safe_mode_active() || ota_pending(app_root)));
}

static int reboot_allowed(int confirmed, int restart_required) {
    double speed;
    read_dash_state(&speed, NULL);
    return speed == 0.0 ||
           (speed < 0.0 && confirmed &&
            (!telemetry_expected() || hmi_safe_mode_active() || restart_required));
}

/* All shell invocations in touareg_netd use compile-time string literals only (no user input). */
static void run_const_cmd(const char *cmd) {
    if (system(cmd) != 0) {}
}

static int g_app_lock_fd = -1;
static int g_app_rw_depth = 0;

/* /mnt/app 读写挂载加 /var/run/touareg_app.lock 独占 flock，防多进程并发 remount 竞态 */
static void mount_app_rw(void) {
    if (g_dry_test) return;
    if (g_app_rw_depth == 0) {
        int lfd = open(APP_LOCK_PATH, O_RDWR | O_CREAT, 0600);
        if (lfd >= 0) {
            while (flock(lfd, LOCK_EX) < 0 && errno == EINTR) {}
            g_app_lock_fd = lfd;
        }
        run_const_cmd("mount -uw /mnt/app >/dev/null 2>&1");
    }
    g_app_rw_depth++;
}

static void mount_app_ro(void) {
    if (g_dry_test) return;
    if (g_app_rw_depth > 0) g_app_rw_depth--;
    if (g_app_rw_depth == 0) {
        sync();
        run_const_cmd("mount -ur /mnt/app >/dev/null 2>&1");
        if (g_app_lock_fd >= 0) {
            (void)flock(g_app_lock_fd, LOCK_UN);
            close(g_app_lock_fd);
            g_app_lock_fd = -1;
        }
    }
}

static int atomic_write_file(const char *path, const char *data, size_t len, mode_t mode) {
    char tmp[512];
    if (snprintf(tmp, sizeof(tmp), "%s.new", path) >= (int)sizeof(tmp)) return -1;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0) return -1;
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, data + off, len - off);
        if (w <= 0) { close(fd); unlink(tmp); return -1; }
        off += (size_t)w;
    }
    fsync(fd);
    close(fd);
    chmod(tmp, mode);
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

/* /tmp 位于 QNX /dev/shmem（严禁在 /tmp 建 .new 或调用 rename()，否则必败 ENOSYS/EXDEV）：
 * 直接 O_WRONLY | O_CREAT | O_TRUNC 原地覆写 + 单次完整 write() + close() + chmod()。 */
static int write_tmp_file_inplace(const char *path, const void *data, size_t len, mode_t mode) {
    if (!path || !path[0] || (len > 0 && !data)) {
        errno = EINVAL;
        return -1;
    }
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0) return -1;
    int ok = 1;
    int saved_errno = 0;
    if (len > 0) {
        const unsigned char *p = (const unsigned char *)data;
        size_t off = 0;
        while (off < len) {
            ssize_t w = write(fd, p + off, len - off);
            if (w < 0) {
                if (errno == EINTR) continue;
                saved_errno = errno;
                ok = 0;
                break;
            }
            if (w == 0) {
                saved_errno = EIO;
                ok = 0;
                break;
            }
            off += (size_t)w;
        }
    }
    if (close(fd) != 0 && ok) {
        saved_errno = errno;
        ok = 0;
    }
    if (!ok) {
        errno = saved_errno;
        return -1;
    }
    if (chmod(path, mode) != 0) {
        return -1;
    }
    return 0;
}

/* 写入 0644 存活哨兵 /tmp/netd_alive，供非 root J9 Dash.java 探测（不放宽 wifi_dev 0700 权限，Issue #32） */
static int write_netd_alive_sentinel(void) {
    const char *ap = get_netd_alive_path();
    char pbuf[24];
    int pl = snprintf(pbuf, sizeof(pbuf), "%ld\n", (long)getpid());
    if (pl <= 0 || (size_t)pl >= sizeof(pbuf)) {
        errno = EINVAL;
        return -1;
    }
    return write_tmp_file_inplace(ap, pbuf, (size_t)pl, 0644);
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void url_decode(const char *src, size_t slen, char *dst, size_t dsz) {
    size_t di = 0;
    for (size_t i = 0; i < slen && di + 1 < dsz; i++) {
        if (src[i] == '+') dst[di++] = ' ';
        else if (src[i] == '%' && i + 2 < slen) {
            int h1 = hex_val(src[i + 1]), h2 = hex_val(src[i + 2]);
            if (h1 >= 0 && h2 >= 0) { dst[di++] = (char)((h1 << 4) | h2); i += 2; }
        } else dst[di++] = src[i];
    }
    dst[di] = '\0';
}

static int form_get(const char *body, const char *key, char *out, size_t osz) {
    size_t klen = strlen(key);
    const char *p = body;
    while (*p) {
        const char *amp = strchr(p, '&');
        size_t seg = amp ? (size_t)(amp - p) : strlen(p);
        const char *eq = memchr(p, '=', seg);
        if (eq && (size_t)(eq - p) == klen && memcmp(p, key, klen) == 0) {
            url_decode(eq + 1, seg - klen - 1, out, osz);
            return 1;
        }
        if (!amp) break;
        p = amp + 1;
    }
    out[0] = '\0';
    return 0;
}

static void header_get(const char *req, const char *hdr_end, const char *hname, char *out, size_t osz) {
    out[0] = '\0';
    size_t hl = strlen(hname);
    const char *p = req;
    while (p < hdr_end) {
        const char *nl = strstr(p, "\r\n");
        if (!nl || nl > hdr_end) break;
        if ((size_t)(nl - p) > hl && strncasecmp(p, hname, hl) == 0 && p[hl] == ':') {
            const char *v = p + hl + 1;
            while (v < nl && (*v == ' ' || *v == '\t')) v++;
            size_t vl = (size_t)(nl - v);
            if (vl >= osz) vl = osz - 1;
            memcpy(out, v, vl);
            out[vl] = '\0';
            return;
        }
        p = nl + 2;
    }
}

#define PIN_MAX_BUCKETS 16

typedef struct {
    uint32_t ip;
    int      fails;
    int      lock_level;
    uint64_t lock_until;
    uint64_t last_seen;
    int      used;
} pin_bucket_t;

static pin_bucket_t g_pin_buckets[PIN_MAX_BUCKETS];
static const uint64_t PIN_LOCK_SECS[4] = { 30, 120, 300, 900 };
static int g_unconf_clear_fails = 0;
static uint64_t g_unconf_retry_after = 0;

#ifdef TOUAREG_NETD_NO_MAIN
static uint64_t g_test_now_offset = 0;
static void pin_reset_rate_limit(void) {
    memset(g_pin_buckets, 0, sizeof(g_pin_buckets));
    g_test_now_offset = 0;
    g_unconf_clear_fails = 0;
    g_unconf_retry_after = 0;
}
#endif

static uint64_t monotonic_sec(void) {
    struct timespec ts;
    uint64_t base = (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) ? (uint64_t)ts.tv_sec : (uint64_t)time(NULL);
#ifdef TOUAREG_NETD_NO_MAIN
    return base + g_test_now_offset;
#else
    return base;
#endif
}

/* 查找或分配按来源 IP 独立的限速槽位。
 * 既有槽位若未在锁定中且距上次活动超过 1 小时（3600s）无失败，自动衰减清零 lock_level/fails；
 * 满槽时仅淘汰已过期的未锁定槽位；若 16 槽全部处于活跃锁定中，返回 NULL（拒绝新 IP 且不挤掉既有锁定），
 * 并通过 out_min_wait 返回最短剩余锁定秒数，防止多 IP 轮换绕过限速。 */
static pin_bucket_t *pin_bucket_get(uint32_t peer_ip, uint64_t now, uint64_t *out_min_wait) {
    for (int i = 0; i < PIN_MAX_BUCKETS; i++) {
        if (g_pin_buckets[i].used && g_pin_buckets[i].ip == peer_ip) {
            if ((g_pin_buckets[i].lock_until == 0 || now >= g_pin_buckets[i].lock_until) &&
                now >= g_pin_buckets[i].last_seen + 3600ULL) {
                g_pin_buckets[i].fails = 0;
                g_pin_buckets[i].lock_level = 0;
                g_pin_buckets[i].lock_until = 0;
            }
            g_pin_buckets[i].last_seen = now;
            return &g_pin_buckets[i];
        }
    }
    int slot = -1;
    for (int i = 0; i < PIN_MAX_BUCKETS; i++) {
        if (!g_pin_buckets[i].used) { slot = i; break; }
    }
    if (slot < 0) {
        for (int i = 0; i < PIN_MAX_BUCKETS; i++) {
            if (g_pin_buckets[i].lock_until == 0 || now >= g_pin_buckets[i].lock_until) {
                if (slot < 0 || g_pin_buckets[i].last_seen < g_pin_buckets[slot].last_seen) slot = i;
            }
        }
    }
    if (slot < 0) {
        uint64_t min_w = PIN_LOCK_SECS[3];
        for (int i = 0; i < PIN_MAX_BUCKETS; i++) {
            if (g_pin_buckets[i].lock_until > now) {
                uint64_t rem = g_pin_buckets[i].lock_until - now;
                if (rem < min_w) min_w = rem;
            }
        }
        if (out_min_wait) *out_min_wait = min_w > 0 ? min_w : 30;
        return NULL;
    }
    memset(&g_pin_buckets[slot], 0, sizeof(g_pin_buckets[slot]));
    g_pin_buckets[slot].ip = peer_ip;
    g_pin_buckets[slot].last_seen = now;
    g_pin_buckets[slot].used = 1;
    return &g_pin_buckets[slot];
}

static const char *get_pin_file_path(void) {
    const char *p = getenv("NETD_PIN_FILE");
    return (p && p[0]) ? p : WEB_PIN_PATH;
}

static const char *get_setup_pin_path(void) {
    const char *p = getenv("NETD_SETUP_PIN_FILE");
    return (p && p[0]) ? p : SETUP_PIN_PATH;
}

static void get_pin_unconfirmed_path(const char *pin_path, char *out, size_t osz) {
    snprintf(out, osz, "%s.unconfirmed", pin_path);
}

static int read_valid_pin_file(const char *pin_path, char *out, size_t osz) {
    FILE *fp = fopen(pin_path, "r");
    if (!fp) return 0;
    if (!fgets(out, (int)osz, fp)) { fclose(fp); return 0; }
    fclose(fp);
    char *nl = strpbrk(out, "\r\n \t");
    if (nl) *nl = '\0';
    return out[0] != '\0';
}

/* 生成完全无偏 6 位随机数字初始口令（首位 1~9、其余位 0~9），优先读取 /dev/urandom */
static void gen_random_pin6(char out[7]) {
    unsigned char buf[64];
    int got = 0;
    int ufd = open("/dev/urandom", O_RDONLY);
    if (ufd >= 0) {
        while (got < 6) {
            ssize_t r = read(ufd, buf, sizeof(buf));
            if (r <= 0) break;
            for (ssize_t i = 0; i < r && got < 6; i++) {
                if (got == 0) {
                    /* 252 = 28 * 9：首位 1..9 严格均匀（消除 0->8 的 20% 偏差） */
                    if (buf[i] < 252) out[got++] = (char)('1' + (buf[i] % 9));
                } else if (buf[i] < 250) {
                    /* 250 = 25 * 10：后 5 位 0..9 严格均匀 */
                    out[got++] = (char)('0' + (buf[i] % 10));
                }
            }
        }
        close(ufd);
    }
    if (got < 6) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        uint32_t s = (uint32_t)ts.tv_nsec ^ (uint32_t)ts.tv_sec ^ ((uint32_t)getpid() << 16) ^ 0x9e3779b9u;
        while (got < 6) {
            s ^= s << 13; s ^= s >> 17; s ^= s << 5;
            if (got == 0) out[got++] = (char)('1' + (s % 9u));
            else out[got++] = (char)('0' + (s % 10u));
        }
    }
    out[6] = '\0';
}

/* 首次启动或旧版无 web.pin 升级兼容：
 * - 若已有 web.pin 且无 .unconfirmed 标记：直接返回 0（零闪存写入、不上屏）；
 * - 若已有 web.pin 且仍存在 .unconfirmed 标记（上次开机未登录即熄火）：将既有口令重新写入内存盘
 *   /tmp/touareg_setup_pin（0600）供仪表屏显示，避免首次刷完未连 CarPlay 导致看不到口令；
 * - 若 web.pin 不存在或为空：生成 6 位随机口令原子落盘并创建 .unconfirmed 标记，同时写 /tmp/touareg_setup_pin（0600）。
 * 返回 1=新生成或恢复上屏, 0=已确认存在, -1=落盘失败（将维持 fail-closed）。 */
static int ensure_web_pin_boot(void) {
    const char *pin_path = get_pin_file_path();
    const char *sp = get_setup_pin_path();
    char unconf_path[384];
    get_pin_unconfirmed_path(pin_path, unconf_path, sizeof(unconf_path));

    char existing[64];
    if (read_valid_pin_file(pin_path, existing, sizeof(existing))) {
        if (file_exists(unconf_path)) {
            char line[80];
            int n = snprintf(line, sizeof(line), "%s\n", existing);
            if (n > 0 && (size_t)n < sizeof(line)) {
                if (write_tmp_file_inplace(sp, line, (size_t)n, 0600) != 0) {
                    nlog("WARNING: failed to restore setup PIN to %s (errno=%d)", sp, errno);
                }
            }
            return 1;
        }
        return 0;
    }

    char pin[7], line[16];
    gen_random_pin6(pin);
    int n = snprintf(line, sizeof(line), "%s\n", pin);
    if (n <= 0 || (size_t)n >= sizeof(line)) return -1;

    mount_app_rw();
    int rc = atomic_write_file(pin_path, line, (size_t)n, 0600);
    if (rc == 0 && atomic_write_file(unconf_path, "1\n", 2, 0600) != 0) {
        nlog("WARNING: failed to write unconfirmed marker %s (errno=%d)", unconf_path, errno);
    }
    mount_app_ro();
    if (rc != 0) return -1;

    if (write_tmp_file_inplace(sp, line, (size_t)n, 0600) != 0) {
        nlog("WARNING: failed to write setup PIN to %s (errno=%d)", sp, errno);
    }
    return 1;
}

/* v24.3.3 等老版本通过 8080 无线 OTA 升级时，执行 ota_apply() 的仍是旧版 touareg_netd，
 * 不会运行新版 ota_cleanup_retired_flags()；因此在新版首次启动时做一次零额外磨损自检：
 * 仅当 cluster/gles60_mode 残留且未处于安全模式时，短时挂载可写并复用 ota_cleanup_retired_flags()
 * 将旧版 (v23_mode + gles60_mode) 平滑迁出 v23_idle 并清理已退役排查标志。
 * 正常新装/已迁移车机 gles60_mode 不存在，0 次 mount、0 次闪存写。 */
static int migrate_retired_flags_on_boot(void) {
    const char *app_root = get_app_root();
    char p_old[512], p_safe[512];
    int n1 = snprintf(p_old, sizeof(p_old), "%s/eso/bin/apps/cluster/gles60_mode", app_root);
    int n2 = snprintf(p_safe, sizeof(p_safe), "%s/eso/bin/apps/cluster/safe_mode", app_root);
    if (n1 <= 0 || (size_t)n1 >= sizeof(p_old) || n2 <= 0 || (size_t)n2 >= sizeof(p_safe)) return 0;
    if (!file_exists(p_old)) return 0;
    if (file_exists(p_safe) || file_exists("/tmp/vw_cluster_safe_mode")) return 0;
    mount_app_rw();
    int removed = ota_cleanup_retired_flags(app_root);
    mount_app_ro();
    if (removed > 0) {
        nlog("boot migration: migrated legacy gles60_mode -> v23_idle (if v23_mode active) and cleaned %d retired flag(s)", removed);
    }
    return removed;
}

/* 校验管理口令 web.pin（fail-closed：未配置或为空一律拒绝；仅接受 X-Pin 请求头，拒绝 URL query 传参；
 * 按来源 IP 独立限速（16 槽防挤占）并阶梯退避 30s -> 120s -> 300s -> 900s；
 * 首次登录成功自动删除 /tmp/touareg_setup_pin 与 web.pin.unconfirmed；
 * 返回：1=通过, 0=需口令/错误, -1=该来源 IP 锁定中（或满槽拒绝）, -2=车机未配置 web.pin） */
static int check_pin_auth(const char *req, const char *hdr_end, uint32_t peer_ip, uint64_t *out_wait_sec) {
    if (out_wait_sec) *out_wait_sec = 0;
    const char *pin_path = get_pin_file_path();
    char expected[64];
    if (!read_valid_pin_file(pin_path, expected, sizeof(expected))) return -2; /* Fail-closed */
    size_t elen = strlen(expected);

    uint64_t now = monotonic_sec();
    uint64_t min_wait = 0;
    pin_bucket_t *b = pin_bucket_get(peer_ip, now, &min_wait);
    if (!b) {
        if (out_wait_sec) *out_wait_sec = min_wait;
        return -1;
    }
    if (b->lock_until > 0 && now < b->lock_until) {
        if (out_wait_sec) *out_wait_sec = b->lock_until - now;
        return -1;
    }

    char got[64];
    header_get(req, hdr_end, "X-Pin", got, sizeof(got));
    if (!got[0]) return 0;
    size_t glen = strlen(got);
    unsigned char diff = (glen != elen) ? 1 : 0;
    for (size_t i = 0; i < elen && i < glen; i++) diff |= (unsigned char)(got[i] ^ expected[i]);
    if (diff == 0) {
        b->fails = 0;
        b->lock_level = 0;
        b->lock_until = 0;
        /* 首次用自动生成的初始口令登录成功后，立即撤下仪表屏幕上的明文提示并永久清除未确认标记（带失败退避） */
        unlink(get_setup_pin_path());
        char unconf_path[384];
        get_pin_unconfirmed_path(pin_path, unconf_path, sizeof(unconf_path));
        if (file_exists(unconf_path) && g_unconf_clear_fails < 3 && now >= g_unconf_retry_after) {
            mount_app_rw();
            int urc = unlink(unconf_path);
            mount_app_ro();
            if (urc == 0 || errno == ENOENT) {
                g_unconf_clear_fails = 0;
                g_unconf_retry_after = 0;
            } else {
                g_unconf_clear_fails++;
                g_unconf_retry_after = now + 60ULL;
            }
        }
        return 1;
    }
    if (++b->fails >= 5) {
        uint64_t dur = PIN_LOCK_SECS[b->lock_level < 4 ? b->lock_level : 3];
        if (b->lock_level < 3) b->lock_level++;
        b->lock_until = now + dur;
        b->fails = 0;
        if (out_wait_sec) *out_wait_sec = dur;
        return -1;
    }
    return 0;
}

static int valid_items_str(const char *s) {
    if (!*s) return 1; /* empty string is valid for an empty/disabled side */
    const char *p = s;
    int count = 0, tiremap_cnt = 0;
    for (const char *q = s; *q; q++) {
        if (!((*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') || *q == ',')) return 0;
    }
    for (;;) {
        const char *e = p;
        while (*e && *e != ',') e++;
        if (e == p) return 0; /* reject leading, trailing, or consecutive empty segments */
        count++;
        if ((size_t)(e - p) == 7 && memcmp(p, "tiremap", 7) == 0) tiremap_cnt++;
        if (!*e) break;
        p = e + 1;
    }
    if (tiremap_cnt > 1 || (tiremap_cnt == 1 && count > 2)) return 0;
    return 1;
}

static int clamp_int(const char *s, int lo, int hi, int defv) {
    if (!s || !s[0]) return defv;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s) return defv;
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    return (int)v;
}

static void json_escape(const char *src, char *dst, size_t dsz) {
    size_t di = 0;
    for (; *src && di + 2 < dsz; src++) {
        unsigned char c = (unsigned char)*src;
        if (c == '"' || c == '\\') { dst[di++] = '\\'; dst[di++] = (char)c; }
        else if (c == '\n') { dst[di++] = '\\'; dst[di++] = 'n'; }
        else if (c < 0x20) continue;
        else dst[di++] = (char)c;
    }
    dst[di] = '\0';
}

static void norm_accent(const char *src, char out[12]) {
    snprintf(out, 12, "#22d3ee");
    if (!src) return;
    while (*src == ' ' || *src == '\t') src++;
    if (*src == '#') src++;
    char hex[7];
    for (int i = 0; i < 6; i++) {
        char c = src[i];
        if (c >= '0' && c <= '9') hex[i] = c;
        else if (c >= 'a' && c <= 'f') hex[i] = c;
        else if (c >= 'A' && c <= 'F') hex[i] = (char)(c - 'A' + 'a');
        else return;
    }
    hex[6] = '\0';
    snprintf(out, 12, "#%s", hex);
}

typedef struct {
    char items[256];
    char r_items[256];
    char nav_side[16];
    char accent[12];
    int show, r_show, bars, smooth, car_up, acc_up, amap_turn, alpha, tank_l, lat_flip, nav_box, nav_tz;
    int x, right, max_h, r_x, r_right, r_max_h; /* read-only layout from dash.conf */
    double trip_base;
} dash_cfg_t;

static int        g_dash_cfg_valid = 0;
static time_t     g_dash_cfg_mtime = 0;
static off_t      g_dash_cfg_size  = 0;
static ino_t      g_dash_cfg_ino   = 0;
static char       g_dash_cfg_path[384];
static dash_cfg_t g_dash_cfg_cache;

static void invalidate_dash_conf_cache(void) {
    g_dash_cfg_valid = 0;
}

static void parse_dash_conf(dash_cfg_t *c) {
    char dpath_buf[384];
    const char *dpath = get_dash_conf_path(dpath_buf, sizeof(dpath_buf));
    struct stat st;
    int has_st = (stat(dpath, &st) == 0);
    if (has_st && g_dash_cfg_valid &&
        strcmp(dpath, g_dash_cfg_path) == 0 &&
        st.st_mtime == g_dash_cfg_mtime &&
        st.st_size == g_dash_cfg_size &&
        st.st_ino == g_dash_cfg_ino) {
        *c = g_dash_cfg_cache;
        return;
    }
    memset(c, 0, sizeof(*c));
    snprintf(c->items, sizeof(c->items), "%s", "power,torque,g,rpm,oil,gearbox");
    snprintf(c->nav_side, sizeof(c->nav_side), "%s", "right");
    snprintf(c->accent, sizeof(c->accent), "%s", "#22d3ee");
    c->show = 1; c->r_show = 0; c->bars = 1; c->smooth = 1; c->car_up = 35; c->acc_up = 55;
    c->amap_turn = 3; c->alpha = 200; c->tank_l = 90; c->lat_flip = 0;
    c->nav_box = 1; c->nav_tz = 8;
    c->x = 5; c->right = 300; c->max_h = 308;
    c->r_x = 1620; c->r_right = 1915; c->r_max_h = 308;
    c->trip_base = 0.0;
    FILE *fp = fopen(dpath, "r");
    if (!fp) {
        g_dash_cfg_valid = 0;
        return;
    }
    char line[512];
    while (fgets(line, sizeof(line), fp)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || *p == '\r' || !*p) continue;
        char *nl = strpbrk(p, "\r\n");
        if (nl) *nl = '\0';
        char *eq = strchr(p, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = p, *v = eq + 1;
        while (*v == ' ' || *v == '\t') v++;
        char *ke = eq - 1;
        while (ke >= k && (*ke == ' ' || *ke == '\t')) *ke-- = '\0';
        if (strcmp(k, "items") == 0) snprintf(c->items, sizeof(c->items), "%s", v);
        else if (strcmp(k, "r_items") == 0) snprintf(c->r_items, sizeof(c->r_items), "%s", v);
        else if (strcmp(k, "show") == 0) c->show = atoi(v);
        else if (strcmp(k, "r_show") == 0) c->r_show = atoi(v);
        else if (!strcmp(k, "x") || !strcmp(k, "info_x")) sscanf(v, "%d", &c->x);
        else if (!strcmp(k, "right")) sscanf(v, "%d", &c->right);
        else if (!strcmp(k, "max_h")) sscanf(v, "%d", &c->max_h);
        else if (!strcmp(k, "r_x") || !strcmp(k, "r_info_x")) sscanf(v, "%d", &c->r_x);
        else if (!strcmp(k, "r_right")) sscanf(v, "%d", &c->r_right);
        else if (!strcmp(k, "r_max_h")) sscanf(v, "%d", &c->r_max_h);
        else if (strcmp(k, "bars") == 0) c->bars = atoi(v);
        else if (strcmp(k, "smooth") == 0) c->smooth = atoi(v);
        else if (strcmp(k, "accent") == 0) norm_accent(v, c->accent);
        else if (strcmp(k, "car_up") == 0) c->car_up = clamp_int(v, 0, 150, c->car_up);
        else if (strcmp(k, "acc_up") == 0) c->acc_up = clamp_int(v, 0, 90, c->acc_up);
        else if (strcmp(k, "amap_turn") == 0) c->amap_turn = atoi(v);
        else if (strcmp(k, "alpha") == 0) c->alpha = atoi(v);
        else if (strcmp(k, "tank_l") == 0) c->tank_l = atoi(v);
        else if (strcmp(k, "lat_flip") == 0) c->lat_flip = atoi(v);
        else if (strcmp(k, "nav_box") == 0) c->nav_box = atoi(v);
        else if (strcmp(k, "nav_side") == 0) snprintf(c->nav_side, sizeof(c->nav_side), "%s", (v[0] == 'l' || v[0] == 'L' || v[0] == '0') ? "left" : "right");
        else if (strcmp(k, "nav_tz") == 0) c->nav_tz = atoi(v);
        else if (strcmp(k, "trip_base") == 0) c->trip_base = strtod(v, NULL);
    }
    fclose(fp);
    /* Issue #44: car_up 支持 0..150（0..90 纯无损裁剪 + 91..150 高德极简蓝点额外上移柔化底边），
     * acc_up 保持 0..90，且合计 <= 150（保留常驻上移 car_up、裁切 acc_up） */
    if (c->car_up < 0) c->car_up = 0;
    else if (c->car_up > 150) c->car_up = 150;
    if (c->acc_up < 0) c->acc_up = 0;
    else if (c->acc_up > 90) c->acc_up = 90;
    if (c->car_up + c->acc_up > 150) c->acc_up = 150 - c->car_up;
    if (has_st) {
        g_dash_cfg_cache = *c;
        g_dash_cfg_mtime = st.st_mtime;
        g_dash_cfg_size = st.st_size;
        g_dash_cfg_ino = st.st_ino;
        snprintf(g_dash_cfg_path, sizeof(g_dash_cfg_path), "%s", dpath);
        g_dash_cfg_valid = 1;
    }
}

static void parse_cl_conf(int *wide_on, int *wide, int *view) {
    *wide_on = 0; *wide = 2688; *view = 85;
    FILE *fp = fopen(CL_CONF_PATH, "r");
    if (!fp) return;
    char line[512];
    while (fgets(line, sizeof(line), fp)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, "wide=", 5) == 0) { *wide_on = 1; *wide = atoi(p + 5); }
        else if (strncmp(p, "view=", 5) == 0) { *view = atoi(p + 5); }
    }
    fclose(fp);
}

static int count_wifi_networks(void) {
    FILE *fp = fopen(get_wpa_conf_path(), "r");
    if (!fp) return 0;
    char line[256];
    int cnt = 0;
    while (fgets(line, sizeof(line), fp)) {
        if (strstr(line, "network={") || strstr(line, "network = {")) cnt++;
    }
    fclose(fp);
    return cnt;
}

static int save_dash_conf(const char *body) {
    char dpath_buf[384];
    const char *dpath = get_dash_conf_path(dpath_buf, sizeof(dpath_buf));
    if (!file_exists(dpath)) return -3;
    char items[256], r_items[256], bufv[64];
    form_get(body, "items", items, sizeof(items));
    form_get(body, "r_items", r_items, sizeof(r_items));
    if (!valid_items_str(items) || !valid_items_str(r_items)) return -2;

    int show = clamp_int(form_get(body, "show", bufv, sizeof(bufv)) ? bufv : "1", 0, 1, 1);
    int r_show = clamp_int(form_get(body, "r_show", bufv, sizeof(bufv)) ? bufv : "0", 0, 1, 0);
    int bars = clamp_int(form_get(body, "bars", bufv, sizeof(bufv)) ? bufv : "1", 0, 1, 1);
    int smooth = clamp_int(form_get(body, "smooth", bufv, sizeof(bufv)) ? bufv : "1", 0, 1, 1);
    int car_up = clamp_int(form_get(body, "car_up", bufv, sizeof(bufv)) ? bufv : "35", 0, 150, 35);
    int acc_up = clamp_int(form_get(body, "acc_up", bufv, sizeof(bufv)) ? bufv : "55", 0, 90, 55);
    /* Issue #44: 保证 car_up ∈ [0,150]、acc_up ∈ [0,90] 且合计 <= 150（保留常驻上移 car_up、裁切 acc_up） */
    if (car_up + acc_up > 150) acc_up = 150 - car_up;
    int amap_turn = clamp_int(form_get(body, "amap_turn", bufv, sizeof(bufv)) ? bufv : "3", 0, 3, 3);
    int alpha = clamp_int(form_get(body, "alpha", bufv, sizeof(bufv)) ? bufv : "200", 0, 255, 200);
    int tank_l = clamp_int(form_get(body, "tank_l", bufv, sizeof(bufv)) ? bufv : "90", 0, 200, 90);
    int lat_flip = clamp_int(form_get(body, "lat_flip", bufv, sizeof(bufv)) ? bufv : "0", 0, 1, 0);
    int nav_box = clamp_int(form_get(body, "nav_box", bufv, sizeof(bufv)) ? bufv : "1", 0, 2, 1);
    const char *nav_side = "right";
    if (form_get(body, "nav_side", bufv, sizeof(bufv)) && (bufv[0] == 'l' || bufv[0] == 'L' || bufv[0] == '0')) {
        nav_side = "left";
    }
    int nav_tz = clamp_int(form_get(body, "nav_tz", bufv, sizeof(bufv)) ? bufv : "8", -12, 14, 8);
    char accent[12];
    norm_accent(form_get(body, "accent", bufv, sizeof(bufv)) ? bufv : "#22d3ee", accent);
    double trip_base = 0.0;
    if (form_get(body, "trip_base", bufv, sizeof(bufv)) && bufv[0]) {
        trip_base = strtod(bufv, NULL);
        if (trip_base != trip_base || trip_base < 0.0 || trip_base > 9999999.0) trip_base = 0.0;
    }

    const char *keys[17] = {
        "items", "show", "r_items", "r_show", "bars", "smooth", "accent", "car_up", "acc_up",
        "amap_turn", "alpha", "tank_l", "lat_flip", "trip_base", "nav_box", "nav_side", "nav_tz"
    };
    char vals[17][280];
    snprintf(vals[0], sizeof(vals[0]), "%s", items);
    snprintf(vals[1], sizeof(vals[1]), "%d", show);
    snprintf(vals[2], sizeof(vals[2]), "%s", r_items);
    snprintf(vals[3], sizeof(vals[3]), "%d", r_show);
    snprintf(vals[4], sizeof(vals[4]), "%d", bars);
    snprintf(vals[5], sizeof(vals[5]), "%d", smooth);
    snprintf(vals[6], sizeof(vals[6]), "%s", accent);
    snprintf(vals[7], sizeof(vals[7]), "%d", car_up);
    snprintf(vals[8], sizeof(vals[8]), "%d", acc_up);
    snprintf(vals[9], sizeof(vals[9]), "%d", amap_turn);
    snprintf(vals[10], sizeof(vals[10]), "%d", alpha);
    snprintf(vals[11], sizeof(vals[11]), "%d", tank_l);
    snprintf(vals[12], sizeof(vals[12]), "%d", lat_flip);
    snprintf(vals[13], sizeof(vals[13]), "%.1f", trip_base);
    snprintf(vals[14], sizeof(vals[14]), "%d", nav_box);
    snprintf(vals[15], sizeof(vals[15]), "%s", nav_side);
    snprintf(vals[16], sizeof(vals[16]), "%d", nav_tz);
    int seen[17];
    memset(seen, 0, sizeof(seen));

    char *out = malloc(65536);
    if (!out) return -1;
    size_t ol = 0;

    FILE *fp = fopen(dpath, "r");
    if (fp) {
        char line[512];
        while (fgets(line, sizeof(line), fp) && ol + 600 < 65536) {
            char *p = line;
            while (*p == ' ' || *p == '\t') p++;
            int matched = -1;
            if (*p != '#' && *p != '\n' && *p != '\r' && *p) {
                char *eq = strchr(p, '=');
                if (eq) {
                    size_t kl = (size_t)(eq - p);
                    while (kl > 0 && (p[kl - 1] == ' ' || p[kl - 1] == '\t')) kl--;
                    for (int i = 0; i < 17; i++) {
                        if (strlen(keys[i]) == kl && memcmp(p, keys[i], kl) == 0) {
                            matched = i;
                            break;
                        }
                    }
                }
            }
            if (matched >= 0) {
                if (!seen[matched]) {
                    advance_snprintf(&ol, 65536, snprintf(out + ol, 65536 - ol, "%s=%s\n", keys[matched], vals[matched]));
                    seen[matched] = 1;
                }
            } else {
                size_t ll = strlen(line);
                if (ol + ll < 65536) {
                    memcpy(out + ol, line, ll);
                    ol += ll;
                }
            }
        }
        fclose(fp);
    }
    for (int i = 0; i < 17 && ol + 320 < 65536; i++) {
        if (!seen[i]) advance_snprintf(&ol, 65536, snprintf(out + ol, 65536 - ol, "%s=%s\n", keys[i], vals[i]));
    }

    mount_app_rw();
    int rc = atomic_write_file(dpath, out, ol, 0644);
    mount_app_ro();
    free(out);
    if (rc == 0) {
        invalidate_dash_conf_cache();
        if (!g_dry_test) run_const_cmd("slay -f cl_render >/dev/null 2>&1");
    }
    return rc;
}

static int save_cl_conf(const char *body) {
    char bufv[64];
    int wide_on = clamp_int(form_get(body, "wide_on", bufv, sizeof(bufv)) ? bufv : "0", 0, 1, 0);
    int wide = clamp_int(form_get(body, "wide", bufv, sizeof(bufv)) ? bufv : "2688", 1920, 2880, 2688);
    int view = clamp_int(form_get(body, "view", bufv, sizeof(bufv)) ? bufv : "85", 60, 100, 85);

    FILE *fp = fopen(CL_CONF_PATH, "r");
    if (!fp) return -3;
    char *out = malloc(65536);
    if (!out) { fclose(fp); return -1; }
    size_t ol = 0;
    int seen_w = 0, seen_v = 0;
    char line[512];
    while (fgets(line, sizeof(line), fp) && ol + 600 < 65536) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, "wide=", 5) == 0 || strncmp(p, "#wide=", 6) == 0) {
            if (!seen_w) {
                advance_snprintf(&ol, 65536, snprintf(out + ol, 65536 - ol, "%swide=%d\n", wide_on ? "" : "#", wide));
                seen_w = 1;
            }
        } else if (strncmp(p, "view=", 5) == 0 || strncmp(p, "#view=", 6) == 0) {
            if (!seen_v) {
                advance_snprintf(&ol, 65536, snprintf(out + ol, 65536 - ol, "%sview=%d\n", wide_on ? "" : "#", view));
                seen_v = 1;
            }
        } else {
            size_t ll = strlen(line);
            if (ol + ll < 65536) {
                memcpy(out + ol, line, ll);
                ol += ll;
            }
        }
    }
    fclose(fp);
    if (!seen_w) advance_snprintf(&ol, 65536, snprintf(out + ol, 65536 - ol, "%swide=%d\n", wide_on ? "" : "#", wide));
    if (!seen_v) advance_snprintf(&ol, 65536, snprintf(out + ol, 65536 - ol, "%sview=%d\n", wide_on ? "" : "#", view));

    mount_app_rw();
    int rc = atomic_write_file(CL_CONF_PATH, out, ol, 0644);
    mount_app_ro();
    free(out);
    return rc;
}

static void bytes_to_hex(const char *s, size_t n, char *hex) {
    for (size_t i = 0; i < n; i++) snprintf(hex + i * 2, 3, "%02x", (unsigned char)s[i]);
    hex[n * 2] = '\0';
}

static int append_wifi_conf(const char *body) {
    char ssid[96], psk[96];
    form_get(body, "ssid", ssid, sizeof(ssid));
    form_get(body, "psk", psk, sizeof(psk));
    size_t slen = strlen(ssid), plen = strlen(psk);
    if (slen < 1 || slen > 64 || plen < 8 || plen > 63) return -2;
    for (size_t i = 0; i < plen; i++) {
        unsigned char c = (unsigned char)psk[i];
        if (c < 0x20 || c > 0x7e || c == '"' || c == '\\') return -2;
    }
    char hex1[256];
    bytes_to_hex(ssid, slen, hex1);

    char *out = malloc(32768);
    if (!out) return -1;
    size_t ol = 0;
    FILE *fp = fopen(WPA_CONF_PATH, "r");
    if (fp) {
        ol = fread(out, 1, 28000, fp);
        fclose(fp);
    }
    if (ol > 0 && out[ol - 1] != '\n') out[ol++] = '\n';

    mount_app_rw();
    if (ol > 0) {
        char bak[512];
        snprintf(bak, sizeof(bak), "%s.bak", WPA_CONF_PATH);
        (void)atomic_write_file(bak, out, ol, 0600);
    }
    advance_snprintf(&ol, 32768, snprintf(out + ol, 32768 - ol,
        "\nnetwork={\n    ssid=%s\n    scan_ssid=1\n    psk=\"%s\"\n    key_mgmt=WPA-PSK\n}\n",
        hex1, psk));

    /* 若包含英文直单引号 '，自动补一条 iOS 弯撇号 ’ (\xe2\x80\x99) */
    if (strchr(ssid, '\'') != NULL) {
        char curly[192];
        size_t ci = 0;
        for (size_t i = 0; i < slen && ci + 4 < sizeof(curly); i++) {
            if (ssid[i] == '\'') {
                curly[ci++] = (char)0xe2; curly[ci++] = (char)0x80; curly[ci++] = (char)0x99;
            } else {
                curly[ci++] = ssid[i];
            }
        }
        curly[ci] = '\0';
        char hex2[400];
        bytes_to_hex(curly, ci, hex2);
        advance_snprintf(&ol, 32768, snprintf(out + ol, 32768 - ol,
            "network={\n    ssid=%s\n    scan_ssid=1\n    psk=\"%s\"\n    key_mgmt=WPA-PSK\n}\n",
            hex2, psk));
    }
    int rc = atomic_write_file(WPA_CONF_PATH, out, ol, 0600);
    mount_app_ro();
    free(out);
    return rc;
}

/* ==================== HTTP Routing & Non-Blocking Bounded I/O ==================== */

static void set_fd_nonblock(int fd) {
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0 && !(fl & O_NONBLOCK)) {
        (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    }
}

static int write_all_fd(int fd, const void *buf, size_t len, int *out_errno) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, p + off, len - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            if (out_errno) *out_errno = errno;
            return -1;
        }
        if (w == 0) {
            if (out_errno) *out_errno = EIO;
            return -1;
        }
        off += (size_t)w;
    }
    return 0;
}

/* 在单调时钟截止时间 deadline_ms 内非阻塞读取，防慢连接/Slowloris 冻死主循环 */
static ssize_t recv_bounded(int fd, void *buf, size_t len, uint64_t deadline_ms) {
    for (;;) {
        ssize_t r = recv(fd, buf, len, 0);
        if (r >= 0) return r;
        if (errno == EINTR) continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK) return -1;
        uint64_t now = diag_mono_ms();
        if (now >= deadline_ms) {
            errno = ETIMEDOUT;
            return -1;
        }
        uint64_t rem = deadline_ms - now;
        int wait_ms = (rem > 250ULL) ? 250 : (int)rem;
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, wait_ms);
        if (pr < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (pr > 0 && (pfd.revents & (POLLERR | POLLNVAL))) return -1;
    }
}

static int send_all_bounded(int fd, const void *buf, size_t len, uint64_t timeout_ms) {
    const unsigned char *p = (const unsigned char *)buf;
    size_t off = 0;
    uint64_t deadline_ms = diag_mono_ms() + timeout_ms;
    while (off < len) {
        ssize_t w = send(fd, p + off, len - off, 0);
        if (w > 0) {
            off += (size_t)w;
            continue;
        }
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            uint64_t now = diag_mono_ms();
            if (now >= deadline_ms) return -1;
            uint64_t rem = deadline_ms - now;
            int wait_ms = (rem > 250ULL) ? 250 : (int)rem;
            struct pollfd pfd;
            pfd.fd = fd;
            pfd.events = POLLOUT;
            pfd.revents = 0;
            int pr = poll(&pfd, 1, wait_ms);
            if (pr < 0) {
                if (errno == EINTR) continue;
                return -1;
            }
            if (pr > 0 && (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))) return -1;
            continue;
        }
        return -1;
    }
    return 0;
}

static int send_all(int fd, const void *buf, size_t len) {
    return send_all_bounded(fd, buf, len, 5000ULL);
}

static void send_resp(int fd, int code, const char *status, const char *ctype, const void *body, size_t blen) {
    char hdr[512];
    size_t hl = clamp_snprintf(snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %lu\r\n"
        "Cache-Control: no-store\r\n"
        "%s\r\n\r\n",
        code, status, ctype, (unsigned long)blen,
        g_conn_keepalive ? "Connection: keep-alive\r\nKeep-Alive: timeout=25, max=200" : "Connection: close"),
        sizeof(hdr));
    if (hl > 0 && send_all(fd, hdr, hl) == 0 && blen > 0) send_all(fd, body, blen);
}

static void send_json(int fd, int code, int ok, const char *msg) {
    char esc[256], body[384];
    json_escape(msg, esc, sizeof(esc));
    size_t n = clamp_snprintf(snprintf(body, sizeof(body), "{\"ok\":%s,\"msg\":\"%s\"}", ok ? "true" : "false", esc), sizeof(body));
    send_resp(fd, code, code == 200 ? "OK" : "Error", "application/json; charset=utf-8", body, n);
}

static void send_need_pin(int fd) {
    const char *body = "{\"ok\":false,\"need_pin\":true,\"msg\":\"需要验证管理口令\"}";
    send_resp(fd, 401, "Unauthorized", "application/json; charset=utf-8", body, strlen(body));
}

static const char *USB_MOUNTS[] = {
    "/fs/usb0_0/drive_logs", "/fs/usb1_0/drive_logs", "/fs/sda0/drive_logs", "/fs/sdb0/drive_logs", NULL
};

static const char *SYS_LOG_ALLOW[] = {
    "wifi_dev_persist.log", "touareg_netd.log",
    "cl_probe.log", "cl_wired.log", "carlife_probe.log", "clusterd.log", "cluster_fuse.log", "vwcn.log", "vwcn_persist.log",
    "dio_cluster.log", "dash.state", "cluster_cp.state", "cl_render_dbg", "cl_car_dbg",
    "v23_diag.log", "v23_cover.log", "v23_fallback_v22", "theme_status.json",
    "vw_popup_filter.log", "vw_voice_climate.log", "vw_homekit.log",
    "wpa_bcm2.log", "hostapd_bcm0.log", "dhcp_bcm2.log", NULL
};

#define THEME_MAX_BYTES (128u * 1024u)

static int has_ota_backup_files(void) {
    const char *app_root = get_app_root();
    for (int i = 0; OTA_ALLOWLIST[i].name; i++) {
        char bak[384];
        int n = snprintf(bak, sizeof(bak), "%s/eso/bin/apps/.ota_backup/%s", app_root, OTA_ALLOWLIST[i].name);
        if (n > 0 && (size_t)n < sizeof(bak) && file_exists(bak)) return 1;
    }
    return 0;
}

static void read_small_text(const char *path, char *out, size_t sz, const char *defv) {
    snprintf(out, sz, "%s", defv);
    FILE *fp = fopen(path, "r");
    if (!fp) return;
    if (fgets(out, (int)sz, fp)) {
        char *nl = strpbrk(out, "\r\n");
        if (nl) *nl = '\0';
    }
    fclose(fp);
}

#include "ota_plan.h"

static int diag_buf_append(char *buf, size_t *l, size_t cap, const char *s, size_t sl) {
    if (!s || sl == 0) return 1;
    if (*l >= cap || sl >= cap - *l) return 0;
    memcpy(buf + *l, s, sl);
    *l += sl;
    buf[*l] = '\0';
    return 1;
}

static int diag_buf_append_str(char *buf, size_t *l, size_t cap, const char *s) {
    return s ? diag_buf_append(buf, l, cap, s, strlen(s)) : 1;
}

static void diag_advance_snprintf(size_t *l, size_t cap, int n) {
    advance_snprintf(l, cap, n);
}

/* 读取完整一行（上限 lcap-1）；超长行做 UTF-8 边界修剪后消费至 '\n' 防残片污染下一行 */
static int diag_read_line(FILE *fp, char *line, size_t lcap) {
    if (!fgets(line, (int)lcap, fp)) return 0;
    size_t n = strlen(line);
    if (n > 0 && line[n - 1] != '\n') {
        int ch;
        while ((ch = fgetc(fp)) != EOF && ch != '\n') {}
        n = diag_utf8_trim_incomplete(line, n);
        if (n + 1 < lcap) {
            line[n] = '\n';
            line[n + 1] = '\0';
        } else if (lcap >= 2) {
            size_t t = diag_utf8_trim_incomplete(line, lcap - 2);
            line[t] = '\n';
            line[t + 1] = '\0';
        }
    }
    return 1;
}

typedef struct {
    int enabled;
    int in_run;
    unsigned suppressed;
    int has_pending_hdr;
    char pending_hdr[256];
    char last_hdr[256];
    char last_payload[2200];
} diag_rg_fold_t;

static int diag_is_rg_payload(const char *s) {
    return strstr(s, "in_payload (RG)") != NULL;
}

static int diag_is_rg_hdr(const char *s) {
    return strstr(s, "sendToSession") != NULL && strstr(s, "RG_Update") != NULL;
}

/* 写入折叠状态机输出，同时严守单段输出预算 out_limit 与全局缓冲区 cap */
static int diag_rg_emit(char *buf, size_t *l, size_t cap,
                        size_t *out_written, size_t out_limit,
                        const char *s, int allow_over_limit) {
    size_t sl = strlen(s);
    if (sl == 0) return 1;
    if (!allow_over_limit && *out_written > 0 && *out_written + sl > out_limit) return 0;
    if (!diag_buf_append(buf, l, cap, s, sl)) return 0;
    *out_written += sl;
    return 1;
}

/* 冲刷 dio_cluster.log 连续 in_payload (RG) 折叠段，保留首条 + 折叠计数 + 末条 */
static int diag_rg_flush(diag_rg_fold_t *f, char *buf, size_t *l, size_t cap,
                         size_t *out_written, size_t out_limit, int allow_over_limit) {
    int ok = 1;
    if (!f->enabled) return 1;
    if (f->suppressed > 1u) {
        char note[128];
        snprintf(note, sizeof(note), "  ... [collapsed %u repeated in_payload (RG) lines] ...\n",
                 f->suppressed - 1u);
        if (!diag_rg_emit(buf, l, cap, out_written, out_limit, note, allow_over_limit)) ok = 0;
    }
    if (ok && f->suppressed >= 1u) {
        if (f->last_hdr[0]) {
            if (!diag_rg_emit(buf, l, cap, out_written, out_limit, f->last_hdr, allow_over_limit)) ok = 0;
        }
        if (ok && f->last_payload[0]) {
            if (!diag_rg_emit(buf, l, cap, out_written, out_limit, f->last_payload, allow_over_limit)) ok = 0;
        }
    }
    f->in_run = 0;
    f->suppressed = 0;
    f->last_hdr[0] = '\0';
    f->last_payload[0] = '\0';
    if (ok && f->has_pending_hdr) {
        if (!diag_rg_emit(buf, l, cap, out_written, out_limit, f->pending_hdr, allow_over_limit)) ok = 0;
    }
    f->has_pending_hdr = 0;
    f->pending_hdr[0] = '\0';
    return ok;
}

/* 向折叠状态机喂入一行已脱敏文本；返回 1 继续，返回 0 表示触发 out_limit 或 cap 上限 */
static int diag_rg_feed(diag_rg_fold_t *f, const char *san,
                        char *buf, size_t *l, size_t cap,
                        size_t *out_written, size_t out_limit) {
    if (!f->enabled) {
        return diag_rg_emit(buf, l, cap, out_written, out_limit, san, 0);
    }
    if (diag_is_rg_hdr(san)) {
        if (f->has_pending_hdr) {
            /* 连续两条 RG_Update 头行中间未跟 payload：先完整收口旧段再暂存新头行 */
            if (!diag_rg_flush(f, buf, l, cap, out_written, out_limit, 1)) return 0;
        }
        snprintf(f->pending_hdr, sizeof(f->pending_hdr), "%.255s", san);
        f->has_pending_hdr = 1;
        return 1;
    }
    if (diag_is_rg_payload(san)) {
        if (!f->in_run) {
            if (f->has_pending_hdr) {
                if (!diag_rg_emit(buf, l, cap, out_written, out_limit, f->pending_hdr, 0)) return 0;
                f->has_pending_hdr = 0;
                f->pending_hdr[0] = '\0';
            }
            if (!diag_rg_emit(buf, l, cap, out_written, out_limit, san, 0)) return 0;
            f->in_run = 1;
            f->suppressed = 0;
            f->last_hdr[0] = '\0';
            f->last_payload[0] = '\0';
        } else {
            f->suppressed++;
            if (f->has_pending_hdr) {
                snprintf(f->last_hdr, sizeof(f->last_hdr), "%s", f->pending_hdr);
                f->has_pending_hdr = 0;
                f->pending_hdr[0] = '\0';
            } else {
                f->last_hdr[0] = '\0';
            }
            snprintf(f->last_payload, sizeof(f->last_payload), "%.2199s", san);
        }
        return 1;
    }
    /* 非 RG 普通关键行（Identify / INJECT: 0x5200 / 断连 / 报错等）：先完整冲刷折叠段再输出本行 */
    if (!diag_rg_flush(f, buf, l, cap, out_written, out_limit, 1)) return 0;
    return diag_rg_emit(buf, l, cap, out_written, out_limit, san, 0);
}

/* 将单份白名单日志按“<=12KB 全量 / >12KB 前 4KB 握手头 + 省略分隔 + 后 10KB 尾部”写入诊断包，
 * 严格按完整行/UTF-8 边界截断并对 dio_cluster.log 折叠重复 in_payload (RG) 十六进制刷屏。 */
static void diag_append_log_file(FILE *fp, const char *log_name, char *buf, size_t *l, size_t cap) {
    const long SPLIT_THRESH = 12288L;
    const size_t HEAD_LIMIT = 4096u;
    const size_t TAIL_LIMIT = 10240u;
    const long DIO_HEAD_SCAN_MAX = 32768L;
    const long DIO_TAIL_WINDOW = 65536L;

    if (!fp || !log_name || !buf || !l || *l + 512u >= cap) return;

    /* Older voice builds include arbitrary dictation, names and replies across
     * line breaks. The authenticated raw-log view is deliberately separate. */
    if (strcmp(log_name, "vw_voice_climate.log")==0) {
        (void)diag_buf_append_str(buf,l,cap,"--- voice log omitted for privacy ---\n");
        return;
    }
    long fsz = -1;
    if (fseek(fp, 0, SEEK_END) == 0) {
        fsz = ftell(fp);
        (void)fseek(fp, 0, SEEK_SET);
    }

    int is_dio = (strcmp(log_name, "dio_cluster.log") == 0);
    char hdr[160];
    if (fsz > SPLIT_THRESH) {
        snprintf(hdr, sizeof(hdr), "\n--- /tmp/%.64s (sanitized head+tail, %ld bytes) ---\n", log_name, fsz);
    } else {
        snprintf(hdr, sizeof(hdr), "\n--- /tmp/%.64s (sanitized) ---\n", log_name);
    }
    if (!diag_buf_append_str(buf, l, cap, hdr)) return;

    /* 分配行读写与折叠状态在堆上，避免增大 QNX 线程栈压 */
    char *line = (char *)malloc(2048u);
    char *san = (char *)malloc(2200u);
    diag_rg_fold_t *fold = (diag_rg_fold_t *)calloc(1, sizeof(diag_rg_fold_t));
    if (!line || !san || !fold) {
        free(line); free(san); free(fold);
        return;
    }
    fold->enabled = is_dio;

    /* 1) <= 12 KB 小文件：完整读取，不截断 */
    if (fsz >= 0 && fsz <= SPLIT_THRESH) {
        size_t out_n = 0;
        while (*l + 256u < cap && diag_read_line(fp, line, 2048u)) {
            diag_sanitize_line(line, san, 2200u);
            if (!diag_rg_feed(fold, san, buf, l, cap, &out_n, (size_t)SPLIT_THRESH + 2048u)) break;
        }
        (void)diag_rg_flush(fold, buf, l, cap, &out_n, (size_t)SPLIT_THRESH + 2048u, 1);
        free(line); free(san); free(fold);
        return;
    }

    /* 2) > 12 KB 大文件：先保留前 4 KB 握手头（严格落在完整行边界） */
    size_t head_out = 0;
    long head_end = 0;
    int hit_eof = 0;
    while (*l + 256u < cap) {
        long before_pos = ftell(fp);
        if (before_pos < 0) before_pos = head_end;
        if (is_dio && before_pos >= DIO_HEAD_SCAN_MAX && head_out > 0) break;
        if (!diag_read_line(fp, line, 2048u)) { hit_eof = 1; break; }
        diag_sanitize_line(line, san, 2200u);
        if (!diag_rg_feed(fold, san, buf, l, cap, &head_out, HEAD_LIMIT)) {
            /* 下一行会使头段超 4 KB：回退到本行行首，确保不丢失且无缝对接 */
            (void)fseek(fp, before_pos, SEEK_SET);
            head_end = before_pos;
            break;
        }
        long after_pos = ftell(fp);
        if (after_pos >= 0) head_end = after_pos;
        if (head_out >= HEAD_LIMIT) break;
    }

    if (hit_eof || (fsz >= 0 && head_end >= fsz)) {
        (void)diag_rg_flush(fold, buf, l, cap, &head_out, HEAD_LIMIT, 1);
        free(line); free(san); free(fold);
        return;
    }

    /* 3) dio_cluster.log 尾段优先尝试最近 64 KB 折叠窗口（若折叠后 <= 10 KB 则完整呈现至 EOF，
     *    否则自动回退到精确尾 10 KB，保证永远保留最新日志不丢失最后一秒） */
    long tail_off = (fsz > (long)TAIL_LIMIT) ? (fsz - (long)TAIL_LIMIT) : 0L;
    if (is_dio && fsz > head_end + (long)TAIL_LIMIT) {
        long cand_off = (fsz > DIO_TAIL_WINDOW) ? (fsz - DIO_TAIL_WINDOW) : head_end;
        if (cand_off < head_end) cand_off = head_end;
        char *tmp_out = (char *)malloc(TAIL_LIMIT + 1u);
        diag_rg_fold_t *tf = (diag_rg_fold_t *)calloc(1, sizeof(diag_rg_fold_t));
        if (tmp_out && tf) {
            tf->enabled = 1;
            tmp_out[0] = '\0';
            size_t tl = 0, tout = 0;
            if (fseek(fp, cand_off, SEEK_SET) == 0) {
                if (cand_off > head_end) {
                    int ch;
                    while ((ch = fgetc(fp)) != EOF && ch != '\n') {}
                }
                long aligned = ftell(fp);
                int fit = 1;
                while (diag_read_line(fp, line, 2048u)) {
                    diag_sanitize_line(line, san, 2200u);
                    if (!diag_rg_feed(tf, san, tmp_out, &tl, TAIL_LIMIT + 1u, &tout, TAIL_LIMIT)) {
                        fit = 0;
                        break;
                    }
                }
                if (fit && !diag_rg_flush(tf, tmp_out, &tl, TAIL_LIMIT + 1u, &tout, TAIL_LIMIT, 0)) {
                    fit = 0;
                }
                if (fit && aligned >= head_end) {
                    (void)diag_rg_flush(fold, buf, l, cap, &head_out, HEAD_LIMIT, 1);
                    if (aligned > head_end) {
                        char sep[96];
                        snprintf(sep, sizeof(sep), "... [omitted %ld bytes] ...\n", aligned - head_end);
                        if (!diag_buf_append_str(buf, l, cap, sep)) {
                            free(tmp_out); free(tf);
                            free(line); free(san); free(fold);
                            return;
                        }
                    }
                    (void)diag_buf_append(buf, l, cap, tmp_out, tl);
                    free(tmp_out); free(tf);
                    free(line); free(san); free(fold);
                    return;
                }
            }
        }
        free(tmp_out);
        free(tf);
        (void)fseek(fp, head_end, SEEK_SET);
    }

    /* 4) 头尾重叠（如 12~14 KB 文件）：直接无缝续读至 EOF，零重复、零虚假省略行 */
    if (tail_off <= head_end) {
        size_t cont_out = 0;
        while (*l + 256u < cap && diag_read_line(fp, line, 2048u)) {
            diag_sanitize_line(line, san, 2200u);
            if (!diag_rg_feed(fold, san, buf, l, cap, &cont_out, TAIL_LIMIT + 2048u)) break;
        }
        (void)diag_rg_flush(fold, buf, l, cap, &cont_out, TAIL_LIMIT + 2048u, 1);
        free(line); free(san); free(fold);
        return;
    }

    /* 5) 头尾分离：先冲刷头段折叠态，再跳转尾段起点并跳过首个半截行对齐 UTF-8/行首边界 */
    (void)diag_rg_flush(fold, buf, l, cap, &head_out, HEAD_LIMIT, 1);
    if (fseek(fp, tail_off, SEEK_SET) == 0) {
        int ch;
        while ((ch = fgetc(fp)) != EOF && ch != '\n') {}
        long tail_aligned = ftell(fp);
        if (tail_aligned > head_end) {
            char sep[96];
            snprintf(sep, sizeof(sep), "... [omitted %ld bytes] ...\n", tail_aligned - head_end);
            if (!diag_buf_append_str(buf, l, cap, sep)) {
                free(line); free(san); free(fold);
                return;
            }
        }
        memset(fold, 0, sizeof(*fold));
        fold->enabled = is_dio;
        size_t tail_out = 0;
        while (*l + 256u < cap && diag_read_line(fp, line, 2048u)) {
            diag_sanitize_line(line, san, 2200u);
            if (!diag_rg_feed(fold, san, buf, l, cap, &tail_out, TAIL_LIMIT + 2048u)) break;
        }
        (void)diag_rg_flush(fold, buf, l, cap, &tail_out, TAIL_LIMIT + 2048u, 1);
    }

    free(line); free(san); free(fold);
}

static const char *diag_resolve_sloginfo_bin(void) {
    const char *env = getenv("NETD_SLOGINFO_CMD");
    if (env && env[0]) {
        if (strcmp(env, "off") == 0) return NULL;
        return (access(env, X_OK) == 0) ? env : NULL;
    }
#ifdef __QNXNTO__
    static const char *const cands[] = { "/bin/sloginfo", "/sbin/sloginfo", "/usr/bin/sloginfo", NULL };
    for (int i = 0; cands[i]; i++) {
        if (access(cands[i], X_OK) == 0) return cands[i];
    }
#endif
    return NULL;
}

/* 大小写不敏感词边界匹配（ASCII 英文字母判定）：
 * - 始终要求首字符之前不是英文字母（避免 "fault" 误命中 "default"、"oom" 误命中 "zoom"/"room"）
 * - check_tail != 0 时同时要求尾字符之后不是英文字母（用于极短词如 "oom"） */
static int diag_is_ascii_alpha(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static int diag_contains_word_ci(const char *hay, const char *needle, int check_tail) {
    if (!hay || !needle || !needle[0]) return 0;
    size_t nlen = strlen(needle);
    for (size_t i = 0; hay[i]; i++) {
        if (i > 0 && diag_is_ascii_alpha((unsigned char)hay[i - 1])) continue;
        size_t j = 0;
        while (j < nlen && hay[i + j]) {
            unsigned char a = (unsigned char)hay[i + j];
            unsigned char b = (unsigned char)needle[j];
            if (a >= 'A' && a <= 'Z') a = (unsigned char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (unsigned char)(b + 32);
            if (a != b) break;
            j++;
        }
        if (j == nlen) {
            if (!check_tail || !diag_is_ascii_alpha((unsigned char)hay[i + nlen])) {
                return 1;
            }
        }
    }
    return 0;
}

/* 严重异常逃生阀：任意心跳/常规连接日志只要夹带真实异常词，绝不丢弃 */
static int diag_slog_has_severity(const char *line) {
    static const char *const sev_keep[] = {
        "error", "fail", "timeout", "timed out", "sigsegv", "segfault",
        "crash", "dumper", "abort", "panic", "underrun", "underflow",
        "corrupt", "fatal", "exception", "err=-", "###", NULL
    };
    for (int i = 0; sev_keep[i]; i++) {
        if (diag_contains_ci(line, sev_keep[i])) return 1;
    }
    if (diag_contains_word_ci(line, "fault", 0)) return 1;
    if (diag_contains_word_ci(line, "hang", 1) ||
        diag_contains_word_ci(line, "hanging", 1) ||
        diag_contains_word_ci(line, "hanged", 1)) return 1;
    if (diag_contains_word_ci(line, "stall", 0)) return 1;
    if (diag_contains_word_ci(line, "oom", 1)) return 1;
    return 0;
}

/* 底层显示驱动与合成器核心词：即便出现在 CarPlay/SI 关联日志中也不当作常规连接噪声滤掉 */
static int diag_slog_has_display_driver_kw(const char *line) {
    static const char *const drv_kws[] = {
        "displaymanager", "nvmap", "wfd", "nvhost", "nvrm", "nvdc",
        "nvwsi", "tegradc", "cl_render", "clusterd", NULL
    };
    for (int i = 0; drv_kws[i]; i++) {
        if (diag_contains_ci(line, drv_kws[i])) return 1;
    }
    return 0;
}

static int diag_slog_has_routine_tag(const char *line) {
    static const char *const routine_tags[] = {
        "[airplay]",
        "[airplayreceiversession",
        "[screenstream]",
        "[audiostream]",
        "[si]",
        "[carplay]",
        "[iap2]",
        "[cinemo]",
        "[cqnxscreenrenderdm]",
        NULL
    };
    for (int i = 0; routine_tags[i]; i++) {
        if (diag_contains_ci(line, routine_tags[i])) return 1;
    }
    return 0;
}

/* 排除实车两类刷屏噪声（Issue #14，防止 96 行 / 12 KB 尾窗被常规状态冲空）：
 *   1) 1 Hz / 5 s 常规周期心跳（<SCREEN_RENDER> Frames / <SCREEN> Frames / _UpdateEstimatedRate / HB:）
 *   2) 常规 [AirPlay] / [AirPlayReceiverSession*] / [ScreenStream] / [AudioStream] / [SI] / [CarPlay] /
 *      [iAP2] / [Cinemo] / [CQNXScreenRenderDM] 连接握手与切流状态行（无异常词且无底层显示驱动词）
 * 若同行夹带任何严重异常词则绝不丢弃。 */
static int diag_slog_is_heartbeat_noise(const char *line) {
    static const char *const hb_noise[] = {
        "<screen_render> frames:",
        "<screen> frames (",
        "[_updateestimatedrate]",
        " hb: ",
        NULL
    };
    for (int i = 0; hb_noise[i]; i++) {
        if (diag_contains_ci(line, hb_noise[i])) {
            return diag_slog_has_severity(line) ? 0 : 1;
        }
    }
    if (diag_slog_has_routine_tag(line)) {
        if (diag_slog_has_severity(line) || diag_slog_has_display_driver_kw(line)) return 0;
        return 1;
    }
    return 0;
}

static int diag_slog_line_match(const char *line) {
    if (diag_slog_is_heartbeat_noise(line)) return 0;
    /* Issue #14: 按风险分层匹配白闪/合成器/GPU 驱动相关 sloginfo 行：
     *   - 核心既有词：screen / displaymanager / nvmap / wfd / dio_manager / cl_render /
     *                 clusterd / airplay / carplay / carlife / dumper / sigsegv / segfault / crash / timeout / timed out
     *   - 词边界词：fault（避开 QWDI default value 误命中）、oom（避开 zoom/room 误命中）
     *   - 低风险补充：underrun / underflow（显示管线欠载/下溢异常，噪声极低）
     *   - 中风险补充：nvhost / nvrm / nvdc / nvwsi / tegradc（Tegra K1 显示与同步点驱动层关键词）
     *   - 带严重异常或驱动词逃生留下的 CarPlay/SI/AudioStream/iAP2/Cinemo 标签行直接放行
     *   - LVDS 另存限量样本，避免巡检挤走主日志 */
    static const char *const kws[] = {
        /* 原有核心关键词 */
        "screen", "displaymanager", "nvmap", "wfd", "dio_manager",
        "cl_render", "clusterd", "airplay", "carplay", "carlife",
        "dumper", "sigsegv", "segfault", "crash", "timeout", "timed out",
        /* Issue #14 低风险补充 */
        "underrun", "underflow",
        /* Issue #14 中风险补充（Tegra K1 显示/图形栈） */
        "nvhost", "nvrm", "nvdc", "nvwsi", "tegradc",
        NULL
    };
    for (int i = 0; kws[i]; i++) {
        if (diag_contains_ci(line, kws[i])) return 1;
    }
    if (diag_contains_word_ci(line, "fault", 0)) return 1;
    if (diag_contains_word_ci(line, "oom", 1)) return 1;
    if (diag_slog_has_routine_tag(line)) return 1;
    return 0;
}

/* #14: keep only the last routine sample and last three suspect LVDS lines per export.
 * Store raw samples only in the request's scratch space. Sanitize before emitting. */
#define LVDS_ALERT_SLOTS 3u
struct diag_lvds {
    unsigned total, alerts;
    char lines[LVDS_ALERT_SLOTS + 1u][512];
};

static int diag_capture_lvds(struct diag_lvds *samples, const char *line) {
    if (!diag_contains_ci(line, "lvds")) return 0;
    int alert = diag_slog_has_severity(line) || diag_contains_ci(line, "unlock")
        || diag_contains_ci(line, "lost") || diag_contains_ci(line, "loss")
        || diag_contains_ci(line, "reset") || diag_contains_ci(line, "down")
        || diag_contains_ci(line, "disconnect") || diag_contains_ci(line, "retrain");
    unsigned slot = alert ? samples->alerts++ % LVDS_ALERT_SLOTS : LVDS_ALERT_SLOTS;
    samples->total++;
    snprintf(samples->lines[slot], sizeof(samples->lines[slot]), "%s", line);
    return 1;
}

static size_t diag_format_lvds(const struct diag_lvds *samples, char *out, size_t cap, char *san) {
    if (!samples->total) return 0;
    size_t n = 0;
    diag_advance_snprintf(&n, cap, snprintf(out, cap,
        "\n--- LVDS (sanitized samples, total=%u suspect=%u) ---\n", samples->total, samples->alerts));
    unsigned start = samples->alerts > LVDS_ALERT_SLOTS ? samples->alerts - LVDS_ALERT_SLOTS : 0;
    for (unsigned i = start; i <= samples->alerts; ++i) {
        unsigned slot = i == samples->alerts ? LVDS_ALERT_SLOTS : i % LVDS_ALERT_SLOTS;
        if (!samples->lines[slot][0]) continue;
        diag_sanitize_line(samples->lines[slot], san, 544u);
        size_t len = strlen(san);
        if (len > 254u) {
            len = diag_utf8_trim_incomplete(san, 254u);
            san[len++] = '\n';
        }
        if (!diag_buf_append(out, &n, cap, san, len)) break;
    }
    return n;
}

/* 脱敏采集 QNX sloginfo 关键尾段（仅匹配 screen/displaymanager/nvmap/WFD/dio_manager 等关键词，
 * 自动剔除 1 Hz / 5 s 高频常规心跳刷屏行），采用 execv + 非阻塞 pipe + poll 硬超时（默认 2500ms）
 * + 固定环形行缓冲（单块上限 12KB），非 QNX 或命令不可用时静默跳过，绝不阻塞 8080 控制台、绝不泄露隐私。 */
static void diag_append_sloginfo(char *buf, size_t *l, size_t cap) {
    const size_t SLOG_RING_SLOTS = 96u;
    const size_t SLOG_LINE_CAP   = 256u;
    const size_t SLOG_MAX_OUT    = 12288u;
    size_t slog_max_read         = 8u * 1024u * 1024u;

    if (!buf || !l || *l + 1024u >= cap) return;
    const char *bin = diag_resolve_sloginfo_bin();
    if (!bin) return;

    int timeout_ms = 2500;
    const char *to_env = getenv("NETD_SLOGINFO_TIMEOUT_MS");
    if (to_env && to_env[0]) {
        int v = atoi(to_env);
        if (v >= 50 && v <= 8000) timeout_ms = v;
    }
    const char *mr_env = getenv("NETD_SLOGINFO_MAX_READ");
    if (mr_env && mr_env[0]) {
        unsigned long mv = strtoul(mr_env, NULL, 10);
        if (mv >= 1024ul && mv <= 32ul * 1024ul * 1024ul) slog_max_read = (size_t)mv;
    }

    int pfd[2];
    if (pipe(pfd) != 0) return;

    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]); close(pfd[1]);
        return;
    }
    if (pid == 0) {
        (void)setpgid(0, 0);
        close(pfd[0]);
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            (void)dup2(devnull, STDIN_FILENO);
            (void)dup2(devnull, STDERR_FILENO);
            if (devnull > 2) close(devnull);
        }
        (void)dup2(pfd[1], STDOUT_FILENO);
        if (pfd[1] > 2) close(pfd[1]);
        /* 避免把监听套接字或未设 FD_CLOEXEC 的父进程 fd 继承给 sloginfo 子进程 */
        for (int fd_i = 3; fd_i < 64; fd_i++) close(fd_i);
        char *argv_exec[2];
        argv_exec[0] = (char *)bin;
        argv_exec[1] = NULL;
        execv(bin, argv_exec);
        _exit(127);
    }
    (void)setpgid(pid, pid);
    close(pfd[1]);

    int fl = fcntl(pfd[0], F_GETFL, 0);
    if (fl >= 0) (void)fcntl(pfd[0], F_SETFL, fl | O_NONBLOCK);

    char *ring = (char *)calloc(SLOG_RING_SLOTS, SLOG_LINE_CAP);
    char *raw_line = (char *)malloc(512u);
    char *san_line = (char *)malloc(544u);
    char *rbuf = (char *)malloc(4096u);
    struct diag_lvds *lvds = (struct diag_lvds *)calloc(1, sizeof(*lvds));
    if (!ring || !raw_line || !san_line || !rbuf || !lvds) {
        free(lvds);
        free(ring); free(raw_line); free(san_line); free(rbuf);
        close(pfd[0]);
        (void)kill(-pid, SIGKILL);
        (void)kill(pid, SIGKILL);
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        return;
    }

    size_t rline_n = 0;
    int rline_drop = 0;
    size_t total_read = 0;
    unsigned matched = 0;
    size_t ring_head = 0, ring_cnt = 0;
    int timed_out = 0;
    int read_capped = 0;
    int got_eof = 0;
    uint64_t deadline = diag_mono_ms() + (uint64_t)timeout_ms;

    for (;;) {
        uint64_t now = diag_mono_ms();
        if (now >= deadline) { timed_out = 1; break; }
        int rem = (int)(deadline - now);
        if (rem > 200) rem = 200;
        struct pollfd pf;
        pf.fd = pfd[0];
        pf.events = POLLIN;
        pf.revents = 0;
        int pr = poll(&pf, 1, rem);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (pr == 0) continue;
        ssize_t n = read(pfd[0], rbuf, 4096u);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            break;
        }
        if (n == 0) { got_eof = 1; break; }
        total_read += (size_t)n;
        for (ssize_t i = 0; i < n; i++) {
            char c = rbuf[i];
            if (c == '\n') {
                size_t tn = diag_utf8_trim_incomplete(raw_line, rline_n);
                raw_line[tn] = '\n';
                raw_line[tn + 1] = '\0';
                if (!diag_capture_lvds(lvds, raw_line) && diag_slog_line_match(raw_line)) {
                    matched++;
                    diag_sanitize_line(raw_line, san_line, 544u);
                    size_t sn = strlen(san_line);
                    if (sn >= SLOG_LINE_CAP) {
                        size_t trim = diag_utf8_trim_incomplete(san_line, SLOG_LINE_CAP - 2u);
                        san_line[trim] = '\n';
                        san_line[trim + 1] = '\0';
                    }
                    memcpy(ring + ring_head * SLOG_LINE_CAP, san_line, strlen(san_line) + 1u);
                    ring_head = (ring_head + 1u) % SLOG_RING_SLOTS;
                    if (ring_cnt < SLOG_RING_SLOTS) ring_cnt++;
                }
                rline_n = 0;
                rline_drop = 0;
            } else if (!rline_drop) {
                if (rline_n + 2u < 512u) raw_line[rline_n++] = c;
                else rline_drop = 1;
            }
        }
        if (total_read >= slog_max_read) { read_capped = 1; break; }
    }

    /* 处理末行无换行符的残余行 */
    if (!timed_out && !read_capped && rline_n > 0) {
        size_t tn = diag_utf8_trim_incomplete(raw_line, rline_n);
        raw_line[tn] = '\n';
        raw_line[tn + 1] = '\0';
        if (!diag_capture_lvds(lvds, raw_line) && diag_slog_line_match(raw_line)) {
            matched++;
            diag_sanitize_line(raw_line, san_line, 544u);
            size_t sn = strlen(san_line);
            if (sn >= SLOG_LINE_CAP) {
                size_t trim = diag_utf8_trim_incomplete(san_line, SLOG_LINE_CAP - 2u);
                san_line[trim] = '\n';
                san_line[trim + 1] = '\0';
            }
            memcpy(ring + ring_head * SLOG_LINE_CAP, san_line, strlen(san_line) + 1u);
            ring_head = (ring_head + 1u) % SLOG_RING_SLOTS;
            if (ring_cnt < SLOG_RING_SLOTS) ring_cnt++;
        }
    }

    close(pfd[0]);
    if (!got_eof) {
        (void)kill(-pid, SIGKILL);
        (void)kill(pid, SIGKILL);
    }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}

    /* 从最新行倒推计算能在 12 KB 单块与全局 CAP 内完整容纳的起始槽位，保证保留最新尾段 */
    /* Pipe closed. Reuse its 4K read buffer and share the original 12K budget. */
    size_t lvds_len = diag_format_lvds(lvds, rbuf, 4096u, san_line);
    free(lvds);
    if (ring_cnt > 0 || timed_out || read_capped || lvds_len) {
        size_t start_idx = (ring_head + SLOG_RING_SLOTS - ring_cnt) % SLOG_RING_SLOTS;
        size_t avail = (cap > *l + 512u) ? (cap - *l - 512u) : 0u;
        size_t budget = (avail < SLOG_MAX_OUT) ? avail : SLOG_MAX_OUT;
        if (lvds_len > budget) lvds_len = 0;
        budget -= lvds_len;
        size_t keep = 0, used = 0;
        for (size_t k = 0; k < ring_cnt; k++) {
            size_t idx = (ring_head + SLOG_RING_SLOTS - 1u - k) % SLOG_RING_SLOTS;
            size_t sl = strlen(ring + idx * SLOG_LINE_CAP);
            if (used + sl > budget) break;
            used += sl;
            keep++;
        }
        size_t emit_start = (start_idx + (ring_cnt - keep)) % SLOG_RING_SLOTS;
        char hdr[192];
        snprintf(hdr, sizeof(hdr), "\n--- sloginfo (sanitized filtered tail, matched=%u kept=%u%s%s) ---\n",
                 matched, (unsigned)keep,
                 timed_out ? ", timeout" : "",
                 read_capped ? ", read_capped" : "");
        if (diag_buf_append_str(buf, l, cap, hdr)) {
            for (size_t k = 0; k < keep; k++) {
                size_t idx = (emit_start + k) % SLOG_RING_SLOTS;
                if (!diag_buf_append_str(buf, l, cap, ring + idx * SLOG_LINE_CAP)) break;
            }
            (void)diag_buf_append(buf, l, cap, rbuf, lvds_len);
        }
    }

    free(ring); free(raw_line); free(san_line); free(rbuf);
}

static void handle_diag_bundle(int fd, uint32_t bcm2_ip) {
    const size_t CAP = 256u * 1024u;
    char *buf = (char *)malloc(CAP);
    if (!buf) { send_json(fd, 500, 0, "内存不足"); return; }
    buf[0] = '\0';
    size_t l = 0;
    char ipstr[32], ota_ver[48];
    ip_to_str(bcm2_ip, ipstr, sizeof(ipstr));
    ota_current_version(get_app_root(),ota_ver,sizeof(ota_ver));

    char bcm0_str[32];
    if (g_bcm0_ip != 0) ip_to_str(g_bcm0_ip, bcm0_str, sizeof(bcm0_str));
    else snprintf(bcm0_str, sizeof(bcm0_str), "10.174.189.1");
    const char *cl_dir = get_cluster_dir();
    const char *pf_dir = get_popup_filter_dir();
    const char *clife_dir = get_carlife_dir();
    char clife_crop[24];
    read_carlife_crop(clife_crop, sizeof(clife_crop));
    diag_advance_snprintf(&l, CAP, snprintf(buf + l, CAP - l,
        "=== Touareg MH2p Sanitized Diagnostic Bundle ===\n"
        "Free & Open Source: https://github.com/a78c7/touareg-cn-carplay-mods\n"
        "netd_version=" NETD_VERSION " ota_version=%s bcm0_ip=%s bcm2_ip=%s temp_dev_remain=%d\n"
        "wpa_mode: our=%d stock=%d ctrl_injected=%d ctrl_conn=%d auto_bcm2=%d\n"
        "safe_mode: manual=%d hmi=%d dio=%d cluster=%d render_fused=%d v23_fallback=%d overlay_fused=%d offroad_fused=%d cleared_await_reboot=%d\n"
        "toggles: disable=%d audio_bap_off=%d siri_short=%d v23_mode=%d v23_idle=%d dash_overlay=%d v23_rate10=%d v23_fps20=%d auto_ss_off=%d turn_360_on=%d radar_360_on=%d no_online_main_user=%d offroad_auto=%d dash_overlay_native=%d keys_zoom=%d hide_offroad=%d\n"
        "offroad: preview=%d shown=%d\n"
        "carlife: installed=%d mirror_on=%d mirror_crop=%s mirror_active=%d mirror_fused=%d\n",
        ota_ver, bcm0_str, ipstr, get_temp_dev_remain_sec(),
        g_ps_wpa, g_ps_stock_wpa, g_ctrl_injected_cnt, g_ctrl_connected, file_exists(get_auto_bcm2_path()) ? 1 : 0,
        dir_file_exists(cl_dir, "safe_mode"), file_exists(get_hmi_safe_mode_path()),
        file_exists("/tmp/vw_dio_safe_mode"), file_exists("/tmp/vw_cluster_safe_mode"),
        file_exists("/tmp/cl_render_fused"), file_exists("/tmp/v23_fallback_v22"),
        file_exists("/tmp/dash_overlay_fused"), file_exists("/tmp/offroad_fused"),
        file_exists(get_safe_cleared_path()) ? 1 : 0,
        dir_file_exists(cl_dir, "disable"), dir_file_exists(cl_dir, "audio_bap_off"), dir_file_exists(cl_dir, "siri_short"),
        dir_file_exists(cl_dir, "v23_mode"), dir_file_exists(cl_dir, "v23_idle"), dir_file_exists(cl_dir, "dash_overlay"), dir_file_exists(cl_dir, "v23_rate10"),
        dir_file_exists(cl_dir, "v23_fps20"), dir_file_exists(cl_dir, "auto_ss_off"),
        dir_file_exists(cl_dir, "turn_360_on"), dir_file_exists(cl_dir, "radar_360_on"),
        dir_file_exists(pf_dir, "no_online_main_user"), dir_file_exists(cl_dir, "offroad_auto"),
        dir_file_exists(cl_dir, "dash_overlay_native"),
        dir_file_exists(cl_dir, "keys_zoom"), dir_file_exists(cl_dir, "hide_offroad"),
        file_exists(get_offroad_force_path()), file_exists("/tmp/v23_offroad_shown"),
        dir_file_exists(clife_dir, "carlife_probe.so"),
        dir_file_exists(clife_dir, "mirror_on"),
        clife_crop,
        file_exists("/tmp/carlife_mirror_active"),
        file_exists("/tmp/carlife_mirror_fused")));
    if (l + 256 < CAP) {
        l += append_media_state_summary(buf + l, CAP - l);
        diag_advance_snprintf(&l, CAP, snprintf(buf + l, CAP - l, "\n"));
    }

    /* Include dash.conf & cl.conf (non-sensitive display config) */
    char dash_p[384];
    const char *cfgs[] = { get_dash_conf_path(dash_p, sizeof(dash_p)), CL_CONF_PATH, NULL };
    for (int i = 0; cfgs[i] && l + 1024 < CAP; i++) {
        FILE *fp = fopen(cfgs[i], "r");
        if (!fp) continue;
        diag_advance_snprintf(&l, CAP, snprintf(buf + l, CAP - l, "--- %s ---\n", cfgs[i]));
        char line[512], san[540];
        while (fgets(line, sizeof(line), fp) && l + 600 < CAP) {
            diag_sanitize_line(line, san, sizeof(san));
            if (!diag_buf_append_str(buf, &l, CAP, san)) break;
        }
        fclose(fp);
        diag_advance_snprintf(&l, CAP, snprintf(buf + l, CAP - l, "\n"));
    }

    /* File names can contain user-provided strings. Export counts only. */
    const char *cdirs[] = { "/mnt/crashlogs/java", "/mnt/crashlogs/core", NULL };
    for (int i = 0; cdirs[i] && l + 1024 < CAP; i++) {
        DIR *d = opendir(cdirs[i]);
        if (!d) continue;
        diag_advance_snprintf(&l, CAP, snprintf(buf + l, CAP - l, "--- ls %s ---\n", cdirs[i]));
        struct dirent *de;
        int n = 0;
        while ((de = readdir(d)) != NULL) {
            if (de->d_name[0] == '.') continue;
            n++;
        }
        diag_advance_snprintf(&l, CAP, snprintf(buf + l, CAP - l, "  count=%d\n", n));
        closedir(d);
    }

    /* Include filtered & sanitized QNX sloginfo tail (screen/displaymanager/nvmap/WFD/dio_manager) */
    diag_append_sloginfo(buf, &l, CAP);

    /* Include each allowlisted /tmp log (head 4KB + tail 10KB when > 12KB) with automatic redaction */
    const char *sys_log_dir = get_sys_log_dir();
    for (int i = 0; SYS_LOG_ALLOW[i] && l + 2048 < CAP; i++) {
        char path[384];
        int pn = snprintf(path, sizeof(path), "%s/%s", sys_log_dir, SYS_LOG_ALLOW[i]);
        if (pn <= 0 || (size_t)pn >= sizeof(path)) continue;
        FILE *fp = fopen(path, "r");
        if (!fp) continue;
        diag_append_log_file(fp, SYS_LOG_ALLOW[i], buf, &l, CAP);
        fclose(fp);
    }

    char hdr[512];
    size_t hl = clamp_snprintf(snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: text/plain; charset=utf-8\r\n"
        "Content-Disposition: attachment; filename=\"touareg_diag_sanitized.txt\"\r\n"
        "Content-Length: %lu\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n\r\n",
        (unsigned long)l), sizeof(hdr));
    if (hl > 0 && send_all_bounded(fd, hdr, hl, 5000ULL) == 0 && l > 0) send_all_bounded(fd, buf, l, 15000ULL);
    free(buf);
}

static void handle_status(int fd, uint32_t bcm2_ip) {
    char *j = malloc(32768);
    if (!j) { send_json(fd, 500, 0, "内存不足"); return; }
    size_t l = 0;
    char ipstr[32], esc1[320], esc2[320], ota_ver[48], esc_ov[64];
    ip_to_str(bcm2_ip, ipstr, sizeof(ipstr));
    ota_current_version(get_app_root(),ota_ver,sizeof(ota_ver));
    json_escape(ota_ver, esc_ov, sizeof(esc_ov));
    char inventory[384];
    ota_inventory(get_app_root(),inventory,sizeof(inventory));
    dash_tele_t tele;
    read_dash_state_ext(&tele);
    char dash_p[384], vc_jar_p[384];
    int has_cl = g_dry_test ? 1 : (file_exists(get_dash_conf_path(dash_p, sizeof(dash_p))) ? 1 : 0);
    /* v25.0 起弹窗屏蔽并入 Bundle 97（VWClusterNav_v6.jar），同时兼容独立 VWPopupFilter.jar */
    int has_pf = g_dry_test ? 1 : ((file_exists(POPUP_FILTER_JAR) || file_exists(CLUSTER_NAV_JAR)) ? 1 : 0);
    snprintf(vc_jar_p, sizeof(vc_jar_p), "%s/eso/hmi/lsd/jars/VWVoiceClimate.jar", get_app_root());
    int has_vc = file_exists(vc_jar_p) ? 1 : 0;
    int has_hk_state = file_exists(get_homekit_state_path()) ? 1 : 0;
    int ssh_on = g_dry_test ? 1 : (file_exists(WIFI_DIR "/no_ssh") ? 0 : 1);
    dash_cfg_t dc;
    parse_dash_conf(&dc);
    int wide_on = 0, wide = 2688, view = 85;
    parse_cl_conf(&wide_on, &wide, &view);

    json_escape(dc.items, esc1, sizeof(esc1));
    json_escape(dc.r_items, esc2, sizeof(esc2));

    int p_cld = 0, p_ren = 0, p_dio = 0;
    refresh_proc_flags(&p_cld, &p_ren, &p_dio);
    char bcm0_str[32];
    if (g_bcm0_ip != 0) ip_to_str(g_bcm0_ip, bcm0_str, sizeof(bcm0_str));
    else snprintf(bcm0_str, sizeof(bcm0_str), "10.174.189.1");
    int temp_rem = get_temp_dev_remain_sec();
    int auto_bcm2 = file_exists(get_auto_bcm2_path()) ? 1 : 0;
    int temp_act = (temp_rem > 0 || auto_bcm2) ? 1 : 0;
    int has_wpa = (count_wifi_networks() > 0) ? 1 : 0;
    int wpa_up = (g_ps_wpa || g_ctrl_injected_cnt > 0) ? 1 : 0;

    const char *cl_dir = get_cluster_dir();
    const char *pf_dir = get_popup_filter_dir();
    const char *clife_dir = get_carlife_dir();
    int has_carlife = dir_file_exists(clife_dir, "carlife_probe.so");
    char clife_crop[24];
    read_carlife_crop(clife_crop, sizeof(clife_crop));
    advance_snprintf(&l, 32768, snprintf(j + l, 32768 - l,
        "{\"ok\":true,\"version\":\"" NETD_VERSION "\",\"ota_ver\":\"%s\",\"has_ota_backup\":%d,\"ota_pending\":%d,\"telemetry_expected\":%d,"
        "\"ota_protocol\":2,\"ota_components\":[%s],\"ota_voice_current\":%d,\"ota_restart_required\":%d,"
        "\"bcm0_ip\":\"%s\",\"bcm2_ip\":\"%s\","
        "\"temp_dev_active\":%d,\"temp_dev_remain\":%d,\"wpa_running\":%d,\"sshd_running\":%d,\"has_wpa_conf\":%d,\"auto_bcm2\":%d,\"stock_wpa\":%d,"
        "\"speed\":%.1f,\"odo\":%.1f,\"hdg\":%.1f,\"ssok\":%d,\"p360ok\":%d,\"incok\":%d,"
        "\"bc2\":{\"dist\":%.1f,\"min\":%d,\"spd\":%.1f,\"cons\":%.1f,\"cu\":%d},"
        "\"has_cluster_mod\":%d,\"has_popup_filter\":%d,\"has_voice_climate\":%d,\"has_homekit_state\":%d,\"has_carlife_mod\":%d,\"ssh_enabled\":%d,"
        "\"carlife\":{\"mirror_on\":%d,\"mirror_crop\":\"%s\",\"mirror_active\":%d,\"mirror_fused\":%d},"
        "\"clusterd\":%d,\"cl_render\":%d,\"dio_manager\":%d,\"wifi_count\":%d,"
        "\"safe_mode\":{\"manual\":%d,\"hmi\":%d,\"dio\":%d,\"cluster\":%d,\"render_fused\":%d,\"overlay_fused\":%d,\"offroad_fused\":%d,\"cleared_await_reboot\":%d},"
        "\"v23\":{\"fallback_v22\":%d,\"has_live\":%d,\"has_saved\":%d,\"offroad_preview\":%d,\"offroad_shown\":%d},"
        "\"dash\":{\"items\":\"%s\",\"show\":%d,\"r_items\":\"%s\",\"r_show\":%d,\"bars\":%d,\"smooth\":%d,\"accent\":\"%s\","
        "\"x\":%d,\"right\":%d,\"max_h\":%d,\"r_x\":%d,\"r_right\":%d,\"r_max_h\":%d,"
        "\"car_up\":%d,\"acc_up\":%d,\"amap_turn\":%d,\"alpha\":%d,\"tank_l\":%d,\"lat_flip\":%d,\"trip_base\":%.1f,"
        "\"nav_box\":%d,\"nav_side\":\"%s\",\"nav_tz\":%d},"
        "\"cl\":{\"wide_on\":%d,\"wide\":%d,\"view\":%d},"
        "\"toggles\":{\"disable\":%d,\"audio_bap_off\":%d,\"siri_short\":%d,\"v23_mode\":%d,\"v23_idle\":%d,\"dash_overlay\":%d,\"dash_overlay_native\":%d,\"offroad_auto\":%d,\"keys_zoom\":%d,\"hide_offroad\":%d,\"v23_rate10\":%d,\"v23_fps20\":%d,\"auto_ss_off\":%d,\"turn_360_on\":%d,\"radar_360_on\":%d,\"no_online_main_user\":%d,\"carlife_mirror\":%d,\"safe_mode\":%d},\"drive_logs\":[",
        esc_ov, has_ota_backup_files(), ota_pending(get_app_root()), telemetry_expected(),
        inventory, ota_voice_current(get_app_root()), g_ota_restart_required,
        bcm0_str, ipstr,
        temp_act, temp_rem, wpa_up, g_ps_sshd, has_wpa, auto_bcm2, g_ps_stock_wpa,
        tele.spd, tele.odo, tele.hdg, tele.ssok, tele.p360ok, tele.incok,
        tele.bc2_dist, tele.bc2_min, tele.bc2_spd, tele.bc2_cons, tele.bc2_cu,
        has_cl, has_pf, has_vc, has_hk_state, has_carlife, ssh_on,
        dir_file_exists(clife_dir, "mirror_on"), clife_crop,
        file_exists("/tmp/carlife_mirror_active"), file_exists("/tmp/carlife_mirror_fused"),
        p_cld, p_ren, p_dio,
        count_wifi_networks(),
        dir_file_exists(cl_dir, "safe_mode"),
        file_exists(get_hmi_safe_mode_path()),
        file_exists("/tmp/vw_dio_safe_mode"),
        file_exists("/tmp/vw_cluster_safe_mode"),
        file_exists("/tmp/cl_render_fused"),
        file_exists("/tmp/dash_overlay_fused"),
        file_exists("/tmp/offroad_fused"),
        (tele.spd < 0.0 && file_exists(get_safe_cleared_path())) ? 1 : 0,
        file_exists("/tmp/v23_fallback_v22"),
        file_exists("/tmp/theme_live.js"),
        file_exists(CLUSTER_DIR "/themes_user/my_theme.js"),
        file_exists(get_offroad_force_path()),
        file_exists("/tmp/v23_offroad_shown"),
        esc1, dc.show, esc2, dc.r_show, dc.bars, dc.smooth, dc.accent,
        dc.x, dc.right, dc.max_h, dc.r_x, dc.r_right, dc.r_max_h,
        dc.car_up, dc.acc_up, dc.amap_turn, dc.alpha, dc.tank_l, dc.lat_flip, dc.trip_base,
        dc.nav_box, dc.nav_side, dc.nav_tz,
        wide_on, wide, view,
        dir_file_exists(cl_dir, "disable"),
        dir_file_exists(cl_dir, "audio_bap_off"),
        dir_file_exists(cl_dir, "siri_short"),
        dir_file_exists(cl_dir, "v23_mode"),
        dir_file_exists(cl_dir, "v23_idle"),
        dir_file_exists(cl_dir, "dash_overlay"),
        dir_file_exists(cl_dir, "dash_overlay_native"),
        dir_file_exists(cl_dir, "offroad_auto"),
        dir_file_exists(cl_dir, "keys_zoom"),
        dir_file_exists(cl_dir, "hide_offroad"),
        dir_file_exists(cl_dir, "v23_rate10"),
        dir_file_exists(cl_dir, "v23_fps20"),
        dir_file_exists(cl_dir, "auto_ss_off"),
        dir_file_exists(cl_dir, "turn_360_on"),
        dir_file_exists(cl_dir, "radar_360_on"),
        dir_file_exists(pf_dir, "no_online_main_user"),
        dir_file_exists(clife_dir, "mirror_on"),
        dir_file_exists(cl_dir, "safe_mode")));

    /* 扫描 U 盘 drive_logs CSV 文件 */
    int first = 1;
    for (int m = 0; USB_MOUNTS[m]; m++) {
        DIR *dir = opendir(USB_MOUNTS[m]);
        if (!dir) continue;
        struct dirent *de;
        int cnt = 0;
        while ((de = readdir(dir)) != NULL && cnt < 40 && l + 256 < 30000) {
            size_t nl = strlen(de->d_name);
            if (nl < 5 || strcmp(de->d_name + nl - 4, ".csv") != 0) continue;
            char full[512];
            snprintf(full, sizeof(full), "%s/%s", USB_MOUNTS[m], de->d_name);
            struct stat st;
            if (stat(full, &st) != 0 || !S_ISREG(st.st_mode)) continue;
            char enm[256];
            json_escape(de->d_name, enm, sizeof(enm));
            advance_snprintf(&l, 32768, snprintf(j + l, 32768 - l, "%s{\"name\":\"%s\",\"size\":%lu}",
                first ? "" : ",", enm, (unsigned long)st.st_size));
            first = 0;
            cnt++;
        }
        closedir(dir);
        if (!first) break;
    }

    advance_snprintf(&l, 32768, snprintf(j + l, 32768 - l, "],\"sys_logs\":["));
    first = 1;
    for (int i = 0; SYS_LOG_ALLOW[i] && l + 256 < 32700; i++) {
        char full[256];
        snprintf(full, sizeof(full), "/tmp/%s", SYS_LOG_ALLOW[i]);
        struct stat st;
        if (stat(full, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
            advance_snprintf(&l, 32768, snprintf(j + l, 32768 - l, "%s{\"name\":\"%s\",\"size\":%lu}",
                first ? "" : ",", SYS_LOG_ALLOW[i], (unsigned long)st.st_size));
            first = 0;
        }
    }
    advance_snprintf(&l, 32768, snprintf(j + l, 32768 - l, "]}"));
    send_resp(fd, 200, "OK", "application/json; charset=utf-8", j, l);
    free(j);
}

static void handle_live(int fd) {
    char raw[2048], esc[2400], body[2800];
    raw[0] = '\0';
    /* Keep the existing 15 s page and 5 s driving-lock windows independent.
     * A stalled height is not eligible for the page's longer grace period. */
    int fresh_alt = 0;
    int live = read_dash_state_raw(raw, sizeof(raw), 15000ULL, &fresh_alt);
    if (live && !fresh_alt && g_dash_mon_has_n && g_dash_mon_progress_ok) {
        uint64_t now = diag_mono_ms();
        fresh_alt = now >= g_dash_mon_change_ms && now - g_dash_mon_change_ms < 3000ULL;
    }
    if (live && !fresh_alt) {
        char *p = raw;
        while ((p = strstr(p, "alt=")) != NULL) {
            if (p == raw || p[-1] == ' ' || p[-1] == '\t') {
                size_t len = strcspn(p, " \t");
                memset(p, ' ', len);
                p += len;
            } else p += 4;
        }
    }
    dash_tele_t tele;
    parse_dash_tele(live ? raw : NULL, &tele);
    dash_cfg_t dc;
    parse_dash_conf(&dc);
    json_escape(raw, esc, sizeof(esc));
    size_t n = clamp_snprintf(snprintf(body, sizeof(body),
        "{\"ok\":true,\"live\":%s,\"accent\":\"%s\",\"tank_l\":%d,\"lat_flip\":%d,"
        "\"hdg\":%.1f,\"ssok\":%d,\"p360ok\":%d,\"incok\":%d,\"raw\":\"%s\"}",
        live ? "true" : "false", dc.accent, dc.tank_l, dc.lat_flip,
        tele.hdg, tele.ssok, tele.p360ok, tele.incok, esc), sizeof(body));
    send_resp(fd, 200, "OK", "application/json; charset=utf-8", body, n);
}

static int valid_filename(const char *s) {
    if (!s || !s[0] || strlen(s) > 120 || strstr(s, "..")) return 0;
    for (; *s; s++) {
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') ||
              (*s >= '0' && *s <= '9') || *s == '.' || *s == '_' || *s == '-')) return 0;
    }
    return 1;
}

static void handle_download(int fd, const char *query) {
    char type[32], name[128];
    form_get(query, "type", type, sizeof(type));
    form_get(query, "name", name, sizeof(name));
    if (!valid_filename(name)) { send_json(fd, 400, 0, "非法文件名"); return; }

    char full[512];
    full[0] = '\0';
    if (strcmp(type, "drive") == 0) {
        size_t nlen = strlen(name);
        int ok_ext = (nlen > 4 && (strcasecmp(name + nlen - 4, ".csv") == 0 || strcasecmp(name + nlen - 4, ".txt") == 0));
        if (!ok_ext) { send_json(fd, 400, 0, "仅允许下载行车记录 CSV/TXT"); return; }
        for (int m = 0; USB_MOUNTS[m]; m++) {
            char cand[512];
            snprintf(cand, sizeof(cand), "%s/%s", USB_MOUNTS[m], name);
            if (file_exists(cand)) { snprintf(full, sizeof(full), "%s", cand); break; }
        }
    } else if (strcmp(type, "log") == 0) {
        for (int i = 0; SYS_LOG_ALLOW[i]; i++) {
            if (strcmp(SYS_LOG_ALLOW[i], name) == 0) {
                snprintf(full, sizeof(full), "/tmp/%s", name);
                break;
            }
        }
    }
    if (!full[0]) { send_json(fd, 404, 0, "文件不存在"); return; }

    struct stat st;
    int oflags = O_RDONLY;
#ifdef O_NOFOLLOW
    oflags |= O_NOFOLLOW;
#endif
    int ffd = open(full, oflags);
    if (ffd < 0 || fstat(ffd, &st) != 0 || !S_ISREG(st.st_mode)) {
        if (ffd >= 0) close(ffd);
        send_json(fd, 404, 0, "无法读取文件");
        return;
    }

    size_t remain = (size_t)st.st_size;
    char hdr[512];
    size_t hl = clamp_snprintf(snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/octet-stream\r\n"
        "Content-Disposition: attachment; filename=\"%s\"\r\n"
        "Content-Length: %lu\r\n"
        "Connection: close\r\n\r\n",
        name, (unsigned long)remain), sizeof(hdr));
    if (hl > 0 && send_all_bounded(fd, hdr, hl, 5000ULL) == 0) {
        char buf[16384];
        while (remain > 0) {
            size_t chunk = remain < sizeof(buf) ? remain : sizeof(buf);
            ssize_t r = read(ffd, buf, chunk);
            if (r <= 0) break;
            if (send_all_bounded(fd, buf, (size_t)r, 15000ULL) != 0) break;
            remain -= (size_t)r;
        }
    }
    close(ffd);
}

static int is_safe_query_str(const char *s) {
    if (!s) return 1;
    for (size_t i = 0; s[i]; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c <= 0x20 || c >= 0x7f) return 0;
    }
    return 1;
}

static const char *http_status_reason(int code) {
    switch (code) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 409: return "Conflict";
    case 413: return "Payload Too Large";
    case 500: return "Internal Server Error";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    case 504: return "Gateway Timeout";
    default:  return "OK";
    }
}

/* 统一车主入口内部反代：将已通过 web.pin 鉴权的 /api/car/ 请求安全转发至本机 127.0.0.1:6001（VW_VoiceClimate）
 * - 严格路由白名单，零开放代理面；
 * - 非阻塞 connect(<=400ms) + 有界 recv(默认 1200ms)，6001 未安装或卡顿绝不阻塞 8080 主循环；
 * - 控车写操作要求 X-Requested-With 防 CSRF，行车中允许副驾/车主调空调座椅等（系统/OTA/皮肤仍严格行车锁死）。 */
static void handle_car_proxy(int cfd, const char *method, const char *target,
                             const char *query, const char *req, const char *hdr_end,
                             const char *body, size_t body_len) {
    const char *sub = target + 8; /* skip "/api/car" */
    int is_get = (strcmp(method, "GET") == 0 || strcmp(method, "HEAD") == 0);
    int is_post = (strcmp(method, "POST") == 0);
    int is_shortcut = 0;
    int is_soft_offline = 0;
    const char *up_method = "GET";
    char up_path[768];
    const char *up_body = NULL;
    size_t up_blen = 0;
    char up_ctype[96] = "";

    if (is_get && (strcmp(sub, "/caps") == 0 || strcmp(sub, "/snapshot") == 0 || strcmp(sub, "/status") == 0)) {
        is_soft_offline = 1;
        snprintf(up_path, sizeof(up_path), "%s", sub);
    } else if (is_get && (strcmp(sub, "/shortcut/check") == 0 || strcmp(sub, "/shortcut/ai") == 0 || strcmp(sub, "/shortcut/snapshot") == 0)) {
        is_shortcut = 1;
        g_conn_keepalive = 0;
        snprintf(up_path, sizeof(up_path), "%s", sub);
    } else if ((is_post || is_get) && strcmp(sub, "/ac") == 0) {
        if (is_post) {
            char xrw[64];
            header_get(req, hdr_end, "X-Requested-With", xrw, sizeof(xrw));
            if (strcmp(xrw, "touareg-webui") != 0) {
                send_json(cfd, 403, 0, "非法跨站请求（缺少安全头）");
                return;
            }
        }
        const char *qsrc = (is_post && body && body_len > 0) ? body : query;
        if (!qsrc || !qsrc[0] || !is_safe_query_str(qsrc)) {
            send_json(cfd, 400, 0, "控车参数不合法");
            return;
        }
        int pn = snprintf(up_path, sizeof(up_path), "/ac?%s", qsrc);
        if (pn <= 0 || (size_t)pn >= sizeof(up_path)) {
            send_json(cfd, 400, 0, "控车参数过长");
            return;
        }
    } else if (is_post && (strcmp(sub, "/ext") == 0 || strcmp(sub, "/voice") == 0)) {
        char xrw[64];
        header_get(req, hdr_end, "X-Requested-With", xrw, sizeof(xrw));
        if (strcmp(xrw, "touareg-webui") != 0) {
            send_json(cfd, 403, 0, "非法跨站请求（缺少安全头）");
            return;
        }
        up_method = "POST";
        snprintf(up_path, sizeof(up_path), "%s", sub);
        up_body = body;
        up_blen = body_len;
        header_get(req, hdr_end, "Content-Type", up_ctype, sizeof(up_ctype));
        if (!up_ctype[0] || !is_safe_query_str(up_ctype)) {
            /* Content-Type 可能含 "; charset=utf-8" 中的空格，做安全白名单归一 */
            if (strstr(up_ctype, "json") != NULL) {
                snprintf(up_ctype, sizeof(up_ctype), "application/json; charset=utf-8");
            } else if (strstr(up_ctype, "form-urlencoded") != NULL) {
                snprintf(up_ctype, sizeof(up_ctype), "application/x-www-form-urlencoded");
            } else {
                snprintf(up_ctype, sizeof(up_ctype), "text/plain; charset=utf-8");
            }
        }
    } else {
        send_json(cfd, 404, 0, "未找到控车接口");
        return;
    }

    int port = get_car_backend_port();
    const char *off_json = "{\"ok\":false,\"installed\":false,\"msg\":\"未检测到语音控车模块（VW_VoiceClimate :6001 未运行）\"}";
    if (port <= 0) {
        send_resp(cfd, is_soft_offline ? 200 : 503, is_soft_offline ? "OK" : "Service Unavailable",
                  "application/json; charset=utf-8", off_json, strlen(off_json));
        return;
    }

    uint64_t timeout_ms = get_car_backend_timeout_ms();
    uint64_t start_ms = diag_mono_ms();
    uint64_t deadline = start_ms + timeout_ms;
    int sfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sfd < 0) {
        send_resp(cfd, 503, "Service Unavailable", "application/json; charset=utf-8", off_json, strlen(off_json));
        return;
    }
    set_fd_nonblock(sfd);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = htons((uint16_t)port);

    int crc = connect(sfd, (struct sockaddr *)&sa, sizeof(sa));
    if (crc < 0) {
        if (errno != EINPROGRESS) {
            close(sfd);
            send_resp(cfd, is_soft_offline ? 200 : 503, is_soft_offline ? "OK" : "Service Unavailable",
                      "application/json; charset=utf-8", off_json, strlen(off_json));
            return;
        }
        int conn_ms = (timeout_ms < 400ULL) ? (int)timeout_ms : 400;
        struct pollfd pfd;
        pfd.fd = sfd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, conn_ms);
        if (pr <= 0) {
            close(sfd);
            const char *to_json = "{\"ok\":false,\"installed\":true,\"timeout\":true,\"msg\":\"控车服务连接超时，请稍后再试\"}";
            send_resp(cfd, 504, "Gateway Timeout", "application/json; charset=utf-8", to_json, strlen(to_json));
            return;
        }
        int so_err = 0;
        socklen_t slen = sizeof(so_err);
        if (getsockopt(sfd, SOL_SOCKET, SO_ERROR, &so_err, &slen) != 0 || so_err != 0) {
            close(sfd);
            send_resp(cfd, is_soft_offline ? 200 : 503, is_soft_offline ? "OK" : "Service Unavailable",
                      "application/json; charset=utf-8", off_json, strlen(off_json));
            return;
        }
    }

    char up_req[1280];
    size_t uhl;
    if (up_blen > 0 || strcmp(up_method, "POST") == 0) {
        uhl = clamp_snprintf(snprintf(up_req, sizeof(up_req),
            "%s %s HTTP/1.1\r\n"
            "Host: 127.0.0.1:%d\r\n"
            "Content-Type: %s\r\n"
            "Content-Length: %lu\r\n"
            "Connection: close\r\n\r\n",
            up_method, up_path, port,
            up_ctype[0] ? up_ctype : "application/json; charset=utf-8",
            (unsigned long)up_blen), sizeof(up_req));
    } else {
        uhl = clamp_snprintf(snprintf(up_req, sizeof(up_req),
            "%s %s HTTP/1.1\r\n"
            "Host: 127.0.0.1:%d\r\n"
            "Connection: close\r\n\r\n",
            up_method, up_path, port), sizeof(up_req));
    }
    if (uhl == 0 || send_all_bounded(sfd, up_req, uhl, 400ULL) != 0 ||
        (up_blen > 0 && send_all_bounded(sfd, up_body, up_blen, 400ULL) != 0)) {
        close(sfd);
        const char *to_json = "{\"ok\":false,\"installed\":true,\"timeout\":true,\"msg\":\"向控车服务发送指令失败或超时\"}";
        send_resp(cfd, 504, "Gateway Timeout", "application/json; charset=utf-8", to_json, strlen(to_json));
        return;
    }

    size_t max_buf = is_shortcut ? 262144u : 65536u;
    char *rbuf = (char *)malloc(max_buf);
    if (!rbuf) {
        close(sfd);
        send_json(cfd, 500, 0, "内存不足");
        return;
    }
    size_t rgot = 0;
    char *rh_end = NULL;
    size_t rh_len = 0;
    int has_rclen = 0;
    size_t rclen = 0;
    int timed_out = 0;
    while (rgot + 1 < max_buf) {
        ssize_t r = recv_bounded(sfd, rbuf + rgot, max_buf - 1 - rgot, deadline);
        if (r < 0) {
            if (errno == ETIMEDOUT) timed_out = 1;
            break;
        }
        if (r == 0) break;
        rgot += (size_t)r;
        if (!rh_end) {
            rbuf[rgot] = '\0';
            rh_end = strstr(rbuf, "\r\n\r\n");
            if (rh_end) {
                rh_len = (size_t)(rh_end - rbuf) + 4;
                const char *hp = rbuf;
                while (hp < rh_end) {
                    if (strncasecmp(hp, "Content-Length:", 15) == 0) {
                        rclen = (size_t)strtoul(hp + 15, NULL, 10);
                        has_rclen = 1;
                        break;
                    }
                    const char *nl = strstr(hp, "\r\n");
                    if (!nl) break;
                    hp = nl + 2;
                }
            }
        }
        if (rh_end && has_rclen && rgot >= rh_len + rclen) break;
    }
    close(sfd);

    if (timed_out && (!rh_end || (has_rclen && rgot < rh_len + rclen))) {
        free(rbuf);
        const char *to_json = "{\"ok\":false,\"installed\":true,\"timeout\":true,\"msg\":\"控车服务响应超时，请稍后再试\"}";
        send_resp(cfd, 504, "Gateway Timeout", "application/json; charset=utf-8", to_json, strlen(to_json));
        return;
    }
    if (!rh_end) {
        free(rbuf);
        const char *bg_json = "{\"ok\":false,\"installed\":true,\"msg\":\"控车服务返回异常\"}";
        send_resp(cfd, 502, "Bad Gateway", "application/json; charset=utf-8", bg_json, strlen(bg_json));
        return;
    }

    int up_code = 200;
    (void)sscanf(rbuf, "HTTP/%*s %d", &up_code);
    if (up_code < 100 || up_code > 599) up_code = 502;

    char resp_ct[128], resp_cd[256];
    header_get(rbuf, rh_end, "Content-Type", resp_ct, sizeof(resp_ct));
    header_get(rbuf, rh_end, "Content-Disposition", resp_cd, sizeof(resp_cd));
    if (!resp_ct[0]) snprintf(resp_ct, sizeof(resp_ct), "application/json; charset=utf-8");

    size_t rblen = (rgot > rh_len) ? (rgot - rh_len) : 0;
    if (has_rclen && rblen > rclen) rblen = rclen;
    const char *rbody = rbuf + rh_len;

    if (is_shortcut && resp_cd[0]) {
        char out_hdr[768];
        size_t ohl = clamp_snprintf(snprintf(out_hdr, sizeof(out_hdr),
            "HTTP/1.1 %d %s\r\n"
            "Content-Type: %s\r\n"
            "Content-Disposition: %s\r\n"
            "Content-Length: %lu\r\n"
            "Cache-Control: no-store\r\n"
            "Connection: close\r\n\r\n",
            up_code, http_status_reason(up_code), resp_ct, resp_cd, (unsigned long)rblen), sizeof(out_hdr));
        if (ohl > 0 && send_all_bounded(cfd, out_hdr, ohl, 5000ULL) == 0 && rblen > 0 && strcmp(method, "HEAD") != 0) {
            send_all_bounded(cfd, rbody, rblen, 15000ULL);
        }
    } else if (strcmp(method, "HEAD") == 0) {
        send_resp(cfd, up_code, http_status_reason(up_code), resp_ct, "", 0);
    } else {
        send_resp(cfd, up_code, http_status_reason(up_code), resp_ct, rbody, rblen);
    }
    free(rbuf);
}

/* ==================== 免 SSH 外部导航注入接口（POST /api/nav/push，Discussion #35） ====================
 * - 复用 web.pin 鉴权 + X-Requested-With: touareg-webui 防 CSRF，显式豁免 spd > 3 km/h 行车锁；
 * - 严格 JSON 语法与字段白名单（顶层 + slots[0..1] + lanes[0..7]），零 shell 调用，防换行符字段注入；
 * - 原地单次完整写 /tmp/cluster_cp.state（禁 O_TRUNC 防读端空文件撕裂，禁 rename 兼容 QNX /dev/shmem），0666；
 * - 写侧原生导航让权：检测到原厂自带导航（/tmp/vwcn_oem_nav）或原生 CarPlay/CarLife 正在活跃导航时绝不覆写，
 *   返回 409 {"ok":false,"yielded":true,"owner":"carplay"|"carlife"|"oem_nav"}；
 * - 看门狗（默认 15s，基于 CLOCK_MONOTONIC）：断流超时后若文件仍带 @ext_nav 归属头则自动写标准停导清屏帧。 */

#define NAV_MAX_SLOTS   2
#define NAV_MAX_LANES   8
#define NAV_MAX_ANGLES  12
#define NAV_STR_CAP     128

typedef struct {
    int  type;
    int  driving_side;
    int  junction_type;
    int  exit_angle;
    int  has_distance;
    int  distance;
    int  has_iap_idx;
    int  iap_idx;
    char road[NAV_STR_CAP];
    char description[NAV_STR_CAP];
    char exit_info[NAV_STR_CAP];
} ext_nav_slot_t;

typedef struct {
    int pos;
    int dir;
    int status;
    int angles[NAV_MAX_ANGLES];
    int nangles;
} ext_nav_lane_t;

typedef struct {
    int  has_session_active;
    int  session_active;
    int  has_route_state;
    int  route_state;
    int  has_source_supports_rg;
    int  source_supports_rg;
    char source_name[NAV_STR_CAP];
    int  has_destination;
    char destination[NAV_STR_CAP];
    char current_road[NAV_STR_CAP];
    int  has_dist_to_maneuver;
    int  dist_to_maneuver;
    int  has_distance_remaining;
    int  distance_remaining;
    int  has_time_remaining;
    int  time_remaining;
    int  has_eta;
    uint32_t eta;
    int  lane_active;
    int  has_lane_count;
    int  lane_count;
    ext_nav_lane_t lanes[NAV_MAX_LANES];
    int  parsed_lanes;
    int  has_slot_count;
    int  slot_count;
    int  has_current_slot;
    int  current_slot;
    ext_nav_slot_t slots[NAV_MAX_SLOTS];
    int  parsed_slots;
    int  has_ts;
    int64_t ts;
    char session_id[68];
} ext_nav_frame_t;

static int      g_ext_nav_active = 0;
static uint64_t g_ext_nav_last_ms = 0;

#ifdef TOUAREG_NETD_NO_MAIN
static void ext_nav_reset_state(void) {
    g_ext_nav_active = 0;
    g_ext_nav_last_ms = 0;
}
#endif

static void nav_send_error(int cfd, int code, const char *err_code) {
    char esc[192], body[320];
    json_escape(err_code ? err_code : "invalid_request", esc, sizeof(esc));
    size_t n = clamp_snprintf(snprintf(body, sizeof(body),
        "{\"ok\":false,\"error\":\"%s\"}", esc), sizeof(body));
    send_resp(cfd, code, http_status_reason(code), "application/json; charset=utf-8", body, n);
}

static void nav_j_skip_ws(const char **pp, const char *end) {
    const char *p = *pp;
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    *pp = p;
}

static int nav_utf8_encode(uint32_t cp, char *out, size_t *io, size_t osz) {
    size_t o = *io;
    if (cp <= 0x7Fu) {
        if (o + 1u < osz) out[o++] = (char)cp;
    } else if (cp <= 0x7FFu) {
        if (o + 2u < osz) {
            out[o++] = (char)(0xC0u | (cp >> 6));
            out[o++] = (char)(0x80u | (cp & 0x3Fu));
        }
    } else if (cp <= 0xFFFFu) {
        if (o + 3u < osz) {
            out[o++] = (char)(0xE0u | (cp >> 12));
            out[o++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
            out[o++] = (char)(0x80u | (cp & 0x3Fu));
        }
    } else if (cp <= 0x10FFFFu) {
        if (o + 4u < osz) {
            out[o++] = (char)(0xF0u | (cp >> 18));
            out[o++] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
            out[o++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
            out[o++] = (char)(0x80u | (cp & 0x3Fu));
        }
    } else {
        return -1;
    }
    *io = o;
    return 0;
}

static int nav_j_hex4(const char *p, const char *end, uint32_t *out) {
    if (p + 4 > end) return -1;
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        int h = hex_val(p[i]);
        if (h < 0) return -1;
        v = (v << 4) | (uint32_t)h;
    }
    *out = v;
    return 0;
}

/* 解析 RFC 8259 JSON 字符串，解码转义序列，并自动过滤 <0x20 / 0x7f 控制字符防换行符伪造行 */
static int nav_j_parse_string(const char **pp, const char *end, char *out, size_t osz, int allow_ctrl_drop) {
    nav_j_skip_ws(pp, end);
    const char *p = *pp;
    if (p >= end || *p != '"') return -1;
    p++;
    size_t o = 0;
    if (osz > 0) out[0] = '\0';
    while (p < end) {
        unsigned char c = (unsigned char)*p++;
        if (c == '"') {
            if (osz > 0) out[o] = '\0';
            *pp = p;
            return 0;
        }
        if (c < 0x20u) return -1; /* RFC 8259 禁止未转义控制字符 */
        if (c == '\\') {
            if (p >= end) return -1;
            char esc = *p++;
            uint32_t cp = 0;
            if (esc == '"' || esc == '\\' || esc == '/') cp = (uint32_t)(unsigned char)esc;
            else if (esc == 'b') cp = '\b';
            else if (esc == 'f') cp = '\f';
            else if (esc == 'n') cp = '\n';
            else if (esc == 'r') cp = '\r';
            else if (esc == 't') cp = '\t';
            else if (esc == 'u') {
                if (nav_j_hex4(p, end, &cp) != 0) return -1;
                p += 4;
                if (cp >= 0xD800u && cp <= 0xDBFFu) {
                    if (p + 6 <= end && p[0] == '\\' && p[1] == 'u') {
                        uint32_t lo = 0;
                        if (nav_j_hex4(p + 2, end, &lo) == 0 && lo >= 0xDC00u && lo <= 0xDFFFu) {
                            cp = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
                            p += 6;
                        } else {
                            return -1;
                        }
                    } else {
                        return -1;
                    }
                } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                    return -1;
                }
            } else {
                return -1;
            }
            if (cp < 0x20u || cp == 0x7Fu) {
                if (!allow_ctrl_drop) return -1;
                continue;
            }
            if (nav_utf8_encode(cp, out, &o, osz) != 0) return -1;
        } else {
            if (c == 0x7Fu) {
                if (!allow_ctrl_drop) return -1;
                continue;
            }
            if (o + 1u < osz) out[o++] = (char)c;
        }
    }
    return -1;
}

static int nav_j_parse_bool(const char **pp, const char *end, int *out) {
    nav_j_skip_ws(pp, end);
    const char *p = *pp;
    if (p + 4 <= end && memcmp(p, "true", 4) == 0) {
        *out = 1;
        *pp = p + 4;
        return 0;
    }
    if (p + 5 <= end && memcmp(p, "false", 5) == 0) {
        *out = 0;
        *pp = p + 5;
        return 0;
    }
    return -1;
}

static int nav_j_parse_i64(const char **pp, const char *end, int64_t *out) {
    nav_j_skip_ws(pp, end);
    const char *p = *pp;
    if (p >= end) return -1;
    int neg = 0;
    if (*p == '-') { neg = 1; p++; }
    if (p >= end || *p < '0' || *p > '9') return -1;
    if (*p == '0' && p + 1 < end && p[1] >= '0' && p[1] <= '9') return -1; /* JSON 禁止前导零 */
    uint64_t acc = 0;
    uint64_t lim = neg ? ((uint64_t)INT64_MAX + 1ULL) : (uint64_t)INT64_MAX;
    while (p < end && *p >= '0' && *p <= '9') {
        uint64_t d = (uint64_t)(*p - '0');
        if (acc > (lim - d) / 10ULL) return -1;
        acc = acc * 10ULL + d;
        p++;
    }
    /* 拒绝小数/指数或紧跟数字的垃圾字母 */
    if (p < end && (*p == '.' || *p == 'e' || *p == 'E' ||
        (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || *p == '_')) {
        return -1;
    }
    if (neg) {
        *out = (acc == ((uint64_t)INT64_MAX + 1ULL)) ? INT64_MIN : -(int64_t)acc;
    } else {
        *out = (int64_t)acc;
    }
    *pp = p;
    return 0;
}

static int nav_j_parse_int_range(const char **pp, const char *end, int lo, int hi, int *out) {
    int64_t v = 0;
    if (nav_j_parse_i64(pp, end, &v) != 0) return -1;
    if (v < (int64_t)lo || v > (int64_t)hi) return -1;
    *out = (int)v;
    return 0;
}

static int nav_parse_angles_csv(const char *csv, int *out, int *cnt) {
    int n = 0;
    const char *p = csv;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (!*p) break;
        const char *tok = p;
        const char *comma = strchr(p, ',');
        const char *tend = comma ? comma : (p + strlen(p));
        while (tend > tok && (tend[-1] == ' ' || tend[-1] == '\t')) tend--;
        int64_t v = 0;
        const char *tp = tok;
        if (nav_j_parse_i64(&tp, tend, &v) != 0 || tp != tend) return -1;
        if (v != 1000) {
            if (v < -360 || v > 360) return -1;
            if (n >= NAV_MAX_ANGLES) return -1;
            out[n++] = (int)v;
        }
        if (!comma) break;
        p = comma + 1;
    }
    *cnt = n;
    return 0;
}

static int nav_j_parse_slot(const char **pp, const char *end, ext_nav_slot_t *sl, char *err, size_t esz) {
    memset(sl, 0, sizeof(*sl));
    sl->distance = -1;
    sl->iap_idx = -1;
    nav_j_skip_ws(pp, end);
    const char *p = *pp;
    if (p >= end || *p != '{') { snprintf(err, esz, "invalid_slot_object"); return -1; }
    p++;
    nav_j_skip_ws(&p, end);
    if (p < end && *p == '}') { *pp = p + 1; return 0; }
    for (;;) {
        char key[48];
        if (nav_j_parse_string(&p, end, key, sizeof(key), 0) != 0) {
            snprintf(err, esz, "invalid_slot_key");
            return -1;
        }
        nav_j_skip_ws(&p, end);
        if (p >= end || *p != ':') { snprintf(err, esz, "expected_colon"); return -1; }
        p++;

        if (strcmp(key, "type") == 0) {
            if (nav_j_parse_int_range(&p, end, 0, 255, &sl->type) != 0) { snprintf(err, esz, "invalid_field:slots.type"); return -1; }
        } else if (strcmp(key, "road") == 0) {
            if (nav_j_parse_string(&p, end, sl->road, sizeof(sl->road), 1) != 0) { snprintf(err, esz, "invalid_field:slots.road"); return -1; }
        } else if (strcmp(key, "description") == 0) {
            if (nav_j_parse_string(&p, end, sl->description, sizeof(sl->description), 1) != 0) { snprintf(err, esz, "invalid_field:slots.description"); return -1; }
        } else if (strcmp(key, "driving_side") == 0) {
            if (nav_j_parse_int_range(&p, end, 0, 1, &sl->driving_side) != 0) { snprintf(err, esz, "invalid_field:slots.driving_side"); return -1; }
        } else if (strcmp(key, "junction_type") == 0) {
            if (nav_j_parse_int_range(&p, end, 0, 15, &sl->junction_type) != 0) { snprintf(err, esz, "invalid_field:slots.junction_type"); return -1; }
        } else if (strcmp(key, "exit_angle") == 0) {
            int64_t av = 0;
            if (nav_j_parse_i64(&p, end, &av) != 0 || (av != 1000 && (av < -360 || av > 360))) {
                snprintf(err, esz, "invalid_field:slots.exit_angle");
                return -1;
            }
            /* 对齐 D#35 C11 回复：环岛缺省出口角传 1000 时归一为 0，避免 Mapper 钳位成 180° 误画掉头 */
            sl->exit_angle = (av == 1000) ? 0 : (int)av;
        } else if (strcmp(key, "exit_info") == 0) {
            if (nav_j_parse_string(&p, end, sl->exit_info, sizeof(sl->exit_info), 1) != 0) { snprintf(err, esz, "invalid_field:slots.exit_info"); return -1; }
        } else if (strcmp(key, "distance") == 0) {
            if (nav_j_parse_int_range(&p, end, -1, 20000000, &sl->distance) != 0) { snprintf(err, esz, "invalid_field:slots.distance"); return -1; }
            sl->has_distance = (sl->distance >= 0);
        } else if (strcmp(key, "iap_idx") == 0) {
            if (nav_j_parse_int_range(&p, end, -1, 65535, &sl->iap_idx) != 0) { snprintf(err, esz, "invalid_field:slots.iap_idx"); return -1; }
            sl->has_iap_idx = (sl->iap_idx >= 0);
        } else {
            snprintf(err, esz, "unknown_field:%s", key);
            return -1;
        }

        nav_j_skip_ws(&p, end);
        if (p < end && *p == ',') { p++; continue; }
        if (p < end && *p == '}') { *pp = p + 1; return 0; }
        snprintf(err, esz, "invalid_slot_syntax");
        return -1;
    }
}

static int nav_j_parse_lane(const char **pp, const char *end, int def_pos, ext_nav_lane_t *ln, char *err, size_t esz) {
    memset(ln, 0, sizeof(*ln));
    ln->pos = def_pos;
    ln->dir = 1000;
    nav_j_skip_ws(pp, end);
    const char *p = *pp;
    if (p >= end || *p != '{') { snprintf(err, esz, "invalid_lane_object"); return -1; }
    p++;
    nav_j_skip_ws(&p, end);
    if (p < end && *p == '}') { *pp = p + 1; return 0; }
    for (;;) {
        char key[48];
        if (nav_j_parse_string(&p, end, key, sizeof(key), 0) != 0) {
            snprintf(err, esz, "invalid_lane_key");
            return -1;
        }
        nav_j_skip_ws(&p, end);
        if (p >= end || *p != ':') { snprintf(err, esz, "expected_colon"); return -1; }
        p++;

        if (strcmp(key, "pos") == 0) {
            if (nav_j_parse_int_range(&p, end, 0, 15, &ln->pos) != 0) { snprintf(err, esz, "invalid_field:lanes.pos"); return -1; }
        } else if (strcmp(key, "dir") == 0) {
            int64_t dv = 0;
            if (nav_j_parse_i64(&p, end, &dv) != 0 || (dv != 1000 && (dv < -360 || dv > 360))) {
                snprintf(err, esz, "invalid_field:lanes.dir");
                return -1;
            }
            ln->dir = (int)dv;
        } else if (strcmp(key, "status") == 0) {
            if (nav_j_parse_int_range(&p, end, 0, 2, &ln->status) != 0) { snprintf(err, esz, "invalid_field:lanes.status"); return -1; }
        } else if (strcmp(key, "angles") == 0) {
            nav_j_skip_ws(&p, end);
            if (p < end && *p == '[') {
                p++;
                ln->nangles = 0;
                nav_j_skip_ws(&p, end);
                if (p < end && *p == ']') {
                    p++;
                } else {
                    for (;;) {
                        int64_t av = 0;
                        if (nav_j_parse_i64(&p, end, &av) != 0 || (av != 1000 && (av < -360 || av > 360))) {
                            snprintf(err, esz, "invalid_field:lanes.angles");
                            return -1;
                        }
                        if (av != 1000) {
                            if (ln->nangles >= NAV_MAX_ANGLES) { snprintf(err, esz, "too_many_lane_angles"); return -1; }
                            ln->angles[ln->nangles++] = (int)av;
                        }
                        nav_j_skip_ws(&p, end);
                        if (p < end && *p == ',') { p++; continue; }
                        if (p < end && *p == ']') { p++; break; }
                        snprintf(err, esz, "invalid_field:lanes.angles");
                        return -1;
                    }
                }
            } else if (p < end && *p == '"') {
                char csv[128];
                if (nav_j_parse_string(&p, end, csv, sizeof(csv), 0) != 0 ||
                    nav_parse_angles_csv(csv, ln->angles, &ln->nangles) != 0) {
                    snprintf(err, esz, "invalid_field:lanes.angles");
                    return -1;
                }
            } else {
                snprintf(err, esz, "invalid_field:lanes.angles");
                return -1;
            }
        } else {
            snprintf(err, esz, "unknown_field:%s", key);
            return -1;
        }

        nav_j_skip_ws(&p, end);
        if (p < end && *p == ',') { p++; continue; }
        if (p < end && *p == '}') { *pp = p + 1; return 0; }
        snprintf(err, esz, "invalid_lane_syntax");
        return -1;
    }
}

static int parse_ext_nav_json(const char *body, size_t body_len, ext_nav_frame_t *f, char *err, size_t esz) {
    memset(f, 0, sizeof(*f));
    f->dist_to_maneuver = -1;
    f->distance_remaining = -1;
    f->time_remaining = -1;
    f->current_slot = -1;
    f->ts = -1;

    const char *p = body;
    const char *end = body + body_len;
    nav_j_skip_ws(&p, end);
    if (p >= end || *p != '{') { snprintf(err, esz, "invalid_json"); return -1; }
    p++;
    nav_j_skip_ws(&p, end);
    if (p < end && *p == '}') {
        snprintf(err, esz, "missing_field:session_active");
        return -1;
    }

    for (;;) {
        char key[48];
        if (nav_j_parse_string(&p, end, key, sizeof(key), 0) != 0) {
            snprintf(err, esz, "invalid_json_key");
            return -1;
        }
        nav_j_skip_ws(&p, end);
        if (p >= end || *p != ':') { snprintf(err, esz, "expected_colon"); return -1; }
        p++;

        if (strcmp(key, "session_active") == 0) {
            if (nav_j_parse_bool(&p, end, &f->session_active) != 0) { snprintf(err, esz, "invalid_field:session_active"); return -1; }
            f->has_session_active = 1;
        } else if (strcmp(key, "route_state") == 0) {
            if (nav_j_parse_int_range(&p, end, 0, 255, &f->route_state) != 0) { snprintf(err, esz, "invalid_field:route_state"); return -1; }
            f->has_route_state = 1;
        } else if (strcmp(key, "source_supports_rg") == 0) {
            nav_j_skip_ws(&p, end);
            if (p < end && (*p == 't' || *p == 'f')) {
                if (nav_j_parse_bool(&p, end, &f->source_supports_rg) != 0) { snprintf(err, esz, "invalid_field:source_supports_rg"); return -1; }
            } else {
                if (nav_j_parse_int_range(&p, end, 0, 1, &f->source_supports_rg) != 0) { snprintf(err, esz, "invalid_field:source_supports_rg"); return -1; }
            }
            f->has_source_supports_rg = 1;
        } else if (strcmp(key, "source_name") == 0) {
            if (nav_j_parse_string(&p, end, f->source_name, sizeof(f->source_name), 1) != 0) { snprintf(err, esz, "invalid_field:source_name"); return -1; }
        } else if (strcmp(key, "destination") == 0) {
            if (nav_j_parse_string(&p, end, f->destination, sizeof(f->destination), 1) != 0) { snprintf(err, esz, "invalid_field:destination"); return -1; }
            f->has_destination = 1;
        } else if (strcmp(key, "current_road") == 0) {
            if (nav_j_parse_string(&p, end, f->current_road, sizeof(f->current_road), 1) != 0) { snprintf(err, esz, "invalid_field:current_road"); return -1; }
        } else if (strcmp(key, "dist_to_maneuver") == 0) {
            if (nav_j_parse_int_range(&p, end, -1, 20000000, &f->dist_to_maneuver) != 0) { snprintf(err, esz, "invalid_field:dist_to_maneuver"); return -1; }
            f->has_dist_to_maneuver = (f->dist_to_maneuver >= 0);
        } else if (strcmp(key, "distance_remaining") == 0) {
            if (nav_j_parse_int_range(&p, end, -1, 20000000, &f->distance_remaining) != 0) { snprintf(err, esz, "invalid_field:distance_remaining"); return -1; }
            f->has_distance_remaining = (f->distance_remaining >= 0);
        } else if (strcmp(key, "time_remaining") == 0) {
            if (nav_j_parse_int_range(&p, end, -1, 8640000, &f->time_remaining) != 0) { snprintf(err, esz, "invalid_field:time_remaining"); return -1; }
            f->has_time_remaining = (f->time_remaining >= 0);
        } else if (strcmp(key, "eta") == 0) {
            int64_t ev = 0;
            if (nav_j_parse_i64(&p, end, &ev) != 0 || ev < 0 || ev > (int64_t)UINT32_MAX) { snprintf(err, esz, "invalid_field:eta"); return -1; }
            f->eta = (uint32_t)ev;
            f->has_eta = 1;
        } else if (strcmp(key, "lane_active") == 0) {
            if (nav_j_parse_bool(&p, end, &f->lane_active) != 0) { snprintf(err, esz, "invalid_field:lane_active"); return -1; }
        } else if (strcmp(key, "lane_count") == 0) {
            if (nav_j_parse_int_range(&p, end, 0, NAV_MAX_LANES, &f->lane_count) != 0) { snprintf(err, esz, "invalid_field:lane_count"); return -1; }
            f->has_lane_count = 1;
        } else if (strcmp(key, "lanes") == 0) {
            nav_j_skip_ws(&p, end);
            if (p >= end || *p != '[') { snprintf(err, esz, "invalid_field:lanes"); return -1; }
            p++;
            f->parsed_lanes = 0;
            nav_j_skip_ws(&p, end);
            if (p < end && *p == ']') {
                p++;
            } else {
                for (;;) {
                    if (f->parsed_lanes >= NAV_MAX_LANES) { snprintf(err, esz, "too_many_lanes"); return -1; }
                    if (nav_j_parse_lane(&p, end, f->parsed_lanes, &f->lanes[f->parsed_lanes], err, esz) != 0) return -1;
                    f->parsed_lanes++;
                    nav_j_skip_ws(&p, end);
                    if (p < end && *p == ',') { p++; continue; }
                    if (p < end && *p == ']') { p++; break; }
                    snprintf(err, esz, "invalid_field:lanes");
                    return -1;
                }
            }
        } else if (strcmp(key, "slot_count") == 0) {
            if (nav_j_parse_int_range(&p, end, 0, NAV_MAX_SLOTS, &f->slot_count) != 0) { snprintf(err, esz, "invalid_field:slot_count"); return -1; }
            f->has_slot_count = 1;
        } else if (strcmp(key, "current_slot") == 0) {
            if (nav_j_parse_int_range(&p, end, -1, NAV_MAX_SLOTS - 1, &f->current_slot) != 0) { snprintf(err, esz, "invalid_field:current_slot"); return -1; }
            f->has_current_slot = 1;
        } else if (strcmp(key, "slots") == 0) {
            nav_j_skip_ws(&p, end);
            if (p >= end || *p != '[') { snprintf(err, esz, "invalid_field:slots"); return -1; }
            p++;
            f->parsed_slots = 0;
            nav_j_skip_ws(&p, end);
            if (p < end && *p == ']') {
                p++;
            } else {
                for (;;) {
                    if (f->parsed_slots >= NAV_MAX_SLOTS) { snprintf(err, esz, "too_many_slots"); return -1; }
                    if (nav_j_parse_slot(&p, end, &f->slots[f->parsed_slots], err, esz) != 0) return -1;
                    f->parsed_slots++;
                    nav_j_skip_ws(&p, end);
                    if (p < end && *p == ',') { p++; continue; }
                    if (p < end && *p == ']') { p++; break; }
                    snprintf(err, esz, "invalid_field:slots");
                    return -1;
                }
            }
        } else if (strcmp(key, "ts") == 0) {
            int64_t tv = 0;
            if (nav_j_parse_i64(&p, end, &tv) != 0 || tv < 0) { snprintf(err, esz, "invalid_field:ts"); return -1; }
            f->ts = tv;
            f->has_ts = 1;
        } else if (strcmp(key, "session_id") == 0) {
            if (nav_j_parse_string(&p, end, f->session_id, sizeof(f->session_id), 0) != 0) { snprintf(err, esz, "invalid_field:session_id"); return -1; }
        } else {
            snprintf(err, esz, "unknown_field:%s", key);
            return -1;
        }

        nav_j_skip_ws(&p, end);
        if (p < end && *p == ',') { p++; continue; }
        if (p < end && *p == '}') { p++; break; }
        snprintf(err, esz, "invalid_json");
        return -1;
    }

    nav_j_skip_ws(&p, end);
    if (p != end) { snprintf(err, esz, "trailing_garbage"); return -1; }
    if (!f->has_session_active) { snprintf(err, esz, "missing_field:session_active"); return -1; }

    if (!f->has_route_state) f->route_state = f->session_active ? 1 : 0;
    if (!f->has_source_supports_rg) f->source_supports_rg = f->session_active ? 1 : 0;
    if (!f->has_slot_count) f->slot_count = f->parsed_slots;
    if (f->slot_count > f->parsed_slots) { snprintf(err, esz, "invalid_field:slot_count"); return -1; }
    if (!f->has_current_slot) f->current_slot = (f->slot_count > 0) ? 0 : -1;
    if (f->current_slot >= f->slot_count) { snprintf(err, esz, "invalid_field:current_slot"); return -1; }
    if (!f->has_lane_count) f->lane_count = f->parsed_lanes;
    if (f->lane_count > f->parsed_lanes) { snprintf(err, esz, "invalid_field:lane_count"); return -1; }
    return 0;
}

/* 原地整块覆盖 /tmp/cluster_cp.state（严禁先 O_TRUNC 撕裂、严禁 rename 兼容 QNX /dev/shmem） */
static int write_cluster_cp_state_inplace(const char *path, const char *data, size_t len) {
    if (!path || !path[0] || !data || len == 0) { errno = EINVAL; return -1; }
    int fd = open(path, O_WRONLY | O_CREAT, 0666);
    if (fd < 0) return -1;
    (void)fchmod(fd, 0666);
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, data + off, len - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return -1;
        }
        if (w == 0) { close(fd); errno = EIO; return -1; }
        off += (size_t)w;
    }
    if (ftruncate(fd, (off_t)len) != 0) {
        close(fd);
        return -1;
    }
    if (close(fd) != 0) return -1;
    return 0;
}

static int file_starts_with_ext_nav(const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    char head[16];
    ssize_t n = read(fd, head, sizeof(head) - 1);
    close(fd);
    if (n < 8) return 0;
    head[n] = '\0';
    return (strncmp(head, "@ext_nav", 8) == 0 && (head[8] == '\n' || head[8] == '\r' || head[8] == '\0'));
}

/* 检查原生导航是否活跃：
 *   1) 原车自带车机导航：/tmp/vwcn_oem_nav 首字节为 '1' -> owner = "oem_nav"
 *   2) 原生 CarPlay / 百度 CarLife：/tmp/cluster_cp.state 不带 @ext_nav 头且处于活跃导航态 -> "carplay" / "carlife"
 * 返回 1 表示应自动让权（绝不覆写），0 表示允许外部导航写入。 */
static int check_native_nav_owner(const char *cp_state_path, char *owner_out, size_t osz) {
    if (owner_out && osz > 0) owner_out[0] = '\0';
    {
        int ofd = open(get_oem_nav_path(), O_RDONLY);
        if (ofd >= 0) {
            char ob[16];
            ssize_t on = read(ofd, ob, sizeof(ob) - 1);
            close(ofd);
            if (on > 0) {
                ob[on] = '\0';
                const char *op = ob;
                while (*op == ' ' || *op == '\t' || *op == '\r' || *op == '\n') op++;
                if (*op == '1') {
                    snprintf(owner_out, osz, "oem_nav");
                    return 1;
                }
            }
        }
    }

    int fd = open(cp_state_path, O_RDONLY);
    if (fd < 0) return 0;
    char buf[4096];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return 0;
    buf[n] = '\0';

    if (strncmp(buf, "@ext_nav", 8) == 0 && (buf[8] == '\n' || buf[8] == '\r' || buf[8] == '\0')) {
        return 0; /* 本接口自有归属，允许覆写 */
    }

    int sess = 0, rs = -1, rg = -1;
    char src[64];
    src[0] = '\0';
    const char *p = buf;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t ll = eol ? (size_t)(eol - p) : strlen(p);
        if (ll > 0 && p[ll - 1] == '\r') ll--;
        if (ll > 0 && p[0] != '@') {
            if (ll > 17 && strncmp(p, "session_active:b:", 17) == 0) {
                sess = (strncmp(p + 17, "true", 4) == 0 || p[17] == '1');
            } else if (ll > 14 && strncmp(p, "route_state:n:", 14) == 0) {
                rs = atoi(p + 14);
            } else if (ll > 21 && strncmp(p, "source_supports_rg:n:", 21) == 0) {
                rg = atoi(p + 21);
            } else if (ll > 14 && strncmp(p, "source_name:s:", 14) == 0) {
                size_t vl = ll - 14;
                if (vl >= sizeof(src)) vl = sizeof(src) - 1;
                memcpy(src, p + 14, vl);
                src[vl] = '\0';
            }
        }
        if (!eol) break;
        p = eol + 1;
    }

    if (sess && rs >= 1 && rs != 2 && rg != 0) {
        if (strstr(src, "CarLife") != NULL || strstr(src, "carlife") != NULL || strstr(src, "Carlife") != NULL) {
            snprintf(owner_out, osz, "carlife");
        } else {
            snprintf(owner_out, osz, "carplay");
        }
        return 1;
    }
    return 0;
}

static size_t format_ext_nav_clear_frame(char *out, size_t cap, int64_t ts_val, int is_watchdog) {
    size_t l = 0;
    advance_snprintf(&l, cap, snprintf(out + l, cap - l,
        "@ext_nav\n"
        "@ts=%lld\n"
        "%s"
        "session_active:b:false\n"
        "route_state:n:0\n"
        "source_supports_rg:n:0\n"
        "source_name:s:\n"
        "slot_count:n:0\n"
        "current_slot:n:-1\n"
        "lane_active:b:false\n"
        "lane_count:n:0\n",
        (long long)ts_val,
        is_watchdog ? "@watchdog_clear\n" : ""));
    return l;
}

static size_t format_ext_nav_state(const ext_nav_frame_t *f, int64_t ts_val, char *out, size_t cap) {
    int is_live = (f->session_active && f->route_state >= 1 && f->route_state != 2 && f->source_supports_rg != 0);
    if (!is_live) {
        return format_ext_nav_clear_frame(out, cap, ts_val, 0);
    }

    size_t l = 0;
    /* 严格保证 session_active:b:true 落在前 256 字节内，且末尾必含 current_slot: 与 \n */
    advance_snprintf(&l, cap, snprintf(out + l, cap - l,
        "@ext_nav\n"
        "@ts=%lld\n"
        "session_active:b:true\n"
        "route_state:n:%d\n"
        "source_supports_rg:n:%d\n"
        "source_name:s:%s\n",
        (long long)ts_val, f->route_state, f->source_supports_rg, f->source_name));

    if (f->has_destination) {
        advance_snprintf(&l, cap, snprintf(out + l, cap - l, "destination:s:%s\n", f->destination));
    }
    if (f->current_road[0]) {
        advance_snprintf(&l, cap, snprintf(out + l, cap - l, "current_road:s:%s\n", f->current_road));
    }
    if (f->has_dist_to_maneuver) {
        advance_snprintf(&l, cap, snprintf(out + l, cap - l, "dist_to_maneuver:n:%d\n", f->dist_to_maneuver));
    }
    if (f->has_distance_remaining) {
        advance_snprintf(&l, cap, snprintf(out + l, cap - l, "distance_remaining:n:%d\n", f->distance_remaining));
    }
    if (f->has_time_remaining) {
        advance_snprintf(&l, cap, snprintf(out + l, cap - l, "time_remaining:n:%d\n", f->time_remaining));
    }
    if (f->has_eta) {
        advance_snprintf(&l, cap, snprintf(out + l, cap - l, "eta:n:%u\n", (unsigned)f->eta));
    }

    for (int i = 0; i < f->slot_count && i < NAV_MAX_SLOTS; i++) {
        const ext_nav_slot_t *s = &f->slots[i];
        advance_snprintf(&l, cap, snprintf(out + l, cap - l,
            "slot_%d_type:n:%d\n"
            "slot_%d_road:s:%s\n"
            "slot_%d_description:s:%s\n"
            "slot_%d_driving_side:n:%d\n"
            "slot_%d_junction_type:n:%d\n"
            "slot_%d_exit_angle:n:%d\n",
            i, s->type,
            i, s->road,
            i, s->description[0] ? s->description : s->road,
            i, s->driving_side,
            i, s->junction_type,
            i, s->exit_angle));
        if (s->exit_info[0]) {
            advance_snprintf(&l, cap, snprintf(out + l, cap - l, "slot_%d_exit_info:s:%s\n", i, s->exit_info));
        }
        if (s->has_distance) {
            advance_snprintf(&l, cap, snprintf(out + l, cap - l, "slot_%d_distance:n:%d\n", i, s->distance));
        }
        if (s->has_iap_idx) {
            advance_snprintf(&l, cap, snprintf(out + l, cap - l, "slot_%d_iap_idx:n:%d\n", i, s->iap_idx));
        }
    }

    advance_snprintf(&l, cap, snprintf(out + l, cap - l,
        "slot_count:n:%d\n"
        "current_slot:n:%d\n",
        f->slot_count, f->current_slot));

    if (f->lane_active && f->lane_count > 0) {
        advance_snprintf(&l, cap, snprintf(out + l, cap - l,
            "lane_active:b:true\n"
            "lane_count:n:%d\n",
            f->lane_count));
        for (int i = 0; i < f->lane_count && i < NAV_MAX_LANES; i++) {
            const ext_nav_lane_t *ln = &f->lanes[i];
            /* 对齐 D#35 C11 回复：dir==1000 且有合法 angles 时自动用 angles[0] 兜底，防旧版消费端出非法角 57 */
            int out_dir = (ln->dir == 1000 && ln->nangles > 0) ? ln->angles[0] : ln->dir;
            char acsv[128];
            size_t ao = 0;
            acsv[0] = '\0';
            for (int a = 0; a < ln->nangles && ao + 8 < sizeof(acsv); a++) {
                advance_snprintf(&ao, sizeof(acsv), snprintf(acsv + ao, sizeof(acsv) - ao,
                    "%s%d", a > 0 ? "," : "", ln->angles[a]));
            }
            advance_snprintf(&l, cap, snprintf(out + l, cap - l,
                "lane_%d_pos:n:%d\n"
                "lane_%d_dir:n:%d\n"
                "lane_%d_status:n:%d\n"
                "lane_%d_angles:s:%s\n",
                i, ln->pos,
                i, out_dir,
                i, ln->status,
                i, acsv));
        }
    } else {
        advance_snprintf(&l, cap, snprintf(out + l, cap - l,
            "lane_active:b:false\n"
            "lane_count:n:0\n"));
    }
    return l;
}

/* 超时看门狗：若外部导航处于活跃态且超过窗口未收到新心跳，仅在文件仍归属 @ext_nav 时写停导清屏帧 */
static int ext_nav_watchdog_tick(uint64_t now_ms) {
    if (!g_ext_nav_active) return 0;
    uint64_t wd_ms = get_nav_watchdog_ms();
    if (now_ms < g_ext_nav_last_ms || (now_ms - g_ext_nav_last_ms) < wd_ms) return 0;

    const char *sp = get_cluster_cp_state_path();
    g_ext_nav_active = 0;
    if (!file_starts_with_ext_nav(sp)) {
        nlog("ext_nav watchdog: state no longer owned by @ext_nav, skip clear");
        return 0;
    }
    char clear_buf[512];
    size_t clen = format_ext_nav_clear_frame(clear_buf, sizeof(clear_buf), (int64_t)now_ms, 1);
    if (write_cluster_cp_state_inplace(sp, clear_buf, clen) == 0) {
        nlog("ext_nav watchdog: timeout (%lums) -> cleared %s (%lu B)",
             (unsigned long)wd_ms, sp, (unsigned long)clen);
        return 1;
    }
    return -1;
}

static void ext_nav_clear_on_shutdown(void) {
    if (!g_ext_nav_active) return;
    const char *sp = get_cluster_cp_state_path();
    if (file_starts_with_ext_nav(sp)) {
        char clear_buf[512];
        size_t clen = format_ext_nav_clear_frame(clear_buf, sizeof(clear_buf), (int64_t)diag_mono_ms(), 1);
        (void)write_cluster_cp_state_inplace(sp, clear_buf, clen);
    }
    g_ext_nav_active = 0;
}

static uint64_t next_theme_live_seq(const char *seq_path) {
    static uint64_t s_theme_live_seq = 0;
    if (s_theme_live_seq == 0) {
        uint64_t mono_ms = diag_mono_ms();
        uint64_t wall_s = (uint64_t)time(NULL);
        uint64_t pid = (uint64_t)(unsigned long)getpid();
        s_theme_live_seq = ((mono_ms & 0xFFFFFFFFULL) << 20) ^
                           ((wall_s & 0xFFFFULL) << 4) ^
                           (pid & 0xFFFFULL);
        if (s_theme_live_seq < 1024ULL) s_theme_live_seq += 1024ULL;
        if (seq_path && seq_path[0]) {
            FILE *sf = fopen(seq_path, "r");
            if (sf) {
                unsigned long long prev = 0;
                if (fscanf(sf, "%llu", &prev) == 1 && prev == (unsigned long long)s_theme_live_seq) {
                    s_theme_live_seq++;
                }
                fclose(sf);
            }
        }
    }
    s_theme_live_seq++;
    if (s_theme_live_seq == 0) s_theme_live_seq = 1025ULL;
    return s_theme_live_seq;
}

static int json_obj_complete(const char *s, size_t n) {
    size_t i = 0;
    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
    if (i >= n || s[i] != '{') return 0;
    int depth = 0, in_str = 0, esc = 0;
    size_t closed_at = 0;
    for (; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (in_str) {
            if (esc) { esc = 0; continue; }
            if (c == '\\') { esc = 1; continue; }
            if (c == '"') in_str = 0;
            continue;
        }
        if (c == '"') { in_str = 1; continue; }
        if (c == '{') depth++;
        else if (c == '}') {
            depth--;
            if (depth < 0) return 0;
            if (depth == 0) { closed_at = i + 1; break; }
        }
    }
    if (depth != 0 || in_str || closed_at == 0) return 0;
    for (size_t k = closed_at; k < n; k++) {
        if (s[k] != ' ' && s[k] != '\t' && s[k] != '\r' && s[k] != '\n') return 0;
    }
    return 1;
}

/* 读取 /tmp/theme_status.json（兼容 QNX /tmp O_TRUNC 原地写窗口：遇 0 字节或半截 JSON 最多重试 3 次） */
static int read_theme_status_json(const char *path, char *buf, size_t cap, size_t *out_len) {
    if (!path || !buf || cap < 2 || !out_len) return -1;
    *out_len = 0;
    for (int attempt = 0; attempt < 4; attempt++) {
        if (attempt > 0) usleep(20000);
        FILE *tf = fopen(path, "r");
        if (!tf) {
            if (errno == ENOENT) return 0;
            continue;
        }
        size_t tn = fread(buf, 1, cap - 1, tf);
        int fe = ferror(tf);
        fclose(tf);
        buf[tn] = '\0';
        if (!fe && tn > 0 && json_obj_complete(buf, tn)) {
            *out_len = tn;
            return 1;
        }
    }
    return -1;
}

static void handle_nav_push(int cfd, const char *req, const char *hdr_end,
                            const char *body, size_t body_len) {
    char xrw[64];
    header_get(req, hdr_end, "X-Requested-With", xrw, sizeof(xrw));
    if (strcmp(xrw, "touareg-webui") != 0) {
        send_json(cfd, 403, 0, "非法跨站请求（缺少安全头）");
        return;
    }
    if (!body || body_len == 0) {
        nav_send_error(cfd, 400, "empty_body");
        return;
    }

    ext_nav_frame_t frame;
    char err[96];
    err[0] = '\0';
    if (parse_ext_nav_json(body, body_len, &frame, err, sizeof(err)) != 0) {
        nav_send_error(cfd, 400, err[0] ? err : "invalid_json");
        return;
    }

    const char *sp = get_cluster_cp_state_path();
    char owner[32];
    if (check_native_nav_owner(sp, owner, sizeof(owner))) {
        g_ext_nav_active = 0;
        char resp[256];
        size_t rn = clamp_snprintf(snprintf(resp, sizeof(resp),
            "{\"ok\":false,\"yielded\":true,\"owner\":\"%s\",\"msg\":\"原生导航活跃，外部注入已自动让权\"}",
            owner), sizeof(resp));
        send_resp(cfd, 409, "Conflict", "application/json; charset=utf-8", resp, rn);
        return;
    }

    uint64_t now_ms = diag_mono_ms();
    int64_t ts_val = frame.has_ts ? frame.ts : (int64_t)now_ms;
    char state_buf[4096];
    size_t slen = format_ext_nav_state(&frame, ts_val, state_buf, sizeof(state_buf));
    if (slen == 0 || slen + 1 >= sizeof(state_buf)) {
        nav_send_error(cfd, 400, "state_overflow");
        return;
    }
    if (write_cluster_cp_state_inplace(sp, state_buf, slen) != 0) {
        nav_send_error(cfd, 500, "write_failed");
        return;
    }

    int is_live = (frame.session_active && frame.route_state >= 1 &&
                   frame.route_state != 2 && frame.source_supports_rg != 0);
    if (is_live) {
        g_ext_nav_active = 1;
        g_ext_nav_last_ms = now_ms;
    } else {
        g_ext_nav_active = 0;
    }

    char resp[192];
    size_t rn = clamp_snprintf(snprintf(resp, sizeof(resp),
        "{\"ok\":true,\"written_bytes\":%lu,\"ts\":%lld,\"active\":%s}",
        (unsigned long)slen, (long long)ts_val, is_live ? "true" : "false"), sizeof(resp));
    send_resp(cfd, 200, "OK", "application/json; charset=utf-8", resp, rn);
}

static int has_confirm_parked(const char *req, const char *hdr_end, const char *form_or_query) {
    char hv[16];
    header_get(req, hdr_end, "X-Confirm-Parked", hv, sizeof(hv));
    if (strcmp(hv, "1") == 0) return 1;
    if (form_or_query && form_or_query[0]) {
        char fv[16];
        if (form_get(form_or_query, "confirm_parked", fv, sizeof(fv)) && strcmp(fv, "1") == 0) return 1;
    }
    return 0;
}

static int handle_http_one_req(int cfd, uint32_t bcm2_ip, uint32_t peer_ip, int allow_ka) {
    set_fd_nonblock(cfd);

    char req[8192];
    size_t got = 0;
    char *hdr_end = NULL;
    uint64_t hdr_deadline = diag_mono_ms() + 3000ULL;
    while (got + 1 < sizeof(req)) {
        ssize_t r = recv_bounded(cfd, req + got, sizeof(req) - 1 - got, hdr_deadline);
        if (r <= 0) break;
        got += (size_t)r;
        req[got] = '\0';
        hdr_end = strstr(req, "\r\n\r\n");
        if (hdr_end) break;
    }
    if (!hdr_end) { g_conn_keepalive = 0; return 0; }

    size_t hdr_len = (size_t)(hdr_end - req) + 4;
    size_t clen = 0;
    const char *p = req;
    while (p < hdr_end) {
        if (strncasecmp(p, "Content-Length:", 15) == 0) {
            clen = (size_t)strtoul(p + 15, NULL, 10);
            break;
        }
        const char *nl = strstr(p, "\r\n");
        if (!nl) break;
        p = nl + 2;
    }
    char method[16], target[512], proto[16];
    proto[0] = '\0';
    if (sscanf(req, "%15s %511s %15s", method, target, proto) < 2) { g_conn_keepalive = 0; return 0; }
    char *q = strchr(target, '?');
    const char *query = "";
    if (q) { *q = '\0'; query = q + 1; }

    /* 判断 HTTP/1.1 Keep-Alive（规避 bcm0:8080 上 QNX pf max-src-states 9 / tcp.finwait=45s 限流） */
    char conn_hdr[64];
    header_get(req, hdr_end, "Connection", conn_hdr, sizeof(conn_hdr));
    for (char *cp = conn_hdr; *cp; cp++) *cp = (char)tolower((unsigned char)*cp);
    int is_h11 = (strcmp(proto, "HTTP/1.1") == 0);
    int want_ka = allow_ka && (is_h11 ? (strstr(conn_hdr, "close") == NULL) : (strstr(conn_hdr, "keep-alive") != NULL));
    if (got > hdr_len + clen) want_ka = 0; /* 含流水线粘包数据时本轮回复后安全断开 */
    g_conn_keepalive = want_ka;

    /* 首页外壳免口令下发，其余全部 /api/ 接口强制校验 web.pin（fail-closed） */
    if ((strcmp(method, "GET") == 0 || strcmp(method, "HEAD") == 0) &&
        (strcmp(target, "/") == 0 || strcmp(target, "/index.html") == 0)) {
        if (method[0] == 'H') {
            char hdr[320];
            size_t hl = clamp_snprintf(snprintf(hdr, sizeof(hdr),
                "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
                "Content-Length: %lu\r\nCache-Control: no-store\r\n%s\r\n\r\n",
                (unsigned long)WEB_UI_HTML_LEN,
                g_conn_keepalive ? "Connection: keep-alive\r\nKeep-Alive: timeout=25, max=200" : "Connection: close"),
                sizeof(hdr));
            if (hl > 0) send_all(cfd, hdr, hl);
        } else {
            send_resp(cfd, 200, "OK", "text/html; charset=utf-8", WEB_UI_HTML, WEB_UI_HTML_LEN);
        }
        return g_conn_keepalive;
    }

    uint64_t wait_sec = 0;
    int auth = check_pin_auth(req, hdr_end, peer_ip, &wait_sec);
    if (auth == -2) {
        if (clen > 0 && got < hdr_len + clen) g_conn_keepalive = 0;
        const char *ubody = "{\"ok\":false,\"pin_unconfigured\":true,\"msg\":\"车机未配置管理口令 web.pin，控制台已拒绝访问。请用「改装设置」重刷，或（含未装仪表模块的 MH2p 车型）通过 SSH 写入 /mnt/app/eso/bin/apps/wifi_dev/web.pin\"}";
        send_resp(cfd, 503, "Service Unavailable", "application/json; charset=utf-8", ubody, strlen(ubody));
        return g_conn_keepalive;
    }
    if (auth == -1) {
        if (clen > 0 && got < hdr_len + clen) g_conn_keepalive = 0;
        char lmsg[128];
        snprintf(lmsg, sizeof(lmsg), "口令连续输错次数过多，请等待 %lu 秒后再试", (unsigned long)(wait_sec > 0 ? wait_sec : 30));
        send_json(cfd, 429, 0, lmsg);
        return g_conn_keepalive;
    }
    if (auth != 1) {
        if (clen > 0 && got < hdr_len + clen) g_conn_keepalive = 0;
        send_need_pin(cfd);
        return g_conn_keepalive;
    }

    /* Streaming offline OTA upload (POST /api/ota/upload):
     *   1) 先写入内存盘 /tmp（绝不提前 mount_app_rw() 碰 eMMC）；
     *   2) 内存中完成 tar 结构、双槽 Ed25519 验签、manifest 与逐文件 SHA-256 校验；
     *   3) 仅验签通过后才挂载 /mnt/app rw 执行安装并立即切回 ro，最后务必清理内存临时包。 */
    if (strcmp(method, "POST") == 0 && strcmp(target, "/api/ota/upload") == 0) {
        g_conn_keepalive = 0;
        char xrw[64];
        header_get(req, hdr_end, "X-Requested-With", xrw, sizeof(xrw));
        if (strcmp(xrw, "touareg-webui") != 0) { send_json(cfd, 403, 0, "非法跨站请求（缺少安全头）"); return 0; }
        int confirmed = has_confirm_parked(req, hdr_end, query);
        if (!confirmed || !maintenance_allowed(confirmed)) {
            send_json(cfd, 403, 0, "请确认停车，已装仪表时需等待实时车速恢复为零");
            return 0;
        }
        if (g_ota_restart_required || ota_pending(get_app_root())) {
            send_json(cfd, 409, 0, "请先完成上次更新或恢复，未接收新包"); return 0;
        }
        if (clen == 0 || clen > OTA_MAX_BYTES) { send_json(cfd, 413, 0, "升级包大小超限（需 1 B ～ 6 MB 的标准 .tar 包）"); return 0; }
        const char *app_root = get_app_root();
        const char *tmp_tar = get_ota_tmp_tar_path();
        int tfd = open(tmp_tar, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (tfd < 0) { send_json(cfd, 500, 0, "无法创建内存暂存文件"); return 0; }
        size_t pre = (got > hdr_len) ? (got - hdr_len) : 0;
        if (pre > clen) pre = clen;
        size_t written = 0;
        int io_ok = 1;
        if (pre > 0) {
            size_t off = 0;
            while (off < pre) {
                ssize_t w = write(tfd, req + hdr_len + off, pre - off);
                if (w < 0) {
                    if (errno == EINTR) continue;
                    io_ok = 0; break;
                }
                if (w == 0) { io_ok = 0; break; }
                off += (size_t)w;
            }
            if (io_ok) written += pre;
        }
        uint64_t up_deadline = diag_mono_ms() + 30000ULL;
        uint8_t sbuf[16384];
        while (io_ok && written < clen) {
            size_t want = clen - written;
            if (want > sizeof(sbuf)) want = sizeof(sbuf);
            ssize_t r = recv_bounded(cfd, sbuf, want, up_deadline);
            if (r <= 0) { io_ok = 0; break; }
            size_t off = 0;
            while (off < (size_t)r) {
                ssize_t w = write(tfd, sbuf + off, (size_t)r - off);
                if (w < 0) {
                    if (errno == EINTR) continue;
                    io_ok = 0; break;
                }
                if (w == 0) { io_ok = 0; break; }
                off += (size_t)w;
            }
            if (!io_ok) break;
            written += (size_t)r;
        }
        if (close(tfd) != 0) io_ok = 0;
        char msg[256];
        int rc = -1;
        if (!io_ok || written != clen) {
            snprintf(msg, sizeof(msg), "接收升级包中断（%lu/%lu B）", (unsigned long)written, (unsigned long)clen);
        } else {
            char expected[64], package[16];
            header_get(req,hdr_end,"X-OTA-Version",expected,sizeof(expected));
            header_get(req,hdr_end,"X-OTA-Package",package,sizeof(package));
            ota_verified_meta_t *meta=calloc(1,sizeof(*meta));
            if (!meta) snprintf(msg,sizeof(msg),"内存不足，未开始升级");
            else {
                rc=ota_verify_tar_internal(app_root,tmp_tar,OTA_TRUSTED_PUBKEYS,OTA_PUBKEY_SLOT_COUNT,meta,msg,sizeof(msg));
                if (!rc) rc=ota_match_request(app_root,meta,expected,package,msg,sizeof(msg));
                free(meta);
            }
            if (rc == 0 && !maintenance_allowed(confirmed)) {
                unlink(tmp_tar);
                send_json(cfd, 403, 0, "上传期间车速状态改变，已取消升级");
                return 0;
            }
            if (rc == 0) {
                mount_app_rw();
                rc = ota_apply_tar(app_root, tmp_tar, msg, sizeof(msg));
                if (!rc) g_ota_restart_required=1;
                mount_app_ro();
            }
        }
        unlink(tmp_tar);
        send_json(cfd, rc == 0 ? 200 : 400, rc == 0, msg);
        return 0;
    }

    /* Streaming v23 JS theme upload (up to 128 KB): closes after transfer */
    if (strcmp(method, "POST") == 0 &&
        (strcmp(target, "/api/theme/live") == 0 || strcmp(target, "/api/theme/save") == 0)) {
        g_conn_keepalive = 0;
        char xrw[64];
        header_get(req, hdr_end, "X-Requested-With", xrw, sizeof(xrw));
        if (strcmp(xrw, "touareg-webui") != 0) { send_json(cfd, 403, 0, "非法跨站请求（缺少安全头）"); return 0; }
        if (settings_locked()) { send_json(cfd, 403, 0, "车速未知或行驶中，暂停皮肤操作"); return 0; }
        if (clen == 0 || clen > THEME_MAX_BYTES) {
            send_json(cfd, 413, 0, "皮肤文件大小超限（需 1 B ～ 128 KB）");
            return 0;
        }
        int is_save = (strcmp(target, "/api/theme/save") == 0);
        const char *live_env = getenv("NETD_THEME_LIVE_PATH");
        const char *live_path = (live_env && live_env[0]) ? live_env : "/tmp/theme_live.js";
        if (!is_save) {
            /* /tmp 位于 QNX /dev/shmem（严禁 rename）：先在内存收齐完整 HTTP body（<=128 KB），
             * 再单次 write() 落盘 /tmp/theme_live.js 并递增 /tmp/v23_theme_live_seq，
             * 消除慢网流式写盘期间被 250ms 轮询撞上半截文件或上传中断破坏旧热试跑皮肤的竞态。 */
            uint8_t *live_buf = (uint8_t *)malloc(clen);
            if (!live_buf) {
                send_json(cfd, 500, 0, "内存不足，无法接收皮肤");
                return 0;
            }
            size_t pre = (got > hdr_len) ? (got - hdr_len) : 0;
            if (pre > clen) pre = clen;
            size_t got_body = 0;
            int io_ok = 1;
            int io_errno = 0;
            if (pre > 0) {
                memcpy(live_buf, req + hdr_len, pre);
                got_body = pre;
            }
            uint64_t th_deadline = diag_mono_ms() + 10000ULL;
            while (io_ok && got_body < clen) {
                ssize_t r = recv_bounded(cfd, live_buf + got_body, clen - got_body, th_deadline);
                if (r <= 0) { io_ok = 0; io_errno = errno; break; }
                got_body += (size_t)r;
            }
            if (!io_ok || got_body != clen) {
                free(live_buf);
                if (!g_dry_test) {
                    fprintf(stderr, "[netd %lu] theme live truncated: got=%lu/%lu errno=%d\n",
                            (unsigned long)time(NULL), (unsigned long)got_body, (unsigned long)clen, io_errno);
                    fflush(stderr);
                }
                send_json(cfd, 400, 0, "皮肤上传中断");
                return 0;
            }
            int tfd = open(live_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (tfd < 0) {
                int oe = errno;
                free(live_buf);
                if (!g_dry_test) {
                    fprintf(stderr, "[netd %lu] theme live open failed: path=%s errno=%d\n",
                            (unsigned long)time(NULL), live_path, oe);
                    fflush(stderr);
                }
                send_json(cfd, 500, 0, "无法写入皮肤文件");
                return 0;
            }
            size_t written = 0;
            if (write_all_fd(tfd, live_buf, clen, &io_errno) != 0) {
                io_ok = 0;
            } else {
                written = clen;
            }
            close(tfd);
            free(live_buf);
            if (!io_ok || written != clen) {
                unlink(live_path);
                if (!g_dry_test) {
                    fprintf(stderr, "[netd %lu] theme live write failed: written=%lu/%lu errno=%d\n",
                            (unsigned long)time(NULL), (unsigned long)written, (unsigned long)clen, io_errno);
                    fflush(stderr);
                }
                send_json(cfd, 500, 0, "无法写入皮肤文件");
                return 0;
            }
            const char *seq_path = get_theme_live_seq_path();
            uint64_t live_seq = next_theme_live_seq(seq_path);
            int sfd = open(seq_path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
            if (sfd >= 0) {
                char sb[32];
                int sl = snprintf(sb, sizeof(sb), "%llu\n", (unsigned long long)live_seq);
                if (sl > 0) (void)write_all_fd(sfd, sb, (size_t)sl, NULL);
                close(sfd);
            }
            char v23_flag_path[384];
            get_v23_mode_path(v23_flag_path, sizeof(v23_flag_path));
            int v23_on = file_exists(v23_flag_path) ? 1 : 0;
            nlog("theme live ok: bytes=%lu seq=%llu v23=%d", (unsigned long)clen, (unsigned long long)live_seq, v23_on);
            if (v23_on) {
                const char *jb = "{\"ok\":true,\"v23_mode_off\":false,\"msg\":\"已写入内存盘 /tmp/theme_live.js（0 次闪存写），约 1 秒热生效\"}";
                send_resp(cfd, 200, "OK", "application/json; charset=utf-8", jb, strlen(jb));
            } else {
                const char *jb = "{\"ok\":true,\"v23_mode_off\":true,\"msg\":\"热试跑已传至内存，但当前尚未开启 v23 皮肤引擎；请先在上方勾选开启「v23 皮肤引擎」并软重启，或直接点「固化保存」自动开启\"}";
                send_resp(cfd, 200, "OK", "application/json; charset=utf-8", jb, strlen(jb));
            }
            return 0;
        }
        char dst_path[384], write_path[400];
        const char *app_root = get_app_root();
        char dir1[320], dir2[352];
        snprintf(dir1, sizeof(dir1), "%s/eso/bin/apps/cluster", app_root);
        snprintf(dir2, sizeof(dir2), "%s/themes_user", dir1);
        snprintf(dst_path, sizeof(dst_path), "%s/my_theme.js", dir2);
        int wn = snprintf(write_path, sizeof(write_path), "%s.new", dst_path);
        if (wn <= 0 || (size_t)wn >= sizeof(write_path)) {
            send_json(cfd, 500, 0, "皮肤路径过长");
            return 0;
        }
        /* 先在内存中完整接收全部皮肤内容（上限 128 KB），确认无截断/超时后再短暂挂载 /mnt/app 读写落盘 */
        uint8_t *theme_buf = (uint8_t *)malloc(clen);
        if (!theme_buf) {
            send_json(cfd, 500, 0, "内存不足，无法保存皮肤");
            return 0;
        }
        size_t pre = (got > hdr_len) ? (got - hdr_len) : 0;
        if (pre > clen) pre = clen;
        size_t received = 0;
        int recv_ok = 1;
        int io_errno = 0;
        if (pre > 0) {
            memcpy(theme_buf, req + hdr_len, pre);
            received = pre;
        }
        uint64_t th_deadline = diag_mono_ms() + 10000ULL;
        while (recv_ok && received < clen) {
            size_t want = clen - received;
            if (want > 8192u) want = 8192u;
            ssize_t r = recv_bounded(cfd, theme_buf + received, want, th_deadline);
            if (r <= 0) { recv_ok = 0; io_errno = errno; break; }
            received += (size_t)r;
        }
        if (!recv_ok || received != clen) {
            free(theme_buf);
            if (!g_dry_test) {
                fprintf(stderr, "[netd %lu] theme save truncated before mount: received=%lu/%lu errno=%d\n",
                        (unsigned long)time(NULL), (unsigned long)received, (unsigned long)clen, io_errno);
                fflush(stderr);
            }
            send_json(cfd, 400, 0, "上传不完整或超时，未触碰车机闪存，请重试");
            return 0;
        }

        mount_app_rw();
        mkdir(dir1, 0755);
        mkdir(dir2, 0755);
        int tfd = open(write_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (tfd < 0) {
            int oe = errno;
            mount_app_ro();
            free(theme_buf);
            if (!g_dry_test) {
                fprintf(stderr, "[netd %lu] theme save open failed: path=%s errno=%d\n",
                        (unsigned long)time(NULL), write_path, oe);
                fflush(stderr);
            }
            send_json(cfd, 500, 0, "无法写入皮肤文件");
            return 0;
        }
        size_t written = 0;
        int io_ok = 1;
        if (write_all_fd(tfd, theme_buf, clen, &io_errno) != 0) io_ok = 0;
        else written = clen;
        free(theme_buf);
        if (io_ok && written == clen) fsync(tfd);
        close(tfd);
        int commit_ok = 0;
        int commit_errno = 0;
        if (io_ok && written == clen) {
            if (rename(write_path, dst_path) == 0) {
                commit_ok = 1;
            } else {
                commit_errno = errno;
                unlink(write_path);
            }
        } else {
            unlink(write_path);
        }
        int auto_enabled_v23 = 0;
        if (commit_ok) {
            char v23_flag_path[384];
            get_v23_mode_path(v23_flag_path, sizeof(v23_flag_path));
            /* 固化保存皮肤且 v23_mode 尚未开启时，在同一次 /mnt/app 可写挂载窗口内顺手自动开启，防呆免漏勾 */
            if (!file_exists(v23_flag_path)) {
                int vfd = open(v23_flag_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                if (vfd >= 0) {
                    fsync(vfd);
                    close(vfd);
                    auto_enabled_v23 = 1;
                }
            }
            unlink(live_path);
            unlink(get_theme_live_seq_path());
            unlink("/tmp/v23_theme_loading");
            if (auto_enabled_v23) unlink("/tmp/v23_fallback_v22");
        }
        mount_app_ro();
        if (commit_ok && auto_enabled_v23 && !g_dry_test) {
            run_const_cmd("slay -f cl_render >/dev/null 2>&1");
        }
        if (!io_ok || written != clen) {
            if (!g_dry_test) {
                fprintf(stderr, "[netd %lu] theme save truncated: written=%lu/%lu errno=%d\n",
                        (unsigned long)time(NULL), (unsigned long)written, (unsigned long)clen, io_errno);
                fflush(stderr);
            }
            send_json(cfd, 400, 0, "皮肤上传中断");
        } else if (!commit_ok) {
            if (!g_dry_test) {
                fprintf(stderr, "[netd %lu] theme save rename failed: %s -> %s errno=%d\n",
                        (unsigned long)time(NULL), write_path, dst_path, commit_errno);
                fflush(stderr);
            }
            send_json(cfd, 500, 0, "替换皮肤文件失败");
        } else {
            nlog("theme save ok: bytes=%lu auto_v23=%d", (unsigned long)clen, auto_enabled_v23);
            if (auto_enabled_v23) {
                const char *jb = "{\"ok\":true,\"auto_enabled_v23\":true,\"msg\":\"皮肤已固化保存，并已自动开启 v23 皮肤引擎，点软重启即可生效\"}";
                send_resp(cfd, 200, "OK", "application/json; charset=utf-8", jb, strlen(jb));
            } else {
                const char *jb = "{\"ok\":true,\"auto_enabled_v23\":false,\"msg\":\"已固化保存 my_theme.js 到车机，约 1 秒自动热加载\"}";
                send_resp(cfd, 200, "OK", "application/json; charset=utf-8", jb, strlen(jb));
            }
        }
        return 0;
    }

    if (clen > 4096 || hdr_len + clen >= sizeof(req)) { g_conn_keepalive = 0; send_json(cfd, 413, 0, "请求过大"); return 0; }
    uint64_t body_deadline = diag_mono_ms() + 3000ULL;
    while (got < hdr_len + clen && got + 1 < sizeof(req)) {
        size_t rem_body = hdr_len + clen - got;
        size_t rem_buf = sizeof(req) - 1 - got;
        size_t want = rem_body < rem_buf ? rem_body : rem_buf;
        ssize_t r = recv_bounded(cfd, req + got, want, body_deadline);
        if (r <= 0) { g_conn_keepalive = 0; break; }
        got += (size_t)r;
    }
    if (got < hdr_len + clen) {
        g_conn_keepalive = 0;
        send_json(cfd, 400, 0, "请求体接收中断");
        return 0;
    }
    req[got] = '\0';
    const char *body = req + hdr_len;

    /* 统一入口控车内部反代（/api/car/ -> 127.0.0.1:6001）：已过 web.pin 鉴权，允许行车中供副驾/车主调空调座椅等，
     * 写操作在 handle_car_proxy 内强制校 X-Requested-With；其余系统/皮肤/OTA 路由保持严格行车只读锁。 */
    if (strncmp(target, "/api/car/", 9) == 0) {
        handle_car_proxy(cfd, method, target, query, req, hdr_end, body, clen);
        return g_conn_keepalive;
    }

    /* 外部导航免 SSH 注入接口（Discussion #35）：复用 web.pin + X-Requested-With，显式豁免 spd > 3 km/h 行车锁 */
    if (strcmp(target, "/api/nav/push") == 0) {
        if (strcmp(method, "POST") != 0) {
            send_json(cfd, 405, 0, "Method Not Allowed");
            return g_conn_keepalive;
        }
        handle_nav_push(cfd, req, hdr_end, body, clen);
        return g_conn_keepalive;
    }

    if (strcmp(method, "GET") == 0 || strcmp(method, "HEAD") == 0) {
        if (strcmp(target, "/api/status") == 0) handle_status(cfd, bcm2_ip);
        else if (strcmp(target, "/api/ota/plan") == 0) handle_ota_plan(cfd,req,hdr_end);
        else if (strcmp(target, "/api/live") == 0) handle_live(cfd);
        else if (strcmp(target, "/api/dl") == 0) { g_conn_keepalive = 0; handle_download(cfd, query); }
        else if (strcmp(target, "/api/diag") == 0) { g_conn_keepalive = 0; handle_diag_bundle(cfd, bcm2_ip); }
        else if (strcmp(target, "/api/theme/status") == 0) {
            char tbuf[4096];
            size_t tn = 0;
            int rc = read_theme_status_json(get_theme_status_path(), tbuf, sizeof(tbuf), &tn);
            if (rc == 1) {
                send_resp(cfd, 200, "OK", "application/json; charset=utf-8", tbuf, tn);
            } else if (rc == 0) {
                const char *defj = "{\"ok\":true,\"mode\":\"v22_classic\",\"theme_id\":\"default_classic\",\"theme_name\":\"v22.1 经典通道（未启用 v23）\",\"themes\":[]}";
                send_resp(cfd, 200, "OK", "application/json; charset=utf-8", defj, strlen(defj));
            } else {
                send_json(cfd, 503, 0, "仪表状态文件正在写入，请稍后重试");
            }
        } else send_json(cfd, 404, 0, "未找到路径");
        return g_conn_keepalive;
    }

    if (strcmp(method, "POST") == 0) {
        char xrw[64];
        header_get(req, hdr_end, "X-Requested-With", xrw, sizeof(xrw));
        if (strcmp(xrw, "touareg-webui") != 0) {
            send_json(cfd, 403, 0, "非法跨站请求（缺少安全头）");
            return g_conn_keepalive;
        }
        /* 分层安全门：
         *  - Tier 1（脱困开关：safe_mode / clear_safe_mode / temp_dev_on / temp_dev_off）：
         *    仅在明确行车（speed > 3 km/h）时拦截，避免安全模式/遥测缺失造成 403 自锁死；
         *  - Tier 2（高危维保：/api/ota/rollback 与 reboot_hu）：交由各自路由执行更严的零车速与停稳确认；
         *  - Tier 3（普通设置）：维持原 settings_locked() 拦截。 */
        int is_rescue_post = 0;
        int is_maint_post = 0;
        if (strcmp(target, "/api/ota/rollback") == 0) {
            is_maint_post = 1;
        } else if (strcmp(target, "/api/toggle") == 0) {
            char tname[32];
            form_get(body, "name", tname, sizeof(tname));
            if (strcmp(tname, "safe_mode") == 0) {
                is_rescue_post = 1;
            }
        } else if (strcmp(target, "/api/action") == 0) {
            char tact[32];
            form_get(body, "act", tact, sizeof(tact));
            if (strcmp(tact, "clear_safe_mode") == 0 ||
                strcmp(tact, "temp_dev_on") == 0 ||
                strcmp(tact, "temp_dev_off") == 0) {
                is_rescue_post = 1;
            } else if (strcmp(tact, "reboot_hu") == 0 ||
                       strcmp(tact, "reset_homekit") == 0) {
                is_maint_post = 1;
            }
        }
        if (is_rescue_post) {
            if (driving_lock_state() > 0) {
                send_json(cfd, 403, 0, "行驶中暂停修改安全与调试开关");
                return g_conn_keepalive;
            }
        } else if (!is_maint_post && settings_locked()) {
            send_json(cfd, 403, 0, "车速未知或行驶中，暂停修改车机设置");
            return g_conn_keepalive;
        }
        if (strcmp(target, "/api/dash") == 0) {
            int rc = save_dash_conf(body);
            if (rc == 0) send_json(cfd, 200, 1, "已保存 dash.conf 并刷新仪表");
            else if (rc == -2) send_json(cfd, 400, 0, "参数格式不合法");
            else if (rc == -3) send_json(cfd, 404, 0, "当前车机未安装途锐仪表信息框模块");
            else send_json(cfd, 500, 0, "写入 dash.conf 失败");
        } else if (strcmp(target, "/api/cl") == 0) {
            int rc = save_cl_conf(body);
            if (rc == 0) send_json(cfd, 200, 1, "已保存 cl.conf，请点「重连 CarPlay」生效");
            else if (rc == -3) send_json(cfd, 404, 0, "未检测到 cl.conf");
            else send_json(cfd, 500, 0, "写入 cl.conf 失败");
        } else if (strcmp(target, "/api/toggle") == 0) {
            char name[32], val[8];
            form_get(body, "name", name, sizeof(name));
            form_get(body, "val", val, sizeof(val));
            int is_popup = (strcmp(name, "no_online_main_user") == 0);
            int is_carlife_mirror = (strcmp(name, "carlife_mirror") == 0);
            int is_flash_ab = (strcmp(name, "v23_rate10") == 0 ||
                               strcmp(name, "v23_fps20") == 0);
            int is_assist = (strcmp(name, "auto_ss_off") == 0 ||
                             strcmp(name, "turn_360_on") == 0 ||
                             strcmp(name, "radar_360_on") == 0);
            if (!is_popup && !is_carlife_mirror && !is_flash_ab && !is_assist &&
                strcmp(name, "disable") != 0 &&
                strcmp(name, "audio_bap_off") != 0 &&
                strcmp(name, "siri_short") != 0 &&
                strcmp(name, "v23_mode") != 0 && strcmp(name, "v23_idle") != 0 &&
                strcmp(name, "dash_overlay") != 0 && strcmp(name, "dash_overlay_native") != 0 &&
                strcmp(name, "offroad_auto") != 0 &&
                strcmp(name, "keys_zoom") != 0 &&
                strcmp(name, "hide_offroad") != 0 &&
                strcmp(name, "safe_mode") != 0) {
                send_json(cfd, 400, 0, "不支持的开关");
                return g_conn_keepalive;
            }
            const char *base_dir = is_popup ? get_popup_filter_dir()
                                 : (is_carlife_mirror ? get_carlife_dir() : get_cluster_dir());
            const char *fname = is_carlife_mirror ? "mirror_on" : name;
            char path[384];
            int pn = snprintf(path, sizeof(path), "%s/%s", base_dir, fname);
            if (pn <= 0 || (size_t)pn >= sizeof(path)) {
                send_json(cfd, 500, 0, "开关路径过长");
                return g_conn_keepalive;
            }
            int want_on = (atoi(val) != 0);
            int is_v23_idle = (strcmp(name, "v23_idle") == 0);
            int is_dash_overlay = (strcmp(name, "dash_overlay") == 0);
            int is_dash_overlay_native = (strcmp(name, "dash_overlay_native") == 0);
            int is_offroad_auto = (strcmp(name, "offroad_auto") == 0);
            int is_safe_mode = (strcmp(name, "safe_mode") == 0);
            int was_safe_mode = is_safe_mode &&
                                (dir_file_exists(base_dir, "safe_mode") || file_exists(get_hmi_safe_mode_path()));
            int auto_enabled_v23 = 0;
            int auto_enabled_overlay = 0;
            mount_app_rw();
            int ok = 0;
            if (want_on) {
                (void)mkdir(base_dir, 0755);
                int tf = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                if (tf >= 0) { close(tf); ok = 1; }
                /* Issue #32 防呆：开启 v23_idle 但 v23_mode 尚未开启时，在同一可写窗口顺手联动开启 v23_mode */
                if (ok && is_v23_idle) {
                    char v23_path[384];
                    int vn = snprintf(v23_path, sizeof(v23_path), "%s/v23_mode", base_dir);
                    if (vn > 0 && (size_t)vn < sizeof(v23_path) && !file_exists(v23_path)) {
                        int vf = open(v23_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                        if (vf >= 0) {
                            close(vf);
                            auto_enabled_v23 = 1;
                        }
                    }
                }
                /* 开启 dash_overlay_native 但 dash_overlay 尚未开启时，同一可写窗口联动开启 dash_overlay */
                if (ok && is_dash_overlay_native) {
                    char ov_path[384];
                    int on = snprintf(ov_path, sizeof(ov_path), "%s/dash_overlay", base_dir);
                    if (on > 0 && (size_t)on < sizeof(ov_path) && !file_exists(ov_path)) {
                        int ofd = open(ov_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                        if (ofd >= 0) {
                            close(ofd);
                            auto_enabled_overlay = 1;
                        }
                    }
                }
            } else {
                ok = (unlink(path) == 0 || errno == ENOENT);
                /* v24.3.3 OTA 平滑迁移闭环：关闭 v23_idle 时顺手清除可能残留的旧版 gles60_mode，防止下次开机误迁回 */
                if (ok && is_v23_idle) {
                    char old_g60[384];
                    int gn = snprintf(old_g60, sizeof(old_g60), "%s/gles60_mode", base_dir);
                    if (gn > 0 && (size_t)gn < sizeof(old_g60)) unlink(old_g60);
                }
            }
            mount_app_ro();
            if (ok && (strcmp(name, "v23_mode") == 0 || auto_enabled_v23) && !g_dry_test) {
                unlink("/tmp/v23_fallback_v22");
                unlink("/tmp/v23_theme_loading");
                /* 仅在开启 v23_mode、联动开启或 CarPlay 投屏流活跃时立刻重启 cl_render；
                 * 无流待机皮肤态关闭 v23_mode 时交由 clusterd 0.5s 内优雅停进程并切回原车 33，避免误触发保险丝或黑屏 */
                int cp_live = 0;
                FILE *cfp = fopen("/tmp/cluster_cp_active", "r");
                if (cfp) { cp_live = (fgetc(cfp) == '1'); fclose(cfp); }
                if (want_on || auto_enabled_v23 || cp_live) {
                    run_const_cmd("slay -f cl_render >/dev/null 2>&1");
                }
            } else if (ok && is_v23_idle && want_on && !g_dry_test) {
                unlink("/tmp/v23_fallback_v22");
                unlink("/tmp/v23_theme_loading");
            } else if (ok && (is_dash_overlay || is_dash_overlay_native) && want_on && !g_dry_test) {
                unlink("/tmp/dash_overlay_fused");
            } else if (ok && is_carlife_mirror && !g_dry_test) {
                if (want_on) {
                    unlink("/tmp/carlife_mirror_off");
                    unlink("/tmp/carlife_mirror_fused");
                } else {
                    unlink("/tmp/carlife_mirror_on");
                }
            } else if (ok && is_offroad_auto && want_on && !g_dry_test) {
                unlink("/tmp/offroad_fused");
                unlink("/tmp/offroad_dismiss");
            } else if (ok && is_safe_mode) {
                if (want_on) {
                    if (!g_dry_test || getenv("NETD_SAFE_CLEARED_PATH") != NULL) {
                        unlink(get_safe_cleared_path());
                    }
                } else if (was_safe_mode) {
                    double spd;
                    read_dash_state(&spd, NULL);
                    if (spd < 0.0 && (!g_dry_test || getenv("NETD_SAFE_CLEARED_PATH") != NULL)) {
                        (void)write_tmp_file_inplace(get_safe_cleared_path(), "1\n", 2, 0644);
                    }
                }
            }
            if (ok && is_v23_idle) {
                const char *jb = want_on
                    ? (auto_enabled_v23
                        ? "{\"ok\":true,\"auto_enabled_v23\":true,\"msg\":\"开关已更新（已自动联动开启 v23 皮肤引擎，无 CarPlay 地图流时约 2 秒切入待机皮肤）\"}"
                        : "{\"ok\":true,\"auto_enabled_v23\":false,\"msg\":\"开关已更新（未连 CarPlay 或单屏盒子连接时约 2 秒自动切入待机皮肤）\"}")
                    : "{\"ok\":true,\"auto_enabled_v23\":false,\"msg\":\"开关已更新（无 CarPlay 地图流时约 1 秒退回原车地图或透明信息框）\"}";
                send_resp(cfd, 200, "OK", "application/json; charset=utf-8", jb, strlen(jb));
            } else if (ok && is_dash_overlay_native) {
                const char *jb = want_on
                    ? (auto_enabled_overlay
                        ? "{\"ok\":true,\"auto_enabled_dash_overlay\":true,\"msg\":\"开关已更新（已自动联动开启透明信息框；连 CarPlay 双击 OK 切原车地图将透明叠框，切换约有 1.5～2 秒延迟）\"}"
                        : "{\"ok\":true,\"auto_enabled_dash_overlay\":false,\"msg\":\"开关已更新（连 CarPlay 双击 OK 切原车地图将透明叠框，切换约有 1.5～2 秒延迟）\"}")
                    : "{\"ok\":true,\"auto_enabled_dash_overlay\":false,\"msg\":\"开关已更新（连 CarPlay 双击 OK 切原车地图恢复 0.3 秒极速纯原车地图）\"}";
                send_resp(cfd, 200, "OK", "application/json; charset=utf-8", jb, strlen(jb));
            } else if (ok && is_dash_overlay) {
                const char *msg = want_on
                    ? "开关已更新（未连 CarPlay 且未开待机皮肤时约 2 秒在原车地图上叠加左右信息框）"
                    : "开关已更新（未连 CarPlay 时约 1 秒恢复纯原车地图）";
                send_json(cfd, 200, 1, msg);
            } else if (ok && is_carlife_mirror) {
                const char *msg = want_on
                    ? "已开启有线 CarLife 仪表投屏（20 fps，约 1 秒生效；依赖 VWClusterNav_v6.jar，两侧使用原厂仪表信息，断连自动恢复透明框）"
                    : "已关闭有线 CarLife 仪表投屏（约 1 秒退回原厂仪表并自动恢复原透明信息框）";
                send_json(cfd, 200, 1, msg);
            } else if (ok && is_offroad_auto) {
                const char *msg = want_on
                    ? "开关已更新（旋钮切越野/雪地/沙地/砾石模式时自动展开全屏越野仪表；停车可点「立即预览越野仪表」体验）"
                    : "开关已更新（切越野驾驶模式时不再自动展开全屏越野仪表）";
                send_json(cfd, 200, 1, msg);
            } else {
                const char *ok_msg = is_flash_ab ? "开关已更新，请点「软重启车机」生效" :
                                     (is_popup ? "开关已更新（已装弹窗屏蔽模块约 5 秒内生效）" :
                                     (is_assist ? "开关已更新（下次冷启或约 5 秒内生效，无对应硬件自动跳过）" : "开关已更新"));
                send_json(cfd, ok ? 200 : 500, ok, ok ? ok_msg : "开关写入失败");
            }
        } else if (strcmp(target, "/api/theme/select") == 0) {
            static unsigned int s_theme_sel_seq = 0;
            char act[24], idx_s[16];
            form_get(body, "act", act, sizeof(act));
            form_get(body, "idx", idx_s, sizeof(idx_s));
            if (strcmp(act, "reset") == 0) {
                const char *live_env = getenv("NETD_THEME_LIVE_PATH");
                const char *live_path = (live_env && live_env[0]) ? live_env : "/tmp/theme_live.js";
                char saved_path[448];
                int sn = snprintf(saved_path, sizeof(saved_path), "%.380s/themes_user/my_theme.js", get_cluster_dir());
                unlink(live_path);
                unlink(get_theme_live_seq_path());
                unlink("/tmp/v23_theme_select");
                unlink("/tmp/v23_theme_loading");
                mount_app_rw();
                if (sn > 0 && (size_t)sn < sizeof(saved_path)) unlink(saved_path);
                mount_app_ro();
                nlog("theme reset ok: reverted to builtin");
                send_json(cfd, 200, 1, "已清除自定义皮肤，切回内置默认经典版");
            } else {
                int fd_sel = open("/tmp/v23_theme_select", O_WRONLY | O_CREAT | O_TRUNC, 0666);
                if (fd_sel >= 0) {
                    char sb[32];
                    int sl;
                    s_theme_sel_seq++;
                    if (strcmp(act, "next") == 0) {
                        sl = snprintf(sb, sizeof(sb), "next #%u\n", s_theme_sel_seq);
                    } else if (strcmp(act, "prev") == 0) {
                        sl = snprintf(sb, sizeof(sb), "prev #%u\n", s_theme_sel_seq);
                    } else {
                        sl = snprintf(sb, sizeof(sb), "%d #%u\n", atoi(idx_s), s_theme_sel_seq);
                    }
                    ssize_t wr = (sl > 0) ? write(fd_sel, sb, (size_t)sl) : -1;
                    close(fd_sel);
                    chmod("/tmp/v23_theme_select", 0666);
                    if (wr == (ssize_t)sl) send_json(cfd, 200, 1, "已发送皮肤切换指令");
                    else send_json(cfd, 500, 0, "写入切换指令失败");
                } else {
                    send_json(cfd, 500, 0, "写入切换指令失败");
                }
            }
        } else if (strcmp(target, "/api/ota/rollback") == 0) {
            g_conn_keepalive = 0;
            const char *app_root = get_app_root();
            if (!rollback_allowed(has_confirm_parked(req, hdr_end, body), app_root)) {
                send_json(cfd, 403, 0, "请确认停车，已装仪表时需等待实时车速恢复为零后再回滚");
                return 0;
            }
            char msg[256];
            mount_app_rw();
            int rc = ota_rollback_backup(app_root, msg, sizeof(msg));
            if (!rc) g_ota_restart_required=1;
            mount_app_ro();
            send_json(cfd, rc == 0 ? 200 : 400, rc == 0, msg);
            return 0;
        } else if (strcmp(target, "/api/action") == 0) {
            static unsigned int s_temp_dev_seq = 0;
            static unsigned int s_toggle_map_seq = 0;
            char act[32];
            form_get(body, "act", act, sizeof(act));
            if (strcmp(act, "toggle_map") == 0) {
                if (!g_dry_test || getenv("NETD_TOGGLE_PATH") != NULL) {
                    const char *tp = get_toggle_path();
                    s_toggle_map_seq++;
                    char tbuf[48];
                    int tl = snprintf(tbuf, sizeof(tbuf), "seq=%u ts=%ld\n", s_toggle_map_seq, (long)time(NULL));
                    int tf = open(tp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
                    if (tf >= 0) {
                        if (tl > 0 && write(tf, tbuf, (size_t)tl) < 0) {}
                        close(tf);
                        (void)chmod(tp, 0666);
                    }
                }
                send_json(cfd, 200, 1, "已触发仪表地图切换（CarPlay ↔ 原车）");
            } else if (strcmp(act, "temp_dev_on") == 0) {
                s_temp_dev_seq++;
                unlink(get_temp_dev_off_path());
                char sbuf[32];
                int sl = snprintf(sbuf, sizeof(sbuf), "seq=%u\n", s_temp_dev_seq);
                int tf = open(get_temp_dev_on_path(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
                if (tf >= 0) { if (sl > 0 && write(tf, sbuf, (size_t)sl) < 0) {} close(tf); }
                int rf = open(get_temp_dev_rem_path(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
                if (rf >= 0) { if (write(rf, "1800\n", 5) < 0) {} close(rf); }
                send_json(cfd, 200, 1, "已按需开启临时热点与 SSH（约 5 秒就绪，30 分钟后或重启车机自动关闭）");
            } else if (strcmp(act, "temp_dev_off") == 0) {
                unlink(get_temp_dev_on_path());
                unlink(get_temp_dev_rem_path());
                int tf = open(get_temp_dev_off_path(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
                if (tf >= 0) { if (write(tf, "1\n", 2) < 0) {} close(tf); }
                send_json(cfd, 200, 1, "已关闭临时热点与 SSH，无线 CarPlay 恢复零干扰模式");
            } else if (strcmp(act, "auto_bcm2_on") == 0) {
                if (count_wifi_networks() == 0) {
                    send_json(cfd, 400, 0, "请先在下方追加至少 1 个手机热点，再开启「开机自动连手机热点」");
                    return g_conn_keepalive;
                }
                const char *ap = get_auto_bcm2_path();
                mount_app_rw();
                int ok = 0;
                int tf = open(ap, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                if (tf >= 0) {
                    if (write(tf, "1\n", 2) == 2) ok = 1;
                    close(tf);
                }
                mount_app_ro();
                if (ok) {
                    unlink(get_temp_dev_off_path());
                    send_json(cfd, 200, 1, "已开启「开机自动连手机热点」（约 5 秒生效，插 SIM 卡不受影响，下次开机自动连入）");
                } else {
                    send_json(cfd, 500, 0, "写入开机自动连热点开关失败");
                }
            } else if (strcmp(act, "auto_bcm2_off") == 0) {
                const char *ap = get_auto_bcm2_path();
                mount_app_rw();
                int ok = (unlink(ap) == 0 || errno == ENOENT);
                mount_app_ro();
                if (ok) {
                    unlink(get_temp_dev_on_path());
                    unlink(get_temp_dev_rem_path());
                    int tf = open(get_temp_dev_off_path(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
                    if (tf >= 0) { if (write(tf, "1\n", 2) < 0) {} close(tf); }
                    send_json(cfd, 200, 1, "已关闭「开机自动连手机热点」，已恢复日常零干扰 CarPlay 模式");
                } else {
                    send_json(cfd, 500, 0, "关闭开机自动连热点开关失败");
                }
            } else if (strcmp(act, "offroad_preview_on") == 0) {
                if (!g_dry_test || getenv("NETD_OFFROAD_FORCE_PATH") != NULL) {
                    if (!g_dry_test) {
                        unlink("/tmp/offroad_fused");
                        unlink("/tmp/offroad_dismiss");
                    }
                    (void)write_tmp_file_inplace(get_offroad_force_path(), "1\n", 2, 0666);
                }
                send_json(cfd, 200, 1, "已开启全屏越野仪表预览（约 1 秒显示；再次点击或方向盘双击 OK 退出）");
            } else if (strcmp(act, "offroad_preview_off") == 0) {
                if (!g_dry_test || getenv("NETD_OFFROAD_FORCE_PATH") != NULL) {
                    unlink(get_offroad_force_path());
                }
                send_json(cfd, 200, 1, "已退出全屏越野仪表预览");
            } else if (strcmp(act, "restart_render") == 0) {
                if (!g_dry_test) {
                    unlink("/tmp/cl_render_fused");
                    unlink("/tmp/dash_overlay_fused");
                    unlink("/tmp/offroad_fused");
                    unlink("/tmp/v23_fallback_v22");
                    unlink("/tmp/v23_theme_loading");
                    run_const_cmd("slay -f cl_render >/dev/null 2>&1");
                }
                send_json(cfd, 200, 1, "已刷新仪表渲染进程");
            } else if (strcmp(act, "restart_carplay") == 0) {
                if (!g_dry_test) run_const_cmd("slay -f dio_manager >/dev/null 2>&1");
                send_json(cfd, 200, 1, "已重启 CarPlay 进程，几秒后自动重连");
            } else if (strcmp(act, "clear_safe_mode") == 0) {
                int was_safe = dir_file_exists(get_cluster_dir(), "safe_mode") ||
                               file_exists(get_hmi_safe_mode_path());
                char sm_path[384];
                int sm_n = snprintf(sm_path, sizeof(sm_path), "%s/safe_mode", get_cluster_dir());
                if (!g_dry_test || getenv("NETD_HMI_SAFE_MODE_PATH") != NULL) {
                    unlink(get_hmi_safe_mode_path());
                }
                if (!g_dry_test) {
                    unlink("/tmp/vw_dio_safe_mode");
                    unlink("/tmp/vw_cluster_safe_mode");
                    unlink("/tmp/cl_render_fused");
                    unlink("/tmp/dash_overlay_fused");
                    unlink("/tmp/offroad_fused");
                    unlink("/tmp/v23_fallback_v22");
                    unlink("/tmp/v23_theme_loading");
                    mount_app_rw();
                    if (sm_n > 0 && (size_t)sm_n < sizeof(sm_path)) unlink(sm_path);
                    run_const_cmd("PATH=/mnt/app/armle/bin:$PATH; [ -d " CLUSTER_DIR " ] && ls /mnt/crashlogs/java/* 2>/dev/null | awk 'END{print NR+0}' > " CLUSTER_DIR "/j9_base_crashes");
                    run_const_cmd("PATH=/mnt/app/armle/bin:$PATH; [ -d " CLUSTER_DIR " ] && ls /mnt/crashlogs/core/dio_manager*.core.gz 2>/dev/null | awk 'END{print NR+0}' > " CLUSTER_DIR "/dio_base_cores");
                    run_const_cmd("PATH=/mnt/app/armle/bin:$PATH; [ -d " CLUSTER_DIR " ] && ls /mnt/crashlogs/core/cl_render*.core.gz /mnt/crashlogs/core/clusterd*.core.gz 2>/dev/null | awk 'END{print NR+0}' > " CLUSTER_DIR "/render_base_cores");
                    run_const_cmd("PATH=/mnt/app/armle/bin:$PATH; [ -d " WIFI_DIR " ] && ls /mnt/crashlogs/core/io-pkt-v6-hc*.core.gz 2>/dev/null | awk 'END{print NR+0}' > " WIFI_DIR "/iopkt_base_cores");
                    mount_app_ro();
                } else {
                    if (sm_n > 0 && (size_t)sm_n < sizeof(sm_path)) unlink(sm_path);
                }
                if (was_safe) {
                    double spd;
                    read_dash_state(&spd, NULL);
                    if (spd < 0.0 && (!g_dry_test || getenv("NETD_SAFE_CLEARED_PATH") != NULL)) {
                        (void)write_tmp_file_inplace(get_safe_cleared_path(), "1\n", 2, 0644);
                    }
                }
                send_json(cfd, 200, 1, "已清除安全模式锁并刷新崩溃基线，建议重启车机生效");
            } else if (strcmp(act, "reset_bc2") == 0) {
                char cfm[16];
                form_get(body, "confirm", cfm, sizeof(cfm));
                if (strcmp(cfm, "1") != 0) {
                    send_json(cfd, 400, 0, "请确认后再清零原车累计（BC2）");
                    return g_conn_keepalive;
                }
                const char *req_p = get_bc2_reset_req_path();
                const char *res_p = get_bc2_reset_res_path();
                int use_real_handshake = !g_dry_test ||
                    getenv("NETD_BC2_RESET_REQ_PATH") != NULL ||
                    getenv("NETD_BC2_RESET_RES_PATH") != NULL;
                if (!use_real_handshake) {
                    send_json(cfd, 200, 1, "已模拟发送原车累计（BC2）清零指令");
                    return g_conn_keepalive;
                }
                char tok[32], req_line[48];
                snprintf(tok, sizeof(tok), "%llu", (unsigned long long)diag_mono_ms());
                int rl = snprintf(req_line, sizeof(req_line), "%s\n", tok);
                if (rl <= 0 || (size_t)rl >= sizeof(req_line)) {
                    send_json(cfd, 500, 0, "构造清零指令失败");
                    return g_conn_keepalive;
                }
                unlink(res_p);
                if (write_tmp_file_inplace(req_p, req_line, (size_t)rl, 0666) != 0) {
                    nlog("reset_bc2: write %s failed errno=%d", req_p, errno);
                    send_json(cfd, 500, 0, "写入清零触发请求失败");
                    return g_conn_keepalive;
                }
                (void)chmod(req_p, 0666);
                unsigned long wait_ms = 2500UL;
                const char *t_env = getenv("NETD_BC2_RESET_TIMEOUT_MS");
                if (t_env && t_env[0]) {
                    unsigned long tv = strtoul(t_env, NULL, 10);
                    if (tv >= 50UL && tv <= 10000UL) wait_ms = tv;
                }
                size_t tok_len = strlen(tok);
                int got_res = 0, res_ok = 0;
                char res_msg[256];
                res_msg[0] = '\0';
                for (unsigned long waited = 0; waited < wait_ms; waited += 50UL) {
                    FILE *rf = fopen(res_p, "r");
                    if (rf) {
                        char rbuf[320];
                        size_t rn = fread(rbuf, 1, sizeof(rbuf) - 1, rf);
                        fclose(rf);
                        rbuf[rn] = '\0';
                        char *nl = strchr(rbuf, '\n');
                        if (nl && strncmp(rbuf, tok, tok_len) == 0 && rbuf[tok_len] == '|') {
                            *nl = '\0';
                            const char *p = rbuf + tok_len + 1;
                            res_ok = (p[0] == '1' && p[1] == '|') ? 1 : 0;
                            const char *mstart = (p[0] && p[1] == '|') ? (p + 2) : p;
                            snprintf(res_msg, sizeof(res_msg), "%s", mstart);
                            got_res = 1;
                            unlink(res_p);
                            break;
                        }
                    }
                    usleep(50000);
                }
                if (!got_res) {
                    unlink(req_p);
                    nlog("reset_bc2: timeout after %lums (tok=%s)", wait_ms, tok);
                    send_json(cfd, 503, 0, "仪表插件未响应清零指令（请确认已安装仪表模块且车机开机超过 10 秒）");
                } else {
                    nlog("reset_bc2: ok=%d tok=%s msg=%s", res_ok, tok, res_msg);
                    send_json(cfd, res_ok ? 200 : 500, res_ok, res_msg[0] ? res_msg : (res_ok ? "已发送原车累计（BC2）清零指令" : "原车累计（BC2）清零失败"));
                }
            } else if (strcmp(act, "reset_homekit") == 0) {
                char cfm[16];
                form_get(body, "confirm", cfm, sizeof(cfm));
                if (strcmp(cfm, "1") != 0) {
                    send_json(cfd, 400, 0, "请确认后再重置 Apple「家庭」配对");
                    return g_conn_keepalive;
                }
                if (!maintenance_allowed(has_confirm_parked(req, hdr_end, body))) {
                    send_json(cfd, 403, 0, "请挂 P 挡停稳，等待实时车速恢复为零后再重置 Apple「家庭」配对");
                    return g_conn_keepalive;
                }
                const char *hk_state = get_homekit_state_path();
                char hk_bin[384], vc_jar[384], hk_tmp[320];
                snprintf(hk_bin, sizeof(hk_bin), "%s/eso/bin/vw_homekit", get_app_root());
                snprintf(vc_jar, sizeof(vc_jar), "%s/eso/hmi/lsd/jars/VWVoiceClimate.jar", get_app_root());
                int existed = file_exists(hk_state) ? 1 : 0;
                if (!existed && !file_exists(hk_bin) && !file_exists(vc_jar)) {
                    send_json(cfd, 404, 0, "当前车机未安装 Apple「家庭」控车模块，且未检测到配对状态文件");
                    return g_conn_keepalive;
                }
                int tn = snprintf(hk_tmp, sizeof(hk_tmp), "%s.tmp", hk_state);
                if (tn <= 0 || (size_t)tn >= sizeof(hk_tmp)) {
                    send_json(cfd, 500, 0, "配对状态路径过长");
                    return g_conn_keepalive;
                }
                if (!g_dry_test) {
                    /* 先给 vw_homekit 发 SIGTERM（配合 !g_stop 守卫阻止退出前重写 state.dat），
                     * 留 250ms 退出窗口后再删文件；VWVoiceClimate 守护线程会在约 5 秒后自动拉起重建全新未配对身份。 */
                    run_const_cmd("slay -f vw_homekit >/dev/null 2>&1");
                    usleep(250000);
                    run_const_cmd("mount -uw /mnt/persist_new >/dev/null 2>&1");
                }
                int rc1 = unlink(hk_state);
                int err1 = (rc1 != 0) ? errno : 0;
                int rc2 = unlink(hk_tmp);
                int err2 = (rc2 != 0) ? errno : 0;
                if ((rc1 != 0 && err1 != ENOENT) || (rc2 != 0 && err2 != ENOENT)) {
                    nlog("reset_homekit: unlink failed state=%s err1=%d err2=%d", hk_state, err1, err2);
                    send_json(cfd, 500, 0, "清除配对状态文件失败，请确认已停稳后重试或软重启车机");
                    return g_conn_keepalive;
                }
                if (!g_dry_test) sync();
                nlog("reset_homekit: cleared %s (existed=%d)", hk_state, existed);
                send_json(cfd, 200, 1, "已重置 Apple「家庭」配对状态（约 5～10 秒自动重建身份）。请先在 iPhone「家庭」移除旧 TouaregAC，再用配对码 202-61-129 重新添加；若仍搜不到请点「软重启车机」");
            } else if (strcmp(act, "reboot_hu") == 0) {
                if (ota_pending(get_app_root())) {
                    send_json(cfd, 403, 0, "上次更新未完成，请先在停车后回滚恢复");
                    return g_conn_keepalive;
                }
                if (!reboot_allowed(has_confirm_parked(req, hdr_end, body), g_ota_restart_required)) {
                    send_json(cfd, 403, 0, "请确认停车，已装仪表时需等待实时车速恢复为零后再软重启车机");
                    return g_conn_keepalive;
                }
                g_conn_keepalive = 0;
                send_json(cfd, 200, 1, "正在软重启车机...");
                if (!g_dry_test) {
                    sync();
                    int ofd = open("/dev/ooc/system", O_WRONLY);
                    if (ofd >= 0) { if (write(ofd, "gem-reset\n", 10) < 0) {} close(ofd); }
                }
                return 0;
            } else send_json(cfd, 400, 0, "未知操作");
        } else if (strcmp(target, "/api/carlife") == 0) {
            char crop[32];
            form_get(body, "mirror_crop", crop, sizeof(crop));
            if (!valid_carlife_crop(crop)) {
                send_json(cfd, 400, 0, "不支持的 CarLife 投屏尺寸档位");
                return g_conn_keepalive;
            }
            const char *cdir = get_carlife_dir();
            char cpath[384];
            int cn = snprintf(cpath, sizeof(cpath), "%s/mirror_crop", cdir);
            if (cn <= 0 || (size_t)cn >= sizeof(cpath)) {
                send_json(cfd, 500, 0, "配置路径过长");
                return g_conn_keepalive;
            }
            char line[40];
            int ln = snprintf(line, sizeof(line), "%s\n", crop);
            mount_app_rw();
            (void)mkdir(cdir, 0755);
            int ok = (ln > 0 && (size_t)ln < sizeof(line) &&
                      ota_write_atomic(cpath, line, (size_t)ln, 0644) == 0);
            mount_app_ro();
            if (ok && !g_dry_test) unlink("/tmp/carlife_mirror_crop");
            send_json(cfd, ok ? 200 : 500, ok,
                      ok ? "已保存 CarLife 仪表投屏尺寸（约 1 秒热切生效，永久保留）" : "写入 mirror_crop 失败");
        } else if (strcmp(target, "/api/wifi") == 0) {
            int rc = append_wifi_conf(body);
            if (rc == 0) send_json(cfd, 200, 1, "热点已追加并备份原配置，点击上方「临时开启热点 / SSH」即可连入");
            else if (rc == -2) send_json(cfd, 400, 0, "热点名或密码格式不合法（密码需 8~63 位可见 ASCII 且不含引号）");
            else send_json(cfd, 500, 0, "写入 wpa.conf 失败");
        } else send_json(cfd, 404, 0, "未知接口");
        return g_conn_keepalive;
    }
    send_json(cfd, 405, 0, "Method Not Allowed");
    return g_conn_keepalive;
}

#ifdef TOUAREG_NETD_NO_MAIN
static void handle_http_client(int cfd, uint32_t bcm2_ip, uint32_t peer_ip) {
    (void)handle_http_one_req(cfd, bcm2_ip, peer_ip, 0);
}
#endif

/* ==================== Zero-Kill wpa_supplicant ctrl_interface 注入引擎 ====================
 * 实车 P2497 日志证实：开启中控 WLAN 后，原厂 /eso/bin/apps/connectionmanager 会在 bcm2 上托管一个空配置
 * wpa_supplicant-2.5-wapi；若强行 kill 该进程，connectionmanager 会在 1 秒内触发 devnp-qwdi 驱动重载，
 * 既顶断 bcm0 无线 CarPlay，又瞬间抽掉新进程底层句柄导致连上热点后还未拉 DHCP 即退出。
 * 此处通过原厂 wpa_supplicant 自带的 /var/run/wpa_supplicant/bcm2 控制套接字（AF_UNIX DGRAM，
 * 客户端套接字固定建在 /var/run 绝不碰 QNX /dev/shmem /tmp）直接动态下发 ADD_NETWORK / SET_NETWORK /
 * ENABLE_NETWORK / RECONNECT / STATUS，关闭时仅 REMOVE_NETWORK + DISCONNECT，零杀进程、零断 CarPlay。
 */
typedef struct {
    char ssid[260];
    char psk[140];
    char key_mgmt[32];
    int  scan_ssid;
} wpa_net_cfg_t;

static int wpa_val_safe(const char *s) {
    if (!s || !s[0]) return 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p < 0x20 || *p == 0x7f) return 0;
    }
    return 1;
}

static int parse_wpa_conf_file(const char *path, wpa_net_cfg_t *nets, int max_nets) {
    if (!path || !nets || max_nets <= 0) return 0;
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    char line[512];
    int in_blk = 0, cnt = 0;
    wpa_net_cfg_t cur;
    memset(&cur, 0, sizeof(cur));
    while (fgets(line, sizeof(line), fp)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        char *end = p + strlen(p);
        while (end > p && (end[-1] == '\r' || end[-1] == '\n' || end[-1] == ' ' || end[-1] == '\t')) *--end = '\0';
        if (!*p || *p == '#') continue;
        if (!in_blk) {
            if (strncmp(p, "network", 7) == 0 && strchr(p, '{') != NULL) {
                memset(&cur, 0, sizeof(cur));
                cur.scan_ssid = 1;
                in_blk = 1;
            }
            continue;
        }
        if (*p == '}') {
            if (cur.ssid[0] && wpa_val_safe(cur.ssid) &&
                (!cur.psk[0] || wpa_val_safe(cur.psk)) && cnt < max_nets) {
                if (!cur.key_mgmt[0]) {
                    snprintf(cur.key_mgmt, sizeof(cur.key_mgmt), "%s", cur.psk[0] ? "WPA-PSK" : "NONE");
                }
                if (wpa_val_safe(cur.key_mgmt)) {
                    nets[cnt++] = cur;
                }
            }
            in_blk = 0;
            continue;
        }
        char *eq = strchr(p, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = p, *v = eq + 1;
        char *ke = eq - 1;
        while (ke >= k && (*ke == ' ' || *ke == '\t')) *ke-- = '\0';
        while (*v == ' ' || *v == '\t') v++;
        if (strcmp(k, "ssid") == 0) snprintf(cur.ssid, sizeof(cur.ssid), "%s", v);
        else if (strcmp(k, "psk") == 0) snprintf(cur.psk, sizeof(cur.psk), "%s", v);
        else if (strcmp(k, "key_mgmt") == 0) snprintf(cur.key_mgmt, sizeof(cur.key_mgmt), "%s", v);
        else if (strcmp(k, "scan_ssid") == 0) cur.scan_ssid = atoi(v) ? 1 : 0;
    }
    fclose(fp);
    return cnt;
}

static int wpa_ctrl_cmd_path(const char *srv_path, const char *cli_dir,
                             const char *cmd, char *reply, size_t rsz) {
    static unsigned int s_ctrl_seq = 0;
    if (reply && rsz > 0) reply[0] = '\0';
    if (!srv_path || !srv_path[0] || !cli_dir || !cli_dir[0] || !cmd || !cmd[0]) return -1;
    struct stat st;
    if (stat(srv_path, &st) != 0) return -1;

    struct sockaddr_un local_addr, dst_addr;
    if (strlen(srv_path) >= sizeof(dst_addr.sun_path)) return -1;
    char cli_path[104];
    s_ctrl_seq++;
    int cn = snprintf(cli_path, sizeof(cli_path), "%s/wpa_ctrl_netd_%d_%u", cli_dir, (int)getpid(), s_ctrl_seq);
    if (cn <= 0 || (size_t)cn >= sizeof(cli_path) || (size_t)cn >= sizeof(local_addr.sun_path)) return -1;

    int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (fd < 0) return -1;

    memset(&local_addr, 0, sizeof(local_addr));
    local_addr.sun_family = AF_UNIX;
    strncpy(local_addr.sun_path, cli_path, sizeof(local_addr.sun_path) - 1);
    unlink(cli_path);
    if (bind(fd, (struct sockaddr *)&local_addr, (socklen_t)sizeof(local_addr)) != 0) {
        close(fd);
        return -1;
    }
    (void)chmod(cli_path, 0666);

    memset(&dst_addr, 0, sizeof(dst_addr));
    dst_addr.sun_family = AF_UNIX;
    strncpy(dst_addr.sun_path, srv_path, sizeof(dst_addr.sun_path) - 1);

    size_t clen = strlen(cmd);
    int rc = -1;
    if (sendto(fd, cmd, clen, 0, (struct sockaddr *)&dst_addr, (socklen_t)sizeof(dst_addr)) == (ssize_t)clen) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        if (poll(&pfd, 1, 500) > 0 && (pfd.revents & POLLIN)) {
            char small_tmp[256];
            char *dst = (reply && rsz > 1) ? reply : small_tmp;
            size_t dcap = (reply && rsz > 1) ? (rsz - 1) : (sizeof(small_tmp) - 1);
            ssize_t rn = recv(fd, dst, dcap, 0);
            if (rn > 0) {
                dst[rn] = '\0';
                rc = 0;
            }
        }
    }
    close(fd);
    unlink(cli_path);
    return rc;
}

static int wpa_hex_nibble(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* 将 wpa.conf 中的 ssid 值（"ASCII" 或未加引号的十六进制串）解码为原始字节，绝不打印到日志 */
static size_t wpa_decode_conf_ssid(const char *val, uint8_t *out, size_t cap) {
    if (!val || !val[0] || !out || cap == 0) return 0;
    size_t len = strlen(val);
    size_t n = 0;
    if (len >= 2 && val[0] == '"' && val[len - 1] == '"') {
        for (size_t i = 1; i + 1 < len && n < cap; i++) {
            if (val[i] == '\\' && i + 2 < len) {
                char e = val[i + 1];
                if (e == 'x' && i + 4 < len) {
                    int hi = wpa_hex_nibble((unsigned char)val[i + 2]);
                    int lo = wpa_hex_nibble((unsigned char)val[i + 3]);
                    if (hi >= 0 && lo >= 0) {
                        out[n++] = (uint8_t)((hi << 4) | lo);
                        i += 3;
                        continue;
                    }
                }
                if (e == '"' || e == '\\') { out[n++] = (uint8_t)e; i++; continue; }
            }
            out[n++] = (uint8_t)val[i];
        }
        return n;
    }
    if ((len & 1u) == 0u && len > 0) {
        size_t i;
        for (i = 0; i < len; i += 2) {
            int hi = wpa_hex_nibble((unsigned char)val[i]);
            int lo = wpa_hex_nibble((unsigned char)val[i + 1]);
            if (hi < 0 || lo < 0) return 0;
            if (n < cap) out[n++] = (uint8_t)((hi << 4) | lo);
        }
        return n;
    }
    return 0;
}

static void wpa_trim_reply_token(const char *rep, char *out, size_t osz) {
    if (!out || osz == 0) return;
    out[0] = '\0';
    if (!rep) return;
    while (*rep == ' ' || *rep == '\t' || *rep == '\r' || *rep == '\n') rep++;
    size_t n = 0;
    while (rep[n] && rep[n] != '\r' && rep[n] != '\n' && n + 1 < osz) {
        out[n] = rep[n];
        n++;
    }
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\t')) n--;
    out[n] = '\0';
}

static void write_tmp_text_inplace(const char *path, const char *txt) {
    if (!path || !txt) return;
    (void)write_tmp_file_inplace(path, txt, strlen(txt), 0644);
}

static void wpa_ctrl_cleanup(const char *srv_path, const char *cli_dir, const char *ids_path, const char *state_path) {
    int had_any = (g_ctrl_injected_cnt > 0);
    if (srv_path && srv_path[0]) {
        for (int i = 0; i < g_ctrl_injected_cnt; i++) {
            char cmd[64], rep[64];
            snprintf(cmd, sizeof(cmd), "DISABLE_NETWORK %d", g_ctrl_ids[i]);
            (void)wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep));
            snprintf(cmd, sizeof(cmd), "REMOVE_NETWORK %d", g_ctrl_ids[i]);
            (void)wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep));
        }
        /* 若 touareg_netd 曾重启过，补清持久记录在 /tmp 的注入网络 ID */
        if (!had_any && ids_path && ids_path[0]) {
            FILE *fp = fopen(ids_path, "r");
            if (fp) {
                char buf[128];
                while (fgets(buf, sizeof(buf), fp)) {
                    if (buf[0] >= '0' && buf[0] <= '9') {
                        int nid = atoi(buf);
                        char cmd[64], rep[64];
                        snprintf(cmd, sizeof(cmd), "DISABLE_NETWORK %d", nid);
                        (void)wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep));
                        snprintf(cmd, sizeof(cmd), "REMOVE_NETWORK %d", nid);
                        (void)wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep));
                        had_any = 1;
                    }
                }
                fclose(fp);
            }
        }
        if (had_any) {
            char rep[64];
            (void)wpa_ctrl_cmd_path(srv_path, cli_dir, "DISCONNECT", rep, sizeof(rep));
        }
        /* 无损还原原厂 wpa_supplicant 初始 ap_scan / filter_ssids / freq_list */
        if (g_ctrl_orig_ap_scan >= 0 && g_ctrl_orig_ap_scan != 1) {
            char cmd[32], rep[64];
            snprintf(cmd, sizeof(cmd), "AP_SCAN %d", g_ctrl_orig_ap_scan);
            (void)wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep));
        }
        if (g_ctrl_orig_filter_ssids == 1) {
            char rep[64];
            (void)wpa_ctrl_cmd_path(srv_path, cli_dir, "SET filter_ssids 1", rep, sizeof(rep));
        }
        if (g_ctrl_orig_freq_list[0]) {
            char cmd[160], rep[64];
            snprintf(cmd, sizeof(cmd), "SET freq_list %s", g_ctrl_orig_freq_list);
            (void)wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep));
        }
    }
    g_ctrl_injected_cnt = 0;
    g_ctrl_connected = 0;
    g_ctrl_orig_ap_scan = -1;
    g_ctrl_orig_filter_ssids = -1;
    g_ctrl_orig_freq_list[0] = '\0';
    if (ids_path && ids_path[0]) unlink(ids_path);
    if (state_path && state_path[0]) unlink(state_path);
}

static int wpa_ctrl_inject_from_file(const char *srv_path, const char *cli_dir,
                                     const char *wpa_conf_path, const char *ids_path) {
    char rep[256];
    if (wpa_ctrl_cmd_path(srv_path, cli_dir, "PING", rep, sizeof(rep)) != 0 ||
        strncmp(rep, "PONG", 4) != 0) {
        return -1;
    }
    wpa_net_cfg_t nets[WPA_MAX_NETS];
    int n = parse_wpa_conf_file(wpa_conf_path, nets, WPA_MAX_NETS);
    if (n <= 0) return 0;

    int saved_orig_ap_scan = g_ctrl_orig_ap_scan;
    int saved_orig_fssid = g_ctrl_orig_filter_ssids;
    char saved_orig_flist[128];
    snprintf(saved_orig_flist, sizeof(saved_orig_flist), "%s", g_ctrl_orig_freq_list);
    g_ctrl_orig_ap_scan = -1;
    g_ctrl_orig_filter_ssids = -1;
    g_ctrl_orig_freq_list[0] = '\0';
    if (g_ctrl_injected_cnt > 0 || (ids_path && ids_path[0] && file_exists(ids_path))) {
        wpa_ctrl_cleanup(srv_path, cli_dir, ids_path, NULL);
    }
    g_ctrl_orig_ap_scan = saved_orig_ap_scan;
    g_ctrl_orig_filter_ssids = saved_orig_fssid;
    snprintf(g_ctrl_orig_freq_list, sizeof(g_ctrl_orig_freq_list), "%s", saved_orig_flist);

    /* 安全记录并临时解除原厂 ap_scan / filter_ssids / freq_list 限制（清理时无损还原） */
    char tok[64];
    if (wpa_ctrl_cmd_path(srv_path, cli_dir, "GET ap_scan", rep, sizeof(rep)) == 0) {
        wpa_trim_reply_token(rep, tok, sizeof(tok));
        if (g_ctrl_orig_ap_scan < 0 &&
            (strcmp(tok, "0") == 0 || strcmp(tok, "1") == 0 || strcmp(tok, "2") == 0)) {
            g_ctrl_orig_ap_scan = tok[0] - '0';
        }
    }
    if (wpa_ctrl_cmd_path(srv_path, cli_dir, "GET filter_ssids", rep, sizeof(rep)) == 0) {
        wpa_trim_reply_token(rep, tok, sizeof(tok));
        if (strcmp(tok, "1") == 0) {
            if (g_ctrl_orig_filter_ssids < 0) g_ctrl_orig_filter_ssids = 1;
            (void)wpa_ctrl_cmd_path(srv_path, cli_dir, "SET filter_ssids 0", rep, sizeof(rep));
        }
    }
    if (wpa_ctrl_cmd_path(srv_path, cli_dir, "GET freq_list", rep, sizeof(rep)) == 0) {
        wpa_trim_reply_token(rep, tok, sizeof(tok));
        if (tok[0] >= '0' && tok[0] <= '9') {
            if (!g_ctrl_orig_freq_list[0]) {
                snprintf(g_ctrl_orig_freq_list, sizeof(g_ctrl_orig_freq_list), "%s", tok);
            }
            (void)wpa_ctrl_cmd_path(srv_path, cli_dir, "SET freq_list ", rep, sizeof(rep));
        }
    }
    (void)wpa_ctrl_cmd_path(srv_path, cli_dir, "AP_SCAN 1", rep, sizeof(rep));

    int added = 0;
    char id_log[160];
    size_t il = 0;
    id_log[0] = '\0';

    for (int i = 0; i < n && added < WPA_MAX_NETS; i++) {
        if (wpa_ctrl_cmd_path(srv_path, cli_dir, "ADD_NETWORK", rep, sizeof(rep)) != 0 ||
            rep[0] < '0' || rep[0] > '9') {
            continue;
        }
        int nid = atoi(rep);
        char cmd[512];
        int ok = 1;

        uint8_t want_ssid[32];
        size_t want_len = wpa_decode_conf_ssid(nets[i].ssid, want_ssid, sizeof(want_ssid));

        snprintf(cmd, sizeof(cmd), "SET_NETWORK %d ssid %s", nid, nets[i].ssid);
        if (wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep)) != 0 || strncmp(rep, "OK", 2) != 0) ok = 0;

        /* 核验 GET_NETWORK ssid，防止 wpa_supplicant-2.5-wapi 把十六进制 SSID 当成纯字面量 */
        if (ok && want_len > 0) {
            snprintf(cmd, sizeof(cmd), "GET_NETWORK %d ssid", nid);
            if (wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep)) == 0 && strncmp(rep, "FAIL", 4) != 0) {
                char got_tok[256];
                wpa_trim_reply_token(rep, got_tok, sizeof(got_tok));
                uint8_t got_ssid[32];
                size_t got_len = wpa_decode_conf_ssid(got_tok, got_ssid, sizeof(got_ssid));
                if (!(got_len == want_len && memcmp(got_ssid, want_ssid, want_len) == 0)) {
                    int ascii_safe = 1;
                    for (size_t k = 0; k < want_len; k++) {
                        if (want_ssid[k] < 0x20 || want_ssid[k] >= 0x7f || want_ssid[k] == '"' || want_ssid[k] == '\\') {
                            ascii_safe = 0;
                            break;
                        }
                    }
                    if (ascii_safe) {
                        snprintf(cmd, sizeof(cmd), "SET_NETWORK %d ssid \"%.*s\"", nid, (int)want_len, (const char *)want_ssid);
                        (void)wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep));
                    }
                }
            }
        }

        if (ok) {
            snprintf(cmd, sizeof(cmd), "SET_NETWORK %d scan_ssid %d", nid, nets[i].scan_ssid ? 1 : 0);
            (void)wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep));
            snprintf(cmd, sizeof(cmd), "SET_NETWORK %d key_mgmt %s", nid, nets[i].key_mgmt);
            if (wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep)) != 0 || strncmp(rep, "OK", 2) != 0) ok = 0;
        }
        if (ok && nets[i].psk[0]) {
            snprintf(cmd, sizeof(cmd), "SET_NETWORK %d psk %s", nid, nets[i].psk);
            if (wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep)) != 0 || strncmp(rep, "OK", 2) != 0) ok = 0;
            if (ok) {
                snprintf(cmd, sizeof(cmd), "SET_NETWORK %d proto RSN WPA", nid);
                (void)wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep));
                snprintf(cmd, sizeof(cmd), "SET_NETWORK %d pairwise CCMP TKIP", nid);
                (void)wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep));
                snprintf(cmd, sizeof(cmd), "SET_NETWORK %d group CCMP TKIP", nid);
                (void)wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep));
                snprintf(cmd, sizeof(cmd), "SET_NETWORK %d auth_alg OPEN", nid);
                (void)wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep));
                snprintf(cmd, sizeof(cmd), "SET_NETWORK %d ieee80211w 0", nid);
                (void)wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep));
            }
        }
        if (ok) {
            snprintf(cmd, sizeof(cmd), "ENABLE_NETWORK %d", nid);
            if (wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep)) != 0 || strncmp(rep, "OK", 2) != 0) ok = 0;
        }
        if (!ok) {
            snprintf(cmd, sizeof(cmd), "REMOVE_NETWORK %d", nid);
            (void)wpa_ctrl_cmd_path(srv_path, cli_dir, cmd, rep, sizeof(rep));
            continue;
        }
        g_ctrl_ids[added++] = nid;
        advance_snprintf(&il, sizeof(id_log), snprintf(id_log + il, sizeof(id_log) - il, "%d\n", nid));
    }

    g_ctrl_injected_cnt = added;
    if (added > 0) {
        if (ids_path && ids_path[0]) write_tmp_text_inplace(ids_path, id_log);
        (void)wpa_ctrl_cmd_path(srv_path, cli_dir, "SCAN_INTERVAL 5", rep, sizeof(rep));
        (void)wpa_ctrl_cmd_path(srv_path, cli_dir, "RECONNECT", rep, sizeof(rep));
        (void)wpa_ctrl_cmd_path(srv_path, cli_dir, "REASSOCIATE", rep, sizeof(rep));
        (void)wpa_ctrl_cmd_path(srv_path, cli_dir, "SCAN", rep, sizeof(rep));
    }
    return added;
}

static int wpa_ctrl_poll_status(const char *srv_path, const char *cli_dir, char *state_out, size_t state_sz) {
    if (state_out && state_sz > 0) state_out[0] = '\0';
    char rep[2048];
    if (wpa_ctrl_cmd_path(srv_path, cli_dir, "STATUS", rep, sizeof(rep)) != 0) return -1;
    const char *p = rep;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len > 10 && strncmp(p, "wpa_state=", 10) == 0) {
            size_t vl = len - 10;
            while (vl > 0 && (p[10 + vl - 1] == '\r' || p[10 + vl - 1] == ' ')) vl--;
            if (state_out && state_sz > 0) {
                size_t cp = vl < (state_sz - 1) ? vl : (state_sz - 1);
                memcpy(state_out, p + 10, cp);
                state_out[cp] = '\0';
            }
            return (vl == 9 && memcmp(p + 10, "COMPLETED", 9) == 0) ? 1 : 0;
        }
        if (!nl) break;
        p = nl + 1;
    }
    return 0;
}

#ifndef TOUAREG_NETD_NO_MAIN
static int open_http_sock(uint32_t bind_ip, int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    sa.sin_addr.s_addr = bind_ip;
    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        nlog("http bind port %d failed: errno=%d", port, errno);
        close(fd);
        return -1;
    }
    if (listen(fd, 8) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/*
 * 无线 CarPlay 射频共存退避（根治未开手机热点时 bcm2 每 5.5s 全频段扫网导致 CarPlay 冻结 ~1.96s 跳帧/白闪）：
 *   - 途锐 MH2p 的无线 CarPlay 5GHz AP (bcm0) 与无线控制台 STA (bcm2) 共用单颗博通 Wi-Fi 芯片；
 *   - 当手机未开启个人热点（bcm2 未关联）时，wpa_supplicant 默认每 5s 发起全信道 QWDI_CMD_SCAN2，
 *     切离 5GHz 主信道长达 1.3~1.98s，引发 CarPlay 积压帧泄洪跳顿；
 *   - 此处通过 /var/run/wpa_supplicant/<iface> 纯用户态控制指令动态调节 SCAN_INTERVAL（绝不重启进程、
 *     绝不触碰 qwdi 驱动 ioctl、亦不在 /tmp 建 AF_UNIX 套接字以免触发 QNX /dev/shmem ENOSYS）：
 *       * 开机或刚断开前 45s：保持 5s 快扫，开启热点可秒连；
 *       * 超 45s 仍未连热点且处于 CarPlay 投屏或行车（spd >= 5 km/h）：退避至 180s 慢扫，削减 97% 切信道冻结；
 *       * 驻车（spd < 3 km/h）且无 CarPlay 视频流时：温和 20s 轮询，兼顾驻车开热点自动连入。
 */
#ifndef TOUAREG_NETD_NO_MAIN
static int is_carplay_streaming(void) {
    struct stat st;
    if (stat("/tmp/cl_status", &st) == 0 && st.st_size > 0) {
        time_t now = time(NULL);
        time_t diff = (now >= st.st_mtime) ? (now - st.st_mtime) : (st.st_mtime - now);
        if (diff <= 30) {
            FILE *fp = fopen("/tmp/cl_status", "r");
            if (fp) {
                char buf[256];
                size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
                fclose(fp);
                buf[n] = '\0';
                if (strstr(buf, "rx=1") || strstr(buf, "s111=1")) return 1;
            }
        }
    }
    if (stat("/tmp/ap.config.bcm0", &st) == 0 && st.st_size > 0) {
        double spd = -1.0, odo = -1.0;
        read_dash_state(&spd, &odo);
        if (spd >= 5.0) return 1;
    }
    return 0;
}

static int find_wpa_ctrl_path(const char *ifname, char *out, size_t osz) {
    if (!ifname || !ifname[0] || !out || osz < 32) return -1;
    out[0] = '\0';
    int n = snprintf(out, osz, "/var/run/wpa_supplicant/%s", ifname);
    if (n > 0 && (size_t)n < osz && file_exists(out)) return 0;
    DIR *d = opendir("/var/run/wpa_supplicant");
    if (d) {
        size_t ilen = strlen(ifname);
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (de->d_name[0] == '.') continue;
            if (strncmp(de->d_name, ifname, ilen) == 0) {
                n = snprintf(out, osz, "/var/run/wpa_supplicant/%s", de->d_name);
                closedir(d);
                return (n > 0 && (size_t)n < osz) ? 0 : -1;
            }
        }
        closedir(d);
    }
    out[0] = '\0';
    return -1;
}

static int wpa_set_scan_interval(const char *ifname, int sec) {
    if (g_dry_test || !ifname || !ifname[0] || sec <= 0) return -1;
    char srv_path[104], cmd[32], rep[64];
    if (find_wpa_ctrl_path(ifname, srv_path, sizeof(srv_path)) != 0) return -1;
    snprintf(cmd, sizeof(cmd), "SCAN_INTERVAL %d", sec);
    if (wpa_ctrl_cmd_path(srv_path, "/var/run", cmd, rep, sizeof(rep)) == 0 &&
        strncmp(rep, "OK", 2) == 0) {
        return 0;
    }
    return -1;
}

/* 每 3s 驱动 bcm2 零杀进程 wpa_ctrl 状态机（纯非阻塞热注入 + 状态轮询 + auto_bcm2 退避扫描） */
static void bcm2_ctrl_tick(uint64_t now, uint32_t cur_ip2, uint64_t unassoc_since, int *cur_scan_iv) {
    static char     s_last_state[32] = "";
    static time_t   s_conf_mt = 0;
    static uint64_t s_last_try = 0;
    static int      s_inject_tries = 0;
    static int      s_reinject_tries = 0;
    static int      s_no_sock_logged = 0;
    static int      s_prev_want_temp = 0;
    static int      s_prev_has_sock = 0;
    static uint32_t s_prev_ip2 = 0;

    if (g_dry_test) return;

    int td_rem = get_temp_dev_remain_sec();
    int auto_b2 = file_exists(get_auto_bcm2_path()) ? 1 : 0;
    int want_temp = (td_rem > 0 || auto_b2) ? 1 : 0;

    char ctrl_sock[104];
    int has_sock = (find_wpa_ctrl_path(IFACE_HOTSPOT, ctrl_sock, sizeof(ctrl_sock)) == 0);

    if (!want_temp) {
        if (g_ctrl_injected_cnt > 0 || file_exists(WPA_CTRL_IDS_PATH)) {
            nlog("wpa_ctrl: temp_dev ended -> cleaning up %d injected network(s) (stock wpa kept alive)", g_ctrl_injected_cnt);
            wpa_ctrl_cleanup(has_sock ? ctrl_sock : NULL, "/var/run", WPA_CTRL_IDS_PATH, WPA_CTRL_STATE_PATH);
        } else if (g_ctrl_connected || file_exists(WPA_CTRL_STATE_PATH)) {
            unlink(WPA_CTRL_STATE_PATH);
            g_ctrl_connected = 0;
        }
        s_last_state[0] = '\0';
        s_conf_mt = 0;
        s_last_try = 0;
        s_inject_tries = 0;
        s_reinject_tries = 0;
        s_no_sock_logged = 0;
        s_prev_want_temp = 0;
        s_prev_has_sock = has_sock;
        s_prev_ip2 = cur_ip2;
        return;
    }

    if (!has_sock) {
        if (!s_no_sock_logged) {
            nlog("wpa_ctrl: temp_dev active, waiting for /var/run/wpa_supplicant/%s", IFACE_HOTSPOT);
            s_no_sock_logged = 1;
        }
        if (g_ctrl_connected || file_exists(WPA_CTRL_STATE_PATH)) {
            unlink(WPA_CTRL_STATE_PATH);
            g_ctrl_connected = 0;
        }
        s_prev_want_temp = want_temp;
        s_prev_has_sock = 0;
        s_prev_ip2 = cur_ip2;
        return;
    }
    s_no_sock_logged = 0;

    /* 仅在边沿切换（刚激活临时模式 / 控制套接字刚出现 / bcm2 IP 变更）时失效进程缓存，根治 pidin 缓存击穿 */
    if (want_temp != s_prev_want_temp || has_sock != s_prev_has_sock || cur_ip2 != s_prev_ip2) {
        g_ps_cache_ts = 0;
        s_prev_want_temp = want_temp;
        s_prev_has_sock = has_sock;
        s_prev_ip2 = cur_ip2;
    }
    int p1 = 0, p2 = 0, p3 = 0;
    refresh_proc_flags(&p1, &p2, &p3);

    struct stat wst;
    time_t conf_mt = (stat(WPA_CONF_PATH, &wst) == 0 && wst.st_size > 0) ? wst.st_mtime : 0;

    /* 仅在原厂 wpa_supplicant 占槽且未启动我方受管进程时走零杀进程控制通道热注入 */
    if (!g_ps_wpa && g_ps_stock_wpa && conf_mt != 0) {
        if (conf_mt != s_conf_mt) {
            s_inject_tries = 0;
            s_reinject_tries = 0;
        }
        if ((g_ctrl_injected_cnt == 0 || conf_mt != s_conf_mt) &&
            s_inject_tries < 5 && (s_last_try == 0 || now >= s_last_try + 10ULL)) {
            s_last_try = now;
            s_inject_tries++;
            int added = wpa_ctrl_inject_from_file(ctrl_sock, "/var/run", WPA_CONF_PATH, WPA_CTRL_IDS_PATH);
            if (added > 0) {
                s_conf_mt = conf_mt;
                *cur_scan_iv = 5;
                nlog("wpa_ctrl: injected %d hotspot network(s) into stock wpa via %s", added, ctrl_sock);
            } else {
                nlog("wpa_ctrl: inject attempt #%d failed (rc=%d, sock=%s)", s_inject_tries, added, ctrl_sock);
            }
        }
    }

    /* 轮询 STATUS，同时覆盖零杀进程注入模式与我方自启模式（兼容 P2497 不报 ifconfig status: active） */
    char wstate[32];
    int st_rc = wpa_ctrl_poll_status(ctrl_sock, "/var/run", wstate, sizeof(wstate));
    if (st_rc >= 0) {
        if (strcmp(wstate, s_last_state) != 0) {
            nlog("bcm2 wpa_state: %s -> %s (mode=%s)",
                 s_last_state[0] ? s_last_state : "INIT",
                 wstate[0] ? wstate : "UNKNOWN",
                 g_ctrl_injected_cnt > 0 ? "ctrl_inject" : (g_ps_wpa ? "managed" : "stock"));
            snprintf(s_last_state, sizeof(s_last_state), "%s", wstate);
        }
        /* 仅在我方自启 wpa_supplicant 或零杀进程热注入热点期间写 WPA_CTRL_STATE_PATH；
         * 纯原厂中控 WLAN 托管（mode=stock）严禁创建该文件，防 Persist/install.sh stop_temp_dev 误判（Discussion #35） */
        int our_managed = (g_ps_wpa || g_ctrl_injected_cnt > 0);
        if (st_rc == 1 && our_managed) {
            if (!g_ctrl_connected || !file_exists(WPA_CTRL_STATE_PATH)) {
                write_tmp_text_inplace(WPA_CTRL_STATE_PATH, "CONNECTED\n");
                g_ctrl_connected = 1;
            }
        } else {
            if (g_ctrl_connected || file_exists(WPA_CTRL_STATE_PATH)) {
                unlink(WPA_CTRL_STATE_PATH);
                g_ctrl_connected = 0;
            }
            if (!g_ps_wpa && g_ps_stock_wpa && g_ctrl_injected_cnt > 0 &&
                strcmp(wstate, "INACTIVE") == 0 && s_reinject_tries < 3 &&
                (s_last_try == 0 || now >= s_last_try + 15ULL)) {
                s_reinject_tries++;
                s_last_try = now;
                nlog("wpa_ctrl: stock wpa entered INACTIVE -> re-injecting (#%d)", s_reinject_tries);
                int added = wpa_ctrl_inject_from_file(ctrl_sock, "/var/run", WPA_CONF_PATH, WPA_CTRL_IDS_PATH);
                if (added > 0) *cur_scan_iv = 5;
            }
        }
    }

    /* 未获取 IP 时维护扫描间隔：临时模式锁定 5s 快扫；仅 auto_bcm2 常驻模式在空闲 45s 后退避节流 */
    if (cur_ip2 == 0) {
        if (td_rem > 0) {
            if (*cur_scan_iv != 5 && wpa_set_scan_interval(IFACE_HOTSPOT, 5) == 0) {
                *cur_scan_iv = 5;
                nlog("bcm2 temp_dev active (%ds left): lock wpa SCAN_INTERVAL=5s", td_rem);
            }
        } else if (auto_b2) {
            uint64_t idle_s = (now >= unassoc_since) ? (now - unassoc_since) : 0ULL;
            double spd = -1.0, odo = -1.0;
            read_dash_state(&spd, &odo);
            int cp_busy = is_carplay_streaming();
            int want_iv = 5;
            if (idle_s >= 45ULL) {
                want_iv = (cp_busy || spd >= 5.0) ? 180 : 20;
            }
            if (want_iv != *cur_scan_iv && wpa_set_scan_interval(IFACE_HOTSPOT, want_iv) == 0) {
                *cur_scan_iv = want_iv;
                nlog("bcm2 unassociated (%lus, cp=%d, spd=%.1f): set wpa SCAN_INTERVAL=%ds",
                     (unsigned long)idle_s, cp_busy, spd, want_iv);
            }
        }
    }
}
#endif

#define MAX_HTTP_CLIENTS 6
#define HTTP_KA_IDLE_SEC 25
#define HTTP_KA_MAX_REQS 200

typedef struct {
    int      fd;
    uint32_t peer_ip;
    uint64_t last_active; /* CLOCK_MONOTONIC 秒，免疫 GNSS 校时跳变 */
    int      req_count;
    int      iface_tag;   /* 0 = primary (bcm0), 2 = hotspot (bcm2) */
} http_slot_t;

static void close_http_slots_by_iface(http_slot_t *slots, int iface_tag) {
    for (int i = 0; i < MAX_HTTP_CLIENTS; i++) {
        if (slots[i].fd >= 0 && (iface_tag < 0 || slots[i].iface_tag == iface_tag)) {
            close(slots[i].fd);
            slots[i].fd = -1;
        }
    }
}

static void accept_into_pool(int lfd, int iface_tag, http_slot_t *slots, uint64_t now) {
    struct sockaddr_in peer;
    socklen_t plen = sizeof(peer);
    int cfd = accept(lfd, (struct sockaddr *)&peer, &plen);
    if (cfd < 0) return;

    int one = 1;
    (void)setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    set_fd_nonblock(cfd);

    int pick = -1;
    for (int i = 0; i < MAX_HTTP_CLIENTS; i++) {
        if (slots[i].fd < 0) { pick = i; break; }
    }
    if (pick < 0) {
        /* 连接池满：淘汰最早空闲的连接，确保总连接数严格低于 QNX pf max-src-conn 8 上限 */
        pick = 0;
        for (int i = 1; i < MAX_HTTP_CLIENTS; i++) {
            if (slots[i].last_active < slots[pick].last_active) pick = i;
        }
        close(slots[pick].fd);
        slots[pick].fd = -1;
    }
    slots[pick].fd = cfd;
    slots[pick].peer_ip = peer.sin_addr.s_addr;
    slots[pick].last_active = now;
    slots[pick].req_count = 0;
    slots[pick].iface_tag = iface_tag;
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);

    const char *env_if = getenv("NETD_IFACE");
    if (env_if && env_if[0]) g_iface = env_if;
    const char *env_port = getenv("NETD_PORT");
    if (env_port && atoi(env_port) > 0) g_http_port = atoi(env_port);
    if (getenv("NETD_DRY_TEST")) g_dry_test = 1;
    int watch_hotspot = (strcmp(g_iface, IFACE_HOTSPOT) != 0 && !getenv("NETD_BIND_ADDR"));

    nlog("touareg_netd " NETD_VERSION " started (primary=%s hotspot=%s port=%d keep-alive=on) — FREE & OPEN SOURCE: github.com/a78c7/touareg-cn-carplay-mods",
         g_iface, watch_hotspot ? IFACE_HOTSPOT : "none", g_http_port);

    if (write_netd_alive_sentinel() != 0) {
        nlog("WARNING: failed to write netd alive sentinel %s (errno=%d)", get_netd_alive_path(), errno);
    }

    int pin_init_rc = ensure_web_pin_boot();
    if (pin_init_rc == 1) {
        nlog("web.pin missing on boot: generated random 6-digit setup PIN (displayed on cluster screen until first login)");
    } else if (pin_init_rc < 0) {
        nlog("WARNING: web.pin missing and could not be created; HTTP /api/ remains fail-closed (503)");
    }

    if (ota_pending(get_app_root())) {
        nlog("OTA recovery pending. Keep parked and use rollback before reboot.");
    } else if (!g_dry_test) {
        (void)migrate_retired_flags_on_boot();
    }

    uint32_t cur_ip0 = 0, cur_ip2 = 0;
    int http0_fd = -1, http2_fd = -1, mdns_fd = -1;
    uint64_t last_check = 0, last_ann = 0;
    uint64_t unassoc_since = monotonic_sec();
    int cur_scan_iv = 5;

    http_slot_t clients[MAX_HTTP_CLIENTS];
    for (int i = 0; i < MAX_HTTP_CLIENTS; i++) clients[i].fd = -1;

    while (!g_stop) {
        uint64_t now = monotonic_sec();
        (void)ext_nav_watchdog_tick(diag_mono_ms());
        if (last_check == 0 || now >= last_check + 3ULL) {
            last_check = now;

            /* 1) 主监听接口（默认 bcm0 = 10.174.189.1，走无线 CarPlay 原生零干扰链路） */
            uint32_t ip0 = get_iface_ipv4(g_iface);
            if (ip0 != cur_ip0) {
                char s_old[32], s_new[32];
                ip_to_str(cur_ip0, s_old, sizeof(s_old));
                ip_to_str(ip0, s_new, sizeof(s_new));
                nlog("%s ip changed: %s -> %s", g_iface, s_old, s_new);
                if (http0_fd >= 0) { close(http0_fd); http0_fd = -1; }
                close_http_slots_by_iface(clients, 0);
                if (mdns_fd >= 0 && cur_ip0 != 0) mdns_set_mcast_if(mdns_fd, cur_ip0, -1);
                cur_ip0 = ip0;
                g_bcm0_ip = cur_ip0;
                if (cur_ip0 != 0) {
                    http0_fd = open_http_sock(cur_ip0, g_http_port);
                    if (http0_fd >= 0) nlog("http (primary %s) listening on %s:%d", g_iface, s_new, g_http_port);
                    if (mdns_fd < 0) mdns_fd = open_mdns_sock(cur_ip0);
                    else mdns_set_mcast_if(mdns_fd, cur_ip0, 1);
                    if (mdns_fd >= 0) {
                        send_mdns_reply(mdns_fd, cur_ip0, 0, NULL);
                        last_ann = now;
                        nlog("mdns advertising %s.local -> %s (%s)", MDNS_HOST_LABEL, s_new, g_iface);
                    }
                }
            }

            /* 2) 按需副监听接口（bcm2 手机热点，仅在手动点击临时开启或 auto_bcm2 时拉起） */
            if (watch_hotspot) {
                uint32_t ip2 = get_iface_ipv4(IFACE_HOTSPOT);
                if (ip2 == cur_ip0) ip2 = 0;
                if (ip2 != cur_ip2) {
                    char s_old[32], s_new[32];
                    ip_to_str(cur_ip2, s_old, sizeof(s_old));
                    ip_to_str(ip2, s_new, sizeof(s_new));
                    nlog("%s ip changed: %s -> %s", IFACE_HOTSPOT, s_old, s_new);
                    if (http2_fd >= 0) { close(http2_fd); http2_fd = -1; }
                    close_http_slots_by_iface(clients, 2);
                    if (mdns_fd >= 0 && cur_ip2 != 0) mdns_set_mcast_if(mdns_fd, cur_ip2, -1);
                    cur_ip2 = ip2;
                    unassoc_since = now;
                    if (cur_ip2 != 0) {
                        if (cur_scan_iv != 5 && wpa_set_scan_interval(IFACE_HOTSPOT, 5) == 0) cur_scan_iv = 5;
                        http2_fd = open_http_sock(cur_ip2, g_http_port);
                        if (http2_fd >= 0) nlog("http (hotspot %s) listening on %s:%d", IFACE_HOTSPOT, s_new, g_http_port);
                        if (mdns_fd < 0) mdns_fd = open_mdns_sock(cur_ip2);
                        else mdns_set_mcast_if(mdns_fd, cur_ip2, 1);
                        if (mdns_fd >= 0) {
                            send_mdns_reply(mdns_fd, cur_ip2, 0, NULL);
                            last_ann = now;
                            nlog("mdns advertising %s.local -> %s (%s)", MDNS_HOST_LABEL, s_new, IFACE_HOTSPOT);
                        }
                    } else {
                        if (cur_scan_iv != 5 &&
                            (get_temp_dev_remain_sec() > 0 || file_exists(get_auto_bcm2_path())) &&
                            wpa_set_scan_interval(IFACE_HOTSPOT, 5) == 0) {
                            cur_scan_iv = 5;
                        }
                    }
                }
                bcm2_ctrl_tick(now, cur_ip2, unassoc_since, &cur_scan_iv);
            }

            if (mdns_fd >= 0 && cur_ip0 == 0 && cur_ip2 == 0) {
                close(mdns_fd);
                mdns_fd = -1;
            } else if (mdns_fd >= 0 && now >= last_ann + 60ULL) {
                if (cur_ip0 != 0) send_mdns_reply(mdns_fd, cur_ip0, 0, NULL);
                if (cur_ip2 != 0) send_mdns_reply(mdns_fd, cur_ip2, 0, NULL);
                last_ann = now;
            }

            /* 文件回退路径（无 SHM 时）：每 2s 轻量锚定 /tmp/dash.state 的帧号推进，
             * 解决 10s 状态轮询与 5s 行车锁 obs_fresh 窗口在冷启墙钟跳变下的错配（零放宽 5s 锁车期限） */
            static uint64_t last_dash_obs = 0;
            if (get_dash_shm() == NULL && (now >= last_dash_obs + 2ULL)) {
                last_dash_obs = now;
                if (file_exists(DASH_STATE_PATH)) {
                    char obs_buf[2048];
                    (void)read_dash_state_raw(obs_buf, sizeof(obs_buf), 5000ULL, NULL);
                }
            }

            /* 清理空闲超过 25s 的 HTTP Keep-Alive 连接 */
            for (int i = 0; i < MAX_HTTP_CLIENTS; i++) {
                if (clients[i].fd >= 0 && now >= clients[i].last_active + (uint64_t)HTTP_KA_IDLE_SEC) {
                    close(clients[i].fd);
                    clients[i].fd = -1;
                }
            }
        }

        struct pollfd pfds[3 + MAX_HTTP_CLIENTS];
        int slot_map[3 + MAX_HTTP_CLIENTS];
        int nfds = 0, idx_h0 = -1, idx_h2 = -1, idx_mdns = -1;
        if (http0_fd >= 0) { idx_h0 = nfds; pfds[nfds].fd = http0_fd; pfds[nfds].events = POLLIN; slot_map[nfds] = -1; nfds++; }
        if (http2_fd >= 0) { idx_h2 = nfds; pfds[nfds].fd = http2_fd; pfds[nfds].events = POLLIN; slot_map[nfds] = -1; nfds++; }
        if (mdns_fd >= 0)  { idx_mdns = nfds; pfds[nfds].fd = mdns_fd; pfds[nfds].events = POLLIN; slot_map[nfds] = -1; nfds++; }
        for (int i = 0; i < MAX_HTTP_CLIENTS; i++) {
            if (clients[i].fd >= 0) {
                pfds[nfds].fd = clients[i].fd;
                pfds[nfds].events = POLLIN;
                slot_map[nfds] = i;
                nfds++;
            }
        }

        if (nfds == 0) { sleep(2); continue; }
        int r = poll(pfds, (nfds_t)nfds, 1000);
        if (r <= 0) continue;

        uint64_t ev_now = monotonic_sec();
        if (idx_mdns >= 0 && (pfds[idx_mdns].revents & POLLIN)) {
            handle_mdns_pkt(mdns_fd, cur_ip0, cur_ip2);
        }
        if (idx_h0 >= 0 && (pfds[idx_h0].revents & POLLIN)) {
            accept_into_pool(http0_fd, 0, clients, ev_now);
        }
        if (idx_h2 >= 0 && (pfds[idx_h2].revents & POLLIN)) {
            accept_into_pool(http2_fd, 2, clients, ev_now);
        }
        for (int p = 0; p < nfds; p++) {
            int si = slot_map[p];
            if (si < 0 || clients[si].fd < 0) continue;
            short rev = pfds[p].revents;
            if (rev & POLLIN) {
                int keep = handle_http_one_req(clients[si].fd, cur_ip2, clients[si].peer_ip, 1);
                clients[si].req_count++;
                clients[si].last_active = monotonic_sec();
                if (!keep || clients[si].req_count >= HTTP_KA_MAX_REQS) {
                    close(clients[si].fd);
                    clients[si].fd = -1;
                }
            } else if (rev & (POLLHUP | POLLERR | POLLNVAL)) {
                close(clients[si].fd);
                clients[si].fd = -1;
            }
        }
    }

    ext_nav_clear_on_shutdown();
    if (g_ctrl_injected_cnt > 0 || file_exists(WPA_CTRL_IDS_PATH)) {
        char ctrl_sock[104];
        int has_sock = (find_wpa_ctrl_path(IFACE_HOTSPOT, ctrl_sock, sizeof(ctrl_sock)) == 0);
        wpa_ctrl_cleanup(has_sock ? ctrl_sock : NULL, "/var/run", WPA_CTRL_IDS_PATH, WPA_CTRL_STATE_PATH);
    }
    close_http_slots_by_iface(clients, -1);
    if (http0_fd >= 0) close(http0_fd);
    if (http2_fd >= 0) close(http2_fd);
    if (mdns_fd >= 0) close(mdns_fd);
    unlink(get_netd_alive_path());
    return 0;
}
#endif /* TOUAREG_NETD_NO_MAIN */
