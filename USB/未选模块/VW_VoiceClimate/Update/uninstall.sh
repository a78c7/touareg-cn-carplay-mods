#!/bin/ksh
# VW MH2p: Cleanly uninstall VWVoiceClimate (bundle 99), remove VWVoiceClimate.jar and vw_homekit.

B=/mnt/app/eso/hmi/lsd/config/bundles.properties
JD=/mnt/app/eso/hmi/lsd/jars
JAR=VWVoiceClimate.jar
J="$JD/$JAR"
H=/mnt/app/eso/bin/vw_homekit
BID=99
BNAME=VWVoiceClimate
BACT=vwvc.Activator

echo "=== VW_VoiceClimate uninstall ($RELEASE_VERSION) ==="
# The OTA journal covers binaries, not USB registrations or settings.
if [ ! -d /mnt/app/eso ] && ! mount -t qnx6 /dev/mnanda0t177.1 /mnt/app; then
    echo "ERROR: cannot mount app; skipping USB changes"
    exit 1
fi
if [ ! -d /mnt/app/eso/bin ] || [ ! -x /mnt/app/eso/bin ]; then
    echo "ERROR: app unavailable; skipping USB changes"
    exit 1
fi
if [ -e /mnt/app/eso/bin/apps/.ota_pending ]; then
    echo "ERROR: unfinished OTA transaction. 请先停车并在手机控制台回滚恢复，再重试 U 盘安装或卸载。"
    exit 1
fi
[ ! -f "$B" ] && { echo "ERROR: $B not found"; exit 1; }

if [ "$(grep -c '^Bundle\.Startup\.Lateload[ 	]*=' "$B")" != "1" ]; then
    echo "ERROR: expected 1 Bundle.Startup.Lateload line in $B"
    exit 1
fi

