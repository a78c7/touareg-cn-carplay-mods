#!/bin/ksh
# VW Touareg CN P-series (MH2p_CN_VWG36_P*): CarPlay route guidance -> instrument cluster + HUD, step 2.
# FREE & OPEN SOURCE: https://github.com/a78c7/touareg-cn-carplay-mods (PolyForm Noncommercial 1.0.0 - DO NOT SELL)
# The jar keeps the file name VWClusterNav_v6.jar; content is v25.0 (includes integrated PopupFilter, AutoStartStop, TurnAssist360 & ExtraDSI compass).
echo "=== Free & Open Source: https://github.com/a78c7/touareg-cn-carplay-mods (DO NOT SELL) ==="
# Needs step 1 (VW_HUD_1_RouteGuidance: dio_cluster.so preloaded into dio_manager) already installed.
# - copies VWClusterNav_v6.jar (Java 1.4 class files, version 48) to /mnt/app/eso/hmi/lsd/jars/, removes older versions
# - registers it orthogonally as HMI bundle 97 in Bundle.Startup.Lateload without disturbing other bundles (e.g. 98 VWPopupFilter)
B=/mnt/app/eso/hmi/lsd/config/bundles.properties
JD=/mnt/app/eso/hmi/lsd/jars
JAR=VWClusterNav_v6.jar
SO=/mnt/app/eso/bin/apps/cluster/dio_cluster.so
SI=/mnt/system/etc/eso/production/smartphone_integrator.json
BID=97
BNAME=VWClusterNav
BACT=vwcn.Activator
BCMT="# VWClusterNav: CarPlay route guidance -> cluster/HUD (USB mod VW_HUD_2_ClusterNav)"

case "$RELEASE_VERSION" in
    MH2p_CN_VWG36_P*) ;;
    *) echo "abort: built for CN VW Touareg P-series (MH2p_CN_VWG36_P*), this unit is $RELEASE_VERSION"; exit 0 ;;
esac
touch $MOD_PATH/test.txt
if [[ ! -e $MOD_PATH/test.txt ]]; then echo "abort: USB is write protected"; exit 0; fi
rm -f $MOD_PATH/test.txt
[[ ! -f $MOD_PATH/$JAR ]] && { echo "abort: $JAR missing on USB"; exit 0; }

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
[[ ! -e "/mnt/system/etc" ]] && mount -o noatime,nosuid,noexec /dev/fs0p1 /mnt/system

[[ ! -f $SO ]] && { echo "abort: $SO not found - install VW_HUD_1_RouteGuidance first"; exit 0; }
if ! grep -q "LD_PRELOAD=$SO" $SI; then echo "abort: dio_cluster.so not preloaded in $SI"; exit 0; fi
echo "step 1 present: OK"

[[ ! -f "$B" ]] && { echo "abort: $B not found"; exit 0; }
if [ "$(grep -c '^Bundle\.Startup\.Lateload[ 	]*=' "$B")" != "1" ]; then
    echo "abort: expected 1 Bundle.Startup.Lateload line in $B"; exit 0
fi

