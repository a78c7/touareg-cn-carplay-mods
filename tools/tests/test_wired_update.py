"""Rehearse tools/wired_update.sh against a directory that stands in for the car. No network, no real ssh."""
import hashlib
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import threading

REPO = Path(__file__).resolve().parents[2]
VER = (REPO / 'tools/VERSION').read_text().strip()
MODS = REPO / 'USB/未选模块'
A = 'mnt/app/eso/bin/apps/'
J = 'mnt/app/eso/hmi/lsd/jars/'
FILES = [J + 'VWClusterNav_v6.jar', A + 'cluster/cl_probe.so', A + 'cluster/clusterd', A + 'cluster/cl_render',
         A + 'wifi_dev/touareg_netd', J + 'VWVoiceClimate.jar', 'mnt/app/eso/bin/vw_homekit']
WATCHED = [A + 'cluster/dash.conf', A + 'cluster/cl.conf', 'mnt/app/eso/hmi/lsd/config/bundles.properties',
           'mnt/system/etc/eso/production/smartphone_integrator.json']

# Runs the remote command in the stand-in tree; FAULT breaks one thing on purpose.
SSH = r'''#!/bin/bash
R=$SIM_ROOT; K=$(command -v mksh || command -v ksh || echo bash)
while [ $# -gt 0 ]; do case "$1" in root@*) shift; break ;; -N) exec sleep 1 ;; *) shift ;; esac; done
echo "$*" >> "$R/calls"
if [ -e "$R/down" ]; then n=$(cat "$R/down"); [ "$n" -gt 0 ] && { echo $((n-1)) > "$R/down"; exit 255; }; rm "$R/down"; fi
fix() { sed -E "s#(^|[^A-Za-z0-9_.])/(mnt|tmp|dev/ooc)/#\1$R/\2/#g; s#(^|[^A-Za-z0-9_.])/mnt/app( |\$)#\1$R/mnt/app\2#g; s#(^|[^A-Za-z0-9_.])/mnt/ota( |\$)#\1$R/mnt/ota\2#g"; }
export PATH="$R/bin:$PATH"
cmd=$(printf '%s\n' "$*" | fix)
case "$FAULT:$*" in
    cut_upload:*"clusterd.wired-new'"*"cat >"*|cut_upload:"cat > "*"clusterd.wired-new'") head -c 1000 > "$R/part"; cat >/dev/null; exec $K -c "$cmd" < "$R/part" ;;
    drop_read:"cat '"*"cl_render'") head -c 5000 "$R/mnt/app/eso/bin/apps/cluster/cl_render"; exit 255 ;;
esac
if [ "$1" = "/bin/ksh -s" ]; then
    fix > "$R/script"
    if [ "$FAULT" = swap_fail ] && grep -q SWAPPED "$R/script"; then
        python3 -c 'import pathlib,sys; p=pathlib.Path(sys.argv[1]); p.write_text(p.read_text().replace("cl_render.wired-new\x27 \x27", "missing\x27 \x27", 1))' "$R/script"
    fi
    $K "$R/script"
elif [[ "$1" == cat* ]]; then $K -c "$cmd"
else $K -c "$cmd" > "$R/out"; rc=$?; sed "s#$R##g" "$R/out"; (exit $rc); fi
rc=$?
if [ -s "$R/dev/ooc/system" ]; then
    : > "$R/dev/ooc/system"; find "$R/tmp" -mindepth 1 -delete; "$R/bin/boot"; echo 2 > "$R/down"; echo x >> "$R/reboots"
fi
exit $rc
'''


