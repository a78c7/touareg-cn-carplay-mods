#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
# 有线网卡直连车机：检查、备份、安装、自动检测、一键退回。
#
#   tools/wired_update.sh check            只读检查：车上装了什么、版本、空间、哪些文件会换（不写车机）
#   tools/wired_update.sh install --yes    备份到电脑，上传并逐个核对，一起替换，重启，再自动检测
#   tools/wired_update.sh verify           只读检测；加 --ac 会把空调开关拨一下再拨回来
#   tools/wired_update.sh rollback --yes   用电脑上的备份换回安装前的文件，重启，再检测
#
# 只更新车上已经装过的模块，不改设置、不动 bundles.properties、开机程序和原车文件。
# macOS 连接 D-Link DUB-E100 时会自动尝试后台拉起 axbridge（若无免密 sudo 需提前授权），并请拔掉有线 CarPlay。在 macOS 自带的 bash 3.2 上可用。
set -u
cd "$(dirname "$0")/.." || exit 1
VER=$(cat tools/VERSION)
MODS="USB/未选模块"
HOST=${WIRED_HOST:-172.16.250.248}
PORT=2012
SSH=${WIRED_SSH:-ssh}
STORE=${WIRED_STORE:-$HOME/touareg-wired-backup}
BOOT_WAIT=${WIRED_BOOT_WAIT:-240}

APPS=/mnt/app/eso/bin/apps
JARS=/mnt/app/eso/hmi/lsd/jars
PERSIST=/mnt/ota/modkit/Mods
# 车机路径|权限|本地文件
TARGETS="$JARS/VWClusterNav_v6.jar|644|$MODS/VW_HUD_2_ClusterNav/Update/VWClusterNav_v6.jar
$APPS/cluster/cl_probe.so|755|$MODS/VW_HUD_3_CarPlayCluster/Update/cl_probe.so
$APPS/cluster/clusterd|755|$MODS/VW_HUD_3_CarPlayCluster/Update/clusterd
$APPS/cluster/cl_render|755|$MODS/VW_HUD_3_CarPlayCluster/Update/cl_render
$APPS/wifi_dev/touareg_netd|755|$MODS/VW_WiFi_Dev/Update/touareg_netd
$JARS/VWVoiceClimate.jar|644|$MODS/VW_VoiceClimate/Update/VWVoiceClimate.jar
/mnt/app/eso/bin/vw_homekit|755|$MODS/VW_VoiceClimate/Update/vw_homekit
$JARS/VWPopupFilter.jar|644|$MODS/VW_NoBtAuthPopup/Update/VWPopupFilter.jar
$APPS/carlife_mod/carlife_probe.so|755|$MODS/VW_FullScreenCarLife/Update/carlife_probe.so
$PERSIST/VW_HUD_2_ClusterNav/Persist/install.sh|755|$MODS/VW_HUD_2_ClusterNav/Persist/install.sh
$PERSIST/VW_HUD_3_CarPlayCluster/Persist/install.sh|755|$MODS/VW_HUD_3_CarPlayCluster/Persist/install.sh
$PERSIST/VW_WiFi_Dev/Persist/install.sh|755|$MODS/VW_WiFi_Dev/Persist/install.sh"
# v25.4.3 的无线控制台开机脚本和本版只差注释与日志文字，不为它写一次闪存
SAME_ENOUGH=f83901e40603e8be7612e9b6f0dea7b06fde5ed1b192aa6ba00ce5fccf40287b
VERFILE=$APPS/wifi_dev/ota_version
# 只备份、不替换；装完核对它们没有变
WATCHED="$APPS/cluster/dash.conf
$APPS/cluster/cl.conf
/mnt/app/eso/hmi/lsd/config/bundles.properties
/mnt/system/etc/eso/production/smartphone_integrator.json"

say() { printf '%s\n' "$*"; }
die() { say "停止：$*" >&2; exit 1; }
sha() { if command -v shasum >/dev/null 2>&1; then shasum -a 256; else sha256sum; fi | awk '{print $1}'; }

KEY=${WIRED_KEY:-}
if [ -z "$KEY" ]; then
    for k in "$HOME/touareg/ssh/mh2p.key" "$HOME/.ssh/mh2p.key" "$HOME/.ssh/touareg_ed25519" \
             "$HOME/Desktop/途锐无线SSH密钥/touareg_ed25519"; do
        [ -f "$k" ] && { KEY=$k; break; }
    done
