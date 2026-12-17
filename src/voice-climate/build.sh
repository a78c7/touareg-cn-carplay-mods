#!/bin/sh
# SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
# 构建途锐 Siri / Apple HomeKit 控车核心产物：
#   1) out/VWVoiceClimate.jar —— 纯 Java 1.4 字节码（major=48.0，适配 MH2p IBM J9 Foundation 1.1），
#      零原厂 JAR 依赖（仅用内置 stubs/ 编译期桩），内嵌 3 条已匿名签名快捷指令并执行 J9 字节码门禁与 E2E 回归；
#   2) out/vw_homekit —— QNX 6.6 ARMv7 原生 HAP-IP R2 桥接守护进程（依赖 QNX_TARGET + clang + QNX/ARM ld）。
#
# 用法：
#   JDK=/path/to/jdk8 ./build.sh jar
#   QNX_TARGET=/path/to/sdp/target/qnx6 ./build.sh homekit
#   JDK=/path/to/jdk8 QNX_TARGET=/path/to/sdp/target/qnx6 ./build.sh all
#   ./build.sh test-linux   # 在 Linux/macOS 宿主机编译并运行 HAP R2 E2E 协议测试
#
# 可选环境变量：
#   JDK / JDK8  : JDK 8 目录（支持 javac -source 1.4 -target 1.4）
#   JCL         : 可选 IBM J9 Foundation 1.1 bootclasspath JAR
#   QNX_TARGET  : QNX 6.5/6.6 ARMv7 sysroot（.../sdp/target/qnx6）
#   QNX_LD      : 可选指定链接器（默认自动探测 ntoarm-ld / arm-unknown-nto-qnx*-ld / arm-linux-gnueabi-ld）
#   QNX_LIBGCC  : 可选 libgcc.a 路径（若需补充 __aeabi_u* 除模符号）
#   CARLIBS     : 可选附加库目录（若 sysroot 外单独提供 libsocket/libc）
#   SKIP_TEST=1 : 跳过 Java Mock-DSI E2E 回归测试
set -e
cd "$(dirname "$0")"

TARGET="${1:-all}"
JDK_DIR="${JDK:-${JDK8:-}}"

build_jar() {
    : "${JDK_DIR:?请设置 JDK（或 JDK8）为 JDK 8 目录，例如 JDK=/path/to/jdk8}"
    if [ ! -x "$JDK_DIR/bin/javac" ] || [ ! -x "$JDK_DIR/bin/jar" ]; then
        echo "ERROR: $JDK_DIR/bin/javac 或 jar 不存在或不可执行" >&2
        exit 1
    fi

    rm -rf out/stubs out/classes out/test out/VWVoiceClimate.jar out/MANIFEST.MF
    mkdir -p out/stubs out/classes out/test

    STUB_SRCS=$(find stubs -name '*.java' ! -name '._*' | sort)
    PROD_SRCS=$(find src -name '*.java' ! -name '._*' | sort)

    if [ -n "${JCL:-}" ]; then
        "$JDK_DIR/bin/javac" -encoding UTF-8 -nowarn -source 1.4 -target 1.4 -bootclasspath "$JCL" -d out/stubs $STUB_SRCS
        "$JDK_DIR/bin/javac" -encoding UTF-8 -nowarn -source 1.4 -target 1.4 -bootclasspath "$JCL" -cp out/stubs -d out/classes $PROD_SRCS
    else
        "$JDK_DIR/bin/javac" -encoding UTF-8 -nowarn -source 1.4 -target 1.4 -d out/stubs $STUB_SRCS
        "$JDK_DIR/bin/javac" -encoding UTF-8 -nowarn -source 1.4 -target 1.4 -cp out/stubs -d out/classes $PROD_SRCS
    fi

    # 嵌入 3 条已匿名签名快捷指令供 :6001 / :8080 内网一键下载
    if [ -f "shortcuts/查车况.shortcut" ] && [ -f "shortcuts/途锐控车.shortcut" ] && [ -f "shortcuts/途锐下车查车快照.shortcut" ]; then
        mkdir -p out/classes/shortcuts
        cp "shortcuts/查车况.shortcut" out/classes/shortcuts/check_car.shortcut
        cp "shortcuts/途锐控车.shortcut" out/classes/shortcuts/ai_control.shortcut
        cp "shortcuts/途锐下车查车快照.shortcut" out/classes/shortcuts/parked_snapshot.shortcut
    else
        echo "WARN: shortcuts/*.shortcut 缺失，JAR 将不包含内嵌快捷指令下载资源" >&2
    fi

    cat > out/MANIFEST.MF <<'EOF'
Manifest-Version: 1.0
Bundle-ManifestVersion: 2
Bundle-Name: VWVoiceClimate
Bundle-SymbolicName: vwvc.VWVoiceClimate
Bundle-Version: 1.0.0
Bundle-Activator: vwvc.Activator
Import-Package: org.osgi.framework, org.dsi.ifc.base
EOF

    "$JDK_DIR/bin/jar" cfm out/VWVoiceClimate.jar out/MANIFEST.MF -C out/classes .

    # 强制执行 IBM J9 Foundation 1.1 字节码门禁校验
    python3 ../../tools/check_j9_jar.py --pkg vwvc out/VWVoiceClimate.jar

    # 运行全链路 Mock-DSI + 中文 NLP + HTTP + mDNS E2E 回归测试
    if [ "${SKIP_TEST:-0}" != "1" ]; then
        TEST_SRCS=$(find test -name '*.java' ! -name '._*' | sort)
        "$JDK_DIR/bin/javac" -encoding UTF-8 -nowarn -source 1.4 -target 1.4 -cp out/stubs:out/classes -d out/test $TEST_SRCS
        "$JDK_DIR/bin/java" -cp out/stubs:out/classes:out/test vwvc.VoiceClimateE2ETest
    fi

    echo "built: out/VWVoiceClimate.jar"
}

