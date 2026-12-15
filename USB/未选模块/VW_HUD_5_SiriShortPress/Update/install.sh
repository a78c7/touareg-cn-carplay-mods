#!/bin/ksh
# VW Touareg CN P-series (MH2p_CN_VWG36_P*): Enable short press of steering-wheel voice key to trigger Siri (step 5).
# FREE & OPEN SOURCE: https://github.com/a78c7/touareg-cn-carplay-mods (PolyForm Noncommercial 1.0.0 - DO NOT SELL)
# Needs VW_HUD_2_ClusterNav (VWClusterNav_v6.jar v22.0+ / v23.0) installed.

echo "=== Free & Open Source: https://github.com/a78c7/touareg-cn-carplay-mods (DO NOT SELL) ==="
D=/mnt/app/eso/bin/apps/cluster
JAR=/mnt/app/eso/hmi/lsd/jars/VWClusterNav_v6.jar

case "$RELEASE_VERSION" in
    MH2p_CN_VWG36_P*) ;;
    *) echo "abort: built for CN VW Touareg P-series (MH2p_CN_VWG36_P*), this unit is $RELEASE_VERSION"; exit 0 ;;
esac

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
[[ ! -f "$JAR" ]] && { echo "abort: $JAR not found - install VW_HUD_2_ClusterNav first"; exit 0; }
mount -uw /mnt/app || { echo "ERROR: cannot mount app writable"; exit 1; }
mkdir -p "$D"
: > "$D/siri_short" && chmod 644 "$D/siri_short"
sync
echo "VW_HUD_5_SiriShortPress installed (steering-wheel voice short press -> Siri enabled)"
