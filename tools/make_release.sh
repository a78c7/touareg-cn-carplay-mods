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
V=${1:?usage: make_release.sh <version> [--unsigned-dev]}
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

quick_guide = f"""途锐 MH2p CarPlay 改装包 {v} — 必看说明与免费开源声明
================================================================

【严禁商用与倒卖（PolyForm Noncommercial 1.0.0 + 附加条款）】
本项目为车主社区免费开源技术研究项目，仅供个人非商业学习与使用。
- 严禁出售本压缩包、程序本体、付费代刷，或将其捆绑在任何付费商品/会员群中。
- 如果您是花钱买到本压缩包或付费代刷的，请立即申请退款并举报倒卖者！
官方免费仓库与完整源码：https://github.com/a78c7/touareg-cn-carplay-mods

【适用车型与排除清单（刷机前必看）】
- 仅适用：第三代大众途锐（CR7）改款前 15 英寸 Discover Premium（MH2p，配备 12 英寸全液晶数字驾驶舱；中规约 2019–2023 款、欧版 2018–2023.05；其中中规固件 MH2p_CN_VWG36_P2878 经端到端全功能实测）。
- 免升系统直刷与防野包提醒：国行 15 寸原车不管是什么 P 版本，都不用先升系统，直接插 U 盘就能刷全套功能（全屏 CarPlay 已支持 P2878 精确表及其他国行 15 寸 P 版自动指纹适配，若不匹配仍会自动安全跳过、不影响其他功能）。千万别去网上或闲鱼找来路不明的 2878 系统包自己刷车机，有黑砖及商业暗桩漏电风险（确需升系统只建议去 4S 店正规升级）。
- 不适用：9.2 英寸 Discover Pro + 模拟机械仪表（中规领航版）、欧版 MY2024+ 改款 MIB3（Discover Pro Max）、中规 2025–2026 改款 15.05 英寸 Asterix 车机、第二代途锐（7P）。
- 部分功能受实车硬件制约：HUD 导航投射需原车配备 HUD；俯仰/侧倾角仅在配备空气悬架且总线上报时有数据（中规 eHybrid 无此上报）；油箱容积因版本而异（中规燃油 90 L / 中规 eHybrid 76 L / 欧规标配 75 L），请在配置器中按实车设置。

【4 步首次 U 盘安装（注意：第 3 步必做！）】
1. 准备 32GB 以内 U 盘，格式化为 FAT32（Mac：磁盘工具 -> 抹掉 -> MS-DOS (FAT)）。
2. 把本压缩包内的全部文件和文件夹直接解压到 U 盘根目录（确保 Data、Meta、Mods 在第一层）。
3. 【必做】双击 U 盘根目录的「改装设置（Windows）.exe」或「改装设置（Mac）.command」：
   - 所有模块默认在「未选模块」中未开启！请先在网页里勾选要安装/卸载的功能（可直接点快捷选装），再点「保存到 U 盘」。
   - 不运行「改装设置」直接插车会空刷，不会安装任何模块。
4. 点击界面里的「一键安全弹出 U 盘并退出」（或手动安全弹出 U 盘）后再拔出 -> 发动车辆 -> 插入前排数据 USB 口（中控台下方储物格或扶手箱内均可；后排接口仅供电不支持数据，切勿使用 USB 集线器或延长线），等待自动刷机重启几次（期间切勿操作车机），提示移除介质后拔出即可。

【自定义仪表皮肤（默认关闭 · 可选，无需连 8080）】
- 普通车主最省心流程：在「改装设置」的「仪表盘与皮肤」页勾选皮肤引擎 -> 下载空白模板 my_theme.js（或参考 v23皮肤模板/apple_music_demo.js 音乐封面范例）发给 AI 写皮肤 -> 打开浏览器参考沙盒（v23皮肤模板/preview.html）校验安全区与数据结构（车机实车默认稳锁 30fps，最终观感以上车实测为准）-> 导入 my_theme.js -> 点底部「保存到 U 盘」并点「一键安全弹出 U 盘」，上车插 U 盘一次写入即生效。
- 方向盘 OK 键手势（已内置极简二态，不再需要独立切图模块）：默认「智能切换」——装有自定义皮肤时双击 OK（480 ms 判窗）切下一套皮肤、三击 OK 切原车地图 [33]，未装自定义皮肤时 0 延迟双击 OK 切原车地图；如需禁用 OK 切原车，可在「改装设置」或 8080 控制台开启「专注切皮肤模式」（switch_off，0 延迟双击 OK 切皮肤）。
- 进阶玩家直接把 U 盘交给本地 AI（Claude Code / Cursor / Codex / Antigravity 等）文字部署时：U 盘根目录已内置 AGENTS.md / CLAUDE.md 规范，且「改装设置」内置无界面命令行模式（--preset driver / --deploy-theme / --ok-mode / --verify / --eject），AI 可自动校验皮肤、补齐依赖、清理隐藏文件并安全弹出；切勿写完未弹出直接热拔 U 盘。
- 本压缩包「v23皮肤模板/」目录附带了独立离线版参考沙盒 preview.html、my_theme.js、apple_music_demo.js、THEME_API_SPEC.md 与 CLUSTER_LAYOUT_SPEC.md，方便分享与本地查阅。
- 车机内置三层自动保险丝（坏皮肤当帧 0 黑屏退回内置默认经典 / 渲染异常秒退回经典通道 / 3 次崩溃退回原车地图 [33]），无需依赖 8080 救砖。

【手机无线控制台（CarPlay 零干扰）与离线无线升级 OTA】
- 日常使用：连着无线 CarPlay（无需开手机热点、零扫频干扰），手机浏览器直接访问 http://10.174.189.1:8080 即可调信息框、切皮肤与离线无线升级（有线 CarPlay / CarLife 或连手机热点场景可访问 http://touareg.local:8080）；需要电脑 SSH 调试时再在网页里点「临时开启热点 / SSH（30 分钟）」。
- 若车机为 v22.01 及更早版本：首次升级到 {v} 请使用本 U 盘包覆盖刷入一次（原有 web.pin 与 cl.conf 自动保留）。
- 已装 v22.1 及以后版本的车机：后续升级直接下载 Release 中的 touareg-ota-<版本>.tar，在 8080 网页 -> 开关运维 -> 离线无线升级（先在内存校验官方 Ed25519 签名与逐文件 SHA-256，通过后再写入车机并支持单批原子回滚）。

【非官方关联、商标与许可证声明】
- 本项目为独立车主社区开源研究项目，与大众汽车集团（Volkswagen AG）、苹果公司（Apple Inc.）、谷歌公司（Google LLC）及百度公司（Baidu, Inc.）无任何关联、背书或赞助关系。
- Volkswagen、Touareg、4MOTION 为 Volkswagen AG 的注册商标；CarPlay is a trademark of Apple Inc., registered in the U.S. and other countries and regions.；Android Auto 为 Google LLC 商标；百度地图与百度 CarLife 为百度公司商标。
- 本包内附 LICENSE、LICENSE.ADDITIONAL-TERMS.md 与 LICENSES/ 目录；详细适用边界与免责声明见仓库 README.md。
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

with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
    for d, _, fs in os.walk('USB'):
        for f in sorted(fs):
            if f.startswith('._') or f == '.DS_Store':
                continue
            p = os.path.join(d, f)
            arc = os.path.relpath(p, 'USB')
            add_file(z, p, arc)
    for lic in ('LICENSE', 'LICENSE.ADDITIONAL-TERMS.md'):
        if os.path.isfile(lic):
            add_file(z, lic, lic, 0o644)
    if os.path.isdir('LICENSES'):
        for f in sorted(os.listdir('LICENSES')):
            p = os.path.join('LICENSES', f)
            if os.path.isfile(p) and not f.startswith('.'):
                add_file(z, p, os.path.join('LICENSES', f), 0o644)
    for src_p, arc_p in (
        ('tools/preview/index.html', 'v23皮肤模板/preview.html'),
        ('tools/preview/my_theme.js', 'v23皮肤模板/my_theme.js'),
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
