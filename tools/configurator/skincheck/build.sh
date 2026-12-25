#!/bin/sh
# 重新生成 skincheck.wasm（改了 skincheck.c、v23_sandbox.h 或 quickjs 之后运行）。
# 需要 zig 0.17.x：pip install ziglang==0.17.1，然后 ZIG="python3 -m ziglang" sh build.sh
set -e
cd "$(dirname "$0")"
Q=../../../src/cl_render
${ZIG:-zig} cc -target wasm32-wasi -mexec-model=reactor -Os -fwrapv -fno-sanitize=all -w -DNDEBUG -DQJS_NO_ATOMICS \
  '-Dmalloc_usable_size(p)=0' -DCONFIG_VERSION=\"skincheck\" -Ishim -I"$Q" -Wl,--strip-all -Wl,-z,stack-size=1048576 \
  skincheck.c "$Q"/quickjs/quickjs.c "$Q"/quickjs/dtoa.c "$Q"/quickjs/libregexp.c "$Q"/quickjs/libunicode.c "$Q"/quickjs/cutils.c \
  -lm -o skincheck.wasm
python3 - <<'PY'
import hashlib
S = '../../../src/cl_render/'
files = ['build.sh', 'skincheck.c', S + 'v23_sandbox.h'] + [S + 'quickjs/' + f for f in
    ('cutils.c','cutils.h','dtoa.c','dtoa.h','libregexp-opcode.h','libregexp.c','libregexp.h','libunicode-table.h',
     'libunicode.c','libunicode.h','list.h','quickjs-atom.h','quickjs-opcode.h','quickjs.c','quickjs.h')]
h = hashlib.sha256()
for f in files:
    h.update(open(f, 'rb').read().replace(b'\r\n', b'\n'))
wasm_h = hashlib.sha256(open('skincheck.wasm', 'rb').read()).hexdigest()
open('sources.sha256', 'w', newline='\n').write(
    f'{h.hexdigest()}  sources\n{wasm_h}  skincheck.wasm\n'
)
PY
ls -l skincheck.wasm
