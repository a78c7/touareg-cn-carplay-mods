"""Exercise the USB scripts in a private tree. The #49 probe transcript is simulated."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

USB = Path(__file__).resolve().parents[2] / 'USB'
SRC = USB / '未选模块/VW_FullScreenCarLife/Update'
VIEW = """probe: state=unknown mode=none entries=0
probe candidate: Cm_429C.jxe size=23814 crc=98ef7fe4 [CARLIFE_MAIN]
  ctor_cand @12948: h=760 x=0 y=0 w=1680
"""
WIDTH = 'Layout.CarLife.Canvas_Dimension.width=1680\r\n'
INFO = WIDTH + 'Layout.CarLife.Canvas_Dimension.height=760\r\n'
PHONE = '{\n "carplay":{"envs":["KEEP=1"]},\n "carlife":{"envs":["X=2"]}\n}\n'


def test(root):
    media = root/'usb'
    mod = media/'Mods/VW_FullScreenCarLife/Update'
    app = root/'mnt/app/eso'
    skin = app/'hmi/lsd/Resources/skin3'
    hud = app/'hmi/lsd/jars/VWClusterNav_v6.jar'
    pending = media/'Mods/VW_HUD_2_ClusterNav'
    target = app/'bin/apps/carlife_mod'
    si = root/'mnt/system/etc/eso/production/smartphone_integrator.json'
    for folder in (mod, root/'tmp', target, skin, si.parent, hud.parent, pending/'Update'):
        folder.mkdir(parents=True)
    shutil.copyfile(USB/'smartphone_env.awk', media/'smartphone_env.awk')
    for name in ('common.sh', 'install.sh', 'uninstall.sh'):
        src = re.sub(r'/(mnt|tmp|dev/shmem)/', lambda m: str(root)+m.group(), (SRC/name).read_text())
        (mod/name).write_text(src)
    (mod/'vhpatch_carlife').write_text(
        '#!/bin/sh\ncase "$1" in check) echo unknown;; probe) cat "$2";; *) exit 88;; esac\nexit 3\n')
    (mod/'carlife_fullscreen.patch').touch()
    (mod/'keep_view').touch()
    (mod/'carlife_probe.so').write_bytes(b'new')
    (target/'other').write_bytes(b'preserve')
    view, info = skin/'viewhandler.zip', skin/'info.txt'
    lib = target/'carlife_probe.so'

    def run(action, ok):
        saved = [p.read_bytes() for p in (view, info, si)]
        r = subprocess.run(['/bin/bash', '-c',
                            'mount(){ :; }; sync(){ :; }; . "$MOD_PATH/'+action+'.sh"'],
                           cwd=root, capture_output=True, timeout=8,
                           env=dict(PATH='/bin:/usr/bin', MOD_PATH=str(mod), MEDIA_PATH=str(media),
                                    RELEASE_VERSION='MH2p_CN_VWG36_P2876'))
        assert r.returncode == (0 if ok else 1), (r.stdout, r.stderr)
        assert saved[:2] == [view.read_bytes(), info.read_bytes()]
        assert (target/'other').read_bytes() == b'preserve'
        assert json.loads(si.read_text())['carplay'] == {'envs':['KEEP=1']}
        if not ok:
            assert saved[2] == si.read_bytes() and not lib.exists() and not (target/'keep_view').exists()

    hud.write_bytes(b'jar')
    for v, i, s in [(VIEW.replace('98ef', '98ee'), INFO, PHONE),
                    (VIEW.replace('x=0', 'x=1'), INFO, PHONE),
                    (VIEW+VIEW, INFO, PHONE), (VIEW, INFO+WIDTH, PHONE),
                    (VIEW, INFO.replace('760', '748'), PHONE),
                    (VIEW, INFO, PHONE.replace('X=2', 'LD_PRELOAD=foreign'))]:
        view.write_text(v)
        info.write_bytes(i.encode())
        si.write_text(s)
        run('install', False)
    si.write_text(PHONE)
    hud.unlink()
    run('install', False)
    (pending/'Update'/hud.name).write_bytes(b'jar')
    (pending/'uninstall.txt').touch()
    run('install', False)
    (pending/'uninstall.txt').unlink()
    res = target/'res.conf'
    res.write_bytes(b'foreign')
    run('install', False)
    res.unlink()
    for _ in range(2):
        run('install', True)
        assert lib.read_bytes() == b'new' and (target/'keep_view').is_file() and not res.exists()
        assert json.loads(si.read_text())['carlife']['envs'] == [
            'LD_PRELOAD=/mnt/app/eso/bin/apps/carlife_mod/carlife_probe.so', 'X=2']
        hud.write_bytes(b'jar')
        (pending/'Update'/hud.name).unlink(missing_ok=True)
    assert next((mod/'backup').glob('*.json')).read_text() == PHONE
    res.write_bytes(b'other')
    for _ in range(2):
        run('uninstall', True)
        assert not lib.exists() and not (target/'keep_view').exists()
        assert json.loads(si.read_text()) == json.loads(PHONE) and res.read_bytes() == b'other'


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as path:
        test(Path(path))
        exe = Path(path)/'test_carlife'
        src = Path(__file__).resolve().with_suffix('.c')
        subprocess.run([os.environ.get('CC', 'cc'), '-O1', '-fsanitize=address,undefined',
                        str(src), '-lpthread', '-ldl', '-o', str(exe)], check=True)
        subprocess.run([str(exe)], cwd=path, check=True, timeout=10)
    print('CarLife #49 simulated view: 9 rejection cases, install/reinstall and uninstall/retry passed')
