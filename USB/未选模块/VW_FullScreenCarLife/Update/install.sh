#!/bin/ksh
# FREE & OPEN SOURCE: https://github.com/a78c7/touareg-cn-carplay-mods (PolyForm Noncommercial 1.0.0 - DO NOT SELL)
echo "=== Free & Open Source: https://github.com/a78c7/touareg-cn-carplay-mods (DO NOT SELL) ==="
# VW Touareg CN P-series (MH2p_CN_VWG36_P*, pre-facelift 15" Discover Premium skin3 only;
# excludes 9.2" Discover Pro & MIB3/Asterix facelift) full-screen Baidu CarLife enhancement.
#
# 功能清单（100% 独立于全屏 CarPlay / AndroidAuto / VW_HUD_*，原地可逆卸载）：
#   1. 15 寸满屏点对点无黑边：vhpatch_carlife 仅原地修补车机自有 skin3/viewhandler.zip 中的 CarLife
#      编译视图 Cm_429C.jxe（19 字节，精确补丁表 + 跨 P 版字节码指纹兜底），skin3/info.txt CarLife 画布
#      1152x592 -> 1673x748，默认 res.conf 锁定 1664 736 20（16px 宏块对齐 @20fps）。
#   2. 2016 原厂 SDK 防崩护盾 + 屏蔽原厂仪表「导航已在移动设备上激活」弹窗。
#   3. 百度导航转向信息上挡风玻璃 HUD 与仪表导航卡（需车机已装 VWClusterNav_v6.jar，拔线约 1 秒抗 SIGKILL 自清）。
#   4. 可选防蓝牙听歌抢焦点开关（bt_audio_lock，默认关闭）：
#      如需保留车机蓝牙听歌同时仅走 USB 播报导航语音，可在车机创建
#      /mnt/app/eso/bin/apps/carlife_mod/bt_audio_lock（永久）或 /tmp/carlife_bt_audio_lock（本次上电临时生效）。
#
# Originals are backed up per RELEASE_VERSION on USB (backup/) first; uninstall.sh reverts in place.
# Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md.

case "$RELEASE_VERSION" in
    MH2p_CN_VWG36_P*) ;;
    *) echo "abort: built for CN VW Touareg P-series (MH2p_CN_VWG36_P*), this unit is $RELEASE_VERSION"; exit 0 ;;
esac
echo "firmware: $RELEASE_VERSION"

touch $MOD_PATH/test.txt
if [[ ! -e $MOD_PATH/test.txt ]]; then echo "abort: USB is write protected"; exit 0; fi
rm -f $MOD_PATH/test.txt

for f in vhpatch_carlife carlife_fullscreen.patch carlife_probe.so common.sh; do
    [[ ! -f $MOD_PATH/$f ]] && { echo "abort: $f missing on USB"; exit 0; }
done

[[ ! -e "/mnt/app/eso" ]] && mount -t qnx6 /dev/mnanda0t177.1 /mnt/app
[[ ! -e "/mnt/system/etc" ]] && mount -o noatime,nosuid,noexec /dev/fs0p1 /mnt/system
mount -uw /mnt/app

. $MOD_PATH/common.sh
# Scope the edit to the exact object and reject unknown layouts before changing installed files.
if [ ! -s "$MEDIA_PATH/smartphone_env.awk" ] ||
   ! awk -v mod=life -v op=add -f "$MEDIA_PATH/smartphone_env.awk" "$SI" > /tmp/si_life.json ||
   ! same_lines /tmp/si_life.json "$SI"; then
    echo "ERROR: life shared configuration preflight failed; check full USB package and envs"
    exit 1
fi
vh_setup || { echo "abort: vhpatch_carlife cannot run on this unit, nothing touched"; exit 0; }

KEEP=0
if [ -f "$MOD_PATH/keep_view" ]; then
    HUD_USB=$MEDIA_PATH/Mods/VW_HUD_2_ClusterNav
    if [ -f "$HUD_USB/uninstall.txt" ] ||
       { [ ! -s /mnt/app/eso/hmi/lsd/jars/VWClusterNav_v6.jar ] &&
         [ ! -s "$HUD_USB/Update/VWClusterNav_v6.jar" ]; }; then
        echo "ERROR: CarLife keep_view requires VW_HUD_2_ClusterNav"
        vh_cleanup
        exit 1
    fi
    if [ "$(vh_state "$VH")" != unknown ] || ! life_keep_supported; then
        echo "ERROR: CarLife keep_view needs the known 1680x760 view AND canvas. No changes."
        vh_cleanup
        exit 1
    fi
    if [ -e "$D" ] && [ ! -f "$D/keep_view" ] &&
       { [ -e "$PR" ] || [ -e "$D/res.conf" ] || [ -e "$D/disable" ]; }; then
        echo "ERROR: existing CarLife install needs review before keep_view"
        vh_cleanup
        exit 1
    fi
    KEEP=1
