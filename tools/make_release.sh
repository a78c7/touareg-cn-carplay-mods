#!/bin/sh
# Pack the USB folder + license notices into a release zip, an Ed25519-signed offline OTA .tar,
# and SHA256SUMS.txt.
#
# usage:
#   OTA_SIGNING_KEY_FILE=~/.config/touareg-ota-signing/ota_signing_key.pem sh tools/make_release.sh v23.4
#   OTA_SIGNING_KEY_PEM="..." sh tools/make_release.sh v23.4
#   sh tools/make_release.sh v23.4 --unsigned-dev   (local dev testing only; rejected on head unit unless allow_unsigned_ota exists)
#
# outputs:
#   -> touareg-cn-carplay-mods-<version>.zip
#   -> touareg-ota-<version>.tar
#   -> SHA256SUMS.txt
set -e
cd "$(dirname "$0")/.."
V=${1:-$(tr -d '\r\n' < tools/VERSION)}
MODE=${2:-}
python3 - "$V" "$MODE" <<'PY'
import hashlib, io, os, re, shutil, subprocess, sys, tarfile, tempfile, zipfile

v = sys.argv[1]
mode = sys.argv[2]
allow_unsigned = (mode == '--unsigned-dev')
if mode and not allow_unsigned:
    sys.exit(f'unknown flag: {mode} (only --unsigned-dev is supported)')

out = f'touareg-cn-carplay-mods-{v}.zip'
ota_out = f'touareg-ota-{v}.tar'
sums_out = 'SHA256SUMS.txt'

# Ensure configurator binaries built from source (excluded from git) are present before zipping
req_bins = [
    'USB/改装设置（Mac）.command',
    'USB/改装设置（Windows）.exe',
]
missing_bins = [p for p in req_bins if not os.path.isfile(p)]
if missing_bins:
    sys.exit(
        'ERROR: missing configurator binaries: ' + ', '.join(missing_bins) +
        f'\nRun `sh tools/configurator/build.sh {v}` first.'
    )

def find_openssl3():
    cands = [
        '/opt/homebrew/bin/openssl',
        '/usr/local/bin/openssl',
        shutil.which('openssl') or '',
    ]
    for c in cands:
        if not c or not os.path.isfile(c):
            continue
        try:
            ver = subprocess.check_output([c, 'version'], text=True, stderr=subprocess.STDOUT)
            if ver.startswith('OpenSSL 3.') or ver.startswith('OpenSSL 1.1.1'):
                return c
        except Exception:
            pass
    return None

def load_official_pubkey_hex():
    txt = open('src/touareg_netd/ota_pubkey.h', encoding='utf-8').read()
    m = re.search(r'OTA_OFFICIAL_PUBKEY\[32\]\s*=\s*\{(.*?)\};', txt, re.S)
    if not m:
        sys.exit('ERROR: failed to parse OTA_OFFICIAL_PUBKEY from src/touareg_netd/ota_pubkey.h')
    bs = [int(x, 16) for x in re.findall(r'0x([0-9a-fA-F]{2})', m.group(1))]
    if len(bs) != 32:
        sys.exit(f'ERROR: expected 32 bytes in OTA_OFFICIAL_PUBKEY, got {len(bs)}')
    return bytes(bs)

