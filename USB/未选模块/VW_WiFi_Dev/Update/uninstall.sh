#!/bin/ksh
# VW_WiFi_Dev 一键完全卸载（精准还原，不影响已有 mh2p-ssh-access 公钥）

D=/mnt/app/eso/bin/apps/wifi_dev
AK=/mnt/app/root/.ssh/authorized_keys

echo "=== VW_WiFi_Dev uninstall ==="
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
mount -uw /mnt/app || { echo "ERROR: WiFi update write failed"; exit 1; }

slay -f touareg_netd 2>/dev/null
# Do not kill the factory WLAN or DHCP client. The updater reboots after removal.
rm -rf "$D" /mnt/app/eso/bin/apps/.ota_backup /mnt/app/eso/bin/apps/.ota_stage || { echo "ERROR: WiFi update write failed"; exit 1; }
[[ ! -e "/mnt/ota" ]] && mount -t qnx6 /dev/mnanda0t177.16 /mnt/ota 2>/dev/null
mount -uw /mnt/ota 2>/dev/null || true
rm -rf /mnt/ota/modkit/Mods/VW_WiFi_Dev 2>/dev/null || true

# 只移除本模块追加的公钥行，保留原有其他公钥
if [ -f "$AK" ]; then
    awk '!/VW_WiFi_Dev_Managed/' "$AK" > "$AK.new" || { echo "ERROR: existing keys unreadable"; exit 1; }
    chmod 600 "$AK.new" || { echo "ERROR: WiFi update write failed"; exit 1; }
    mv -f "$AK.new" "$AK" || { echo "ERROR: WiFi update write failed"; exit 1; }
fi

sync
# 注意：绝不能在此执行 mount -ur /mnt/app，上游 modkit_install.sh 后续仍需写入 /mnt/app/eso/bin/servicemgrmibhigh
echo "=== VW_WiFi_Dev uninstall done ==="
