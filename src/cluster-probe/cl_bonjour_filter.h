/* SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 *
 * cl_bonjour_filter.h — 过滤大众 MH2p 原厂移动热点 (bcm1) 混入 CarPlay Bonjour 浏览的竞态缺陷。
 *
 * 根因（实车 sloginfo + 原厂 dio_manager / libairplay.so 反汇编确认）：
 *   1. 车机开启原厂移动热点 (bcm1, 10.173.189.1) 时，若 iPhone 曾自动加入过该热点，
 *      车不熄火离车再上车后，mDNSResponder 缓存中会同时保留同一台 iPhone 在 bcm0 (CarPlay)
 *      与 bcm1 (移动热点) 上的两条 _carplay-ctrl._tcp 记录；
 *   2. libairplay BonjourDevice_MergeInfo 将后到达的 bcm1 写入 services[0]，
 *      CarPlayControllerGetInterfaceName() 仅取 services[0] 返回 "bcm1"；
 *   3. 原厂 dio_manager 回调严格校验 stricmp("bcm0", ifname) == 0，读到 "bcm1" 即直接放弃
 *      连接，连续 15s×2 超时后 smartphone_integrator 误报 FAILED_DEVICE_LOCKED（「未解锁」）。
 *
 * 修复策略：
 *   仅在 CarPlay 控制服务浏览（regtype 含 "_carplay-ctrl"）的 DNSServiceBrowse 回调中，
 *   屏蔽 interfaceIndex 对应网卡名为 "bcm1" 的正常事件（errorCode == 0）；
 *   bcm0（无线 CarPlay）、carplay0/ncm*（有线 CarPlay）、错误回调（errorCode != 0）及
 *   其它服务类型一律原样透传；不影响 8080 控制台、HomeKit 或原车热点本身。
 */
#ifndef CL_BONJOUR_FILTER_H
#define CL_BONJOUR_FILTER_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <pthread.h>

#define CL_DNSSD_MAX_SLOTS         32
#define CL_DNSSD_FLAGS_SHARE_CONN  0x4000u
#define CL_DNSSD_IFNAME_MAX        64

typedef int32_t  cl_dnssd_err_t;
typedef uint32_t cl_dnssd_flags_t;
typedef void    *cl_dnssd_ref_t;

typedef void (*cl_dnssd_browse_reply_t)(
    cl_dnssd_ref_t   sdRef,
    cl_dnssd_flags_t flags,
    uint32_t         interfaceIndex,
    cl_dnssd_err_t   errorCode,
    const char      *serviceName,
    const char      *regtype,
    const char      *replyDomain,
    void            *context);

typedef cl_dnssd_err_t (*cl_dnssd_browse_fn)(
    cl_dnssd_ref_t          *sdRef,
    cl_dnssd_flags_t         flags,
    uint32_t                 interfaceIndex,
    const char              *regtype,
    const char              *domain,
    cl_dnssd_browse_reply_t  callBack,
    void                    *context);

typedef void (*cl_dnssd_dealloc_fn)(cl_dnssd_ref_t sdRef);
typedef char *(*cl_dnssd_ifname_fn)(unsigned int ifindex, char *ifname);
typedef void (*cl_bonjour_drop_log_fn)(
    const char      *ifname,
    uint32_t         interfaceIndex,
    cl_dnssd_flags_t flags,
    const char      *regtype,
    uint32_t         drop_count);

struct cl_bonjour_filter;

typedef struct {
    int                       used;
    struct cl_bonjour_filter *owner;
    cl_dnssd_ref_t            ref;
    cl_dnssd_ref_t            parent_ref;
    cl_dnssd_browse_reply_t   orig_cb;
    void                     *orig_ctx;
} cl_bonjour_slot_t;

typedef struct cl_bonjour_filter {
    pthread_mutex_t        lk;
    cl_bonjour_slot_t      slots[CL_DNSSD_MAX_SLOTS];
    uint32_t               drop_count;
    cl_dnssd_ifname_fn     ifname_fn;
    cl_bonjour_drop_log_fn drop_log_fn;
} cl_bonjour_filter_t;

#define CL_BONJOUR_FILTER_INIT(ifn, logfn) \
    { PTHREAD_MUTEX_INITIALIZER, {{0}}, 0u, (ifn), (logfn) }

static inline int cl_bonjour_should_filter_regtype(const char *regtype) {
    return (regtype != NULL && strstr(regtype, "_carplay-ctrl") != NULL) ? 1 : 0;
}

static inline int cl_bonjour_should_drop_event(
    cl_dnssd_err_t      errorCode,
    uint32_t            interfaceIndex,
    cl_dnssd_ifname_fn  ifname_fn,
    char               *out_ifname,
    size_t              out_sz)
{
    char buf[CL_DNSSD_IFNAME_MAX];
    if (errorCode != 0 || interfaceIndex == 0 || !ifname_fn) return 0;
    memset(buf, 0, sizeof buf);
    if (!ifname_fn((unsigned int)interfaceIndex, buf)) return 0;
    buf[sizeof(buf) - 1] = '\0';
    if (strcmp(buf, "bcm1") == 0) {
        if (out_ifname && out_sz > 0) {
            size_t len = strlen(buf);
            if (len >= out_sz) len = out_sz - 1;
            memcpy(out_ifname, buf, len);
            out_ifname[len] = '\0';
        }
        return 1;
    }
    return 0;
}