# 仅卸载本模块（若槽位 99 已被其他未知插件占用则跳过修改 bundles.properties）
CONFLICT=$(awk -v bid="$BID" -v bname="$BNAME" -v jar="$JAR" -v bact="$BACT" '
{
    line = $0; sub(/\r$/, "", line)
    if (line ~ ("^Bundle\\.Name\\." bid "[ \t]*=")) {
        p = index(line, "="); val = substr(line, p + 1); gsub(/^[ \t]+|[ \t]+$/, "", val)
        if (val != bname && val != jar) c++
    }
    if (line ~ ("^Bundle\\.Activator\\." bid "[ \t]*=")) {
        p = index(line, "="); val = substr(line, p + 1); gsub(/^[ \t]+|[ \t]+$/, "", val)
        if (val != bact) c++
    }
}
END { print c+0 }
' "$B") || { echo "ERROR: cannot read bundle registry"; exit 1; }
if [ "$CONFLICT" != "0" ]; then
    echo "ERROR: bundle id $BID belongs to another bundle; refusing to remove"
    exit 1
fi

OTHER_CNT=$(awk -v bid="$BID" '
/^Bundle\./ {
    if ($0 ~ ("^Bundle\\.(Name|Activator)\\." bid "[ \t]*=")) next
    c++
}
END { print c+0 }
' "$B") || { echo "ERROR: cannot read bundle registry"; exit 1; }

awk -v bid="$BID" -v bname="$BNAME" '
BEGIN { blanks = 0; skipped = 0 }
/^Bundle\.Startup\.Lateload[ \t]*=/ {
    for (k = 0; k < blanks; k++) print ""
    blanks = 0; skipped = 0
    line = $0; sub(/\r$/, "", line)
    p = index(line, "=")
    lhs = substr(line, 1, p)
    rhs = substr(line, p + 1)
    gsub(/[ \t]+/, "", rhs)
    n = split(rhs, a, ",")
    out = ""
    for (i = 1; i <= n; i++) {
        if (a[i] != "" && a[i] != bid) {
            out = (out == "" ? a[i] : out "," a[i])
        }
    }
    print lhs " " out
    next
}
{
    line = $0; sub(/\r$/, "", line)
    if (index(line, "# " bname ":") == 1 ||
        line ~ ("^Bundle\\.(Name|Activator)\\." bid "[ \t]*=")) {
        if (skipped == 0 && blanks > 0) blanks--
        skipped = 1
        next
    }
    if (line ~ /^[ \t]*$/) {
        blanks++
        next
    }
    for (k = 0; k < blanks; k++) print ""
    blanks = 0; skipped = 0
    print line
}
END {
    if (skipped == 0) {
        for (k = 0; k < blanks; k++) print ""
    }
}
' "$B" > /tmp/bp_vc_un || { echo "ERROR: cannot stage registry"; exit 1; }

LATE_OK=$(awk -v bid="$BID" '
/^Bundle\.Startup\.Lateload[ \t]*=/ {
    lc++
    p = index($0, "=")
    rhs = substr($0, p + 1)
    gsub(/[ \t\r]+/, "", rhs)
    n = split(rhs, a, ",")
    hit = 0; total = 0
    for (i = 1; i <= n; i++) {
        if (a[i] != "") total++
        if (a[i] == bid) hit++
    }
    if (hit == 0 && total >= 1) ok = 1
}
END { print (lc == 1 && ok == 1) ? 1 : 0 }
' /tmp/bp_vc_un)
NEW_CNT=$(awk '/^Bundle\./ {c++} END {print c+0}' /tmp/bp_vc_un)

if [ "$LATE_OK" != "1" ] || [ "$NEW_CNT" != "$OTHER_CNT" ]; then
    echo "ERROR: restore verification failed (late=$LATE_OK cnt=$NEW_CNT want=$OTHER_CNT)"
    rm -f /tmp/bp_vc_un
    exit 1
fi

mount -uw /mnt/app || { echo "ERROR: cannot mount app writable"; exit 1; }

# 上次若中途断电，会留下 .vc-prev/.vc-new。只看事实自动收拾，不再要求人工删文件：
#   安装时 .vc-prev 是正本的副本，正本一直在且完整，副本可能只写了一半，所以正本在就删副本；
#   卸载时 .vc-prev 是改名移走的正本，正本不在说明移到一半，所以改名移回；.vc-new 从未生效，直接删。
for dst in "$J" "$H" "$B"; do
    if [ -d "$dst" ] || [ -d "$dst.vc-prev" ] || [ -d "$dst.vc-new" ]; then
        echo "ERROR: $dst or its .vc-prev/.vc-new is a directory"
        exit 1
    fi
    if [ -e "$dst.vc-prev" ] && [ ! -e "$dst" ]; then
        echo "Recovering $dst from an interrupted run"
        mv -f "$dst.vc-prev" "$dst" || { echo "ERROR: cannot recover $dst"; exit 1; }
    fi
    rm -f "$dst.vc-prev" "$dst.vc-new" || { echo "ERROR: cannot clean $dst leftovers"; exit 1; }
done
# 暂存注册表，移开旧文件。若注册表未提交，按原名恢复旧程序。
rollback_voice_uninstall() {
    echo "ERROR: removal failed at $1; restoring original installation"
    for dst in "$H" "$J"; do
        if [ -f "$dst.vc-prev" ]; then
            mv -f "$dst.vc-prev" "$dst" || echo "ERROR: cannot restore $dst; manual recovery required"
        fi
    done
    rm -f "$B.vc-new" /tmp/bp_vc_un
    sync
    exit 1
}

cp -v /tmp/bp_vc_un "$B.vc-new" && chmod 644 "$B.vc-new" && [ -s "$B.vc-new" ] || rollback_voice_uninstall "$B"
for dst in "$J" "$H"; do
    if [ -e "$dst" ]; then
        mv -f "$dst" "$dst.vc-prev" || rollback_voice_uninstall "$dst"
    fi
done
mv -f "$B.vc-new" "$B" || rollback_voice_uninstall "$B"
# 卸载仅移除注册和程序，保留 /mnt/persist_new/vw_homekit/state.dat 以便日后重装。
# 上层 ModKit 仍需写入，保留当前挂载状态。提交后的清理失败须明确报告。
sync && rm -f "$J.vc-prev" "$H.vc-prev" /tmp/bp_vc_un && sync || {
    echo "ERROR: registry committed; check disk sync and .vc-prev cleanup"
    exit 1
}
echo "=== VW_VoiceClimate uninstall done ==="
