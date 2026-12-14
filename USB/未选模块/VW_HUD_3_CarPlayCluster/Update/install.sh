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
for f in cl_probe.so cl_render clusterd cl.conf; do
    [[ ! -f $MOD_PATH/$f ]] && { echo "abort: $f missing on USB"; exit 0; }
done

[[ ! -e "/mnt/app/eso" ]] && mount -t qnx6 /dev/mnanda0t177.1 /mnt/app
[[ ! -e "/mnt/system/etc" ]] && mount -o noatime,nosuid,noexec /dev/fs0p1 /mnt/system

[[ ! -f $DIO ]] && { echo "abort: $DIO not found - install VW_HUD_1_RouteGuidance first"; exit 0; }
if ! grep -q "LD_PRELOAD=$DIO" $SI; then echo "abort: dio_cluster.so not preloaded in $SI - install VW_HUD_1_RouteGuidance first"; exit 0; fi
echo "step 1 present: OK"
JAR=/mnt/app/eso/hmi/lsd/jars/VWClusterNav_v6.jar
[[ ! -f $JAR ]] && { echo "abort: $JAR not found - install VW_HUD_2_ClusterNav first"; exit 0; }
echo "step 2 present: OK"

mkdir -p $MOD_PATH/backup
[[ ! -e $MOD_PATH/backup/smartphone_integrator.json ]] && cp -v $SI $MOD_PATH/backup/smartphone_integrator.json

mount -uw /mnt/app
HAD_CLUSTER=0
[[ -f $D/dash.conf ]] && HAD_CLUSTER=1
mkdir -p $D
# 1) binaries (copy then rename: a running dio_manager keeps the old inode)
for f in cl_probe.so cl_render clusterd; do
    cp -v $MOD_PATH/$f $D/$f.new && chmod 755 $D/$f.new && mv -f $D/$f.new $D/$f
done
# settings (car position per navigation app etc.): keep an existing cl.conf, always refresh the reference copy
cp -v $MOD_PATH/cl.conf $D/cl.conf.default && chmod 644 $D/cl.conf.default
[[ ! -f $D/cl.conf ]] && cp -v $MOD_PATH/cl.conf $D/cl.conf && chmod 644 $D/cl.conf
[[ -f $MOD_PATH/cl.sh ]] && cp -v $MOD_PATH/cl.sh $D/cl.sh && chmod 755 $D/cl.sh
# info box items/order/position (v17+): preserve existing trip_base on upgrades unless explicitly changed
if [[ -f $MOD_PATH/dash.conf ]]; then
    cp -v $MOD_PATH/dash.conf $D/dash.conf.new
    if [ "$HAD_CLUSTER" = "1" ] && [[ -f $D/dash.conf ]]; then
        oldv=$(awk '/^trip_base=/{ sub(/\r$/, ""); v=$0 } END{ print v }' $D/dash.conf 2>/dev/null || true)
        newv=$(awk '/^trip_base=/{ sub(/\r$/, ""); v=$0 } END{ print v }' $D/dash.conf.new 2>/dev/null || true)
        if [ -n "$oldv" ] && [ "$newv" = "trip_base=0" ]; then
            awk -v kv="$oldv" 'index($0, "trip_base=") == 1 { print kv; next } { print }' \
                $D/dash.conf.new > $D/dash.conf.tmp && mv -f $D/dash.conf.tmp $D/dash.conf.new
        fi
    fi
    chmod 644 $D/dash.conf.new && mv -f $D/dash.conf.new $D/dash.conf
fi
# Unified steering-wheel keys (up/down = switch custom theme, double-tap OK = instant map switch / dismiss offroad):
# clean up legacy switch_off / ud_theme / zoom_flip flags so older installs never block OK map switch.
rm -f $D/switch_off $D/ud_theme $D/zoom_flip
echo "keys: unified (up/down=theme, double-OK=map; legacy switch_off/ud_theme/zoom_flip cleaned)"
# v25.0 OEM convenience flags (all default OFF; preserve existing head-unit settings when USB omits explicit markers)
if [[ -f $MOD_PATH/auto_ss_off ]]; then
    : > $D/auto_ss_off && chmod 644 $D/auto_ss_off
    echo "auto_ss_off: enabled (auto-disable start/stop on every KL15 ignition cycle)"
