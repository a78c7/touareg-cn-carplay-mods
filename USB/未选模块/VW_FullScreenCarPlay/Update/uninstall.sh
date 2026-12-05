#!/bin/ksh
# Undo full-screen CarPlay in place (never overwrites skin3/viewhandler.zip or skin3/info.txt
# with whole-file USB backups, so coexisting VW_FullScreenCarLife patches are preserved intact):
# - Reverts ONLY CarPlay/AndroidAuto entries inside skin3/viewhandler.zip via vhpatch revert,
#   committed via same-partition .new -> mv atomic replace.
# - Reverts ONLY Layout.Carplay.Canvas_Dimension (1673x748 -> 1152x592) inside skin3/info.txt
#   in place, preserving CRLF line endings and any CarLife keys, via .new -> mv atomic replace.
echo "firmware: $RELEASE_VERSION"
[[ ! -e "/mnt/app/eso" ]] && mount -t qnx6 /dev/mnanda0t177.1 /mnt/app
mount -uw /mnt/app
. $MOD_PATH/common.sh
vh_setup || { echo "vhpatch cannot run on this unit, viewhandler.zip not touched"; VP=; }

if [ -n "$VP" ]; then
    ST=$(vh_state $VH)
    echo "skin3 viewhandler.zip: $ST"
    $VP probe $VH $P 2>&1 || true
    if [ "$ST" = "patched" ]; then
        rm -f "$VH.new"
        $VP revert "$VH" "$P" "$VH.new"
        if [ "$(vh_state "$VH.new")" = "stock" ]; then
            chmod 644 "$VH.new" 2>/dev/null || true
            mv -f "$VH.new" "$VH"
            sync
            echo "viewhandler.zip reverted in place, now: $(vh_state $VH)"
        else
            rm -f "$VH.new"
            echo "revert failed, viewhandler.zip not touched"
        fi
    elif [ "$ST" = "stock" ]; then
        echo "viewhandler.zip already stock"
    else
        echo "viewhandler.zip is not the version this mod patched, not touched"
    fi
    vh_cleanup
fi

# skin3/info.txt: CRLF line ends -> no $ anchors; only touch Layout.Carplay.Canvas_Dimension.*
if grep -q "Carplay.Canvas_Dimension.width=1673" "$INFO"; then
    rm -f "$INFO.new"
    sed -e 's/^Layout\.Carplay\.Canvas_Dimension\.width=1673/Layout.Carplay.Canvas_Dimension.width=1152/' \
        -e 's/^Layout\.Carplay\.Canvas_Dimension\.height=748/Layout.Carplay.Canvas_Dimension.height=592/' "$INFO" > "$INFO.new"
    if grep -q "Layout\.Carplay\.Canvas_Dimension\.width=1152" "$INFO.new" \
       && grep -q "Layout\.Carplay\.Canvas_Dimension\.height=592" "$INFO.new" \
       && same_lines "$INFO.new" "$INFO"; then
        chmod 644 "$INFO.new" 2>/dev/null || true
        mv -f "$INFO.new" "$INFO"
        sync
        echo "info.txt CarPlay restored in place:"; grep Carplay "$INFO"
    else
        rm -f "$INFO.new"
        echo "info.txt in-place restore failed, not touched"
    fi
else
    echo "info.txt CarPlay not patched, skipped"
fi
sync