def sign_manifest_ed25519(man_bytes: bytes) -> bytes:
    key_file = os.environ.get('OTA_SIGNING_KEY_FILE', '').strip()
    key_pem = os.environ.get('OTA_SIGNING_KEY_PEM', '').strip()
    if not key_file and not key_pem:
        sys.exit(
            'ERROR: OTA signing key required for release builds.\n'
            'Set OTA_SIGNING_KEY_FILE=/path/to/ota_signing_key.pem or OTA_SIGNING_KEY_PEM (GitHub Secret: OTA_SIGNING_KEY),\n'
            'or pass --unsigned-dev for local unsigned developer packages.'
        )
    ossl = find_openssl3()
    if not ossl:
        sys.exit('ERROR: OpenSSL 3.x (or 1.1.1+) with Ed25519 support is required to sign OTA packages.')

    with tempfile.TemporaryDirectory() as td:
        if key_file:
            if not os.path.isfile(key_file):
                sys.exit(f'ERROR: OTA_SIGNING_KEY_FILE does not exist: {key_file}')
            kp = key_file
        else:
            kp = os.path.join(td, 'key.pem')
            fd = os.open(kp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
            with os.fdopen(fd, 'w', encoding='utf-8') as f:
                f.write(key_pem if key_pem.endswith('\n') else key_pem + '\n')

        # Verify signing key matches embedded OTA_OFFICIAL_PUBKEY to prevent mismatched release keys
        pub_der = subprocess.check_output([ossl, 'pkey', '-in', kp, '-pubout', '-outform', 'DER'])
        spki_prefix = bytes.fromhex('302a300506032b6570032100')
        if len(pub_der) != 44 or not pub_der.startswith(spki_prefix):
            sys.exit('ERROR: OTA signing key is not a valid Ed25519 private key')
        pub_raw = pub_der[12:]
        expected_pub = load_official_pubkey_hex()
        if pub_raw != expected_pub:
            sys.exit(
                'ERROR: OTA signing key public half does NOT match src/touareg_netd/ota_pubkey.h!\n'
                f'  key pubkey:      {pub_raw.hex()}\n'
                f'  expected pubkey: {expected_pub.hex()}'
            )

        man_path = os.path.join(td, 'manifest.sha256')
        sig_path = os.path.join(td, 'manifest.sha256.sig')
        with open(man_path, 'wb') as f:
            f.write(man_bytes)
        subprocess.check_call([ossl, 'pkeyutl', '-sign', '-inkey', kp, '-rawin', '-in', man_path, '-out', sig_path])
        sig_raw = open(sig_path, 'rb').read()
        if len(sig_raw) != 64:
            sys.exit(f'ERROR: unexpected Ed25519 signature length: {len(sig_raw)}')
        return (sig_raw.hex() + '\n').encode('ascii')

quick_guide = f"""途锐 CarPlay 仪表改装包 {v} — 必看说明与免费声明
================================================================

【免费开源 · 严禁倒卖】
本项目完全免费开源，仅限个人非商业使用，严禁出售压缩包或付费代刷。
如果您是花钱买到的，请立即申请退款。
官方免费仓库：https://github.com/a78c7/touareg-cn-carplay-mods

【能不能装】
- 能装：2019–2023 款中规改款前途锐（15 寸中控大屏 + 12 寸全液晶仪表）。
  原车任何 P 版系统免升级直刷，切勿网购刷入来路不明的 2878 整机系统包。
- 不能装：9.2 寸小屏机械表盘领航版、2025–2026 款改款新途锐、欧版 2024+ 改款、老二代途锐（7P）。
- 投屏门槛：高德上仪表需 iPhone 12 及以上 + iOS 17.4+（苹果地图 iOS 15.4+ 即可）；
  请拔掉第三方无线 CarPlay 转换盒，直接用本包原车无线或插数据线。

【4 步安装（第 3 步必做！）】
1. 准备 32 GB 以内、FAT32 格式 U 盘（Mac：磁盘工具 -> 抹掉 -> MS-DOS (FAT)）。
2. 把压缩包内的全部文件和文件夹直接解压到 U 盘第一层（Data、Meta、Mods 直接在根目录）。
3. 【必做】双击 U 盘里的「改装设置（Windows）.exe」或「改装设置（Mac）.command」：
   - 所有模块默认关闭，不运行直接插车不会安装任何功能。
   - 点右上角「一键选『驾驶推荐全套』」，设好 6～16 位管理口令，点「保存到 U 盘」。
   - 若系统提示未签名：Windows 点「更多信息 -> 仍要运行」；Mac 在「隐私与安全性」点「仍要打开」。
4. 安全弹出 U 盘 -> 发动车辆 -> 插进前排数据 USB 口（扶手箱或中控台下方；勿插后排充电口或集线器）。
   等约 10 秒车机自动重启刷机（首次刷「全屏 CarPlay」时，黑底白字 DO NOT PAY FOR THIS SOFTWARE 页面会静止停留 1～3 分钟，属正常读写校验，切勿拔盘或熄火），提示移除介质后拔出即完成。

【上车第一眼 & 日常使用】
- 仪表大地图：方向盘右键切到仪表「导航」页即可显示大地图与数据框；如需隐藏两侧半透明圆表盘，在 15 寸中控车机「设置 -> 组合仪表」中关闭。
- 手机无线调表与升级：连无线 CarPlay 直接打开 http://10.174.189.1:8080（免开热点），
  后续升级直接下载 Release 中的 touareg-ota-版本.tar 在网页里离线升级即可（无需再插 U 盘）。
- 一键卸载还原：打开「改装设置」把要移除的功能点为「卸载」，保存后插车刷一次即可。
- 进阶玩法：自定义仪表皮肤范例与预览沙盒见 U 盘内「v23皮肤模板/」目录（默认关闭，按需导入）；
  AI 助手自动部署规范见 U 盘内 AGENTS.md。

【非官方与许可声明】
本项目与大众汽车（Volkswagen AG）、Apple、Google、高德、百度无官方关联，刷机风险自负。
完整协议见包内 LICENSE、LICENSE.ADDITIONAL-TERMS.md 与 LICENSES/ 目录。
"""

def add_bytes(z, arc, data, mode=0o644):
    zi = zipfile.ZipInfo(arc)
    zi.compress_type = zipfile.ZIP_DEFLATED
    zi.flag_bits |= 0x800  # UTF-8 file names
    zi.external_attr = (0o100000 | mode) << 16
    z.writestr(zi, data)

def add_file(z, path, arc, mode=None):
    zi = zipfile.ZipInfo.from_file(path, arc)
    zi.compress_type = zipfile.ZIP_DEFLATED
    zi.flag_bits |= 0x800
    if mode is None:
        base = os.path.basename(path)
        is_exec = base.endswith(('.command', '.exe', '.sh')) or os.access(path, os.X_OK)
        mode = 0o755 if is_exec else 0o644
    zi.external_attr = (0o100000 | mode) << 16
    with open(path, 'rb') as fh:
        z.writestr(zi, fh.read())

# Guard against accidentally packing local test/private state from a dirty USB/ tree
FORBIDDEN_USB_FILES = {
    'wpa.conf', 'web.pin', 'authorized_keys', 'uninstall.txt',
    'ssh_host_ed25519_key', 'ssh_host_ed25519_key.pub', 'touareg_ed25519', 'touareg_ed25519.pub',
}
dirty_hits = []
for d, dirs, fs in os.walk('USB'):
    rel_d = os.path.relpath(d, 'USB').replace('\\', '/')
    for dn in list(dirs):
        if dn.lower() == 'backup':
            dirty_hits.append(os.path.join(rel_d, dn))
    for f in fs:
        if f.startswith('._') or f == '.DS_Store':
            continue
        rel_f = os.path.normpath(os.path.join(rel_d, f)).replace('\\', '/')
        if f in FORBIDDEN_USB_FILES or f.endswith('.log'):
            dirty_hits.append(rel_f)
        elif rel_f.startswith('Mods/') and rel_f != 'Mods/README.md':
            dirty_hits.append(rel_f)
if dirty_hits:
    sys.exit('ERROR: refusing to pack dirty/private files inside USB/:\n  - ' + '\n  - '.join(sorted(dirty_hits)))

with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
    for d, _, fs in os.walk('USB'):
        for f in sorted(fs):
            if f.startswith('._') or f == '.DS_Store':
                continue
            p = os.path.join(d, f)
            arc = os.path.relpath(p, 'USB')
            add_file(z, p, arc)
    for src_lic, arc_lic in (
        ('LICENSE', 'LICENSE'),
        ('docs/licenses/LICENSE.ADDITIONAL-TERMS.md', 'LICENSE.ADDITIONAL-TERMS.md'),
    ):
        if os.path.isfile(src_lic):
            add_file(z, src_lic, arc_lic, 0o644)
    if os.path.isdir('docs/licenses'):
        for f in sorted(os.listdir('docs/licenses')):
            if f.startswith('.') or f == 'LICENSE.ADDITIONAL-TERMS.md':
                continue
            p = os.path.join('docs/licenses', f)
            if os.path.isfile(p):
                add_file(z, p, os.path.join('LICENSES', f), 0o644)
    for src_p, arc_p in (
        ('tools/preview/index.html', 'v23皮肤模板/preview.html'),
        ('tools/preview/my_theme.js', 'v23皮肤模板/my_theme.js'),
        ('tools/preview/vinyl_music_theme.js', 'v23皮肤模板/vinyl_music_theme.js'),
        ('tools/preview/apple_music_demo.js', 'v23皮肤模板/apple_music_demo.js'),
        ('tools/preview/THEME_API_SPEC.md', 'v23皮肤模板/THEME_API_SPEC.md'),
        ('docs/reference/CLUSTER_LAYOUT_SPEC.md', 'v23皮肤模板/CLUSTER_LAYOUT_SPEC.md'),
    ):
        if os.path.isfile(src_p):
            add_file(z, src_p, arc_p, 0o644)
    add_bytes(z, '必看-使用说明与免费声明.txt', quick_guide.encode('utf-8'), 0o644)

# Build allowlisted POSIX ustar offline OTA .tar (matches src/touareg_netd/ota_util.h)
def find_mod_file(mod, rel):
    for base in ('USB/未选模块', 'USB/Mods'):
        p = os.path.join(base, mod, rel)
        if os.path.isfile(p):
            return p
    raise FileNotFoundError(f'OTA component missing: {mod}/{rel}')

ota_specs = [
    ('cl_render',           find_mod_file('VW_HUD_3_CarPlayCluster', 'Update/cl_render'), 0o755),
    ('clusterd',            find_mod_file('VW_HUD_3_CarPlayCluster', 'Update/clusterd'), 0o755),
    ('cl_probe.so',         find_mod_file('VW_HUD_3_CarPlayCluster', 'Update/cl_probe.so'), 0o755),
    ('touareg_netd',        find_mod_file('VW_WiFi_Dev', 'Update/touareg_netd'), 0o755),
    ('VWClusterNav_v6.jar', find_mod_file('VW_HUD_2_ClusterNav', 'Update/VWClusterNav_v6.jar'), 0o644),
    ('VWPopupFilter.jar',   find_mod_file('VW_NoBtAuthPopup', 'Update/VWPopupFilter.jar'), 0o644),
]

ver_bytes = (v + '\n').encode('utf-8')
manifest_lines = []
with tarfile.open(ota_out, 'w', format=tarfile.USTAR_FORMAT) as tf:
    for arcname, srcpath, fmode in ota_specs:
        with open(srcpath, 'rb') as fh:
            data = fh.read()
        h = hashlib.sha256(data).hexdigest()
        manifest_lines.append(f'{h}  {arcname}\n')
        ti = tarfile.TarInfo(name=arcname)
        ti.size = len(data)
        ti.mode = fmode
        ti.uid = 0; ti.gid = 0; ti.uname = 'root'; ti.gname = 'root'
        ti.mtime = 1700000000
        tf.addfile(ti, io.BytesIO(data))

    ver_hash = hashlib.sha256(ver_bytes).hexdigest()
    manifest_lines.append(f'{ver_hash}  version.txt\n')
    ti_v = tarfile.TarInfo(name='version.txt')
    ti_v.size = len(ver_bytes); ti_v.mode = 0o644
    ti_v.uid = 0; ti_v.gid = 0; ti_v.uname = 'root'; ti_v.gname = 'root'; ti_v.mtime = 1700000000
    tf.addfile(ti_v, io.BytesIO(ver_bytes))

    man_bytes = ''.join(manifest_lines).encode('utf-8')
    ti_m = tarfile.TarInfo(name='manifest.sha256')
    ti_m.size = len(man_bytes); ti_m.mode = 0o644
    ti_m.uid = 0; ti_m.gid = 0; ti_m.uname = 'root'; ti_m.gname = 'root'; ti_m.mtime = 1700000000
    tf.addfile(ti_m, io.BytesIO(man_bytes))

    if not allow_unsigned:
        sig_bytes = sign_manifest_ed25519(man_bytes)
        ti_s = tarfile.TarInfo(name='manifest.sha256.sig')
        ti_s.size = len(sig_bytes); ti_s.mode = 0o644
        ti_s.uid = 0; ti_s.gid = 0; ti_s.uname = 'root'; ti_s.gname = 'root'; ti_s.mtime = 1700000000
        tf.addfile(ti_s, io.BytesIO(sig_bytes))

# Generate SHA256SUMS.txt for published Release artifacts
with open(sums_out, 'w', encoding='utf-8') as sf:
    for artifact in (out, ota_out):
        digest = hashlib.sha256(open(artifact, 'rb').read()).hexdigest()
        sf.write(f'{digest}  {artifact}\n')

print(out, os.path.getsize(out))
print(ota_out, os.path.getsize(ota_out), '(Ed25519 signed)' if not allow_unsigned else '(UNSIGNED DEV)')
print(sums_out, os.path.getsize(sums_out))
PY