elif [[ -f $MOD_PATH/auto_ss_on ]]; then
    rm -f $D/auto_ss_off
    echo "auto_ss_off: disabled"
elif [ "$HAD_CLUSTER" = "0" ]; then
    rm -f $D/auto_ss_off
fi
if [[ -f $MOD_PATH/turn_360_on ]]; then
    : > $D/turn_360_on && chmod 644 $D/turn_360_on
    echo "turn_360_on: enabled (low-speed turn-signal 360 camera)"
elif [[ -f $MOD_PATH/turn_360_off ]]; then
    rm -f $D/turn_360_on
    echo "turn_360_on: disabled"
elif [ "$HAD_CLUSTER" = "0" ]; then
    rm -f $D/turn_360_on
fi
if [[ -f $MOD_PATH/radar_360_on ]]; then
    : > $D/radar_360_on && chmod 644 $D/radar_360_on
    echo "radar_360_on: enabled (low-speed near-obstacle red-zone 360 camera)"
elif [[ -f $MOD_PATH/radar_360_off ]]; then
    rm -f $D/radar_360_on
    echo "radar_360_on: disabled"
elif [ "$HAD_CLUSTER" = "0" ]; then
    rm -f $D/radar_360_on
fi
# v23/v25 custom theme engine & optional black-vinyl music skin (opt-in; default OFF keeps classic fullscreen nav + dash boxes)
# Auto-enables v23_mode if a non-empty themes_user/my_theme.js is deployed without an explicit v23_off marker.
if [[ -f $MOD_PATH/themes_user/my_theme.js ]]; then
    mkdir -p $D/themes_user
    cp -v $MOD_PATH/themes_user/my_theme.js $D/themes_user/my_theme.js.new && chmod 644 $D/themes_user/my_theme.js.new && mv -f $D/themes_user/my_theme.js.new $D/themes_user/my_theme.js
fi
if [[ -f $MOD_PATH/v23_mode ]]; then
    : > $D/v23_mode && chmod 644 $D/v23_mode
    echo "v23_mode: enabled (3-layer fuse active)"
elif [ ! -f "$MOD_PATH/v23_off" ] && { [ -s "$MOD_PATH/themes_user/my_theme.js" ] || [ -f "$MOD_PATH/v23_idle" ]; }; then
    : > $D/v23_mode && chmod 644 $D/v23_mode
    echo "v23_mode: auto-enabled (custom theme or v23_idle present, 3-layer fuse active)"
elif [[ -f $MOD_PATH/v23_off ]] || [ "$HAD_CLUSTER" = "0" ]; then
    rm -f $D/v23_mode
else
    echo "v23_mode: preserving existing head-unit setting"
fi
# Issue #32: idle custom theme when CarPlay map stream is absent (e.g. disconnected or single-screen HiCar box)
# Smoothly migrates legacy v24.x (v23_mode + gles60_mode) -> v23_idle before deleting retired gles60_mode.
if [[ -f $MOD_PATH/v23_idle ]]; then
    : > $D/v23_idle && chmod 644 $D/v23_idle
    echo "v23_idle: enabled (idle custom theme when no CarPlay map stream)"
elif [[ -f $MOD_PATH/v23_idle_off ]]; then
    rm -f $D/v23_idle
    echo "v23_idle: disabled"
elif [ "$HAD_CLUSTER" = "1" ] && [[ -f $D/v23_mode && -f $D/gles60_mode && ! -f $D/v23_idle ]]; then
    : > $D/v23_idle && chmod 644 $D/v23_idle
    echo "v23_idle: migrated from legacy gles60_mode"
elif [ "$HAD_CLUSTER" = "0" ]; then
    rm -f $D/v23_idle
else
    echo "v23_idle: preserving existing head-unit setting"
fi
# Discussion #48: transparent 52-item left/right info boxes over stock cluster map (33) when CarPlay is not connected (default OFF)
if [[ -f $MOD_PATH/dash_overlay ]]; then
    : > $D/dash_overlay && chmod 644 $D/dash_overlay
    echo "dash_overlay: enabled (transparent info boxes over stock map when CarPlay disconnected)"
elif [[ -f $MOD_PATH/dash_overlay_off ]]; then
    rm -f $D/dash_overlay
    echo "dash_overlay: disabled"
elif [ "$HAD_CLUSTER" = "0" ]; then
    rm -f $D/dash_overlay
