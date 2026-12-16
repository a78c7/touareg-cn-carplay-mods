/* SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0 */
/*
 * test_vw_homekit_unit.c - vw_homekit / hap_mdns C 单元测试（ASan + UBSan）
 * 覆盖：
 *   1. hap_mdns.c write_txt_kv(off=-1) 栈下溢防护、链式溢出防护与 write_labels(off=-1)
 *   2. vw_homekit.c strcasestr_cl() 32/64 位 Content-Length 溢出/负数/非数字/冲突头拒收
 *   3. vw_homekit.c find_json_key_val() + json_val_is_true() 精准匹配 "r" 键不跨字段误判
 *   4. vw_homekit.c send_all() 在对端停读、写缓冲满时于 ~1500ms 截止超时返回 -1 绝不死等
 */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* 直接包含待测单元（重命名 main 以便单测拥有独立入口） */
#define main vw_homekit_main_unused
#include "hap_mdns.c"
#include "vw_homekit.c"
#undef main

static void test_write_txt_kv_underflow_and_bounds(void) {
    /* 前后放哨兵字节，严查 write_txt_kv(off=-1) 是否越界写穿 buf[-1] */
    uint8_t guard[64];
    memset(guard, 0xAA, sizeof(guard));
    uint8_t *buf = guard + 16;

    assert(write_txt_kv(buf, -1, 32, "c#=7") == -1);
    assert(write_txt_kv(buf, -100, 32, "ff=0") == -1);
    assert(write_txt_kv(NULL, 0, 32, "ff=0") == -1);
    assert(write_txt_kv(buf, 0, 32, NULL) == -1);
    assert(write_txt_kv(buf, 0, -1, "ff=0") == -1);
    assert(write_labels(buf, -1, 32, "touareg.local") == -1);

    /* 校验前后哨兵与缓冲未被改写 */
    for (size_t i = 0; i < sizeof(guard); i++) {
        assert(guard[i] == 0xAA);
    }

    /* 模拟 build_hap_mdns_packet 连续链式调用在极小容量下溢出后继续调用，绝不写穿 */
    int off = 0;
    off = write_txt_kv(buf, off, 10, "c#=7");
    assert(off == 5);
    off = write_txt_kv(buf, off, 10, "id=14:72:A1:C0:71:00"); /* 溢出 -> -1 */
    assert(off == -1);
    off = write_txt_kv(buf, off, 10, "ff=0"); /* off=-1 再次链式调用 -> 安全返回 -1 */
    assert(off == -1);
    for (size_t i = 0; i < 16; i++) {
        assert(guard[i] == 0xAA);
    }
    for (size_t i = 16 + 10; i < sizeof(guard); i++) {
        assert(guard[i] == 0xAA);
    }
    printf("[PASS] test_write_txt_kv_underflow_and_bounds\n");
}

static void test_content_length_validation(void) {
    size_t cl = 999;

    /* 正常头 */
    const char *ok1 = "PUT /characteristics HTTP/1.1\r\nHost: a\r\nContent-Length: 128";
    assert(strcasestr_cl(ok1, strlen(ok1), &cl) == 1 && cl == 128);

    const char *ok0 = "GET /accessories HTTP/1.1\r\nHost: a";
    assert(strcasestr_cl(ok0, strlen(ok0), &cl) == 0 && cl == 0);

    const char *ok_zero = "POST /identify HTTP/1.1\r\ncontent-length: 0\r\nHost: a";
    assert(strcasestr_cl(ok_zero, strlen(ok_zero), &cl) == 1 && cl == 0);

    /* 必须拒绝的畸形 / 溢出 / 回绕 / 负数 / 冲突重复头 */
    const char *bad_cases[] = {
        "PUT /characteristics HTTP/1.1\r\nContent-Length: 4294967295",
        "PUT /characteristics HTTP/1.1\r\nContent-Length: 4294967296",
        "PUT /characteristics HTTP/1.1\r\nContent-Length: 18446744073709551615",
        "PUT /characteristics HTTP/1.1\r\nContent-Length: -1",
        "PUT /characteristics HTTP/1.1\r\nContent-Length: +10",
        "PUT /characteristics HTTP/1.1\r\nContent-Length: abc",
        "PUT /characteristics HTTP/1.1\r\nContent-Length: 10abc",
        "PUT /characteristics HTTP/1.1\r\nContent-Length: ",
        "PUT /characteristics HTTP/1.1\r\nContent-Length: 32769",
        "PUT /characteristics HTTP/1.1\r\nContent-Length: 10\r\nContent-Length: 20"
    };
    for (size_t i = 0; i < sizeof(bad_cases) / sizeof(bad_cases[0]); i++) {
        cl = 123;
        int rc = strcasestr_cl(bad_cases[i], strlen(bad_cases[i]), &cl);
        assert(rc == -1);
    }

    /* 边界：hdr_len + 4 + cl > CONN_BUF_CAP 必须在 process_http_buffer 拒收 */
    hap_conn_t conn;
    memset(&conn, 0, sizeof(conn));
    conn.fd = -1;
    const char *too_big = "PUT /characteristics HTTP/1.1\r\nContent-Length: 32768\r\n\r\n";
    memcpy(conn.raw_buf, too_big, strlen(too_big));
    conn.raw_len = strlen(too_big);
    assert(process_http_buffer(&conn, conn.raw_buf, &conn.raw_len) == -1);

    printf("[PASS] test_content_length_validation\n");
}