fi
TMP=$(mktemp -d "${TMPDIR:-/tmp}/wired.XXXXXX") || exit 1
TUNNEL=""
cleanup() { [ -n "$TUNNEL" ] && kill "$TUNNEL" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT

OPTS=(-i "$KEY" -p "$PORT" -o ConnectTimeout=6 -o ServerAliveInterval=5 -o ServerAliveCountMax=3
      -o BatchMode=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR
      -o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa)
car() { "$SSH" "${OPTS[@]}" "root@$HOST" "$@"; }
carsh() {
    {
        printf 'export PATH="/mnt/app/armle/bin:/mnt/app/armle/usr/bin:$PATH"\n'
        cat
    } | car '/bin/ksh -s'
}
port_open() {
    if command -v nc >/dev/null 2>&1; then
        nc -z -w 1 "$1" "$2" >/dev/null 2>&1
    elif command -v python3 >/dev/null 2>&1; then
        python3 -c 'import socket,sys; s=socket.create_connection((sys.argv[1],int(sys.argv[2])),1); s.close()' "$1" "$2" >/dev/null 2>&1
    else
        (exec 3<>"/dev/tcp/$1/$2") >/dev/null 2>&1
    fi
}
# 取回一个文件。先问车机文件多大，收到的字节数对不上就算失败，断线不会被当成空文件。
fetch() {
    local want got
    want=$(car "ls -l '$1'" 2>/dev/null </dev/null | awk '{print $5; exit}')
    [ -n "$want" ] || return 1
    car "cat '$1'" > "$2" </dev/null || return 1
    got=$(wc -c < "$2" | awk '{print $1}')
    [ "$got" = "$want" ]
}

ensure_axbridge() {
    # 使用自定义 WIRED_SSH 测试桩、非默认有线地址或非 macOS 环境时直接跳过
    [ -z "${WIRED_SSH:-}" ] || return 0
    [ "$HOST" = "172.16.250.248" ] || return 0
    [ "$(uname -s)" = "Darwin" ] || return 0
    port_open "$HOST" "$PORT" && return 0
    if pgrep -x axbridge >/dev/null 2>&1; then
        return 0
    fi
    local ax_bin="" cand
    for cand in "${WIRED_AXBRIDGE:-}" "$HOME/touareg/axbridge/axbridge" "tools/axbridge/axbridge"; do
        [ -n "$cand" ] && [ -x "$cand" ] && { ax_bin=$cand; break; }
    done
    [ -n "$ax_bin" ] || return 0
    if sudo -n true 2>/dev/null; then
        say "正在后台启动 macOS 网卡驱动 (axbridge)..."
        sudo -n "$ax_bin" >/tmp/axbridge_wired.log 2>&1 </dev/null &
        local w=0
        while [ "$w" -lt 4 ]; do
            sleep 1
            port_open "$HOST" "$PORT" && return 0
            w=$((w + 1))
        done
    else
        say "提示：检测到本机 ${ax_bin}，但当前无免密 sudo 权限，无法自动后台启动；请由调试环境授权拉起 axbridge 后重试。"
    fi
}

need_link() {
    [ -n "$KEY" ] && [ -f "$KEY" ] || die "找不到车机 SSH 私钥（用 WIRED_KEY=路径 指定）"
    ensure_axbridge
    car true </dev/null 2>"$TMP/err" && return
    die "连不上车机 $HOST:${PORT}。请确认 USB 网卡两端插好、车机已通电亮屏、已拔掉有线 CarPlay，且网卡驱动 axbridge 正常连接。$(cat "$TMP/err")"
}

# 读取状态，全程只读
survey() {
    carsh > "$TMP/survey" <<'EOF' || die "读取车机状态失败"
[ -d /mnt/app/eso ] && echo "app=1"
[ -d /mnt/ota/modkit ] && echo "ota=1"
[ -e /mnt/app/eso/bin/apps/.ota_pending ] && echo "ota_pending=1"
[ -e /mnt/app/eso/bin/apps/cluster/.usb_install_pending ] && echo "usb_pending=1"
[ -e /mnt/app/eso/bin/apps/cluster/safe_mode ] && echo "safe_mode=1"
for f in /tmp/vw_hmi_safe_mode /tmp/vw_dio_safe_mode /tmp/vw_cluster_safe_mode; do [ -e $f ] && echo "fuse=$f"; done
[ -f /mnt/app/eso/bin/apps/wifi_dev/ota_version ] && echo "ver=$(cat /mnt/app/eso/bin/apps/wifi_dev/ota_version)"
df -k /mnt/app 2>/dev/null | awk '$NF ~ /^\/mnt\/app\/?$/ && $(NF-2) ~ /^[0-9]+$/ { print "free_kb=" $(NF-2); exit }'
[ -d /mnt/ota ] && df -k /mnt/ota 2>/dev/null | awk '$NF ~ /^\/mnt\/ota\/?$/ && $(NF-2) ~ /^[0-9]+$/ { print "ota_free_kb=" $(NF-2); exit }'
[ -f /tmp/dash.state ] && awk '{ for (i=1;i<=NF;i++) if ($i ~ /^(gm|rspd|spd)=/) print $i }' /tmp/dash.state
exit 0
EOF
    grep -q '^app=1' "$TMP/survey" || die "车机 /mnt/app 没有挂载，状态不正常"
}
sv() { sed -n "s/^$1=//p" "$TMP/survey" | head -1; }

# 比对车上和本地文件：生成 $TMP/plan（要换的）和 $TMP/current（车上现有的摘要）
compare() {
    : > "$TMP/plan"; : > "$TMP/current"
    mkdir -p "$TMP/car"
    local path mode src n=0 have want
    printf '%s\n' "$TARGETS" > "$TMP/targets"
    car "for f in $(awk -F'|' '{printf "%s ", $1}' "$TMP/targets"); do [ -f \$f ] && echo \$f; done; exit 0" \
        > "$TMP/present" </dev/null || die "读取车机文件列表失败"
    while IFS='|' read -r path mode src; do
        [ -s "$src" ] || die "本地缺少 $src"
        n=$((n + 1))
        grep -qx "$path" "$TMP/present" || { say "  未装  $path"; continue; }
        fetch "$path" "$TMP/car/$n" || die "读取 $path 不完整，请重试"
        have=$(sha < "$TMP/car/$n"); want=$(sha < "$src")
        printf '%s|%s|%s|%s\n' "$path" "$mode" "$have" "$n" >> "$TMP/current"
        if [ "$have" = "$want" ]; then say "  相同  $path"
        elif [ "$have" = "$SAME_ENOUGH" ]; then say "  不换  ${path}（只差注释）"
        else say "  要换  $path"; printf '%s|%s|%s\n' "$path" "$mode" "$src" >> "$TMP/plan"; fi
    done < "$TMP/targets"
}

do_check() {
    need_link; survey
    say "车上版本：$(sv ver | grep . || echo 未记录)；要装的版本：$VER"
    say "剩余空间：/mnt/app $(sv free_kb | grep . || echo 未知) KB，/mnt/ota $(sv ota_free_kb | grep . || echo 未知) KB；挡位代码：$(sv gm | grep . || echo 未知)（1 是 P）"
    grep -E '^(ota_pending|usb_pending|safe_mode|fuse)=' "$TMP/survey" | sed 's/^/  注意：/'
    compare
    say "共 $(awk 'END{print NR+0}' "$TMP/plan") 个文件要换。车机没有被写入。"
}

guard_write() {
    [ -z "$(sv ota_pending)$(sv usb_pending)" ] || die "车上有没做完的升级，先用手机控制台或 U 盘处理完"
    awk -F= '($1=="rspd"||$1=="spd") && $2+0 > 1 {exit 1}' "$TMP/survey" || die "车在动，停稳挂 P 再装"
    case "$(sv gm)" in ''|1) ;; *) die "挡位不在 P" ;; esac
}

