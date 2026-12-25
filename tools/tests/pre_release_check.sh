#!/bin/sh
# One-command pre-release verification script (unified gate shared by local checks & GitHub Actions CI).
# Runs: Go vet + Go race tests, 6 C unit test suites + vw_homekit HAP R2 E2E (ASan + UBSan), cppcheck (12 C cores),
#       52-item telemetry alignment / DOM ID / USB script / web_ui SHA-256 / VERSION / slot-99 sandbox,
#       QNX ARMv7 ABI & IBM J9 Java 1.4 JAR bytecode gates, VWVoiceClimate Java 1.4 E2E, and full POSIX/Bash syntax + shop-recovery checks.
set -e
cd "$(dirname "$0")/../.."
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"

echo "=== [1/7] Go vet & unit tests (-count=1 -race) ==="
(cd tools/configurator && go vet ./... && go test -count=1 -race -v ./...)

echo "=== [2/7] C unit tests (6 suites + vw_homekit HAP R2 E2E, ASan + UBSan) ==="
sh tools/tests/run_c_tests.sh
echo "[7/7] vw_homekit HAP R2 E2E (23 scenarios + pair-setup cooldown, ASan + UBSan)..."
(
  VWHK_TMPDIR=$(mktemp -d /tmp/touareg_vwhk_test.XXXXXX)
  trap 'rm -rf "$VWHK_TMPDIR"' EXIT
  "${CC:-cc}" -Wall -Wextra -Wno-unused-parameter -O1 -g \
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all \
    -Isrc/voice-climate/vw_homekit \
    src/voice-climate/vw_homekit/vw_homekit.c \
    src/voice-climate/vw_homekit/srp3072.c \
    src/voice-climate/vw_homekit/hap_tlv.c \
    src/voice-climate/vw_homekit/hap_mdns.c \
    src/voice-climate/vw_homekit/car_bridge.c \
    src/voice-climate/vw_homekit/third_party/monocypher.c \
    src/voice-climate/vw_homekit/third_party/monocypher-ed25519.c \
    -o "$VWHK_TMPDIR/vw_homekit_host"
  python3 src/voice-climate/vw_homekit/test_hap_e2e.py "$VWHK_TMPDIR/vw_homekit_host"
)

echo "=== [3/7] Static analysis (cppcheck across 12 C cores) ==="
cppcheck --enable=warning,performance,portability \
  --suppress=missingIncludeSystem --inline-suppr --error-exitcode=1 \
  --max-configs=1 -UTOUAREG_NETD_NO_MAIN -UMONOCYPHER_CPP_NAMESPACE \
  -I src/common -I src/touareg_netd -I src/cluster-probe -I src/cluster-probe/wired \
  -I src/voice-climate/vw_homekit \
  src/touareg_netd/touareg_netd.c \
  src/clusterd/clusterd.c \
  src/cluster-probe/cl_probe.c \
  src/cluster-probe/wired/cl_wired.c \
  src/cluster-probe/wired/cl_wired_rg.c \
  src/vhpatch/vhpatch.c \
  src/carlife/carlife_probe.c \
  src/voice-climate/vw_homekit/vw_homekit.c \
  src/voice-climate/vw_homekit/srp3072.c \
  src/voice-climate/vw_homekit/hap_tlv.c \
  src/voice-climate/vw_homekit/hap_mdns.c \
  src/voice-climate/vw_homekit/car_bridge.c

python3 -B tools/tests/test_probe_pipeline.py
node tools/tests/test_portal.cjs
node tools/tests/test_online_ota.cjs
python3 -B tools/tests/test_ota_channels_and_shortcut.py
python3 -B tools/tests/test_ota_pair.py
python3 -B tools/tests/test_carlife_keep.py
python3 -B tools/tests/test_boot_guard.py
python3 -B tools/tests/test_layout_keep.py
python3 -B tools/tests/test_wired_update.py

echo "=== [4/7] Telemetry alignment, HTML DOM, VERSION/web_ui SHA-256, USB safety & slot-99 sandbox ==="
python3 - <<'PY'
import hashlib, json, os, re, subprocess, sys, tempfile, zipfile

def read(p):
    with open(p, encoding='utf-8') as f:
        return f.read()

errors = []

# 1) 52 项仪表遥测三端对齐 (dash.c / package.go / web_ui.html)
c_blk = re.search(r'g_items\[IT_N\] = \{(.*?)\n\};', read('src/cl_render/dash.c'), re.S).group(1)
c_items = dict(re.findall(r'\{\s*"([a-z0-9]+)"\s*,\s*"([^"]+)"', c_blk))
go_blk = re.search(r'var catalogue = \[\]item\{(.*?)\n\}', read('tools/configurator/package.go'), re.S).group(1)
go_items = dict(re.findall(r'\{"([a-z0-9]+)"\s*,\s*"([^"]+)"', go_blk))
w_blk = re.search(r'const ITEMS=\[(.*?)\];', read('src/touareg_netd/web_ui.html'), re.S).group(1)
w_keys = set(re.findall(r'\["([a-z0-9]+)"', w_blk))
if len(c_items) < 52 or 'heading' not in c_items:
    errors.append(f'dash.c telemetry items incomplete: count={len(c_items)}, has_heading={"heading" in c_items}')
if c_items != go_items:
    errors.append(f'dash.c vs package.go mismatch: {set(c_items.items()) ^ set(go_items.items())}')
if set(c_items.keys()) != w_keys:
    errors.append(f'dash.c vs web_ui.html mismatch: {set(c_items.keys()) ^ w_keys}')

# 2) 前端裸 DOM ID 检查
for path in ['tools/configurator/web/index.html', 'src/touareg_netd/web_ui.html']:
    html = read(path)
    ids_def = set(re.findall(r'\bid="([^"]+)"', html))
    bare_dollar = set(re.findall(r"(?<!if \()\$\('([^']+)'\)\.", html))
    bare_gebi = set(re.findall(r"document\.getElementById\('([^']+)'\)\.", html))
    miss = (bare_dollar | bare_gebi) - ids_def
    if miss:
        errors.append(f'{path}: references missing DOM IDs {sorted(miss)}')

