#!/bin/ksh
# VW_WiFi_Dev - MH2p 无线自由开发 (bcm2 手机热点 SSH + touareg.local mDNS + 8080 手机配置页)
# ModKit Update 安装脚本（通用 QNX 6.6 MH2p，不修改任何原厂只读系统文件）

export PATH=/sbin:/usr/sbin:/bin:/usr/bin:/mnt/app/armle/sbin:/mnt/app/armle/usr/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin:$PATH
D=/mnt/app/eso/bin/apps/wifi_dev
SSH_DIR=/mnt/app/root/.ssh
AK=$SSH_DIR/authorized_keys

echo "=== VW_WiFi_Dev install ($RELEASE_VERSION) ==="
echo "=== Free & Open Source: https://github.com/a78c7/touareg-cn-carplay-mods (DO NOT SELL) ==="

# 1) 先确保 /mnt/app 已挂载，再执行只读体检与基础组件校验（不锁死单一小版本）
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

# 只读体检：在 ModKit 覆写 servicemgrmibhigh 与写入密钥前检查改装店遗留锁死脚本及陌生 SSH 公钥（不写闪存、不阻断安装）
preflight_readonly_check() {
    _app="${PREFLIGHT_APP_ROOT:-/mnt/app}"
    _ota="${PREFLIGHT_OTA_ROOT:-/mnt/ota}"
    _bin="$_app/eso/bin"
    _entry="$_bin/servicemgrmibhigh"
    _entry0="$_bin/servicemgrmibhigh0"
    _ak="$_app/root/.ssh/authorized_keys"
    _warn=0
    echo "--- preflight (read-only) ---"

    _entry_is_elf=0
    if [ -f "$_entry" ]; then
        _m=$(dd if="$_entry" bs=1 skip=1 count=3 2>/dev/null)
        if [ "$_m" = "ELF" ]; then
            _entry_is_elf=1
            echo "entry: stock ELF"
        elif grep -q "modkit_persist" "$_entry" 2>/dev/null; then
            echo "entry: standard ModKit script"
        else
            _warn=1
            _sz=$(ls -l "$_entry" 2>/dev/null | awk 'NR==1 { print $5 + 0 }')
            echo "WARN: suspected shop / third-party servicemgrmibhigh (${_sz:-?} bytes, missing modkit_persist)"
            awk '
            NF > 0 && shown < 15 {
                sub(/\r$/, "")
                low = tolower($0)
                if (low ~ /(private key|password|passwd|psk|secret|token)/) print "  | [REDACTED]"
                else print "  | " $0
                shown++
            }' "$_entry" 2>/dev/null || true
        fi
    else
        echo "entry: missing ($_entry)"
    fi

    if [ -f "$_entry0" ]; then
        _m0=$(dd if="$_entry0" bs=1 skip=1 count=3 2>/dev/null)
        if [ "$_m0" != "ELF" ]; then
            _warn=1
            echo "WARN: servicemgrmibhigh0 is NOT ELF (ModKit WILL abort with 'error: unknown patch state' and Persist will NOT run)"
        fi
    elif [ "$_entry_is_elf" -eq 0 ]; then
        _warn=1
        echo "WARN: servicemgrmibhigh0 is MISSING while servicemgrmibhigh is not ELF (ModKit WILL abort with 'error: unknown patch state' and Persist will NOT run; see Issue #16)"
        for _sf in "$_bin"/servicemgrmibhigh*; do
            [ -e "$_sf" ] || continue
            ls -l "$_sf" 2>/dev/null || true
        done
    fi

    if [ -e "$_bin/del" ] || [ -e "$_bin/shadow" ]; then
        _warn=1
        echo "WARN: suspected shop anti-tamper files (del/shadow) detected -- boot entry may be restored ~2min after boot (see Issue #10)"
        [ -e "$_bin/del" ] && ls -l "$_bin/del" 2>/dev/null || true
        [ -e "$_bin/shadow" ] && ls -l "$_bin/shadow" 2>/dev/null || true
    fi

    if [ -e "$_app/eso/hmi/lsd/.j" ] || [ -e "$_bin/autorunner" ]; then
        _warn=1
        echo "WARN: suspected shop payload/hook files (.j / challenge.pub / autorunner) detected (see Issue #16)"
        [ -e "$_app/eso/hmi/lsd/.j" ] && ls -l "$_app/eso/hmi/lsd/.j" 2>/dev/null || true
        [ -e "$_ota/challenge.pub" ] && ls -l "$_ota/challenge.pub" 2>/dev/null || true
        [ -e "$_bin/autorunner" ] && ls -l "$_bin/autorunner" 2>/dev/null || true
    fi

    _dio="$_bin/apps/dio_manager"
    _dio_org="$_bin/apps/dio_manager.org"
    _dio_comp=""
    for _df in "$_bin/apps"/dio_manager*; do
        [ -e "$_df" ] || continue
        _dbn="${_df##*/}"
        [ "$_dbn" = "dio_manager" ] && continue
        _dio_comp="${_dio_comp:+$_dio_comp }$_dbn"
    done
    if [ -e "$_dio_org" ]; then
        _warn=1
        echo "WARN: suspected shop dio_manager replacement detected (dio_manager.org present; do NOT restore servicemgrmibhigh without also restoring stock dio_manager; see Issue #16)"
        for _df in "$_bin/apps"/dio_manager*; do
            [ -e "$_df" ] && ls -l "$_df" 2>/dev/null || true
        done
    elif [ -n "$_dio_comp" ]; then
        _warn=1
        echo "WARN: suspected shop / HiCar dio_manager replacement detected (companion file(s): $_dio_comp; LD_PRELOAD may be blocked, see Issues #16/#41/#42)"
        for _df in "$_bin/apps"/dio_manager*; do
            [ -e "$_df" ] && ls -l "$_df" 2>/dev/null || true
        done
    fi
    if [ -f "$_dio" ] && [ ! -e "$_dio_org" ]; then
        _dsz=$(ls -l "$_dio" 2>/dev/null | awk 'NR==1 { print $5 + 0 }')
        if [ -n "$_dsz" ] && [ "$_dsz" -gt 0 ] && [ "$_dsz" -lt 500000 ]; then
            _warn=1
            echo "WARN: dio_manager size is unusually small (${_dsz} bytes < 500000; stock is ~958KB, may be a shop wrapper; see Issue #16)"
            ls -l "$_dio" 2>/dev/null || true
        fi
    fi

    _bp="$_app/eso/hmi/lsd/config/bundles.properties"
    if [ -f "$_bp" ]; then
        _slot97=$(awk '
        {
            sub(/\r$/, "")
            if ($0 ~ /^[ \t]*Bundle\.(Name|Activator)\.97[ \t]*=/) {
                if ($0 !~ /VWClusterNav/ && $0 !~ /vwcn/) print $0
            }
        }
        ' "$_bp" 2>/dev/null)
        if [ -n "$_slot97" ]; then
            _warn=1
            echo "WARN: bundles.properties slot 97 is occupied by a third-party bundle (VW_HUD_2 will abort to avoid conflict; see Issues #41/#42):"
            printf '%s\n' "$_slot97"
        fi
    fi

    if [ -f "$_ota/modkit/Logs/_ModKit_Persist.log" ]; then
        echo "persist log: present"
    else
        echo "persist log: absent (normal on first install)"
    fi
    if [ -d "$_ota/modkit/Mods" ]; then
        _mods=""
        for _d in "$_ota/modkit/Mods"/*; do
            [ -d "$_d" ] || continue
            _bn="${_d##*/}"
            _mods="$_mods $_bn"
            case "$_bn" in
                VW_*|AppleCarPlay|AndroidAuto) ;;
                *)
                    if [ -f "$_d/Persist/install.sh" ]; then
                        if grep -qi "sshd" "$_d/Persist/install.sh" 2>/dev/null || grep -qi "challenge" "$_d/Persist/install.sh" 2>/dev/null; then
                            _warn=1
                            echo "WARN: third-party Persist mod '$_bn' references sshd/challenge"
                        fi
                    fi
                    ;;
            esac
        done
        [ -n "$_mods" ] && echo "existing mods:$_mods"
    fi

    if [ -f "$_ak" ]; then
        _ext=$(awk '
        {
            sub(/\r$/, "")
            if ($0 ~ /^[ \t]*$/ || $0 ~ /^[ \t]*#/) next
            if ($0 ~ /VW_WiFi_Dev_Managed/) next
            cnt++
            ki = 1
            for (i = 1; i <= NF; i++) {
                if ($i ~ /^(ssh-|ecdsa-|sk-)/) { ki = i; break }
            }
            ktype = $ki
            kbody = (ki + 1 <= NF) ? $(ki + 1) : ""
            tail = (length(kbody) > 8) ? substr(kbody, length(kbody) - 7) : kbody
            cmt = ""
            for (i = ki + 2; i <= NF; i++) cmt = (cmt == "" ? $i : cmt " " $i)
            printf "  key#%d: %s ...%s %s\n", cnt, ktype, tail, cmt
        }
        ' "$_ak" 2>/dev/null)
        if [ -n "$_ext" ]; then
            _warn=1
            echo "WARN: non-managed SSH public key(s) found in authorized_keys (verify before enabling :2012 SSH):"
            echo "$_ext"
        fi
    fi

    if [ -e "$_ota/challenge.pub" ] && [ ! -e "$_app/eso/hmi/lsd/.j" ] && [ ! -e "$_bin/autorunner" ]; then
        if [ "$_warn" -eq 0 ]; then
            echo "INFO: standalone challenge.pub; no other preflight indicators"
        else
            echo "WARN: challenge.pub alongside other preflight findings"
        fi
    fi
    if [ "$_warn" -eq 0 ]; then
        echo "preflight: clean"
    else
        echo "preflight: warnings found (read-only check, continuing install; see docs/07 sec.12 & Issues #10/#16)"
    fi
    echo "--- end preflight ---"
}
preflight_readonly_check || true
if [ ! -x /mnt/app/armle/usr/sbin/wpa_supplicant-2.5-wapi ]; then
    echo "abort: wpa_supplicant-2.5-wapi not found"
    exit 0
fi
if [ ! -f "$MOD_PATH/touareg_netd" ]; then
    echo "abort: touareg_netd missing on USB"
    exit 0
fi

SSH_MODE=1
if [ -f "$MOD_PATH/no_ssh" ] || [ ! -s "$MOD_PATH/authorized_keys" ]; then
    SSH_MODE=0
else
    _ak_cnt=$(awk '
        NR == 1 { sub(/^\357\273\277/, "") }
        { sub(/\r$/, ""); sub(/^[ \t]+/, "") }
        /^$/ || /^#/ { next }
        /^(ssh-ed25519|ssh-rsa|ecdsa-sha2-nistp(256|384|521))[ \t]+[A-Za-z0-9+\/=]+/ { c++; next }
        { bad++ }
        END { print (c+0) " " (bad+0) }
    ' "$MOD_PATH/authorized_keys" 2>/dev/null)
    _ak_good=$(echo "$_ak_cnt" | awk '{print $1+0}')
    _ak_bad=$(echo "$_ak_cnt" | awk '{print $2+0}')
    if [ "${_ak_bad:-0}" -gt 0 ]; then
        echo "warn: ignored $_ak_bad invalid line(s) in authorized_keys"
    fi
    if [ "${_ak_good:-0}" -eq 0 ]; then
        echo "warn: authorized_keys has no valid SSH public key line; disabling SSH mode"
        SSH_MODE=0
    fi
fi
if [ "$SSH_MODE" -eq 1 ]; then
    if [ ! -x /usr/sbin/sshd ] && [ ! -x /mnt/app/armle/usr/sbin/sshd ]; then
        echo "abort: sshd not found"
        exit 0
    fi
    if [ ! -s "$MOD_PATH/ssh_host_ed25519_key" ] && [ ! -s "$D/ssh_host_ed25519_key" ]; then
        echo "abort: host key missing - run configurator first"
        exit 0
    fi
fi

if [ ! -f "$MOD_PATH/wpa.conf" ] && [ ! -f "$D/wpa.conf" ]; then
    echo "info: no wpa.conf on USB (CarPlay bcm0 10.174.189.1:8080 console works out of the box; hotspot can be added later in 8080 web UI)"
fi
mount -uw /mnt/app || { echo "ERROR: WiFi update write failed"; exit 1; }

mkdir -p "$D" || { echo "ERROR: WiFi update write failed"; exit 1; }
chmod 700 "$D" || { echo "ERROR: WiFi update write failed"; exit 1; }

# 2) 安装 touareg_netd（同分区 .new -> mv 原子替换）
cp -v "$MOD_PATH/touareg_netd" "$D/touareg_netd.new" && chmod 755 "$D/touareg_netd.new" && mv -f "$D/touareg_netd.new" "$D/touareg_netd" || { echo "ERROR: WiFi update write failed"; exit 1; }

# 3) 安装管理口令 web.pin（兼容旧版平滑升级：U 盘提供则覆盖，否则保留车机既有口令；
#    若旧版未配置过 web.pin，由 touareg_netd 首次启动自动生成 6 位随机口令并在仪表屏显示）
if [ -s "$MOD_PATH/web.pin" ]; then
    cp -v "$MOD_PATH/web.pin" "$D/web.pin.new" && chmod 600 "$D/web.pin.new" && mv -f "$D/web.pin.new" "$D/web.pin" || { echo "ERROR: WiFi update write failed"; exit 1; }
    rm -f "$D/web.pin.unconfirmed"
elif [ -s "$D/web.pin" ]; then
    echo "info: keeping existing web.pin on head unit"
else
    echo "info: no web.pin found; touareg_netd will auto-generate a random 6-digit PIN on first boot"
fi

# 4) 安装 Wi-Fi 热点配置（如 U 盘有配置则覆盖并备份旧版）
if [ -f "$MOD_PATH/wpa.conf" ]; then
    [ -f "$D/wpa.conf" ] && cp -f "$D/wpa.conf" "$D/wpa.conf.bak"
    cp -v "$MOD_PATH/wpa.conf" "$D/wpa.conf.new" && chmod 600 "$D/wpa.conf.new" && mv -f "$D/wpa.conf.new" "$D/wpa.conf" || { echo "ERROR: WiFi update write failed"; exit 1; }
else
    echo "warn: wpa.conf missing on USB (keeping existing)"
fi

# 4.5) 同步开机自动连热点开关（桌面「改装设置」明确下发 auto_bcm2 / no_auto_bcm2 时生效，手动刷旧目录时保留车机原设置）
if [ -f "$MOD_PATH/auto_bcm2" ]; then
    : > "$D/auto_bcm2"
    echo "hotspot mode: auto_bcm2 enabled (always-on at boot)"
elif [ -f "$MOD_PATH/no_auto_bcm2" ]; then
    rm -f "$D/auto_bcm2"
    echo "hotspot mode: CarPlay-clean on-demand (default)"
fi

# 5) 按模式配置终端开发开关与密钥
if [ "$SSH_MODE" -eq 1 ]; then
    rm -f "$D/no_ssh"
    if [ ! -s "$D/ssh_host_ed25519_key" ]; then
        cp -v "$MOD_PATH/ssh_host_ed25519_key" "$D/ssh_host_ed25519_key.new" && chmod 600 "$D/ssh_host_ed25519_key.new" && mv -f "$D/ssh_host_ed25519_key.new" "$D/ssh_host_ed25519_key" || { echo "ERROR: WiFi update write failed"; exit 1; }
        [ -f "$MOD_PATH/ssh_host_ed25519_key.pub" ] && cp -v "$MOD_PATH/ssh_host_ed25519_key.pub" "$D/ssh_host_ed25519_key.pub" && chmod 644 "$D/ssh_host_ed25519_key.pub"
    else
        echo "keep existing host key"
    fi
    # 同步写入隔离公钥文件 $D/authorized_keys（剥离 UTF-8 BOM 与 CRLF，仅保留合法 SSH 公钥行）
    awk '
        NR == 1 { b = "\357\273\277"; if (index($0, b) == 1) $0 = substr($0, length(b) + 1) }
        { sub(/\r$/, ""); sub(/^[ \t]+/, "") }
        /^$/ || /^#/ { next }
        !/^(ssh-ed25519|ssh-rsa|ecdsa-sha2-nistp(256|384|521))[ \t]+[A-Za-z0-9+\/=]+/ { next }
        /VW_WiFi_Dev_Managed/ { print $0; next }
        { print $0 " VW_WiFi_Dev_Managed" }
    ' "$MOD_PATH/authorized_keys" > "$D/authorized_keys.new" || { echo "ERROR: WiFi update write failed"; exit 1; }
    chmod 600 "$D/authorized_keys.new" || { echo "ERROR: WiFi update write failed"; exit 1; }
    mv -f "$D/authorized_keys.new" "$D/authorized_keys" || { echo "ERROR: WiFi update write failed"; exit 1; }
    ls -ld /mnt/app /mnt/app/eso /mnt/app/eso/bin /mnt/app/eso/bin/apps "$D" "$D/authorized_keys" 2>/dev/null || true
    # 兼容保留 /mnt/app/root/.ssh/authorized_keys 同步（确保既有有线/回滚链路零中断）
    mkdir -p "$SSH_DIR"
    chmod 700 "$SSH_DIR"
    mkdir -p "$MOD_PATH/Backup"
    if [ -f "$AK" ] && [ ! -f "$MOD_PATH/Backup/authorized_keys.orig" ]; then
        cp -f "$AK" "$MOD_PATH/Backup/authorized_keys.orig"
    fi
    if [ -f "$AK" ]; then
        awk '!/VW_WiFi_Dev_Managed/' "$AK" > "$AK.new" || { echo "ERROR: existing keys unreadable"; exit 1; }
    else
        : > "$AK.new"
    fi
    cat "$D/authorized_keys" >> "$AK.new" || { echo "ERROR: WiFi update write failed"; exit 1; }
    chmod 600 "$AK.new" || { echo "ERROR: WiFi update write failed"; exit 1; }
    mv -f "$AK.new" "$AK" || { echo "ERROR: WiFi update write failed"; exit 1; }
    ak_n=$(awk 'END{print NR+0}' "$D/authorized_keys")
    echo "ssh authorized_keys installed (isolated lines=$ak_n)"
else
    : > "$D/no_ssh"
    rm -f "$D/authorized_keys"
    if [ -f "$AK" ]; then
        awk '!/VW_WiFi_Dev_Managed/' "$AK" > "$AK.new" || { echo "ERROR: existing keys unreadable"; exit 1; }
        chmod 600 "$AK.new" || { echo "ERROR: WiFi update write failed"; exit 1; }
        mv -f "$AK.new" "$AK" || { echo "ERROR: WiFi update write failed"; exit 1; }
    fi
    echo "console-only mode (8080)"
fi

ls /mnt/crashlogs/core/io-pkt-v6-hc*.core.gz 2>/dev/null | awk 'END{print NR+0}' > "$D/iopkt_base_cores"
echo "v25.4.4" > "$D/ota_version" || { echo "ERROR: WiFi update write failed"; exit 1; }
rm -f "$D/disable"
sync
# 注意：绝不能在此执行 mount -ur /mnt/app，上游 modkit_install.sh 后续仍需写入 /mnt/app/eso/bin/servicemgrmibhigh
echo "=== VW_WiFi_Dev install done ==="
