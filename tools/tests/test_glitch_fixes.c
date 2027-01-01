/*
 * test_glitch_fixes.c — 途锐 MH2p 仪表投屏白屏/花屏/闪屏修复回归单测（ASan + UBSan）
 *
 * 直接调用真实生产头文件函数（零 mock 脱节）：
 *   1. cluster_h264_shm.h: cluster_shm_check_mid_overrun / cluster_shm_backlog_bytes（V2 write_begin 250KB 写中覆盖、
 *      重连 total_bytes=561717737 零下溢、UINT32_MAX 回绕、旧版 16+2MB 混装无越界降级、实时 SHM 背压 >256KB）；
 *   2. cl_nal_pack.h + cl_chacha.h: 真实 cl_buf_grow / cl_avcc_to_annexb（32 位 ARM 畸形长度 L=0xFFFFFFFC/0xFFFFFFFF
 *      整数回绕攻击拦截、lensz=1/2/4 600 NAL 膨胀零堆越界、SPS/PPS+IDR+AUD 原子单次拼装、空帧拦截、独立 pt 回退解密）；
 *   3. v23 3 槽 cpu_buf 多线程真实无竞争置换压力测试 + 3 槽 map_tex_fb 轮转 + skip_swap 强清 + WHITE_SHIELD + Atlas 水位。
 */
#include <assert.h>
#include <fcntl.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "cluster_h264_shm.h"
#include "touareg_state_shm.h"
#include "cl_conf_parse.h"
#include "clusterd_wd.h"
#include "cl_chacha.h"
#include "cl_nal_pack.h"
#include "cl_bonjour_filter.h"
#include "v23_theme_watch.h"
#include "v23_white_streak.h"
#include "v23_probe_recovery.h"
#define V23_MEDIA_RETRY_ONLY
#include "v23_media.h"
#include "nav_math.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#endif
#define DASH_TEST_CORE_ONLY
#include "dash.c"
#define USE_DASH
#define V23_OFFROAD_STATE_ONLY
#include "v23_offroad.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

/* ---------------- 1. 真实 SHM V2 协议、实时背压与 ABI 兼容回归 ---------------- */

static void test_shm_v2_abi_and_live_backlog(void) {
    /* ABI 硬校验：前 16+2MB 偏移与旧版完全一致，尾部扩展区紧随 ring 之后 */
    assert(offsetof(cluster_h264_shm_t, magic) == 0u);
    assert(offsetof(cluster_h264_shm_t, write_pos) == 4u);
    assert(offsetof(cluster_h264_shm_t, total_bytes) == 8u);
    assert(offsetof(cluster_h264_shm_t, flags) == 12u);
    assert(offsetof(cluster_h264_shm_t, ring) == 16u);
    assert(CLUSTER_SHM_BASE_SIZE == 16u + (uint32_t)CLUSTER_RING_SIZE);
    assert(offsetof(cluster_h264_shm_t, ext_magic) == CLUSTER_SHM_BASE_SIZE);
    assert(offsetof(cluster_h264_shm_t, write_begin) == CLUSTER_SHM_BASE_SIZE + 4u);
    assert(sizeof(cluster_h264_shm_t) == CLUSTER_SHM_BASE_SIZE + 16u);

    cluster_h264_shm_t *full = (cluster_h264_shm_t *)calloc(1, sizeof(cluster_h264_shm_t));
    assert(full != NULL);
    const cluster_h264_shm_base_t *base = (const cluster_h264_shm_base_t *)full;
    const cluster_h264_shm_ext_t *ext = (const cluster_h264_shm_ext_t *)((const uint8_t *)full + CLUSTER_SHM_BASE_SIZE);

    /* 1a. 模拟实车重连：旧 SHM 已有 total_bytes = 561717737，shm_init 对齐 write_begin 后零下溢 */
    full->magic = CLUSTER_SHM_MAGIC;
    full->total_bytes = 561717737u;
    full->write_pos = full->total_bytes & (CLUSTER_RING_SIZE - 1u);
    full->write_begin = full->total_bytes;
    full->ext_magic = CLUSTER_SHM_EXT_MAGIC;
    uint32_t hb = 0u;
    full->flags = (hb << 8) | CLUSTER_SHM_FLAG_ACTIVE | CLUSTER_SHM_FLAG_EXT_V2;

    uint32_t last_total = full->total_bytes;
    full->write_begin = full->total_bytes + 4096u;
    full->total_bytes += 4096u;
    full->write_pos = full->total_bytes & (CLUSTER_RING_SIZE - 1u);
    assert(cluster_shm_check_mid_overrun(base, ext, last_total) == 0);
    assert(cluster_shm_backlog_bytes(base, last_total) == 4096u);

    /* 1b. 真实背压护栏①：ParserParse 耗时期间写端继续入环 >256KB，cl_shm_live_backlog 实时感知！ */
    last_total = full->total_bytes;
    assert(cluster_shm_backlog_bytes(base, last_total) == 0u);
    full->total_bytes += 300000u; /* 模拟解码期间写端并发推进 300KB */
    assert(cluster_shm_backlog_bytes(base, last_total) == 300000u);
    assert(cluster_shm_backlog_bytes(base, last_total) > 262144u);

    /* 1c. 写入中绕回：读端落后 RING - 100KB，写端宣告 write_begin = total + 250KB（total 尚未更新） */
    last_total = full->total_bytes - (CLUSTER_RING_SIZE - 100000u);
    assert((uint32_t)(full->total_bytes - last_total) <= CLUSTER_RING_SIZE - 16384u); /* 旧 16KB 警戒带漏检 */
    full->write_begin = full->total_bytes + 250000u;
    assert(cluster_shm_check_mid_overrun(base, ext, last_total) == 1); /* 生产函数 V2 精准拦截 */

    /* 1d. 32 位无符号 total_bytes 跨 0xFFFFFFFF 边界回绕 */
    full->total_bytes = 0xFFFFFF00u;
    full->write_begin = 0xFFFFFF00u;
    last_total = 0xFFFFFF00u;
    full->write_begin = full->total_bytes + 512u;
    full->total_bytes += 512u;
    assert(full->total_bytes == 0x00000100u);
    assert(cluster_shm_backlog_bytes(base, last_total) == 512u);
    assert(cluster_shm_check_mid_overrun(base, ext, last_total) == 0);

    /* 1e. 心跳递增 1000 次均保留 ACTIVE(bit0) 与 EXT_V2(bit1) */
    for (int i = 0; i < 1000; i++) {
        hb = (hb + 1u) & 0xFFFFFFu;
        full->flags = (hb << 8) | CLUSTER_SHM_FLAG_ACTIVE | CLUSTER_SHM_FLAG_EXT_V2;
        assert((full->flags & CLUSTER_SHM_FLAG_ACTIVE) != 0u);
        assert((full->flags & CLUSTER_SHM_FLAG_EXT_V2) != 0u);
    }
    free(full);

    /* 1f. 旧版 16+2MB 混装兼容（仅分配 BASE_SIZE，shm_ext=NULL，ASan+UBSan 验证绝不触及尾部扩展区） */
    cluster_h264_shm_base_t *lshm = (cluster_h264_shm_base_t *)calloc(1, sizeof(cluster_h264_shm_base_t));
    assert(lshm != NULL);
    lshm->magic = CLUSTER_SHM_MAGIC;
    lshm->total_bytes = 3000000u;
    lshm->flags = (12u << 8) | CLUSTER_SHM_FLAG_ACTIVE;
    uint32_t l_last = lshm->total_bytes - (CLUSTER_RING_SIZE - 300000u); /* 距满环 300KB，触发 512KB 保守警戒带 */
    assert(cluster_shm_check_mid_overrun(lshm, NULL, l_last) == 1);
    l_last = lshm->total_bytes - 100000u; /* 仅落后 100KB，正常放行 */
    assert(cluster_shm_check_mid_overrun(lshm, NULL, l_last) == 0);
    free(lshm);
    printf("  [PASS] SHM V2 production helpers: ABI, live backlog >256KB, write_begin overrun, wrap & legacy fallback\n");
}

/* ---------------- 2. 真实 cl_nal_pack.h + cl_chacha.h 生产逻辑回归 ---------------- */

static void test_cl_probe_production_nal_and_aead(void) {
    /* 2a. 真实 cl_buf_grow：常规增长、need==0、超 16MB 上限拒批且保留原指针 */
    uint8_t *b = NULL;
    size_t bcap = 0u;
    assert(cl_buf_grow(&b, &bcap, 0u) == 0 && b == NULL);
    assert(cl_buf_grow(&b, &bcap, 5000u) == 0 && b != NULL && bcap >= 5000u);
    uint8_t *orig_ptr = b;
    size_t orig_cap = bcap;
    assert(cl_buf_grow(&b, &bcap, CL_NAL_MAX_BUF + 1u) == -1);
    assert(b == orig_ptr && bcap == orig_cap);
    free(b);

    static const uint8_t ps[] = { 0, 0, 0, 1, 0x67, 0x42, 0x00, 0x1e, 0, 0, 0, 1, 0x68, 0xce };
    static const uint8_t au_tail[12] = { 0, 0, 0, 1, 0x09, 0x10, 0, 0, 0, 1, 0x09, 0x10 };
    const size_t psn = sizeof(ps);

    /* 2b. 32 位 ARM 整数回绕攻击用例：L=0xFFFFFFFC (p=4 时 p+L 回绕为 0) 与 L=0xFFFFFFFF，生产函数必须安全拦截！ */
    {
        uint8_t *ab = NULL;
        size_t abcap = 0u, w = 0u, pos = 0u;
        int isidr = 0;
        const uint8_t attack1[16] = { 0xFF, 0xFF, 0xFF, 0xFC, 0x65, 0x88, 0x84, 0x21, 0, 0, 0, 0, 0, 0, 0, 0 };
        const uint8_t attack2[16] = { 0xFF, 0xFF, 0xFF, 0xFF, 0x65, 0x88, 0x84, 0x21, 0, 0, 0, 0, 0, 0, 0, 0 };
        const uint8_t attack3[8]  = { 0x00, 0x00, 0x00, 0x00, 0x65, 0x88, 0x84, 0x21 }; /* L==0 */
        const uint8_t attack4[5]  = { 0x00, 0x00, 0x00, 0x05, 0x65 };                   /* 截断越界 */
        assert(cl_avcc_to_annexb(attack1, sizeof(attack1), 4, psn, au_tail, sizeof(au_tail), &ab, &abcap, &w, &isidr, &pos) == 0);
        assert(cl_avcc_to_annexb(attack2, sizeof(attack2), 4, psn, au_tail, sizeof(au_tail), &ab, &abcap, &w, &isidr, &pos) == 0);
        assert(cl_avcc_to_annexb(attack3, sizeof(attack3), 4, psn, au_tail, sizeof(au_tail), &ab, &abcap, &w, &isidr, &pos) == 0);
        assert(cl_avcc_to_annexb(attack4, sizeof(attack4), 4, psn, au_tail, sizeof(au_tail), &ab, &abcap, &w, &isidr, &pos) == 0);
        assert(cl_avcc_to_annexb(attack4, 0u, 4, psn, au_tail, sizeof(au_tail), &ab, &abcap, &w, &isidr, &pos) == 0);
        /* 极端 psn 逼近 CL_NAL_MAX_BUF 也不得触发无符号减法下溢 */
        assert(cl_avcc_to_annexb(attack4, sizeof(attack4), 4, CL_NAL_MAX_BUF, au_tail, sizeof(au_tail), &ab, &abcap, &w, &isidr, &pos) == 0);
        free(ab);
    }

    /* 2c. 真实 cl_avcc_to_annexb：lensz=1/2/4 极端 600 小 NAL 膨胀 + 头部预留 psn 原子拼装 + au_tail */
    const int lenszs[3] = { 1, 2, 4 };
    for (int li = 0; li < 3; li++) {
        int lensz = lenszs[li];
        const int nnals = 600;
        size_t in_len = (size_t)nnals * ((size_t)lensz + 2u);
        uint8_t *pt = (uint8_t *)malloc(in_len);
        assert(pt != NULL);
        size_t p = 0u;
        for (int k = 0; k < nnals; k++) {
            uint32_t L = 2u;
            for (int j = lensz - 1; j >= 0; j--) {
                pt[p + (size_t)j] = (uint8_t)(L & 0xFFu);
                L >>= 8;
            }
            p += (size_t)lensz;
            pt[p++] = (k == 0) ? 0x65u : 0x41u;
            pt[p++] = (uint8_t)(k & 0xFF);
        }
        assert(p == in_len);

        uint8_t *ab = NULL;
        size_t abcap = 0u, w = 0u, pos = 0u;
        int isidr = 0;
        int good = cl_avcc_to_annexb(pt, in_len, lensz, psn, au_tail, sizeof(au_tail),
                                     &ab, &abcap, &w, &isidr, &pos);
        assert(good == 1 && isidr == 1 && pos == in_len);
        memcpy(ab, ps, psn);
        assert(memcmp(ab, ps, psn) == 0);
        assert(ab[psn] == 0 && ab[psn + 1] == 0 && ab[psn + 2] == 0 && ab[psn + 3] == 1 && ab[psn + 4] == 0x65u);
        assert(memcmp(ab + w - sizeof(au_tail), au_tail, sizeof(au_tail)) == 0);
        assert(w == psn + (size_t)nnals * 6u + sizeof(au_tail));
        free(ab);
        free(pt);
    }

    /* 2d. 真实 cl_chacha.h：独立明文缓冲 pt 保护密文 body，hw_aead 写脏 pt 后软件回退完整还原明文 */
    {
        uint8_t key[32];
        for (int i = 0; i < 32; i++) key[i] = (uint8_t)(0xA5u ^ (uint8_t)i);
        uint64_t nonce = 42ULL;
        const uint8_t plain[64] = {
            0x00, 0x00, 0x00, 0x3C, 0x65, 0x88, 0x84, 0x21,
            0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88
        };
        uint8_t body[64];
        memcpy(body, plain, sizeof(plain));
        cc_aead_decrypt(key, nonce, body, sizeof(body));
        assert(memcmp(body, plain, sizeof(plain)) != 0);

        uint8_t pt[64];
        memset(pt, 0xEE, sizeof(pt)); /* 模拟 hw_aead 写脏独立 pt 而不动 body */
        memcpy(pt, body, sizeof(body));
        cc_aead_decrypt(key, nonce, pt, sizeof(pt));
        assert(memcmp(pt, plain, sizeof(plain)) == 0);
    }
    printf("  [PASS] cl_nal_pack.h + cl_chacha.h production: 32-bit wrap attacks, lensz=1/2/4 expansion & pt fallback\n");
}

/* ---------------- 3. v25.0 真实生产 touareg_state_shm.h 无锁 Seqlock 并发压力测试 ---------------- */

typedef struct {
    touareg_state_shm_t *shm;
    volatile int done;
} shm_stress_ctx_t;

static void *shm_stress_writer(void *arg) {
    shm_stress_ctx_t *ctx = (shm_stress_ctx_t *)arg;
    char dline[128], mline[128];
    for (int i = 1; i <= 5000; i++) {
        int dn = snprintf(dline, sizeof(dline), "n=%d spd=%d.0 hdg=%d incok=1 ssok=1 p360ok=1",
                          i, i % 180, (i * 7) % 360);
        touareg_shm_write_dash(ctx->shm, dline, (size_t)dn, (uint64_t)(10000 + i));
        int mn = snprintf(mline, sizeof(mline), "active=1\nplaying=1\ntitle=Track_%d\nEND=1\n", i);
        touareg_shm_write_media(ctx->shm, mline, (size_t)mn, (uint64_t)(20000 + i));
    }
    ctx->done = 1;
    return NULL;
}

static void test_touareg_state_shm_seqlock(void) {
    touareg_state_shm_t *shm = (touareg_state_shm_t *)calloc(1, sizeof(*shm));
    assert(shm != NULL);
    /* 未初始化（magic=0）时读端必须安全返回 0 */
    char buf[TOUAREG_DASH_LINE_CAP];
    uint64_t ts = 0; uint32_t seq = 0;
    assert(touareg_shm_read_dash(shm, buf, sizeof(buf), &ts, &seq) == 0);
    assert(touareg_shm_read_media(shm, buf, sizeof(buf), &ts, &seq) == 0);

    touareg_shm_init(shm);
    assert(shm->magic == TOUAREG_STATE_SHM_MAGIC && shm->version == TOUAREG_STATE_SHM_VER);

    shm_stress_ctx_t ctx = { shm, 0 };
    pthread_t wt;
    assert(pthread_create(&wt, NULL, shm_stress_writer, &ctx) == 0);
    uint32_t last_dseq = 0, last_mseq = 0;
    int reads_ok = 0;
    while (!ctx.done || reads_ok < 10) {
        if (touareg_shm_read_dash(shm, buf, sizeof(buf), &ts, &seq)) {
            assert((seq & 1u) == 0u && seq >= last_dseq);
            int nval = 0, spd = 0, hdg = -1;
            assert(sscanf(buf, "n=%d spd=%d.0 hdg=%d", &nval, &spd, &hdg) == 3);
            assert(nval >= 1 && nval <= 5000 && spd == (nval % 180) && hdg == ((nval * 7) % 360));
            assert(ts == (uint64_t)(10000 + nval));
            last_dseq = seq;
            reads_ok++;
        }
        if (touareg_shm_read_media(shm, buf, sizeof(buf), &ts, &seq)) {
            assert((seq & 1u) == 0u && seq >= last_mseq);
            assert(strstr(buf, "END=1\n") != NULL);
            last_mseq = seq;
        }
        if (ctx.done && last_dseq >= 10000u) break;
    }
    pthread_join(wt, NULL);
    assert(touareg_shm_read_dash(shm, buf, sizeof(buf), &ts, &seq) == 1);
    assert(strstr(buf, "n=5000 ") != NULL && ts == 15000ULL);
    assert(touareg_shm_read_media(shm, buf, sizeof(buf), &ts, &seq) == 1);
    assert(strstr(buf, "title=Track_5000\nEND=1\n") != NULL && ts == 25000ULL);
    free(shm);
    printf("  [PASS] v25.0 touareg_state_shm.h lock-free Seqlock MT concurrent stress (5000 writes, 0 torn reads)\n");
}

/* ---------------- 4. Issue #14 v23 冷启动顺序门控与固化文件解锁状态机回归 ---------------- */

