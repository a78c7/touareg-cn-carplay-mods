#!/bin/ksh
# FREE & OPEN SOURCE: https://github.com/a78c7/touareg-cn-carplay-mods (PolyForm Noncommercial 1.0.0 - DO NOT SELL)
echo "=== Free & Open Source: https://github.com/a78c7/touareg-cn-carplay-mods (DO NOT SELL) ==="
# VW MH2p: Offline Siri & Apple HomeKit Vehicle Control (VWVoiceClimate.jar + vw_homekit, Java 1.4 / J9 foun11)
# - installs VWVoiceClimate.jar as HMI OSGi bundle 99 (orthogonal to 97 VWClusterNav and 98 VWPopupFilter)
# - installs vw_homekit (/mnt/app/eso/bin/vw_homekit, TCP 7100 HAP-IP R2) and preserves existing /mnt/persist_new/vw_homekit/state.dat
# - listens on TCP 6001 (HTTP/1.1 Keep-Alive) and mDNS touareg.local on CarPlay private interfaces (bcm0/bcm1/carplay*/ncm*)

B=/mnt/app/eso/hmi/lsd/config/bundles.properties
JD=/mnt/app/eso/hmi/lsd/jars
JAR=VWVoiceClimate.jar
BID=99
BNAME=VWVoiceClimate
BACT=vwvc.Activator
BCMT="# VWVoiceClimate: offline Siri & HomeKit vehicle bridge (USB mod VW_VoiceClimate)"

echo "=== VW_VoiceClimate install ($RELEASE_VERSION) ==="
if [ "$OEM" != "VW" ]; then
    echo "abort: built for VW MH2p units, this unit is $RELEASE_VERSION"
    exit 0
fi

touch "$MOD_PATH/test.txt"
if [ ! -e "$MOD_PATH/test.txt" ]; then echo "abort: USB is write protected"; exit 0; fi
rm -f "$MOD_PATH/test.txt"
[ ! -f "$MOD_PATH/$JAR" ] && { echo "abort: $JAR missing on USB"; exit 0; }

[ ! -e "/mnt/app/eso" ] && mount -t qnx6 /dev/mnanda0t177.1 /mnt/app
[ ! -f "$B" ] && { echo "abort: $B not found"; exit 0; }

if [ "$(grep -c '^Bundle\.Startup\.Lateload[ 	]*=' "$B")" != "1" ]; then
    echo "abort: expected 1 Bundle.Startup.Lateload line in $B"
    exit 0
fi

# 槽位 99 冲突检查：仅允许空槽或幂等替换 VWVoiceClimate / VWVoiceClimate.jar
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
    echo "abort: bundle id $BID is already used by another unknown bundle in $B"
    exit 0
fi

mkdir -p "$MOD_PATH/backup"
[ ! -e "$MOD_PATH/backup/bundles.properties" ] && cp -v "$B" "$MOD_PATH/backup/bundles.properties"

OTHER_CNT=$(awk -v bid="$BID" '
/^Bundle\./ {
    if ($0 ~ ("^Bundle\\.(Name|Activator)\\." bid "[ \t]*=")) next
    c++
}
END { print c+0 }
' "$B")

awk -v bid="$BID" -v bname="$BNAME" -v bact="$BACT" -v bcmt="$BCMT" '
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
    out = (out == "" ? bid : out "," bid)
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
    print ""
    print bcmt
    print "Bundle.Name." bid " = " bname
    print "Bundle.Activator." bid " = " bact
}
' "$B" > /tmp/bp_vc_new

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
    if (hit == 1 && total >= 2) ok = 1
}
END { print (lc == 1 && ok == 1) ? 1 : 0 }
' /tmp/bp_vc_new)
NAME_CNT=$(awk -v bid="$BID" -v bname="$BNAME" '$0 == ("Bundle.Name." bid " = " bname) {c++} END {print c+0}' /tmp/bp_vc_new)
ACT_CNT=$(awk -v bid="$BID" -v bact="$BACT" '$0 == ("Bundle.Activator." bid " = " bact) {c++} END {print c+0}' /tmp/bp_vc_new)
NEW_CNT=$(awk '/^Bundle\./ {c++} END {print c+0}' /tmp/bp_vc_new)

if [ "$LATE_OK" != "1" ] || [ "$NAME_CNT" != "1" ] || [ "$ACT_CNT" != "1" ] || [ "$NEW_CNT" != "$(( OTHER_CNT + 2 ))" ]; then
    echo "abort: edit verification failed (late=$LATE_OK name=$NAME_CNT act=$ACT_CNT cnt=$NEW_CNT want=$(( OTHER_CNT + 2 )))"
    rm -f /tmp/bp_vc_new
    exit 0
fi

mount -uw /mnt/app

mkdir -p "$JD"
cp -v "$MOD_PATH/$JAR" "$JD/$JAR.new" && chmod 644 "$JD/$JAR.new" && mv -f "$JD/$JAR.new" "$JD/$JAR" || {
    echo "abort: copy $JAR failed"
    rm -f "$JD/$JAR.new" /tmp/bp_vc_new
    exit 0
}
if [ -f "$MOD_PATH/vw_homekit" ]; then
    mkdir -p /mnt/app/eso/bin
    cp -v "$MOD_PATH/vw_homekit" /mnt/app/eso/bin/vw_homekit.new && chmod 755 /mnt/app/eso/bin/vw_homekit.new && mv -f /mnt/app/eso/bin/vw_homekit.new /mnt/app/eso/bin/vw_homekit || {
        echo "abort: copy vw_homekit failed"
        rm -f /mnt/app/eso/bin/vw_homekit.new /tmp/bp_vc_new
        exit 0
    }

    # 确保 /mnt/persist_new 已挂载且可写，再建 HomeKit 配对持久化目录并赋 777（供 uid=1021 java 写盘）
    # 严禁删除或覆盖既有的 /mnt/persist_new/vw_homekit/state.dat，保证老用户升级零重配
    if [ ! -d /mnt/persist_new/fec ] && [ ! -d /mnt/persist_new/persistence ]; then
        [ -e /dev/mnanda0t177.5 ] && mount -t qnx6 /dev/mnanda0t177.5 /mnt/persist_new 2>/dev/null || true
    fi
    mount -uw /mnt/persist_new 2>/dev/null || true
    mkdir -p /mnt/persist_new/vw_homekit && chmod 777 /mnt/persist_new/vw_homekit
    ls -ld /mnt/persist_new/vw_homekit
fi

cp -v /tmp/bp_vc_new "$B.new" && chmod 644 "$B.new" && mv -f "$B.new" "$B"
rm -f /tmp/bp_vc_new
sync
# 注意：绝不能在 ModKit Update/*.sh 子脚本内执行 mount -ur /mnt/app 或 /mnt/system

echo "now:"
grep -n 'Startup.Lateload' "$B"
grep -n "Name\.$BID" "$B"
grep -n "Activator\.$BID" "$B"
ls -la "$JD/$JAR" /mnt/app/eso/bin/vw_homekit 2>&1 || true
echo "=== VW_VoiceClimate install done ==="
