#!/bin/sh
# Pack the USB folder + license notices into a release zip, an Ed25519-signed offline OTA .tar,
# and SHA256SUMS.txt.
#
# usage:
#   OTA_SIGNING_KEY_FILE=~/.config/touareg-ota-signing/ota_signing_key.pem sh tools/make_release.sh v23.4
#   OTA_SIGNING_KEY_PEM="..." sh tools/make_release.sh v23.4
#   sh tools/make_release.sh v23.4 --unsigned-dev   (local dev testing only; never accepted by the protocol 2 mobile upload endpoint)
#
# outputs:
#   -> touareg-cn-carplay-mods-<version>.zip
#   -> touareg-ota-<version>.tar
#   -> touareg-ota-plus-<version>.tar (protocol 2, includes the paired voice programs)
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

quick_guide = f"""途锐 MH2p 开源全车增强套件 {v} — 必看说明与免费声明
================================================================

【免费开源 · 严禁倒卖】
本项目完全免费开源，仅限个人非商业使用，严禁出售压缩包或付费代刷。
如果您是花钱买到的，请立即申请退款。
官方免费仓库：https://github.com/a78c7/touareg-cn-carplay-mods

【求助前请保护隐私】
先提供年款、系统号、套件版本、连接方式、出现时间和操作过程。车机已装新版中控时，从「设置」首行下载诊断包。
分享前逐项检查，遮去道路、地点、设备名称和个人信息。请勿把私钥、密码、原始日志、整包或备份发给任何人或 AI。

【四大核心能力一览】
1. 大屏与仪表：15 寸全屏 CarPlay / 无线 CarPlay / 导航上风挡 HUD / 12 寸仪表大地图与 52 项真车数据，
   内置纯黑原厂风格全屏越野仪表（方向盘上下键直接切皮肤、双击 OK 秒切原车地图），支持原车地图透明叠加左右信息框，
   可选装 Ultra 双主题大字皮肤（≥24px 高对比度）与 旋转黑胶音乐皮肤（包内「v23皮肤模板/」）。
2. Siri / 苹果「家庭」35 配件控车与忘关提醒（可选装，独占 99 槽位）：
   三区空调与独立 A/C 制冷/座椅加热通风按摩/方向盘加热/30 色氛围灯/驾驶模式/空气悬挂/启停/HUD/车内温度与油量，
   叠加车窗/天窗/车门/后备箱纯只读忘关检测与 3 条免 App 中文快捷指令（包内「iPhone快捷指令/」）。
3. 原车便利与减烦（均默认关闭，按需开启）：
   每次打火自动关闭自动启停（不抢手动重开）、低速转向联动原厂 360 全景（交由原厂自退）、
   雷达低速发声自动弹原厂 360、蓝牙认证与 SIM 数据弹窗屏蔽、方向盘语音键短按直唤 Siri（不弹原厂语音）。
4. 「途锐中控」统一手机入口与软件更新：
   连无线 CarPlay 直达 http://touareg.local:8080（或 http://10.174.189.1:8080，免开热点），
   一个入口整合控车/调表/热换皮肤/便利开关与签名升级，支持 Safari 添加到主屏幕全屏使用。

【能不能装】
- 能装：2019–2023 款中规改款前途锐（15 寸中控大屏 + 12 寸全液晶仪表）。
  请先核实机型与改装历史，部分固件仅有个案反馈，切勿网购刷入来路不明的 2878 整机系统包。
- 不能装：9.2 寸小屏机械表盘领航版、2025–2026 款改款新途锐、欧版 2024+ 改款、老二代途锐（7P）。
- 投屏门槛：高德上仪表需 iPhone 12 及以上 + iOS 17.4+（苹果地图 iOS 15.4+ 即可）；
  请拔掉第三方无线 CarPlay 转换盒，直接用本包原车无线或插数据线。

【4 步安装（第 3 步必做！）】
1. 准备 32 GB 以内、FAT32 格式的空白 U 盘，先备份旧盘资料，不要覆盖解压。
2. 把压缩包内的全部文件和文件夹直接解压到 U 盘第一层（根目录包含 __PendingData、__PendingMeta、Mods 等，请勿手动改名）。
3. 【必做】双击 U 盘里的「改装设置（Windows）.exe」或「改装设置（Mac）.command」：
   - 尚未配置时禁止插车。选择模块并保存后，确认根目录有 Data、Meta，配置器自检通过再插车。
   - 顶部提供两档一键预设：
     * 「一键选：驾驶推荐全套」：稳妥经典（全屏/无线 CarPlay + HUD + 仪表地图 + 8080 控制台，不自动勾选 HomeKit，不开启停/360）；
     * 「一键选：满血全功能」：推荐全套 + Siri / 家庭控车（99 槽位）+ Ultra 双主题大字皮肤（启停/360 仍默认关闭按需勾）。
   - 「原车便利增强」（每次打火自动关启停 / 低速转向与雷达联动原厂 360）位于界面显眼独立卡片中，默认关闭，可按需勾选；
     上车后也可随时在手机 http://touareg.local:8080 -> 「设置」实时热开关。
   - 在「③ 无线控制台」确认 6～16 位网页管理口令，点「保存到 U 盘」。
   - 若系统提示来源不明，请先核对官方发布页和下载文件的 SHA-256。
4. 安全弹出 U 盘 -> 发动车辆 -> 插进前排数据 USB 口（扶手箱或中控台下方；勿插后排充电口或集线器）。
   等约 10 秒车机自动重启刷机（首次刷「全屏 CarPlay」时，黑底白字 DO NOT PAY FOR THIS SOFTWARE 页面会静止停留 1～3 分钟，属正常读写校验，切勿拔盘或熄火），提示移除介质后拔出即完成。

【上车第一眼 & 日常使用】
- 仪表大地图：方向盘右键切到仪表「导航」页即可显示大地图与数据框；如需隐藏两侧半透明圆表盘，在 15 寸中控车机「设置 -> 组合仪表」中关闭。
- 手机「途锐中控」统一入口与升级：连无线 CarPlay 直接打开 http://touareg.local:8080（或 http://10.174.189.1:8080，免开热点；
  建议在 Safari 点「分享 -> 添加到主屏幕」生成桌面图标），即可在一个页面完成控车、调表、切皮肤与签名升级。设置 → 软件更新可检查版本，停车确认后由手机传包，不会自动重启。旧版先上传兼容包 touareg-ota-版本.tar，重启后再检查。已装 Siri 和家庭控车且管理页支持时可使用 touareg-ota-plus-版本.tar。首次安装或增删模块请用完整 ZIP。
- 可选「Siri / 家庭控车」配对与避坑提示（必看！）：
  1) 【重要避坑】强烈建议不要直接添加进平时用的「我的家」！刷入并连上无线或有线 CarPlay 后，
     先打开 iPhone「家庭」App -> 右上角「+」->「添加家庭」，专门新建一个名为「途锐」的独立家庭。
     这样下车离开车机后，平时打开「我的家」不会挂满 35 个灰色「未响应」配件污染家里智能家居；
     同时苹果 Siri 原生支持跨家庭语音识别（只要配件名不与家里设备重名，上车连 CarPlay 喊 Siri 无需切换家庭即可直接控车）。
  2) 【添加到「家庭」完整步骤】（无需二维码）：在刚建好的「途锐」家庭里点右上角「+」->「添加配件」-> 点底部「更多选项...」
     -> 在发现列表中选择「TouaregAC」-> 弹非认证提示点「仍然添加」-> 输入默认配对码 202-61-129 即可完成 35 个配件配对。
  3) 【网页遥控面板 & 快捷指令】：装了 8080 控制台的车主直接在「途锐中控」http://touareg.local:8080 的「控车」页即可全车遥控、查看机油液位与保养里程，并一键下载 3 条快捷指令（「查车况」「途锐控车」「途锐下车查车快照」）；
     未装 8080 的车主也可继续打开原 http://touareg.local:6001/（或 http://10.174.189.1:6001/），3 条已签名快捷指令亦附在 U 盘「iPhone快捷指令/」目录。
- 卸载：打开「改装设置」把要移除的功能点为「卸载」，保存后插车刷一次即可。对应功能和它改过的配置会撤掉，刷机底座（一小段开机脚本和 /mnt/ota/modkit 目录）会留在车上（卸载 99 槽位不影响 97 HUD 与 98 弹窗模块）。
- 自定义皮肤与预览沙盒：Ultra 双主题大字皮肤、黑胶音乐皮肤与本地预览沙盒见 U 盘内「v23皮肤模板/」目录（默认关闭，按需选装或 8080 热上传）。
- 如需借助 AI 助手辅助配置、定制仪表皮肤或排查日志，可直接让 AI 读取包内 AGENTS.md。

【非官方与安全许可声明】
本项目与大众汽车（Volkswagen AG）、Apple、Google、高德、百度无官方关联；
「Siri / 家庭控车」为独立非商业 HAP 协议实现，仅在车机私有 CarPlay 链路可达，非 Apple MFi 官方认证配件；
空悬升降与驾驶模式受原车 ECU 逻辑与行车限速约束，行车时请勿分心操作，刷机与使用风险自负。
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
    'wpa.conf', 'web.pin', 'authorized_keys', 'uninstall.txt', 'state.dat',
    'ssh_host_ed25519_key', 'ssh_host_ed25519_key.pub', 'touareg_ed25519', 'touareg_ed25519.pub',
}
# Package only known project inputs plus the two freshly built configurators.
tracked = {os.fsdecode(p) for p in subprocess.check_output(
    ['git','ls-files','-z','--','USB']).split(b'\0') if p}
if 'USB/smartphone_env.awk' not in tracked:
    sys.exit('ERROR: incomplete module helpers')
if any(not os.path.isfile(p) or os.path.islink(p) for p in tracked):
    sys.exit('ERROR: missing or linked USB payload')
allowed = tracked | set(req_bins)
dirty_hits = []
for d, dirs, fs in os.walk('USB'):
    rel_d = os.path.relpath(d, 'USB').replace('\\', '/')
    for dn in list(dirs):
        if dn.lower() in ('backup', 'shopbackup', 'drive_logs') or os.path.islink(os.path.join(d,dn)):
            dirty_hits.append(os.path.join(rel_d, dn))
    for f in fs:
        if f.startswith('._') or f == '.DS_Store':
            continue
        rel_f = os.path.normpath(os.path.join(rel_d, f)).replace('\\', '/')
        if os.path.join(d,f) not in allowed or os.path.islink(os.path.join(d,f)) or f in FORBIDDEN_USB_FILES or f.lower().endswith(('.log','.csv')):
            dirty_hits.append(rel_f)
        elif rel_f.startswith('Mods/') and rel_f not in ('Mods/README.md', 'Mods/zz_BootGuard/Update/install.sh'):
            dirty_hits.append(rel_f)
if dirty_hits:
    sys.exit('ERROR: refusing to pack dirty/private files inside USB/:\n  - ' + '\n  - '.join(sorted(dirty_hits)))

with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
    for p in sorted(allowed):
        arc = os.path.relpath(p, 'USB').replace(os.sep, '/')
        if arc.startswith(('Data/', 'Meta/')):
            arc = '__Pending' + arc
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
        ('tools/preview/ultra_dual_theme.js', 'v23皮肤模板/Ultra双主题大字皮肤_my_theme.js'),
        ('tools/preview/apple_music_demo.js', 'v23皮肤模板/apple_music_demo.js'),
        ('tools/preview/THEME_API_SPEC.md', 'v23皮肤模板/THEME_API_SPEC.md'),
        ('docs/reference/CLUSTER_LAYOUT_SPEC.md', 'v23皮肤模板/CLUSTER_LAYOUT_SPEC.md'),
    ):
        if os.path.isfile(src_p):
            add_file(z, src_p, arc_p, 0o644)
    for sc_name in (
        '查车况.shortcut',
        '途锐控车.shortcut',
        '途锐下车查车快照.shortcut',
    ):
        sc_path = os.path.join('src/voice-climate/shortcuts', sc_name)
        if not os.path.isfile(sc_path):
            sys.exit(f'ERROR: missing signed iPhone shortcut: {sc_path}')
        add_file(z, sc_path, os.path.join('iPhone快捷指令', sc_name), 0o644)
    # The optional online updater is distributed only after an authorized Apple signing step.
    # Never pick up an older, locally signed shortcut left next to the generator.
    sc_dir = 'tools/shortcuts/'
    signed = sc_dir + '途锐一键在线升级.shortcut'
    stamp = sc_dir + '途锐一键在线升级.sha256'
    if os.path.isfile(stamp):
        with open(signed, 'rb') as f:
            product = f.read()
        with open(stamp, encoding='ascii') as f:
            recorded = f.read().split()
        with open(sc_dir+'build_ota_shortcut.py','rb') as f:
            generator = f.read()
        if not product.startswith(b'AEA1') or recorded != [
                hashlib.sha256(generator).hexdigest(), hashlib.sha256(product).hexdigest()]:
            sys.exit('ERROR: outdated or mismatched OTA shortcut, sign the current generator')
        add_bytes(z, 'iPhone快捷指令/途锐一键在线升级.shortcut', product)
    add_bytes(z, '必看-使用说明与免费声明.txt', quick_guide.encode('utf-8'), 0o644)

# No stock updater trigger is allowed before a successful configurator save.
with zipfile.ZipFile(out) as package:
    names = package.namelist()
    if (len(names) != len(set(names)) or package.testzip() or
            any(name.startswith(('Data/', 'Meta/', '_Data/', '_Meta/')) for name in names) or
            not all(any(name.startswith(prefix) for name in names)
                    for prefix in ('__PendingData/', '__PendingMeta/', '未选模块/'))):
        sys.exit('ERROR: invalid or active USB layout in ZIP')
    for path in sorted(tracked):
        if path.startswith(('USB/Data/', 'USB/Meta/')):
            with open(path, 'rb') as f:
                if package.read('__Pending' + path[4:]) != f.read():
                    sys.exit('ERROR: signed ModKit content changed')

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

plus_out = f'touareg-ota-plus-{v}.tar'
plus_specs = ota_specs + [
    ('VWVoiceClimate.jar', find_mod_file('VW_VoiceClimate', 'Update/VWVoiceClimate.jar'), 0o644),
    ('vw_homekit', find_mod_file('VW_VoiceClimate', 'Update/vw_homekit'), 0o755),
]

def pack_update(path, specs):
    ver_bytes = (v + '\n').encode('utf-8')
    manifest_lines = []
    with tarfile.open(path, 'w', format=tarfile.USTAR_FORMAT) as tf:
        for arcname, srcpath, fmode in specs:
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

    if os.path.getsize(path) > 6 * 1024 * 1024:
        sys.exit(f'ERROR: {path} exceeds the head-unit upload limit')
    with tarfile.open(path, 'r:') as tf:
        expected = [s[0] for s in specs] + ['version.txt', 'manifest.sha256']
        if not allow_unsigned:
            expected.append('manifest.sha256.sig')
        if tf.getnames() != expected:
            sys.exit('ERROR: incorrect OTA layout')
        for name, src, _ in specs:
            with open(src,'rb') as fh:
                if tf.extractfile(name).read() != fh.read():
                    sys.exit(f'ERROR: wrong OTA content for {name}')

pack_update(ota_out, ota_specs)
pack_update(plus_out, plus_specs)

# Generate SHA256SUMS.txt for published Release artifacts
with open(sums_out, 'w', encoding='utf-8') as sf:
    for artifact in (out, ota_out, plus_out):
        digest = hashlib.sha256(open(artifact, 'rb').read()).hexdigest()
        sf.write(f'{digest}  {artifact}\n')

print(out, os.path.getsize(out))
print(ota_out, os.path.getsize(ota_out), '(Ed25519 signed)' if not allow_unsigned else '(UNSIGNED DEV)')
print(plus_out, os.path.getsize(plus_out), '(Ed25519 signed)' if not allow_unsigned else '(UNSIGNED DEV)')
print(sums_out, os.path.getsize(sums_out))
PY