# 任何写入失败后的尽最大努力清理：删掉临时 .wired-new、刷盘并挂回只读，绝不把闪存留在可写态
cleanup_push() {
    { say 'mount -uw /mnt/app 2>/dev/null'
      grep -q '^/mnt/ota/' "$1" && say 'mount -uw /mnt/ota 2>/dev/null'
      awk -F'|' '{print "rm -f '\''" $1 ".wired-new'\''"}' "$1"
      say 'sync'
      say 'mount -ur /mnt/app 2>/dev/null'
      say 'mount -ur /mnt/ota 2>/dev/null'
      say 'exit 0'; } | carsh >/dev/null 2>&1 || true
}

# 把 $1（车机路径|权限|本地文件）全部上传成临时文件并读回核对，全部对上才一起改名
push_all() {
    local list=$1 path mode src need_app=0 need_ota=0 free ota_free sz
    while IFS='|' read -r path mode src; do
        sz=$(wc -c < "$src" | awk '{print $1}')
        case "$path" in
            /mnt/ota/*) need_ota=$((need_ota + sz / 1024 + 4)) ;;
            *)          need_app=$((need_app + sz / 1024 + 4)) ;;
        esac
    done < "$list"
    if [ "$need_app" -gt 0 ]; then
        free=$(sv free_kb)
        [ -n "$free" ] || die "读不到车机 /mnt/app 剩余空间（df 输出异常），为安全起见停止写入"
        [ "$free" -ge $((need_app + 2048)) ] || die "车机 /mnt/app 空间不够：需要 $((need_app + 2048)) KB，只剩 $free KB"
    fi
    if [ "$need_ota" -gt 0 ]; then
        ota_free=$(sv ota_free_kb)
        [ -n "$ota_free" ] || die "读不到车机 /mnt/ota 剩余空间（df 输出异常），为安全起见停止写入"
        [ "$ota_free" -ge $((need_ota + 512)) ] || die "车机 /mnt/ota 空间不够：需要 $((need_ota + 512)) KB，只剩 $ota_free KB"
    fi
    { say 'mount -uw /mnt/app || exit 1'
      grep -q '^/mnt/ota/' "$list" && say 'mount -uw /mnt/ota || { mount -ur /mnt/app 2>/dev/null; exit 1; }'
      say 'exit 0'; } | carsh || die "车机分区不能写，什么都没有改"
    while IFS='|' read -r path mode src; do
        car "cat > '$path.wired-new'" < "$src" && fetch "$path.wired-new" "$TMP/back" &&
            [ "$(sha < "$TMP/back")" = "$(sha < "$src")" ] || {
            cleanup_push "$list"
            die "上传 $path 后读回核对不一致（已清理临时文件并挂回只读）。正在用的文件都没有动"
        }
        say "  已核对 $path"
    done < "$list"
    { say 'n=0'
      while IFS='|' read -r path mode src; do
          say "chmod $mode '$path.wired-new' && mv -f '$path.wired-new' '$path' && n=\$((n+1)) || { echo FAIL $path; sync; mount -ur /mnt/app 2>/dev/null; mount -ur /mnt/ota 2>/dev/null; exit 1; }"
      done < "$list"
      say 'sync; echo SWAPPED $n'; } | carsh > "$TMP/swap"
    if ! grep -q "^SWAPPED $(awk 'END{print NR}' "$list")\$" "$TMP/swap"; then
        cleanup_push "$list"
        cat "$TMP/swap"
        say "替换没有全部完成（已清理临时文件并挂回只读）。车机还没有重启，请立刻运行：tools/wired_update.sh rollback --yes"
        exit 1
    fi
}

# 崩溃计数基线：自我保护按「比基线多 3 次」判断，换新程序后从现在重新数，并清除陈旧 safe_mode
reset_baseline() {
    carsh <<'EOF'
mount -uw /mnt/app 2>/dev/null
D=/mnt/app/eso/bin/apps/cluster
if [ -d $D ]; then
    ls /mnt/crashlogs/java/* 2>/dev/null | awk 'END{print NR+0}' > $D/j9_base_crashes
    ls /mnt/crashlogs/core/dio_manager*.core.gz 2>/dev/null | awk 'END{print NR+0}' > $D/dio_base_cores
    ls /mnt/crashlogs/core/cl_render*.core.gz /mnt/crashlogs/core/clusterd*.core.gz 2>/dev/null | awk 'END{print NR+0}' > $D/render_base_cores
    rm -f $D/safe_mode
fi
W=/mnt/app/eso/bin/apps/wifi_dev
if [ -d $W ]; then
    ls /mnt/crashlogs/core/io-pkt-v6-hc*.core.gz 2>/dev/null | awk 'END{print NR+0}' > $W/iopkt_base_cores
fi
sync
mount -ur /mnt/app 2>/dev/null
mount -ur /mnt/ota 2>/dev/null
exit 0
EOF
}

reboot_car() {
    say "重启车机（一到两分钟，中控和仪表地图会黑一会儿，属正常）……"
    car ': > /tmp/.wired_reboot && sync && [ -e /tmp/.wired_reboot ]' </dev/null || die "重启前的标记写不进去，没有重启。请重试或手动重启车机"
    car 'echo gem-reset > /dev/ooc/system' </dev/null >/dev/null 2>&1
    local start elapsed poll_s=${WIRED_POLL_INTERVAL:-3}
    start=$(date +%s)
    while :; do
        sleep "$poll_s"
        ensure_axbridge
        # /tmp 在内存里，标记没了才说明真的重启过
        if car '[ ! -e /tmp/.wired_reboot ] && [ -d /mnt/app/eso ]' </dev/null >/dev/null 2>&1; then
            elapsed=$(($(date +%s) - start))
            say "车机已重启并连上（约 $elapsed 秒）"; return 0
        fi
        elapsed=$(($(date +%s) - start))
        [ "$elapsed" -lt "$BOOT_WAIT" ] || break
    done
    say "等了 $BOOT_WAIT 秒没有连上。先看中控是否已正常；若 USB 网卡重新上电导致 axbridge 断开，需重新拉起 axbridge 后再运行 verify。"
    return 1
}

save_backup() {
    local dir path mode have n f i=0
    dir=$STORE/$(date +%Y%m%d-%H%M%S)
    mkdir -p "$dir/files" "$dir/watched" || die "电脑上建不了备份目录 $dir"
    while IFS='|' read -r path mode have n; do
        cp "$TMP/car/$n" "$dir/files/$n" && [ "$(sha < "$dir/files/$n")" = "$have" ] || die "备份 $path 失败"
        printf '%s|%s|%s|files/%s\n' "$path" "$mode" "$have" "$n" >> "$dir/manifest"
    done < "$TMP/current"
    if [ -n "$(sv ver)" ]; then sv ver > "$dir/ota_version"; fi
    for f in $WATCHED; do
        i=$((i + 1))
        car "[ -f '$f' ]" </dev/null || continue
        fetch "$f" "$dir/watched/$i" || die "备份 $f 失败"
        printf '%s|%s|watched/%s\n' "$f" "$(sha < "$dir/watched/$i")" "$i" >> "$dir/watched.list"
    done
    cp "$TMP/survey" "$dir/survey.txt"
    printf '%s\n' "$dir" > "$TMP/newbackup"
    say "已备份 $(awk 'END{print NR}' "$dir/manifest") 个程序文件到 $dir"
}

# 已有的退回点还适用吗：车上每个文件要么是那次备份的，要么是那次装上去的
backup_still_valid() {
    local dir=$1 path mode have n
    [ -s "$dir/manifest" ] && [ -s "$dir/installed" ] || return 1
    while IFS='|' read -r path mode have n; do
        grep -q "^$path|.*|$have" "$dir/manifest" "$dir/installed" || return 1
    done < "$TMP/current"
}

set_version() {
    [ -n "$1" ] || { car "mount -uw /mnt/app && rm -f '$VERFILE'" </dev/null; return; }
    printf '%s\n' "$1" | car "mount -uw /mnt/app && cat > '$VERFILE.wired-new' && chmod 644 '$VERFILE.wired-new' && mv -f '$VERFILE.wired-new' '$VERFILE' || { rm -f '$VERFILE.wired-new'; exit 1; }"
}

do_install() {
    need_link; survey; say "对比车上和本版的文件："; compare
    if [ ! -s "$TMP/current" ]; then die "车上没有找到本项目的模块，首次安装请用 U 盘"; fi
    if [ ! -s "$TMP/plan" ]; then say "车上已经是这一版，不用装。"; return; fi
    if [ "$YES" != 1 ]; then say "以上「要换」的文件会被替换，然后重启车机。确认后加 --yes 再运行。"; return; fi
    guard_write
    local point="" path mode src
    [ -f "$STORE/current" ] && point=$(cat "$STORE/current")
    if [ -n "$point" ] && backup_still_valid "$point"; then say "沿用已有的退回点：$point"
    else
        save_backup; point=$(cat "$TMP/newbackup")
    fi
    # 先记下退回点再动车机：中途断开也能退回
    while IFS='|' read -r path mode src; do printf '%s|%s|%s\n' "$path" "$mode" "$(sha < "$src")"; done < "$TMP/plan" >> "$point/installed"
    printf '%s\n' "$point" > "$STORE/current" || die "记不下退回点"
    say "上传并核对："; push_all "$TMP/plan"
    grep -q "^$APPS/wifi_dev/touareg_netd|" "$TMP/current" && set_version "$VER"
    reset_baseline
    reboot_car && do_verify
}

do_rollback() {
    local point path mode have file
    point=${BACKUP_DIR:-}
    [ -n "$point" ] || point=$(cat "$STORE/current" 2>/dev/null) || die "没有找到备份（${STORE}）"
    [ -s "$point/manifest" ] || die "备份不完整：$point"
    : > "$TMP/back.list"
    : > "$TMP/rollback.expect"
    while IFS='|' read -r path mode have file; do
        [ "$(sha < "$point/$file")" = "$have" ] || die "电脑上的备份损坏：$path"
        printf '%s|%s|%s\n' "$path" "$mode" "$point/$file" >> "$TMP/rollback.expect"
        grep -q "^$path|" "$point/installed" && printf '%s|%s|%s\n' "$path" "$mode" "$point/$file" >> "$TMP/back.list"
    done < "$point/manifest"
    [ -s "$TMP/back.list" ] || die "这份备份之后没有装过东西，不需要退回"
    say "会用 $point 换回 $(awk 'END{print NR}' "$TMP/back.list") 个文件，然后重启车机。"
    if [ "$YES" != 1 ]; then say "确认后加 --yes 再运行。"; return; fi
    need_link; survey; guard_write
    push_all "$TMP/back.list"
    grep -q "^$APPS/wifi_dev/touareg_netd|" "$point/manifest" && set_version "$(cat "$point/ota_version" 2>/dev/null)"
    reset_baseline
    mv "$STORE/current" "$STORE/last-rolled-back" 2>/dev/null
    EXPECT=$TMP/rollback.expect
    VER=""
    reboot_car && do_verify
}

BAD=0
ok()   { say "  通过  $*"; }
bad()  { say "  失败  $*"; BAD=$((BAD + 1)); }
note() { say "  留意  $*"; }
has()  { grep -q "^$1|" "$TMP/now"; }
http() { curl -sS --noproxy '*' -m 8 "$@" 2>/dev/null; }

do_verify() {
    local path mode src t f h m point soft
    need_link; survey
    say "自动检测："
    : > "$TMP/now"
    if [ -n "${EXPECT:-}" ]; then cp "$EXPECT" "$TMP/expect"; else printf '%s\n' "$TARGETS" > "$TMP/expect"; fi
    m=0
    while IFS='|' read -r path mode src; do
        car "[ -f '$path' ]" </dev/null || continue
        fetch "$path" "$TMP/f" || { bad "读取 $path 不完整"; continue; }
        h=$(sha < "$TMP/f"); printf '%s|%s\n' "$path" "$h" >> "$TMP/now"
        if [ "$h" = "$(sha < "$src")" ] || { [ -z "${EXPECT:-}" ] && [ "$h" = "$SAME_ENOUGH" ]; }; then m=$((m + 1))
        else bad "$path 不是预期的版本"; fi
    done < "$TMP/expect"
    [ "$m" -gt 0 ] && ok "$m 个程序文件和预期完全一致"
    # 即使 EXPECT 仅含子集，也补齐车上所有已装模块清单，确保进程和接口检查不漏项
    printf '%s\n' "$TARGETS" > "$TMP/all_targets"
    car "for f in $(awk -F'|' '{printf "%s ", $1}' "$TMP/all_targets"); do [ -f \$f ] && echo \$f; done; exit 0" \
        > "$TMP/all_present" </dev/null || true
    while IFS= read -r path; do
        [ -n "$path" ] || continue
        has "$path" || printf '%s|present\n' "$path" >> "$TMP/now"
    done < "$TMP/all_present"
    point=$(cat "$STORE/current" 2>/dev/null || cat "$STORE/last-rolled-back" 2>/dev/null)
    if [ -n "$point" ] && [ -s "$point/watched.list" ]; then
        while IFS='|' read -r f h src; do
            if fetch "$f" "$TMP/f" && [ "$(sha < "$TMP/f")" = "$h" ]; then ok "没有变：${f##*/}"; else note "${f##*/} 和安装前不同（如果你在手机上改过设置，属正常）"; fi
        done < "$point/watched.list"
    fi

    # 开机后各程序陆续起来，最多等两分钟（按实际墙钟计时）
    local run_start run_wait=${WIRED_RUN_WAIT:-120}
    run_start=$(date +%s)
    while :; do
        carsh > "$TMP/run" <<'EOF'
pidin arg 2>/dev/null | awk '/[c]lusterd/{print "p=clusterd"} /[t]ouareg_netd/{print "p=touareg_netd"} /[v]w_homekit/{print "p=vw_homekit"} /[d]io_manager/{print "p=dio_manager"}'
for f in vwcn clusterd vw_voice_climate touareg_netd; do
    [ -f /tmp/$f.log ] && awk -v f=$f '/ start|started|listening/{print "log=" f " " $0}' /tmp/$f.log
done
[ -s /tmp/dash.state ] && echo "dash=1"
exit 0
EOF
        f=""
        has "$APPS/cluster/clusterd" && ! grep -q '^p=clusterd' "$TMP/run" && f="$f clusterd"
        has "$APPS/cluster/cl_probe.so" && ! grep -q '^p=dio_manager' "$TMP/run" && f="$f dio_manager"
        has "$APPS/wifi_dev/touareg_netd" && ! grep -q '^p=touareg_netd' "$TMP/run" && f="$f touareg_netd"
        has /mnt/app/eso/bin/vw_homekit && ! grep -q '^p=vw_homekit' "$TMP/run" && f="$f vw_homekit"
        # 日志会按大小截短，久开机后找不到启动行不等于没有运行，所以只当提醒
        soft=""
        has "$JARS/VWClusterNav_v6.jar" && ! grep -qE '^(log=vwcn .*started|dash=1)' "$TMP/run" && soft="$soft VWClusterNav"
        has "$JARS/VWVoiceClimate.jar" && ! grep -q '^log=vw_voice_climate .*listening on \*:' "$TMP/run" && soft="$soft VWVoiceClimate"
        [ -z "$f$soft" ] && break
        [ $(($(date +%s) - run_start)) -ge "$run_wait" ] && break
        sleep 5
    done
    if [ -z "$f" ]; then ok "已装的程序全部在运行"; else bad "没有运行：$f"; fi
    [ -z "$soft" ] || note "没有在日志里看到启动记录：$soft"
    if [ -n "$VER" ]; then
        for m in vwcn:VWClusterNav clusterd:clusterd; do
            grep -q "^log=${m%%:*} .*${m##*:} v" "$TMP/run" || continue
            if grep -q "^log=${m%%:*} .*$VER" "$TMP/run"; then ok "日志确认 ${m##*:} 运行的是 $VER"; else bad "日志里 ${m##*:} 不是 $VER"; fi
        done
    fi
    if grep -q '^dash=1' "$TMP/run"; then ok "车辆数据在更新"; elif has "$JARS/VWClusterNav_v6.jar"; then note "还没有车辆数据，点火后再查一次"; fi

    survey
    if grep -qE '^(safe_mode|fuse|ota_pending|usb_pending)=' "$TMP/survey"; then bad "安全模式或未完成标记：$(grep -E '^(safe_mode|fuse|ota_pending|usb_pending)=' "$TMP/survey" | tr '\n' ' ')"; else ok "没有触发安全模式"; fi
    carsh > "$TMP/crash" <<'EOF'
D=/mnt/app/eso/bin/apps/cluster
d() { [ -f "$D/$1" ] && b=$(cat "$D/$1") && [ -n "$b" ] && [ "$2" -gt "$b" ] && echo "$3 $(($2 - b))"; }
d j9_base_crashes "$(ls /mnt/crashlogs/java/* 2>/dev/null | awk 'END{print NR+0}')" Java
d dio_base_cores "$(ls /mnt/crashlogs/core/dio_manager*.core.gz 2>/dev/null | awk 'END{print NR+0}')" CarPlay
d render_base_cores "$(ls /mnt/crashlogs/core/cl_render*.core.gz /mnt/crashlogs/core/clusterd*.core.gz 2>/dev/null | awk 'END{print NR+0}')" 仪表
W=/mnt/app/eso/bin/apps/wifi_dev
if [ -f "$W/iopkt_base_cores" ]; then
    b=$(cat "$W/iopkt_base_cores")
    c=$(ls /mnt/crashlogs/core/io-pkt-v6-hc*.core.gz 2>/dev/null | awk 'END{print NR+0}')
    [ -n "$b" ] && [ "$c" -gt "$b" ] && echo "WiFi $((c - b))"
fi
echo END
EOF
    if ! grep -q '^END' "$TMP/crash"; then bad "读不到崩溃记录"
    elif [ "$(awk 'END{print NR}' "$TMP/crash")" = 1 ]; then ok "装好以后没有新的崩溃记录"
    else bad "新增崩溃：$(grep -v END "$TMP/crash" | tr '\n' ' ')"; fi

    check_http
    if [ "$BAD" = 0 ]; then say "自动检测全部通过。"; else say "有 $BAD 项失败。需要退回时运行：tools/wired_update.sh rollback --yes"; fi
    return "$BAD"
}

