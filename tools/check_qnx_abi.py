#!/usr/bin/env python3
"""
tools/check_qnx_abi.py — QNX 6.6 ARMv7 ELF ABI & 动态符号硬门禁（纯 Python 3 零外部依赖）

核查项：
  1. 全部车机原生二进制均为 ELF32 Little-Endian ARM (EM_ARM=40)；
  2. 可执行文件 PT_INTERP 严格等于 /usr/lib/ldqnx.so.2（彻底阻断 Linux ld.so.1 错链事故）；
  3. 全部动态链接可执行文件与 .so 均必须包含 SysV DT_HASH（QNX 动态加载器必需）；Linux 交叉链接产物同时要求 DT_GNU_HASH
     （ad-hoc 模式自动识别无 PT_DYNAMIC/PT_INTERP 的静态 ELF，如 fecswap，避免误报）；
  4. cl_render 严格禁止链接 libz.so.2（已切除保时捷 canim 死代码），且严禁存在直接未定义 gl* 符号
     （必须经 eglGetProcAddress 动态解析以防撞 SDK 桩崩溃）；
  5. clusterd 与 vw_homekit 必须链接 libsocket（支撑 127.0.0.1 lo0 通信与 CarPlay 私有链路网络服务）；
  6. 全部原生二进制严禁存在 QNX 6.6 libc.so.3 实车缺失的 __aeabi_* / _LDclass 未定义符号（默认模式与 ad-hoc 模式统一执行）。
"""
import os
import struct
import sys

EM_ARM = 40
PT_INTERP = 3
PT_DYNAMIC = 2
DT_NULL = 0
DT_NEEDED = 1
DT_HASH = 4
DT_STRTAB = 5
DT_SYMTAB = 6
DT_GNU_HASH = 0x6FFFFEF5
SHT_DYNSYM = 11
SHN_UNDEF = 0
STB_GLOBAL = 1
STB_WEAK = 2


def parse_elf32(path):
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 52 or data[:4] != b"\x7fELF":
        raise ValueError("not an ELF binary")
    ei_class, ei_data = data[4], data[5]
    if ei_class != 1 or ei_data != 1:
        raise ValueError(f"expected ELF32 LE, got class={ei_class} data={ei_data}")
    e_type, e_machine, _, _, e_phoff, e_shoff, _, _, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx = struct.unpack_from(
        "<HHIIIIIHHHHHH", data, 16
    )
    if e_machine != EM_ARM:
        raise ValueError(f"expected EM_ARM(40), got e_machine={e_machine}")

    interp = None
    dyn_off = dyn_sz = 0
    for i in range(e_phnum):
        p_type, p_offset, _, _, p_filesz, _, _, _ = struct.unpack_from("<IIIIIIII", data, e_phoff + i * e_phentsize)
        if p_type == PT_INTERP:
            raw = data[p_offset : p_offset + p_filesz]
            interp = raw.split(b"\x00", 1)[0].decode("ascii", errors="replace")
        elif p_type == PT_DYNAMIC:
            dyn_off, dyn_sz = p_offset, p_filesz

    sections = []
    for i in range(e_shnum):
        sh = struct.unpack_from("<IIIIIIIIII", data, e_shoff + i * e_shentsize)
        sections.append(sh)

    dynstr = b""
    dynsym_undef = []
    for sh in sections:
        sh_type, _, _, sh_offset, sh_size, sh_link, _, _, sh_entsize = sh[1], sh[2], sh[3], sh[4], sh[5], sh[6], sh[7], sh[8], sh[9]
        if sh_type == SHT_DYNSYM and sh_link < len(sections):
            str_sh = sections[sh_link]
            dynstr = data[str_sh[4] : str_sh[4] + str_sh[5]]
            ent = sh_entsize or 16
            for off in range(sh_offset, sh_offset + sh_size, ent):
                st_name, _, _, st_info, _, st_shndx = struct.unpack_from("<IIIBBH", data, off)
                if st_shndx == SHN_UNDEF and st_name > 0:
                    end = dynstr.find(b"\x00", st_name)
                    if end > st_name:
                        dynsym_undef.append(dynstr[st_name:end].decode("ascii", errors="replace"))

    has_dt_hash = False
    has_gnu_hash = False
    needed = []
    if dyn_off and dyn_sz:
        for off in range(dyn_off, dyn_off + dyn_sz, 8):
            d_tag, d_val = struct.unpack_from("<II", data, off)
            if d_tag == DT_NULL:
                break
            elif d_tag == DT_HASH:
                has_dt_hash = True
            elif d_tag == DT_GNU_HASH:
                has_gnu_hash = True
            elif d_tag == DT_NEEDED and dynstr:
                end = dynstr.find(b"\x00", d_val)
                if end > d_val:
                    needed.append(dynstr[d_val:end].decode("ascii", errors="replace"))

    return {
        "e_type": e_type,
        "interp": interp,
        "has_dynamic": bool(dyn_off and dyn_sz),
        "has_dt_hash": has_dt_hash,
        "has_gnu_hash": has_gnu_hash,
        "needed": needed,
        "undef": dynsym_undef,
        "size": len(data),
    }


# QNX 6.6 libc.so.3 实车缺失的 clang __aeabi_* 与浮点分类符号（必须经 src/common/aeabi_shim.h 静态补齐）
QNX_MISSING_UNDEF_SYMS = {
    "__aeabi_memcpy", "__aeabi_memcpy4", "__aeabi_memcpy8",
    "__aeabi_memmove", "__aeabi_memmove4", "__aeabi_memmove8",
    "__aeabi_memset", "__aeabi_memset4", "__aeabi_memset8",
    "__aeabi_memclr", "__aeabi_memclr4", "__aeabi_memclr8",
    "__aeabi_ul2d", "__aeabi_ul2f", "__aeabi_l2d", "__aeabi_d2lz",
    "_LDclass",
}