# 3) USB 脚本安全规则 (CRLF / Update 禁 remount ro / 禁 QNX 缺失命令 tr, wc, sed -i)
for root, _, fs in os.walk('USB'):
    for f in fs:
        if not f.endswith('.sh'):
            continue
        p = os.path.join(root, f)
        raw = open(p, 'rb').read()
        if b'\r\n' in raw:
            errors.append(f'{p}: contains CRLF line endings')
        txt = raw.decode('utf-8', errors='replace')
        for ln, line in enumerate(txt.splitlines(), 1):
            s = line.strip()
            if s.startswith('#'):
                continue
            if '/Update/' in p.replace('\\', '/') and re.search(r'\bmount\s+-ur\s+/mnt/(app|system)\b', s):
                errors.append(f'{p}:{ln}: Update script must NOT remount /mnt/app or /mnt/system read-only')
            if re.search(r'(^|[|;&$(`\s])(tr|wc)\s+', s) or re.search(r'\bsed\s+-i\b', s):
                errors.append(f'{p}:{ln}: QNX 6.6 script uses missing tool (tr / wc / sed -i): {s}')

# 4) 禁本机私人路径 & 禁配置器构建二进制滞留工作区
forbidden_paths = ['/' + 'Users/', '.gemini/' + 'antigravity']
for folder in ['src', 'tools', 'docs', 'USB']:
    for root, _, fs in os.walk(folder):
        for f in fs:
            if not f.endswith(('.sh', '.py', '.go', '.c', '.h', '.java', '.md', '.html', '.js')):
                continue
            p = os.path.join(root, f)
            txt = read(p)
            if any(bad in txt for bad in forbidden_paths):
                errors.append(f'{p}: contains hardcoded personal machine path')

for forbidden in ['USB/改装设置（Mac）.command', 'USB/改装设置（Windows）.exe']:
    if os.path.exists(forbidden):
        errors.append(f'{forbidden}: configurator release binary must NOT remain in working tree / git')

# 5) VERSION 唯一真相源对齐检查
ver = read('tools/VERSION').strip()
if not re.match(r'^v\d+\.\d+(\.\d+)?(-[A-Za-z0-9.]+)?$', ver):
    errors.append(f'tools/VERSION invalid: {ver!r}')
rn_m = re.search(r'^##\s+(v[^\s]+)', read('docs/RELEASE_NOTES.md'), re.M)
if not rn_m or rn_m.group(1) != ver:
    errors.append(f'docs/RELEASE_NOTES.md top heading {rn_m.group(1) if rn_m else None!r} != tools/VERSION {ver!r}')
wifi_upd = read('USB/未选模块/VW_WiFi_Dev/Update/install.sh')
if f'echo "{ver}"' not in wifi_upd and f"echo '{ver}'" not in wifi_upd and f'echo {ver}' not in wifi_upd:
    errors.append(f'VW_WiFi_Dev/Update/install.sh ota_version does not match VERSION {ver!r}')

# 6) web_ui_data.h 内容 SHA-256 逐字节校验（不仅比长度）
expected_html = read('src/touareg_netd/web_ui.html').replace('__TOUAREG_VERSION__', ver).encode('utf-8')
# CI packages prebuilt QNX binaries. A new header alone cannot update a stale USB payload.
# For 3-part patch releases (vX.Y.Z), touareg_netd must carry exact ver + exact web_ui.html,
# while untouched prebuilt modules may carry either exact ver (vX.Y.Z) or base minor (vX.Y).
from pathlib import Path
payload = Path('USB/未选模块')
base_ver_m = re.match(r'^(v\d+\.\d+)\.\d+(?:-[A-Za-z0-9.]+)?$', ver)
accepted_vers = [ver] + ([base_ver_m.group(1)] if base_ver_m else [])
for module, binary, fmt in [
    ('VW_HUD_3_CarPlayCluster', 'cl_render', '{v}'),
    ('VW_HUD_3_CarPlayCluster', 'cl_probe.so', '{v}'),
    ('VW_HUD_3_CarPlayCluster', 'clusterd', 'clusterd {v} start'),
    ('VW_FullScreenCarLife', 'carlife_probe.so', '{v}'),
    ('VW_WiFi_Dev', 'touareg_netd', 'touareg_netd {v} started '),
]:
    target = payload / module / 'Update' / binary
    raw = target.read_bytes()
    vers_to_check = [ver] if binary == 'touareg_netd' else accepted_vers
    suffix = b'' if binary == 'touareg_netd' else b'\0'
    if not any(fmt.format(v=v).encode() + suffix in raw for v in vers_to_check):
        errors.append(f'{target}: missing build marker for {" or ".join(vers_to_check)}')
    if binary == 'touareg_netd' and expected_html not in raw:
        errors.append(f'{target}: embedded console does not match web_ui.html')
for module, jar in [
    ('VW_HUD_2_ClusterNav', 'VWClusterNav_v6.jar'),
    ('VW_NoBtAuthPopup', 'VWPopupFilter.jar'),
    ('VW_NoSimPopup', 'VWPopupFilter.jar'),
]:
    target = payload / module / 'Update' / jar
    with zipfile.ZipFile(target) as archive:
        mf_lines = archive.read('META-INF/MANIFEST.MF').splitlines()
        if not any(f'Implementation-Version: {v}'.encode() in mf_lines for v in accepted_vers):
            errors.append(f'{target}: wrong Implementation-Version for {" or ".join(accepted_vers)}')

h_txt = read('src/touareg_netd/web_ui_data.h')
arr_m = re.search(r'WEB_UI_HTML\[\]\s*=\s*\{(.*?)\};', h_txt, re.S)
len_m = re.search(r'WEB_UI_HTML_LEN\s*=\s*(\d+)', h_txt)
if not arr_m or not len_m:
    errors.append('src/touareg_netd/web_ui_data.h malformed')
else:
    hdr_bytes = bytes(int(x, 16) for x in re.findall(r'0x([0-9a-fA-F]{2})', arr_m.group(1)))
    if int(len_m.group(1)) != len(expected_html) or len(hdr_bytes) != len(expected_html) or \
       hashlib.sha256(hdr_bytes).digest() != hashlib.sha256(expected_html).digest():
        errors.append(
            f'web_ui_data.h SHA-256/content mismatch vs web_ui.html+{ver} '
            f'(hdr_len={len(hdr_bytes)}, expected={len(expected_html)}); run python3 src/touareg_netd/gen_web_header.py'
        )

