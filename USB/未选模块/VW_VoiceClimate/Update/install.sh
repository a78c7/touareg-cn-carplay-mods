#!/bin/ksh
# FREE & OPEN SOURCE: https://github.com/a78c7/touareg-cn-carplay-mods (PolyForm Noncommercial 1.0.0 - DO NOT SELL)
echo "=== Free & Open Source: https://github.com/a78c7/touareg-cn-carplay-mods (DO NOT SELL) ==="
# VW MH2p: Offline Siri & Apple HomeKit Vehicle Control (VWVoiceClimate.jar + vw_homekit, Java 1.4 / J9 foun11)
# - installs VWVoiceClimate.jar as HMI OSGi bundle 99 (orthogonal to 97 VWClusterNav and 98 VWPopupFilter)
# - installs vw_homekit (/mnt/app/eso/bin/vw_homekit, TCP 7100 HAP-IP R2) and preserves existing /mnt/persist_new/vw_homekit/state.dat
# - listens on TCP 6001 (HTTP/1.1 Keep-Alive) and mDNS touareg.local on CarPlay private interfaces (bcm0/carplay*/ncm*)

B=/mnt/app/eso/hmi/lsd/config/bundles.properties
JD=/mnt/app/eso/hmi/lsd/jars
JAR=VWVoiceClimate.jar
J="$JD/$JAR"
H=/mnt/app/eso/bin/vw_homekit
BID=99
BNAME=VWVoiceClimate
BACT=vwvc.Activator
BCMT="# VWVoiceClimate: offline Siri & HomeKit vehicle bridge (USB mod VW_VoiceClimate)"

echo "=== VW_VoiceClimate install ($RELEASE_VERSION) ==="
if [ "$OEM" != "VW" ]; then
    echo "ERROR: built for VW MH2p units, this unit is $RELEASE_VERSION"
    exit 1
fi

if [ -z "$MOD_PATH" ] || [ ! -s "$MOD_PATH/$JAR" ] || [ ! -s "$MOD_PATH/vw_homekit" ]; then
    echo "ERROR: missing or empty voice package"
    exit 1
fi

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
' "$B") || { echo "ERROR: cannot read bundle registry"; exit 1; }
if [ "$CONFLICT" != "0" ]; then
    echo "ERROR: bundle id $BID is already used by another unknown bundle in $B"
    exit 1
fi

# 先完成首份备份，不能把上次失败的临时副本当作备份。
BACKUP="$MOD_PATH/backup/bundles.properties"
if [ ! -s "$BACKUP" ]; then
    mkdir -p "$MOD_PATH/backup" && cp -v "$B" "$BACKUP.new" && mv -f "$BACKUP.new" "$BACKUP" || {
        echo "ERROR: cannot save USB backup"
        exit 1
    }
fi

OTHER_CNT=$(awk -v bid="$BID" '
/^Bundle\./ {
    if ($0 ~ ("^Bundle\\.(Name|Activator)\\." bid "[ \t]*=")) next
    c++
}
END { print c+0 }
' "$B") || { echo "ERROR: cannot read bundle registry"; exit 1; }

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
' "$B" > /tmp/bp_vc_new || { echo "ERROR: cannot stage registry"; exit 1; }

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
    echo "ERROR: edit verification failed (late=$LATE_OK name=$NAME_CNT act=$ACT_CNT cnt=$NEW_CNT want=$(( OTHER_CNT + 2 )))"
    rm -f /tmp/bp_vc_new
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
mkdir -p "$JD" /mnt/app/eso/bin || { echo "ERROR: cannot prepare application directories"; exit 1; }
# 保留所有已有配对。不可在尚未挂载的空目录里创建伪持久化状态。
if [ ! -d /mnt/persist_new/fec ] && [ ! -d /mnt/persist_new/persistence ] && [ ! -f /mnt/persist_new/modkit_install.sh ]; then
    mount -t qnx6 /dev/mnanda0t177.5 /mnt/persist_new || { echo "ERROR: cannot mount pairing storage"; exit 1; }
fi
mount -uw /mnt/persist_new && mkdir -p /mnt/persist_new/vw_homekit && chmod 777 /mnt/persist_new/vw_homekit || {
    echo "ERROR: cannot prepare pairing storage"
    exit 1
}

# 三份新文件全部落盘后再切换，最后提交注册表。备份留在各自目录，不动正在运行的二进制内容。
stage_voice_file() {
    cp -v "$1" "$2.vc-new" && chmod "$3" "$2.vc-new" && [ -s "$2.vc-new" ]
}
save_voice_file() {
    [ ! -e "$1" ] || { cp -v "$1" "$1.vc-prev" && chmod "$2" "$1.vc-prev"; }
}
restore_voice_file() {
    if [ -f "$1.vc-prev" ]; then
        mv -f "$1.vc-prev" "$1"
    else
        rm -f "$1"
    fi
}
if ! stage_voice_file "$MOD_PATH/$JAR" "$J" 644 ||
   ! stage_voice_file "$MOD_PATH/vw_homekit" "$H" 755 ||
   ! stage_voice_file /tmp/bp_vc_new "$B" 644 ||
   ! save_voice_file "$J" 644 || ! save_voice_file "$H" 755 || ! sync; then
    echo "ERROR: staging failed; original installation unchanged"
    rm -f "$B.vc-new" "$J.vc-new" "$H.vc-new" "$J.vc-prev" "$H.vc-prev" /tmp/bp_vc_new
    exit 1
fi

jar_changed=0
home_changed=0
rollback_voice_install() {
    echo "ERROR: commit failed at $1; restoring original installation"
    if [ "$home_changed" = 1 ]; then
        restore_voice_file "$H" || echo "ERROR: cannot restore $H; manual recovery required"
    else
        rm -f "$H.vc-prev"
    fi
    if [ "$jar_changed" = 1 ]; then
        restore_voice_file "$J" || echo "ERROR: cannot restore $J; manual recovery required"
    else
        rm -f "$J.vc-prev"
    fi
    rm -f "$B.vc-new" "$J.vc-new" "$H.vc-new" /tmp/bp_vc_new
    sync
    exit 1
}
mv -f "$J.vc-new" "$J" || rollback_voice_install "$J"
jar_changed=1
mv -f "$H.vc-new" "$H" || rollback_voice_install "$H"
home_changed=1
mv -f "$B.vc-new" "$B" || rollback_voice_install "$B"
# 上层 ModKit 仍需写入，保留当前挂载状态。提交后的清理失败须明确报告。
sync && rm -f "$J.vc-prev" "$H.vc-prev" /tmp/bp_vc_new && sync || {
    echo "ERROR: registry committed; check disk sync and .vc-prev cleanup"
    exit 1
}
echo "=== VW_VoiceClimate install done ==="
