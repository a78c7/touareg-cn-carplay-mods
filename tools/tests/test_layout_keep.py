"""Reflashing the cluster module: run the real USB install.sh in a private tree and check which layout survives."""
from pathlib import Path
import os
import re
import subprocess
import tempfile

USB = Path(__file__).resolve().parents[2] / 'USB'
SRC = USB / '未选模块/VW_HUD_3_CarPlayCluster/Update'
SHIPPED = (SRC / 'dash.conf').read_text()
CAR = SHIPPED.replace('items=', 'items=speed,', 1).replace('trip_base=0', 'trip_base=1234')
BUNDLES = 'Bundle.Name.97=VWClusterNav\nBundle.Activator.97=vwcn.Activator\nBundle.Startup.Lateload=1,97\n'


def flash(root, car, usb, marker):
    media, app = root / 'usb', root / 'mnt/app/eso'
    mod = media / 'Mods/VW_HUD_3_CarPlayCluster/Update'
    dst = app / 'bin/apps/cluster'
    si = root / 'mnt/system/etc/eso/production/smartphone_integrator.json'
    for d in (mod, dst, si.parent, app / 'hmi/lsd/jars', app / 'hmi/lsd/config', root / 'tmp'):
        d.mkdir(parents=True)
    for src, to in ((SRC / 'install.sh', mod), (USB / 'smartphone_env.awk', media)):
        (to / src.name).write_text(
            re.sub(r'(?<![\w.])/(mnt|tmp)\b', lambda m: str(root) + m.group(), src.read_text()))
    for f in ('cl_probe.so', 'cl_render', 'clusterd', 'cl.conf', 'cl.sh'):
        (mod / f).write_text('new ' + f)
    (mod / 'dash.conf').write_text(usb)
    if marker is not None:
        (mod / 'dash_keep.conf').write_text(marker)
    (dst / 'dio_cluster.so').write_text('x')
    (app / 'hmi/lsd/jars/VWClusterNav_v6.jar').write_text('x')
    (app / 'hmi/lsd/config/bundles.properties').write_text(BUNDLES)
    si.write_text('{\n "carplay":{"envs":["LD_PRELOAD=%s/dio_cluster.so", "DIO_CLUSTER_LOG=1"]}\n}\n' % dst)
    if car is not None:
        (dst / 'dash.conf').write_text(car)
    r = subprocess.run(['/bin/bash', '-c', 'mount(){ :; }; sync(){ :; }; . "$MOD_PATH/install.sh"'],
                       cwd=root, capture_output=True, text=True, timeout=20,
                       env=dict(PATH=os.environ['PATH'], MOD_PATH=str(mod), MEDIA_PATH=str(media),
                                RELEASE_VERSION='MH2p_CN_VWG36_P2876'))
    assert r.returncode == 0 and r.stdout.rstrip().endswith('done'), (r.stdout[-1500:], r.stderr[-1500:])
    assert (dst / 'cl_render').read_text() == 'new cl_render'
    assert not (dst / '.usb_install_pending').exists() and not list(dst.glob('*.cluster-new'))
    return (dst / 'dash.conf').read_text()


assert (SRC / 'dash_keep.conf').read_bytes() == (SRC / 'dash.conf').read_bytes(), \
    'dash_keep.conf must stay identical to dash.conf in the shipped package'
USB_NEW = SHIPPED.replace('alpha=', 'alpha=1', 1)
CASES = [
    ('keep requested, car has a layout', CAR, SHIPPED, SHIPPED, CAR),
    ('first install', None, SHIPPED, SHIPPED, SHIPPED),
    ('overwrite requested, odometer base kept', CAR, SHIPPED, None, SHIPPED.replace('trip_base=0', 'trip_base=1234')),
    ('dash.conf edited by hand after saving', CAR, USB_NEW, SHIPPED, USB_NEW.replace('trip_base=0', 'trip_base=1234')),
    ('car file empty', '', SHIPPED, SHIPPED, SHIPPED),
    ('car file without items', 'show=1\n', SHIPPED, SHIPPED, SHIPPED),
]
for name, car, usb, marker, want in CASES:
    with tempfile.TemporaryDirectory() as t:
        got = flash(Path(t), car, usb, marker)
        assert got == want, name
print('Cluster layout on reflash: %d cases passed' % len(CASES))