# 7) 皮肤模板同步检查 & 快捷指令 & 许可证 & 双副本 JAR 一致性
if open('tools/preview/vinyl_music_theme.js', 'rb').read() != open('tools/configurator/web/vinyl_music_theme.js', 'rb').read():
    errors.append('tools/preview/vinyl_music_theme.js != tools/configurator/web/vinyl_music_theme.js')
if open('tools/preview/ultra_dual_theme.js', 'rb').read() != open('tools/configurator/web/ultra_dual_theme.js', 'rb').read():
    errors.append('tools/preview/ultra_dual_theme.js != tools/configurator/web/ultra_dual_theme.js')
vc_jar_p = 'USB/未选模块/VW_VoiceClimate/Update/VWVoiceClimate.jar'
for binary, macro in [('VWVoiceClimate.jar', 'OTA_VOICE_SHA'), ('vw_homekit', 'OTA_HOME_SHA')]:
    expected_sha = hashlib.sha256(open(os.path.join(os.path.dirname(vc_jar_p), binary), 'rb').read()).hexdigest()
    if f'#define {macro} "{expected_sha}"' not in h_txt or expected_sha.encode() not in open('USB/未选模块/VW_WiFi_Dev/Update/touareg_netd', 'rb').read():
        errors.append(f'console and {binary} hashes do not agree; regenerate header and rebuild touareg_netd')
sc_checks = [
    ('src/voice-climate/shortcuts/查车况.shortcut', 'shortcuts/check_car.shortcut'),
    ('src/voice-climate/shortcuts/途锐控车.shortcut', 'shortcuts/ai_control.shortcut'),
    ('src/voice-climate/shortcuts/途锐下车查车快照.shortcut', 'shortcuts/parked_snapshot.shortcut'),
]
for sc_p, jar_entry in sc_checks:
    if not os.path.isfile(sc_p) or os.path.getsize(sc_p) == 0:
        errors.append(f'missing or empty signed shortcut: {sc_p}')
    else:
        sc_bytes = open(sc_p, 'rb').read()
        if not sc_bytes.startswith(b'AEA1'):
            errors.append(f'{sc_p}: expected Apple AEA1 signed shortcut header')
        if os.path.isfile(vc_jar_p):
            with zipfile.ZipFile(vc_jar_p) as vz:
                if jar_entry not in vz.namelist() or vz.read(jar_entry) != sc_bytes:
                    errors.append(f'{sc_p}: content mismatch vs {vc_jar_p}!{jar_entry}')
tpl_m = re.search(r'^window\.MY_THEME_TEMPLATE\s*=\s*(".*");$', read('tools/preview/index.html'), re.M)
if not tpl_m or json.loads(tpl_m.group(1)) != read('tools/preview/my_theme.js'):
    errors.append('tools/preview/index.html window.MY_THEME_TEMPLATE out of sync with tools/preview/my_theme.js')
if not os.path.isfile('docs/licenses/LICENSE.ADDITIONAL-TERMS.md'):
    errors.append('missing docs/licenses/LICENSE.ADDITIONAL-TERMS.md')
jar_bt = 'USB/未选模块/VW_NoBtAuthPopup/Update/VWPopupFilter.jar'
jar_sim = 'USB/未选模块/VW_NoSimPopup/Update/VWPopupFilter.jar'
if open(jar_bt, 'rb').read() != open(jar_sim, 'rb').read():
    errors.append(f'{jar_bt} != {jar_sim} (duplicate VWPopupFilter.jar out of sync)')

# 8) Issue #44: cl.conf / dash.conf 规则与流式解析守卫
cl_txt = read('USB/未选模块/VW_HUD_3_CarPlayCluster/Update/cl.conf')
dash_txt = read('USB/未选模块/VW_HUD_3_CarPlayCluster/Update/dash.conf')
for req in ['turn=高德,13,14', 'rule=高德,1,0', 'rule=百度,1,3', 'rule=Apple,*,2', 'rule=*,*,1']:
    if req not in cl_txt:
        errors.append(f'cl.conf missing required rule: {req}')
if len(re.findall(r'^area=', cl_txt, re.M)) < 15:
    errors.append('cl.conf has fewer than 15 area= entries')
if not re.search(r'^amap_turn=3\s*$', dash_txt, re.M):
    errors.append('dash.conf missing amap_turn=3')
for src_p, bad_tok in [
    ('src/clusterd/clusterd.c', 'cf[2048]'),
    ('src/clusterd/clusterd.c', 'dc[8192]'),
    ('src/cluster-probe/cl_probe.c', 'char b[2048]'),
]:
    if bad_tok in read(src_p):
        errors.append(f'{src_p}: regressed fixed config buffer {bad_tok}')

# 9) bundles.properties 99 号槽位保护 & 98 号槽位安全退役沙盒测试（直跑 VW_HUD_2 install.sh 真实 awk 逻辑）
hud2_sh = read('USB/未选模块/VW_HUD_2_ClusterNav/Update/install.sh')
m_awk = re.search(r"(RETIRE_98=\$\(awk.*?fi\n)(?=\nmount -uw /mnt/app)", hud2_sh, re.S)
if not m_awk:
    errors.append('VW_HUD_2_ClusterNav/Update/install.sh: could not locate bundles.properties awk block for sandbox test')