static void test_json_r_flag_parsing(void) {
    const char *obj1 = "{\"aid\":3,\"iid\":11,\"r\":false,\"ev\":true}";
    const char *vr1 = find_json_key_val(obj1, "\"r\"");
    const char *vev1 = find_json_key_val(obj1, "\"ev\"");
    assert(vr1 != NULL && json_val_is_true(vr1) == 0);
    assert(vev1 != NULL && json_val_is_true(vev1) == 1);

    const char *obj2 = "{\"aid\":3,\"iid\":11,\"r\" : true, \"ev\": false}";
    const char *vr2 = find_json_key_val(obj2, "\"r\"");
    const char *vev2 = find_json_key_val(obj2, "\"ev\"");
    assert(vr2 != NULL && json_val_is_true(vr2) == 1);
    assert(vev2 != NULL && json_val_is_true(vev2) == 0);

    const char *obj3 = "{\"aid\":3,\"iid\":11,\"r\":1}";
    assert(json_val_is_true(find_json_key_val(obj3, "\"r\"")) == 1);

    const char *obj4 = "{\"aid\":3,\"iid\":11,\"r\":10}";
    assert(json_val_is_true(find_json_key_val(obj4, "\"r\"")) == 0);

    const char *obj5 = "{\"aid\":3,\"iid\":11,\"r\":\"true\"}";
    assert(json_val_is_true(find_json_key_val(obj5, "\"r\"")) == 0);

    const char *obj6 = "{\"aid\":3,\"iid\":11,\"ev\":true}";
    assert(find_json_key_val(obj6, "\"r\"") == NULL);

    printf("[PASS] test_json_r_flag_parsing\n");
}

static void test_send_all_timeout_on_stalled_peer(void) {
    int sv[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);

    int small = 4096;
    setsockopt(sv[0], SOL_SOCKET, SO_SNDBUF, &small, sizeof(small));
    setsockopt(sv[1], SOL_SOCKET, SO_RCVBUF, &small, sizeof(small));
    v6p_set_nonblock(sv[0]);

    /* 灌满发送缓冲，直到非阻塞 send 返回 EAGAIN */
    uint8_t chunk[4096];
    memset(chunk, 0x55, sizeof(chunk));
    int filled = 0;
    for (int i = 0; i < 256; i++) {
        ssize_t n = send(sv[0], chunk, sizeof(chunk), 0);
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            filled = 1;
            break;
        }
    }
    assert(filled == 1);

    /* 在对端永不读取的情况下，send_all 必须在 ~1500ms 截止超时返回 -1，绝不死等 */
    int64_t t0 = mono_ms();
    int rc = send_all(sv[0], chunk, sizeof(chunk));
    int64_t dt = mono_ms() - t0;
    close(sv[0]);
    close(sv[1]);

    assert(rc == -1);
    assert(dt >= 1300 && dt <= 2800);
    printf("[PASS] test_send_all_timeout_on_stalled_peer (timed out in %lld ms)\n", (long long)dt);
}

int main(void) {
    test_write_txt_kv_underflow_and_bounds();
    test_content_length_validation();
    test_json_r_flag_parsing();
    test_send_all_timeout_on_stalled_peer();
    printf("ALL vw_homekit C UNIT TESTS PASSED!\n");
    return 0;
}