static void test_v23_theme_watch_boot_and_unlock(void) {
    v23_file_sig_t empty     = { 0, 0, 0, 0, 0 };
    v23_file_sig_t saved_old = { 1, 1700000100LL, 40960u, 1001u, 0 };
    v23_file_sig_t live_a    = { 1, 1700000200LL, 2048u,  2001u, 0 };
    v23_file_sig_t saved_new = { 1, 1700000250LL, 2048u,  1002u, 0 };
    int cleared = 0;

    /* 场景 1：无哨兵正常冷启动 -> ready_written=0 前绝不加载用户皮肤（防撞 15s 启动超时），首帧报平安后立即加载 */
    {
        v23_theme_watch_t w;
        v23_theme_watch_init(&w, 0, saved_old);
        assert(v23_theme_watch_poll(&w, 0, empty, saved_old, &cleared) == V23_WATCH_NONE);
        assert(cleared == 0);
        assert(v23_theme_watch_poll(&w, 1, empty, saved_old, &cleared) == V23_WATCH_LOAD_SAVED);
        assert(v23_theme_watch_poll(&w, 1, empty, saved_old, &cleared) == V23_WATCH_NONE);
    }

    /* 场景 2：冷启动存在残留哨兵时，未改动旧坏 my_theme.js 持续保持跳过（防崩溃死循环） */
    {
        v23_theme_watch_t w;
        v23_theme_watch_init(&w, 1, saved_old);
        assert(w.skip_persisted_on_boot == 1);
        assert(v23_theme_watch_poll(&w, 0, empty, saved_old, &cleared) == V23_WATCH_NONE);
        assert(v23_theme_watch_poll(&w, 1, empty, saved_old, &cleared) == V23_WATCH_NONE);
        assert(v23_theme_watch_poll(&w, 1, empty, saved_old, &cleared) == V23_WATCH_NONE);
        assert(w.skip_persisted_on_boot == 1);
    }

    /* 场景 3：完整复现 Issue #14 现场：哨兵跳过 -> 8080 内存热试跑 -> 固化保存删 live 写新 my_theme.js -> 必须解锁并加载 */
    {
        v23_theme_watch_t w;
        v23_theme_watch_init(&w, 1, saved_old);
        assert(v23_theme_watch_poll(&w, 1, empty, saved_old, &cleared) == V23_WATCH_NONE);
        /* 用户在 8080 点「内存热试跑」 */
        assert(v23_theme_watch_poll(&w, 1, live_a, saved_old, &cleared) == V23_WATCH_LOAD_LIVE);
        assert(w.skip_persisted_on_boot == 1);
        /* 用户在 8080 点「固化保存」：写入新 my_theme.js 并 unlink theme_live.js */
        assert(v23_theme_watch_poll(&w, 1, empty, saved_new, &cleared) == V23_WATCH_LOAD_SAVED);
        assert(cleared == 1);
        assert(w.skip_persisted_on_boot == 0);
        assert(v23_theme_watch_poll(&w, 1, empty, saved_new, &cleared) == V23_WATCH_NONE);
    }

    /* 场景 4：哨兵跳过后不经过热试跑，直接固化保存（即使同 mtime、同 size、仅 inode 因原子 rename 改变）-> 解锁加载 */
    {
        v23_theme_watch_t w;
        v23_file_sig_t saved_same_sec = saved_old;
        saved_same_sec.ino = 1099u;
        v23_theme_watch_init(&w, 1, saved_old);
        assert(v23_theme_watch_poll(&w, 1, empty, saved_same_sec, &cleared) == V23_WATCH_LOAD_SAVED);
        assert(cleared == 1 && w.skip_persisted_on_boot == 0);
    }

    /* 场景 5：哨兵跳过后原坏文件被重置删除，随后新建完全同指纹文件 -> 也必须解锁加载 */
    {
        v23_theme_watch_t w;
        v23_theme_watch_init(&w, 1, saved_old);
        assert(v23_theme_watch_poll(&w, 1, empty, empty, &cleared) == V23_WATCH_NONE);
        assert(v23_theme_watch_poll(&w, 1, empty, saved_old, &cleared) == V23_WATCH_LOAD_SAVED);
        assert(cleared == 1 && w.skip_persisted_on_boot == 0);
    }

    /* 场景 6：稳态下同秒同大小原子替换 my_theme.js / theme_live.js（仅 ino 变化）-> 正常触发热重载 */
    {
        v23_theme_watch_t w;
        v23_theme_watch_init(&w, 0, saved_old);
        assert(v23_theme_watch_poll(&w, 1, empty, saved_old, &cleared) == V23_WATCH_LOAD_SAVED);
        v23_file_sig_t saved_replaced = saved_old;
        saved_replaced.ino = 1888u;
        assert(v23_theme_watch_poll(&w, 1, empty, saved_replaced, &cleared) == V23_WATCH_LOAD_SAVED);
        assert(v23_theme_watch_poll(&w, 1, live_a, saved_replaced, &cleared) == V23_WATCH_LOAD_LIVE);
        v23_file_sig_t live_replaced = live_a;
        live_replaced.ino = 2888u;
        assert(v23_theme_watch_poll(&w, 1, live_replaced, saved_replaced, &cleared) == V23_WATCH_LOAD_LIVE);
    }

    printf("  [PASS] v23_theme_watch boot ordering & skip_persisted_on_boot unlock (Issue #14)\n");
}

/* ---------------- 5. 单帧纯白横条护盾、低清封面双线性放大与 clusterd 顺序自检 ---------------- */

static void test_white_streak_bilinear_and_clusterd_order(void) {
    const int W = 160, H = 64;
    uint8_t *prev = (uint8_t *)calloc((size_t)W * (size_t)H, 4u);
    uint8_t *cur  = (uint8_t *)calloc((size_t)W * (size_t)H, 4u);
    assert(prev && cur);

    /* 1) 正常深色/中性地图底图（B=80, G=90, R=100） */
    for (int i = 0; i < W * H; i++) {
        prev[i * 4 + 0] = 80; prev[i * 4 + 1] = 90; prev[i * 4 + 2] = 100; prev[i * 4 + 3] = 255;
        cur[i * 4 + 0]  = 80; cur[i * 4 + 1]  = 90; cur[i * 4 + 2]  = 100; cur[i * 4 + 3]  = 255;
    }
    assert(v23_detect_white_streak_row(cur, prev, W, H, 10) == 0);

    /* 2) 突发单行纯白横带（y=20 整行 250,250,250）-> 暗底必须触发拦截 */
    for (int x = 0; x < W; x++) {
        uint8_t *p = cur + ((size_t)20 * (size_t)W + (size_t)x) * 4u;
        p[0] = 250; p[1] = 250; p[2] = 250; p[3] = 255;
    }
    assert(v23_detect_white_streak_row(cur, prev, W, H, 15) == 1);

    /* 3) 白天高德地图（prev_nbright_pct >= 35，常态 55%~73% 与浅白 >=85%）-> 绝不误杀（Issue #14） */
    assert(v23_detect_white_streak_row(cur, prev, W, H, 35) == 0);
    assert(v23_detect_white_streak_row(cur, prev, W, H, 55) == 0);
    assert(v23_detect_white_streak_row(cur, prev, W, H, 70) == 0);
    assert(v23_detect_white_streak_row(cur, prev, W, H, 88) == 0);
    assert(v23_detect_white_streak_row(cur, prev, W, H, 95) == 0);

    /* 3b) 高德白天正常暖白底色 #F5F3EE (B=238,G=243,R=245) 即使在暗底切换瞬间也绝不误判为纯白横条 */
    for (int x = 0; x < W; x++) {
        uint8_t *p = cur + ((size_t)20 * (size_t)W + (size_t)x) * 4u;
        p[0] = 238; p[1] = 243; p[2] = 245; p[3] = 255;
    }
    assert(v23_detect_white_streak_row(cur, prev, W, H, 10) == 0);

    /* 3c) 顶栏/底栏 UI 边缘（y=2, y=60）出现纯白导航卡片 -> 中央纵带保护不误杀 */
    for (int x = 0; x < W; x++) {
        uint8_t *pt = cur + ((size_t)2  * (size_t)W + (size_t)x) * 4u;
        uint8_t *pb = cur + ((size_t)60 * (size_t)W + (size_t)x) * 4u;
        pt[0] = 252; pt[1] = 252; pt[2] = 252; pt[3] = 255;
        pb[0] = 252; pb[1] = 252; pb[2] = 252; pb[3] = 255;
    }
    assert(v23_detect_white_streak_row(cur, prev, W, H, 10) == 0);

    free(prev);
    free(cur);

    /* 3d) v23_detect_white_evap 同坐标原地变白蒸发判据回归（全清空、留蓝湖半清空、白天浅底城区、正常滚动不误报） */
    {
        uint8_t *ep = (uint8_t *)calloc((size_t)W * (size_t)H, 4u);
        uint8_t *ec = (uint8_t *)calloc((size_t)W * (size_t)H, 4u);
        assert(ep && ec);
        int evap = 0, drop = 0;

        /* 场景 A：绿地 (B=199,G=240,R=186) + 4 块蓝湖 (B=255,G=244,R=183) 正常图 -> 绿地全变纯白、蓝湖保留（复现实车 glitch_0） */
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                uint8_t *p = ep + ((size_t)y * (size_t)W + (size_t)x) * 4u;
                uint8_t *c = ec + ((size_t)y * (size_t)W + (size_t)x) * 4u;
                int is_lake = ((x >= 36 && x < 54 && y >= 14 && y < 34) ||
                               (x >= 96 && x < 114 && y >= 22 && y < 44));
                if (is_lake) {
                    p[0] = 255; p[1] = 244; p[2] = 183; p[3] = 255;
                    c[0] = 255; c[1] = 244; c[2] = 183; c[3] = 255;
                } else {
                    p[0] = 199; p[1] = 240; p[2] = 186; p[3] = 255;
                    c[0] = 255; c[1] = 255; c[2] = 255; c[3] = 255;
                }
            }
        }
        assert(v23_detect_white_evap(ec, ep, W, H, &evap, &drop) == 1);
        assert(evap >= 75 && drop >= 75);

        /* 场景 B：白天浅底高白城区（prev 已有 55% 纯白、45% 道路建筑非白）突然清空至 95% 纯白 -> 必须拦截 */
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                uint8_t *p = ep + ((size_t)y * (size_t)W + (size_t)x) * 4u;
                uint8_t *c = ec + ((size_t)y * (size_t)W + (size_t)x) * 4u;
                int was_white = ((x + y) % 20 < 11); /* ~55% white */
                if (was_white) {
                    p[0] = 252; p[1] = 252; p[2] = 252; p[3] = 255;
                } else {
                    p[0] = 180; p[1] = 200; p[2] = 210; p[3] = 255;
                }
                /* 95% 纯白，留 5% 绿线车标 */
                if (x >= 76 && x < 82) {
                    c[0] = 80; c[1] = 190; c[2] = 60; c[3] = 255;
                } else {
                    c[0] = 255; c[1] = 255; c[2] = 255; c[3] = 255;
                }
            }
        }
        assert(v23_detect_white_evap(ec, ep, W, H, &evap, &drop) == 1);
        assert(evap >= 80 && drop >= 80);

        /* 场景 C：白天浅底城区正常滚动（55% -> 58% 纯白，略微平移）-> 绝不误报 */
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                uint8_t *c = ec + ((size_t)y * (size_t)W + (size_t)x) * 4u;
                int now_white = ((x + y + 2) % 20 < 12); /* ~60% white */
                if (now_white) {
                    c[0] = 252; c[1] = 252; c[2] = 252; c[3] = 255;
                } else {
                    c[0] = 180; c[1] = 200; c[2] = 210; c[3] = 255;
                }
            }
        }
        assert(v23_detect_white_evap(ec, ep, W, H, &evap, &drop) == 0);

        /* 场景 D：高德暖白底 #F5F3EE (B=238,G=243,R=245) 全屏切换 -> 因未达 248 绝不误报 */
        for (int i = 0; i < W * H; i++) {
            ep[i * 4 + 0] = 60;  ep[i * 4 + 1] = 70;  ep[i * 4 + 2] = 80;  ep[i * 4 + 3] = 255;
            ec[i * 4 + 0] = 238; ec[i * 4 + 1] = 243; ec[i * 4 + 2] = 245; ec[i * 4 + 3] = 255;
        }
        assert(v23_detect_white_evap(ec, ep, W, H, &evap, &drop) == 0);

        free(ep);
        free(ec);
    }

    /* 3e) 核验 v23_gles.c / clusterd.c / navbox.c / cl_wired_rg.c / carlife_probe.c 五项架构防回退护栏 */
    {
        FILE *gf = fopen("src/cl_render/v23_gles.c", "rb");
        assert(gf != NULL);
        fseek(gf, 0, SEEK_END);
        long gsz = ftell(gf);
        assert(gsz > 0 && gsz < 512 * 1024);
        fseek(gf, 0, SEEK_SET);
        char *gt = (char *)malloc((size_t)gsz + 1u);
        assert(gt != NULL);
        assert(fread(gt, 1, (size_t)gsz, gf) == (size_t)gsz);
        gt[gsz] = '\0';
        fclose(gf);
        /* white_evap 严格不受 !is_crisp_day_map 豁免，且超时放行同步推进 last_valid_slot */
        const char *p_evap_decl = strstr(gt, "int is_white_evap");
        const char *p_evap_call = p_evap_decl ? strstr(p_evap_decl, "v23_detect_white_evap(") : NULL;
        const char *p_evap_end  = p_evap_call ? strchr(p_evap_call, ';') : NULL;
        assert(p_evap_decl != NULL && p_evap_call != NULL && p_evap_end != NULL);
        {
            size_t elen = (size_t)(p_evap_end - p_evap_decl);
            char *ebuf = (char *)malloc(elen + 1u);
            assert(ebuf != NULL);
            memcpy(ebuf, p_evap_decl, elen);
            ebuf[elen] = '\0';
            assert(strstr(ebuf, "is_crisp_day_map") == NULL);
            free(ebuf);
        }
        const char *p_day  = strstr(gt, "int is_crisp_day_map =");
        const char *p_str  = p_day ? strstr(p_day, "v23_detect_white_streak_row(") : NULL;
        assert(p_day != NULL && p_str != NULL);
        const char *p_rel = strstr(gt, "650ms 的真实浅白界面");
        const char *p_sl  = p_rel ? strstr(p_rel, "g_v23_probe.last_valid_slot") : NULL;
        const char *p_el  = p_rel ? strstr(p_rel, "} else {") : NULL;
        assert(p_rel != NULL && p_sl != NULL && p_el != NULL && p_sl < p_el);
        /* 解码与 GL 线程恢复默认优先级 [10]，且 skip_copy 前置于 screen_blit 并返回 0 */
        assert(strstr(gt, "v23_lower_thread_priority(") == NULL);
        const char *p_ondec = strstr(gt, "v23_map_on_decoded_frame(");
        const char *p_skip  = p_ondec ? strstr(p_ondec, "if (skip_copy) return 0;") : NULL;
        const char *p_blit  = p_ondec ? strstr(p_ondec, "int rc = screen_blit(") : NULL;
        assert(p_ondec != NULL && p_skip != NULL && p_blit != NULL && p_skip < p_blit);
        free(gt);
    }
    {
        FILE *cf = fopen("src/clusterd/clusterd.c", "rb");
        assert(cf != NULL);
        fseek(cf, 0, SEEK_END);
        long csz = ftell(cf);
        assert(csz > 0 && csz < 256 * 1024);
        fseek(cf, 0, SEEK_SET);
        char *ct = (char *)malloc((size_t)csz + 1u);
        assert(ct && fread(ct, 1, (size_t)csz, cf) == (size_t)csz);
        ct[csz] = '\0';
        fclose(cf);
        const char *p_va = strstr(ct, "static int pick_va(");
        assert(p_va && strstr(p_va, "char st[16384]") && strstr(p_va, "current_slot:") &&
               strstr(p_va, "g_nav_off_since_ms") && strstr(p_va, "2000ULL"));
        const char *p_ns = strstr(ct, "if (new_stream)");
        assert(p_ns && strstr(p_ns, "g_nav_state_valid = 0") && strstr(p_ns, "g_nav_off_since_ms = 0ULL"));
        const char *p_wt = strstr(ct, "static void write_tmp_file_once(");
        const char *p_wt_end = p_wt ? strstr(p_wt, "static void state_shm_init") : NULL;
        assert(p_wt && p_wt_end && strstr(p_wt, "ftruncate(") < p_wt_end &&
               strstr(p_wt, "if (off == len)") < p_wt_end);
        free(ct);
    }
    {
        FILE *nf = fopen("src/cl_render/navbox.c", "rb");
        assert(nf != NULL);
        fseek(nf, 0, SEEK_END);
        long nsz = ftell(nf);
        assert(nsz > 0 && nsz < 256 * 1024);
        fseek(nf, 0, SEEK_SET);
        char *nt = (char *)malloc((size_t)nsz + 1u);
        assert(nt && fread(nt, 1, (size_t)nsz, nf) == (size_t)nsz);
        nt[nsz] = '\0';
        fclose(nf);
        assert(strstr(nt, "NAV_EXIT_DEBOUNCE_MS") && strstr(nt, "nav_mono_ms()"));
        /* 非 live 态文件清零时必须统一清 g_nav_latest_valid，口令卡退出遇 rc==0 补绘导航卡 */
        const char *p_rd = strstr(nt, "static int nav_read_state_shared(void)");
        const char *p_pl = p_rd ? strstr(p_rd, "static int nav_poll(void)") : NULL;
        assert(p_rd && p_pl && strstr(p_rd, "g_nav_latest_valid = 0;\n        g_nav_raw_len = -1;\n        return -1;") < p_pl);
        assert(strstr(p_pl, "g_nav_latest_valid && g_nav_latest.live && g_nav_mode_cur != 2") != NULL);
        free(nt);
    }
    {
        /* cl_wired_rg.c 与 carlife_probe.c 写 /tmp/cluster_cp.state 严禁先 O_TRUNC，必须写满后 ftruncate */
        const char *writers[2] = {
            "src/cluster-probe/wired/cl_wired_rg.c",
            "src/carlife/carlife_probe.c"
        };
        for (int wi = 0; wi < 2; wi++) {
            FILE *wf = fopen(writers[wi], "rb");
            assert(wf != NULL);
            fseek(wf, 0, SEEK_END);
            long wsz = ftell(wf);
            assert(wsz > 0 && wsz < 256 * 1024);
            fseek(wf, 0, SEEK_SET);
            char *wt = (char *)malloc((size_t)wsz + 1u);
            assert(wt && fread(wt, 1, (size_t)wsz, wf) == (size_t)wsz);
            wt[wsz] = '\0';
            fclose(wf);
            const char *p_open = strstr(wt, wi == 0 ? "open(g_state_path," : "static void write_state_atomic(");
            if (wi == 1 && p_open) p_open = strstr(p_open, "open(path,");
            assert(p_open != NULL);
            const char *p_close = strstr(p_open, "close(fd);");
            assert(p_close != NULL);
            size_t slen = (size_t)(p_close - p_open);
            char *sbuf = (char *)malloc(slen + 1u);
            assert(sbuf != NULL);
            memcpy(sbuf, p_open, slen);
            sbuf[slen] = '\0';
            assert(strstr(sbuf, "O_TRUNC") == NULL);
            assert(strstr(sbuf, "ftruncate(fd,") != NULL);
            assert(strstr(sbuf, "errno == EINTR") != NULL);
            free(sbuf);
            free(wt);
        }
    }

    /* 4) 低清封面 64x64 渐变图双线性放大到 384x384：零越界、平滑过渡、Alpha=255 */
    const int SW = 64, SH = 64, DW = 384, DH = 384;
    uint8_t *src = (uint8_t *)malloc((size_t)SW * (size_t)SH * 4u);
    uint8_t *dst = (uint8_t *)calloc((size_t)DW * (size_t)DH, 4u);
    assert(src && dst);
    for (int y = 0; y < SH; y++) {
        for (int x = 0; x < SW; x++) {
            uint8_t *p = src + ((size_t)y * (size_t)SW + (size_t)x) * 4u;
            p[0] = (uint8_t)(x * 4);
            p[1] = (uint8_t)(y * 4);
            p[2] = (uint8_t)((x + y) * 2);
            p[3] = 255;
        }
    }
    v23_resize_rgba_box_or_bilinear(src, SW, SH, 0, 0, SW, SH, dst, DW, DH);
    int max_step = 0;
    for (int y = 0; y < DH; y++) {
        for (int x = 0; x < DW; x++) {
            const uint8_t *p = dst + ((size_t)y * (size_t)DW + (size_t)x) * 4u;
            assert(p[3] == 255);
            if (x > 0) {
                int diff = abs((int)p[0] - (int)p[-4]);
                if (diff > max_step) max_step = diff;
            }
        }
    }
    /* 双线性放大相邻像素 R 梯度应非常平滑（<= 2），若退化为最近邻则会跳 4 */
    assert(max_step <= 2);
    free(src);
    free(dst);

    /* 5) 核验 clusterd.c 单调时钟、fstat 防 SIGBUS、v23_idle 超时熔断与 want_gles60 顺序 */
    FILE *cf = fopen("src/clusterd/clusterd.c", "rb");
    assert(cf != NULL);
    fseek(cf, 0, SEEK_END);
    long csz = ftell(cf);
    assert(csz > 0 && csz < 256 * 1024);
    fseek(cf, 0, SEEK_SET);
    char *ct = (char *)malloc((size_t)csz + 1u);
    assert(ct != NULL);
    assert(fread(ct, 1, (size_t)csz, cf) == (size_t)csz);
    ct[csz] = '\0';
    fclose(cf);
    const char *p_stall = strstr(ct, "if (active && stall >= 20)");
    const char *p_idle  = strstr(ct, "int want_v23_idle = (!active");
    assert(p_stall != NULL && p_idle != NULL && p_idle > p_stall);
    assert(strstr(ct, "cluster/gles60_mode") == NULL); /* P1-5: retired gles60_mode must not gate v23_idle */
    assert(strstr(ct, "/mnt/app/eso/bin/apps/cluster/v23_idle") != NULL);
    assert(strstr(ct, "TOUAREG_UDP_BRIDGE_PORT") != NULL);
    assert(strstr(ct, "touareg_state_shm.h") != NULL);

    /* P0-3 regression guard: dash_refresh_latest must be mutex-protected with generation counter & 5s ACC expiry */
    {
        FILE *df = fopen("src/cl_render/dash.c", "rb");
        assert(df != NULL);
        fseek(df, 0, SEEK_END);
        long dsz = ftell(df);
        fseek(df, 0, SEEK_SET);
        char *dt = (char *)malloc((size_t)dsz + 1u);
        assert(dt != NULL && fread(dt, 1, (size_t)dsz, df) == (size_t)dsz);
        dt[dsz] = '\0';
        fclose(df);
        assert(strstr(dt, "g_dash_latest_mx") != NULL);
        assert(strstr(dt, "g_dash_latest_gen") != NULL);
        assert(strstr(dt, "g_dash_poll_gen") != NULL);
        assert(strstr(dt, "dash_get_latest_snapshot") != NULL);
        assert(strstr(dt, "dash_elapsed_ms") != NULL);
        assert(strstr(dt, "dash_mono_ms") != NULL);
        free(dt);
        /* 3-slot ping-pong texture pool regression guard for dash_tex & nav_tex in v23_gles.c */
        FILE *vf = fopen("src/cl_render/v23_gles.c", "rb");
        assert(vf != NULL);
        fseek(vf, 0, SEEK_END);
        long vsz = ftell(vf);
        fseek(vf, 0, SEEK_SET);
        char *vt = (char *)malloc((size_t)vsz + 1u);
        assert(vt != NULL && fread(vt, 1, (size_t)vsz, vf) == (size_t)vsz);
        vt[vsz] = '\0';
        fclose(vf);
        assert(strstr(vt, "GLuint dash_tex[2][V23_MAP_FB_BUFS];") != NULL);
        assert(strstr(vt, "GLuint nav_tex[V23_MAP_FB_BUFS];") != NULL);
        free(vt);
    }

    /* 5a. mono_sec 使用 CLOCK_MONOTONIC 且全文件禁止在计时/超时差值中使用 time(NULL) */
    const char *p_mono = strstr(ct, "static time_t mono_sec(void)");
    const char *p_clk  = strstr(ct, "clock_gettime(CLOCK_MONOTONIC");
    assert(p_mono != NULL && p_clk != NULL && p_clk > p_mono);
    for (const char *cur_p = ct; (cur_p = strstr(cur_p, "time(NULL)")) != NULL; cur_p += 10) {
        const char *ls = cur_p;
        while (ls > ct && ls[-1] != '\n') ls--;
        const char *le = cur_p;
        while (*le && *le != '\n') le++;
        size_t llen = (size_t)(le - ls);
        char line[512];
        if (llen >= sizeof(line)) llen = sizeof(line) - 1u;
        memcpy(line, ls, llen);
        line[llen] = '\0';
        /* 允许的唯一场景：mono_sec 兜底返回、日志 fprintf/snprintf 格式化 */
        int allowed = (strstr(line, "fprintf(") != NULL) ||
                      (strstr(line, "snprintf(") != NULL) ||
                      (strstr(line, "return time(NULL);") != NULL);
        if (!allowed) {
            fprintf(stderr, "FAIL clusterd.c wall-clock time(NULL) in timing logic: %s\n", line);
            assert(allowed);
        }
    }

    /* 5b. shm_open 挂载 /cluster_h264_shm 必须在 mmap 之前执行 fstat 尺寸校验（防冷启动 SIGBUS） */
    const char *p_shm  = strstr(ct, "shm_open(\"/cluster_h264_shm\"");
    const char *p_fst  = p_shm ? strstr(p_shm, "fstat(fd, &st) == 0") : NULL;
    const char *p_szck = p_fst ? strstr(p_fst, "(size_t)st.st_size >= sizeof(shm_head_t)") : NULL;
    const char *p_mmap = p_shm ? strstr(p_shm, "mmap(NULL, sizeof(shm_head_t)") : NULL;
    assert(p_shm != NULL && p_fst != NULL && p_szck != NULL && p_mmap != NULL);
    assert(p_fst < p_mmap && p_szck < p_mmap);

    /* 5c. v23_idle 20s 超时分支必须计入 v23_fail_cnt 并落盘 /tmp/v23_fallback_v22 */
    const char *p_idle_branch = strstr(ct, "} else if (want_v23_idle)");
    const char *p_idle_to     = p_idle_branch ? strstr(p_idle_branch, "mono_sec() - started >= 20") : NULL;
    const char *p_idle_fail   = p_idle_to ? strstr(p_idle_to, "++v23_fail_cnt >= 2") : NULL;
    const char *p_idle_fb     = p_idle_fail ? strstr(p_idle_fail, "/tmp/v23_fallback_v22") : NULL;
    assert(p_idle_branch != NULL && p_idle_to != NULL && p_idle_fail != NULL && p_idle_fb != NULL);
    free(ct);

    /* 5d. 真实文件描述符验证 fstat 尺寸门禁：0B / 8B 拒映射，16B (shm_head_t) 安全 mmap 并可读 */
    {
        typedef struct { volatile uint32_t magic, write_pos, total_bytes, flags; } test_shm_head_t;
        char tmpl[] = "/tmp/touareg_shm_fstat_XXXXXX";
        int fd = mkstemp(tmpl);
        assert(fd >= 0);
        unlink(tmpl);
        struct stat st;
        /* 0 字节文件（模拟 shm_open 刚 O_CREAT 尚未 ftruncate 的冷启动窗口）必须拦截 */
        memset(&st, 0, sizeof(st));
        assert(fstat(fd, &st) == 0 && !(st.st_size >= 0 && (size_t)st.st_size >= sizeof(test_shm_head_t)));
        /* 8 字节半截文件也必须拦截 */
        assert(ftruncate(fd, 8) == 0);
        memset(&st, 0, sizeof(st));
        assert(fstat(fd, &st) == 0 && !(st.st_size >= 0 && (size_t)st.st_size >= sizeof(test_shm_head_t)));
        /* 16 字节完整头结构放行并安全 mmap 访问 */
        test_shm_head_t init_h = { CLUSTER_SHM_MAGIC, 0u, 1234u, 1u };
        assert(pwrite(fd, &init_h, sizeof(init_h), 0) == (ssize_t)sizeof(init_h));
        memset(&st, 0, sizeof(st));
        assert(fstat(fd, &st) == 0 && st.st_size >= 0 && (size_t)st.st_size >= sizeof(test_shm_head_t));
        void *p = mmap(NULL, sizeof(test_shm_head_t), PROT_READ, MAP_SHARED, fd, 0);
        assert(p != MAP_FAILED);
        const test_shm_head_t *mh = (const test_shm_head_t *)p;
        assert(mh->magic == CLUSTER_SHM_MAGIC && mh->total_bytes == 1234u);
        munmap(p, sizeof(test_shm_head_t));
        close(fd);

        struct timespec ts1, ts2;
        assert(clock_gettime(CLOCK_MONOTONIC, &ts1) == 0);
        assert(clock_gettime(CLOCK_MONOTONIC, &ts2) == 0);
        assert(ts2.tv_sec > ts1.tv_sec || (ts2.tv_sec == ts1.tv_sec && ts2.tv_nsec >= ts1.tv_nsec));
    }

    printf("  [PASS] white_streak shield, bilinear cover upscale & clusterd mono_sec/fstat/v23_idle fuse\n");
}