# 6001 和 8080 只对车内链路开放，所以借 SSH 从车机自己访问自己
check_http() {
    local voice=${WIRED_VOICE_URL:-http://127.0.0.1:16001} web=${WIRED_WEB_URL:-http://127.0.0.1:18080} r before after
    has "$APPS/wifi_dev/touareg_netd" || has "$JARS/VWVoiceClimate.jar" || return 0
    if [ -z "${WIRED_VOICE_URL:-}" ] || [ -z "${WIRED_WEB_URL:-}" ]; then
        "$SSH" "${OPTS[@]}" -o ExitOnForwardFailure=yes -N \
            -L 16001:127.0.0.1:6001 -L 18080:10.174.189.1:8080 \
            "root@$HOST" </dev/null >/dev/null 2>"$TMP/tunnel.err" &
        TUNNEL=$!
        local waited=0 ready=0
        while [ "$waited" -lt 20 ]; do
            if ! kill -0 "$TUNNEL" 2>/dev/null; then
                bad "SSH 端口转发启动失败（16001/18080 可能被占用）：$(cat "$TMP/tunnel.err" 2>/dev/null)"
                TUNNEL=""
                return 1
            fi
            if port_open 127.0.0.1 16001 && port_open 127.0.0.1 18080; then
                ready=1
                break
            fi
            sleep 0.5
            waited=$((waited + 1))
        done
        if [ "$ready" != 1 ]; then
            bad "SSH 端口转发超时未就绪（本地端口 16001/18080）"
            return 1
        fi
    fi
    if has "$APPS/wifi_dev/touareg_netd"; then
        r=$(http "$web/")
        case "$r" in
            *"${VER:-<html}"*) ok "手机控制台 8080 能打开${VER:+，版本 $VER}" ;;
            '') note "8080 暂时打不开，车机热点起来后用手机再试" ;;
            *) note "8080 能打开，但页面里没有版本 $VER" ;;
        esac
    fi
    if has "$JARS/VWVoiceClimate.jar"; then
        before=$(http "$voice/caps")
        case "$before" in *'"ready":true'*) ok "控车接口就绪" ;; *) bad "控车接口没有就绪"; return ;; esac
        # 问句只在本版上问：旧版可能把问句当成命令
        if [ -z "${EXPECT:-}" ]; then
            r=$(http --data-binary '座椅加热开了吗' -H 'Content-Type: text/plain; charset=utf-8' "$voice/voice")
            case "$r" in *空调*) ok "问「座椅加热开了吗」有回答：$r" ;; *) bad "问句回答异常：$r" ;; esac
        fi
        [ "$AC" = 1 ] || return
        case "$before" in *'"hvacOn":true'*) set -- 关闭空调 false 打开空调 true ;; *) set -- 打开空调 true 关闭空调 false ;; esac
        while [ $# -gt 0 ]; do
            r=$(http --data-binary "$1" -H 'Content-Type: text/plain; charset=utf-8' "$voice/voice"); sleep "${WIRED_AC_WAIT:-4}"
            after=$(http "$voice/caps")
            case "$after" in *"\"hvacOn\":$2"*) ok "「$1」生效：$r" ;; *) bad "「$1」没有生效：$r" ;; esac
            shift 2
        done
    fi
}

CMD=${1:-}; [ $# -gt 0 ] && shift
YES=0; AC=0; BACKUP_DIR=""
for a in "$@"; do
    case "$a" in --yes) YES=1 ;; --ac) AC=1 ;; --backup=*) BACKUP_DIR=${a#--backup=} ;; *) die "不认识的参数 $a" ;; esac
done
case "$CMD" in
    check) do_check ;;
    install) do_install ;;
    verify) do_verify ;;
    rollback) do_rollback ;;
    *) sed -n '3,11p' "$0"; exit 2 ;;
esac