CONFLICT=$(awk -v bid="$BID" -v bname="$BNAME" -v bact="$BACT" '
{
    line = $0; sub(/\r$/, "", line)
    if (line ~ ("^Bundle\\.Name\\." bid "[ \t]*=") && line != ("Bundle.Name." bid " = " bname)) c++
    if (line ~ ("^Bundle\\.Activator\\." bid "[ \t]*=") && line != ("Bundle.Activator." bid " = " bact)) c++
}
END { print c+0 }
' "$B")
if [ "$CONFLICT" != "0" ]; then
    echo "abort: bundle id $BID is already used by another bundle in $B"; exit 0
fi

mkdir -p $MOD_PATH/backup
if [[ ! -e $MOD_PATH/backup/bundles.properties ]]; then
    cp -v $B $MOD_PATH/backup/bundles.properties
fi

# 2) build updated bundles.properties orthogonally (preserves slot 99 and any third-party bundle;
#    safely retires legacy bundle 98 ONLY if it is strictly our own VWPopupFilter / VWNoSimPopup, now merged into bundle 97)
RETIRE_98=$(awk '
{
    line = $0; sub(/\r$/, "", line)
    if (line == "Bundle.Name.98 = VWPopupFilter" || line == "Bundle.Name.98 = VWNoSimPopup") n98 = 1
    if (line == "Bundle.Activator.98 = vwpopup.Activator" || line == "Bundle.Activator.98 = vwnosim.Activator") a98 = 1
}
END { print (n98 == 1 && a98 == 1) ? 1 : 0 }
' "$B")

OTHER_CNT=$(awk -v bid="$BID" -v r98="$RETIRE_98" '
/^Bundle\./ {
    line = $0; sub(/\r$/, "", line)
    if (line ~ ("^Bundle\\.(Name|Activator)\\." bid "[ \t]*=")) next
    if (r98 == 1 && (line == "Bundle.Name.98 = VWPopupFilter" || line == "Bundle.Name.98 = VWNoSimPopup" ||
        line == "Bundle.Activator.98 = vwpopup.Activator" || line == "Bundle.Activator.98 = vwnosim.Activator")) next
    c++
}
END { print c+0 }
' "$B")

awk -v mode="add" -v bid="$BID" -v bname="$BNAME" -v bact="$BACT" -v bcmt="$BCMT" -v r98="$RETIRE_98" '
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
        if (a[i] != "" && a[i] != bid && !(r98 == 1 && a[i] == "98")) {
            out = (out == "" ? a[i] : out "," a[i])
        }
    }
    out = (out == "" ? bid : out "," bid)
    print lhs " " out
    next
}
{
    line = $0; sub(/\r$/, "", line)
    if (index(line, "# " bname ":") == 1 || line == ("Bundle.Name." bid " = " bname) || line == ("Bundle.Activator." bid " = " bact) ||
        (r98 == 1 && (index(line, "# VWPopupFilter:") == 1 || index(line, "# VWNoSimPopup:") == 1 ||
         line == "Bundle.Name.98 = VWPopupFilter" || line == "Bundle.Name.98 = VWNoSimPopup" ||
         line == "Bundle.Activator.98 = vwpopup.Activator" || line == "Bundle.Activator.98 = vwnosim.Activator"))) {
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
' "$B" > /tmp/bp_new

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
' /tmp/bp_new)
NAME_CNT=$(awk -v bid="$BID" -v bname="$BNAME" '$0 == ("Bundle.Name." bid " = " bname) {c++} END {print c+0}' /tmp/bp_new)
ACT_CNT=$(awk -v bid="$BID" -v bact="$BACT" '$0 == ("Bundle.Activator." bid " = " bact) {c++} END {print c+0}' /tmp/bp_new)
NEW_CNT=$(awk '/^Bundle\./ {c++} END {print c+0}' /tmp/bp_new)

if [ "$LATE_OK" != "1" ]; then echo "abort: edit check 1 failed"; rm -f /tmp/bp_new; exit 0; fi
if [ "$ACT_CNT" != "1" ]; then echo "abort: edit check 2 failed"; rm -f /tmp/bp_new; exit 0; fi
if [ "$NAME_CNT" != "1" ]; then echo "abort: edit check 3 failed"; rm -f /tmp/bp_new; exit 0; fi
if [ "$NEW_CNT" != "$(( OTHER_CNT + 2 ))" ]; then echo "abort: edit check 4 failed"; rm -f /tmp/bp_new; exit 0; fi

mount -uw /mnt/app || { echo "ERROR: cannot mount app writable"; exit 1; }

# 1) jar
mkdir -p $JD
cp -v $MOD_PATH/$JAR $JD/$JAR.new && chmod 644 $JD/$JAR.new && mv -f $JD/$JAR.new $JD/$JAR || { echo "ERROR: update write failed; module stopped, check installed state"; exit 1; }
ls -l $JD

# 2) install updated bundles.properties atomically BEFORE deleting retired legacy bundle 98 jar
cp -v /tmp/bp_new $B.new && chmod 644 $B.new && mv -f $B.new $B || { echo "ERROR: update write failed; module stopped, check installed state"; exit 1; }
rm -f /tmp/bp_new
for old in $JD/VWClusterNav_*.jar; do [[ -f $old && "${old##*/}" != "$JAR" ]] && rm -fv $old; done
FDIR=/mnt/app/eso/hmi/lsd/config/popup_filter
mkdir -p "$FDIR"
chmod 755 "$FDIR"
# Migrate legacy v20.2 VWNoSimPopup.jar flag BEFORE deleting it so existing SIM filter never regresses
if [ -f "$JD/VWNoSimPopup.jar" ] && [ ! -f "$FDIR/no_sim_dataonly" ]; then
    : > "$FDIR/no_sim_dataonly"
    chmod 644 "$FDIR/no_sim_dataonly"
    echo "migrated legacy VWNoSimPopup -> no_sim_dataonly flag"
fi
# Mark that Bundle 97 is v25.0+ with integrated PopupFilter (so VW_NoBtAuthPopup/NoSimPopup distinguish it from legacy v24.x)
: > "$FDIR/b97_has_popup"
chmod 644 "$FDIR/b97_has_popup"
if [ "$RETIRE_98" = "1" ]; then
    rm -fv $JD/VWPopupFilter.jar $JD/VWNoSimPopup.jar $JD/VWNoSimPopup_*.jar
    echo "retired legacy bundle 98 (VWPopupFilter merged into bundle 97; popup_filter flags preserved)"
fi
# 3) record zero-wear J9 crash baseline for 3-crash safe-mode fuse & clean legacy pre-v19 Persist directory
mkdir -p /mnt/app/eso/bin/apps/cluster
ls /mnt/crashlogs/java/* 2>/dev/null | awk 'END{print NR+0}' > /mnt/app/eso/bin/apps/cluster/j9_base_crashes
rm -f /mnt/app/eso/bin/apps/cluster/safe_mode
[[ ! -e "/mnt/ota" ]] && mount -t qnx6 /dev/mnanda0t177.16 /mnt/ota 2>/dev/null
mount -uw /mnt/ota 2>/dev/null || true
rm -rf /mnt/ota/modkit/Mods/VW_ClusterNav 2>/dev/null
sync
echo "now:"
grep -n 'Startup.Lateload' $B
grep -n 'Name.97' $B
grep -n 'Activator.97' $B
sync
echo "done"