else:
    awk_snippet = m_awk.group(1)
    with tempfile.TemporaryDirectory(prefix='touareg_bp_sandbox_') as td:
        for case_name, content, expect_retire98, expect_lateload, must_keep, must_drop in [
            (
                'retire_own_98_preserve_99',
                "Bundle.Startup.Lateload = 61,62,95,97,98,99\n\n"
                "# VWPopupFilter: popup suppressor\n"
                "Bundle.Name.98 = VWPopupFilter\n"
                "Bundle.Activator.98 = vwpopup.Activator\n\n"
                "# CustomSlot99: must never be touched\n"
                "Bundle.Name.99 = CustomSlot99\n"
                "Bundle.Activator.99 = custom.Activator\n",
                '1',
                'Bundle.Startup.Lateload = 61,62,95,99,97',
                ['Bundle.Name.99 = CustomSlot99', 'Bundle.Activator.99 = custom.Activator',
                 'Bundle.Name.97 = VWClusterNav', 'Bundle.Activator.97 = vwcn.Activator'],
                ['Bundle.Name.98 = VWPopupFilter', 'Bundle.Activator.98 = vwpopup.Activator'],
            ),
            (
                'preserve_thirdparty_98_and_99',
                "Bundle.Startup.Lateload = 61,62,95,98,99\n\n"
                "Bundle.Name.98 = ThirdPartyMod\n"
                "Bundle.Activator.98 = tp.Activator\n\n"
                "Bundle.Name.99 = CustomSlot99\n"
                "Bundle.Activator.99 = custom.Activator\n",
                '0',
                'Bundle.Startup.Lateload = 61,62,95,98,99,97',
                ['Bundle.Name.98 = ThirdPartyMod', 'Bundle.Activator.98 = tp.Activator',
                 'Bundle.Name.99 = CustomSlot99', 'Bundle.Activator.99 = custom.Activator',
                 'Bundle.Name.97 = VWClusterNav'],
                [],
            ),
            (
                'crlf_preserve_99_retire_own_98',
                "Bundle.Startup.Lateload = 61,62,98,99\r\n\r\n"
                "Bundle.Name.98 = VWNoSimPopup\r\n"
                "Bundle.Activator.98 = vwnosim.Activator\r\n\r\n"
                "Bundle.Name.99 = CustomSlot99\r\n"
                "Bundle.Activator.99 = custom.Activator\r\n",
                '1',
                'Bundle.Startup.Lateload = 61,62,99,97',
                ['Bundle.Name.99 = CustomSlot99', 'Bundle.Activator.99 = custom.Activator',
                 'Bundle.Name.97 = VWClusterNav'],
                ['Bundle.Name.98 = VWNoSimPopup', '\r'],
            ),
        ]:
            bp_in = os.path.join(td, f'{case_name}.in')
            bp_out = os.path.join(td, f'{case_name}.out')
            with open(bp_in, 'wb') as f:
                f.write(content.encode('utf-8'))
            script = (
                f'set -e\nB="{bp_in}"\nBID=97\nBNAME=VWClusterNav\nBACT=vwcn.Activator\n'
                'BCMT="# VWClusterNav: test"\n'
                + awk_snippet.replace('/tmp/bp_new', bp_out)
                + '\necho "RETIRE_98=$RETIRE_98"\n'
            )
            res = subprocess.run(['sh', '-c', script], capture_output=True, text=True)
            if res.returncode != 0 or not os.path.isfile(bp_out):
                errors.append(f'slot-99 sandbox [{case_name}] failed: rc={res.returncode} out={res.stdout!r} err={res.stderr!r}')
                continue
            out_txt = open(bp_out, 'rb').read().decode('utf-8')
            if f'RETIRE_98={expect_retire98}' not in res.stdout:
                errors.append(f'slot-99 sandbox [{case_name}] RETIRE_98 mismatch: {res.stdout!r}')
            if expect_lateload not in out_txt.splitlines():
                errors.append(f'slot-99 sandbox [{case_name}] Lateload mismatch:\n{out_txt}')
            for tok in must_keep:
                if tok not in out_txt:
                    errors.append(f'slot-99 sandbox [{case_name}] lost required token {tok!r}')
            for tok in must_drop:
                if tok in out_txt:
                    errors.append(f'slot-99 sandbox [{case_name}] retained forbidden token {tok!r}')

# 10) VW_VoiceClimate 99 号槽位安装/幂等重装/防覆盖/干净卸载真实 awk 沙盒测试
vc_inst_sh = read('USB/未选模块/VW_VoiceClimate/Update/install.sh')
vc_un_sh = read('USB/未选模块/VW_VoiceClimate/Update/uninstall.sh')
m_vc_in_c = re.search(r"CONFLICT=\$\(awk -v bid=\"\$BID\" -v bname=\"\$BNAME\" -v jar=\"\$JAR\" -v bact=\"\$BACT\" '(.*?)' \"\$B\"\)", vc_inst_sh, re.S)
m_vc_in_o = re.search(r"OTHER_CNT=\$\(awk -v bid=\"\$BID\" '(.*?)' \"\$B\"\)", vc_inst_sh, re.S)
m_vc_in_edit = re.search(r"awk -v bid=\"\$BID\" -v bname=\"\$BNAME\" -v bact=\"\$BACT\" -v bcmt=\"\$BCMT\" '(.*?)' \"\$B\" > /tmp/bp_vc_new", vc_inst_sh, re.S)
m_vc_in_late = re.search(r"LATE_OK=\$\(awk -v bid=\"\$BID\" '(.*?)' /tmp/bp_vc_new\)", vc_inst_sh, re.S)
m_vc_un_c = re.search(r"CONFLICT=\$\(awk -v bid=\"\$BID\" -v bname=\"\$BNAME\" -v jar=\"\$JAR\" -v bact=\"\$BACT\" '(.*?)' \"\$B\"\)", vc_un_sh, re.S)
m_vc_un_o = re.search(r"OTHER_CNT=\$\(awk -v bid=\"\$BID\" '(.*?)' \"\$B\"\)", vc_un_sh, re.S)
m_vc_un_edit = re.search(r"awk -v bid=\"\$BID\" -v bname=\"\$BNAME\" '(.*?)' \"\$B\" > /tmp/bp_vc_un", vc_un_sh, re.S)
m_vc_un_late = re.search(r"LATE_OK=\$\(awk -v bid=\"\$BID\" '(.*?)' /tmp/bp_vc_un\)", vc_un_sh, re.S)
if not all((m_vc_in_c, m_vc_in_o, m_vc_in_edit, m_vc_in_late, m_vc_un_c, m_vc_un_o, m_vc_un_edit, m_vc_un_late)):
    errors.append('VW_VoiceClimate install.sh/uninstall.sh: could not locate awk blocks for slot-99 sandbox test')
