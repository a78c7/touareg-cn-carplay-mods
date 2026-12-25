#!/bin/ksh
# FREE & OPEN SOURCE: https://github.com/a78c7/touareg-cn-carplay-mods (PolyForm Noncommercial 1.0.0 - DO NOT SELL)
# zz_BootGuard: last check before the signed ModKit base replaces the boot entry.
#
# modkit_install.sh (signed upstream, must not be edited) runs every Mods/*/Update/install.sh in name order and then:
#   cp servicemgrmibhigh servicemgrmibhigh0      <- result is not verified
#   cp <small script>    servicemgrmibhigh       <- happens even if the backup is truncated
# On a full /mnt/app that can leave the unit without a bootable servicemgrmibhigh.
# The base refuses to touch the boot entry when /mnt/persist_new/servicemgrmibhigh.sh is missing, and that file is only
# a temporary copy (modkit.sh deletes it at the end anyway). So: prove the copies fit, or remove it.
# The folder name keeps this script last: every other module has already written its files when it runs.
# Nothing of the original system is changed here.

APP="${BOOTGUARD_APP_ROOT:-/mnt/app}"
PERSIST="${BOOTGUARD_PERSIST_ROOT:-/mnt/persist_new}"
BIN="$APP/eso/bin"
ENTRY="$BIN/servicemgrmibhigh"
ENTRY0="$BIN/servicemgrmibhigh0"
STAGED="$PERSIST/servicemgrmibhigh.sh"
T1="$BIN/servicemgrmibhigh.guard1"
T2="$BIN/servicemgrmibhigh.guard2"
NOTE="$MEDIA_PATH/Logs/_STOP_boot_entry_not_changed.txt"

is_elf() { [ -f "$1" ] && [ "$(dd if="$1" bs=1 skip=1 count=3 2>/dev/null)" = "ELF" ]; }
size_of() { ls -l "$1" 2>/dev/null | awk 'NR==1 { print $5 + 0 }'; }
same_file() {
    sa=$(size_of "$1"); sb=$(size_of "$2")
    [ -n "$sa" ] && [ "$sa" -gt 0 ] && [ "$sa" = "$sb" ] || return 1
    if command -v cmp >/dev/null 2>&1; then
        cmp -s "$1" "$2"
    elif command -v cksum >/dev/null 2>&1; then
        [ "$(cksum < "$1")" = "$(cksum < "$2")" ]
    else
        return 0
    fi
}
clean_trial() { rm -f "$T1" "$T2"; sync; }

stop_base() {
    clean_trial
    echo "ERROR: $1"
    rm -f "$STAGED"
    if [ -e "$STAGED" ]; then mount -uw "$PERSIST" 2>/dev/null; rm -f "$STAGED"; fi
    if [ -e "$STAGED" ]; then
        echo "ERROR: could not stop the base; do NOT cut power, keep the USB logs"
        exit 1
    fi
    sync
    echo "STOPPED: the original boot entry was not changed. 'servicemgrmibhigh.sh not found' in _ModKit_Update.log is expected."
    {
        echo "刷机已提前停下，原车开机程序没有改动，车机可以正常启动。"
        echo "原因：$2"
        echo "这次装的功能可能不完整。请先不要反复重刷，把 Logs 文件夹里的 zz_BootGuard.log 发到项目 Issues 求助（先检查并去掉个人信息）。"
    } > "$NOTE" 2>/dev/null
    exit 1
}

rm -f "$NOTE"
[ -f "$ENTRY" ] || stop_base "$ENTRY not found" "找不到原车开机程序。"
[ -e "$STAGED" ] || { echo "base entry script not staged, nothing to guard"; exit 0; }
[ -s "$STAGED" ] || stop_base "$STAGED is empty (0 bytes)" "待写入的开机脚本为空，原车开机程序不能被覆盖。"
clean_trial

if is_elf "$ENTRY"; then
    # First install (or the unit was updated by the dealer): the base will copy the whole program, then add a script.
    SRC="$ENTRY"
    echo "clean system: checking room for a full backup of $ENTRY ($(size_of "$ENTRY") bytes)"
elif is_elf "$ENTRY0"; then
    # Already installed: only the small script is written again.
    SRC="$STAGED"
    echo "already installed: stock program is $ENTRY0 ($(size_of "$ENTRY0") bytes)"
elif is_elf "$ENTRY0.real"; then
    echo "shop-bypass layout ($ENTRY0.real): the base stops by itself, nothing to guard"
    exit 0
else
    # The base stops here by itself; make the reason visible to the owner.
    stop_base "neither $ENTRY nor $ENTRY0 is a program (unknown boot state)" "开机程序已被别的改装换过，找不到原厂程序。"
fi

# Two verified copies at the same time = room for the backup plus margin, without trusting a free-space figure.
for t in "$T1" "$T2"; do
    if ! cp -f "$SRC" "$t" || ! sync || ! same_file "$SRC" "$t"; then
        stop_base "trial copy $t failed or differs (not enough free space on $APP?)" "车机存储空间不足，原车开机程序无法完整备份。"
    fi
done
clean_trial
if [ -e "$T1" ] || [ -e "$T2" ]; then
    stop_base "cannot remove trial copies" "车机存储无法正常写入。"
fi
echo "OK: boot entry can be backed up completely, base may continue"
exit 0