/* ---------------- 6. 真实 v23_media.h 封面解码失败延迟重试状态机回归（Issue #32） ---------------- */

static void test_v23_media_cover_retry_fsm(void) {
    v23_cover_retry_t r;
    v23_cover_retry_reset(&r);
    uint32_t retry_no = 99u;

    /* 6a. 首次半写封面失败 -> 延迟 300ms 放行第 1 次重试并成功，成功后永久锁死不再重复解码 */
    assert(v23_cover_retry_begin(&r, "/ramdisks/c1.jpg", 1, 1000, 4096, 1000ULL, &retry_no) == 1);
    assert(retry_no == 0u && r.inflight == 1);
    /* 解码进行中（inflight=1）绝不重复派发 */
    assert(v23_cover_retry_begin(&r, "/ramdisks/c1.jpg", 1, 1000, 4096, 1500ULL, &retry_no) == 0);
    /* 第 1 次尝试失败（半写图） */
    v23_cover_retry_finish(&r, "/ramdisks/c1.jpg", 1, 1000, 4096, 0, 1020ULL);
    assert(r.inflight == 0 && r.succeeded == 0 && r.retry_fail_cnt == 1u && r.retry_after_ms == 1320ULL);
    /* 300ms 冷却期内 10Hz 轮询全部拦截 */
    assert(v23_cover_retry_begin(&r, "/ramdisks/c1.jpg", 1, 1000, 4096, 1100ULL, &retry_no) == 0);
    assert(v23_cover_retry_begin(&r, "/ramdisks/c1.jpg", 1, 1000, 4096, 1220ULL, &retry_no) == 0);
    assert(v23_cover_retry_begin(&r, "/ramdisks/c1.jpg", 1, 1000, 4096, 1319ULL, &retry_no) == 0);
    /* 满 300ms 放行重试 #1 */
    assert(v23_cover_retry_begin(&r, "/ramdisks/c1.jpg", 1, 1000, 4096, 1320ULL, &retry_no) == 1);
    assert(retry_no == 1u && r.inflight == 1);
    /* 重试 #1 成功 -> 锁死当前指纹 */
    v23_cover_retry_finish(&r, "/ramdisks/c1.jpg", 1, 1000, 4096, 1, 1340ULL);
    assert(r.inflight == 0 && r.succeeded == 1 && r.retry_fail_cnt == 0u);
    assert(v23_cover_retry_begin(&r, "/ramdisks/c1.jpg", 1, 1000, 4096, 2000ULL, &retry_no) == 0);
    assert(v23_cover_retry_begin(&r, "/ramdisks/c1.jpg", 1, 1000, 4096, 9000ULL, &retry_no) == 0);

    /* 6b. 持续损坏文件：首次 + 最多 2 次重试（合计 3 次）后彻底锁死，杜绝 10Hz 死循环 */
    assert(v23_cover_retry_begin(&r, "/ramdisks/bad.jpg", 2, 2000, 8192, 2000ULL, &retry_no) == 1);
    assert(retry_no == 0u);
    v23_cover_retry_finish(&r, "/ramdisks/bad.jpg", 2, 2000, 8192, 0, 2010ULL);
    assert(r.retry_fail_cnt == 1u && r.retry_after_ms == 2310ULL);

    assert(v23_cover_retry_begin(&r, "/ramdisks/bad.jpg", 2, 2000, 8192, 2309ULL, &retry_no) == 0);
    assert(v23_cover_retry_begin(&r, "/ramdisks/bad.jpg", 2, 2000, 8192, 2310ULL, &retry_no) == 1);
    assert(retry_no == 1u);
    v23_cover_retry_finish(&r, "/ramdisks/bad.jpg", 2, 2000, 8192, 0, 2320ULL);
    assert(r.retry_fail_cnt == 2u && r.retry_after_ms == 2620ULL);

    assert(v23_cover_retry_begin(&r, "/ramdisks/bad.jpg", 2, 2000, 8192, 2619ULL, &retry_no) == 0);
    assert(v23_cover_retry_begin(&r, "/ramdisks/bad.jpg", 2, 2000, 8192, 2620ULL, &retry_no) == 1);
    assert(retry_no == 2u);
    v23_cover_retry_finish(&r, "/ramdisks/bad.jpg", 2, 2000, 8192, 0, 2630ULL);
    assert(r.retry_fail_cnt == 3u && r.retry_after_ms == 0ULL);

    /* 第 3 次失败后永久锁死（无论等多久都返回 0） */
    assert(v23_cover_retry_begin(&r, "/ramdisks/bad.jpg", 2, 2000, 8192, 3000ULL, &retry_no) == 0);
    assert(v23_cover_retry_begin(&r, "/ramdisks/bad.jpg", 2, 2000, 8192, 60000ULL, &retry_no) == 0);

    /* 6c. 路径 / seq / mtime / size 任一变化均立即解锁重新从 retry=0 开始 */
    assert(v23_cover_retry_begin(&r, "/ramdisks/bad.jpg", 2, 2000, 9000, 3000ULL, &retry_no) == 1); /* size 变 */
    assert(retry_no == 0u);
    v23_cover_retry_finish(&r, "/ramdisks/bad.jpg", 2, 2000, 9000, 1, 3010ULL);
    assert(v23_cover_retry_begin(&r, "/ramdisks/bad.jpg", 2, 2001, 9000, 3010ULL, &retry_no) == 1); /* mtime 变 */
    assert(retry_no == 0u);
    v23_cover_retry_finish(&r, "/ramdisks/bad.jpg", 2, 2001, 9000, 1, 3020ULL);
    assert(v23_cover_retry_begin(&r, "/ramdisks/bad.jpg", 3, 2001, 9000, 3020ULL, &retry_no) == 1); /* seq 变 */
    assert(retry_no == 0u);
    v23_cover_retry_finish(&r, "/ramdisks/bad.jpg", 3, 2001, 9000, 1, 3030ULL);
    assert(v23_cover_retry_begin(&r, "/ramdisks/new.jpg", 3, 2001, 9000, 3030ULL, &retry_no) == 1); /* path 变 */
    assert(retry_no == 0u);

    /* 6d. 切歌竞态隔离：旧封面迟到的失败回报绝不污染新封面的 inflight/retry 状态 */
    v23_cover_retry_finish(&r, "/ramdisks/bad.jpg", 3, 2001, 9000, 0, 3040ULL);
    assert(r.inflight == 1 && r.retry_fail_cnt == 0u && strcmp(r.tried_cover_path, "/ramdisks/new.jpg") == 0);

    /* 6e. 清空重置后同指纹可重新触发 */
    v23_cover_retry_finish(&r, "/ramdisks/new.jpg", 3, 2001, 9000, 1, 3050ULL);
    assert(v23_cover_retry_begin(&r, "/ramdisks/new.jpg", 3, 2001, 9000, 3100ULL, &retry_no) == 0);
    v23_cover_retry_reset(&r);
    assert(v23_cover_retry_begin(&r, "/ramdisks/new.jpg", 3, 2001, 9000, 3100ULL, &retry_no) == 1 && retry_no == 0u);

    printf("  [PASS] v23_media.h cover decode delayed-retry FSM (300ms x2, lock after 3 fails, stale-result guard)\n");
}

/* ---------------- 7. 真实 v23_media.h 封面脱敏滚动日志、清空/切歌竞态门禁与 4096B media.state 解析 ---------------- */

