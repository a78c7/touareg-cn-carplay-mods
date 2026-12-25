#!/usr/bin/env python3
"""Run zz_BootGuard followed by the real signed modkit_install.sh (paths redirected) against a simulated head unit.

What matters: after the base has run, the boot entry must be either untouched or backed by a complete copy.
Free space is simulated by a `cp` that truncates once a byte budget for the boot directory is used up.
"""
import os
import pathlib
import shutil
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
GUARD = ROOT / 'USB/Mods/zz_BootGuard/Update/install.sh'
BASE = ROOT / 'USB/Data/ExceptionList.fec_2017327-0730/0'
if not BASE.is_dir():
    BASE = ROOT / 'USB/__PendingData/ExceptionList.fec_2017327-0730/0'
def pick_base_shell():
    """Pick a ksh-compatible shell that supports both [[ ... ]] and `local` (modkit_install.sh:87).
    macOS /bin/ksh is AT&T ksh93 which rejects `local`; mksh (pdksh-family, closest to QNX) and bash support both.
    """
    for cand in ('mksh', 'ksh', 'bash'):
        p = shutil.which(cand)
        if not p:
            continue
        r = subprocess.run([p, '-c', 'f() { local x=1; [[ "$x" == "1" ]]; }; f'], capture_output=True)
        if r.returncode == 0:
            return p
    raise RuntimeError('no shell found supporting both [[ ... ]] and local')


BASE_SHELL = pick_base_shell()
KSH_MOD = shutil.which('mksh') or shutil.which('ksh') or BASE_SHELL
STOCK = b'\x7fELF' + bytes(range(256)) * 1900
CP = '''#!/usr/bin/env python3
import os, shutil, sys
a = [x for x in sys.argv[1:] if not x.startswith('-')]
src, dst = a[0], a[-1]
if len(a) != 2 or os.path.isdir(src): sys.exit(os.spawnv(os.P_WAIT, '/bin/cp', ['cp'] + sys.argv[1:]))
if os.path.isdir(dst): dst = os.path.join(dst, os.path.basename(src))
d, room = os.environ['LIMIT_DIR'], int(os.environ['LIMIT_BYTES'])
data = open(src, 'rb').read()
if os.path.dirname(dst) == d:
    used = sum(os.path.getsize(os.path.join(d, f)) for f in os.listdir(d) if os.path.join(d, f) != dst)
    room -= used
    if len(data) > room:
        open(dst, 'wb').write(data[:max(room, 0)]); print('cp: No space left on device', file=sys.stderr); sys.exit(1)
open(dst, 'wb').write(data)
'''


def run(name, entry, entry0, limit, guard, last_mod=None, real=None, staged=None):
    with tempfile.TemporaryDirectory() as td:
        t = pathlib.Path(td)
        binp, per, ota, usb, tools = t/'app/eso/bin', t/'persist', t/'ota', t/'usb', t/'tools'
        for d in (binp, per, ota, usb/'Mods', usb/'Logs', tools):
            d.mkdir(parents=True)
        for f in ('servicemgrmibhigh.sh', 'modkit_persist.sh'):
            shutil.copy(BASE/f, per/f)
        if staged is not None:
            if staged is False:
                (per/'servicemgrmibhigh.sh').unlink()
            else:
                (per/'servicemgrmibhigh.sh').write_bytes(staged)
        if entry is not None:
            (binp/'servicemgrmibhigh').write_bytes(entry)
        if entry0 is not None:
            (binp/'servicemgrmibhigh0').write_bytes(entry0)
        if real is not None:
            (binp/'servicemgrmibhigh0.real').write_bytes(real)
        (tools/'cp').write_text(CP)
        (tools/'mount').write_text('#!/bin/sh\nexit 0\n')
        (tools/'ksh').write_text(f'#!/bin/sh\nexec "{KSH_MOD}" "$@"\n')
        for f in ('cp', 'mount', 'ksh'):
            (tools/f).chmod(0o755)
        if guard:
            shutil.copytree(GUARD.parents[1], usb/'Mods/zz_BootGuard')
        if last_mod:
            m = usb/'Mods/VW_WiFi_Dev/Update'
            m.mkdir(parents=True)
            (m/'install.sh').write_text(last_mod.format(bin=binp))
        base = (BASE/'modkit_install.sh').read_text()
        # Replace GNU-sed-only RELEASE_VERSION pipeline (pc is mocked anyway) for BSD sed compatibility on macOS.
        for a, b in (("sed ':a;N;$!ba;s/\\n//g'", 'cat'),
                     ('/mnt/app/armle/usr/bin/pc', 'true'), ('/mnt/app', str(t/'app')),
                     ('/mnt/persist_new', str(per)), ('/mnt/ota', str(ota))):
            base = base.replace(a, b)
        (t/'base.sh').write_text(base)
        env = dict(os.environ, PATH=f'{tools}:{os.environ["PATH"]}', MEDIA_PATH=str(usb), LIMIT_DIR=str(binp),
                   LIMIT_BYTES=str(limit), BOOTGUARD_APP_ROOT=str(t/'app'), BOOTGUARD_PERSIST_ROOT=str(per))
        r = subprocess.run([BASE_SHELL, str(t/'base.sh')], env=env, capture_output=True, text=True)
        now = (binp/'servicemgrmibhigh').read_bytes() if (binp/'servicemgrmibhigh').exists() else None
        bak = (binp/'servicemgrmibhigh0').read_bytes() if (binp/'servicemgrmibhigh0').exists() else None
        script = (BASE/'servicemgrmibhigh.sh').read_bytes()
        log = usb/'Logs/zz_BootGuard.log'
        leftovers = [f.name for f in binp.iterdir() if '.guard' in f.name]
        assert not leftovers, (name, leftovers)
        return dict(name=name, changed=now != entry, installed=now == script, backup_ok=bak == STOCK,
                    note=(usb/'Logs/_STOP_boot_entry_not_changed.txt').exists(),
                    log=log.read_text() if log.exists() else '', out=r.stdout + r.stderr)