def check_ad_hoc_files(paths, allow_no_gnu_hash=False):
    """校验命令行传入的任意车机 ARMv7 ELF（支持主仓外实验目录复用同一套硬门禁）"""
    errors = []
    for p in paths:
        label = os.path.basename(p)
        if not os.path.isfile(p):
            errors.append(f"{p}: missing binary")
            continue
        try:
            info = parse_elf32(p)
        except Exception as exc:
            errors.append(f"{p}: {exc}")
            continue
        is_exe = info["e_type"] == 2  # ET_EXEC
        is_static = is_exe and not info["has_dynamic"] and info["interp"] is None
        if not is_static:
            if is_exe and info["interp"] != "/usr/lib/ldqnx.so.2":
                errors.append(f"{p}: bad PT_INTERP={info['interp']!r} (expected '/usr/lib/ldqnx.so.2')")
            if not info["has_dt_hash"]:
                errors.append(f"{p}: missing DT_HASH (required by QNX loader)")
            if not allow_no_gnu_hash and not info["has_gnu_hash"]:
                errors.append(f"{p}: missing DT_GNU_HASH (must link with GNU arm-linux-gnueabi-ld --hash-style=both)")
        bad_syms = [s for s in info["undef"] if s in QNX_MISSING_UNDEF_SYMS]
        if bad_syms:
            errors.append(f"{p}: forbidden QNX-missing undefined symbols (include aeabi_shim.h): {bad_syms[:8]}")
        interp_label = "static" if is_static else (info["interp"] or "shared")
        print(
            f"  OK {label:22s} {info['size']:9d} B  interp={interp_label:19s}  needed={','.join(info['needed'])}"
        )
    if errors:
        print("QNX ABI CHECK FAILED:")
        for e in errors:
            print("  -", e)
        sys.exit(1)
    print(f"QNX ABI CHECK PASSED ({len(paths)} ad-hoc binaries verified)")


def main():
    argv = sys.argv[1:]
    if argv:
        allow_no_gnu = False
        paths = []
        for a in argv:
            if a == "--allow-no-gnu-hash":
                allow_no_gnu = True
            elif a in ("-h", "--help"):
                print("Usage: check_qnx_abi.py [--allow-no-gnu-hash] [elf_path ...]")
                print("  No args: verify all 8 repo release binaries.")
                print("  With paths: verify arbitrary QNX 6.6 ARMv7 executables / .so files.")
                sys.exit(0)
            else:
                paths.append(a)
        check_ad_hoc_files(paths, allow_no_gnu_hash=allow_no_gnu)
        return

    repo = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
    targets = [
        ("USB/未选模块/VW_HUD_3_CarPlayCluster/Update/cl_render", True, "cl_render", True),
        ("USB/未选模块/VW_HUD_3_CarPlayCluster/Update/clusterd", True, "clusterd", True),
        ("USB/未选模块/VW_HUD_3_CarPlayCluster/Update/cl_probe.so", False, "cl_probe.so", True),
        ("USB/未选模块/VW_WiFi_Dev/Update/touareg_netd", True, "touareg_netd", True),
        ("USB/未选模块/VW_FullScreenCarPlay/Update/vhpatch", True, "vhpatch", True),
        ("USB/未选模块/VW_FullScreenCarLife/Update/vhpatch_carlife", True, "vhpatch_carlife", True),
        ("USB/未选模块/VW_FullScreenCarLife/Update/carlife_probe.so", False, "carlife_probe.so", True),
        ("USB/未选模块/VW_VoiceClimate/Update/vw_homekit", True, "vw_homekit", False),
    ]
    errors = []
    for rel, is_exe, label, require_gnu_hash in targets:
        p = os.path.join(repo, rel)
        if not os.path.isfile(p):
            errors.append(f"{rel}: missing binary")
            continue
        try:
            info = parse_elf32(p)
        except Exception as exc:
            errors.append(f"{rel}: {exc}")
            continue
        if is_exe and info["interp"] != "/usr/lib/ldqnx.so.2":
            errors.append(f"{rel}: bad PT_INTERP={info['interp']!r} (expected '/usr/lib/ldqnx.so.2')")
        if not info["has_dt_hash"]:
            errors.append(f"{rel}: missing DT_HASH (required by QNX loader)")
        if require_gnu_hash and not info["has_gnu_hash"]:
            errors.append(f"{rel}: missing DT_GNU_HASH")
        bad_syms = [s for s in info["undef"] if s in QNX_MISSING_UNDEF_SYMS]
        if bad_syms:
            errors.append(f"{rel}: forbidden QNX-missing undefined symbols (include aeabi_shim.h): {bad_syms[:8]}")
        if label == "cl_render":
            if any("libz" in n for n in info["needed"]):
                errors.append(f"{rel}: must NOT link libz ({info['needed']})")
            bad_gl = [s for s in info["undef"] if s.startswith("gl") and not s.startswith("global")]
            if bad_gl:
                errors.append(f"{rel}: forbidden direct gl* undefined symbols: {bad_gl[:8]}")
        if label in ("clusterd", "vw_homekit"):
            if not any("libsocket" in n for n in info["needed"]):
                errors.append(f"{rel}: expected libsocket in DT_NEEDED ({info['needed']})")
        print(
            f"  OK {label:16s} {info['size']:9d} B  interp={info['interp'] or 'shared':19s}  needed={','.join(info['needed'])}"
        )

    if errors:
        print("QNX ABI CHECK FAILED:")
        for e in errors:
            print("  -", e)
        sys.exit(1)
    print(f"QNX ABI CHECK PASSED ({len(targets)} binaries verified)")


if __name__ == "__main__":
    main()
