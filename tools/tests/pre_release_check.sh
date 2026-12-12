#!/bin/sh
# One-command pre-release verification script (unified gate shared by local checks & GitHub Actions CI).
# Runs: Go vet + Go race tests, 6 C unit test suites (ASan + UBSan), cppcheck,
#       52-item telemetry alignment / DOM ID / USB script / web_ui SHA-256 / VERSION / slot-99 sandbox,
#       QNX ARMv7 ABI & IBM J9 Java 1.4 JAR bytecode gates, and full POSIX/Bash syntax + shop-recovery checks.
set -e
cd "$(dirname "$0")/../.."
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"

echo "=== [1/6] Go vet & unit tests (-count=1 -race) ==="
(cd tools/configurator && go vet ./... && go test -count=1 -race -v ./...)

echo "=== [2/6] C unit tests (6 suites, ASan + UBSan) ==="
sh tools/tests/run_c_tests.sh

echo "=== [3/6] Static analysis (cppcheck across 7 C cores) ==="
cppcheck --enable=warning,performance,portability \
  --suppress=missingIncludeSystem --inline-suppr --error-exitcode=1 \
  -I src/common -I src/touareg_netd -I src/cluster-probe -I src/cluster-probe/wired \
  src/touareg_netd/touareg_netd.c \
  src/clusterd/clusterd.c \
  src/cluster-probe/cl_probe.c \
  src/cluster-probe/wired/cl_wired.c \
  src/cluster-probe/wired/cl_wired_rg.c \
  src/vhpatch/vhpatch.c \
  src/carlife/carlife_probe.c

echo "=== [4/6] Telemetry alignment, HTML DOM, VERSION/web_ui SHA-256, USB safety & slot-99 sandbox ==="
python3 - <<'PY'
import hashlib, json, os, re, subprocess, sys, tempfile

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

# 7) 皮肤模板同步检查 & 许可证 & 双副本 JAR 一致性
if open('tools/preview/vinyl_music_theme.js', 'rb').read() != open('tools/configurator/web/vinyl_music_theme.js', 'rb').read():
    errors.append('tools/preview/vinyl_music_theme.js != tools/configurator/web/vinyl_music_theme.js')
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

if errors:
    print('PRE-RELEASE CHECK FAILED:')
    for e in errors:
        print('  -', e)
    sys.exit(1)
print(f'ALL PYTHON CHECKS PASSED ({len(c_items)} telemetry items, VERSION={ver}, web_ui SHA-256, DOM IDs, USB scripts, slot-99 sandbox, repo hygiene)')
PY

echo "=== [5/6] QNX 6.6 ARMv7 ABI & IBM J9 Java 1.4 bytecode gates ==="
python3 tools/check_qnx_abi.py
python3 tools/check_j9_jar.py --pkg vwcn USB/未选模块/VW_HUD_2_ClusterNav/Update/VWClusterNav_v6.jar
python3 tools/check_j9_jar.py --pkg vwpopup USB/未选模块/VW_NoBtAuthPopup/Update/VWPopupFilter.jar
python3 tools/check_j9_jar.py --pkg vwpopup USB/未选模块/VW_NoSimPopup/Update/VWPopupFilter.jar

echo "=== [6/6] POSIX / Bash shell syntax checks & shop-recovery sandbox ==="
sh -n src/build.sh
sh -n src/carlife/build.sh
sh -n src/hud-java/build.sh
sh -n src/popup-filter-java/build.sh
sh -n tools/configurator/build.sh
sh -n tools/make_release.sh
sh -n tools/shop-recovery/test_shop_recovery.sh
sh -n tools/tests/run_c_tests.sh
sh -n tools/tests/pre_release_check.sh
bash -n tools/deploy_eth.sh
find USB -name '*.sh' -print0 | xargs -0 -n1 sh -n
sh tools/shop-recovery/test_shop_recovery.sh >/dev/null
echo "shop-recovery 16-scenario sandbox test: PASSED"

echo "ALL PRE-RELEASE CHECKS PASSED!"
