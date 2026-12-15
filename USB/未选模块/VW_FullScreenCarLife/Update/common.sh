# shared by install.sh / uninstall.sh (sourced). Sets VP to a runnable copy of vhpatch_carlife.
# Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md.
P=$MOD_PATH/carlife_fullscreen.patch
T=/mnt/app/eso/hmi/lsd/Resources/skin3
VH=$T/viewhandler.zip
INFO=$T/info.txt
D=/mnt/app/eso/bin/apps/carlife_mod
PR=$D/carlife_probe.so
SI=/mnt/system/etc/eso/production/smartphone_integrator.json
VP=
vh_setup() {
    # the USB drive may be mounted noexec: run a copy from /tmp, else from /mnt/app
    for d in /tmp /mnt/app/eso/bin/apps; do
        cp $MOD_PATH/vhpatch_carlife $d/vhpatch_carlife 2>/dev/null && chmod 755 $d/vhpatch_carlife 2>/dev/null
        if [ -n "$($d/vhpatch_carlife check $VH $P 2>/dev/null)" ]; then VP=$d/vhpatch_carlife; return 0; fi
        rm -f $d/vhpatch_carlife 2>/dev/null
    done
    return 1
}
vh_state() { $VP check "$1" $P 2>/dev/null; }
vh_cleanup() { [ -n "$VP" ] && rm -f $VP; }
# same line count, non-empty (awk: the ModKit USB install environment has no wc)
same_lines() { a=$(awk 'END{print NR}' "$1" 2>/dev/null); b=$(awk 'END{print NR}' "$2" 2>/dev/null); [ -n "$a" ] && [ "$a" = "$b" ]; }

# #49. Match a single known CarLife view, including bytecode geometry. Never patch it.
life_keep_supported() {
    awk -F= '
        { sub(/\r$/, "") }
        $1=="Layout.CarLife.Canvas_Dimension.width" { nw++; w=$2 }
        $1=="Layout.CarLife.Canvas_Dimension.height" { nh++; h=$2 }
        END { exit !(nw==1 && nh==1 && w ~ /^1680$/ && h ~ /^760$/) }
    ' "$INFO" || return 1
    "$VP" probe "$VH" "$P" 2>&1 | awk '
        /^probe candidate:/ {
            match_view=($0=="probe candidate: Cm_429C.jxe size=23814 crc=98ef7fe4 [CARLIFE_MAIN]")
            if (match_view) matched++
            candidates++
        }
        match_view && $0 ~ /^  ctor_cand @12948: h=760 x=0 y=0 w=1680$/ { geometry++ }
        END { exit !(matched==1 && candidates==1 && geometry==1) }
    '
}
