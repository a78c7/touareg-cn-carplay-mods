#!/bin/ksh
# Runs at every boot (ModKit Persist). Switch files for cl_probe.so / VWClusterNav and the cluster daemon.
# Disable without uninstalling: create an empty file /mnt/app/eso/bin/apps/cluster/disable
D=/mnt/app/eso/bin/apps/cluster
export PATH=/sbin:/usr/sbin:/bin:/usr/bin:/mnt/app/armle/sbin:/mnt/app/armle/usr/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin:$PATH
export LD_LIBRARY_PATH=/mnt/app/armle/lib:/mnt/app/armle/usr/lib:/mnt/app/armle/graphics:/eso/lib:/lib:/usr/lib
export CL_ZOOM=0

# Upstream copies Persist even after an aborted Update. Never claim the display without its runtime.
SI=/mnt/system/etc/eso/production/smartphone_integrator.json
JAR=/mnt/app/eso/hmi/lsd/jars/VWClusterNav_v6.jar
B=/mnt/app/eso/hmi/lsd/config/bundles.properties
if [ -e /mnt/app/eso/bin/apps/.ota_pending ] || [ -e "$D/.usb_install_pending" ] ||
   [ ! -s "$D/cl_render" ] || [ ! -x "$D/cl_render" ] || [ ! -s "$D/clusterd" ] || [ ! -x "$D/clusterd" ] ||
   [ ! -s "$D/cl_probe.so" ] || [ ! -s "$D/dio_cluster.so" ] || [ ! -s "$JAR" ] ||
   ! awk '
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
' "$B" ||
   ! awk -v preload="\"LD_PRELOAD=$D/dio_cluster.so:$D/cl_probe.so\"" '
    index($0, preload) { found++ }
    END { if (found!=1) exit 1 }
' "$SI"; then
    rm -f /tmp/cl_alt_on /tmp/vwcn_noRG
    echo "ERROR: incomplete cluster installation; leaving stock display active"
    exit 1
fi

# v22.0 zero-wear 3-crash safe-mode fuse (checked BEFORE creating /tmp/cl_alt_on to eliminate boot race)
SAFE_CL=0
if [ -e $D/safe_mode ]; then
    : > /tmp/vw_dio_safe_mode
    : > /tmp/vw_cluster_safe_mode
    SAFE_CL=1
    echo "SAFE_MODE: manual $D/safe_mode present" > /tmp/cluster_fuse.log
else
    if [ -f $D/dio_base_cores ]; then
        base_d=$(cat $D/dio_base_cores 2>/dev/null)
        cur_d=$(ls /mnt/crashlogs/core/dio_manager*.core.gz 2>/dev/null | awk 'END{print NR+0}')
        if [ -n "$base_d" ] && [ "$cur_d" -ge $((base_d + 3)) ]; then
            : > /tmp/vw_dio_safe_mode
            SAFE_CL=1
            echo "FUSE TRIPPED: dio_manager cores >= base+3 (base=$base_d cur=$cur_d)" > /tmp/cluster_fuse.log
        fi
    fi
    if [ -f $D/render_base_cores ]; then
        base_r=$(cat $D/render_base_cores 2>/dev/null)
        cur_r=$(ls /mnt/crashlogs/core/cl_render*.core.gz /mnt/crashlogs/core/clusterd*.core.gz 2>/dev/null | awk 'END{print NR+0}')
        if [ -n "$base_r" ] && [ "$cur_r" -ge $((base_r + 3)) ]; then
            : > /tmp/vw_cluster_safe_mode
            SAFE_CL=1
            echo "FUSE TRIPPED: cl_render/clusterd cores >= base+3 (base=$base_r cur=$cur_r)" >> /tmp/cluster_fuse.log
        fi
    fi
fi

if [ -e $D/disable ] || [ "$SAFE_CL" = "1" ]; then
    rm -f /tmp/cl_alt_on /tmp/vwcn_noRG
    echo "carplay cluster disabled (disable or safe_mode fuse)"
else
    touch /tmp/cl_probe_on /tmp/cl_alt_on /tmp/vwcn_noRG
    echo none > /tmp/cl_alt_cmd
    chmod 666 /tmp/cl_alt_cmd
    if [ -x $D/clusterd ] && ! pidin -p clusterd 2>/dev/null | grep -q clusterd; then
        ( trap "" HUP; exec $D/clusterd $D/cl_render capture=h264 xres=1920 yres=639 mode=stretch ) </dev/null >/dev/null 2>&1 &
        echo "clusterd started"
    fi
fi
# every minute: cap the RAM logs; copy them to a USB drive that has a "cluster_logs" folder (troubleshooting)
(
while true; do
    sleep 60
    for f in /tmp/cl_probe.log /tmp/clusterd.log; do
        if [[ -f $f ]]; then
            set -- $(ls -l $f)
            [[ -n "$5" && "$5" -gt 1000000 ]] && : > $f
        fi
    done
    for m in /fs/usb0_0 /fs/usb1_0 /fs/sda0 /fs/sdb0; do
        if [[ -d $m/cluster_logs ]]; then
            mount -uw $m 2>/dev/null
            # v19.5: per-boot folder chosen by VW_HUD_2 (boot_N); without it (HUD_2 not installed) choose it here
            if [[ ! -f /tmp/cl_bootdir && ! -f /tmp/vwcn_persist.log ]]; then
                n=1; while [[ -d $m/cluster_logs/boot_$n ]]; do n=$((n + 1)); done
                mkdir $m/cluster_logs/boot_$n 2>/dev/null && echo boot_$n > /tmp/cl_bootdir
            fi
            [[ -f /tmp/cl_bootdir ]] && cp -f /tmp/cl_probe.log /tmp/cl_wired.log /tmp/carlife_probe.log /tmp/clusterd.log /tmp/cluster_fuse.log /tmp/cl_render_dbg /tmp/cl_car_dbg /tmp/v23_diag.log /tmp/v23_fallback_v22 /tmp/theme_status.json /tmp/wifi_dev_persist.log /tmp/hostapd_bcm0.log /tmp/wpa_bcm2.log /tmp/dhcp_bcm2.log /tmp/touareg_netd.log $m/cluster_logs/$(cat /tmp/cl_bootdir)/ 2>/dev/null
            sync
        fi
    done
done
) </dev/null >/dev/null 2>&1 &
