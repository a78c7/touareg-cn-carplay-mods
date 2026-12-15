#!/bin/sh
# Cross-build the native parts for the MH2p head unit (QNX 6.6, ARMv7 Tegra K1) on Linux with clang + GNU ld.
# Needs:
#   - clang (tested 18), arm-linux-gnueabi binutils (ld)
#   - QNX 6.5/6.6 ARMv7 sysroot: https://github.com/luka-dev/qnx65-armv7-toolchain  (sdp/target/qnx6)
#   - QNX screen headers (screen/screen.h) for cl_render, e.g. from the same toolchain repo
#   - zlib source (https://github.com/madler/zlib, tested 1.3.1) for vhpatch: ZLIB_SRC=/path/to/zlib
# usage: QNX_TARGET=/path/to/sdp/target/qnx6 SCREEN_INC=/path/with/screen_h ZLIB_SRC=/path/to/zlib ./build.sh
# QNX 6.6 libc has no __aeabi_memcpy/memclr/ul2d (clang emits them) -> aeabi_shim.h provides them.
# Link with --hash-style=both (the QNX loader needs DT_HASH); lld-linked .so made dlsym(RTLD_NEXT) fail.
set -e
: ${QNX_TARGET:?set QNX_TARGET to .../sdp/target/qnx6}
: ${SCREEN_INC:=$QNX_TARGET/usr/include}
cd "$(dirname "$0")"; mkdir -p out
V="$(tr -d '\r\n' < ../tools/VERSION 2>/dev/null || echo v25.0)"
[ -n "$V" ] || V="v25.0"
L=$QNX_TARGET/armle-v7/lib; UL=$QNX_TARGET/armle-v7/usr/lib
CF="--target=armv7a-none-eabi -mfloat-abi=softfp -mfpu=neon -mthumb -fPIC -O2 -D__QNX__ -D__QNXNTO__ -D__ARM__ -D__LITTLEENDIAN__ -DTOUAREG_VERSION=\"$V\" -DNETD_VERSION=\"$V\" -nostdinc -Icommon -isystem $(clang -print-resource-dir)/include -isystem $SCREEN_INC -isystem $QNX_TARGET/usr/include -fno-stack-protector -Wno-format"
EXE_START="--dynamic-linker=/usr/lib/ldqnx.so.2 $L/crt1.o $L/crti.o $L/crtbegin.o"
EXE_END="$L/crtend.o $L/crtn.o"

# 0) Build-time assertion (Issue #44): verify streaming config parser & default cl.conf / dash.conf completeness
if ! grep -q "cl_conf_parse.h" clusterd/clusterd.c || ! grep -q "cl_conf_parse.h" cluster-probe/cl_probe.c; then
    echo "ERROR: clusterd.c / cl_probe.c must use common/cl_conf_parse.h streaming parser" >&2
    exit 1
fi
USB_CL_CONF="../USB/未选模块/VW_HUD_3_CarPlayCluster/Update/cl.conf"
USB_DASH_CONF="../USB/未选模块/VW_HUD_3_CarPlayCluster/Update/dash.conf"
if [ -f "$USB_CL_CONF" ] && [ -f "$USB_DASH_CONF" ] && command -v cc >/dev/null 2>&1; then
    cat > out/.check_conf.c <<'EOF'
#include <assert.h>
#include "cl_conf_parse.h"
int main(int argc, char **argv) {
    static const int def_va[1][4] = {{0,0,1920,0}};
    const char *p[1] = { argv[1] };
    cl_probe_conf_t pc; int amap = -1, tr = 0;
    assert(argc >= 3);
    assert(cl_conf_read_probe(p, 1, def_va, 1, 4, &pc) == 1 && pc.va_n >= 15 && pc.line_truncated == 0);
    assert(cl_conf_pick_va(p, 1, "高德地图", 1, 0, 0, &tr) == 0);
    assert(cl_conf_pick_va(p, 1, "百度地图", 1, 0, 0, &tr) == 3);
    assert(cl_conf_pick_va(p, 1, "Apple", 0, 0, 0, &tr) == 2);
    assert(cl_conf_pick_va(p, 1, "其他", 0, 0, 0, &tr) == 1);
    assert(cl_conf_read_amap_turn(argv[2], &amap, &tr) == 1 && amap == 3 && tr == 0);
    return 0;
}
EOF
    cc -Icommon out/.check_conf.c -o out/.check_conf && ./out/.check_conf "$USB_CL_CONF" "$USB_DASH_CONF"
    rm -f out/.check_conf.c out/.check_conf
fi

