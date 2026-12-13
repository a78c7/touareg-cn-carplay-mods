/* SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0 */
/*
 * hap_mdns.h - 途锐 CarPlay 多网卡双栈 (IPv4 + IPv6) _hap._tcp.local. mDNS 广播与自愈应答器
 */
#ifndef VW_HAP_MDNS_H
#define VW_HAP_MDNS_H

#include <stdint.h>
#include <netinet/in.h>

#define HAP_MDNS_MAX_IFS 8

typedef struct {
    char name[32];
    int has_v4;
    uint32_t ip_be;         /* 网卡 IPv4 地址（网络字节序） */
    uint32_t mask_be;       /* 网卡 IPv4 掩码（网络字节序） */
    char ip_str[32];
    int has_v6;
    uint8_t ip6[16];        /* 网卡链路本地 IPv6（fe80::，已清 KAME 嵌入 scope） */
    char ip6_str[48];
    unsigned int if_idx;
    int v4_joined;
    int v6_joined;
} hap_mdns_if_t;

typedef struct {
    int u4_fd;
    int u6_fd;
    int auto_mode;          /* 1: 自动发现 bcm0/bcm1/carplayX/ncmX; 0: 指定单网卡 */
    char req_iface[32];     /* 请求的网卡名（"auto"/"none"/具体网卡名） */
    char req_ip[32];        /* 可选：显式指定的 IPv4（"auto" 或空表示自动读取） */
    uint16_t mdns_port;     /* 默认 5353，测试时可通过 --mdns-port 覆盖 */
    hap_mdns_if_t ifs[HAP_MDNS_MAX_IFS];
    int num_ifs;
    int needs_refresh;      /* sendto 失败时置 1，触发立刻重扫重建 */
    int log_wait_suppressed;/* 避免冷启等待网卡时每 3 秒刷屏 */

    /* 主网卡诊断字段（始终镜像 ifs[0]） */
    unsigned int if_idx;
    uint32_t ip_be;
    char ip_str[32];

    uint16_t hap_port;
    char instance_name[64]; /* 如 "TouaregAC" */
    char host_label[64];    /* 如 "touareg-hk" */
    char device_id[24];     /* 如 "14:72:A1:C0:71:00" */
    char setup_id[8];       /* 4 字节字母数字，如 "TR7K" */
    char setup_hash[16];    /* base64(SHA512(setup_id||device_id)[0..3]) */
    uint32_t config_num;    /* c# */
    uint32_t state_num;     /* s# */
    int paired;             /* 0 -> sf=1, 1 -> sf=0 */
    int category_id;        /* ci=2 (Bridge) */
    int enabled;
} hap_mdns_t;

/*
 * 初始化 mDNS 广播器：
 * - iface_name 为 NULL 或 "none"：静默禁用模式（返回 0, enabled=0，供单测使用）
 * - iface_name 为 "auto"：动态发现全部 CarPlay 专用网卡（bcm0 / bcm1 / carplayX / ncmX）
 * - iface_name 为具体网卡名：严格校验该网卡存在且组播加入成功
 * 仅当至少 1 张网卡真实完成 IPv4 bind + IP_ADD_MEMBERSHIP + IP_MULTICAST_IF 时返回 0 且 enabled=1；
 * 否则关闭套接字、置 enabled=0 并返回 -1，由主循环单调时钟重试。
 */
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
);

void hap_mdns_close(hap_mdns_t *m);

/*
 * 周期性自愈刷新网卡与组播状态：
 * - 检测到网卡新上线、IP 变更、if_index 变化（如 bcm0 重启）或 sendto 失败标记时自动重建套接字并重新加组。
 * 返回值：
 *   1 = 刚刚上线或网卡集合已刷新（调用方应立刻触发一次广播）
 *   0 = 无变化（或仍无可用网卡）
 */
int hap_mdns_refresh(hap_mdns_t *m);

/* 判断对端 IPv4（网络字节序）是否属于当前活跃 CarPlay 网卡的同网段 */
int hap_mdns_peer_allowed(const hap_mdns_t *m, uint32_t peer_ip_be);

/* 判断对端 IPv6（::1 / IPv4-mapped / CarPlay 网卡 fe80::）是否允许访问 */
int hap_mdns_peer_allowed_v6(const hap_mdns_t *m, const struct sockaddr_in6 *peer);

/* 发送一次主动 mDNS 宣告（按每张活跃网卡分别发其真实 IPv4 A 记录 + IPv6 双栈） */
void hap_mdns_announce(hap_mdns_t *m);

/* 更新配对状态或配置号并立刻广播 */
void hap_mdns_update_state(hap_mdns_t *m, int paired, uint32_t config_num);

/* 当 u4_fd 或 u6_fd 可读时调用，自动处理查询并回复 */
void hap_mdns_handle_v4(hap_mdns_t *m);
void hap_mdns_handle_v6(hap_mdns_t *m);

#endif /* VW_HAP_MDNS_H */