else:
    def run_awk(prog, path, **kv):
        cmd = ['awk']
        for k, v in kv.items():
            cmd += ['-v', f'{k}={v}']
        cmd += [prog, path]
        return subprocess.check_output(cmd, text=True)

    with tempfile.TemporaryDirectory(prefix='touareg_vc99_sandbox_') as td:
        bp_in = os.path.join(td, 'bp.in')
        bp_out = os.path.join(td, 'bp.out')
        vc_cmt = '# VWVoiceClimate: offline Siri & HomeKit vehicle bridge (USB mod VW_VoiceClimate)'

        # 10a) 97+98+99 共存与仅 97 基线安装 + 干净卸载且绝不动 97/98
        for cname, base_bp, want_add_late, want_un_late, has98 in [
            (
                'coexist_97_98_99',
                "Bundle.Startup.Lateload = 61,62,95,97,98\n\n"
                "Bundle.Name.97 = VWClusterNav\n"
                "Bundle.Activator.97 = vwcn.Activator\n\n"
                "Bundle.Name.98 = VWPopupFilter\n"
                "Bundle.Activator.98 = vwpopup.Activator\n",
                'Bundle.Startup.Lateload = 61,62,95,97,98,99',
                'Bundle.Startup.Lateload = 61,62,95,97,98',
                True,
            ),
            (
                'coexist_97_only',
                "Bundle.Startup.Lateload = 61,62,95,97\r\n"
                "Bundle.Name.97 = VWClusterNav\r\n"
                "Bundle.Activator.97 = vwcn.Activator\r\n",
                'Bundle.Startup.Lateload = 61,62,95,97,99',
                'Bundle.Startup.Lateload = 61,62,95,97',
                False,
            ),
        ]:
            open(bp_in, 'wb').write(base_bp.encode('utf-8'))
            c0 = run_awk(m_vc_in_c.group(1), bp_in, bid='99', bname='VWVoiceClimate', jar='VWVoiceClimate.jar', bact='vwvc.Activator').strip()
            other0 = int(run_awk(m_vc_in_o.group(1), bp_in, bid='99').strip())
            added = run_awk(m_vc_in_edit.group(1), bp_in, bid='99', bname='VWVoiceClimate', bact='vwvc.Activator', bcmt=vc_cmt)
            open(bp_out, 'wb').write(added.encode('utf-8'))
            late1 = run_awk(m_vc_in_late.group(1), bp_out, bid='99').strip()
            new1 = int(run_awk('/^Bundle\\./ {c++} END {print c+0}', bp_out).strip())
            if c0 != '0' or late1 != '1' or new1 != other0 + 2 or want_add_late not in added.splitlines() or \
               'Bundle.Name.99 = VWVoiceClimate' not in added or 'Bundle.Activator.99 = vwvc.Activator' not in added or \
               'Bundle.Name.97 = VWClusterNav' not in added or (has98 and 'Bundle.Name.98 = VWPopupFilter' not in added) or '\r' in added:
                errors.append(f'vc99 sandbox [{cname} install] failed: c={c0} late={late1} cnt={new1}/{other0+2}\n{added}')

            # 10b) 99 槽位幂等重装（含 CRLF 输入）
            open(bp_in, 'wb').write(added.replace('\n', '\r\n').encode('utf-8'))
            c_re = run_awk(m_vc_in_c.group(1), bp_in, bid='99', bname='VWVoiceClimate', jar='VWVoiceClimate.jar', bact='vwvc.Activator').strip()
            other_re = int(run_awk(m_vc_in_o.group(1), bp_in, bid='99').strip())
            reinst = run_awk(m_vc_in_edit.group(1), bp_in, bid='99', bname='VWVoiceClimate', bact='vwvc.Activator', bcmt=vc_cmt)
            open(bp_out, 'wb').write(reinst.encode('utf-8'))
            late_re = run_awk(m_vc_in_late.group(1), bp_out, bid='99').strip()
            new_re = int(run_awk('/^Bundle\\./ {c++} END {print c+0}', bp_out).strip())
            if c_re != '0' or late_re != '1' or new_re != other_re + 2 or \
               reinst.count('Bundle.Name.99 = VWVoiceClimate') != 1 or reinst.count('Bundle.Activator.99 = vwvc.Activator') != 1 or \
               reinst.count('# VWVoiceClimate:') != 1 or want_add_late not in reinst.splitlines() or '\r' in reinst:
                errors.append(f'vc99 sandbox [{cname} idempotent reinstall] failed: c={c_re} late={late_re} cnt={new_re}/{other_re+2}\n{reinst}')

            # 10c) 干净卸载 99 且不动 97/98
            open(bp_in, 'wb').write(reinst.encode('utf-8'))
            cu = run_awk(m_vc_un_c.group(1), bp_in, bid='99', bname='VWVoiceClimate', jar='VWVoiceClimate.jar', bact='vwvc.Activator').strip()
            other_u = int(run_awk(m_vc_un_o.group(1), bp_in, bid='99').strip())
            uninst = run_awk(m_vc_un_edit.group(1), bp_in, bid='99', bname='VWVoiceClimate')
            open(bp_out, 'wb').write(uninst.encode('utf-8'))
            late_u = run_awk(m_vc_un_late.group(1), bp_out, bid='99').strip()
            new_u = int(run_awk('/^Bundle\\./ {c++} END {print c+0}', bp_out).strip())
            if cu != '0' or late_u != '1' or new_u != other_u or want_un_late not in uninst.splitlines() or \
               'Bundle.Name.99' in uninst or 'Bundle.Activator.99' in uninst or '# VWVoiceClimate:' in uninst or \
               'Bundle.Name.97 = VWClusterNav' not in uninst or (has98 and 'Bundle.Name.98 = VWPopupFilter' not in uninst):
                errors.append(f'vc99 sandbox [{cname} uninstall] failed: c={cu} late={late_u} cnt={new_u}/{other_u}\n{uninst}')

        # 10d) 未知 99 槽位防覆盖与防误删（Bundle.Name.99 与 Bundle.Activator.99 任一不匹配必须拦截）
        for ulabel, unk_bp in [
            (
                'unknown_name_99',
                "Bundle.Startup.Lateload = 61,62,97,99\n"
                "Bundle.Name.99 = ThirdPartySlot99\n"
                "Bundle.Activator.99 = vwvc.Activator\n",
            ),
            (
                'unknown_act_99',
                "Bundle.Startup.Lateload = 61,62,97,99\n"
                "Bundle.Name.99 = VWVoiceClimate\n"
                "Bundle.Activator.99 = thirdparty.Activator\n",
            ),
        ]:
            open(bp_in, 'wb').write(unk_bp.encode('utf-8'))
            ci = run_awk(m_vc_in_c.group(1), bp_in, bid='99', bname='VWVoiceClimate', jar='VWVoiceClimate.jar', bact='vwvc.Activator').strip()
            cu = run_awk(m_vc_un_c.group(1), bp_in, bid='99', bname='VWVoiceClimate', jar='VWVoiceClimate.jar', bact='vwvc.Activator').strip()
            if ci == '0' or cu == '0':
                errors.append(f'vc99 sandbox [{ulabel}] failed to reject unknown slot 99: install_c={ci} uninstall_c={cu}')


