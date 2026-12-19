#!/usr/bin/env python3
"""从仓根 VERSION 自动注入版本号并由 web_ui.html 生成嵌入式 C 字节数组头 web_ui_data.h。"""
import hashlib
import pathlib

here = pathlib.Path(__file__).resolve().parent
ver_file = here.parents[1] / "tools" / "VERSION"
version = ver_file.read_text(encoding="utf-8").strip() if ver_file.is_file() else "v25.4.3"
if not version:
    version = "v25.4.3"

src = here / "web_ui.html"
dst = here / "web_ui_data.h"
html = src.read_text(encoding="utf-8").replace("__TOUAREG_VERSION__", version)
data = html.encode("utf-8")

voice = here.parents[1] / "USB/未选模块/VW_VoiceClimate/Update"
def fingerprint(name):
    return hashlib.sha256((voice / name).read_bytes()).hexdigest()

lines = [
    f"/* Generated from web_ui.html ({version}) by gen_web_header.py; do not edit by hand. */",
    "#ifndef WEB_UI_DATA_H",
    "#define WEB_UI_DATA_H",
    "#include <stddef.h>",
    f'#define OTA_VOICE_SHA "{fingerprint("VWVoiceClimate.jar")}"',
    f'#define OTA_HOME_SHA "{fingerprint("vw_homekit")}"',
    "static const unsigned char WEB_UI_HTML[] = {",
]
for i in range(0, len(data), 16):
    chunk = ", ".join(f"0x{b:02x}" for b in data[i:i+16])
    lines.append(f"  {chunk},")
lines.append("};")
lines.append(f"static const size_t WEB_UI_HTML_LEN = {len(data)};")
lines.append("#endif")
dst.write_text("\n".join(lines) + "\n", encoding="utf-8")
print(f"Generated {dst} ({len(data)} bytes, version={version})")