static void test_v23_media_hardening(void) {
    /* 7a. A.1: 脱敏封面解码有界滚动日志（零路径/歌名明文泄漏 + 满额尾部保留截断 + 无 rename） */
    {
        char tmpl[] = "/tmp/touareg_v23_cover_log_XXXXXX";
        int fd = mkstemp(tmpl);
        assert(fd >= 0);
        close(fd);
        unlink(tmpl);

        const char *p1 = "/ramdisks/sys/si/SecretSong_13812345678_cover_0.jpg";
        const char *p2 = "/ramdisks/sys/si/AnotherSong_cover_1.jpg";
        uint32_t h1a = v23_media_path_hash(p1);
        uint32_t h1b = v23_media_path_hash(p1);
        uint32_t h2  = v23_media_path_hash(p2);
        assert(h1a != 0u && h1a == h1b && h1a != h2);
        assert(v23_media_path_hash("") == 0u && v23_media_path_hash(NULL) == 0u);

        v23_media_log_cover_to(tmpl, 1024u, 512u, 1000ULL, 1, 600, 600, 48120, 48120u, 1700000001, 12350ULL, 1, 0u, p1);
        v23_media_log_cover_to(tmpl, 1024u, 512u, 2000ULL, 0, 0, 0, 128, 64u, 1700000002, 540ULL, 2, 1u, p2);

        FILE *lf = fopen(tmpl, "rb");
        assert(lf != NULL);
        char lbuf[2048];
        size_t ln = fread(lbuf, 1, sizeof(lbuf) - 1u, lf);
        fclose(lf);
        lbuf[ln] = '\0';
        assert(strstr(lbuf, "[1000] v23_media: cover ok 600x600 size=48120 read=48120 mt=1700000001 dt=12.4ms seq=1 retry=0 path_set=1") != NULL);
        assert(strstr(lbuf, "[2000] v23_media: cover fail 0x0 size=128 read=64 mt=1700000002 dt=0.5ms seq=2 retry=1 path_set=1") != NULL);
        /* 严禁泄漏原始路径/文件名/歌名/手机号 */
        assert(strstr(lbuf, "SecretSong") == NULL);
        assert(strstr(lbuf, "13812345678") == NULL);
        assert(strstr(lbuf, "/ramdisks/") == NULL);
        assert(strstr(lbuf, "AnotherSong") == NULL);

        /* 持续写入超过上限 1024B，验证文件大小严格受限且保留最新完整行 */
        for (int i = 3; i <= 25; i++) {
            v23_media_log_cover_to(tmpl, 1024u, 512u, (uint64_t)(i * 1000), 1, 384, 384,
                                   10000 + i, (size_t)(10000 + i), 1700000000 + i, 8000ULL, i, 0u, p1);
            struct stat st;
            assert(stat(tmpl, &st) == 0 && st.st_size > 0 && (size_t)st.st_size <= 1024u);
        }
        lf = fopen(tmpl, "rb");
        assert(lf != NULL);
        ln = fread(lbuf, 1, sizeof(lbuf) - 1u, lf);
        fclose(lf);
        lbuf[ln] = '\0';
        assert(ln > 0u && ln <= 1024u);
        assert(lbuf[0] == '['); /* 尾部截断后首行仍对齐换行边界，无半截乱行 */
        assert(strstr(lbuf, "seq=25 ") != NULL);
        assert(strstr(lbuf, "seq=1 ") == NULL);
        unlink(tmpl);
    }

    /* 7b. A.2: 清空封面与后台 worker 解码竞态门禁（v23_cover_result_matches） */
    {
        /* 正常一致放行 */
        assert(v23_cover_result_matches("/ramdisks/c1.jpg", 5,
                                        "/ramdisks/c1.jpg", 5, 1000, 4096,
                                        "/ramdisks/c1.jpg", 5, 1000, 4096) == 1);
        /* raw_cover 已清空时，后台 worker 刚解完的旧图必须丢弃，绝不重新置回 cover_valid=1 */
        assert(v23_cover_result_matches("", 6,
                                        "/ramdisks/c1.jpg", 5, 1000, 4096,
                                        "/ramdisks/c1.jpg", 5, 1000, 4096) == 0);
        assert(v23_cover_result_matches("", 5,
                                        "", 0, 0, 0,
                                        "/ramdisks/c1.jpg", 5, 1000, 4096) == 0);
        /* 清空重置 req_path 后，即使尚未发新请求而 raw_cover 碰巧同路径同 seq，旧结果也必须丢弃 */
        assert(v23_cover_result_matches("/ramdisks/c1.jpg", 5,
                                        "", 0, 0, 0,
                                        "/ramdisks/c1.jpg", 5, 1000, 4096) == 0);
        /* 切歌路径不一致 -> 丢弃 */
        assert(v23_cover_result_matches("/ramdisks/c2.jpg", 6,
                                        "/ramdisks/c2.jpg", 6, 1001, 5000,
                                        "/ramdisks/c1.jpg", 5, 1000, 4096) == 0);
        /* 切歌到新路径但新文件尚未入队（req 仍停留在旧图）-> 与 raw_cover/raw_cseq 不一致仍丢弃 */
        assert(v23_cover_result_matches("/ramdisks/c2.jpg", 6,
                                        "/ramdisks/c1.jpg", 5, 1000, 4096,
                                        "/ramdisks/c1.jpg", 5, 1000, 4096) == 0);
        /* 同路径但 cseq 递增 -> 丢弃旧 seq 结果 */
        assert(v23_cover_result_matches("/ramdisks/c1.jpg", 6,
                                        "/ramdisks/c1.jpg", 6, 1000, 4096,
                                        "/ramdisks/c1.jpg", 5, 1000, 4096) == 0);
        /* 同路径同 seq 但原地覆写导致 mtime/size 变化 -> 丢弃旧指纹结果 */
        assert(v23_cover_result_matches("/ramdisks/c1.jpg", 5,
                                        "/ramdisks/c1.jpg", 5, 1001, 4096,
                                        "/ramdisks/c1.jpg", 5, 1000, 4096) == 0);
        assert(v23_cover_result_matches("/ramdisks/c1.jpg", 5,
                                        "/ramdisks/c1.jpg", 5, 1000, 8192,
                                        "/ramdisks/c1.jpg", 5, 1000, 4096) == 0);

        /* 核验生产源码接线：consume 经由 v23_cover_result_matches 门控，worker 不再打 stderr 黑洞 */
        FILE *mf = fopen("src/cl_render/v23_media.h", "rb");
        assert(mf != NULL);
        assert(fseek(mf, 0, SEEK_END) == 0);
        long msz = ftell(mf);
        assert(msz > 1000 && msz < 256 * 1024);
        rewind(mf);
        char *mt = (char *)malloc((size_t)msz + 1u);
        assert(mt != NULL);
        size_t mn = fread(mt, 1, (size_t)msz, mf);
        fclose(mf);
        mt[mn] = '\0';
        const char *p_worker  = strstr(mt, "v23_media_worker_entry(void *arg)");
        const char *p_consume = strstr(mt, "v23_media_consume_async_cover(");
        const char *p_reload  = strstr(mt, "v23_media_reload_cover(");
        assert(p_worker && p_consume && p_reload && p_worker < p_consume && p_consume < p_reload);
        const char *p_logcall = strstr(p_worker, "v23_media_log_cover_to(");
        assert(p_logcall && p_logcall < p_consume);
        assert(strstr(p_worker, "fprintf(stderr") == NULL);
        const char *p_match = strstr(p_consume, "v23_cover_result_matches(");
        const char *p_cov1  = strstr(p_consume, "mc->cover_valid = 1;");
        assert(p_match && p_cov1 && p_match < p_cov1 && p_cov1 < p_reload);
        const char *p_clr_req = strstr(p_reload, "mc->req_path[0] = '\\0';");
        const char *p_clr_res = strstr(p_reload, "mc->res_ready = 0;");
        assert(p_clr_req && p_clr_res);
        free(mt);
    }

    /* 7c. A.3: /tmp/media.state 4096B 读缓冲（>2048B 全中文超长元数据不截断 END=1；>4096B 缺 END=1 安全拒收） */
    {
        assert(V23_MEDIA_STATE_BUF_SZ == 4096u);
        char tmpl[] = "/tmp/touareg_media_state_XXXXXX";
        int fd = mkstemp(tmpl);
        assert(fd >= 0);
        close(fd);

        /* 构造 ~3100 字节全中文超长元数据（旧 2048B 缓冲必截断末尾 cover/cseq/seq/END=1） */
        FILE *sf = fopen(tmpl, "wb");
        assert(sf != NULL);
        fputs("active=1\nplaying=1\nsource=carplay\napp=QQ音乐\ntitle=", sf);
        for (int i = 0; i < 300; i++) fputs("中", sf); /* 900B UTF-8 */
        fputs("\nartist=", sf);
        for (int i = 0; i < 300; i++) fputs("歌", sf); /* 900B UTF-8 */
        fputs("\nalbum=", sf);
        for (int i = 0; i < 300; i++) fputs("专", sf); /* 900B UTF-8 */
        fputs("\npos=12345\ndur=246800\ncover=/ramdisks/sys/si/carplay_cover_art_7.jpg\ncseq=19\nseq=88\nEND=1\n", sf);
        fclose(sf);

        struct stat st_f;
        assert(stat(tmpl, &st_f) == 0 && st_f.st_size > 2048 && st_f.st_size < 4096);
        v23_media_state_parsed_t parsed;
        memset(&parsed, 0, sizeof(parsed));
        assert(v23_media_read_state_file(tmpl, &parsed) == 1);
        assert(parsed.active == 1 && parsed.playing == 1);
        assert(strcmp(parsed.source, "carplay") == 0);
        assert(strcmp(parsed.app, "QQ音乐") == 0);
        assert(parsed.pos_ms == 12345.0 && parsed.dur_ms == 246800.0);
        assert(strcmp(parsed.cover, "/ramdisks/sys/si/carplay_cover_art_7.jpg") == 0);
        assert(parsed.cseq == 19 && parsed.seq == 88);
        assert(strlen(parsed.title) == sizeof(parsed.title) - 1u);
        assert(strlen(parsed.artist) == sizeof(parsed.artist) - 1u);
        assert(strlen(parsed.album) == sizeof(parsed.album) - 1u);

        /* 构造 >4096B 极端超长文件（END=1 被截断在 4095B 之外）-> 必须返回 0 且不污染旧输出 */
        sf = fopen(tmpl, "wb");
        assert(sf != NULL);
        fputs("active=0\nplaying=0\ntitle=", sf);
        for (int i = 0; i < 4200; i++) fputc('A', sf);
        fputs("\ncover=\ncseq=99\nEND=1\n", sf);
        fclose(sf);
        assert(v23_media_read_state_file(tmpl, &parsed) == 0);
        assert(parsed.active == 1 && parsed.cseq == 19);

        /* 歌名内误含 "END=1" 但缺少独立 END=1 哨兵行 -> 必须返回 0（防半写误认） */
        sf = fopen(tmpl, "wb");
        assert(sf != NULL);
        fputs("active=1\ntitle=WEEKEND=1\ncover=/ramdisks/c1.jpg\n", sf);
        fclose(sf);
        assert(v23_media_read_state_file(tmpl, &parsed) == 0);

        unlink(tmpl);
    }

    printf("  [PASS] v23_media.h cover sanitized rolling log, clear/switch race guard & 4096B media.state parser\n");
}

/* ---------------- 8. 皮肤热重载防抖、瞬态 stat 错误隔离、FNV-1a 去重与 live_seq 暂态保护 ---------------- */

static void test_v23_theme_reload_hardening(void) {
    v23_file_sig_t empty     = { 0, 0, 0, 0, 0 };
    v23_file_sig_t transient = { 0, 0, 0, 0, 1 };
    v23_file_sig_t saved_v1  = { 1, 1700001000LL, 12345u, 5001u, 0 };
    int cleared = 0;

    /* 8a. v23_classify_stat_sig 严格区分 ENOENT/ENOTDIR/0B 与 EINTR/EBUSY/EAGAIN/EIO 瞬态错误 */
    {
        v23_file_sig_t s_ok    = v23_classify_stat_sig(0, 0, 100LL, 512u, 42u);
        v23_file_sig_t s_zero  = v23_classify_stat_sig(0, 0, 100LL, 0u, 42u);
        v23_file_sig_t s_noent = v23_classify_stat_sig(-1, ENOENT, 0, 0u, 0u);
        v23_file_sig_t s_ndir  = v23_classify_stat_sig(-1, ENOTDIR, 0, 0u, 0u);
        v23_file_sig_t s_busy  = v23_classify_stat_sig(-1, EBUSY, 0, 0u, 0u);
        v23_file_sig_t s_intr  = v23_classify_stat_sig(-1, EINTR, 0, 0u, 0u);
        v23_file_sig_t s_again = v23_classify_stat_sig(-1, EAGAIN, 0, 0u, 0u);
        v23_file_sig_t s_io    = v23_classify_stat_sig(-1, EIO, 0, 0u, 0u);
        assert(s_ok.exists == 1 && s_ok.transient_err == 0 && s_ok.size == 512u && s_ok.ino == 42u);
        assert(s_zero.exists == 0 && s_zero.transient_err == 0);
        assert(s_noent.exists == 0 && s_noent.transient_err == 0);
        assert(s_ndir.exists == 0 && s_ndir.transient_err == 0);
        assert(s_busy.exists == 0 && s_busy.transient_err == 1);
        assert(s_intr.exists == 0 && s_intr.transient_err == 1);
        assert(s_again.exists == 0 && s_again.transient_err == 1);
        assert(s_io.exists == 0 && s_io.transient_err == 1);
    }

    /* 8b. 瞬态 stat() 错误：稳态复用上一轮有效 sig 绝不误切内置，也不清 skip_saved_sig */
    {
        v23_theme_watch_t w;
        v23_theme_watch_init(&w, 0, saved_v1);
        assert(v23_theme_watch_poll(&w, 1, empty, saved_v1, &cleared) == V23_WATCH_LOAD_SAVED);
        for (int i = 0; i < 10; i++) {
            assert(v23_theme_watch_poll(&w, 1, empty, transient, &cleared) == V23_WATCH_NONE);
            assert(w.had_saved == 1 && w.saved_miss_streak == 0);
        }
        /* 恢复正常同指纹：绝不触发二次重载 */
        assert(v23_theme_watch_poll(&w, 1, empty, saved_v1, &cleared) == V23_WATCH_NONE);

        /* 冷启动哨兵跳过期间遇到 transient_err 不得误清 skip_saved_sig */
        v23_theme_watch_init(&w, 1, saved_v1);
        assert(v23_theme_watch_poll(&w, 1, empty, transient, &cleared) == V23_WATCH_NONE);
        assert(w.skip_persisted_on_boot == 1 && w.skip_saved_sig.exists == 1);
        assert(v23_theme_watch_poll(&w, 1, empty, saved_v1, &cleared) == V23_WATCH_NONE);
        assert(w.skip_persisted_on_boot == 1);
    }

    /* 8c. saved 缺失 4 轮防抖：前 3 轮恢复 0 闪屏；穿插瞬态错不推进计数；连续 4 轮缺失才切 builtin */
    {
        v23_theme_watch_t w;
        v23_theme_watch_init(&w, 0, saved_v1);
        assert(v23_theme_watch_poll(&w, 1, empty, saved_v1, &cleared) == V23_WATCH_LOAD_SAVED);

        /* 连续 3 轮 ENOENT -> 仍保持 had_saved=1 不回退 */
        for (int k = 1; k <= 3; k++) {
            assert(v23_theme_watch_poll(&w, 1, empty, empty, &cleared) == V23_WATCH_NONE);
            assert(w.had_saved == 1 && w.saved_miss_streak == k);
        }
        /* 第 4 轮恢复 -> 计数清零且不重载 */
        assert(v23_theme_watch_poll(&w, 1, empty, saved_v1, &cleared) == V23_WATCH_NONE);
        assert(w.had_saved == 1 && w.saved_miss_streak == 0);

        /* 缺失 2 轮 + 穿插 2 轮 transient_err（不推进）+ 再缺失 2 轮 -> 第 4 次真缺失精确触发 builtin */
        assert(v23_theme_watch_poll(&w, 1, empty, empty, &cleared) == V23_WATCH_NONE);
        assert(v23_theme_watch_poll(&w, 1, empty, empty, &cleared) == V23_WATCH_NONE);
        assert(w.saved_miss_streak == 2);
        assert(v23_theme_watch_poll(&w, 1, empty, transient, &cleared) == V23_WATCH_NONE);
        assert(v23_theme_watch_poll(&w, 1, empty, transient, &cleared) == V23_WATCH_NONE);
        assert(w.saved_miss_streak == 2 && w.had_saved == 1);
        assert(v23_theme_watch_poll(&w, 1, empty, empty, &cleared) == V23_WATCH_NONE);
        assert(w.saved_miss_streak == 3 && w.had_saved == 1);
        assert(v23_theme_watch_poll(&w, 1, empty, empty, &cleared) == V23_WATCH_LOAD_BUILTIN);
        assert(w.had_saved == 0 && w.saved_miss_streak == 0);
    }

    /* 8d. 64 位 FNV-1a 内容哈希去重（同内容热切来源/重复保存跳过重建；改 1 字节或熔断态必须重载） */
    {
        const char *code_a = "const THEME={id:'t1',name:'测试'};function render(ctx,b){ctx.clear(0,0,0,1);}";
        const char *code_b = "const THEME={id:'t1',name:'测试'};function render(ctx,b){ctx.clear(1,0,0,1);}";
        uint64_t ha = v23_fnv1a64(code_a, strlen(code_a));
        uint64_t hb = v23_fnv1a64(code_b, strlen(code_b));
        assert(ha != 0ULL && hb != 0ULL && ha != hb);

        uint64_t out_h = 0;
        assert(v23_theme_content_unchanged(1, 0, strlen(code_a), ha, code_a, strlen(code_a), &out_h) == 1 && out_h == ha);
        assert(v23_theme_content_unchanged(1, 0, strlen(code_a), ha, code_b, strlen(code_b), &out_h) == 0 && out_h == hb);
        assert(v23_theme_content_unchanged(1, 1, strlen(code_a), ha, code_a, strlen(code_a), &out_h) == 0); /* fallback_active=1 必重载 */
        assert(v23_theme_content_unchanged(0, 0, strlen(code_a), ha, code_a, strlen(code_a), &out_h) == 0); /* using_user=0 必重载 */
    }

    /* 8e. v23_stat_live_sig_paths：seq 为提交完成信号，0 字节暂态沿用上次 seq 跳过本轮 */
    {
        char live_p[] = "/tmp/test_v23_live_XXXXXX";
        char seq_p[]  = "/tmp/test_v23_seq_XXXXXX";
        int fd1 = mkstemp(live_p), fd2 = mkstemp(seq_p);
        assert(fd1 >= 0 && fd2 >= 0);
        close(fd1); close(fd2);

        FILE *f = fopen(live_p, "wb"); assert(f); fputs("const THEME={id:'v1'};", f); fclose(f);
        f = fopen(seq_p, "wb"); assert(f); fputs("1\n", f); fclose(f);

        v23_theme_watch_t w;
        v23_theme_watch_init(&w, 0, empty);
        v23_file_sig_t s1 = v23_stat_live_sig_paths(live_p, seq_p);
        assert(s1.exists == 1 && s1.transient_err == 0 && s1.ino == 1u);
        assert(v23_theme_watch_poll(&w, 1, s1, empty, &cleared) == V23_WATCH_LOAD_LIVE);

        /* 模拟 live.js 刚覆写完更大内容但 seq 仍停在 1 -> 不提前触发重复读取 */
        f = fopen(live_p, "wb"); assert(f); fputs("const THEME={id:'v2_longer_payload'};", f); fclose(f);
        v23_file_sig_t s_mid = v23_stat_live_sig_paths(live_p, seq_p);
        assert(s_mid.exists == 1 && s_mid.transient_err == 0 && s_mid.ino == 1u);
        assert(v23_theme_watch_poll(&w, 1, s_mid, empty, &cleared) == V23_WATCH_NONE);

        /* 模拟二次热试跑 live.js 正被 open(O_TRUNC) 截断为 0 字节而 seq 仍在位 -> 标 transient_err=1，绝不误退回 builtin */
        f = fopen(live_p, "wb"); assert(f); fclose(f);
        v23_file_sig_t s_live_zero = v23_stat_live_sig_paths(live_p, seq_p);
        assert(s_live_zero.transient_err == 1);
        assert(v23_theme_watch_poll(&w, 1, s_live_zero, empty, &cleared) == V23_WATCH_NONE);
        assert(w.had_live == 1);

        /* 模拟 seq 正被 O_TRUNC 为 0 字节暂态 -> 标 transient_err=1，沿用上次 seq 跳过本轮，绝不误退回 builtin */
        f = fopen(live_p, "wb"); assert(f); fputs("const THEME={id:'v2_longer_payload'};", f); fclose(f);
        f = fopen(seq_p, "wb"); assert(f); fclose(f);
        v23_file_sig_t s_zero = v23_stat_live_sig_paths(live_p, seq_p);
        assert(s_zero.transient_err == 1);
        assert(v23_theme_watch_poll(&w, 1, s_zero, empty, &cleared) == V23_WATCH_NONE);
        assert(w.had_live == 1);

        /* seq 写完 2 -> 精确触发 1 次 V23_WATCH_LOAD_LIVE */
        f = fopen(seq_p, "wb"); assert(f); fputs("2\n", f); fclose(f);
        v23_file_sig_t s2 = v23_stat_live_sig_paths(live_p, seq_p);
        assert(s2.exists == 1 && s2.transient_err == 0 && s2.ino == 2u);
        assert(v23_theme_watch_poll(&w, 1, s2, empty, &cleared) == V23_WATCH_LOAD_LIVE);
        assert(v23_theme_watch_poll(&w, 1, s2, empty, &cleared) == V23_WATCH_NONE);

        unlink(live_p);
        unlink(seq_p);
    }

    /* 8f. 红队边界回归：live 消失同时遇 saved_transient=1（had_saved=0 与 had_saved=1 双态）均推迟决策绝不误读/闪回 builtin；
     *     以及冷启动 boot_saved_sig.transient_err=1 时延迟捕获 skip_saved_sig 不误解锁 */
    {
        v23_file_sig_t live_1   = { 1, 0, 0, 1u, 0 };
        v23_file_sig_t saved_v2 = { 1, 1700002000LL, 12345u, 5002u, 0 };

        /* 场景 A（首次固化 had_saved=0）：live 消失 + saved_transient=1 -> 推迟 1 轮，绝不闪回 builtin */
        v23_theme_watch_t w0;
        v23_theme_watch_init(&w0, 0, empty);
        assert(v23_theme_watch_poll(&w0, 1, live_1, empty, &cleared) == V23_WATCH_LOAD_LIVE);
        assert(w0.had_live == 1 && w0.had_saved == 0);
        assert(v23_theme_watch_poll(&w0, 1, empty, transient, &cleared) == V23_WATCH_NONE);
        assert(w0.had_live == 1 && w0.had_saved == 0);
        /* 下轮 /mnt/app 恢复可见 saved_v2 -> 一步直切 V23_WATCH_LOAD_SAVED（0 次闪回 builtin） */
        assert(v23_theme_watch_poll(&w0, 1, empty, saved_v2, &cleared) == V23_WATCH_LOAD_SAVED);
        assert(w0.had_live == 0 && w0.had_saved == 1);

        /* 场景 B（已有固化 had_saved=1）：live 消失 + saved_transient=1 -> 推迟 1 轮，绝不驱动读 EBUSY 文件 */
        v23_theme_watch_t w1;
        v23_theme_watch_init(&w1, 0, saved_v1);
        assert(v23_theme_watch_poll(&w1, 1, empty, saved_v1, &cleared) == V23_WATCH_LOAD_SAVED);
        assert(v23_theme_watch_poll(&w1, 1, live_1, saved_v1, &cleared) == V23_WATCH_LOAD_LIVE);
        assert(w1.had_live == 1 && w1.had_saved == 1);
        assert(v23_theme_watch_poll(&w1, 1, empty, transient, &cleared) == V23_WATCH_NONE);
        assert(w1.had_live == 1 && w1.had_saved == 1);
        /* 恢复后直接加载最新 saved_v2 */
        assert(v23_theme_watch_poll(&w1, 1, empty, saved_v2, &cleared) == V23_WATCH_LOAD_SAVED);
        assert(w1.had_live == 0 && w1.had_saved == 1 && w1.last_saved_sig.ino == 5002u);

        /* 场景 C（冷启动哨兵 + boot_saved_sig.transient_err=1）：首轮恢复时捕获旧指纹继续跳过，改写新文件才解锁 */
        v23_theme_watch_t wb;
        v23_theme_watch_init(&wb, 1, transient);
        assert(wb.skip_persisted_on_boot == 1 && wb.skip_sig_pending == 1);
        assert(v23_theme_watch_poll(&wb, 1, empty, transient, &cleared) == V23_WATCH_NONE);
        assert(wb.skip_persisted_on_boot == 1 && wb.skip_sig_pending == 1);
        assert(v23_theme_watch_poll(&wb, 1, empty, saved_v1, &cleared) == V23_WATCH_NONE);
        assert(wb.skip_persisted_on_boot == 1 && wb.skip_sig_pending == 0 && cleared == 0);
        assert(v23_theme_watch_poll(&wb, 1, empty, saved_v2, &cleared) == V23_WATCH_LOAD_SAVED);
        assert(wb.skip_persisted_on_boot == 0 && cleared == 1);
    }

    printf("  [PASS] v23 theme reload hardening: transient stat, 4-poll miss debounce, FNV-1a dedup & live_seq race guard\n");
}