else
    echo "dash_overlay: preserving existing head-unit setting"
fi
# Optional: also overlay transparent info boxes when double-tapping OK to stock map during active CarPlay (~1.5-2s switch delay; default OFF)
if [[ -f $MOD_PATH/dash_overlay_native ]]; then
    : > $D/dash_overlay_native && chmod 644 $D/dash_overlay_native
    : > $D/dash_overlay && chmod 644 $D/dash_overlay
    echo "dash_overlay_native: enabled (auto-enabled dash_overlay; ~1.5-2s switch delay)"
elif [[ -f $MOD_PATH/dash_overlay_native_off ]]; then
    rm -f $D/dash_overlay_native
    echo "dash_overlay_native: disabled"
elif [ "$HAD_CLUSTER" = "0" ]; then
    rm -f $D/dash_overlay_native
else
    echo "dash_overlay_native: preserving existing head-unit setting"
fi
# Full-screen 5-zone off-road cluster dashboard (auto on Off-Road/Snow/Sand/Gravel drive modes; default ON on fresh install)
if [[ -f $MOD_PATH/offroad_auto ]]; then
    : > $D/offroad_auto && chmod 644 $D/offroad_auto
    echo "offroad_auto: enabled (auto full-screen off-road dashboard on off-road drive modes)"
elif [[ -f $MOD_PATH/offroad_auto_off ]]; then
    rm -f $D/offroad_auto
    echo "offroad_auto: disabled"
elif [ "$HAD_CLUSTER" = "0" ]; then
    : > $D/offroad_auto && chmod 644 $D/offroad_auto
    echo "offroad_auto: enabled (default)"
else
    echo "offroad_auto: preserving existing head-unit setting"
fi
rm -f $D/disable $D/safe_mode $D/triple_off $D/gles60_mode $D/ka_off $D/tire_ref.state /tmp/ultra_theme /tmp/media_cp.state /tmp/rdk_probe.log /tmp/v23_fallback_v22 /tmp/v23_theme_loading /tmp/dash_overlay_fused /tmp/offroad_fused /tmp/offroad_force /tmp/offroad_dismiss /tmp/v23_offroad_shown $D/v23_always_clear $D/v23_gl_finish $D/v23_no_gl_finish $D/v23_map_rgba32 $D/v23_force_zerocopy $D/v23_no_zerocopy $D/v23_map_roi $D/v23_nvwsi_fifo $D/v23_no_nvwsi_fifo $D/v23_no_fifo $D/v23_force_vis0 $D/v23_keep_vis1
# v22.0: record zero-wear crash baselines for 3-crash safe-mode fuse
ls /mnt/crashlogs/core/dio_manager*.core.gz 2>/dev/null | awk 'END{print NR+0}' > $D/dio_base_cores
ls /mnt/crashlogs/core/cl_render*.core.gz /mnt/crashlogs/core/clusterd*.core.gz 2>/dev/null | awk 'END{print NR+0}' > $D/render_base_cores
ls -l $D

# 2) json: append cl_probe.so to the dio_cluster.so LD_PRELOAD entry
if grep -q "$PR" $SI; then
    echo "json already patched"
else
    sed -e "s#\"LD_PRELOAD=$DIO\"#\"LD_PRELOAD=$DIO:$PR\"#" $SI > /tmp/si_new.json
    if [ "$(grep -c "LD_PRELOAD=$DIO:$PR\"" /tmp/si_new.json)" != "1" ]; then echo "abort: json edit check failed (json not changed)"; exit 0; fi
    if ! same_lines /tmp/si_new.json $SI; then echo "abort: line count changed (json not changed)"; exit 0; fi
    mount -uw /mnt/system
    cp -v /tmp/si_new.json $SI.new && mv -f $SI.new $SI
    rm -f /tmp/si_new.json
    echo "patched:"; grep LD_PRELOAD $SI
fi

# 3) remove legacy pre-v19 Persist directory so two Persist loops never run side-by-side
[[ ! -e "/mnt/ota" ]] && mount -t qnx6 /dev/mnanda0t177.16 /mnt/ota 2>/dev/null
mount -uw /mnt/ota 2>/dev/null || true
rm -rf /mnt/ota/modkit/Mods/VW_CarPlayCluster 2>/dev/null
sync
echo "done"