elif [ -f "$D/keep_view" ]; then
    echo "ERROR: CarLife keep_view installed; select it again or uninstall first"
    vh_cleanup
    exit 1
fi
mkdir -p "$MOD_PATH/backup" "$D" || { vh_cleanup; exit 1; }
BK_VH=$MOD_PATH/backup/viewhandler_${RELEASE_VERSION}.zip
BK_INFO=$MOD_PATH/backup/info_${RELEASE_VERSION}.txt
BK_SI=$MOD_PATH/backup/smartphone_integrator_${RELEASE_VERSION}.json

# ---- 1. viewhandler.zip（仅改 CarLife Cm_429C.jxe 19B，绝不碰 CarPlay/AA/MirrorLink）----
if [ ! -e "$BK_SI" ]; then
    cp -v "$SI" "$BK_SI" || { echo "ERROR: cannot back up shared configuration"; vh_cleanup; exit 1; }
fi
if [ "$KEEP" = 1 ]; then
    echo "CarLife keep_view: verified, preserving viewhandler.zip and info.txt"
    vh_cleanup
    echo 1 > "$D/keep_view.new" && chmod 644 "$D/keep_view.new" && mv -f "$D/keep_view.new" "$D/keep_view" || exit 1
else
# ---- 0. 修改 viewhandler.zip 前先预检 info.txt CarLife 画布尺寸，遇非预期尺寸立即退出，绝不半途污染系统 ----
if [ ! -f "$INFO" ]; then
    echo "ERROR: $INFO not found, nothing touched"; vh_cleanup; exit 1
fi
echo "skin3 info.txt CarLife canvas:"; grep CarLife "$INFO"
INFO_STATE=$(awk -F= '
    { sub(/\r$/, "") }
    $1=="Layout.CarLife.Canvas_Dimension.width" { nw++; w=$2 }
    $1=="Layout.CarLife.Canvas_Dimension.height" { nh++; h=$2 }
    END {
        if (nw==1 && nh==1 && w=="1673" && h=="748") print "patched"
        else if (nw==1 && nh==1 && w=="1152" && h=="592") print "stock"
        else print "unexpected"
    }
' "$INFO")
if [ "$INFO_STATE" = "stock" ]; then
    sed -e 's/^Layout.CarLife.Canvas_Dimension.width=1152/Layout.CarLife.Canvas_Dimension.width=1673/' \
        -e 's/^Layout.CarLife.Canvas_Dimension.height=592/Layout.CarLife.Canvas_Dimension.height=748/' "$INFO" > /tmp/info_cl_new.txt
    if ! grep -q "Layout.CarLife.Canvas_Dimension.width=1673" /tmp/info_cl_new.txt \
       || ! grep -q "Layout.CarLife.Canvas_Dimension.height=748" /tmp/info_cl_new.txt \
       || ! same_lines /tmp/info_cl_new.txt "$INFO"; then
        echo "ERROR: info.txt edit preflight failed, nothing touched"
        rm -f /tmp/info_cl_new.txt; vh_cleanup; exit 1
    fi
elif [ "$INFO_STATE" != "patched" ]; then
    echo "ERROR: unexpected info.txt CarLife entries, nothing touched"
    vh_cleanup; exit 1
fi

ST=$(vh_state $VH)
echo "skin3 viewhandler.zip CarLife: $ST"
$VP probe $VH $P 2>&1 || true
case "$ST" in
patched)
    echo "viewhandler.zip CarLife already patched" ;;