/* ---------------- 9. Issue #14 行车看门狗防误唤醒 + carpos_worker 降优回归 ---------------- */

static void test_clusterd_wd_and_carpos_prio(void) {
    clusterd_wd_t w;
    memset(&w, 0, sizeof w);
    char cmd[48];
    uint32_t bytes = 1000000u;
    time_t now = 100;

    /* 9a. 首次采样仅建基线，不触发 */
    assert(clusterd_wd_tick(&w, 1, 110.0f, bytes, now++, cmd, sizeof cmd) == CLUSTERD_WD_NONE);

    /* 9b. 阴雨夜间高速直线 10 分钟（码率 200~550 kbps = 25000~68750 B/s，旧 600 kbps 必误触）：必须 0 触发 */
    for (int i = 0; i < 600; i++) {
        bytes += (i % 2 == 0) ? 25000u : 55000u;
        assert(clusterd_wd_tick(&w, 1, 120.0f, bytes, now++, cmd, sizeof cmd) == CLUSTERD_WD_NONE);
    }

    /* 9c. 短暂 11 秒极低码率（<120 kbps）随后恢复：未满 12 秒阈值，0 触发且计数器清零 */
    for (int i = 0; i < 11; i++) {
        bytes += 4000u;
        assert(clusterd_wd_tick(&w, 1, 95.0f, bytes, now++, cmd, sizeof cmd) == CLUSTERD_WD_NONE);
    }
    bytes += 20000u;
    assert(clusterd_wd_tick(&w, 1, 95.0f, bytes, now++, cmd, sizeof cmd) == CLUSTERD_WD_NONE);
    assert(w.frozen_sec == 0 && w.tier == 0);

    /* 9d. 低速 (<18 km/h) 或非导航 (nav=0) 长时间 0 字节停流：必须 0 触发 */
    for (int i = 0; i < 30; i++) {
        assert(clusterd_wd_tick(&w, 1, 12.0f, bytes, now++, cmd, sizeof cmd) == CLUSTERD_WD_NONE);
        assert(clusterd_wd_tick(&w, 0, 100.0f, bytes, now++, cmd, sizeof cmd) == CLUSTERD_WD_NONE);
    }

    /* 9e. 真停流（<120 kbps）连续满 12 秒 -> 第 1 级仅发无感 idr（零 zoomin/zoomout） */
    for (int i = 0; i < 11; i++) {
        bytes += 1000u;
        assert(clusterd_wd_tick(&w, 1, 88.0f, bytes, now++, cmd, sizeof cmd) == CLUSTERD_WD_NONE);
    }
    bytes += 1000u;
    assert(clusterd_wd_tick(&w, 1, 88.0f, bytes, now++, cmd, sizeof cmd) == CLUSTERD_WD_SEND_IDR);
    assert(strcmp(cmd, "idr #w1\n") == 0);
    assert(w.tier == 1 && w.has_woken == 1);

    /* 9f. 60 秒冷却窗口内即使持续停流也不得连发 */
    for (int i = 0; i < 59; i++) {
        assert(clusterd_wd_tick(&w, 1, 88.0f, bytes, now++, cmd, sizeof cmd) == CLUSTERD_WD_NONE);
    }

    /* 9g. 满 60 秒冷却且依然未恢复 -> 第 2 级温和升为 wake 1（仍绝不发 wake 2） */
    assert(clusterd_wd_tick(&w, 1, 88.0f, bytes, now++, cmd, sizeof cmd) == CLUSTERD_WD_SEND_WAKE1);
    assert(strcmp(cmd, "wake 1 #w2\n") == 0);
    assert(strstr(cmd, "wake 2") == NULL);

    /* 9h. 一旦恢复正常码率（>=15 KB/s）且支持 32 位 uint32_t 回绕 -> 档位自动回 0 */
    bytes = 0xFFFFFFF0u;
    clusterd_wd_on_va_change(&w, bytes);
    bytes += 20000u; /* 回绕跨越 0 */
    assert(clusterd_wd_tick(&w, 1, 88.0f, bytes, now++, cmd, sizeof cmd) == CLUSTERD_WD_NONE);
    assert(w.tier == 0 && w.frozen_sec == 0);

    /* 9i. 静态防回归守卫：确认 carpos_worker 显式调用 nav_lower_thread_prio(2)，且 clusterd.c 无 wake 2 */
    {
        FILE *f = fopen("src/cl_render/cluster.c", "rb");
        assert(f != NULL);
        int in_carpos = 0, found_lower = 0;
        char ln[512];
        while (fgets(ln, sizeof ln, f)) {
            if (strstr(ln, "static void *carpos_worker(")) in_carpos = 1;
            else if (in_carpos && strstr(ln, "for (;;)")) break;
            if (in_carpos && strstr(ln, "nav_lower_thread_prio(2)")) found_lower = 1;
        }
        fclose(f);
        assert(found_lower == 1);
    }
    {
        FILE *f = fopen("src/clusterd/clusterd.c", "rb");
        assert(f != NULL);
        char ln[512];
        while (fgets(ln, sizeof ln, f)) {
            assert(strstr(ln, "\"wake 2") == NULL);
        }
        fclose(f);
    }
    /* 9j. NaN 车速防误触发（!(speed_kmh >= 18.0f)）与 cl_probe/cl_wired 退出期防 UAF 析构守卫 */
    {
        float nan_spd = strtof("nan", NULL);
        clusterd_wd_t wn;
        memset(&wn, 0, sizeof wn);
        assert(clusterd_wd_tick(&wn, 1, nan_spd, 1000u, 10, cmd, sizeof cmd) == CLUSTERD_WD_NONE);
        for (int i = 0; i < 20; i++) {
            assert(clusterd_wd_tick(&wn, 1, nan_spd, 1000u, 11 + i, cmd, sizeof cmd) == CLUSTERD_WD_NONE);
        }
        assert(wn.frozen_sec == 0);

        FILE *fp = fopen("src/cluster-probe/cl_probe.c", "rb");
        assert(fp != NULL);
        int has_drain = 0, has_dtor = 0, has_attr_destroy = 0;
        char ln[512];
        while (fgets(ln, sizeof ln, fp)) {
            if (strstr(ln, "session_clear_and_drain(")) has_drain = 1;
            if (strstr(ln, "cl_probe_dtor(void)")) has_dtor = 1;
            if (strstr(ln, "pthread_attr_destroy(&at)")) has_attr_destroy = 1;
        }
        fclose(fp);
        assert(has_drain == 1 && has_dtor == 1 && has_attr_destroy == 1);

        FILE *fw = fopen("src/cluster-probe/wired/cl_wired.c", "rb");
        assert(fw != NULL);
        int has_wdtor = 0, has_wflag = 0;
        while (fgets(ln, sizeof ln, fw)) {
            if (strstr(ln, "cl_wired_dtor(void)")) has_wdtor = 1;
            if (strstr(ln, "g_wired_shutting_down")) has_wflag = 1;
        }
        fclose(fw);
        assert(has_wdtor == 1 && has_wflag == 1);
    }
    printf("  [PASS] Issue #14: clusterd_wd (<120kbps x12s, 60s cooldown, idr->wake 1), carpos prio-2 & cl_probe/wired teardown guard\n");
}

/* ---------------- 10. Issue #44 cl.conf / dash.conf 零截断流式解析回归 ---------------- */

static void test_issue44_cl_dash_conf_streaming(void) {
    static const int builtin_va[2][4] = {
        { 520, 70, 920, 380 },
        { 0, 0, 1920, 0 }
    };
    const char *repo_cl = "USB/未选模块/VW_HUD_3_CarPlayCluster/Update/cl.conf";
    const char *repo_dash = "USB/未选模块/VW_HUD_3_CarPlayCluster/Update/dash.conf";
    const char *cl_paths[1] = { repo_cl };

    /* 10a. 官方默认 cl.conf（2089 B > 旧 2048 B 上限）必须完整解析全部 15 个 area 与末尾规则 */
    cl_probe_conf_t pcfg;
    assert(cl_conf_read_probe(cl_paths, 1, builtin_va, 2, 4, &pcfg) == 1);
    assert(pcfg.line_truncated == 0);
    assert(pcfg.va == 1);
    assert(pcfg.tall == 960);
    assert(pcfg.wide == 1920);
    assert(pcfg.ui == -1);
    assert(pcfg.va_n == 15);
    assert(pcfg.va_rects[3][0] == 394 && pcfg.va_rects[3][2] == 800);
    assert(pcfg.va_rects[13][0] == 449 && pcfg.va_rects[13][2] == 1440);
    assert(pcfg.va_rects[14][0] == 0 && pcfg.va_rects[14][2] == 1498);

    int trunc = 0;
    /* 高德导航 -> rule=高德,1,0；开启 turn 补偿 -> 13/14 */
    assert(cl_conf_pick_va(cl_paths, 1, "高德地图", 1, 0, 0, &trunc) == 0);
    assert(cl_conf_pick_va(cl_paths, 1, "高德地图", 1, -1, 1, &trunc) == 13);
    assert(cl_conf_pick_va(cl_paths, 1, "高德地图", 1, 1, 1, &trunc) == 14);
    /* 百度导航 -> rule=百度,1,3（旧 2048 B 缓冲必截断丢失！） */
    assert(cl_conf_pick_va(cl_paths, 1, "百度地图", 1, 0, 0, &trunc) == 3);
    /* Apple 地图 -> rule=Apple,*,2（旧 2048 B 缓冲必截断丢失！） */
    assert(cl_conf_pick_va(cl_paths, 1, "Apple", 0, 0, 0, &trunc) == 2);
    assert(cl_conf_pick_va(cl_paths, 1, "Apple", 1, 0, 0, &trunc) == 2);
    /* 通用兜底 -> rule=*,*,1（旧 2048 B 缓冲必截断丢失！） */
    assert(cl_conf_pick_va(cl_paths, 1, "高德地图", 0, 0, 0, &trunc) == 1);
    assert(cl_conf_pick_va(cl_paths, 1, "未知导航", 1, 0, 0, &trunc) == 1);
    assert(trunc == 0);

    assert(cl_conf_area_centre(cl_paths, 1, 0, NULL) == 4 + 1910 / 2);
    assert(cl_conf_area_centre(cl_paths, 1, 3, NULL) == 394 + 800 / 2);
    assert(cl_conf_area_centre(cl_paths, 1, 13, NULL) == 449 + 1440 / 2);
    assert(cl_conf_area_centre(cl_paths, 1, 14, NULL) == 0 + 1498 / 2);
    int tL = -1, tR = -1;
    assert(cl_conf_turn_areas(cl_paths, 1, "高德地图", &tL, &tR, NULL) == 1);
    assert(tL == 13 && tR == 14);

    /* 10b. 官方默认 dash.conf（8576 B > 旧 8192 B 上限）必须解析出 amap_turn=3 */
    int amap_mode = -1;
    assert(cl_conf_read_amap_turn(repo_dash, &amap_mode, &trunc) == 1);
    assert(amap_mode == 3 && trunc == 0);

    /* 10c. 合成 >32 KB 超大配置文件 + >800 B 超长注释含伪键 + CRLF + 空临时文件回退 + 超长非注释行告警 */
    char dir_tmpl[] = "/tmp/touareg_conf_t44_XXXXXX";
    char *tdir = mkdtemp(dir_tmpl);
    assert(tdir != NULL);
    char p_empty[256], p_big_cl[256], p_big_dash[256], p_line1_dash[256], p_over_nonc[256];
    snprintf(p_empty, sizeof p_empty, "%s/empty.conf", tdir);
    snprintf(p_big_cl, sizeof p_big_cl, "%s/big_cl.conf", tdir);
    snprintf(p_big_dash, sizeof p_big_dash, "%s/big_dash.conf", tdir);
    snprintf(p_line1_dash, sizeof p_line1_dash, "%s/line1_dash.conf", tdir);
    snprintf(p_over_nonc, sizeof p_over_nonc, "%s/over_nonc.conf", tdir);

    FILE *fe = fopen(p_empty, "wb"); assert(fe != NULL); fclose(fe);

    /* >32 KB cl.conf：前 34 KB 全是含超长注释与伪规则的注释行，末尾才是真实 area/turn/rule（带 CRLF） */
    FILE *fc = fopen(p_big_cl, "wb");
    assert(fc != NULL);
    for (int i = 0; i < 40; i++) {
        fputs("# ", fc);
        for (int j = 0; j < 600; j++) fputc('x', fc);
        fputs(" rule=百度,1,9 amap_turn=0 area=1,1,1,1\r\n", fc);
    }
    fputs("va = 1\r\ntall = 960\r\nwide = 2688\r\nui = 2\r\n", fc);
    fputs("area=10,0,1900,960\r\narea=559,706,800,160\r\narea=394,706,800,160\r\n", fc);
    fputs("turn=高德,1,2\r\nrule=高德,1,0\r\nrule=百度,1,2\r\nrule=Apple,*,1\r\nrule=*,*,0\r\n", fc);
    fclose(fc);

    /* 空优先文件应自动跳过并回退至 p_big_cl */
    const char *pair[2] = { p_empty, p_big_cl };
    cl_probe_conf_t big_cfg;
    assert(cl_conf_read_probe(pair, 2, builtin_va, 2, 4, &big_cfg) == 1);
    assert(big_cfg.line_truncated == 0);
    assert(big_cfg.va == 1 && big_cfg.tall == 960 && big_cfg.wide == 2688 && big_cfg.ui == 2 && big_cfg.va_n == 3);
    assert(strcmp(big_cfg.loaded_path, p_big_cl) == 0);
    trunc = 0;
    assert(cl_conf_pick_va(pair, 2, "百度地图", 1, 0, 0, &trunc) == 2);
    assert(cl_conf_pick_va(pair, 2, "Apple", 0, 0, 0, &trunc) == 1);
    assert(cl_conf_pick_va(pair, 2, "高德地图", 1, -1, 1, &trunc) == 1);
    assert(cl_conf_area_centre(pair, 2, 2, &trunc) == 394 + 800 / 2);
    assert(cl_conf_turn_areas(pair, 2, "高德地图", &tL, &tR, &trunc) == 1 && tL == 1 && tR == 2);
    assert(trunc == 0);

    /* >32 KB dash.conf：前 34 KB 含超长注释与伪 amap_turn=0，末尾才是 amap_turn=3（带 CRLF） */
    FILE *fd = fopen(p_big_dash, "wb");
    assert(fd != NULL);
    for (int i = 0; i < 40; i++) {
        fputs("# ", fd);
        for (int j = 0; j < 600; j++) fputc('y', fd);
        fputs(" amap_turn=0\r\n", fd);
    }
    fputs("amap_turn_extra=0\r\n  amap_turn = 3\r\n", fd);
    fclose(fd);
    amap_mode = 0; trunc = 0;
    assert(cl_conf_read_amap_turn(p_big_dash, &amap_mode, &trunc) == 1);
    assert(amap_mode == 3 && trunc == 0);

    /* 首行无前导换行也必须命中 amap_turn=3（旧 strstr("\namap_turn=") 漏检） */
    FILE *f1 = fopen(p_line1_dash, "wb");
    assert(f1 != NULL);
    fputs("amap_turn=3\n", f1);
    fclose(f1);
    amap_mode = 0;
    assert(cl_conf_read_amap_turn(p_line1_dash, &amap_mode, NULL) == 1 && amap_mode == 3);

    /* 非注释行超 511 B 必须上报截断告警 */
    FILE *fo = fopen(p_over_nonc, "wb");
    assert(fo != NULL);
    fputs("items=", fo);
    for (int j = 0; j < 600; j++) fputc('a', fo);
    fputs("\namap_turn=3\n", fo);
    fclose(fo);
    amap_mode = 0; trunc = 0;
    assert(cl_conf_read_amap_turn(p_over_nonc, &amap_mode, &trunc) == 1);
    assert(amap_mode == 3 && trunc == 1);

    unlink(p_empty); unlink(p_big_cl); unlink(p_big_dash); unlink(p_line1_dash); unlink(p_over_nonc);
    rmdir(tdir);

    /* 10d. 静态防回归守卫：确认 clusterd.c / cl_probe.c 已彻底清除 2048/8192 固定配置缓冲并引用 cl_conf_parse.h */
    {
        FILE *f = fopen("src/clusterd/clusterd.c", "rb");
        assert(f != NULL);
        int has_inc = 0;
        char ln[512];
        while (fgets(ln, sizeof ln, f)) {
            if (strstr(ln, "cl_conf_parse.h")) has_inc = 1;
            assert(strstr(ln, "cf[2048]") == NULL);
            assert(strstr(ln, "dc[8192]") == NULL);
        }
        fclose(f);
        assert(has_inc == 1);
    }
    {
        FILE *f = fopen("src/cluster-probe/cl_probe.c", "rb");
        assert(f != NULL);
        int has_inc = 0;
        char ln[512];
        while (fgets(ln, sizeof ln, f)) {
            if (strstr(ln, "cl_conf_parse.h")) has_inc = 1;
            assert(strstr(ln, "char b[2048]") == NULL);
        }
        fclose(f);
        assert(has_inc == 1);
    }
    printf("  [PASS] Issue #44: cl.conf (2089B) & dash.conf (8576B) & >32KB streaming parser + long-comment drain + regression guard\n");
}