class Car(BaseHTTPRequestHandler):
    hvac, commands = True, []

    def log_message(self, *a):
        pass

    def reply(self, text):
        b = text.encode()
        self.send_response(200)
        self.send_header('Content-Length', str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        self.reply('{"ready":true,"hvacOn":%s}' % str(Car.hvac).lower() if self.path == '/caps' else '<html>%s</html>' % VER)

    def do_POST(self):
        q = self.rfile.read(int(self.headers['Content-Length'])).decode()
        Car.commands.append(q)
        if q in ('打开空调', '关闭空调'):
            Car.hvac = q == '打开空调'
        self.reply('空调已开')


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def local(rel):
    return next(p for p in MODS.rglob(Path(rel).name) if 'Update' in p.parts)


def make_car(root, new=()):
    for rel in FILES + WATCHED + [A + 'wifi_dev/ota_version']:
        (root / rel).parent.mkdir(parents=True, exist_ok=True)
        (root / rel).write_text('old ' + rel + '\n')
    for rel in new:
        shutil.copyfile(local(rel), root / rel)
    (root / A / 'wifi_dev/ota_version').write_text('v25.4.3\n')
    for d in ('tmp', 'dev/ooc', 'bin', 'mnt/crashlogs/java', 'mnt/ota/modkit/Mods/VW_WiFi_Dev/Persist'):
        (root / d).mkdir(parents=True, exist_ok=True)
    (root / 'mnt/ota/modkit/Mods/VW_WiFi_Dev/Persist/install.sh').write_text('older persist\n')
    (root / A / 'cluster/j9_base_crashes').write_text('0\n')
    boot = f'''#!/bin/bash
v={VER}; grep -q "^old" {root}/{A}cluster/clusterd && v=v25.4.3
echo "VWClusterNav $v started (4 daemon threads)" > {root}/tmp/vwcn.log
echo "clusterd $v start pid=1" > {root}/tmp/clusterd.log
echo "VoiceHttpServer listening on *:6001" > {root}/tmp/vw_voice_climate.log
echo "gm=1 rspd=0.0" > {root}/tmp/dash.state
'''
    df_mock = '''#!/bin/sh
if [ "${SIM_DF_BAD:-0}" = "1" ]; then
    echo "df: format error"
    exit 0
fi
case "$*" in
    */mnt/ota*) echo "/dev/ota 20000 1 ${SIM_OTA_FREE:-15000} 1% /mnt/ota" ;;
    *)          echo "/dev/x 100000 1 ${SIM_FREE:-90000} 1% /mnt/app" ;;
esac
'''
    mount_mock = '#!/bin/sh\necho "$*" >> "$SIM_ROOT/mounts"\n'
    for name, text in (('boot', boot), ('mount', mount_mock), ('sync', '#!/bin/sh\n'),
                       ('pidin', '#!/bin/sh\necho clusterd; echo touareg_netd; echo vw_homekit; echo dio_manager\n'),
                       ('df', df_mock),
                       ('ssh', SSH)):
        (root / 'bin' / name).write_text(text)
        (root / 'bin' / name).chmod(0o755)
    subprocess.run([str(root / 'bin/boot')], check=True)


def snapshot(root):
    return {str(p.relative_to(root)): sha(p) for p in (root / 'mnt').rglob('*') if p.is_file()}


def run(root, *args, ok=True, **env):
    r = subprocess.run([os.environ.get('WIRED_TEST_BASH', 'bash'), str(REPO / 'tools/wired_update.sh'), *args], capture_output=True, text=True, timeout=60,
                       env=dict(os.environ, SIM_ROOT=str(root), WIRED_SSH=str(root / 'bin/ssh'), WIRED_KEY=str(root / 'bin/ssh'),
                                WIRED_STORE=str(root / 'store'), WIRED_VOICE_URL=URL, WIRED_WEB_URL=URL, WIRED_AC_WAIT='0',
                                WIRED_BOOT_WAIT='30', WIRED_POLL_INTERVAL='0', WIRED_RUN_WAIT='0', **env))
    assert (r.returncode == 0) == ok, (args, env, r.returncode, r.stdout, r.stderr)
    return r.stdout + r.stderr


srv = HTTPServer(('127.0.0.1', 0), Car)
threading.Thread(target=srv.serve_forever, daemon=True).start()
URL = 'http://127.0.0.1:%d' % srv.server_port


def fresh(fn):
    with tempfile.TemporaryDirectory() as t:
        root = Path(t)
        make_car(root)
        fn(root)


def full_cycle(root):
    before = snapshot(root)
    out = run(root, 'check')
    assert '共 8 个文件要换' in out and '未装' in out and snapshot(root) == before, out
    out = run(root, 'install')
    assert '--yes' in out and snapshot(root) == before and not (root / 'reboots').exists()
    out = run(root, 'install', '--yes')
    assert '自动检测全部通过' in out and VER in out, out
    after = snapshot(root)
    for rel in FILES:
        assert after[rel] == sha(local(rel)), rel
        assert (root / rel).stat().st_mode & 0o777 == (0o644 if rel.endswith('.jar') else 0o755)
    for rel in WATCHED:
        assert after[rel] == before[rel]
    assert (root / A / 'wifi_dev/ota_version').read_text().strip() == VER
    assert not list((root / 'mnt').rglob('*.wired-new')) and not Car.commands.count('关闭空调')
    assert '不用装' in run(root, 'install', '--yes')
    out = run(root, 'verify', '--ac')
    assert Car.commands[-2:] == ['关闭空调', '打开空调'] and Car.hvac, out
    # a second, partial change must still roll back to the very first state
    (root / FILES[0]).write_text('old ' + FILES[0] + '\n')
    assert '沿用已有的退回点' in run(root, 'install', '--yes')
    assert '--yes' in run(root, 'rollback') and snapshot(root)[FILES[2]] == after[FILES[2]]
    n = len(Car.commands)
    out = run(root, 'rollback', '--yes')
    assert '自动检测全部通过' in out and len(Car.commands) == n, out
    now = snapshot(root)
    assert all(now[k] == v for k, v in before.items()), [k for k in before if now[k] != before[k]]
    assert not (root / 'store/current').exists()
    run(root, 'rollback', '--yes', ok=False)


def refused(env, reason, prepare=lambda root: None):
    def case(root):
        prepare(root)
        before = snapshot(root)
        out = run(root, 'install', '--yes', ok=False, **env)
        assert reason in out and snapshot(root) == before and not (root / 'reboots').exists(), (reason, out)
    return case


def last_mount_is_ro(root):
    lines = [l.strip() for l in (root / 'mounts').read_text().splitlines() if l.strip()]
    app_lines = [l for l in lines if '/mnt/app' in l]
    return bool(app_lines) and app_lines[-1].startswith('-ur ')


def swap_fail(root):
    before = snapshot(root)
    out = run(root, 'install', '--yes', ok=False, FAULT='swap_fail')
    assert 'rollback --yes' in out and not (root / 'reboots').exists(), out
    assert not list((root / 'mnt').rglob('*.wired-new')), 'leftover .wired-new after swap_fail'
    assert last_mount_is_ro(root), (root / 'mounts').read_text()
    run(root, 'rollback', '--yes')
    now = snapshot(root)
    assert all(now[k] == v for k, v in before.items())


def upload_fail_remounts_ro(root):
    before = snapshot(root)
    out = run(root, 'install', '--yes', ok=False, FAULT='cut_upload')
    assert '读回核对不一致' in out and snapshot(root) == before and not (root / 'reboots').exists(), out
    assert not list((root / 'mnt').rglob('*.wired-new')), 'leftover .wired-new after cut_upload'
    assert last_mount_is_ro(root), (root / 'mounts').read_text()


def partial_rollback_verifies_all(root):
    # Only one file differs from current repo version; all other installed modules must still be verified after rollback.
    for rel in FILES[1:]:
        shutil.copyfile(local(rel), root / rel)
    shutil.copyfile(MODS / 'VW_WiFi_Dev/Persist/install.sh', root / 'mnt/ota/modkit/Mods/VW_WiFi_Dev/Persist/install.sh')
    before = snapshot(root)
    out = run(root, 'install', '--yes')
    assert '自动检测全部通过' in out, out
    out = run(root, 'rollback', '--yes')
    assert '换回 1 个文件' in out and '控车接口就绪' in out and '手机控制台 8080 能打开' in out and '自动检测全部通过' in out, out
    now = snapshot(root)
    assert all(now[k] == v for k, v in before.items())


def baseline_clears_safemode_and_sets_iopkt(root):
    (root / A / 'cluster/safe_mode').write_text('1\n')
    out = run(root, 'install', '--yes')
    assert '自动检测全部通过' in out, out
    assert not (root / A / 'cluster/safe_mode').exists()
    assert (root / A / 'wifi_dev/iopkt_base_cores').read_text().strip() == '0'


def help_slice_clean(root):
    out = run(root, ok=False)
    assert 'wired_update.sh check' in out and 'set -u' not in out, out


def ensure_axbridge_hint_bash32(root):
    # 1) 静态门禁：确认 tools/wired_update.sh 不存在任何未加花括号的 $var<非ASCII>（防 macOS bash 3.2 set -u 崩）
    import sys
    sys.path.insert(0, str(REPO / 'tools'))
    import check_qnx_sh
    wired_lines = (REPO / 'tools/wired_update.sh').read_text(encoding='utf-8').splitlines()
    bad_vars = check_qnx_sh.find_unbraced_var_before_nonascii(wired_lines)
    assert not bad_vars, f'unbraced $var before non-ASCII in wired_update.sh: {bad_vars}'

    # 2) 动态实测 ensure_axbridge() 无免密 sudo 提示分支（macOS 上强制用系统 /bin/bash 3.2 + UTF-8 locale 复现真实环境）
    stub_dir = root / 'ax_stubs'
    stub_dir.mkdir(exist_ok=True)
    fake_ax = stub_dir / 'axbridge'
    stubs = {
        'uname': '#!/bin/sh\necho Darwin\n',
        'nc': '#!/bin/sh\nexit 1\n',
        'pgrep': '#!/bin/sh\nexit 1\n',
        'sudo': '#!/bin/sh\nexit 1\n',
        'ssh': '#!/bin/sh\nexit 255\n',
        'axbridge': '#!/bin/sh\nexit 0\n',
    }
    for name, body in stubs.items():
        p = stub_dir / name
        p.write_text(body)
        p.chmod(0o755)

    bash_bin = '/bin/bash' if (os.uname().sysname == 'Darwin' and os.path.exists('/bin/bash')) else os.environ.get('WIRED_TEST_BASH', 'bash')
    env = dict(os.environ)
    env.pop('WIRED_SSH', None)
    env['PATH'] = f"{stub_dir}:{env.get('PATH', '/usr/bin:/bin')}"
    env['WIRED_KEY'] = str(root / 'bin/ssh')
    env['WIRED_AXBRIDGE'] = str(fake_ax)
    env['WIRED_HOST'] = '172.16.250.248'
    if os.uname().sysname == 'Darwin':
        env['LC_ALL'] = 'en_US.UTF-8'
    r = subprocess.run([bash_bin, str(REPO / 'tools/wired_update.sh'), 'check'],
                       capture_output=True, text=True, timeout=15, env=env)
    out = r.stdout + r.stderr
    assert r.returncode != 0, out
    assert f'检测到本机 {fake_ax}，但当前无免密 sudo 权限' in out, out
    assert 'unbound variable' not in out, out


def crash_detected(root):
    run(root, 'install', '--yes')
    (root / 'mnt/crashlogs/java/x').write_text('x')
    assert '新增崩溃：Java 1' in run(root, 'verify', ok=False)
    (root / 'tmp/vw_hmi_safe_mode').write_text('')
    assert '安全模式' in run(root, 'verify', ok=False)


cases = [
    full_cycle, swap_fail, upload_fail_remounts_ro, partial_rollback_verifies_all,
    baseline_clears_safemode_and_sets_iopkt, help_slice_clean, ensure_axbridge_hint_bash32, crash_detected,
    refused({'FAULT': 'drop_read'}, '不完整'),
    refused({'SIM_FREE': '3000'}, '空间不够'),
    refused({'SIM_DF_BAD': '1'}, 'df 输出异常'),
    refused({'SIM_OTA_FREE': '100'}, '/mnt/ota 空间不够'),
    refused({}, '车在动', lambda r: (r / 'tmp/dash.state').write_text('gm=4 rspd=12.0\n')),
    refused({}, '挡位不在 P', lambda r: (r / 'tmp/dash.state').write_text('gm=4 rspd=0.0\n')),
    refused({}, '没做完的升级', lambda r: (r / A / '.ota_pending').write_text('x')),
]
for c in cases:
    fresh(c)
print('Wired update rehearsal: install, verify, rollback and %d failure cases passed' % (len(cases) - 1))