# 1) cl_probe.so - LD_PRELOAD into dio_manager (100% clean-room PolyForm Noncommercial 1.0.0)
#    + wired/cl_wired_rg.c & cl_wired.c: clean-room iAP2 Route Guidance for wired CarPlay (Cinemo stack)
WI="-Icluster-probe/wired"
clang $CF -fvisibility=hidden -c cluster-probe/cl_probe.c -o out/cl_probe.o
clang $CF -fvisibility=hidden $WI -c cluster-probe/wired/cl_wired_rg.c -o out/cl_wired_rg.o
clang $CF -fvisibility=hidden $WI -c cluster-probe/wired/cl_wired.c -o out/cl_wired.o
arm-linux-gnueabi-ld --hash-style=both -shared -soname cl_alt.so -o out/cl_probe.so -L$L -L$UL out/cl_probe.o \
    out/cl_wired_rg.o out/cl_wired.o -lsocket -lc
arm-linux-gnueabi-strip --strip-unneeded out/cl_probe.so

# 2) clusterd (integrated lo0 UDP bridge + Seqlock SHM)
clang $CF -Wall -Wextra -fvisibility=hidden -c clusterd/clusterd.c -o out/clusterd.o
arm-linux-gnueabi-ld --hash-style=both -o out/clusterd $EXE_START -L$L -L$UL out/clusterd.o -lsocket -lc $EXE_END
arm-linux-gnueabi-strip out/clusterd

# 3) cl_render (fifthBro cluster.c, CC BY-NC-SA 4.0 + QuickJS MIT v23/v25 30fps JS theme engine)
#    libscreen/libEGL/libGLESv2 must resolve to the head unit's own libraries at run time: link against
#    stub libraries with the same soname (do NOT use --unresolved-symbols=ignore-all, that crashes).
QJS_CF="--target=armv7a-none-eabi -mfloat-abi=softfp -mfpu=neon -mthumb -fPIC -Os -fwrapv -DNDEBUG -DQJS_NO_ATOMICS -DCONFIG_VERSION=\"2026-06-04\" -D__QNX__ -D__QNXNTO__ -D__ARM__ -D__LITTLEENDIAN__ -nostdinc -Icl_render/qnx_math_clean -Icommon -Icl_render/quickjs -isystem $(clang -print-resource-dir)/include -isystem $SCREEN_INC -isystem $QNX_TARGET/usr/include -fno-stack-protector -Wno-format -w"
for f in quickjs dtoa libregexp libunicode cutils; do
    clang $QJS_CF -include cl_render/qnx_math_clean/qjs_malloc.h -c cl_render/quickjs/$f.c -o out/qjs_$f.o
done
clang $CF -Wall -Wextra -DNDEBUG -DQJS_NO_ATOMICS -Icl_render/qnx_math_clean -DUSE_DASH -Icl_render -include cl_render/glchar.h -c cl_render/cluster.c -o out/cluster.o
clang $CF -Wall -Wextra -fvisibility=hidden -c cl_render/shim.c -o out/shim.o
for lib in libscreen.so.1 libEGL.so.1 libGLESv2.so.2; do
    [ -f out/$lib ] || { echo "need stub out/$lib (copy the real one from the head unit or build a stub with that soname)"; exit 1; }
done
arm-linux-gnueabi-ld --hash-style=both -o out/cl_render $EXE_START -L$L -L$UL out/cluster.o out/shim.o \
    out/qjs_quickjs.o out/qjs_dtoa.o out/qjs_libregexp.o out/qjs_libunicode.o out/qjs_cutils.o \
    out/libscreen.so.1 out/libEGL.so.1 out/libGLESv2.so.2 -lm -lc $EXE_END
arm-linux-gnueabi-strip out/cl_render

# 4) vhpatch - applies / reverts the full-screen CarPlay/CarLife byte patch on viewhandler.zip (zlib built in)
if [ -n "$ZLIB_SRC" ]; then
    for f in adler32 crc32 deflate inflate inffast inftrees trees zutil; do
        clang $CF -w -I"$ZLIB_SRC" -c "$ZLIB_SRC/$f.c" -o out/z_$f.o
    done
    clang $CF -Wall -Wextra -I"$ZLIB_SRC" -c vhpatch/vhpatch.c -o out/vhpatch.o
    arm-linux-gnueabi-ld --hash-style=both -o out/vhpatch $EXE_START -L$L -L$UL out/vhpatch.o out/z_*.o -lc $EXE_END
    arm-linux-gnueabi-strip out/vhpatch
fi

# 5) touareg_netd - CarPlay LAN (bcm0:8080) + on-demand hotspot (bcm2:8080) wireless console & mDNS daemon
python3 touareg_netd/gen_web_header.py
clang $CF -fvisibility=hidden -Itouareg_netd -c touareg_netd/touareg_netd.c -o out/touareg_netd.o
arm-linux-gnueabi-ld --hash-style=both -o out/touareg_netd $EXE_START -L$L -L$UL out/touareg_netd.o -lsocket -lc $EXE_END
arm-linux-gnueabi-strip out/touareg_netd

echo "built: out/cl_probe.so out/clusterd out/cl_render out/touareg_netd ${ZLIB_SRC:+out/vhpatch}"