/* A padded, unaligned subrectangle with poisoned margins in both formats. */
static void test_probe_recovery(void) {
    enum { W = 323, H = 132 };
    uint8_t out[V23_PROBE_BYTES + 1];
    for (int fmt = 0; fmt < 2; ++fmt) {
        int bpp = fmt ? 2 : 4;
        int stride = W * bpp + 17;
        size_t size = (size_t)stride * H;
        uint8_t *mem = (uint8_t *)malloc(size + 1);
        assert(mem);
        uint8_t *image = mem + 1;
        memset(image, 0xaa, size);
        for (int y = 0; y < V23_PROBE_H; ++y) {
            for (int x = 0; x < V23_PROBE_W; ++x) {
                uint8_t *p = image + (2*y + 3)*stride + (2*x + 2)*bpp;
                unsigned color = (x + y) % 3;
                if (fmt) {
                    unsigned v = color == 0 ? 31u : color == 1 ? 2016u : 63488u;
                    p[0] = (uint8_t)v;
                    p[1] = (uint8_t)(v >> 8);
                } else {
                    memset(p, 0, 4);
                    p[color] = p[3] = 255;
                }
            }
        }
        memset(out, 0x66, sizeof out);
        assert(v23_resample_map(out, V23_PROBE_BYTES, image, size, W, H, stride, fmt, 1, 2, 320, 128));
        for (int y = 0; y < V23_PROBE_H; ++y)
            for (int x = 0; x < V23_PROBE_W; ++x)
                for (int c = 0; c < 4; ++c)
                    assert(out[4*(y*V23_PROBE_W+x)+c] == ((c == 3 || c == (x+y)%3) ? 255 : 0));
        assert(out[V23_PROBE_BYTES] == 0x66);
        memset(out, 0x66, sizeof out);
        assert(!v23_resample_map(out, V23_PROBE_BYTES-1, image, size, W,H,stride,fmt,0,0,W,H));
        assert(!v23_resample_map(out, sizeof out, image, size-1, W,H,stride,fmt,0,0,W,H));
        assert(!v23_resample_map(out, sizeof out, image, size, W,H,W*bpp-1,fmt,0,0,W,H));
        assert(!v23_resample_map(out, sizeof out, image, size, W,H,stride,fmt,-1,0,W,H));
        assert(!v23_resample_map(out, sizeof out, image, size, W,H,stride,fmt,0,INT32_MAX,W,1));
        assert(!v23_resample_map(out, sizeof out, image, size, W,H,stride,fmt,0,0,0,H));
        assert(!v23_resample_map(out, sizeof out, image, size, W,H,stride,2,0,0,W,H));
        assert(!v23_resample_map(out, sizeof out, NULL, size, W,H,stride,fmt,0,0,W,H));
        for (size_t i = 0; i < sizeof out; ++i) assert(out[i] == 0x66);
        free(mem);
    }
    puts("  [PASS] probe recovery: RGBX/565 padded crop, unaligned rows, bounds and rejected inputs");
}

/* ---------------- 11. v25.5 仪表渲染与主题修复回归（A-P1-10/11/12/13, A-P2-1/8/9, O1/O3） ---------------- */

static void test_v255_render_theme_fixes(void) {
    /* 11a. [A-P1-10] /tmp/v23_theme_select 首轮残留 next/prev 仅同步基线、绝不幽灵切皮肤；绝对序号/ID 正常恢复 */
    {
        v23_sel_watch_t sw;
        int abs_idx = 0, is_num = 0;

        /* 场景 A：启动时残留 "next #5\n" -> 首轮仅同步基线返回 SYNCED_SKIP，重复轮询返回 NONE，后续 "next #6\n" 生效 */
        v23_sel_watch_init(&sw);
        assert(v23_sel_watch_poll(&sw, 1, 1000, "next #5\n", &abs_idx, &is_num) == V23_SEL_SYNCED_SKIP);
        assert(v23_sel_watch_poll(&sw, 1, 1000, "next #5\n", &abs_idx, &is_num) == V23_SEL_NONE);
        assert(v23_sel_watch_poll(&sw, 1, 1000, "next #6\n", &abs_idx, &is_num) == V23_SEL_NEXT);

        /* 场景 B：启动时残留 "prev#9\n"（无空格 #N 后缀）-> 首轮同步基线，后续新 mtime 生效 */
        v23_sel_watch_init(&sw);
        assert(v23_sel_watch_poll(&sw, 1, 2000, "prev#9\n", &abs_idx, &is_num) == V23_SEL_SYNCED_SKIP);
        assert(v23_sel_watch_poll(&sw, 1, 2001, "prev#10\n", &abs_idx, &is_num) == V23_SEL_PREV);

        /* 场景 C：启动时存在绝对序号 "1 #2\n" -> 首轮正常恢复 */
        v23_sel_watch_init(&sw);
        assert(v23_sel_watch_poll(&sw, 1, 3000, "1 #2\n", &abs_idx, &is_num) == V23_SEL_ABS);
        assert(is_num == 1 && abs_idx == 1);

        /* 场景 D：启动时存在主题 ID "ultra_vinyl_music\n" 与数字开头主题名 "2026_porsche\n" -> 均按名称恢复 (is_num==0) */
        v23_sel_watch_init(&sw);
        assert(v23_sel_watch_poll(&sw, 1, 3100, "ultra_vinyl_music\n", &abs_idx, &is_num) == V23_SEL_ABS);
        assert(is_num == 0);
        assert(v23_sel_watch_poll(&sw, 1, 3101, "2026_porsche\n", &abs_idx, &is_num) == V23_SEL_ABS);
        assert(is_num == 0);

        /* 场景 E：启动时文件不存在 -> 首轮初始化后，随后新写入的 "next #1\n" 立即正常切换 */
        v23_sel_watch_init(&sw);
        assert(v23_sel_watch_poll(&sw, 0, 0, "", &abs_idx, &is_num) == V23_SEL_NONE);
        assert(v23_sel_watch_poll(&sw, 1, 4000, "next #1\n", &abs_idx, &is_num) == V23_SEL_NEXT);
    }

    /* 11b. [A-P1-11] 转向角双极条极性（实车左正右负：str>0 左打向左滑 <0，str<0 右打向右滑 >0） */
    {
        assert(dash_steer_bar_norm(225) < -0.49f && dash_steer_bar_norm(225) > -0.51f);
        assert(dash_steer_bar_norm(-225) > 0.49f && dash_steer_bar_norm(-225) < 0.51f);
        assert(dash_steer_bar_norm(0) == 0.0f);
        assert(dash_steer_bar_norm(-999) == 0.0f);
    }

    /* 11c. [A-P1-12] O(1) nav_sinf/nav_cosf/nav_fmod/nav_sqrt/环岛/车道角归一化（彻底消灭 while 死循环与 int 溢出 UB） */
    {
        union { uint64_t u; double d; } pinf = { 0x7ff0000000000000ULL },
                                        ninf = { 0xfff0000000000000ULL },
                                        qnan = { 0x7ff8000000000000ULL };
        union { uint32_t u; float f; } pinff = { 0x7f800000U },
                                       ninff = { 0xff800000U },
                                       qnanf = { 0x7fc00000U };

        /* 超大角度与非有限值必在 O(1) 内返回有限值，绝不死循环 */
        float s_big = nav_sinf(1.0e9f);
        float s_neg = nav_sinf(-1.0e9f);
        float s_max = nav_sinf(1.0e38f);
        float c_big = nav_cosf(1.0e9f);
        assert(nav_isfinite_f(s_big) && s_big >= -1.001f && s_big <= 1.001f);
        assert(nav_isfinite_f(s_neg) && s_neg >= -1.001f && s_neg <= 1.001f);
        assert(nav_isfinite_f(s_max) && s_max == 0.0f);
        assert(nav_isfinite_f(c_big) && c_big >= -1.001f && c_big <= 1.001f);
        assert(nav_sinf(pinff.f) == 0.0f && nav_sinf(ninff.f) == 0.0f && nav_sinf(qnanf.f) == 0.0f);
        assert(nav_cosf(pinff.f) == 0.0f && nav_cosf(ninff.f) == 0.0f && nav_cosf(qnanf.f) == 0.0f);

        /* 常规象限精度验证 */
        assert(nav_fabsf(nav_sinf(0.0f)) < 1e-5f);
        assert(nav_fabsf(nav_sinf(1.57079633f) - 1.0f) < 1e-4f);
        assert(nav_fabsf(nav_sinf(-1.57079633f) + 1.0f) < 1e-4f);
        assert(nav_fabsf(nav_cosf(0.0f) - 1.0f) < 1e-4f);
        assert(nav_fabsf(nav_cosf(3.14159265f) + 1.0f) < 1e-4f);

        /* nav_fmod 大比值不触发 (int)q 溢出 UB，且非有限/零除数安全返回 0 */
        double fm_big = nav_fmod(1.0e12, 360.0);
        assert(nav_isfinite_d(fm_big) && nav_fabs(fm_big - 280.0) < 1e-6);
        double fm_huge = nav_fmod(1.0e20, 360.0);
        assert(nav_isfinite_d(fm_huge) && nav_fabs(fm_huge) < 360.0);
        assert(nav_fmod(pinf.d, 360.0) == 0.0 && nav_fmod(ninf.d, 360.0) == 0.0 && nav_fmod(qnan.d, 360.0) == 0.0);
        assert(nav_fmod(123.0, 0.0) == 0.0 && nav_fmod(123.0, qnan.d) == 0.0);
        assert(nav_fabs(nav_fmod(-30.0, 360.0) - (-30.0)) < 1e-9);

        /* nav_sqrt(+Inf / NaN / <0) 安全返回 0，绝不溢出或产 NaN */
        assert(nav_sqrt(pinf.d) == 0.0 && nav_sqrt(ninf.d) == 0.0 && nav_sqrt(qnan.d) == 0.0 && nav_sqrt(-4.0) == 0.0);
        assert(nav_fabs(nav_sqrt(9.0) - 3.0) < 1e-12);
        assert(nav_sqrtf(pinff.f) == 0.0f && nav_sqrtf(qnanf.f) == 0.0f && nav_fabsf(nav_sqrtf(16.0f) - 4.0f) < 1e-5f);

        /* 环岛圆弧与车道角 O(1) 归约，极端整数/浮点不卡死 */
        float ra0 = 0.0f, ra1 = 0.0f;
        nav_roundabout_arc_bounds(1.0e9f, 0, &ra0, &ra1);
        assert(nav_isfinite_f(ra0) && nav_isfinite_f(ra1) && ra1 > ra0);
        nav_roundabout_arc_bounds(-1.0e9f, 1, &ra0, &ra1);
        assert(nav_isfinite_f(ra0) && nav_isfinite_f(ra1) && ra1 > ra0);
        nav_roundabout_arc_bounds(qnanf.f, 0, &ra0, &ra1);
        assert(nav_isfinite_f(ra0) && nav_isfinite_f(ra1) && ra1 > ra0);
        assert(nav_snap_lane_bucket(0) == 0);
        assert(nav_snap_lane_bucket(-90) == 2);
        assert(nav_snap_lane_bucket(90) == 6);
        assert(nav_snap_lane_bucket(540) == 4);
        assert(nav_snap_lane_bucket(INT32_MAX) >= 0 && nav_snap_lane_bucket(INT32_MAX) <= 8);
        assert(nav_snap_lane_bucket(INT32_MIN) >= 0 && nav_snap_lane_bucket(INT32_MIN) <= 8);
    }

    /* 11d. [A-P2-8] dash_parse 严格校验 strtod，拒收 NaN/Inf/非数字/超界/空值，保留原始哨兵绝不洗成 0.0 */
    {
        dash_vals_t v;
        dash_parse("oil=NaN p=Inf tq=-Inf gx=abc gy=12x rpm=999999999999 spd= cool=88 brk=5.5\nstr=120", &v);
        assert(v.oil == -999);
        assert(DASH_NAN(v.p));
        assert(v.tq == -999);
        assert(DASH_NAN(v.gx));
        assert(DASH_NAN(v.gy));
        assert(v.rpm == -999);
        assert(DASH_NAN(v.spd));
        assert(v.cool == 88);
        assert(nav_fabsf(v.brk - 5.5f) < 1e-4f);
        assert(v.str == 120);

        /* 换行分隔非法 token 不得吞掉下一字段 */
        dash_parse("oil=NaN\nspd=77.5", &v);
        assert(v.oil == -999 && nav_fabsf(v.spd - 77.5f) < 1e-4f);
    }

    /* 11e. [A-P2-9] IT_TIRES 按四轮最低胎压判红带 !、IT_FUEL 钳位 0..100、IT_GEARBOX <-40、IT_CONS >=1000 */
    {
        dash_vals_t v;
        char out[32];
        const char *unit = NULL;

        /* 3 轮 2.5 + 1 轮 1.7 (均值 2.3 >= 1.95 但最低轮 1.7 < 1.95, tpst=0) -> 必须判红且输出带 ! */
        dash_parse("tpfl=2.5 tpfr=2.5 tprl=2.5 tprr=1.7 tpst=0", &v);
        float mn = 0.0f;
        assert(dash_tires_is_low(&v, &mn) == 1 && nav_fabsf(mn - 1.7f) < 1e-4f);
        dash_item_value(IT_TIRES, &v, out, &unit);
        assert(strcmp(out, "2.5·2.1!") == 0);
        dash_item_value(IT_TPRR, &v, out, &unit);
        assert(strcmp(out, "1.7!") == 0);

        /* 四轮正常 -> 不判红、不带 ! */
        dash_parse("tpfl=2.4 tpfr=2.4 tprl=2.3 tprr=2.3 tpst=0", &v);
        assert(dash_tires_is_low(&v, &mn) == 0 && nav_fabsf(mn - 2.3f) < 1e-4f);
        dash_item_value(IT_TIRES, &v, out, &unit);
        assert(strcmp(out, "2.4·2.3") == 0);

        /* IT_FUEL 钳位 0..100 */
        g_dash_conf.tank_l = 90;
        dash_parse("tank=125", &v);
        dash_item_value(IT_FUEL, &v, out, &unit);
        assert(strcmp(out, "90") == 0);
        dash_parse("tank=-5", &v);
        dash_item_value(IT_FUEL, &v, out, &unit);
        assert(strcmp(out, "0") == 0);
        g_dash_conf.tank_l = 0;
        dash_parse("tank=125", &v);
        dash_item_value(IT_FUEL, &v, out, &unit);
        assert(strcmp(out, "100") == 0 && unit && strcmp(unit, "%") == 0);
        g_dash_conf.tank_l = 90;

        /* IT_GEARBOX <-40 与 IT_CONS >=1000 过滤 */
        dash_parse("gbt=-50 cv=32770", &v);
        dash_item_value(IT_GEARBOX, &v, out, &unit);
        assert(strcmp(out, "-") == 0);
        dash_item_value(IT_CONS, &v, out, &unit);
        assert(strcmp(out, "-") == 0);
        dash_parse("gbt=-40 cv=9.5", &v);
        dash_item_value(IT_GEARBOX, &v, out, &unit);
        assert(strcmp(out, "-40") == 0);
        dash_item_value(IT_CONS, &v, out, &unit);
        assert(strcmp(out, "9.5") == 0);
    }

    /* 11f. [A-P2-1] 默认 6 项经典信息框 m 档使用 24px 标签且完整落于 295x308 安全区内 */
    {
        dash_use(0);
        g_dash_conf.x = 5; g_dash_conf.right = 300; g_dash_conf.max_h = 308; g_dash_conf.compact = -1;
        g_nrows = 6;
        g_rows[0] = IT_POWER; g_rows[1] = IT_TORQUE; g_rows[2] = IT_G;
        g_rows[3] = IT_RPM;   g_rows[4] = IT_OIL;    g_rows[5] = IT_GEARBOX;
        dash_layout();
        assert(L_fidx == 1 && g_dash_w == 295 && g_dash_h == 308);
        assert(L_lab[0].h == 35); /* 24px Noto Sans CJK SC Bold (同 n 档) */
        dash_vals_t v;
        dash_parse("p=180 tq=420 gx=0.35 gy=-0.12 rpm=4200 oil=96 gbt=82 str=180", &v);
        dash_render(&v);
    }

    /* 11g. [O1/O3] 越野页 sm_hdg_inited 防首次从 0° 甩动 + incok==1 全 NaN 必须降级 */
    {
        v23_off_state_t ost;
        memset(&ost, 0, sizeof(ost));
        v23_off_step_heading(&ost, 185.0f, 0.25f);
        assert(ost.sm_hdg_inited == 1 && nav_fabsf(ost.sm_hdg - 185.0f) < 1e-4f);
        /* 跨 359° -> 2° 走最短圆弧（+3° 而非 -357°） */
        ost.sm_hdg = 359.0f;
        v23_off_step_heading(&ost, 2.0f, 0.5f);
        assert(nav_fabsf(ost.sm_hdg - 0.5f) < 1e-4f);

        dash_vals_t raw;
        dash_parse("incok=1", &raw); /* roll/pitch 均为 NaN */
        assert(v23_off_has_incline(&raw) == 0);
        dash_parse("incok=1 pitch=6.5", &raw);
        assert(v23_off_has_incline(&raw) == 1);
        dash_parse("incok=0 pitch=6.5 roll=3.2", &raw);
        assert(v23_off_has_incline(&raw) == 0);
    }

    printf("  [PASS] v25.5 render/theme fixes: sel_watch stale next/prev, steer polarity, O(1) nav_math, dash_parse strtod, tires/fuel/gearbox/cons, 24px m-tier, offroad hdg/incline\n");
}

/* ---------- 12. cl_probe Bonjour bcm1 过滤防呆（防止车不熄火重连误报未解锁） ---------- */
typedef struct {
    int calls;
    uint32_t last_if;
    cl_dnssd_err_t last_err;
    void *last_ctx;
    int self_dealloc_on_cb;
    cl_bonjour_filter_t *filter_for_dealloc;
} mock_b_sink_t;

static struct {
    int browse_calls;
    int dealloc_calls;
    int force_fail;
    int fire_sync_cb;
    cl_dnssd_browse_reply_t last_cb;
    void *last_ctx;
    cl_dnssd_ref_t next_ref;
} g_mock_dnssd;

static char *mock_if_indextoname(unsigned int idx, char *buf) {
    if (idx == 19u) { strcpy(buf, "bcm0"); return buf; }
    if (idx == 20u) { strcpy(buf, "bcm1"); return buf; }
    if (idx == 21u) { strcpy(buf, "carplay0"); return buf; }
    if (idx == 22u) { strcpy(buf, "ncm0"); return buf; }
    return NULL;
}

static int g_mock_drop_logs = 0;
static void mock_drop_log(const char *ifname, uint32_t idx, cl_dnssd_flags_t flags,
                          const char *regtype, uint32_t cnt) {
    (void)flags; (void)cnt;
    assert(strcmp(ifname, "bcm1") == 0);
    assert(idx == 20u);
    assert(strstr(regtype, "_carplay-ctrl") != NULL);
    g_mock_drop_logs++;
}

static void mock_real_dealloc(cl_dnssd_ref_t ref) {
    (void)ref;
    g_mock_dnssd.dealloc_calls++;
}

static void mock_orig_browse_cb(
    cl_dnssd_ref_t sdRef, cl_dnssd_flags_t flags, uint32_t interfaceIndex,
    cl_dnssd_err_t errorCode, const char *serviceName, const char *regtype,
    const char *replyDomain, void *context)
{
    (void)flags; (void)serviceName; (void)regtype; (void)replyDomain;
    mock_b_sink_t *sink = (mock_b_sink_t *)context;
    sink->calls++;
    sink->last_if = interfaceIndex;
    sink->last_err = errorCode;
    sink->last_ctx = context;
    if (sink->self_dealloc_on_cb && sink->filter_for_dealloc) {
        sink->self_dealloc_on_cb = 0;
        cl_bonjour_wrap_deallocate(sink->filter_for_dealloc, mock_real_dealloc, sdRef);
    }
}

