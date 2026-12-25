#!/bin/ksh
# VW Touareg CN P-series (MH2p_CN_VWG36_P*): CarPlay map on the instrument cluster, step 3.
# FREE & OPEN SOURCE: https://github.com/a78c7/touareg-cn-carplay-mods (PolyForm Noncommercial 1.0.0 - DO NOT SELL)
echo "=== Free & Open Source: https://github.com/a78c7/touareg-cn-carplay-mods (DO NOT SELL) ==="
# Needs VW_HUD_1_RouteGuidance (dio_cluster.so preloaded into dio_manager) and VW_HUD_2_ClusterNav.
# - cl_probe.so : preloaded into dio_manager next to dio_cluster.so; advertises a cluster display to the iPhone
#                 (altScreen), dynamically captures HomeKit pairing pointer, receives + decrypts stream 111 -> /cluster_h264_shm
# - cl_render   : H.264 decoder/renderer for the cluster window (based on fifthBro/mh2p-cluster cluster.c, CC BY-NC-SA 4.0)
# - clusterd    : starts cl_render while the stream is live, switches the cluster back to the stock map when it ends
# - dash.conf   : info box on the cluster map (which values, order, position)
# - the cluster display switching used by clusterd lives in VWClusterNav_v6.jar (installed by VW_HUD_2_ClusterNav)
# smartphone_integrator.json is backed up to the USB first; uninstall.sh removes only our LD_PRELOAD entry.
# same line count, non-empty (awk: the ModKit USB install environment has no wc)
same_lines() { a=$(awk 'END{print NR}' "$1" 2>/dev/null); b=$(awk 'END{print NR}' "$2" 2>/dev/null); [ -n "$a" ] && [ "$a" = "$b" ]; }
D=/mnt/app/eso/bin/apps/cluster
SI=/mnt/system/etc/eso/production/smartphone_integrator.json
DIO=$D/dio_cluster.so
PR=$D/cl_probe.so

case "$RELEASE_VERSION" in
    MH2p_CN_VWG36_P*) ;;
    *) echo "abort: built for CN VW Touareg P-series (MH2p_CN_VWG36_P*), this unit is $RELEASE_VERSION"; exit 0 ;;
esac
touch $MOD_PATH/test.txt
if [[ ! -e $MOD_PATH/test.txt ]]; then echo "abort: USB is write protected"; exit 0; fi
rm -f $MOD_PATH/test.txt
for f in cl_probe.so cl_render clusterd cl.conf cl.sh dash.conf; do
    [ -s "$MOD_PATH/$f" ] || { echo "ERROR: $f missing or empty on USB"; exit 1; }
done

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

[ -s "$DIO" ] || { echo "ERROR: $DIO missing or empty - install VW_HUD_1_RouteGuidance first"; exit 1; }
if ! grep -q "LD_PRELOAD=$DIO" $SI; then echo "abort: dio_cluster.so not preloaded in $SI - install VW_HUD_1_RouteGuidance first"; exit 0; fi
echo "step 1 present: OK"
JAR=/mnt/app/eso/hmi/lsd/jars/VWClusterNav_v6.jar
B=/mnt/app/eso/hmi/lsd/config/bundles.properties
if [ ! -s "$JAR" ] || ! awk '
    { gsub(/[ \t\r]/, "") }
    /^Bundle\.Name\.97=/ { if ($0 != "Bundle.Name.97=VWClusterNav") exit 1; names++ }
    /^Bundle\.Activator\.97=/ { if ($0 != "Bundle.Activator.97=vwcn.Activator") exit 1; acts++ }
    /^Bundle\.Startup\.Lateload=/ {
        lists++
        sub(/^[^=]*=/, "")
        n=split($0, ids, ",")
        for (i=1; i<=n; i++) if (ids[i]=="97") hits++
    }
    END { if (names!=1 || acts!=1 || lists!=1 || hits!=1) exit 1 }
' "$B"; then
    echo "ERROR: bundle 97 missing or incomplete - install VW_HUD_2_ClusterNav first"
    exit 1
fi
echo "step 2 present: OK"

# Scope the edit to the exact object and reject unknown layouts before changing installed files.
if [ ! -s "$MEDIA_PATH/smartphone_env.awk" ] ||
   ! awk -v mod=cluster -v op=add -f "$MEDIA_PATH/smartphone_env.awk" "$SI" > /tmp/si_cluster.json ||
   ! same_lines /tmp/si_cluster.json "$SI"; then
    echo "ERROR: cluster shared configuration preflight failed; check full USB package and envs"
    exit 1
