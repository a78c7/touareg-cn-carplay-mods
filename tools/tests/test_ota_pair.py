"""Host-only signed base/plus upgrade, compatibility and rollback exercise."""
from pathlib import Path
import hashlib, io, os, shutil, subprocess, tarfile, tempfile

ROOT = Path(__file__).resolve().parents[2]
DST = {
    'cl_render': 'eso/bin/apps/cluster/cl_render',
    'clusterd': 'eso/bin/apps/cluster/clusterd',
    'cl_probe.so': 'eso/bin/apps/cluster/cl_probe.so',
    'touareg_netd': 'eso/bin/apps/wifi_dev/touareg_netd',
    'VWClusterNav_v6.jar': 'eso/hmi/lsd/jars/VWClusterNav_v6.jar',
    'VWPopupFilter.jar': 'eso/hmi/lsd/jars/VWPopupFilter.jar',
    'VWVoiceClimate.jar': 'eso/hmi/lsd/jars/VWVoiceClimate.jar',
    'vw_homekit': 'eso/bin/vw_homekit',
}
BASE = list(DST)[:6]
PLUS = list(DST)
REG = b'Bundle.Startup.Lateload = 97,98,99\nBundle.Name.99 = VWVoiceClimate\nBundle.Activator.99 = vwvc.Activator\n'


def run():
    ssl = next((p for p in ('/opt/homebrew/bin/openssl', '/usr/local/bin/openssl', shutil.which('openssl'))
                if p and Path(p).is_file() and
                subprocess.check_output([p, 'version']).startswith(b'OpenSSL ')), None)
    if not ssl:
        raise RuntimeError('OpenSSL 3+ is needed for signed package tests')
    with tempfile.TemporaryDirectory() as temp:
        d = Path(temp)
        app = d / 'app'
        def call(*args):
            return subprocess.check_output(args, cwd=d)
        call(os.getenv('CC', 'cc'), '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-fsanitize=address,undefined',
             '-I'+str(ROOT), '-I'+str(ROOT/'src/common'), '-I'+str(ROOT/'src/touareg_netd'),
             ROOT/'tools/tests/test_ota_pair.c', '-lpthread', '-o', 'test')
        call(ssl, 'genpkey', '-algorithm', 'ED25519', '-out', 'key')
        pub = call(ssl, 'pkey', '-in', 'key', '-pubout', '-outform', 'DER')
        (d/'public.bin').write_bytes(pub[-32:])
        def fixture(names, version='v99.0-beta10', tamper=False):
            items = {k: b'NEW '+k.encode() for k in names}
            items['version.txt'] = (version+'\n').encode()
            manifest = ''.join(f'{hashlib.sha256(v).hexdigest()}  {k}\n' for k,v in items.items()).encode()
            (d/'manifest').write_bytes(manifest)
            sig = call(ssl, 'pkeyutl', '-sign', '-inkey', 'key', '-rawin', '-in', 'manifest')
            items['manifest.sha256'] = manifest
            items['manifest.sha256.sig'] = sig.hex().encode()+b'\n'
            if tamper:
                items['vw_homekit'] += b'?'
            with tarfile.open(d/'pkg.tar', 'w', format=tarfile.USTAR_FORMAT) as tf:
                for k,v in items.items():
                    info=tarfile.TarInfo(k)
                    info.size=len(v)
                    tf.addfile(info, io.BytesIO(v))
        def put(path,data):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        def snapshot():
            return {str(f.relative_to(app)): f.read_bytes() for f in app.rglob('*') if f.is_file()}
        def check(case,kind='plus',version='v99.0-beta10'):
            before=snapshot()
            call('./test',version,kind,case)
            if case in ('reject','tamper'):
                assert before==snapshot()
        paths={k: app/v for k,v in DST.items()}
        registry=app/'eso/hmi/lsd/config/bundles.properties'
        current=app/'eso/bin/apps/wifi_dev/ota_version'
        put(current,b'v99.0-beta2')
        put(paths['touareg_netd'],b'old')
        put(current.parent/'web.pin',b'unchanged')
        put(d/'persist/state.dat',b'pairing')
        original=snapshot()
        fixture(PLUS)
        check('reject')                 # uninstalled
        put(paths['VWVoiceClimate.jar'],b'old')
        check('reject')                 # partial
        put(paths['vw_homekit'],b'old')
        put(registry,REG.replace(b'vwvc.Activator',b'other.Activator'))
        check('reject')                 # third-party registration
        put(registry,REG)
        check('reject','base')
        check('reject',version='v99.0-beta11')
        check('reject',version='v99.0-beta1')
        fixture(PLUS,tamper=True)
        check('tamper')
        fixture(PLUS[:-1])
        check('reject')
        fixture(BASE)
        check('apply','base')
        assert current.read_text()=='v99.0-beta10'
        assert paths['vw_homekit'].read_bytes()==b'old'
        assert not paths['cl_render'].exists()
        fixture(BASE)
        check('reject','base')          # identical version
        fixture(PLUS)
        check('apply')                  # same-version voice supplement
        for k in PLUS[-2:]:
            assert paths[k].read_bytes()==b'NEW '+k.encode()
        fixture(PLUS)
        check('rollback')
        for k in PLUS[-2:]:
            assert paths[k].read_bytes()==b'old'
        assert (d/'persist/state.dat').read_bytes()==b'pairing'
        assert (current.parent/'web.pin').read_bytes()==b'unchanged'
        assert registry.read_bytes()==REG
        for name in BASE[:-2]:
            if DST[name] not in original:
                assert not paths[name].exists()
        print('Signed OTA pairs: version binding, missing/partial/foreign, tamper, base, supplement, rollback passed')


if __name__ == '__main__':
    run()