static void cl_bonjour_browse_trampoline(
    cl_dnssd_ref_t   sdRef,
    cl_dnssd_flags_t flags,
    uint32_t         interfaceIndex,
    cl_dnssd_err_t   errorCode,
    const char      *serviceName,
    const char      *regtype,
    const char      *replyDomain,
    void            *context)
{
    cl_bonjour_slot_t *slot = (cl_bonjour_slot_t *)context;
    if (!slot || !slot->owner) return;
    cl_bonjour_filter_t *f = slot->owner;

    pthread_mutex_lock(&f->lk);
    if (!slot->used || !slot->orig_cb) {
        pthread_mutex_unlock(&f->lk);
        return;
    }
    if (!slot->ref && sdRef) slot->ref = sdRef;
    cl_dnssd_browse_reply_t orig_cb = slot->orig_cb;
    void *orig_ctx = slot->orig_ctx;
    cl_dnssd_ifname_fn ifname_fn = f->ifname_fn;
    cl_bonjour_drop_log_fn log_fn = f->drop_log_fn;
    pthread_mutex_unlock(&f->lk);

    char ifname[CL_DNSSD_IFNAME_MAX];
    if (cl_bonjour_should_drop_event(errorCode, interfaceIndex, ifname_fn, ifname, sizeof ifname)) {
        pthread_mutex_lock(&f->lk);
        uint32_t cnt = ++f->drop_count;
        pthread_mutex_unlock(&f->lk);
        if (log_fn && (cnt <= 5u || (cnt % 50u) == 0u)) {
            /* 严格不记录 serviceName，避免泄露车主设备名称 */
            log_fn(ifname, interfaceIndex, flags, regtype ? regtype : "", cnt);
        }
        return;
    }

    orig_cb(sdRef, flags, interfaceIndex, errorCode, serviceName, regtype, replyDomain, orig_ctx);
}

static inline cl_dnssd_err_t cl_bonjour_wrap_browse(
    cl_bonjour_filter_t     *f,
    cl_dnssd_browse_fn       real_browse,
    int                      enabled,
    cl_dnssd_ref_t          *sdRef,
    cl_dnssd_flags_t         flags,
    uint32_t                 interfaceIndex,
    const char              *regtype,
    const char              *domain,
    cl_dnssd_browse_reply_t  callBack,
    void                    *context)
{
    if (!real_browse) return -65537; /* kDNSServiceErr_Unknown */
    if (!f || !enabled || !callBack || !cl_bonjour_should_filter_regtype(regtype)) {
        return real_browse(sdRef, flags, interfaceIndex, regtype, domain, callBack, context);
    }

    cl_dnssd_ref_t parent_ref = (sdRef && (flags & CL_DNSSD_FLAGS_SHARE_CONN)) ? *sdRef : NULL;
    cl_bonjour_slot_t *slot = NULL;

    pthread_mutex_lock(&f->lk);
    for (int i = 0; i < CL_DNSSD_MAX_SLOTS; i++) {
        if (!f->slots[i].used) {
            slot = &f->slots[i];
            slot->used = 1;
            slot->owner = f;
            slot->ref = NULL;
            slot->parent_ref = parent_ref;
            slot->orig_cb = callBack;
            slot->orig_ctx = context;
            break;
        }
    }
    pthread_mutex_unlock(&f->lk);

    /* 极端满槽时优雅降级直通原回调，绝不阻断 CarPlay 发现 */
    if (!slot) {
        return real_browse(sdRef, flags, interfaceIndex, regtype, domain, callBack, context);
    }

    cl_dnssd_err_t rc = real_browse(sdRef, flags, interfaceIndex, regtype, domain,
                                    cl_bonjour_browse_trampoline, slot);

    pthread_mutex_lock(&f->lk);
    if (rc == 0) {
        if (slot->used && sdRef && !slot->ref) slot->ref = *sdRef;
    } else {
        memset(slot, 0, sizeof(*slot));
    }
    pthread_mutex_unlock(&f->lk);
    return rc;
}

static inline void cl_bonjour_wrap_deallocate(
    cl_bonjour_filter_t *f,
    cl_dnssd_dealloc_fn  real_dealloc,
    cl_dnssd_ref_t       sdRef)
{
    if (real_dealloc) real_dealloc(sdRef);
    if (!f || !sdRef) return;
    pthread_mutex_lock(&f->lk);
    for (int i = 0; i < CL_DNSSD_MAX_SLOTS; i++) {
        if (f->slots[i].used &&
            (f->slots[i].ref == sdRef || f->slots[i].parent_ref == sdRef)) {
            memset(&f->slots[i], 0, sizeof(f->slots[i]));
        }
    }
    pthread_mutex_unlock(&f->lk);
}

#endif /* CL_BONJOUR_FILTER_H */