fi
mkdir -p "$MOD_PATH/backup" || exit 1
if [ ! -e "$MOD_PATH/backup/smartphone_integrator.json" ]; then
    cp -v "$SI" "$MOD_PATH/backup/smartphone_integrator.json" || { echo "ERROR: cannot save current configuration"; exit 1; }
fi

cluster_failed() {
    echo "ERROR: cluster update incomplete ($1); retry the complete USB installation"
    exit 1
}
mount -uw /mnt/app || cluster_failed app
mount -uw /mnt/system || cluster_failed system
HAD_CLUSTER=0
[[ -f $D/dash.conf ]] && HAD_CLUSTER=1
mkdir -p "$D" || cluster_failed directory

# Stage on each destination filesystem before publishing any of the new set.
cp -v /tmp/si_cluster.json "$SI.cluster-new" && chmod 644 "$SI.cluster-new" || cluster_failed preload
for f in cl_probe.so cl_render clusterd cl.sh; do
    cp -v "$MOD_PATH/$f" "$D/$f.cluster-new" && chmod 755 "$D/$f.cluster-new" || cluster_failed "$f"
done
cp -v "$MOD_PATH/cl.conf" "$D/cl.conf.default.cluster-new" && chmod 644 "$D/cl.conf.default.cluster-new" || cluster_failed cl.conf.default
if [ ! -f "$D/cl.conf" ]; then
    cp -v "$MOD_PATH/cl.conf" "$D/cl.conf.cluster-new" && chmod 644 "$D/cl.conf.cluster-new" || cluster_failed cl.conf
fi
# Preserve the driver's trip_base when the package carries the default.
oldv=""
if [ "$HAD_CLUSTER" = "1" ]; then
    oldv=$(awk '/^trip_base=/{ sub(/\r$/, ""); v=$0 } END{ print v }' "$D/dash.conf") || cluster_failed trip_base
fi
# dash_keep.conf is a copy of dash.conf made when the owner chose to keep the layout already tuned on the
# car. If the two differ, dash.conf was edited afterwards and that edit wins. Without the file the USB layout wins.
KEEP_LAYOUT=0
if [ "$HAD_CLUSTER" = "1" ] && [ -s "$MOD_PATH/dash_keep.conf" ] &&
   [ "$(cat "$MOD_PATH/dash_keep.conf")" = "$(cat "$MOD_PATH/dash.conf")" ] &&
   [ -n "$(awk '/^items=/{ print "y"; exit }' "$D/dash.conf")" ]; then
    KEEP_LAYOUT=1
fi
if [ "$KEEP_LAYOUT" = "1" ]; then
    cp -v "$D/dash.conf" "$D/dash.conf.cluster-new" || cluster_failed dash.conf
    echo "dash.conf: keeping the layout already on this car"
else
    awk -v kv="$oldv" 'kv != "" && /^trip_base=0\r?$/ { print kv; next } { print }' "$MOD_PATH/dash.conf" > "$D/dash.conf.cluster-new" || cluster_failed dash.conf
    echo "dash.conf: using the layout on this USB drive"
fi
[ -s "$D/dash.conf.cluster-new" ] && chmod 644 "$D/dash.conf.cluster-new" || cluster_failed dash.conf

# Upstream may copy Persist even after an Update error. Keep older Persist
# disabled too, until all renames and configuration writes are durable.
touch "$D/.usb_install_pending" "$D/disable" && sync || cluster_failed marker
for f in cl_probe.so cl_render clusterd cl.sh cl.conf.default dash.conf; do
    mv -f "$D/$f.cluster-new" "$D/$f" || cluster_failed "$f"
done
if [ ! -f "$D/cl.conf" ]; then
    mv -f "$D/cl.conf.cluster-new" "$D/cl.conf" || cluster_failed cl.conf
fi
# Unified steering-wheel keys (up/down = switch custom theme, double-tap OK = instant map switch / dismiss offroad):
# clean up legacy switch_off / ud_theme / zoom_flip flags so older installs never block OK map switch.
rm -f $D/switch_off $D/ud_theme $D/zoom_flip || cluster_failed settings
for option in keys_zoom hide_offroad; do
    if [ -f "$MOD_PATH/$option" ] && [ -f "$MOD_PATH/${option}_off" ]; then
        cluster_failed settings
    elif [ -f "$MOD_PATH/$option" ]; then
        : > "$D/$option" && chmod 644 "$D/$option" || cluster_failed settings
    elif [ -f "$MOD_PATH/${option}_off" ] || [ "$HAD_CLUSTER" = "0" ]; then
        rm -f "$D/$option" || cluster_failed settings
    fi
