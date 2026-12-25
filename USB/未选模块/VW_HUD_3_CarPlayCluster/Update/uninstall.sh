#!/bin/ksh
# Remove the CarPlay cluster map: our LD_PRELOAD entry and binaries. dio_cluster.so / the HUD jar stay (steps 1/2).
# same line count, non-empty (awk: the ModKit USB install environment has no wc)
same_lines() { a=$(awk 'END{print NR}' "$1" 2>/dev/null); b=$(awk 'END{print NR}' "$2" 2>/dev/null); [ -n "$a" ] && [ "$a" = "$b" ]; }
D=/mnt/app/eso/bin/apps/cluster
SI=/mnt/system/etc/eso/production/smartphone_integrator.json
PR=$D/cl_probe.so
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
# Scope the edit to the exact object and reject unknown layouts before changing installed files.
if [ ! -s "$MEDIA_PATH/smartphone_env.awk" ] ||
   ! awk -v mod=cluster -v op=remove -f "$MEDIA_PATH/smartphone_env.awk" "$SI" > /tmp/si_cluster.json ||
   ! same_lines /tmp/si_cluster.json "$SI"; then
    echo "ERROR: cluster shared configuration preflight failed; check full USB package and envs"
    exit 1
fi
mount -uw /mnt/app || { echo "ERROR: cannot mount app writable"; exit 1; }
mount -uw /mnt/system || { echo "ERROR: cannot mount system writable"; exit 1; }
cp -v /tmp/si_cluster.json "$SI.new" && chmod 644 "$SI.new" && mv -f "$SI.new" "$SI" || {
    echo "ERROR: cluster configuration write failed; keeping installed libraries"
    exit 1
}
rm -f /tmp/si_cluster.json
sync
rm -fv $D/auto_ss_off $D/turn_360_on $D/radar_360_on $D/cl_probe.so $D/cl_render $D/clusterd $D/disable $D/safe_mode $D/switch_off $D/keys_zoom $D/hide_offroad $D/triple_off $D/ka_off $D/zoom_flip $D/v23_mode $D/v23_idle $D/dash_overlay $D/dash_overlay_native $D/dash_overlay_opt $D/win58_only $D/flash_low $D/v23_rate10 $D/v23_fps20 $D/offroad_auto $D/gles60_mode $D/tire_ref.state $D/dio_base_cores $D/render_base_cores $D/cl.conf $D/cl.conf.default $D/cl.sh $D/dash.conf /tmp/vw_dio_safe_mode /tmp/vw_cluster_safe_mode /tmp/cl_flash_ring.log /tmp/cl_flash_marks.log /tmp/cl_flash_mark_req /tmp/cl_flash_ab /tmp/flash_low /tmp/ultra_theme /tmp/media_cp.state /tmp/rdk_probe.log /tmp/theme_live.js /tmp/theme_status.json /tmp/v23_fallback_v22 /tmp/v23_theme_loading /tmp/dash_overlay_fused /tmp/offroad_fused /tmp/offroad_force /tmp/offroad_dismiss /tmp/v23_offroad_shown /dev/shmem/touareg_dash_shm || { echo "ERROR: cluster removal incomplete"; exit 1; }
rm -rf $D/bak_v14 $D/bak_v15 $D/bak_pre_v21 $D/v15 $D/dm $D/themes_user
for f in cl_probe.so cl_render clusterd cl.sh cl.conf.default cl.conf dash.conf; do
    rm -f "$D/$f.cluster-new" "$D/$f.wired-new" || exit 1
done
rm -f "$D/.usb_install_pending" "$SI.cluster-new" || exit 1
rmdir $D 2>/dev/null
[[ ! -e "/mnt/ota" ]] && mount -t qnx6 /dev/mnanda0t177.16 /mnt/ota 2>/dev/null
mount -uw /mnt/ota 2>/dev/null || true
rm -rf /mnt/ota/modkit/Mods/VW_CarPlayCluster /mnt/ota/modkit/Mods/VW_HUD_3_CarPlayCluster 2>/dev/null
sync
echo "done"
