#!/bin/ksh
# Remove only our CarPlay entries and remove dio_cluster.so.
# same line count, non-empty (awk: the ModKit USB install environment has no wc)
same_lines() { a=$(awk 'END{print NR}' "$1" 2>/dev/null); b=$(awk 'END{print NR}' "$2" 2>/dev/null); [ -n "$a" ] && [ "$a" = "$b" ]; }
J=/mnt/system/etc/eso/production/smartphone_integrator.json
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
# 优先就地精准移除 LD_PRELOAD，避免用旧备份整文件覆写冲掉后装的 VW_Wireless5GHzFix 等配置
SI=$J
# Scope the edit to the exact object and reject unknown layouts before changing installed files.
if [ ! -s "$MEDIA_PATH/smartphone_env.awk" ] ||
   ! awk -v mod=hud -v op=remove -f "$MEDIA_PATH/smartphone_env.awk" "$SI" > /tmp/si_hud.json ||
   ! same_lines /tmp/si_hud.json "$SI"; then
    echo "ERROR: hud shared configuration preflight failed; check full USB package and envs"
    exit 1
fi
mount -uw /mnt/app || { echo "ERROR: cannot mount app writable"; exit 1; }
mount -uw /mnt/system || { echo "ERROR: cannot mount system writable"; exit 1; }
cp -v /tmp/si_hud.json "$SI.new" && chmod 644 "$SI.new" && mv -f "$SI.new" "$SI" || {
    echo "ERROR: hud configuration write failed; keeping installed libraries"
    exit 1
}
rm -f /tmp/si_hud.json
sync
rm -fv /mnt/app/eso/bin/apps/cluster/dio_cluster.so || { echo "ERROR: cannot remove dio_cluster.so"; exit 1; }
rmdir /mnt/app/eso/bin/apps/cluster 2>/dev/null
sync
echo "done"
