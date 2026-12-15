#!/bin/ksh
# VW Touareg CN P-series: Disable steering-wheel voice short press -> Siri.

D=/mnt/app/eso/bin/apps/cluster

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
mount -uw /mnt/app || { echo "ERROR: cannot mount app writable"; exit 1; }
if [[ -d "$D" ]]; then
    rm -fv "$D/siri_short"
fi
sync
echo "VW_HUD_5_SiriShortPress uninstalled (stock voice key behavior restored)"
