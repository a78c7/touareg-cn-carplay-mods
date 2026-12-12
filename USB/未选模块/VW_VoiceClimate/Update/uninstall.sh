#!/bin/ksh
# VW MH2p: Cleanly uninstall VWVoiceClimate (bundle 99), remove VWVoiceClimate.jar and vw_homekit.

B=/mnt/app/eso/hmi/lsd/config/bundles.properties
JD=/mnt/app/eso/hmi/lsd/jars
JAR=VWVoiceClimate.jar
BID=99
BNAME=VWVoiceClimate
BACT=vwvc.Activator

echo "=== VW_VoiceClimate uninstall ($RELEASE_VERSION) ==="
[ ! -e "/mnt/app/eso" ] && mount -t qnx6 /dev/mnanda0t177.1 /mnt/app
[ ! -f "$B" ] && { echo "abort: $B not found"; exit 0; }

if [ "$(grep -c '^Bundle\.Startup\.Lateload[ 	]*=' "$B")" != "1" ]; then
    echo "abort: expected 1 Bundle.Startup.Lateload line in $B"
    exit 0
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
' "$B")
if [ "$CONFLICT" != "0" ]; then
    echo "abort: bundle id $BID belongs to another bundle; refusing to remove"
    exit 0
fi

OTHER_CNT=$(awk -v bid="$BID" '
/^Bundle\./ {
    if ($0 ~ ("^Bundle\\.(Name|Activator)\\." bid "[ \t]*=")) next
    c++
}
END { print c+0 }
' "$B")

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
' "$B" > /tmp/bp_vc_un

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
    echo "abort: restore verification failed (late=$LATE_OK cnt=$NEW_CNT want=$OTHER_CNT)"
    rm -f /tmp/bp_vc_un
    exit 0
fi

mount -uw /mnt/app
cp -v /tmp/bp_vc_un "$B.new" && chmod 644 "$B.new" && mv -f "$B.new" "$B"
rm -f /tmp/bp_vc_un
rm -fv "$JD/$JAR" /mnt/app/eso/bin/vw_homekit
# 确保 /mnt/persist_new 已按需挂载且可写，彻底清除持久化配对状态目录
if [ ! -d /mnt/persist_new/fec ] && [ ! -d /mnt/persist_new/persistence ]; then
    [ -e /dev/mnanda0t177.5 ] && mount -t qnx6 /dev/mnanda0t177.5 /mnt/persist_new 2>/dev/null || true
fi
mount -uw /mnt/persist_new 2>/dev/null || true
rm -rf /mnt/persist_new/vw_homekit
sync
# 注意：绝不能在 ModKit Update/*.sh 子脚本内执行 mount -ur /mnt/app 或 /mnt/persist_new，
# 上游 modkit_install.sh 与 modkit.sh 后续仍需写入 servicemgrmibhigh 并清理临时文件。
grep -n 'Startup.Lateload' "$B"
echo "=== VW_VoiceClimate uninstall done ==="