done
# v25.0 OEM convenience flags (all default OFF; preserve existing head-unit settings when USB omits explicit markers)
if [[ -f $MOD_PATH/auto_ss_off ]]; then
    : > $D/auto_ss_off && chmod 644 $D/auto_ss_off || cluster_failed settings
    echo "auto_ss_off: enabled (auto-disable start/stop on every KL15 ignition cycle)"
elif [[ -f $MOD_PATH/auto_ss_on ]]; then
    rm -f $D/auto_ss_off || cluster_failed settings
    echo "auto_ss_off: disabled"
elif [ "$HAD_CLUSTER" = "0" ]; then
    rm -f $D/auto_ss_off || cluster_failed settings
fi
if [[ -f $MOD_PATH/turn_360_on ]]; then
    : > $D/turn_360_on && chmod 644 $D/turn_360_on || cluster_failed settings
    echo "turn_360_on: enabled (low-speed turn-signal 360 camera)"
elif [[ -f $MOD_PATH/turn_360_off ]]; then
    rm -f $D/turn_360_on || cluster_failed settings
    echo "turn_360_on: disabled"
elif [ "$HAD_CLUSTER" = "0" ]; then
    rm -f $D/turn_360_on || cluster_failed settings
fi
if [[ -f $MOD_PATH/radar_360_on ]]; then
    : > $D/radar_360_on && chmod 644 $D/radar_360_on || cluster_failed settings
    echo "radar_360_on: enabled (low-speed near-obstacle red-zone 360 camera)"
elif [[ -f $MOD_PATH/radar_360_off ]]; then
    rm -f $D/radar_360_on || cluster_failed settings
    echo "radar_360_on: disabled"
elif [ "$HAD_CLUSTER" = "0" ]; then
    rm -f $D/radar_360_on || cluster_failed settings
fi
# v23/v25 custom theme engine & optional black-vinyl music skin (opt-in; default OFF keeps classic fullscreen nav + dash boxes)
# Auto-enables v23_mode if a non-empty themes_user/my_theme.js is deployed without an explicit v23_off marker.
if [[ -f $MOD_PATH/themes_user/my_theme.js ]]; then
    mkdir -p $D/themes_user || cluster_failed settings
    cp -v $MOD_PATH/themes_user/my_theme.js $D/themes_user/my_theme.js.new && chmod 644 $D/themes_user/my_theme.js.new && mv -f $D/themes_user/my_theme.js.new $D/themes_user/my_theme.js || cluster_failed settings
fi
if [[ -f $MOD_PATH/v23_mode ]]; then
    : > $D/v23_mode && chmod 644 $D/v23_mode || cluster_failed settings
    echo "v23_mode: enabled (3-layer fuse active)"
elif [ ! -f "$MOD_PATH/v23_off" ] && { [ -s "$MOD_PATH/themes_user/my_theme.js" ] || [ -f "$MOD_PATH/v23_idle" ]; }; then
    : > $D/v23_mode && chmod 644 $D/v23_mode || cluster_failed settings
    echo "v23_mode: auto-enabled (custom theme or v23_idle present, 3-layer fuse active)"
elif [[ -f $MOD_PATH/v23_off ]] || [ "$HAD_CLUSTER" = "0" ]; then
    rm -f $D/v23_mode || cluster_failed settings
else
    echo "v23_mode: preserving existing head-unit setting"
fi
# Issue #32: idle custom theme when CarPlay map stream is absent (e.g. disconnected or single-screen HiCar box)
# Smoothly migrates legacy v24.x (v23_mode + gles60_mode) -> v23_idle before deleting retired gles60_mode.
if [[ -f $MOD_PATH/v23_idle ]]; then
    : > $D/v23_idle && chmod 644 $D/v23_idle || cluster_failed settings
    echo "v23_idle: enabled (idle custom theme when no CarPlay map stream)"
elif [[ -f $MOD_PATH/v23_idle_off ]]; then
    rm -f $D/v23_idle || cluster_failed settings
    echo "v23_idle: disabled"
elif [ "$HAD_CLUSTER" = "1" ] && [[ -f $D/v23_mode && -f $D/gles60_mode && ! -f $D/v23_idle ]]; then
    : > $D/v23_idle && chmod 644 $D/v23_idle || cluster_failed settings
    echo "v23_idle: migrated from legacy gles60_mode"
elif [ "$HAD_CLUSTER" = "0" ]; then
    rm -f $D/v23_idle || cluster_failed settings
else
    echo "v23_idle: preserving existing head-unit setting"