def bootable(r):
    """Untouched entry, or our small script in front of a complete stock program."""
    return not r['changed'] or (r['installed'] and r['backup_ok'])


N = len(STOCK)
script = (BASE/'servicemgrmibhigh.sh').read_bytes()

# The hazard is real without the guard: the base replaces the entry behind a truncated backup.
r = run('no guard, full disk', STOCK, None, N + N // 2, False)
assert r['changed'] and not bootable(r), r

r = run('clean, enough room', STOCK, None, N * 4, True)
assert r['installed'] and r['backup_ok'] and not r['note'], r
for room in (N, N + 100, N + N // 2, N * 2, N * 3 - 1):
    r = run(f'clean, room {room}', STOCK, None, room, True)
    assert not r['changed'] and r['note'] and 'STOPPED' in r['log'], r
r = run('clean, stale partial backup', STOCK, STOCK[:1000], N * 4, True)
assert r['installed'] and r['backup_ok'], r
r = run('module fills disk just before', STOCK, None, N * 4, True, 'head -c %d /dev/zero > {bin}/big\n' % (N * 2))
assert not r['changed'] and r['note'], r

r = run('reinstall', script, STOCK, N * 4, True)
assert r['installed'] and r['backup_ok'] and not r['note'], r
r = run('reinstall, disk full', script, STOCK, N + len(script), True)
assert not r['changed'] and r['backup_ok'] and r['note'], r
r = run('unknown boot state', b'#!/bin/sh\nshop\n', b'not elf', N * 4, True)
assert not r['changed'] and r['note'], r
r = run('shop bypass', b'#!/bin/sh\nshop\n', b'#!/bin/sh\nwrapper', N * 4, True, real=STOCK)
assert not r['changed'] and not r['note'], r
# 0-byte staged servicemgrmibhigh.sh hazard: without guard base overwrites boot entry with empty file; guard must block it.
r = run('no guard, 0-byte staged', STOCK, None, N * 4, False, staged=b'')
assert r['changed'] and not bootable(r), r
r = run('0-byte staged, clean', STOCK, None, N * 4, True, staged=b'')
assert not r['changed'] and bootable(r) and r['note'] and 'STOPPED' in r['log'], r
r = run('0-byte staged, reinstall', script, STOCK, N * 4, True, staged=b'')
assert not r['changed'] and bootable(r) and r['backup_ok'] and r['note'] and 'STOPPED' in r['log'], r
r = run('missing staged script', STOCK, None, N * 4, True, staged=False)
assert not r['changed'] and not r['note'], r
print('Boot guard: hazards reproduced without guard; 15 guarded cases leave a bootable entry')
