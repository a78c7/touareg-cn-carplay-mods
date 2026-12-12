#!/bin/sh
# 本地沙盒端到端自测脚本：完整模拟真实车机 P2838 + 上游 modkit_install.sh 入口判定流程
# 覆盖 16 大场景：
#   1) 正常首次接管（校验备份落盘、dio_manager 还原、rsa-key-20210318 清除、servicemgrmibhigh0 建立、ModKit 接管成功）
#   2) 重复刷接管包幂等（绝不覆盖首次原始备份）
#   3) 防呆拦截：同时把接管包和回滚包放进 Mods/ 时直接中止
#   4) 异常拦截：servicemgrmibhigh_orgapp 非 ELF / 过小时中止、车机零改动
#   5) 异常拦截：dio_manager.org 缺失或过小时中止、车机零改动
#   6) 一键回滚（校验原 350B 脚本与 109KB dio_manager 完整恢复、移除 servicemgrmibhigh0 后 modkit_install.sh 触发保护性 unknown patch state 不反覆写、且不塞回陌生 SSH 公钥）
#   7) 回滚后再次重新接管（完整闭环）
set -eu

BASE_DIR="$(cd "$(dirname "$0")" && pwd)"
AUDIT_SH="$BASE_DIR/VW_ShopAudit/Update/install.sh"
TAKEOVER_SH="$BASE_DIR/VW_ShopTakeover/Update/install.sh"
ROLLBACK_SH="$BASE_DIR/VW_ShopRollback/Update/install.sh"
BYPASSA_SH="$BASE_DIR/VW_ShopBypassA/Update/install.sh"
BYPASSA_RB_SH="$BASE_DIR/VW_ShopBypassARollback/Update/install.sh"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

# 0) 语法与 QNX 6.6 工具禁令静态检查
echo "=== [0] Static syntax & QNX 6.6 compatibility check ==="
for f in "$AUDIT_SH" "$TAKEOVER_SH" "$ROLLBACK_SH" "$BYPASSA_SH" "$BYPASSA_RB_SH"; do
    sh -n "$f"
    if command -v ksh >/dev/null 2>&1; then
        ksh -n "$f"
    fi
    python3 - "$f" <<'PY'
import re, sys
p = sys.argv[1]
raw = open(p, 'rb').read()
assert b'\r\n' not in raw, f"{p}: CRLF found"
txt = raw.decode('utf-8')
for ln, line in enumerate(txt.splitlines(), 1):
    s = line.strip()
    if s.startswith('#'):
        continue
    assert not re.search(r'\bmount\s+-ur\s+/mnt/app\b', s), f"{p}:{ln}: forbidden mount -ur /mnt/app"
    assert not re.search(r'(^|[|;&$(`\s])(tr|wc|stat|find|mktemp)\s+', s), f"{p}:{ln}: forbidden QNX missing tool: {s}"
    assert not re.search(r'\bsed\s+-i\b', s), f"{p}:{ln}: forbidden sed -i"
    assert not re.search(r'(^|[;&\s])local\s+', s), f"{p}:{ln}: avoid non-portable local"
PY
done
pass "syntax + LF + QNX 6.6 tool constraints"