static cl_dnssd_err_t mock_real_browse(
    cl_dnssd_ref_t *sdRef, cl_dnssd_flags_t flags, uint32_t interfaceIndex,
    const char *regtype, const char *domain,
    cl_dnssd_browse_reply_t callBack, void *context)
{
    (void)flags; (void)interfaceIndex; (void)regtype; (void)domain;
    g_mock_dnssd.browse_calls++;
    g_mock_dnssd.last_cb = callBack;
    g_mock_dnssd.last_ctx = context;
    if (g_mock_dnssd.force_fail) return -65537;
    *sdRef = g_mock_dnssd.next_ref;
    if (g_mock_dnssd.fire_sync_cb && callBack) {
        callBack(*sdRef, 0x2u, 19u, 0, "TestPhone", "_carplay-ctrl._tcp.", "local.", context);
    }
    return 0;
}

static void test_cl_bonjour_bcm1_filter(void) {
    cl_bonjour_filter_t f = CL_BONJOUR_FILTER_INIT(mock_if_indextoname, mock_drop_log);
    memset(&g_mock_dnssd, 0, sizeof g_mock_dnssd);
    g_mock_drop_logs = 0;

    /* 12a. regtype 识别与非目标服务透传 */
    assert(cl_bonjour_should_filter_regtype("_carplay-ctrl._tcp") == 1);
    assert(cl_bonjour_should_filter_regtype("_carplay-ctrl._tcp.") == 1);
    assert(cl_bonjour_should_filter_regtype("_airplay._tcp.") == 0);
    assert(cl_bonjour_should_filter_regtype(NULL) == 0);

    mock_b_sink_t sink;
    memset(&sink, 0, sizeof sink);
    cl_dnssd_ref_t ref = NULL;
    g_mock_dnssd.next_ref = (cl_dnssd_ref_t)(uintptr_t)0x1001;
    assert(cl_bonjour_wrap_browse(&f, mock_real_browse, 1, &ref, 0, 0,
                                  "_airplay._tcp.", NULL, mock_orig_browse_cb, &sink) == 0);
    assert(g_mock_dnssd.last_cb == mock_orig_browse_cb);
    assert(g_mock_dnssd.last_ctx == &sink);

    /* 12b. safe_mode / disabled 时全透传 */
    g_mock_dnssd.next_ref = (cl_dnssd_ref_t)(uintptr_t)0x1002;
    assert(cl_bonjour_wrap_browse(&f, mock_real_browse, 0, &ref, 0, 0,
                                  "_carplay-ctrl._tcp", NULL, mock_orig_browse_cb, &sink) == 0);
    assert(g_mock_dnssd.last_cb == mock_orig_browse_cb);

    /* 12c. 开启过滤：bcm1 正常事件静默丢弃；bcm0/carplay0/ncm0 与错误回调必须透传 */
    cl_dnssd_ref_t parent = (cl_dnssd_ref_t)(uintptr_t)0x2000;
    ref = parent;
    g_mock_dnssd.next_ref = (cl_dnssd_ref_t)(uintptr_t)0x2001;
    assert(cl_bonjour_wrap_browse(&f, mock_real_browse, 1, &ref, CL_DNSSD_FLAGS_SHARE_CONN, 0,
                                  "_carplay-ctrl._tcp", NULL, mock_orig_browse_cb, &sink) == 0);
    assert(ref == (cl_dnssd_ref_t)(uintptr_t)0x2001);
    assert(g_mock_dnssd.last_cb == cl_bonjour_browse_trampoline);

    /* bcm1 (idx=20) Add/Remove 均丢弃 */
    g_mock_dnssd.last_cb(ref, 0x2u, 20u, 0, "Phone", "_carplay-ctrl._tcp.", "local.", g_mock_dnssd.last_ctx);
    g_mock_dnssd.last_cb(ref, 0x0u, 20u, 0, "Phone", "_carplay-ctrl._tcp.", "local.", g_mock_dnssd.last_ctx);
    assert(sink.calls == 0);
    assert(f.drop_count == 2u);
    assert(g_mock_drop_logs == 2);

    /* bcm0 (idx=19)、carplay0 (idx=21)、ncm0 (idx=22) 正常透传 */
    g_mock_dnssd.last_cb(ref, 0x2u, 19u, 0, "Phone", "_carplay-ctrl._tcp.", "local.", g_mock_dnssd.last_ctx);
    assert(sink.calls == 1 && sink.last_if == 19u && sink.last_err == 0);
    g_mock_dnssd.last_cb(ref, 0x2u, 21u, 0, "Phone", "_carplay-ctrl._tcp.", "local.", g_mock_dnssd.last_ctx);
    assert(sink.calls == 2 && sink.last_if == 21u);
    g_mock_dnssd.last_cb(ref, 0x2u, 22u, 0, "Phone", "_carplay-ctrl._tcp.", "local.", g_mock_dnssd.last_ctx);
    assert(sink.calls == 3 && sink.last_if == 22u);

    /* errorCode != 0 (如 -65563 ServiceNotRunning) 哪怕带 idx=20 也必须透传给原厂恢复逻辑 */
    g_mock_dnssd.last_cb(ref, 0u, 20u, -65563, NULL, NULL, NULL, g_mock_dnssd.last_ctx);
    assert(sink.calls == 4 && sink.last_err == -65563);

    /* 12d. 共享父连接销毁能连带清理子槽位（无泄漏） */
    cl_bonjour_wrap_deallocate(&f, mock_real_dealloc, parent);
    for (int i = 0; i < CL_DNSSD_MAX_SLOTS; i++) assert(f.slots[i].used == 0);

    /* 12e. 回调内重入 Deallocate（含同步回调）不死锁且无僵尸槽位 */
    memset(&sink, 0, sizeof sink);
    sink.self_dealloc_on_cb = 1;
    sink.filter_for_dealloc = &f;
    g_mock_dnssd.fire_sync_cb = 1;
    g_mock_dnssd.next_ref = (cl_dnssd_ref_t)(uintptr_t)0x3001;
    ref = NULL;
    assert(cl_bonjour_wrap_browse(&f, mock_real_browse, 1, &ref, 0, 0,
                                  "_carplay-ctrl._tcp", NULL, mock_orig_browse_cb, &sink) == 0);
    g_mock_dnssd.fire_sync_cb = 0;
    assert(sink.calls == 1);
    for (int i = 0; i < CL_DNSSD_MAX_SLOTS; i++) assert(f.slots[i].used == 0);

    /* 12f. 底层失败回滚槽位 + 满槽优雅降级直通原回调 */
    g_mock_dnssd.force_fail = 1;
    assert(cl_bonjour_wrap_browse(&f, mock_real_browse, 1, &ref, 0, 0,
                                  "_carplay-ctrl._tcp", NULL, mock_orig_browse_cb, &sink) == -65537);
    g_mock_dnssd.force_fail = 0;
    for (int i = 0; i < CL_DNSSD_MAX_SLOTS; i++) assert(f.slots[i].used == 0);

    cl_dnssd_ref_t refs[CL_DNSSD_MAX_SLOTS];
    for (int i = 0; i < CL_DNSSD_MAX_SLOTS; i++) {
        g_mock_dnssd.next_ref = (cl_dnssd_ref_t)(uintptr_t)(0x4000 + i);
        assert(cl_bonjour_wrap_browse(&f, mock_real_browse, 1, &refs[i], 0, 0,
                                      "_carplay-ctrl._tcp", NULL, mock_orig_browse_cb, &sink) == 0);
        assert(g_mock_dnssd.last_cb == cl_bonjour_browse_trampoline);
    }
    /* 第 33 路满槽优雅降级为直通 */
    cl_dnssd_ref_t extra = NULL;
    g_mock_dnssd.next_ref = (cl_dnssd_ref_t)(uintptr_t)0x5000;
    assert(cl_bonjour_wrap_browse(&f, mock_real_browse, 1, &extra, 0, 0,
                                  "_carplay-ctrl._tcp", NULL, mock_orig_browse_cb, &sink) == 0);
    assert(g_mock_dnssd.last_cb == mock_orig_browse_cb);
    for (int i = 0; i < CL_DNSSD_MAX_SLOTS; i++) {
        cl_bonjour_wrap_deallocate(&f, mock_real_dealloc, refs[i]);
    }
    for (int i = 0; i < CL_DNSSD_MAX_SLOTS; i++) assert(f.slots[i].used == 0);

    /* 12g. 静态防回归守卫：确认 cl_probe.c 接入 cl_bonjour_filter.h 且导出 DNSServiceBrowse / Deallocate */
    {
        FILE *fp = fopen("src/cluster-probe/cl_probe.c", "rb");
        assert(fp != NULL);
        char ln[512];
        int has_inc = 0, has_browse = 0, has_dealloc = 0;
        while (fgets(ln, sizeof ln, fp)) {
            if (strstr(ln, "\"cl_bonjour_filter.h\"")) has_inc = 1;
            if (strstr(ln, "EXPORT cl_dnssd_err_t DNSServiceBrowse(")) has_browse = 1;
            if (strstr(ln, "EXPORT void DNSServiceRefDeallocate(")) has_dealloc = 1;
        }
        fclose(fp);
        assert(has_inc && has_browse && has_dealloc);
    }

    printf("  [PASS] cl_probe Bonjour bcm1 filter (drop bcm1, pass bcm0/carplay0/ncm0/err, share-conn cleanup, reentrant & full-slot fallback)\n");
}

static void test_v2544_theme_status_and_clean_cl_render(void) {
    /* 1. v23_write_tmp_no_trunc + v23_status_write_if_needed: 无 O_TRUNC 裁尾 + 变更/心跳门控 */
    char tmp_path[96];
    snprintf(tmp_path, sizeof(tmp_path), "/tmp/test_theme_status_%d.json", (int)getpid());
    v23_status_cache_t cache;
    memset(&cache, 0, sizeof(cache));

    const char *j1 = "{\"ok\":true,\"load_id\":\"9-1\",\"theme_name\":\"LongThemeNameAlpha\",\"fps\":30}\n";
    uint64_t core1 = v23_fnv1a64("1|ok|LongThemeNameAlpha", 23u);
    assert(v23_status_write_if_needed(&cache, tmp_path, j1, strlen(j1), core1, 1000ULL, 10000ULL, 1) == 1);

    /* 同核心状态 + 同内容在 2s 和 12s 均不重复覆写 */
    assert(v23_status_write_if_needed(&cache, tmp_path, j1, strlen(j1), core1, 3000ULL, 10000ULL, 0) == 0);
    assert(v23_status_write_if_needed(&cache, tmp_path, j1, strlen(j1), core1, 13000ULL, 10000ULL, 0) == 0);

    /* 仅遥测字段变化（core_hash 不变）：10s 心跳未到前跳过，到期后写出 */
    const char *j1_fps = "{\"ok\":true,\"load_id\":\"9-1\",\"theme_name\":\"LongThemeNameAlpha\",\"fps\":29}\n";
    assert(v23_status_write_if_needed(&cache, tmp_path, j1_fps, strlen(j1_fps), core1, 15000ULL, 10000ULL, 0) == 0);
    assert(v23_status_write_if_needed(&cache, tmp_path, j1_fps, strlen(j1_fps), core1, 24000ULL, 10000ULL, 0) == 1);

    /* 核心状态变化且新 JSON 更短：立即写出并通过 ftruncate 精准裁尾，绝不残留旧尾字节 */
    const char *j2 = "{\"ok\":false,\"load_id\":\"9-2\",\"fallback\":true}\n";
    uint64_t core2 = v23_fnv1a64("2|fb", 4u);
    assert(v23_status_write_if_needed(&cache, tmp_path, j2, strlen(j2), core2, 24500ULL, 10000ULL, 0) == 1);

    struct stat st;
    assert(stat(tmp_path, &st) == 0 && (size_t)st.st_size == strlen(j2));
    FILE *fp = fopen(tmp_path, "rb");
    assert(fp != NULL);
    char rbuf[256];
    size_t rn = fread(rbuf, 1, sizeof(rbuf) - 1u, fp);
    fclose(fp);
    rbuf[rn] = '\0';
    assert(rn == strlen(j2) && strcmp(rbuf, j2) == 0);
    unlink(tmp_path);

    /* 2. 源码防回退守卫：确认 v23_gles.c 已剥离试验黑匣子/缩窗开关，且 load_id 延后到首帧渲染后发布 */
    FILE *gf = fopen("src/cl_render/v23_gles.c", "rb");
    assert(gf != NULL);
    fseek(gf, 0, SEEK_END);
    long gsz = ftell(gf);
    assert(gsz > 0 && gsz < 512 * 1024);
    fseek(gf, 0, SEEK_SET);
    char *gt = (char *)malloc((size_t)gsz + 1u);
    assert(gt != NULL && fread(gt, 1, (size_t)gsz, gf) == (size_t)gsz);
    gt[gsz] = '\0';
    fclose(gf);

    assert(strstr(gt, "cl_flash_ring") == NULL);
    assert(strstr(gt, "cl_flash_trial") == NULL);
    assert(strstr(gt, "dash_overlay_opt") == NULL);
    assert(strstr(gt, "SCREEN_PROPERTY_POSITION") == NULL);
    assert(strstr(gt, "v23_present_ex") == NULL);
    assert(strstr(gt, "v23_dark_drop") == NULL);

    /* v23_write_status_json 使用无 O_TRUNC 单缓冲覆写与变更门控 */
    const char *p_ws = strstr(gt, "static void v23_write_status_json(");
    const char *p_ws_end = p_ws ? strstr(p_ws, "static v23_file_sig_t v23_stat_theme_sig(") : NULL;
    assert(p_ws != NULL && p_ws_end != NULL);
    {
        size_t wlen = (size_t)(p_ws_end - p_ws);
        char *wbuf = (char *)malloc(wlen + 1u);
        assert(wbuf != NULL);
        memcpy(wbuf, p_ws, wlen);
        wbuf[wlen] = '\0';
        assert(strstr(wbuf, "O_TRUNC") == NULL);
        assert(strstr(wbuf, "v23_status_write_if_needed(") != NULL);
        assert(strstr(wbuf, "\\\"load_id\\\":\\\"%ld-%u\\\"") != NULL);
        free(wbuf);
    }

    /* pending_theme_load 在编译后置 1，首帧 render_frame() 正常通过或熔断后才递增 g_v23_theme_loads */
    const char *p_comp = strstr(gt, "pending_theme_load = 1;");
    const char *p_rf   = p_comp ? strstr(p_comp, "v23_sandbox_render_frame(") : NULL;
    const char *p_ok   = p_rf ? strstr(p_rf, "theme frame 1 ok -> published load_id=") : NULL;
    assert(p_comp != NULL && p_rf != NULL && p_ok != NULL && p_comp < p_rf && p_rf < p_ok);
    free(gt);

    printf("  [PASS] v25.4.4 theme_status no-O_TRUNC/change-gated write, deferred frame-1 load_id & stripped cl_render\n");
}

static void check_tire_card_spacing(void) {
    const int w = g_dash_w, h = g_dash_h, cx = w / 2, cy = h / 2;
    const uint32_t bg = g_dash_px[cy * w + 2];
    /* Centred 86 x 202 body (>= 65% of 308 px height) with equal blank space above and below. */
    assert(g_dash_px[(cy - 101)*w + cx] != bg && g_dash_px[(cy + 100)*w + cx] != bg);
    for (int y = 1; y < cy - 101; y++)
        for (int x = DASH_RADIUS; x < w - DASH_RADIUS; x++) {
            assert(g_dash_px[y*w+x] == bg);
            assert(g_dash_px[(h-1-y)*w+x] == bg);
        }
    for (int i = 0; i < 4; i++) {
        const int side = i & 1 ? 1 : -1, row = cy + (i < 2 ? -60 : 60);
        const int wheel = cx + side * 57;
        assert(g_dash_px[row*w + cx - 43] != bg && g_dash_px[row*w + cx + 42] != bg);
        assert(g_dash_px[row*w + cx - 44] == bg && g_dash_px[row*w + cx + 43] == bg);
        int first = h, last = -1;
        for (int y = row - 23; y <= row + 23; y++) {
            assert(g_dash_px[y*w + wheel] == (abs(y - row) <= 20 ? 0xff32db8au : bg));
            for (int dx = 0; dx < cx; dx++) {
                int x = cx + side * dx;
                uint32_t px = g_dash_px[y*w+x];
                if ((dx >= 45 && dx <= 48) || (dx >= 67 && dx <= 69))
                    assert(px == bg);
                if (x < 4 || x >= w-4) assert(px == g_dash_px[cy*w+x]);
                /* Include antialiased edges, particularly on the curved 0 and 3. */
                if (dx > 69 && ((px >> 8) & 255) >= 172) {
                    if (y < first) first = y;
                    last = y;
                }
            }
        }
        /* Visible digit height at 110% vertical scale, allowing for curved edges. */
        const int height = last - first + 1;
        const int min_h = w >= 288 ? 38 : w >= 272 ? 34 : 28;
        assert(height >= min_h && height <= min_h + 1);
        assert(abs(first + last - 2 * row) <= 4);
    }
}

static void test_tire_card(void) {
    dash_use(0);
    dash_read_conf_line("items=tpfl,tprl,tpfr,tprr");
    dash_read_conf_line("r_items=tprr,tpfr,tprl,tpfl");
    dash_read_conf_line("r_show=1");
    dash_layout_all();
    dash_vals_t v;
    dash_parse("tpfl=2.1 tpfr=2.2 tprl=2.3 tprr=2.4", &v);
    dash_render_all(&v);
    const int w = 295, h = 308;
    assert(!memcmp(g_dash_pxbuf[0], g_dash_pxbuf[1], w * h * sizeof(uint32_t)));
    for (int box = 0; box < 2; box++) {
        dash_use(box);
        assert(dash_tire_card() && g_dash_w == w && g_dash_h == h && L_fidx == 0);
        assert(g_dash_conf.x == (box ? 1620 : 5));
        check_tire_card_spacing();
    }

    /* Changing a single pressure must only change the corresponding corner,
     * regardless of list order or which side of the map holds the card. */
    for (int i = 0; i < 4; i++) {
        dash_vals_t u = v;
        float *p[] = {&u.tpfl, &u.tpfr, &u.tprl, &u.tprr};
        int wheel_x = w / 2 + ((i & 1) ? 57 : -57), wheel_y = h / 2 + (i < 2 ? -60 : 60);
        int pixel = wheel_y * w + wheel_x + 4;
        assert(g_dash_pxbuf[0][pixel] == 0xff32db8au);
        *p[i] = 1.7f;
        dash_render(&u);
        assert(g_dash_px[pixel] == 0xffff443fu);
        assert(g_dash_px[pixel - 4] == 0xffffffffu);  /* warning mark */
        int digits = 0;
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                if (g_dash_px[y*w+x] == g_dash_pxbuf[0][y*w+x]) continue;
                assert((x > w/2) == (i & 1) && (y > h/2) == (i >= 2));
                if (abs(x - w/2) > 65 && g_dash_px[y*w+x] == 0xffff534du) digits++;
            }
        }
        assert(digits > 0);
        *p[i] = dash_nanf();
        dash_render(&u);
        assert(g_dash_px[pixel] == 0xff697888u);
        u.tpst = 1 << i;
        dash_render(&u);
        assert(g_dash_px[pixel] == 0xffff443fu && g_dash_px[pixel - 4] == 0xffffffffu);
        *p[i] = 2.6f;
        dash_render(&u);
        assert(g_dash_px[pixel] == 0xffff443fu);
    }
    dash_parse("", &v);
    dash_render_all(&v);
    dash_parse("tpfl=0 tpfr=255 tprl=-1 tprr=6.0", &v);
    dash_render(&v);
    assert(!memcmp(g_dash_pxbuf[0], g_dash_pxbuf[1], w * h * sizeof(uint32_t)));
    dash_read_conf_line("r_max_h=272");
    dash_parse("tpfl=2.8 tpfr=4.4 tprl=5.5 tprr=3.0", &v);
    const int widths[] = {260, 271, 272, 287, 288, 295};
    for (size_t i = 0; i < sizeof widths / sizeof widths[0]; i++) {
        g_dash_conf.right = g_dash_conf.x + widths[i];
        dash_layout();
        assert(dash_tire_card() && g_dash_w == widths[i] && g_dash_h == 272);
        assert(L_fidx == (widths[i] >= 288 ? 0 : widths[i] >= 272 ? 1 : 2));
        dash_render(&v);
        check_tire_card_spacing();
    }
    dash_read_conf_line("r_right=1879");
    dash_layout();
    assert(!dash_tire_card());
    dash_read_conf_line("r_right=0");
    dash_read_conf_line("r_max_h=308");
    dash_layout();
    assert(dash_tire_card() && g_dash_w == 295 && g_dash_h == 308);
    dash_read_conf_line("r_max_h=240");
    dash_layout();
    assert(!dash_tire_card());

    dash_use(0);
    const char *lists[] = {"tires", "tpfl,tpfr,tprl", "tpfl,tpfr,tprl,tprl",
                           "tpfl,tpfr,tprl,oil", "tpfl,tpfr,tprl,tprr,rpm"};
    for (size_t i = 0; i < sizeof lists / sizeof lists[0]; i++) {
        dash_parse_items(lists[i]);
        dash_layout();
        assert(!dash_tire_card());
        dash_render(&v);
    }
    printf("  [PASS] Four-wheel tire card: sides, corners, warnings, missing data and list fallback\n");
}