build_homekit() {
    : "${QNX_TARGET:?请设置 QNX_TARGET 为 QNX ARMv7 sysroot（.../sdp/target/qnx6）}"
    mkdir -p out/hk_obj

    L="$QNX_TARGET/armle-v7/lib"
    UL="$QNX_TARGET/armle-v7/usr/lib"
    CF="--target=armv7a-none-eabi -mfloat-abi=softfp -mfpu=vfpv3-d16 -O2 -fno-builtin -D__QNXNTO__ -D__ARM__ -D__LITTLEENDIAN__ -D_QNX_SOURCE -Wall -Wno-unused-parameter -Ivw_homekit --sysroot=$QNX_TARGET -I$QNX_TARGET/usr/include"

    for f in vw_homekit srp3072 hap_tlv hap_mdns car_bridge qnx_compat; do
        clang $CF -c "vw_homekit/$f.c" -o "out/hk_obj/$f.o"
    done
    for f in monocypher monocypher-ed25519; do
        clang $CF -c "vw_homekit/third_party/$f.c" -o "out/hk_obj/$f.o"
    done

    LD_BIN="${QNX_LD:-}"
    if [ -z "$LD_BIN" ]; then
        if command -v ntoarm-ld >/dev/null 2>&1; then
            LD_BIN="ntoarm-ld"
        elif command -v arm-linux-gnueabi-ld >/dev/null 2>&1; then
            LD_BIN="arm-linux-gnueabi-ld"
        else
            echo "ERROR: 未找到 ntoarm-ld 或 arm-linux-gnueabi-ld，请通过 QNX_LD 指定链接器" >&2
            exit 1
        fi
    fi

    EXTRA_LIBDIR=""
    if [ -n "${CARLIBS:-}" ]; then
        EXTRA_LIBDIR="-L$CARLIBS"
    fi

    EXTRA_GCCLIB="${QNX_LIBGCC:-}"
    case "$LD_BIN" in
        *ntoarm-ld|*qnx*-ld)
            "$LD_BIN" -EL -m armnto --dynamic-linker /usr/lib/ldqnx.so.2 \
                -o out/vw_homekit \
                "$L/crt1.o" "$L/crti.o" "$L/crtbegin.o" \
                out/hk_obj/vw_homekit.o out/hk_obj/srp3072.o out/hk_obj/hap_tlv.o \
                out/hk_obj/hap_mdns.o out/hk_obj/car_bridge.o out/hk_obj/qnx_compat.o \
                out/hk_obj/monocypher.o out/hk_obj/monocypher-ed25519.o \
                -L"$L" -L"$UL" $EXTRA_LIBDIR -lsocket -lc $EXTRA_GCCLIB \
                "$L/crtend.o" "$L/crtn.o"
            ;;
        *)
            "$LD_BIN" --hash-style=both --dynamic-linker=/usr/lib/ldqnx.so.2 \
                -o out/vw_homekit \
                "$L/crt1.o" "$L/crti.o" "$L/crtbegin.o" \
                out/hk_obj/vw_homekit.o out/hk_obj/srp3072.o out/hk_obj/hap_tlv.o \
                out/hk_obj/hap_mdns.o out/hk_obj/car_bridge.o out/hk_obj/qnx_compat.o \
                out/hk_obj/monocypher.o out/hk_obj/monocypher-ed25519.o \
                -L"$L" -L"$UL" $EXTRA_LIBDIR -lsocket -lc $EXTRA_GCCLIB \
                "$L/crtend.o" "$L/crtn.o"
            ;;
    esac

    STRIP_BIN="${QNX_STRIP:-}"
    if [ -z "$STRIP_BIN" ]; then
        if command -v ntoarm-strip >/dev/null 2>&1; then
            STRIP_BIN="ntoarm-strip"
        elif command -v arm-linux-gnueabi-strip >/dev/null 2>&1; then
            STRIP_BIN="arm-linux-gnueabi-strip"
        fi
    fi
    if [ -n "$STRIP_BIN" ]; then
        "$STRIP_BIN" out/vw_homekit
    fi

    chmod 755 out/vw_homekit
    echo "built: out/vw_homekit"
}

test_linux() {
    mkdir -p out
    "${CC:-cc}" -O2 -Wall -Wextra -Wno-unused-parameter -Ivw_homekit \
        vw_homekit/vw_homekit.c vw_homekit/srp3072.c vw_homekit/hap_tlv.c \
        vw_homekit/hap_mdns.c vw_homekit/car_bridge.c \
        vw_homekit/third_party/monocypher.c vw_homekit/third_party/monocypher-ed25519.c \
        -o out/vw_homekit_host
    python3 vw_homekit/test_hap_e2e.py ./out/vw_homekit_host
}

case "$TARGET" in
    jar)
        build_jar
        ;;
    homekit)
        build_homekit
        ;;
    test-linux)
        test_linux
        ;;
    all)
        build_jar
        build_homekit
        ;;
    *)
        echo "用法: [JDK=/path/to/jdk8] [QNX_TARGET=/path/to/sdp/target/qnx6] $0 [all|jar|homekit|test-linux]" >&2
        exit 1
        ;;
esac