fi
# Discussion #48: transparent 52-item left/right info boxes over stock cluster map (33) when CarPlay is not connected (default OFF)
if [[ -f $MOD_PATH/dash_overlay ]]; then
    : > $D/dash_overlay && chmod 644 $D/dash_overlay || cluster_failed settings
    echo "dash_overlay: enabled (transparent info boxes over stock map when CarPlay disconnected)"
elif [[ -f $MOD_PATH/dash_overlay_off ]]; then
    rm -f $D/dash_overlay || cluster_failed settings
    echo "dash_overlay: disabled"
elif [ "$HAD_CLUSTER" = "0" ]; then
    rm -f $D/dash_overlay || cluster_failed settings
else
    echo "dash_overlay: preserving existing head-unit setting"
fi
# Optional: also overlay transparent info boxes when double-tapping OK to stock map during active CarPlay (~1.5-2s switch delay; default OFF)
if [[ -f $MOD_PATH/dash_overlay_native ]]; then
    : > $D/dash_overlay_native && chmod 644 $D/dash_overlay_native || cluster_failed settings
    : > $D/dash_overlay && chmod 644 $D/dash_overlay || cluster_failed settings
    echo "dash_overlay_native: enabled (auto-enabled dash_overlay; ~1.5-2s switch delay)"
elif [[ -f $MOD_PATH/dash_overlay_native_off ]]; then
    rm -f $D/dash_overlay_native || cluster_failed settings
    echo "dash_overlay_native: disabled"
elif [ "$HAD_CLUSTER" = "0" ]; then
    rm -f $D/dash_overlay_native || cluster_failed settings
else
    echo "dash_overlay_native: preserving existing head-unit setting"
fi
# Full-screen 5-zone off-road cluster dashboard (auto on Off-Road/Snow/Sand/Gravel drive modes; default ON on fresh install)
if [[ -f $MOD_PATH/offroad_auto ]]; then
    : > $D/offroad_auto && chmod 644 $D/offroad_auto || cluster_failed settings
    echo "offroad_auto: enabled (auto full-screen off-road dashboard on off-road drive modes)"
elif [[ -f $MOD_PATH/offroad_auto_off ]]; then
    rm -f $D/offroad_auto || cluster_failed settings
    echo "offroad_auto: disabled"
elif [ "$HAD_CLUSTER" = "0" ]; then
    : > $D/offroad_auto && chmod 644 $D/offroad_auto || cluster_failed settings
    echo "offroad_auto: enabled (default)"
else
    echo "offroad_auto: preserving existing head-unit setting"
fi
rm -f $D/safe_mode $D/triple_off $D/gles60_mode $D/ka_off $D/tire_ref.state /tmp/ultra_theme /tmp/media_cp.state /tmp/rdk_probe.log /tmp/v23_fallback_v22 /tmp/v23_theme_loading /tmp/dash_overlay_fused /tmp/offroad_fused /tmp/offroad_force /tmp/offroad_dismiss /tmp/v23_offroad_shown $D/v23_always_clear $D/v23_gl_finish $D/v23_no_gl_finish $D/v23_map_rgba32 $D/v23_force_zerocopy $D/v23_no_zerocopy $D/v23_map_roi $D/v23_nvwsi_fifo $D/v23_no_nvwsi_fifo $D/v23_no_fifo $D/v23_force_vis0 $D/v23_keep_vis1 || cluster_failed settings
# v22.0: record zero-wear crash baselines for 3-crash safe-mode fuse
ls /mnt/crashlogs/core/dio_manager*.core.gz 2>/dev/null | awk 'END{print NR+0}' > $D/dio_base_cores || cluster_failed settings
ls /mnt/crashlogs/core/cl_render*.core.gz /mnt/crashlogs/core/clusterd*.core.gz 2>/dev/null | awk 'END{print NR+0}' > $D/render_base_cores || cluster_failed settings
ls -l $D

mv -f "$SI.cluster-new" "$SI" || cluster_failed preload
rm -f /tmp/si_cluster.json
sync || cluster_failed sync
# 3) remove legacy pre-v19 Persist directory so two Persist loops never run side-by-side
[[ ! -e "/mnt/ota" ]] && mount -t qnx6 /dev/mnanda0t177.16 /mnt/ota 2>/dev/null
if [ -d /mnt/ota/modkit/Mods/VW_CarPlayCluster ]; then
    mount -uw /mnt/ota && rm -rf /mnt/ota/modkit/Mods/VW_CarPlayCluster || cluster_failed legacy
fi
rm -f "$D/disable" && rm -f "$D/.usb_install_pending" && sync || cluster_failed marker
echo "done"