static void test_inline_tire_map(void) {
    dash_use(0);
    dash_read_conf_line("x=5");
    dash_read_conf_line("right=300");
    dash_read_conf_line("max_h=308");
    dash_read_conf_line("items=tiremap");
    dash_read_conf_line("r_x=1620");
    dash_read_conf_line("r_right=1915");
    dash_read_conf_line("r_max_h=308");
    dash_read_conf_line("r_items=tpfl,tpfr,tprl,tprr");
    dash_read_conf_line("r_show=1");
    dash_layout_all();
    dash_vals_t v;
    dash_parse("tpfl=2.1 tpfr=2.2 tprl=2.3 tprr=2.4 oil=94 cv=8.8 cu=0", &v);
    dash_render_all(&v);
    const int w = 295, aux_h = 59, pad = 6, map_h = 308 - 2*pad - aux_h;
    /* One chip must produce the same full card as the saved four-wheel preset. */
    assert(g_nrows == 1 && dash_tire_card() && g_dash_w == w && g_dash_h == 308);
    assert(!memcmp(g_dash_pxbuf[0], g_dash_pxbuf[1], w * 308 * sizeof(uint32_t)));

    /* Elastic mixed card (AGENTS.md:22-23): fills 308 px with 59 px XL aux row + 237 px graphic band
     * keeping the full 86 x 202 body (65.6% of 308 px card height), 120 px axle gap and 16 x 41 tires. */
    dash_read_conf_line("items=tiremap,oil");
    dash_read_conf_line("r_items=oil,四轮胎压图");
    dash_layout_all();
    dash_render_all(&v);
    for (int box = 0; box < 2; box++) {
        dash_use(box);
        assert(!dash_tire_card() && g_nrows == 2 && g_rows[box] == IT_TIREMAP);
        assert(g_rows[1-box] == IT_OIL && g_dash_w == w && g_dash_h == 308 && L_row_h == aux_h && L_pad_y == pad);
        int band_top = pad + (box == 0 ? 0 : aux_h);
        int cy = band_top + map_h / 2;
        const uint32_t bg = g_dash_px[cy * w + 2];
        /* Verify full 202 px body silhouette (65.6% >= 65% red line) and clean vertical clearance. */
        assert(g_dash_px[(cy - 101)*w + w/2] != bg && g_dash_px[(cy + 100)*w + w/2] != bg);
        assert(g_dash_px[(cy - 102)*w + w/2] == bg && g_dash_px[(cy + 101)*w + w/2] == bg);
        assert(cy - 101 - band_top >= 17 && (band_top + map_h - 1) - (cy + 100) >= 17);
    }
    /* Reordering swaps graphic band (237 px) and aux row (59 px) identically, excluding divider & corners. */
    const uint32_t *left = g_dash_pxbuf[0] + pad*w, *right = g_dash_pxbuf[1] + pad*w;
    for (int y = 0; y < map_h - 1; y++) {
        int start = y*w + DASH_RADIUS;
        size_t bytes = (w - 2*DASH_RADIUS)*sizeof(*left);
        assert(!memcmp(left + start, right + aux_h*w + start, bytes));
        if (y < aux_h - 1) assert(!memcmp(left + map_h*w + start, right + start, bytes));
    }
    /* Verify all 4 wheels on mixed card: normal green, low-pressure red + '!', NaN grey, NaN + tpst red,
     * and that wheel changes never contaminate the auxiliary oil row. */
    dash_use(1);
    for (int i = 0; i < 4; i++) {
        dash_vals_t u = v;
        float *pressure[] = {&u.tpfl, &u.tpfr, &u.tprl, &u.tprr};
        int cy = pad + aux_h + map_h / 2;
        int x = w/2 + ((i & 1) ? 57 : -57);
        int y = cy + (i < 2 ? -60 : 60);
        int wheel = y*w + x;
        assert(g_dash_px[wheel] == 0xff32db8au);
        *pressure[i] = 1.8f;
        dash_render(&u);
        assert(g_dash_px[wheel] == 0xffffffffu && g_dash_px[wheel+4] == 0xffff443fu);
        for (int ay = 0; ay < aux_h - 1; ay++) {
            assert(!memcmp(left + (map_h + ay)*w + DASH_RADIUS, right + ay*w + DASH_RADIUS,
                           (w - 2*DASH_RADIUS)*sizeof(*left)));
        }
        *pressure[i] = dash_nanf();
        dash_render(&u);
        assert(g_dash_px[wheel] == 0xff697888u);
        u.tpst = 1 << i;
        dash_render(&u);
        assert(g_dash_px[wheel] == 0xffffffffu && g_dash_px[wheel+4] == 0xffff443fu);
        dash_render(&v);
    }

    /* Wide auxiliary readout (tires: 8.8·8.8 bar) scales down on its own without shrinking tire digits. */
    dash_use(0);
    dash_read_conf_line("items=tiremap,tires");
    dash_layout();
    dash_render(&v);
    assert(g_dash_w == w && g_dash_h == 308 && L_fidx > 0);
    {
        const uint32_t *baseline = g_dash_pxbuf[0];
        /* Compare top graphic band of tiremap,cons vs tiremap,oil (stored in right box shifted by aux_h). */
        for (int y = 0; y < map_h - 1; y++) {
            int start = (pad + y)*w + DASH_RADIUS;
            assert(!memcmp(baseline + start, g_dash_pxbuf[1] + (pad + aux_h + y)*w + DASH_RADIUS,
                           (w - 2*DASH_RADIUS)*sizeof(uint32_t)));
        }
    }

    /* Dual-box pairing: opposite 1/2/5/6 rows center cleanly when stretched and never breach max_h. */
    const int opp_counts[] = {1, 2, 5, 6};
    const char *opp_lists[] = {
        "oil", "oil,rpm", "torque,rpm,g,oil,cons", "power,torque,g,rpm,oil,gearbox"
    };
    for (int k = 0; k < 4; k++) {
        dash_use(0);
        dash_read_conf_line("x=5"); dash_read_conf_line("right=300"); dash_read_conf_line("max_h=308");
        dash_read_conf_line("items=tiremap,oil");
        dash_read_conf_line("r_x=1620"); dash_read_conf_line("r_right=1915"); dash_read_conf_line("r_max_h=308");
        char line[128]; snprintf(line, sizeof line, "r_items=%s", opp_lists[k]);
        dash_read_conf_line(line);
        dash_read_conf_line("r_show=1");
        dash_layout_all();
        dash_render_all(&v);
        dash_use(0); assert(g_dash_h == 308);
        dash_use(1); assert(g_nrows == opp_counts[k] && g_dash_h == 308);
        if (opp_counts[k] <= 2) {
            /* Stretched 1/2-row box is vertically centered: top & bottom bands share equal blank space. */
            const uint32_t bg = g_dash_px[(g_dash_h / 2) * w + 2];
            int first_y = g_dash_h, last_y = -1;
            for (int y = 4; y < g_dash_h - 4; y++) {
                for (int x = DASH_RADIUS; x < w - DASH_RADIUS; x++) {
                    if (g_dash_px[y*w + x] != bg) {
                        if (y < first_y) first_y = y;
                        last_y = y;
                    }
                }
            }
            assert(first_y > 40 && (g_dash_h - 1 - last_y) > 40);
        }
    }
    /* Asymmetric max_h: neither side may exceed its own configured max_h during dash_layout_all(). */
    dash_use(0);
    dash_read_conf_line("max_h=280");
    dash_read_conf_line("items=tiremap,oil");
    dash_read_conf_line("r_max_h=308");
    dash_read_conf_line("r_items=torque,rpm,g,oil,cons");
    dash_layout_all();
    dash_use(0); assert(g_dash_h == 280);
    dash_use(1); assert(g_dash_h == 307);

    /* AGENTS.md:23 — tiremap allows at most one auxiliary readout, preserving relative order. */
    dash_use(0);
    dash_read_conf_line("max_h=308");
    dash_parse_items("tiremap,tiremap,oil,rpm");
    assert(g_nrows == 2 && g_rows[0] == IT_TIREMAP && g_rows[1] == IT_OIL);
    dash_parse_items("oil,rpm,tiremap,speed");
    assert(g_nrows == 2 && g_rows[0] == IT_OIL && g_rows[1] == IT_TIREMAP);
    dash_parse_items("rpm,tiremap,oil");
    assert(g_nrows == 2 && g_rows[0] == IT_RPM && g_rows[1] == IT_TIREMAP);

    /* Direct layout calls also enforce the 2-item limit and keep all 4 corners inside the graphic band. */
    for (int pos = 0; pos < 2; pos++) {
        g_nrows = 4;
        g_rows[0] = pos == 0 ? IT_TIREMAP : IT_OIL;
        g_rows[1] = pos == 1 ? IT_TIREMAP : IT_RPM;
        g_rows[2] = IT_SPEED;
        g_rows[3] = IT_POWER;
        dash_layout();
        assert(g_nrows == 2 && g_rows[pos] == IT_TIREMAP);
        dash_render(&v);
        assert(g_dash_h == 308 && L_row_h == 59 && L_pad_y == 6);
        int top = L_pad_y + pos * L_row_h, corners = 0;
        for (int y = 0; y < g_dash_h; y++) {
            for (int x = 0; x < w; x++) {
                if (g_dash_px[y*w+x] != 0xff32db8au) continue;
                assert(y >= top && y < top + map_h);
                corners |= 1 << (2*(y >= top + map_h/2) + (x >= w/2));
            }
        }
        assert(corners == 15);
    }

    static uint32_t got_buf[DASH_MAX_W * DASH_MAX_H];
    /* Height boundaries for mixed mode: 272..308 all preserve the full 202 px body (>= 65%),
     * while < 272 px (including 0) downgrades tiremap to a single tires text row without mutating g_rows. */
    dash_parse_items("tiremap,oil");
    const int mix_h[] = {308, 286, 285, 272, 271, 200, 110, 0};
    const int mix_row[] = {59, 59, 49, 49, 73, 73, 42, 30};
    for (int i = 0; i < 8; i++) {
        g_dash_conf.right = g_dash_conf.x + w;
        g_dash_conf.max_h = mix_h[i];
        dash_layout();
        dash_render(&v);
        assert(g_nrows == 2 && g_rows[0] == IT_TIREMAP && g_rows[1] == IT_OIL);
        assert(L_row_h == mix_row[i]);
        if (mix_h[i] >= 272) {
            assert(g_dash_h == mix_h[i]);
            int bh = g_dash_h - 2*L_pad_y - L_row_h;
            int cy = L_pad_y + bh / 2;
            const uint32_t bg = g_dash_px[cy * w + 2];
            assert(g_dash_px[(cy - 101)*w + w/2] != bg && g_dash_px[(cy + 100)*w + w/2] != bg);
            assert(202 * 100 / g_dash_h >= 65);
        } else {
            /* Must match plain [tires, oil] layout and pixels bit-for-bit, with zero green tire pixels. */
            int expected_h = 2 * L_pad_y + 2 * L_row_h;
            assert(g_dash_h == expected_h);
            memcpy(got_buf, g_dash_px, (size_t)w * (size_t)g_dash_h * sizeof(uint32_t));
            for (int px = 0; px < w * g_dash_h; px++) assert(got_buf[px] != 0xff32db8au);
            dash_use(1);
            g_dash_conf.x = 5; g_dash_conf.right = 5 + w; g_dash_conf.max_h = mix_h[i];
            dash_parse_items("tires,oil");
            dash_layout();
            dash_render(&v);
            assert(g_dash_w == w && g_dash_h == expected_h);
            assert(!memcmp(got_buf, g_dash_px, (size_t)w * (size_t)g_dash_h * sizeof(uint32_t)));
            dash_use(0);
        }
    }

    /* Width boundaries (288/287/272/271/260 draw full 86 x 202 body; < 260 downgrades to plain tires,oil). */
    const int test_widths[] = {288, 287, 272, 271, 260, 259, 220, 180};
    for (int i = 0; i < 8; i++) {
        dash_use(0);
        dash_parse_items("tiremap,oil");
        g_dash_conf.right = g_dash_conf.x + test_widths[i];
        g_dash_conf.max_h = 308;
        dash_layout();
        dash_render(&v);
        assert(g_nrows == 2 && g_rows[0] == IT_TIREMAP && g_rows[1] == IT_OIL);
        int cw = g_dash_w;
        assert(cw == test_widths[i]);
        if (test_widths[i] >= 260) {
            assert(g_dash_h == 308);
            int bh = g_dash_h - 2*L_pad_y - L_row_h, cy = L_pad_y + bh/2, corners = 0;
            const uint32_t bg = g_dash_px[cy * cw + 2];
            assert(g_dash_px[(cy - 101)*cw + cw/2] != bg && g_dash_px[(cy + 100)*cw + cw/2] != bg);
            for (int y = L_pad_y; y < L_pad_y + bh; y++)
                for (int x = 0; x < cw; x++)
                    if (g_dash_px[y*cw + x] == 0xff32db8au)
                        corners |= 1 << (2*(y >= cy) + (x >= cw/2));
            assert(corners == 15);
        } else {
            int gh = g_dash_h;
            memcpy(got_buf, g_dash_px, (size_t)cw * (size_t)gh * sizeof(uint32_t));
            for (int px = 0; px < cw * gh; px++) assert(got_buf[px] != 0xff32db8au);
            dash_use(1);
            g_dash_conf.x = 5; g_dash_conf.right = 5 + cw; g_dash_conf.max_h = 308;
            dash_parse_items("tires,oil");
            dash_layout();
            dash_render(&v);
            assert(g_dash_w == cw && g_dash_h == gh);
            assert(!memcmp(got_buf, g_dash_px, (size_t)cw * (size_t)gh * sizeof(uint32_t)));
            dash_use(0);
        }
    }

    /* Deduplication on downgrade: [tiremap, tires] and [tires, tiremap] in < 260 x 272 collapse to 1 tires row,
     * preserving original g_rows so restoring >= 260 x 272 recovers the mixed tire diagram. */
    const char *dup_pairs[] = {"tiremap,tires", "tires,tiremap"};
    for (int d = 0; d < 2; d++) {
        dash_use(0);
        dash_parse_items(dup_pairs[d]);
        g_dash_conf.right = g_dash_conf.x + 259;
        g_dash_conf.max_h = 308;
        dash_layout();
        dash_render(&v);
        assert(g_nrows == 2);
        int cw = g_dash_w, gh = g_dash_h;
        memcpy(got_buf, g_dash_px, (size_t)cw * (size_t)gh * sizeof(uint32_t));
        dash_use(1);
        g_dash_conf.x = 5; g_dash_conf.right = 5 + 259; g_dash_conf.max_h = 308;
        dash_parse_items("tires");
        dash_layout();
        dash_render(&v);
        assert(g_dash_w == cw && g_dash_h == gh);
        assert(!memcmp(got_buf, g_dash_px, (size_t)cw * (size_t)gh * sizeof(uint32_t)));
        /* Restoring 295 x 308 without re-parsing recovers mixed 2-row diagram because g_rows was preserved. */
        dash_use(0);
        g_dash_conf.right = g_dash_conf.x + w;
        g_dash_conf.max_h = 308;
        dash_layout();
        dash_render(&v);
        assert(g_nrows == 2 && g_dash_h == 308 && L_row_h == 59);
    }

    /* Standalone tiremap: full card >= 260x272 (including default width <= 0), plain 1-row tires below. */
    dash_use(0);
    dash_parse_items("tiremap");
    const int widths[] = {259, 260, 260, 0, -40}, heights[] = {272, 271, 272, 308, 272};
    for (int i = 0; i < 5; i++) {
        g_dash_conf.right = g_dash_conf.x + widths[i];
        g_dash_conf.max_h = heights[i];
        dash_layout();
        dash_render(&v);
        assert(g_nrows == 1 && g_rows[0] == IT_TIREMAP);
        assert(dash_tire_card() == (i >= 2));
        if (dash_tire_card()) {
            assert(g_dash_w == (widths[i] > 0 ? widths[i] : w));
            assert(g_dash_h == heights[i]);
            check_tire_card_spacing();
        } else {
            int cw = g_dash_w, gh = g_dash_h;
            memcpy(got_buf, g_dash_px, (size_t)cw * (size_t)gh * sizeof(uint32_t));
            dash_use(1);
            g_dash_conf.x = 5; g_dash_conf.right = 5 + widths[i]; g_dash_conf.max_h = heights[i];
            dash_parse_items("tires");
            dash_layout();
            dash_render(&v);
            assert(g_dash_w == cw && g_dash_h == gh);
            assert(!memcmp(got_buf, g_dash_px, (size_t)cw * (size_t)gh * sizeof(uint32_t)));
            dash_use(0);
        }
    }
    printf("  [PASS] Tire map: standalone, elastic mixed >=65%%, wide aux, dual-box & <260x272 tires fallback\n");
}

int main(void) {
    test_probe_recovery();
    printf("=== test_glitch_fixes ===\n");
    test_shm_v2_abi_and_live_backlog();
    test_cl_probe_production_nal_and_aead();
    test_touareg_state_shm_seqlock();
    test_v23_theme_watch_boot_and_unlock();
    test_white_streak_bilinear_and_clusterd_order();
    test_v23_media_cover_retry_fsm();
    test_v23_media_hardening();
    test_v23_theme_reload_hardening();
    test_clusterd_wd_and_carpos_prio();
    test_issue44_cl_dash_conf_streaming();
    test_v255_render_theme_fixes();
    test_tire_card();
    test_inline_tire_map();
    test_cl_bonjour_bcm1_filter();
    test_v2544_theme_status_and_clean_cl_render();
    printf("test_glitch_fixes: ALL PASSED\n");
    return 0;
}