# 10b) 在主机临时目录执行两份 99 脚本，挂载与 sync 为空操作，其他命令仅处理合成文件。
def test_voice_update_transaction():
    from pathlib import Path

    with tempfile.TemporaryDirectory(prefix="vc99_publish_") as work:
        root = Path(work)
        usb = root / "usb"
        app = root / "mnt/app/eso"
        registry = app / "hmi/lsd/config/bundles.properties"
        jar = app / "hmi/lsd/jars/VWVoiceClimate.jar"
        bridge = app / "bin/vw_homekit"
        pairing = root / "mnt/persist_new/vw_homekit/state.dat"
        for directory in (root / "tmp", usb, root / "mnt/persist_new/fec", registry.parent,
                          jar.parent, bridge.parent, pairing.parent):
            directory.mkdir(parents=True)
        registry.write_text("Bundle.Startup.Lateload = 61,97,98\nBundle.Name.97 = Cluster\nBundle.Name.98 = Popup\n")
        pairing.write_bytes(b"test-only")
        (usb / jar.name).write_bytes(b"old jar")
        (usb / bridge.name).write_bytes(b"old bridge")
        def installed():
            return tuple(p.read_bytes() if p.is_file() else None for p in (registry, jar, bridge, pairing))

        def run(script, fail="", before=None):
            src = script.replace("/mnt/", "./mnt/").replace("/tmp/", "./tmp/").replace("/dev/mnanda", "./dev/mnanda")
            wrappers = """
mount() { [ "$FAIL" != mount ]; }
sync() { :; }
cp() { [ "$FAIL" != "cp:${3##*/}" ] || return 1; command cp "$@"; }
mv() { [ "$FAIL" != "mv:${3##*/}" ] || return 1; command mv "$@"; }
chmod() { [ "$FAIL" != "chmod:${2##*/}" ] || return 1; command chmod "$@"; }
"""
            state = before or installed()
            result = subprocess.run(["/bin/sh"], input=wrappers+src, cwd=work, text=True,
                                    env=dict(PATH="/usr/bin:/bin", OEM="VW", MOD_PATH="./usb", FAIL=fail),
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            if fail:
                assert result.returncode != 0 and "ERROR:" in result.stdout and " done ===" not in result.stdout, (fail, result.stdout)
                assert installed() == state, (fail, "changed live files after failure", result.stdout)
            else:
                assert result.returncode == 0 and " done ===" in result.stdout, result.stdout
            assert pairing.read_bytes() == b"test-only"
            assert not list(app.rglob("*.vc-*")), (fail, "leftover staging/rollback files")

        stock = installed()
        run(vc_inst_sh, "cp:vw_homekit.vc-new")
        run(vc_inst_sh, "mv:vw_homekit")
        run(vc_inst_sh, "mv:bundles.properties")
        run(vc_inst_sh)
        assert installed()[1:3] == (b"old jar", b"old bridge") and "Bundle.Name.99 = VWVoiceClimate" in registry.read_text()
        (usb / jar.name).write_bytes(b"new jar")
        (usb / bridge.name).write_bytes(b"")
        run(vc_inst_sh, "empty package")
        (usb / bridge.name).write_bytes(b"new bridge")
        for failure in ("mount", "cp:VWVoiceClimate.jar.vc-new", "cp:vw_homekit.vc-new",
                        "chmod:vw_homekit.vc-new", "cp:bundles.properties.vc-new", "cp:vw_homekit.vc-prev",
                        "mv:VWVoiceClimate.jar", "mv:vw_homekit", "mv:bundles.properties"):
            run(vc_inst_sh, failure)
        run(vc_inst_sh)
        updated = installed()
        assert updated[1:3] == (b"new jar", b"new bridge")
        run(vc_inst_sh)
        assert installed() == updated
        for failure in ("mount", "cp:bundles.properties.vc-new", "mv:VWVoiceClimate.jar.vc-prev",
                        "mv:vw_homekit.vc-prev", "mv:bundles.properties"):
            run(vc_un_sh, failure)
        # 断电残留：安装断在复制/切换途中，卸载断在移走文件途中，重试都必须自动恢复。
        def leftover(path, suffix, data):
            path.with_name(path.name + suffix).write_bytes(data)
        for script in (vc_inst_sh, vc_un_sh):
            run(vc_inst_sh)
            leftover(jar, ".vc-prev", b"half")
            leftover(jar, ".vc-new", b"half")
            leftover(bridge, ".vc-new", b"half")
            leftover(registry, ".vc-new", b"half")
            run(script)
            assert installed() == (updated if script is vc_inst_sh else stock)
            run(vc_inst_sh)
            jar.rename(jar.with_name(jar.name + ".vc-prev"))
            leftover(registry, ".vc-new", b"half")
            run(script)
            assert installed() == (updated if script is vc_inst_sh else stock)
        # 移走文件后断电，接着安装又失败：必须回到断电前那份程序，不能丢。
        run(vc_inst_sh)
        jar.rename(jar.with_name(jar.name + ".vc-prev"))
        src_new = (usb / jar.name).read_bytes()
        (usb / jar.name).write_bytes(b"newer jar")
        run(vc_inst_sh, "mv:vw_homekit", before=updated)
        (usb / jar.name).write_bytes(src_new)
        run(vc_un_sh)
        assert installed() == stock
        run(vc_un_sh)
        assert installed() == stock
        registry.write_text("Bundle.Startup.Lateload = 61,99\nBundle.Name.99 = Unknown\n")
        run(vc_inst_sh, "third-party")
        run(vc_un_sh, "third-party")

test_voice_update_transaction()

# 10c) USB 与 OTA 互斥，仪表中途失败后不能由上游 Persist 启动新旧混装。
def test_usb_ota_and_cluster():
    from pathlib import Path

    modules = Path("USB/未选模块")
    cluster = modules / "VW_HUD_3_CarPlayCluster"
    with tempfile.TemporaryDirectory(prefix="cluster_usb_") as work:
        root = Path(work)
        usb = root / "usb"
        usb.mkdir()
        wrappers = """
mount() { [ "$FAIL" != "mount:$2" ]; }
sync() { :; }
cp() { [ "$FAIL" != "cp:$(basename "$3")" ] || return 1; command cp "$@"; }
mv() { [ "$FAIL" != "mv:$(basename "$3")" ] || return 1; command mv "$@"; }
"""
        def run(src, fail="", error=""):
            for prefix in ("/mnt/", "/tmp/", "/dev/shmem/", "/dev/mnanda", "/dev/fs0"):
                src = src.replace(prefix, "." + prefix)
            res = subprocess.run(["/bin/bash"], cwd=work, input=wrappers + src,
                                 env=dict(PATH="/usr/bin:/bin", MOD_PATH="./usb", MEDIA_PATH="./usb",
                                          RELEASE_VERSION="MH2p_CN_VWG36_P9999", OEM="VW", FAIL=fail),
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=5)
            assert (res.returncode != 0 and error in res.stdout if error else res.returncode == 0), (fail, error, res.stdout)

        apps = root / "mnt/app/eso/bin/apps"
        pending = apps / ".ota_pending"
        guards = []
        for module in modules.iterdir():
            if not module.name.startswith(("VW_HUD_", "VW_WiFi_Dev", "VW_NoBtAuthPopup", "VW_NoSimPopup")):
                continue
            for action in ("install", "uninstall"):
                src = (module / "Update" / (action + ".sh")).read_text()
                start = src.index("if [ ! -d /mnt/app/eso ]")
                end = src.index("\nfi\n", src.index("if [ -e /mnt/app/eso/bin/apps/.ota_pending ]")) + 4
                assert "mount -uw " not in src[:start] and start < end, module
                guards.append(src[start:end])
        assert len(guards) == 14
        for guard in guards:
            run(guard, "mount:qnx6", "cannot mount app")
            run(guard, error="app unavailable")
        apps.mkdir(parents=True)
        pending.write_text("undo")
        for guard in guards:
            run(guard, error="unfinished OTA transaction")
        pending.unlink()
        for guard in guards:
            run(guard)

        live = apps / "cluster"
        jar = root / "mnt/app/eso/hmi/lsd/jars/VWClusterNav_v6.jar"
        registry = jar.parent.parent / "config/bundles.properties"
        si = root / "mnt/system/etc/eso/production/smartphone_integrator.json"
        for d in (root / "tmp", root / "mnt/ota", live, jar.parent, registry.parent, si.parent):
            d.mkdir(parents=True)
        jar.write_text("bundle")
        registry.write_text("Bundle.Startup.Lateload = 61,97\nBundle.Name.97 = VWClusterNav\nBundle.Activator.97 = vwcn.Activator\n")
        stock = '{"carplay":{"envs":["LD_PRELOAD=./mnt/app/eso/bin/apps/cluster/dio_cluster.so","DIO_CLUSTER_LOG=1"]}}\n'
        si.write_text(stock)
        (live / "dio_cluster.so").write_text("hook")
        files = ("cl_probe.so", "cl_render", "clusterd", "cl.sh", "cl.conf", "dash.conf")
        for name in files:
            (usb / name).write_text("new")
        (usb / "dash.conf").write_text("trip_base=0\n")
        (usb / "smartphone_env.awk").write_text(read("USB/smartphone_env.awk").replace("/mnt/", "./mnt/"))
        install = (cluster / "Update/install.sh").read_text()
        persist = (cluster / "Persist/install.sh").read_text()
        persist = persist[:persist.index("# v22.0 zero-wear")]  # 只运行启动前检查，不拉起进程
        marker = live / ".usb_install_pending"
        def blocked():
            run(persist, error="incomplete cluster installation")
        run(install, "mv:smartphone_integrator.json", "ERROR:")
        assert marker.exists() and si.read_text() == stock
        blocked()
        run(install)
        assert not marker.exists() and not (live / "disable").exists()
        run(persist)
        (live / "dash.conf").write_text("trip_base=123\n")
        for name in files[:3]:
            (usb / name).write_text("next")
        for failure in ("mount:./mnt/system", "cp:clusterd.cluster-new"):
            run(install, failure, "ERROR:")
            assert not marker.exists() and all((live / n).read_text() == "new" for n in files[:3])
            run(persist)
        run(install, "mv:clusterd", "ERROR:")
        assert (live / "cl_render").read_text() == "next" and (live / "clusterd").read_text() == "new"
        assert marker.exists() and (live / "disable").exists()
        blocked()
        run(install)
        assert (live / "dash.conf").read_text() == "trip_base=123\n"
        assert all((live / n).read_text() == "next" for n in files[:3])
        run(persist)
        pending.write_text("backup")
        blocked()
        run(install, error="unfinished OTA transaction")
        pending.unlink()
        for target in (jar, registry, live / "cl_render"):
            old = target.read_bytes()
            target.write_bytes(b"")
            blocked()
            target.write_bytes(old)
        original = registry.read_text()
        for broken in (original.replace(",97", ""), original.replace("61,97", "97,97"), original.replace("vwcn.", "other.")):
            registry.write_text(broken)
            blocked()
            run(install, error="bundle 97 missing")
        registry.write_text(original)
        si.write_text(stock)
        blocked()
        run(install)
        run(persist)

test_usb_ota_and_cluster()

if errors:
    print('PRE-RELEASE CHECK FAILED:')
    for e in errors:
        print('  -', e)
    sys.exit(1)
print(f'ALL PYTHON CHECKS PASSED ({len(c_items)} telemetry items, VERSION={ver}, web_ui SHA-256, DOM IDs, USB scripts, slot-99 sandbox, repo hygiene)')
PY

echo "=== [5/7] QNX 6.6 ARMv7 ABI, QNX Shell & IBM J9 Java 1.4 bytecode gates ==="
python3 tools/check_qnx_abi.py
python3 tools/check_qnx_sh.py
python3 tools/check_j9_jar.py --pkg vwcn USB/未选模块/VW_HUD_2_ClusterNav/Update/VWClusterNav_v6.jar
python3 tools/check_j9_jar.py --pkg vwpopup USB/未选模块/VW_NoBtAuthPopup/Update/VWPopupFilter.jar
python3 tools/check_j9_jar.py --pkg vwpopup USB/未选模块/VW_NoSimPopup/Update/VWPopupFilter.jar
python3 tools/check_j9_jar.py --pkg vwvc USB/未选模块/VW_VoiceClimate/Update/VWVoiceClimate.jar

echo "=== [6/7] VWVoiceClimate Java 1.4 E2E regression (VoiceClimateE2ETest) ==="
detect_jdk8() {
  for cand in "${JDK8:-}" "${JDK:-}" "${JAVA_HOME:-}"; do
    if [ -n "$cand" ] && [ -x "$cand/bin/javac" ] && [ -x "$cand/bin/java" ]; then
      if "$cand/bin/javac" -version 2>&1 | grep -q '1\.8'; then
        printf '%s' "$cand"
        return 0
      fi
    fi
  done
  if command -v javac >/dev/null 2>&1 && command -v java >/dev/null 2>&1; then
    if javac -version 2>&1 | grep -q '1\.8'; then
      printf '%s' "PATH"
      return 0
    fi
  fi
  return 1
}
JDK8_FOUND=$(detect_jdk8 || true)
if [ -n "$JDK8_FOUND" ]; then
  (
    VC_TMPDIR=$(mktemp -d /tmp/touareg_vc_java.XXXXXX)
    trap 'rm -rf "$VC_TMPDIR"' EXIT
    if [ "$JDK8_FOUND" = "PATH" ]; then
      JAVAC_BIN=javac
      JAVA_BIN=java
    else
      JAVAC_BIN="$JDK8_FOUND/bin/javac"
      JAVA_BIN="$JDK8_FOUND/bin/java"
    fi
    # Test the exact HUD JAR distributed on USB. Only replace I/O with the test double.
    HUD_JAR="USB/未选模块/VW_HUD_2_ClusterNav/Update/VWClusterNav_v6.jar"
    mkdir -p "$VC_TMPDIR/hud-stubs" "$VC_TMPDIR/hud-test"
    "$JAVAC_BIN" -encoding UTF-8 -nowarn -d "$VC_TMPDIR/hud-stubs" $(find src/hud-java/stubs -name '*.java' ! -name '._*' | sort)
    "$JAVAC_BIN" -encoding UTF-8 -nowarn -cp "$HUD_JAR:$VC_TMPDIR/hud-stubs" -d "$VC_TMPDIR/hud-test" src/hud-java/test/HudReliabilityTest.java src/hud-java/test/altitude/*.java
    "$JAVA_BIN" -cp "$VC_TMPDIR/hud-test:$HUD_JAR:$VC_TMPDIR/hud-stubs" vwcn.HudReliabilityTest
    "$JAVA_BIN" -cp "$VC_TMPDIR/hud-test:$HUD_JAR:$VC_TMPDIR/hud-stubs" vwcn.AltitudeTest
    mkdir -p "$VC_TMPDIR/stubs" "$VC_TMPDIR/classes/shortcuts" "$VC_TMPDIR/test"
    STUB_SRCS=$(find src/voice-climate/stubs -name '*.java' ! -name '._*' | sort)
    PROD_SRCS=$(find src/voice-climate/src -name '*.java' ! -name '._*' | sort)
    TEST_SRCS=$(find src/voice-climate/test -name '*.java' ! -name '._*' | sort)
    "$JAVAC_BIN" -encoding UTF-8 -nowarn -source 1.4 -target 1.4 -d "$VC_TMPDIR/stubs" $STUB_SRCS
    "$JAVAC_BIN" -encoding UTF-8 -nowarn -source 1.4 -target 1.4 -cp "$VC_TMPDIR/stubs" -d "$VC_TMPDIR/classes" $PROD_SRCS
    cp "src/voice-climate/shortcuts/查车况.shortcut" "$VC_TMPDIR/classes/shortcuts/check_car.shortcut"
    cp "src/voice-climate/shortcuts/途锐控车.shortcut" "$VC_TMPDIR/classes/shortcuts/ai_control.shortcut"
    cp "src/voice-climate/shortcuts/途锐下车查车快照.shortcut" "$VC_TMPDIR/classes/shortcuts/parked_snapshot.shortcut"
    "$JAVAC_BIN" -encoding UTF-8 -nowarn -source 1.4 -target 1.4 -cp "$VC_TMPDIR/stubs:$VC_TMPDIR/classes" -d "$VC_TMPDIR/test" $TEST_SRCS
    "$JAVA_BIN" -cp "$VC_TMPDIR/stubs:$VC_TMPDIR/classes:$VC_TMPDIR/test" vwvc.VoiceClimateE2ETest
  )
elif [ "${CI:-}" = "true" ]; then
  echo "ERROR: JDK 8 not found in CI (CI=true requires mandatory VoiceClimateE2ETest execution)" >&2
  exit 1
else
  echo "SKIP: JDK 8 not found locally (set JDK8=/path/to/jdk8 to run VoiceClimateE2ETest; mandatory in CI)"
fi

echo "=== [7/7] POSIX / Bash shell syntax checks & shop-recovery sandbox ==="
sh -n src/build.sh
sh -n src/carlife/build.sh
sh -n src/hud-java/build.sh
sh -n src/popup-filter-java/build.sh
sh -n src/voice-climate/build.sh
sh -n tools/configurator/build.sh
sh -n tools/make_release.sh
sh -n tools/shop-recovery/test_shop_recovery.sh
sh -n tools/tests/run_c_tests.sh
sh -n tools/tests/pre_release_check.sh
bash -n tools/deploy_eth.sh
bash -n tools/wired_update.sh
find USB -name '*.sh' -print0 | xargs -0 -n1 sh -n
sh tools/shop-recovery/test_shop_recovery.sh >/dev/null
echo "shop-recovery 16-scenario sandbox test: PASSED"

echo "ALL PRE-RELEASE CHECKS PASSED!"
