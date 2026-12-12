/*
 * SPDX-License-Identifier: CC-BY-NC-SA-4.0
 * Copyright (c) 2026 fifthBro
 * https://fifthbro.github.io
 *
 * Licensed under CC BY-NC-SA 4.0
 * https://creativecommons.org/licenses/by-nc-sa/4.0/
 * NOT FOR COMMERCIAL USE
 */

/*
 * Shared memory ring buffer for cluster H.264 stream.
 * Writer: cl_probe.so (in dio_manager; adapted from aa_navimg_hook.so)
 * Reader: cl_render (separate process)
 */
#ifndef CLUSTER_H264_SHM_H
#define CLUSTER_H264_SHM_H

#include <stddef.h>
#include <stdint.h>

#define CLUSTER_SHM_NAME        "/cluster_h264_shm"
#define CLUSTER_SHM_MAGIC       0x48323634u  /* "H264" */
#define CLUSTER_RING_SIZE       (2 * 1024 * 1024) /* 2MB ring buffer */
#define CLUSTER_SHM_BASE_SIZE   (16u + (uint32_t)CLUSTER_RING_SIZE)

/* flags 位定义：bit 0 = 流活跃；bit 1 = 尾部 V2 扩展区有效；bits 8..31 = 逐包心跳计数 */
#define CLUSTER_SHM_FLAG_ACTIVE 1u
#define CLUSTER_SHM_FLAG_EXT_V2 2u
#define CLUSTER_SHM_EXT_MAGIC   0x53455132u  /* "SEQ2" */

/* 基础布局（旧版 16+2MB SHM 精确尺寸；读端兼容旧 cl_probe 混装时仅映射并按此类型访问，零 UB） */
typedef struct {
    volatile uint32_t magic;
    volatile uint32_t write_pos;   /* writer increments, wraps at CLUSTER_RING_SIZE */
    volatile uint32_t total_bytes; /* total bytes written (monotonic) */
    volatile uint32_t flags;       /* bit 0: active; bit 1: EXT_V2 tail; bits 8..31: packet heartbeat */
    uint8_t ring[CLUSTER_RING_SIZE];
} cluster_h264_shm_base_t;

/* V2 尾部扩展区（紧随 2MB ring 之后，旧版 reader/writer 不映射不触及，100% ABI 向后兼容）：
 * 写端在 memcpy 入环前先原子写入 write_begin = total_bytes + n，读端 memcpy 后校验
 * (uint32_t)(write_begin - last_total) > CLUSTER_RING_SIZE - 4096u，彻底消灭写入中覆盖逃逸。 */
typedef struct {
    volatile uint32_t ext_magic;
    volatile uint32_t write_begin;
    volatile uint32_t reserved[2];
} cluster_h264_shm_ext_t;

typedef struct {
    volatile uint32_t magic;
    volatile uint32_t write_pos;   /* writer increments, wraps at CLUSTER_RING_SIZE */
    volatile uint32_t total_bytes; /* total bytes written (monotonic) */
    volatile uint32_t flags;       /* bit 0: active; bit 1: EXT_V2 tail; bits 8..31: packet heartbeat */
    uint8_t ring[CLUSTER_RING_SIZE];
    volatile uint32_t ext_magic;
    volatile uint32_t write_begin;
    volatile uint32_t reserved[2];
} cluster_h264_shm_t;

typedef char cluster_shm_ring_offset_chk[(offsetof(cluster_h264_shm_t, ring) == 16u) ? 1 : -1];
typedef char cluster_shm_base_size_chk[(sizeof(cluster_h264_shm_base_t) == CLUSTER_SHM_BASE_SIZE) ? 1 : -1];
typedef char cluster_shm_ext_offset_chk[(offsetof(cluster_h264_shm_t, ext_magic) == CLUSTER_SHM_BASE_SIZE) ? 1 : -1];
typedef char cluster_shm_wb_offset_chk[(offsetof(cluster_h264_shm_t, write_begin) == CLUSTER_SHM_BASE_SIZE + offsetof(cluster_h264_shm_ext_t, write_begin)) ? 1 : -1];

/* 实时计算当前 SHM 未读积压字节数（单调 32 位无符号差，兼容回绕），供解码端背压护栏实时查询 */
static inline uint32_t cluster_shm_backlog_bytes(const cluster_h264_shm_base_t *shm, uint32_t last_total) {
    if (!shm) return 0u;
    return (uint32_t)(shm->total_bytes - last_total);
}

/* 读环 memcpy 后的覆盖检测：
 * - 新版 cl_probe（shm_ext 非空且 ext_magic + EXT_V2 均有效）：核验写前宣告 write_begin，100% 捕获大 IDR 写中绕回；
 * - 旧版 cl_probe 混装（shm_ext 为空或无 EXT_V2）：自动退回 512KB 保守警戒带，绝不越界访问尾部扩展区。 */
static inline int cluster_shm_check_mid_overrun(const cluster_h264_shm_base_t *shm,
                                                const cluster_h264_shm_ext_t *shm_ext,
                                                uint32_t last_total) {
    if (!shm) return 0;
    if (shm_ext && shm_ext->ext_magic == CLUSTER_SHM_EXT_MAGIC &&
        (shm->flags & CLUSTER_SHM_FLAG_EXT_V2)) {
        return ((uint32_t)(shm_ext->write_begin - last_total) > CLUSTER_RING_SIZE - 4096u) ? 1 : 0;
    }
    return ((uint32_t)(shm->total_bytes - last_total) > CLUSTER_RING_SIZE - 524288u) ? 1 : 0;
}

#endif