# 生成逼真 ELF 头 + 固定大小的测试二进制
mk_elf() {
    python3 - "$1" "$2" "$3" <<'PY'
import sys
path, size, fill = sys.argv[1], int(sys.argv[2]), sys.argv[3].encode()
hdr = b'\x7fELF\x01\x01\x01\x00'
data = hdr + (fill * ((size - len(hdr)) // len(fill) + 1))[:size - len(hdr)]
with open(path, 'wb') as f:
    f.write(data)
PY
}

# 模拟上游 modkit_install.sh 末尾入口挂载逻辑（与 USB/Data/.../modkit_install.sh L86-143 一致）
run_upstream_modkit_tail() {
    _app="$1"
    _ota="$2"
    _entry="$_app/eso/bin/servicemgrmibhigh"
    _entry0="$_app/eso/bin/servicemgrmibhigh0"
    _is_elf() {
        [ -f "$1" ] && [ "$(dd if="$1" bs=1 skip=1 count=3 2>/dev/null)" = "ELF" ]
    }
    if _is_elf "$_entry"; then
        cp -f "$_entry" "$_entry0"
    elif _is_elf "$_entry0"; then
        :
    else
        echo "error: unknown patch state"
        return 1
    fi
    cat > "$_entry" <<'EOF'
#!/bin/sh
/eso/bin/servicemgrmibhigh0 &
if [[ -e /mnt/ota/modkit/modkit_persist.sh ]]; then
    /bin/ksh /mnt/ota/modkit/modkit_persist.sh > /mnt/ota/modkit/Logs/_ModKit_Persist.log 2>&1 &
fi
EOF
    chmod 755 "$_entry"
    mkdir -p "$_ota/modkit/Logs"
    echo "#!/bin/ksh" > "$_ota/modkit/modkit_persist.sh"
    chmod 755 "$_ota/modkit/modkit_persist.sh"
    echo "setup ModKit persistence"
    return 0
}

# 构建逼真的 Issue #16 车机环境（完全复刻 REPORT.txt）
setup_car() {
    _root="$1"
    rm -rf "$_root"
    mkdir -p "$_root/app/eso/bin/apps/cluster" \
             "$_root/app/eso/hmi/lsd" \
             "$_root/app/root/.ssh" \
             "$_root/ota/system" "$_root/ota/app" "$_root/ota/ot" \
             "$_root/persist_new/fec" \
             "$_root/usb/Mods/VW_ShopTakeover/Update"

    cat > "$_root/app/eso/bin/servicemgrmibhigh" <<'EOF'
#!/bin/sh
ln -sP /mnt/ota/challenge.pub /ifs/challenge.pub >/dev/null 2>&1
ln -sP /eso/bin/autorunner /usr/bin/autorunner >/dev/null 2>&1
rm -f /tmp/.j.ready
on -p 63 /eso/hmi/lsd/.j &
/eso/bin/servicemgrmibhigh_orgapp &
(
    while true; do
        slay -f sshd >/dev/null 2>&1
        slay -f challenge >/dev/null 2>&1
        sleep 3
    done
) &
EOF
    chmod 755 "$_root/app/eso/bin/servicemgrmibhigh"
    mk_elf "$_root/app/eso/bin/servicemgrmibhigh_orgapp" 493952 "ORGAPP"
    mk_elf "$_root/app/eso/bin/apps/dio_manager" 109874 "SHOPDIO"
    mk_elf "$_root/app/eso/bin/apps/dio_manager.org" 958480 "STOCKDIO"
    mk_elf "$_root/app/eso/hmi/lsd/.j" 65536 "SHOPJ"
    mk_elf "$_root/app/eso/bin/autorunner" 12345 "AUTORUN"
    echo "PUBKEYDATA" > "$_root/ota/challenge.pub"
    echo "0" > "$_root/app/eso/bin/apps/cluster/dio_base_cores"
    echo "dummy" > "$_root/persist_new/fec/granted.fecs"
    printf 'ssh-rsa AAAAB3NzaC1yc2EAAAABJQAAAQEAtesTkeyDataemImkw== rsa-key-20210318\n' > "$_root/app/root/.ssh/authorized_keys"
    chmod 600 "$_root/app/root/.ssh/authorized_keys"
}

# ---- 场景 1：正常首次接管 ----
echo "=== [1] Normal first-time takeover ==="
S1="$TMP/s1"
setup_car "$S1"
OUT1=$(RELEASE_VERSION="MH2p_CN_VWG36_P2838" \
    MEDIA_PATH="$S1/usb" \
    MOD_PATH="$S1/usb/Mods/VW_ShopTakeover/Update" \
    TAKEOVER_APP_ROOT="$S1/app" \
    TAKEOVER_OTA_ROOT="$S1/ota" \
    TAKEOVER_PERSIST_ROOT="$S1/persist_new" \
    TAKEOVER_SKIP_MOUNT=1 \
    sh "$TAKEOVER_SH")
echo "$OUT1"
grep -q "VW_ShopTakeover done" <<EOF
$OUT1
EOF
cmp -s "$S1/app/eso/bin/apps/dio_manager" "$S1/app/eso/bin/apps/dio_manager.org" || fail "dio_manager not restored to stock"
cmp -s "$S1/app/eso/bin/servicemgrmibhigh0" "$S1/app/eso/bin/servicemgrmibhigh_orgapp" || fail "servicemgrmibhigh0 not staged from orgapp"
[ -f "$S1/usb/ShopBackup/orig/MANIFEST.txt" ] || fail "MANIFEST.txt missing"
[ -f "$S1/usb/ShopBackup/orig/servicemgrmibhigh" ] || fail "servicemgrmibhigh backup missing"
[ -f "$S1/usb/ShopBackup/orig/dio_manager" ] || fail "dio_manager backup missing"
[ -f "$S1/usb/ShopBackup/orig/authorized_keys" ] || fail "authorized_keys backup missing"
! grep -q "rsa-key-20210318" "$S1/app/root/.ssh/authorized_keys" || fail "shop SSH key not removed"
[ -f "$S1/app/eso/hmi/lsd/.j" ] || fail ".j should NOT be deleted"
[ -f "$S1/app/eso/bin/apps/dio_manager.org" ] || fail "dio_manager.org should NOT be deleted"
[ -f "$S1/app/eso/bin/servicemgrmibhigh_orgapp" ] || fail "servicemgrmibhigh_orgapp should NOT be deleted"
# 模拟紧接着执行上游 modkit_install.sh 末尾
TAIL1=$(run_upstream_modkit_tail "$S1/app" "$S1/ota")
echo "modkit tail: $TAIL1"
grep -q "modkit_persist" "$S1/app/eso/bin/servicemgrmibhigh" || fail "ModKit failed to install standard entry"
pass "first-time takeover + ModKit handoff succeeded"

# ---- 场景 2：重复刷接管包（幂等，不覆盖原备份） ----
echo "=== [2] Idempotent re-run ==="
ORIG_DIO_CRC=$(cksum "$S1/usb/ShopBackup/orig/dio_manager")
OUT2=$(RELEASE_VERSION="MH2p_CN_VWG36_P2838" \
    MEDIA_PATH="$S1/usb" \
    MOD_PATH="$S1/usb/Mods/VW_ShopTakeover/Update" \
    TAKEOVER_APP_ROOT="$S1/app" \
    TAKEOVER_OTA_ROOT="$S1/ota" \
    TAKEOVER_PERSIST_ROOT="$S1/persist_new" \
    TAKEOVER_SKIP_MOUNT=1 \
    sh "$TAKEOVER_SH")
echo "$OUT2"
echo "$OUT2" | grep -q "already taken over" || fail "idempotent detection failed"
[ "$(cksum "$S1/usb/ShopBackup/orig/dio_manager")" = "$ORIG_DIO_CRC" ] || fail "original backup was overwritten!"
pass "idempotent re-run preserved original backup"

# ---- 场景 3：同时放接管包和回滚包（防呆拦截） ----
echo "=== [3] Guard against placing Takeover and Rollback together ==="
S3="$TMP/s3"
setup_car "$S3"
mkdir -p "$S3/usb/Mods/VW_ShopRollback/Update"
OUT3=$(RELEASE_VERSION="MH2p_CN_VWG36_P2838" \
    MEDIA_PATH="$S3/usb" \
    MOD_PATH="$S3/usb/Mods/VW_ShopTakeover/Update" \
    TAKEOVER_APP_ROOT="$S3/app" \
    TAKEOVER_OTA_ROOT="$S3/ota" \
    TAKEOVER_PERSIST_ROOT="$S3/persist_new" \
    TAKEOVER_SKIP_MOUNT=1 \
    sh "$TAKEOVER_SH")
echo "$OUT3" | grep -q "DO NOT place VW_ShopTakeover and VW_ShopRollback" || fail "dual-mod guard failed"
[ ! -e "$S3/app/eso/bin/servicemgrmibhigh0" ] || fail "car modified despite dual-mod guard"
pass "dual-mod conflict guard"

# ---- 场景 4：异常拦截（servicemgrmibhigh_orgapp 非 ELF） ----
echo "=== [4] Abort when servicemgrmibhigh_orgapp is not ELF ==="
S4="$TMP/s4"
setup_car "$S4"
echo "not an elf" > "$S4/app/eso/bin/servicemgrmibhigh_orgapp"
OUT4=$(RELEASE_VERSION="MH2p_CN_VWG36_P2838" \
    MEDIA_PATH="$S4/usb" \
    MOD_PATH="$S4/usb/Mods/VW_ShopTakeover/Update" \
    TAKEOVER_APP_ROOT="$S4/app" \
    TAKEOVER_OTA_ROOT="$S4/ota" \
    TAKEOVER_PERSIST_ROOT="$S4/persist_new" \
    TAKEOVER_SKIP_MOUNT=1 \
    sh "$TAKEOVER_SH")
echo "$OUT4" | grep -q "NOT an ELF binary" || fail "orgapp non-ELF guard failed"
[ ! -e "$S4/app/eso/bin/servicemgrmibhigh0" ] || fail "servicemgrmibhigh0 created despite bad orgapp"
pass "corrupt orgapp safely aborted"

# ---- 场景 5：异常拦截（dio_manager.org 缺失） ----
echo "=== [5] Abort when dio_manager.org is missing ==="
S5="$TMP/s5"
setup_car "$S5"
rm -f "$S5/app/eso/bin/apps/dio_manager.org"
OUT5=$(RELEASE_VERSION="MH2p_CN_VWG36_P2838" \
    MEDIA_PATH="$S5/usb" \
    MOD_PATH="$S5/usb/Mods/VW_ShopTakeover/Update" \
    TAKEOVER_APP_ROOT="$S5/app" \
    TAKEOVER_OTA_ROOT="$S5/ota" \
    TAKEOVER_PERSIST_ROOT="$S5/persist_new" \
    TAKEOVER_SKIP_MOUNT=1 \
    sh "$TAKEOVER_SH")
echo "$OUT5" | grep -q "dio_manager.org is missing or NOT ELF" || fail "missing dio_manager.org guard failed"
[ ! -e "$S5/app/eso/bin/servicemgrmibhigh0" ] || fail "partial takeover occurred despite missing dio_manager.org"
pass "missing dio_manager.org safely aborted with zero changes"

# ---- 场景 6：一键回滚 + 验证 ModKit 保护性 unknown patch state 不反覆写 ----
echo "=== [6] One-click rollback from S1 ==="
rm -rf "$S1/usb/Mods/VW_ShopTakeover"
mkdir -p "$S1/usb/Mods/VW_ShopRollback/Update"
OUT6=$(RELEASE_VERSION="MH2p_CN_VWG36_P2838" \
    MEDIA_PATH="$S1/usb" \
    MOD_PATH="$S1/usb/Mods/VW_ShopRollback/Update" \
    TAKEOVER_APP_ROOT="$S1/app" \
    TAKEOVER_OTA_ROOT="$S1/ota" \
    TAKEOVER_SKIP_MOUNT=1 \
    sh "$ROLLBACK_SH")
echo "$OUT6"
echo "$OUT6" | grep -q "VW_ShopRollback done" || fail "rollback did not complete"
cmp -s "$S1/app/eso/bin/servicemgrmibhigh" "$S1/usb/ShopBackup/orig/servicemgrmibhigh" || fail "servicemgrmibhigh not restored"
cmp -s "$S1/app/eso/bin/apps/dio_manager" "$S1/usb/ShopBackup/orig/dio_manager" || fail "dio_manager not restored"
[ ! -e "$S1/app/eso/bin/servicemgrmibhigh0" ] || fail "servicemgrmibhigh0 not removed on rollback"
[ ! -e "$S1/ota/modkit/modkit_persist.sh" ] || fail "modkit_persist.sh not removed on rollback"
! grep -q "rsa-key-20210318" "$S1/app/root/.ssh/authorized_keys" || fail "rollback should NOT re-inject unknown SSH key"
# 确认紧接着跑 modkit_install.sh 末尾时会报 unknown patch state 且不会覆写还原好的商业脚本！
if run_upstream_modkit_tail "$S1/app" "$S1/ota" >/dev/null 2>&1; then
    fail "modkit_install.sh should have aborted with unknown patch state after rollback!"
fi
cmp -s "$S1/app/eso/bin/servicemgrmibhigh" "$S1/usb/ShopBackup/orig/servicemgrmibhigh" || fail "modkit tail overwrote rolled-back script!"
pass "rollback + ModKit protection verified"

# ---- 场景 7：回滚后再次接管（全闭环验证） ----
echo "=== [7] Re-takeover after rollback ==="
rm -rf "$S1/usb/Mods/VW_ShopRollback"
mkdir -p "$S1/usb/Mods/VW_ShopTakeover/Update"
OUT7=$(RELEASE_VERSION="MH2p_CN_VWG36_P2838" \
    MEDIA_PATH="$S1/usb" \
    MOD_PATH="$S1/usb/Mods/VW_ShopTakeover/Update" \
    TAKEOVER_APP_ROOT="$S1/app" \
    TAKEOVER_OTA_ROOT="$S1/ota" \
    TAKEOVER_PERSIST_ROOT="$S1/persist_new" \
    TAKEOVER_SKIP_MOUNT=1 \
    sh "$TAKEOVER_SH")
echo "$OUT7" | grep -q "preserving intact" || fail "re-takeover should preserve original backup"
echo "$OUT7" | grep -q "VW_ShopTakeover done" || fail "re-takeover failed"
run_upstream_modkit_tail "$S1/app" "$S1/ota" >/dev/null
grep -q "modkit_persist" "$S1/app/eso/bin/servicemgrmibhigh" || fail "re-takeover ModKit handoff failed"
cmp -s "$S1/app/eso/bin/apps/dio_manager" "$S1/app/eso/bin/apps/dio_manager.org" || fail "re-takeover dio_manager mismatch"
pass "full round-trip (takeover -> rollback -> re-takeover) verified"

# ---- 场景 8：VW_ShopAudit 严格只读摸底测试（含变体 B 双件套 + 变体 A 深度寻源） ----
echo "=== [8] VW_ShopAudit read-only deep audit (variant B + variant A hunt) ==="
S8="$TMP/s8"
setup_car "$S8"
mkdir -p "$S8/sys/etc/eso/production" "$S8/sys/etc/autorunner" "$S8/app/etc/scripts" "$S8/crash/core" "$S8/ota/app/shopsub" "$S8/ota/app/.pers" "$S8/ota/.boot" "$S8/ota/modkit/Mods/VW_WiFi_Dev/Persist" "$S8/ota/modkit/Mods/VW_ShopBad/Persist" "$S8/ota/modkit/Mods/VW_ShopChalYes/Persist" "$S8/misc1" "$S8/usb/Mods/VW_ShopAudit/Update"
printf '#!/bin/sh\necho hmi\n# hidden restore\nmount -uw /mnt/app && cp /eso/bin/del /eso/bin/servicemgrmibhigh\n' > "$S8/app/eso/bin/runHMI.sh"
printf '#!/bin/sh\nsleep 120\ncp /eso/bin/del /eso/bin/servicemgrmibhigh\n' > "$S8/ota/app/shopsub/watch.sh"
printf 'pers_marker\n' > "$S8/ota/app/.pers/marker.dat"
printf '#!/bin/sh\n# autorunner hook\ncp /eso/bin/del /eso/bin/servicemgrmibhigh\n' > "$S8/sys/etc/autorunner/99shop.sh"
printf '\211PNG\r\n\032\nPNG_GARBAGE_SENTINEL_12345' > "$S8/sys/etc/autorunner/fail.png"
printf '\377\330\377\340JPG_GARBAGE_SENTINEL_12345' > "$S8/sys/etc/autorunner/wait.jpg"
printf 'RAWBIN_GARBAGE_SENTINEL_12345' > "$S8/sys/etc/autorunner/splash.bin"
printf '\211PNG\r\n\032\nMAGIC_ONLY_PNG_SENTINEL_12345' > "$S8/sys/etc/autorunner/noext_img"
printf '#!/bin/ksh\n/usr/sbin/sshd -p 2012 -o PasswordAuthentication=no -o ChallengeResponseAuthentication=no -o PermitRootLogin=without-password\n' > "$S8/ota/modkit/Mods/VW_WiFi_Dev/Persist/install.sh"
printf '#!/bin/ksh\nslay -9 challenge\n' > "$S8/ota/modkit/Mods/VW_ShopBad/Persist/install.sh"
printf '#!/bin/ksh\n/usr/sbin/sshd -p 2012 -o ChallengeResponseAuthentication=yes\n' > "$S8/ota/modkit/Mods/VW_ShopChalYes/Persist/install.sh"
printf '#!/bin/sh\n# app script hook\nsleep 180 && slay -9 challenge\n' > "$S8/app/etc/scripts/init_shop.sh"
_pre_sm_crc=$(cksum "$S8/app/eso/bin/servicemgrmibhigh")
_pre_dio_crc=$(cksum "$S8/app/eso/bin/apps/dio_manager")
AUDIT_ERR="$TMP/s8_audit.err"
RELEASE_VERSION="MH2p_CN_VWG36_P2838" \
    REGION="CN" OEM="VW" TYPE="G36" RELEASE_TYPE="P" SOFTWARE_VERSION="2838" \
    MEDIA_PATH="$S8/usb" \
    MOD_PATH="$S8/usb/Mods/VW_ShopAudit/Update" \
    AUDIT_APP_ROOT="$S8/app" \
    AUDIT_OTA_ROOT="$S8/ota" \
    AUDIT_SYSTEM_ROOT="$S8/sys" \
    AUDIT_PERSIST_ROOT="$S8/persist_new" \
    AUDIT_CRASH_ROOT="$S8/crash" \
    AUDIT_MISC_ROOT="$S8/misc1" \
    AUDIT_SWUP_ROOT="$S8/swup" \
    AUDIT_SKIP_MOUNT=1 \
    sh "$AUDIT_SH" >/dev/null 2>"$AUDIT_ERR"
RPT="$S8/usb/ShopAudit/audit_1/REPORT.txt"
[ -f "$RPT" ] || fail "REPORT.txt not generated"
[ ! -s "$AUDIT_ERR" ] || fail "VW_ShopAudit wrote stderr: $(cat "$AUDIT_ERR")"
! grep -E "cannot execute|command not found|syntax error|install\.sh\[" "$RPT" || fail "VW_ShopAudit REPORT.txt contains shell error!"
grep -q "dio_manager.org present" "$RPT" || fail "REPORT.txt missing dio_manager.org warning"
grep -q "servicemgrmibhigh0 is MISSING" "$RPT" || fail "REPORT.txt missing servicemgrmibhigh0 warning"
grep -q "shop payload/hook files detected" "$RPT" || fail "REPORT.txt missing .j/autorunner warning"
grep -q "rsa-key-20210318" "$RPT" || fail "REPORT.txt missing external SSH key warning"
grep -q "granted.fecs" "$RPT" || fail "REPORT.txt missing fec listing"
grep -q "marker.dat" "$RPT" || fail "REPORT.txt missing /mnt/ota/app/.pers hidden dir listing"
grep -q "SCRIPT-HIT.*runHMI.sh" "$RPT" || fail "REPORT.txt missing runHMI.sh anomaly hit"
grep -q "shopsub/watch.sh" "$RPT" || fail "REPORT.txt missing deep /mnt/ota/app/* keyword hit"
grep -q "autorunner/99shop.sh" "$RPT" || fail "REPORT.txt missing /mnt/system/etc/autorunner/ dump"
grep -q "scripts/init_shop.sh" "$RPT" || fail "REPORT.txt missing /mnt/app/etc/scripts/ dump"
! grep -q "WARN: existing ModKit script VW_WiFi_Dev" "$RPT" || fail "VW_ShopAudit falsely warned on VW_WiFi_Dev ChallengeResponseAuthentication=no!"
grep -q "WARN: existing ModKit script VW_ShopBad/Persist/install.sh references:.*challenge" "$RPT" || fail "VW_ShopAudit missed real challenge hit in VW_ShopBad!"
grep -q "WARN: existing ModKit script VW_ShopChalYes/Persist/install.sh references:.*challenge" "$RPT" || fail "VW_ShopAudit missed ChallengeResponseAuthentication=yes in VW_ShopChalYes!"
grep -q "skipped binary: .*autorunner/fail.png " "$RPT" || fail "REPORT.txt missing skipped binary line for fail.png"
grep -q "skipped binary: .*autorunner/wait.jpg " "$RPT" || fail "REPORT.txt missing skipped binary line for wait.jpg"
grep -q "skipped binary: .*autorunner/splash.bin " "$RPT" || fail "REPORT.txt missing skipped binary line for splash.bin"
grep -q "skipped binary: .*autorunner/noext_img " "$RPT" || fail "REPORT.txt missing skipped binary line for extensionless PNG magic"
! grep -E "PNG_GARBAGE_SENTINEL_12345|JPG_GARBAGE_SENTINEL_12345|RAWBIN_GARBAGE_SENTINEL_12345|MAGIC_ONLY_PNG_SENTINEL_12345" "$RPT" || fail "REPORT.txt dumped binary garbage!"
[ "$(cksum "$S8/app/eso/bin/servicemgrmibhigh")" = "$_pre_sm_crc" ] || fail "VW_ShopAudit modified servicemgrmibhigh!"
[ "$(cksum "$S8/app/eso/bin/apps/dio_manager")" = "$_pre_dio_crc" ] || fail "VW_ShopAudit modified dio_manager!"
pass "VW_ShopAudit deep read-only audit + zero stderr + zero mutations verified"

# ---- 构建逼真的 Issue #10/#17 变体 A 车机环境 ----
setup_car_variant_a() {
    _root="$1"
    rm -rf "$_root"
    mkdir -p "$_root/app/eso/bin/apps/cluster" \
             "$_root/ota/modkit/Logs" \
             "$_root/persist_new" \
             "$_root/usb/Mods/VW_ShopBypassA/Update"
    cat > "$_root/app/eso/bin/servicemgrmibhigh" <<'EOF'
#!/bin/sh

/eso/bin/servicemgrmibhigh0 &

slay -9 challenge ; slay -9 challenge
slay -9 sshd ; slay -9 sshd
EOF
    chmod 755 "$_root/app/eso/bin/servicemgrmibhigh"
    cp "$_root/app/eso/bin/servicemgrmibhigh" "$_root/app/eso/bin/del"
    mk_elf "$_root/app/eso/bin/servicemgrmibhigh0" 493952 "STOCKSM0"
    mk_elf "$_root/app/eso/bin/apps/dio_manager" 958480 "STOCKDIO"
    printf '#!/bin/ksh\necho persist\n' > "$_root/ota/modkit/modkit_persist.sh"
    chmod 755 "$_root/ota/modkit/modkit_persist.sh"
}

# ---- 场景 9：变体 A 正常首次绕过 + wrapper 语法验证 ----
echo "=== [9] Variant A normal first-time bypass (Issue #10/#17) ==="
S9="$TMP/s9"
setup_car_variant_a "$S9"
ORIG_SM0_CRC=$(cksum "$S9/app/eso/bin/servicemgrmibhigh0")
OUT9=$(RELEASE_VERSION="MH2p_CN_VWG36_P2838" \
    MEDIA_PATH="$S9/usb" \
    MOD_PATH="$S9/usb/Mods/VW_ShopBypassA/Update" \
    BYPASS_APP_ROOT="$S9/app" \
    BYPASS_OTA_ROOT="$S9/ota" \
    BYPASS_PERSIST_ROOT="$S9/persist_new" \
    BYPASS_SKIP_MOUNT=1 \
    sh "$BYPASSA_SH")
echo "$OUT9" | grep -q "VW_ShopBypassA done" || fail "Variant A bypass did not complete"
[ -f "$S9/usb/ShopBackupA/orig/MANIFEST.txt" ] || fail "ShopBackupA MANIFEST missing"
[ -f "$S9/app/eso/bin/servicemgrmibhigh0.real" ] || fail "servicemgrmibhigh0.real missing"
[ "$(cksum "$S9/app/eso/bin/servicemgrmibhigh0.real" | awk '{print $1":"$2}')" = "$(printf '%s\n' "$ORIG_SM0_CRC" | awk '{print $1":"$2}')" ] || fail "servicemgrmibhigh0.real checksum mismatch"
grep -q "VW_ShopBypassA" "$S9/app/eso/bin/servicemgrmibhigh0" || fail "wrapper not installed at servicemgrmibhigh0"
sh -n "$S9/app/eso/bin/servicemgrmibhigh0" || fail "generated wrapper failed sh -n"
if command -v ksh >/dev/null 2>&1; then
    ksh -n "$S9/app/eso/bin/servicemgrmibhigh0" || fail "generated wrapper failed ksh -n"
fi
if run_upstream_modkit_tail "$S9/app" "$S9/ota" >/dev/null 2>&1; then
    fail "modkit_install.sh should report expected unknown patch state after Variant A wrapper!"
fi
pass "Variant A first-time bypass + ELF backup + wrapper syntax verified"

# ---- 场景 10：变体 A 幂等重跑 ----
echo "=== [10] Variant A idempotent re-run ==="
OUT10=$(RELEASE_VERSION="MH2p_CN_VWG36_P2838" \
    MEDIA_PATH="$S9/usb" \
    MOD_PATH="$S9/usb/Mods/VW_ShopBypassA/Update" \
    BYPASS_APP_ROOT="$S9/app" \
    BYPASS_OTA_ROOT="$S9/ota" \
    BYPASS_PERSIST_ROOT="$S9/persist_new" \
    BYPASS_SKIP_MOUNT=1 \
    sh "$BYPASSA_SH")
echo "$OUT10" | grep -q "already bypassed" || fail "Variant A idempotency failed"
pass "Variant A idempotent re-run"

# ---- 场景 11：变体 B 车机误刷变体 A 绕过包（严格拦截零改动） ----
echo "=== [11] Reject VW_ShopBypassA on Variant B car ==="
S11="$TMP/s11"
setup_car "$S11"
mkdir -p "$S11/usb/Mods/VW_ShopBypassA/Update"
rm -rf "$S11/usb/Mods/VW_ShopTakeover"
OUT11=$(RELEASE_VERSION="MH2p_CN_VWG36_P2838" \
    MEDIA_PATH="$S11/usb" \
    MOD_PATH="$S11/usb/Mods/VW_ShopBypassA/Update" \
    BYPASS_APP_ROOT="$S11/app" \
    BYPASS_OTA_ROOT="$S11/ota" \
    BYPASS_PERSIST_ROOT="$S11/persist_new" \
    BYPASS_SKIP_MOUNT=1 \
    sh "$BYPASSA_SH")
echo "$OUT11" | grep -q "Variant B files" || fail "Variant B rejection guard failed"
[ ! -e "$S11/app/eso/bin/servicemgrmibhigh0.real" ] || fail "Variant B car modified despite guard!"
pass "Variant B car safely rejected by VW_ShopBypassA"

# ---- 场景 12：变体 A 绕过包与回滚包同放防呆 ----
echo "=== [12] Guard against placing VW_ShopBypassA and VW_ShopBypassARollback together ==="
S12="$TMP/s12"
setup_car_variant_a "$S12"
mkdir -p "$S12/usb/Mods/VW_ShopBypassARollback/Update"
OUT12=$(RELEASE_VERSION="MH2p_CN_VWG36_P2838" \
    MEDIA_PATH="$S12/usb" \
    MOD_PATH="$S12/usb/Mods/VW_ShopBypassA/Update" \
    BYPASS_APP_ROOT="$S12/app" \
    BYPASS_OTA_ROOT="$S12/ota" \
    BYPASS_PERSIST_ROOT="$S12/persist_new" \
    BYPASS_SKIP_MOUNT=1 \
    sh "$BYPASSA_SH")
echo "$OUT12" | grep -q "DO NOT place VW_ShopBypassA and VW_ShopBypassARollback" || fail "Variant A dual-mod guard failed"
[ ! -e "$S12/app/eso/bin/servicemgrmibhigh0.real" ] || fail "car modified despite dual-mod guard!"
pass "Variant A dual-mod conflict guard"

# ---- 场景 13：变体 A 一键回滚 + 恢复标准 U 盘刷机兼容性 ----
echo "=== [13] Variant A one-click rollback & unlock ModKit USB flashing ==="
rm -rf "$S9/usb/Mods/VW_ShopBypassA"
mkdir -p "$S9/usb/Mods/VW_ShopBypassARollback/Update"
OUT13=$(RELEASE_VERSION="MH2p_CN_VWG36_P2838" \
    MEDIA_PATH="$S9/usb" \
    MOD_PATH="$S9/usb/Mods/VW_ShopBypassARollback/Update" \
    BYPASS_APP_ROOT="$S9/app" \
    BYPASS_SKIP_MOUNT=1 \
    sh "$BYPASSA_RB_SH")
echo "$OUT13" | grep -q "VW_ShopBypassARollback done" || fail "Variant A rollback did not complete"
[ ! -e "$S9/app/eso/bin/servicemgrmibhigh0.real" ] || fail "servicemgrmibhigh0.real not cleaned up"
[ "$(cksum "$S9/app/eso/bin/servicemgrmibhigh0" | awk '{print $1":"$2}')" = "$(printf '%s\n' "$ORIG_SM0_CRC" | awk '{print $1":"$2}')" ] || fail "restored servicemgrmibhigh0 mismatch"
TAIL13=$(run_upstream_modkit_tail "$S9/app" "$S9/ota")
echo "$TAIL13" | grep -q "setup ModKit persistence" || fail "ModKit tail should succeed again after Variant A rollback!"
pass "Variant A rollback + ModKit USB flashing unlocked verified"

# ---- 场景 14：Issue #41/#42/#39 补盲校验（dio_manager.real + Bundle.Name.97 冲突 + dio_manager cmp/cksum 比对） ----
echo "=== [14] VW_ShopAudit dio_manager.real + slot 97 conflict + cmp/cksum check ==="
S14="$TMP/s14"
rm -rf "$S14"
mkdir -p "$S14/app/eso/bin/apps" \
         "$S14/app/eso/hmi/lsd/config" \
         "$S14/app/root/.ssh" \
         "$S14/ota/modkit/Mods" \
         "$S14/sys/etc" \
         "$S14/persist_new" \
         "$S14/crash/core" \
         "$S14/misc1" \
         "$S14/usb/Mods/VW_ShopAudit/Update"
mk_elf "$S14/app/eso/bin/servicemgrmibhigh" 493952 "STOCKSM"
mk_elf "$S14/app/eso/bin/apps/dio_manager" 15436 "HICARWRAP"
mk_elf "$S14/app/eso/bin/apps/dio_manager.real" 958480 "STOCKDIO"
printf 'Bundle.Startup.Lateload = 97\nBundle.Name.97 = SmartizionIntegration.jar\nBundle.Activator.97 = com.smartizion.Activator\n' > "$S14/app/eso/hmi/lsd/config/bundles.properties"
AUDIT14_ERR="$TMP/s14_audit.err"
RELEASE_VERSION="MH2p_CN_VWG36_P2878" \
    REGION="CN" OEM="VW" TYPE="G36" RELEASE_TYPE="P" SOFTWARE_VERSION="2878" \
    MEDIA_PATH="$S14/usb" \
    MOD_PATH="$S14/usb/Mods/VW_ShopAudit/Update" \
    AUDIT_APP_ROOT="$S14/app" \
    AUDIT_OTA_ROOT="$S14/ota" \
    AUDIT_SYSTEM_ROOT="$S14/sys" \
    AUDIT_PERSIST_ROOT="$S14/persist_new" \
    AUDIT_CRASH_ROOT="$S14/crash" \
    AUDIT_MISC_ROOT="$S14/misc1" \
    AUDIT_SWUP_ROOT="$S14/swup" \
    AUDIT_SKIP_MOUNT=1 \
    sh "$AUDIT_SH" >/dev/null 2>"$AUDIT14_ERR"
RPT14="$S14/usb/ShopAudit/audit_1/REPORT.txt"
[ -f "$RPT14" ] || fail "S14 REPORT.txt not generated"
[ ! -s "$AUDIT14_ERR" ] || fail "S14 VW_ShopAudit wrote stderr: $(cat "$AUDIT14_ERR")"
grep -q "dio_manager.real" "$RPT14" || fail "S14 missing dio_manager.real listing"
grep -q "dio_manager companion file(s) detected" "$RPT14" || fail "S14 missing companion file warning"
grep -q "compare(dio_manager vs dio_manager.real): DIFFERENT" "$RPT14" || fail "S14 missing cmp DIFFERENT line"
grep -q "cksum dio_manager.real" "$RPT14" || fail "S14 missing cksum line"
grep -q "dio_manager size unusually small" "$RPT14" || fail "S14 missing small dio_manager warning"
grep -q "bundles.properties slot 97 occupied by third-party bundle" "$RPT14" || fail "S14 missing slot 97 warning"

# 同步核验 Issue #39：dio_manager 与 dio_manager.org 同内容时输出 IDENTICAL + cksum
rm -f "$S14/app/eso/bin/apps/dio_manager.real"
mk_elf "$S14/app/eso/bin/apps/dio_manager" 958480 "IDENTICAL_STOCK"
cp "$S14/app/eso/bin/apps/dio_manager" "$S14/app/eso/bin/apps/dio_manager.org"
RELEASE_VERSION="MH2p_CN_VWG36_P2878" \
    REGION="CN" OEM="VW" TYPE="G36" RELEASE_TYPE="P" SOFTWARE_VERSION="2878" \
    MEDIA_PATH="$S14/usb" \
    MOD_PATH="$S14/usb/Mods/VW_ShopAudit/Update" \
    AUDIT_APP_ROOT="$S14/app" \
    AUDIT_OTA_ROOT="$S14/ota" \
    AUDIT_SYSTEM_ROOT="$S14/sys" \
    AUDIT_PERSIST_ROOT="$S14/persist_new" \
    AUDIT_CRASH_ROOT="$S14/crash" \
    AUDIT_MISC_ROOT="$S14/misc1" \
    AUDIT_SWUP_ROOT="$S14/swup" \
    AUDIT_SKIP_MOUNT=1 \
    sh "$AUDIT_SH" >/dev/null 2>"$AUDIT14_ERR"
RPT14B="$S14/usb/ShopAudit/audit_2/REPORT.txt"
[ ! -s "$AUDIT14_ERR" ] || fail "S14b VW_ShopAudit wrote stderr: $(cat "$AUDIT14_ERR")"
grep -q "compare(dio_manager vs dio_manager.org): IDENTICAL" "$RPT14B" || fail "S14b missing IDENTICAL compare"
grep -q "cksum dio_manager.org" "$RPT14B" || fail "S14b missing cksum dio_manager.org"

# 同步核验 QNX RAM disk 缺失 cmp 时的 cksum 回退路径（绝不能误报 DIFFERENT）
NOCMP_BIN="$TMP/nocmp_bin"
mkdir -p "$NOCMP_BIN"
for tool in sh ksh awk dd ls mkdir cp rm cat grep cksum sync touch uname mount chmod; do
    _tp=$(command -v "$tool" 2>/dev/null || true)
    [ -n "$_tp" ] && [ -x "$_tp" ] && ln -sf "$_tp" "$NOCMP_BIN/$tool"
done
PATH="$NOCMP_BIN" \
    RELEASE_VERSION="MH2p_CN_VWG36_P2878" \
    REGION="CN" OEM="VW" TYPE="G36" RELEASE_TYPE="P" SOFTWARE_VERSION="2878" \
    MEDIA_PATH="$S14/usb" \
    MOD_PATH="$S14/usb/Mods/VW_ShopAudit/Update" \
    AUDIT_APP_ROOT="$S14/app" \
    AUDIT_OTA_ROOT="$S14/ota" \
    AUDIT_SYSTEM_ROOT="$S14/sys" \
    AUDIT_PERSIST_ROOT="$S14/persist_new" \
    AUDIT_CRASH_ROOT="$S14/crash" \
    AUDIT_MISC_ROOT="$S14/misc1" \
    AUDIT_SWUP_ROOT="$S14/swup" \
    AUDIT_SKIP_MOUNT=1 \
    sh "$AUDIT_SH" >/dev/null 2>"$AUDIT14_ERR"
RPT14C="$S14/usb/ShopAudit/audit_3/REPORT.txt"
[ ! -s "$AUDIT14_ERR" ] || fail "S14c (no-cmp) VW_ShopAudit wrote stderr: $(cat "$AUDIT14_ERR")"
grep -q "compare(dio_manager vs dio_manager.org): IDENTICAL (cksum+size match, cmp unavailable)" "$RPT14C" || fail "S14c (no-cmp) failed cksum fallback or falsely reported DIFFERENT!"
pass "VW_ShopAudit dio_manager.real + slot 97 + cmp/cksum (DIFFERENT, IDENTICAL & no-cmp fallback) verified"

# ==============================================================================
# Scenario 15: 两层叠包（91B 非 ELF servicemgrmibhigh_orgapp + 原厂 ELF servicemgrmibhigh0）
#              安全接管、幂等、安全回滚（绝不删 servicemgrmibhigh0）及异常中止保护防半接管（Issue #43）
# ==============================================================================
S15="$TMP/s15"
mkdir -p "$S15/app/eso/bin/apps" "$S15/app/eso/hmi/lsd" "$S15/app/root/.ssh" \
         "$S15/ota/modkit" "$S15/persist_new" "$S15/usb/Mods/VW_ShopTakeover/Update"
printf '#!/bin/ksh\n/mnt/app/eso/bin/servicemgrmibhigh_orgapp &\n' > "$S15/app/eso/bin/servicemgrmibhigh"
printf '#!/bin/ksh\n# stacked 91B wrapper\n/mnt/app/eso/bin/servicemgrmibhigh0 "$@"\n' > "$S15/app/eso/bin/servicemgrmibhigh_orgapp"
mk_elf "$S15/app/eso/bin/servicemgrmibhigh0" 493000 "STOCK_ENTRY0_STACKED"
mk_elf "$S15/app/eso/bin/apps/dio_manager" 109456 "SHOP_DIO_STACKED"
mk_elf "$S15/app/eso/bin/apps/dio_manager.org" 958480 "STOCK_DIO_STACKED"
printf 'ssh-rsa AAAA_SHOP_KEY rsa-key-20210318\n' > "$S15/app/root/.ssh/authorized_keys"
printf '#!/bin/ksh\nexec /mnt/app/eso/bin/servicemgrmibhigh0 "$@"\n' > "$S15/persist_new/servicemgrmibhigh.sh"

# 15a) 先测试真正异常中止（缺 dio_manager.org）时 abort_safe 必须清理 staged servicemgrmibhigh.sh 防止半接管
mv "$S15/app/eso/bin/apps/dio_manager.org" "$S15/dio_org_hold"
OUT15A=$(RELEASE_VERSION="MH2p_CN_VWG36_P2878" \
    MEDIA_PATH="$S15/usb" \
    MOD_PATH="$S15/usb/Mods/VW_ShopTakeover/Update" \
    TAKEOVER_APP_ROOT="$S15/app" \
    TAKEOVER_OTA_ROOT="$S15/ota" \
    TAKEOVER_PERSIST_ROOT="$S15/persist_new" \
    TAKEOVER_SKIP_MOUNT=1 \
    sh "$TAKEOVER_SH")
echo "$OUT15A" | grep -q "safety guard: removed staged" || fail "S15a abort_safe did not remove staged servicemgrmibhigh.sh"
[ ! -f "$S15/persist_new/servicemgrmibhigh.sh" ] || fail "S15a staged servicemgrmibhigh.sh still exists after abort"
[ ! -f "$S15/usb/ShopBackup/orig/MANIFEST.txt" ] || fail "S15a should not write backup on preflight abort"

# 15b) 补回 dio_manager.org 与 staged servicemgrmibhigh.sh，执行两层叠包正常接管
mv "$S15/dio_org_hold" "$S15/app/eso/bin/apps/dio_manager.org"
printf '#!/bin/ksh\nexec /mnt/app/eso/bin/servicemgrmibhigh0 "$@"\n' > "$S15/persist_new/servicemgrmibhigh.sh"
OUT15B=$(RELEASE_VERSION="MH2p_CN_VWG36_P2878" \
    MEDIA_PATH="$S15/usb" \
    MOD_PATH="$S15/usb/Mods/VW_ShopTakeover/Update" \
    TAKEOVER_APP_ROOT="$S15/app" \
    TAKEOVER_OTA_ROOT="$S15/ota" \
    TAKEOVER_PERSIST_ROOT="$S15/persist_new" \
    TAKEOVER_SKIP_MOUNT=1 \
    sh "$TAKEOVER_SH")
echo "$OUT15B" | grep -q "detected two-layer stacked shop entry" || fail "S15b did not detect two-layer stacked entry"
[ -f "$S15/persist_new/servicemgrmibhigh.sh" ] || fail "S15b staged servicemgrmibhigh.sh unexpectedly removed on success"
grep -q "STACKED_TWO_LAYER=1" "$S15/usb/ShopBackup/orig/MANIFEST.txt" || fail "S15b manifest missing STACKED_TWO_LAYER=1"
[ -f "$S15/usb/ShopBackup/orig/servicemgrmibhigh_orgapp" ] || fail "S15b missing backup of servicemgrmibhigh_orgapp"
cmp -s "$S15/app/eso/bin/apps/dio_manager" "$S15/app/eso/bin/apps/dio_manager.org" || fail "S15b dio_manager not restored"
! grep -q "rsa-key-20210318" "$S15/app/root/.ssh/authorized_keys" || fail "S15b shop key not removed"
[ "$(dd if="$S15/app/eso/bin/servicemgrmibhigh0" bs=1 skip=1 count=3 2>/dev/null)" = "ELF" ] || fail "S15b servicemgrmibhigh0 corrupted"

# 模拟后续 modkit_install.sh 覆盖 servicemgrmibhigh 为标准 ModKit 入口
printf '#!/bin/ksh\n/mnt/ota/modkit/modkit_persist.sh &\n/mnt/app/eso/bin/servicemgrmibhigh0 "$@"\n' > "$S15/app/eso/bin/servicemgrmibhigh"
touch "$S15/ota/modkit/modkit_persist.sh"

# 15c) 执行两层叠包回滚：必须保留原厂 ELF servicemgrmibhigh0，并移除 staged servicemgrmibhigh.sh 阻止 modkit 覆写
rm -rf "$S15/usb/Mods/VW_ShopTakeover"
mkdir -p "$S15/usb/Mods/VW_ShopRollback/Update"
printf '#!/bin/ksh\nexec /mnt/app/eso/bin/servicemgrmibhigh0 "$@"\n' > "$S15/persist_new/servicemgrmibhigh.sh"
OUT15C=$(RELEASE_VERSION="MH2p_CN_VWG36_P2878" \
    MEDIA_PATH="$S15/usb" \
    MOD_PATH="$S15/usb/Mods/VW_ShopRollback/Update" \
    TAKEOVER_APP_ROOT="$S15/app" \
    TAKEOVER_OTA_ROOT="$S15/ota" \
    TAKEOVER_PERSIST_ROOT="$S15/persist_new" \
    TAKEOVER_SKIP_MOUNT=1 \
    sh "$ROLLBACK_SH")
echo "$OUT15C" | grep -q "two-layer rollback: preserving stock ELF" || fail "S15c missing two-layer rollback log"
echo "$OUT15C" | grep -q "error: servicemgrmibhigh.sh not found" || fail "S15c missing accurate two-layer expected log note"
[ -f "$S15/app/eso/bin/servicemgrmibhigh0" ] || fail "S15c MUST NOT delete stock ELF servicemgrmibhigh0 on two-layer rollback!"
[ "$(dd if="$S15/app/eso/bin/servicemgrmibhigh0" bs=1 skip=1 count=3 2>/dev/null)" = "ELF" ] || fail "S15c servicemgrmibhigh0 lost ELF"
[ ! -f "$S15/persist_new/servicemgrmibhigh.sh" ] || fail "S15c staged servicemgrmibhigh.sh not removed on two-layer rollback"
[ ! -f "$S15/ota/modkit/modkit_persist.sh" ] || fail "S15c modkit_persist.sh not removed"
grep -q "servicemgrmibhigh_orgapp" "$S15/app/eso/bin/servicemgrmibhigh" || fail "S15c servicemgrmibhigh script not restored"
cmp -s "$S15/app/eso/bin/apps/dio_manager" "$S15/usb/ShopBackup/orig/dio_manager" || fail "S15c shop dio_manager not restored"

# 15d) 两层叠包车机同时放入 VW_ShopTakeover + VW_ShopRollback：双方均必须触发 abort_safe 清理 staged servicemgrmibhigh.sh
mkdir -p "$S15/usb/Mods/VW_ShopTakeover/Update" "$S15/usb/Mods/VW_ShopRollback/Update"
printf '#!/bin/ksh\nexec /mnt/app/eso/bin/servicemgrmibhigh0 "$@"\n' > "$S15/persist_new/servicemgrmibhigh.sh"
OUT15D1=$(RELEASE_VERSION="MH2p_CN_VWG36_P2878" \
    MEDIA_PATH="$S15/usb" \
    MOD_PATH="$S15/usb/Mods/VW_ShopTakeover/Update" \
    TAKEOVER_APP_ROOT="$S15/app" \
    TAKEOVER_OTA_ROOT="$S15/ota" \
    TAKEOVER_PERSIST_ROOT="$S15/persist_new" \
    TAKEOVER_SKIP_MOUNT=1 \
    sh "$TAKEOVER_SH")
echo "$OUT15D1" | grep -q "DO NOT place VW_ShopTakeover and VW_ShopRollback" || fail "S15d1 dual-mod guard did not trigger"
[ ! -f "$S15/persist_new/servicemgrmibhigh.sh" ] || fail "S15d1 Takeover dual-mod abort did NOT remove staged servicemgrmibhigh.sh!"
printf '#!/bin/ksh\nexec /mnt/app/eso/bin/servicemgrmibhigh0 "$@"\n' > "$S15/persist_new/servicemgrmibhigh.sh"
OUT15D2=$(RELEASE_VERSION="MH2p_CN_VWG36_P2878" \
    MEDIA_PATH="$S15/usb" \
    MOD_PATH="$S15/usb/Mods/VW_ShopRollback/Update" \
    TAKEOVER_APP_ROOT="$S15/app" \
    TAKEOVER_OTA_ROOT="$S15/ota" \
    TAKEOVER_PERSIST_ROOT="$S15/persist_new" \
    TAKEOVER_SKIP_MOUNT=1 \
    sh "$ROLLBACK_SH")
echo "$OUT15D2" | grep -q "DO NOT place VW_ShopTakeover and VW_ShopRollback" || fail "S15d2 dual-mod guard did not trigger"
[ ! -f "$S15/persist_new/servicemgrmibhigh.sh" ] || fail "S15d2 Rollback dual-mod abort did NOT remove staged servicemgrmibhigh.sh!"

# 15e) 未接管的两层叠包车机误放 VW_ShopRollback（无备份清单）：必须清理 staged servicemgrmibhigh.sh
rm -rf "$S15/usb/Mods/VW_ShopTakeover" "$S15/usb/ShopBackup"
printf '#!/bin/ksh\nexec /mnt/app/eso/bin/servicemgrmibhigh0 "$@"\n' > "$S15/persist_new/servicemgrmibhigh.sh"
OUT15E=$(RELEASE_VERSION="MH2p_CN_VWG36_P2878" \
    MEDIA_PATH="$S15/usb" \
    MOD_PATH="$S15/usb/Mods/VW_ShopRollback/Update" \
    TAKEOVER_APP_ROOT="$S15/app" \
    TAKEOVER_OTA_ROOT="$S15/ota" \
    TAKEOVER_PERSIST_ROOT="$S15/persist_new" \
    TAKEOVER_SKIP_MOUNT=1 \
    sh "$ROLLBACK_SH")
echo "$OUT15E" | grep -q "safety guard: removed staged" || fail "S15e Rollback missing-manifest abort_safe did not trigger"
[ ! -f "$S15/persist_new/servicemgrmibhigh.sh" ] || fail "S15e Rollback missing-manifest did NOT remove staged servicemgrmibhigh.sh!"

# 15f) 原厂 ELF servicemgrmibhigh（无 servicemgrmibhigh0）但 dio_manager 异常小时：abort_safe 也必须清理 staged servicemgrmibhigh.sh
S15F="$TMP/s15f"
mkdir -p "$S15F/app/eso/bin/apps" "$S15F/ota" "$S15F/persist_new" "$S15F/usb/Mods/VW_ShopTakeover/Update"
mk_elf "$S15F/app/eso/bin/servicemgrmibhigh" 493000 "STOCK_ENTRY_ELF"
mk_elf "$S15F/app/eso/bin/apps/dio_manager" 109456 "SMALL_DIO"
printf '#!/bin/ksh\nexec /mnt/app/eso/bin/servicemgrmibhigh0 "$@"\n' > "$S15F/persist_new/servicemgrmibhigh.sh"
OUT15F=$(RELEASE_VERSION="MH2p_CN_VWG36_P2878" \
    MEDIA_PATH="$S15F/usb" \
    MOD_PATH="$S15F/usb/Mods/VW_ShopTakeover/Update" \
    TAKEOVER_APP_ROOT="$S15F/app" \
    TAKEOVER_OTA_ROOT="$S15F/ota" \
    TAKEOVER_PERSIST_ROOT="$S15F/persist_new" \
    TAKEOVER_SKIP_MOUNT=1 \
    sh "$TAKEOVER_SH")
echo "$OUT15F" | grep -q "unexpected state - servicemgrmibhigh is stock ELF" || fail "S15f unexpected state abort did not trigger"
[ ! -f "$S15F/persist_new/servicemgrmibhigh.sh" ] || fail "S15f stock-ELF abort_safe did NOT remove staged servicemgrmibhigh.sh!"
pass "Two-layer stacked VW_ShopTakeover + VW_ShopRollback (all abort_safe paths, backup, takeover, rollback preserving servicemgrmibhigh0) verified"

# ==============================================================================
# Scenario 16: VW_ShopAudit 检出两层叠包（非 ELF servicemgrmibhigh_orgapp + 原厂 ELF servicemgrmibhigh0）
# ==============================================================================
S16="$TMP/s16"
mkdir -p "$S16/app/eso/bin/apps" "$S16/ota" "$S16/sys/etc/eso/production" \
         "$S16/persist_new" "$S16/crash" "$S16/misc1" "$S16/swup" \
         "$S16/usb/Mods/VW_ShopAudit/Update"
printf '#!/bin/ksh\n/mnt/app/eso/bin/servicemgrmibhigh_orgapp &\n' > "$S16/app/eso/bin/servicemgrmibhigh"
printf '#!/bin/ksh\n/mnt/app/eso/bin/servicemgrmibhigh0 "$@"\n' > "$S16/app/eso/bin/servicemgrmibhigh_orgapp"
mk_elf "$S16/app/eso/bin/servicemgrmibhigh0" 493000 "STOCK_ENTRY0_AUDIT"
mk_elf "$S16/app/eso/bin/apps/dio_manager" 958480 "STOCK_DIO_AUDIT"
AUDIT16_ERR="$S16/audit16.err"
RELEASE_VERSION="MH2p_CN_VWG36_P2878" \
    REGION="CN" OEM="VW" TYPE="G36" RELEASE_TYPE="P" SOFTWARE_VERSION="2878" \
    MEDIA_PATH="$S16/usb" \
    MOD_PATH="$S16/usb/Mods/VW_ShopAudit/Update" \
    AUDIT_APP_ROOT="$S16/app" \
    AUDIT_OTA_ROOT="$S16/ota" \
    AUDIT_SYSTEM_ROOT="$S16/sys" \
    AUDIT_PERSIST_ROOT="$S16/persist_new" \
    AUDIT_CRASH_ROOT="$S16/crash" \
    AUDIT_MISC_ROOT="$S16/misc1" \
    AUDIT_SWUP_ROOT="$S16/swup" \
    AUDIT_SKIP_MOUNT=1 \
    sh "$AUDIT_SH" >/dev/null 2>"$AUDIT16_ERR"
RPT16="$S16/usb/ShopAudit/audit_1/REPORT.txt"
[ -f "$RPT16" ] || fail "S16 REPORT.txt not generated"
[ ! -s "$AUDIT16_ERR" ] || fail "S16 VW_ShopAudit wrote stderr: $(cat "$AUDIT16_ERR")"
grep -q "servicemgrmibhigh_orgapp: NOT ELF" "$RPT16" || fail "S16 missing servicemgrmibhigh_orgapp NOT ELF line"
grep -q "two-layer stacked entry: servicemgrmibhigh_orgapp is non-ELF while servicemgrmibhigh0 is stock ELF" "$RPT16" || fail "S16 missing two-layer stacked warning"
grep -q -- "-- servicemgrmibhigh_orgapp content" "$S16/usb/ShopAudit/audit_1/01_boot_entry.txt" || fail "S16 missing sanitized dump of non-ELF servicemgrmibhigh_orgapp"
pass "VW_ShopAudit two-layer stacked entry detection, warning & sanitized dump verified"

echo ""
echo "ALL 16 SANDBOX SCENARIOS PASSED!"