stock)
    [ "$(vh_state $BK_VH)" = "stock" ] || cp -v $VH $BK_VH
    if [ "$(vh_state $BK_VH)" != "stock" ]; then echo "abort: backup to USB failed, nothing touched"; rm -f /tmp/info_cl_new.txt; vh_cleanup; exit 0; fi
    rm -f $MOD_PATH/backup/viewhandler_cl.new.zip
    $VP apply $VH $P $MOD_PATH/backup/viewhandler_cl.new.zip
    if [ "$(vh_state $MOD_PATH/backup/viewhandler_cl.new.zip)" != "patched" ]; then
        echo "abort: patching failed, nothing touched"; rm -f $MOD_PATH/backup/viewhandler_cl.new.zip /tmp/info_cl_new.txt; vh_cleanup; exit 0
    fi
    rm -f $VH.new
    cp -v $MOD_PATH/backup/viewhandler_cl.new.zip $VH.new
    sync
    if [ "$(vh_state $VH.new)" != "patched" ]; then
        rm -f $VH.new; sync
        echo "abort: staging copy to /mnt/app failed verification, original untouched"; rm -f $MOD_PATH/backup/viewhandler_cl.new.zip /tmp/info_cl_new.txt; vh_cleanup; exit 0
    fi
    chmod 644 $VH.new && mv -f $VH.new $VH
    sync
    if [ "$(vh_state $VH)" != "patched" ]; then
        echo "copy failed, restoring original"; cp -v $BK_VH $VH.new && chmod 644 $VH.new && mv -f $VH.new $VH; sync; rm -f $MOD_PATH/backup/viewhandler_cl.new.zip /tmp/info_cl_new.txt; vh_cleanup; exit 0
    fi
    rm -f $MOD_PATH/backup/viewhandler_cl.new.zip
    echo "viewhandler.zip CarLife patched" ;;
*)
    echo "abort: viewhandler.zip CarLife is neither stock nor patched by this mod. Nothing touched."; rm -f /tmp/info_cl_new.txt; vh_cleanup; exit 0 ;;
esac
vh_cleanup

# ---- 2. info.txt（仅改 Layout.CarLife.Canvas_Dimension，保留 CRLF 与 CarPlay 配置）----
if [ "$INFO_STATE" = "patched" ]; then
    echo "info.txt CarLife already patched"
else
    [[ ! -e $BK_INFO ]] && cp -v "$INFO" "$BK_INFO"
    cp -v /tmp/info_cl_new.txt "$INFO.new" && chmod 644 "$INFO.new" && mv -f "$INFO.new" "$INFO" || {
        echo "ERROR: info.txt write failed"
        rm -f "$INFO.new" /tmp/info_cl_new.txt
        exit 1
    }
    sync
    echo "new info.txt CarLife canvas:"; grep CarLife "$INFO"
    rm -f /tmp/info_cl_new.txt
fi

fi # normal full-screen mode

# ---- 3. 安装 carlife_probe.so 与默认 res.conf（1664 736 20）----
cp -v $MOD_PATH/carlife_probe.so $D/carlife_probe.so.new && chmod 755 $D/carlife_probe.so.new && mv -f $D/carlife_probe.so.new $PR || { echo "ERROR: failed to install CarLife library"; exit 1; }

if [ "$KEEP" = 1 ]; then
    echo "CarLife: keeping existing resolution and touch parameters"
elif [[ ! -f $D/res.conf ]]; then
    echo "1664 736 20" > $D/res.conf && chmod 644 $D/res.conf
    echo "res.conf created: 1664 736 20"
else
    echo "res.conf preserved: $(cat $D/res.conf 2>/dev/null)"
fi

# 清理残留禁用/临时调频标记（默认不启用 bt_audio_lock，保留用户既有选择）
if [ "$KEEP" = 0 ]; then rm -f $D/disable /tmp/carlife_probe_off /tmp/carlife_fps_req; fi

mount -uw /mnt/system || { echo "ERROR: cannot mount system writable"; exit 1; }
cp -v /tmp/si_life.json "$SI.new" && chmod 644 "$SI.new" && mv -f "$SI.new" "$SI" || {
    echo "ERROR: life configuration write failed; keeping installed libraries"
    exit 1
}
rm -f /tmp/si_life.json
sync
if [[ -f /mnt/app/eso/hmi/lsd/jars/VWClusterNav_v6.jar ]]; then
    echo "detected VWClusterNav_v6.jar: CarLife HUD & cluster turn card enabled"
else
    echo "note: VWClusterNav_v6.jar not found yet; navigation requires VW_HUD_2_ClusterNav"
fi
[ "$KEEP" = 1 ] || echo "note: optional bt_audio_lock is OFF by default (create $D/bt_audio_lock to keep VW BT music while using CarLife nav TTS)"

sync
echo "done"
