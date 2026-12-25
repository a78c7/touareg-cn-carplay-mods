#!/bin/ksh
# VW_WiFi_Dev 开机自启守护脚本（ModKit Persist - CarPlay 零干扰 + 零杀进程 wpa_ctrl 按需临时热点/隔离 SSH 版）
# 核心改进：
#   1) 日常开机默认【不启动 bcm2 扫网、不改写 pf、不拉 sshd】，彻底杜绝博通芯片切信道和重置 hostapd，
#      根治 10 秒重启后无线 CarPlay 需要反复重连 3 次的问题；
#   2) 8080 手机控制台默认直连 CarPlay 私有链路 bcm0 (10.174.189.1:8080)，自带 HTTP/1.1 Keep-Alive；
#   3) 在 8080 网页点击「临时开启热点 / SSH（30 分钟）」后（写入 /tmp/wifi_dev_temp_on）才按需拉起
#      bcm2 + wpa_supplicant + sshd，到期、手动关闭或下次重启车机自动彻底退回零干扰静默模式。
#   4) 兼容开关：创建 /mnt/app/eso/bin/apps/wifi_dev/auto_bcm2 可恢复旧版开机常开热点行为；
#      创建 /mnt/app/eso/bin/apps/wifi_dev/disable 可一键停用。

export PATH=/sbin:/usr/sbin:/bin:/usr/bin:/mnt/app/armle/sbin:/mnt/app/armle/usr/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin:$PATH
export LD_LIBRARY_PATH=/mnt/app/armle/lib:/mnt/app/armle/usr/lib:/eso/lib:/lib:/usr/lib

D=/mnt/app/eso/bin/apps/wifi_dev
LOG=/tmp/wifi_dev_persist.log
WPA_BIN=/mnt/app/armle/usr/sbin/wpa_supplicant-2.5-wapi
HAPD_BIN=/mnt/app/armle/usr/sbin/hostapd-2.5-wapi
PFCTL=/mnt/app/armle/sbin/pfctl
ED_KEY=$D/ssh_host_ed25519_key
TEMP_ON=/tmp/wifi_dev_temp_on
TEMP_OFF=/tmp/wifi_dev_temp_off

if [ ! -x "$D/touareg_netd" ]; then
    echo "ERROR: incomplete WiFi installation; guard not started"
    exit 1
fi
if [ -e "$D/disable" ]; then
    echo "VW_WiFi_Dev disabled" > "$LOG"
    exit 0
fi

# 防止重复拉起多个守护实例
if [ -f /tmp/wifi_dev_guard.pid ]; then
    oldp=$(cat /tmp/wifi_dev_guard.pid 2>/dev/null)
    if [ -n "$oldp" ] && kill -0 "$oldp" 2>/dev/null; then
        exit 0
    fi
fi

echo "=== VW_WiFi_Dev Persist boot (CarPlay-clean zero-kill) ===" > "$LOG"

# 熔断保护（零闪存写入）：若安装后出现了新的 io-pkt-v6-hc 崩溃 core，自动停止自启
if [ -f "$D/iopkt_base_cores" ]; then
    base_c=$(cat "$D/iopkt_base_cores" 2>/dev/null)
    cur_c=$(ls /mnt/crashlogs/core/io-pkt-v6-hc*.core.gz 2>/dev/null | awk 'END{print NR+0}')
    if [ -n "$base_c" ] && [ "$cur_c" -gt "$base_c" ]; then
        echo "FUSE TRIPPED: new io-pkt crash detected (base=$base_c cur=$cur_c), aborting" >> "$LOG"
        exit 0
    fi
fi

SSHD_PID=/tmp/wifi_dev_sshd.pid
SSHD_IP_FILE=/tmp/wifi_dev_sshd.ip
PF_SNAP=/tmp/pf_before_bcm2.conf

ensure_sshd() {
    [ -e "$D/no_ssh" ] && return 0
    bind_ip="${1:-}"
    if [ -z "$bind_ip" ]; then
        bind_ip=$(ifconfig bcm2 2>/dev/null | awk '/inet / && !/inet6/ {print $2; exit}')
    fi
    if [ -z "$bind_ip" ] || [ "$bind_ip" = "0.0.0.0" ]; then
        return 0
    fi
    if [ -f "$SSHD_PID" ]; then
        sp=$(cat "$SSHD_PID" 2>/dev/null)
        old_bip=$(cat "$SSHD_IP_FILE" 2>/dev/null)
        if [ -n "$sp" ] && kill -0 "$sp" 2>/dev/null && [ "$old_bip" = "$bind_ip" ]; then
            return 0
        fi
        [ -n "$sp" ] && kill "$sp" 2>/dev/null
        rm -f "$SSHD_PID" "$SSHD_IP_FILE"
    fi
    SSHD_BIN=""
    if [ -x /usr/sbin/sshd ]; then
        SSHD_BIN=/usr/sbin/sshd
    elif [ -x /mnt/app/armle/usr/sbin/sshd ]; then
        SSHD_BIN=/mnt/app/armle/usr/sbin/sshd
    fi
    if [ -z "$SSHD_BIN" ]; then
        echo "ERROR: sshd binary not found (/usr/sbin/sshd or /mnt/app/armle/usr/sbin/sshd)" >> "$LOG"
        return 1
    fi
    # 优先使用隔离公钥文件 $D/authorized_keys（严防继承二手车遗留陌生公钥）；仅兼容旧版 OTA 未迁移时回退。
    # /mnt/app 运行期只读且祖先目录常为 0775/0777，校验 $D/authorized_keys 为非软链常规文件后关闭 StrictModes，
    # 避免 OpenSSH 7.4 因祖先目录写位静默拒认公钥（#49 / D#61）。
    ak_opt=""
    sm_opt=""
    ak_mode="fallback"
    if [ -f "$D/authorized_keys" ] && [ ! -L "$D/authorized_keys" ] && [ -s "$D/authorized_keys" ]; then
        ak_opt="-o AuthorizedKeysFile=$D/authorized_keys"
        sm_opt="-o StrictModes=no"
        ak_mode="isolated"
    fi
    ls -ld "$D" "$D/authorized_keys" >> "$LOG" 2>&1 || true
    # 仅监听 bcm2 本机 IP + 独立 PidFile，绝不触碰有线网卡(172.16.250.248)原厂 sshd
    key_mode="default"
    if [ -s "$ED_KEY" ]; then
        key_mode="ed25519"
        "$SSHD_BIN" -p 2012 -h "$ED_KEY" -o "ListenAddress=$bind_ip" -o "PidFile=$SSHD_PID" $ak_opt $sm_opt -o PasswordAuthentication=no -o ChallengeResponseAuthentication=no -o PermitRootLogin=without-password </dev/null >> "$LOG" 2>&1
    else
        "$SSHD_BIN" -p 2012 -o "ListenAddress=$bind_ip" -o "PidFile=$SSHD_PID" $ak_opt $sm_opt -o PasswordAuthentication=no -o ChallengeResponseAuthentication=no -o PermitRootLogin=without-password </dev/null >> "$LOG" 2>&1
    fi
    rc=$?
    if [ "$rc" -eq 0 ]; then
        echo "$bind_ip" > "$SSHD_IP_FILE"
        echo "sshd started on $bind_ip:2012 (bin=$SSHD_BIN key=$key_mode ak=$ak_mode)" >> "$LOG"
    else
        rm -f "$SSHD_PID" "$SSHD_IP_FILE"
        echo "ERROR: sshd failed to start on $bind_ip:2012 (rc=$rc bin=$SSHD_BIN key=$key_mode ak=$ak_mode)" >> "$LOG"
        return 1
    fi
}

stop_sshd_listener() {
    if [ -f "$SSHD_PID" ]; then
        sp=$(cat "$SSHD_PID" 2>/dev/null)
        [ -n "$sp" ] && kill "$sp" 2>/dev/null
        rm -f "$SSHD_PID" "$SSHD_IP_FILE"
    fi
}

pf_tries=0
ensure_pf_bcm2() {
    cur_pf=$("$PFCTL" -sr 2>/dev/null)
    if echo "$cur_pf" | grep -q "pass in quick on bcm2.*port = 8080"; then
        if [ -e "$D/no_ssh" ] || echo "$cur_pf" | grep -q "pass in quick on bcm2.*port = 2012"; then
            return 0
        fi
    fi
    if [ "$pf_tries" -ge 3 ]; then
        return 1
    fi
    # 首次改写 pf 前先保存原厂规则快照（按 scrub -> queue -> nat -> filter 顺序，符合 OpenBSD/QNX pf 语法），退出临时模式时精确还原
    if [ ! -s "$PF_SNAP" ]; then
        {
            "$PFCTL" -sr 2>/dev/null | grep "^scrub"
            "$PFCTL" -sq 2>/dev/null | grep -E "^(altq|queue)"
            "$PFCTL" -sn 2>/dev/null
            "$PFCTL" -sr 2>/dev/null | grep -v "^scrub"
        } > "$PF_SNAP" 2>/dev/null
    fi
    if ifconfig ecm0 >/dev/null 2>&1; then
        pf_candidates="/etc/pf.ecm0.conf /etc/pf.conf /etc/pf.mlan0.conf"
    elif echo "$cur_pf" | grep -q "on bcm2"; then
        pf_candidates="/etc/pf.mlan0.conf /etc/pf.conf /etc/pf.ecm0.conf"
    else
        pf_candidates="/etc/pf.conf /etc/pf.mlan0.conf /etc/pf.ecm0.conf"
    fi
    tcp_ports="{2012, 8080}"
    [ -e "$D/no_ssh" ] && tcp_ports="8080"
    pf_tries=$((pf_tries + 1))
    for base_pf in $pf_candidates; do
        [ ! -f "$base_pf" ] && continue
        awk -v tp="$tcp_ports" '
        !done && /block/ && index($0, "$wlan_if") > 0 {
            print "pass out quick on bcm2 all keep state"
            print "pass in quick on bcm2 inet proto udp from any port bootp to any port bootpc keep state"
            print "pass in quick on bcm2 inet proto icmp from any to (bcm2) keep state"
            print "pass in quick on bcm2 inet proto tcp from any to (bcm2) port " tp " keep state"
            print "pass in quick on bcm2 inet proto udp from any to 224.0.0.251 port 5353"
            print "pass in quick on bcm2 inet proto udp from any to (bcm2) port 5353"
            done = 1
        }
        { print }
        ' "$base_pf" > /tmp/pf_bcm2.conf
        if grep -q "pass in quick on bcm2" /tmp/pf_bcm2.conf && "$PFCTL" -nf /tmp/pf_bcm2.conf >> "$LOG" 2>&1; then
            if "$PFCTL" -f /tmp/pf_bcm2.conf >> "$LOG" 2>&1; then
                echo "pf bcm2 loaded (#$pf_tries base=$base_pf)" >> "$LOG"
                return 0
            fi
        fi
    done

    "$PFCTL" -sr 2>/dev/null > /tmp/pf_live_r.tmp
    "$PFCTL" -sn 2>/dev/null > /tmp/pf_live_n.tmp
    "$PFCTL" -sq 2>/dev/null > /tmp/pf_live_q.tmp
    if [ -s /tmp/pf_live_r.tmp ]; then
        for with_q in 1 0; do
            {
                grep "^scrub" /tmp/pf_live_r.tmp 2>/dev/null
                [ "$with_q" -eq 1 ] && grep -E "^(altq|queue)" /tmp/pf_live_q.tmp 2>/dev/null
                cat /tmp/pf_live_n.tmp 2>/dev/null
                echo "pass out quick on bcm2 all keep state"
                echo "pass in quick on bcm2 inet proto udp from any port bootp to any port bootpc keep state"
                echo "pass in quick on bcm2 inet proto icmp from any to (bcm2) keep state"
                echo "pass in quick on bcm2 inet proto tcp from any to (bcm2) port $tcp_ports keep state"
                echo "pass in quick on bcm2 inet proto udp from any to 224.0.0.251 port 5353"
                echo "pass in quick on bcm2 inet proto udp from any to (bcm2) port 5353"
                grep -v "^scrub" /tmp/pf_live_r.tmp 2>/dev/null | grep -v "on bcm2"
            } > /tmp/pf_bcm2.conf
            if "$PFCTL" -nf /tmp/pf_bcm2.conf >> "$LOG" 2>&1; then
                rm -f /tmp/pf_live_r.tmp /tmp/pf_live_n.tmp /tmp/pf_live_q.tmp
                if "$PFCTL" -f /tmp/pf_bcm2.conf >> "$LOG" 2>&1; then
                    echo "pf bcm2 loaded (#$pf_tries base=live_sr_q$with_q)" >> "$LOG"
                    return 0
                fi
                break
            fi
        done
    fi
    rm -f /tmp/pf_live_r.tmp /tmp/pf_live_n.tmp /tmp/pf_live_q.tmp
    echo "pf bcm2 dry-run failed (#$pf_tries)" >> "$LOG"
    return 1
}

stop_bcm2_dhcp() {
    for p in $(pidin arg 2>/dev/null | awk '/dhcp\.client/ && /bcm2/ {print $1}'); do
        kill -9 "$p" 2>/dev/null
    done
}

hapd_tries=0
ensure_hostapd_bcm0() {
    [ -e "$D/no_ap_restore" ] && return 0
    [ ! -s /tmp/ap.config.bcm0 ] && return 0
    [ ! -x "$HAPD_BIN" ] && return 0
    if pidin arg 2>/dev/null | grep "[h]ostapd-2.5-wapi" | grep -q "ap\.config\.bcm0"; then
        return 0
    fi
    if [ "$hapd_tries" -ge 5 ]; then
        return 1
    fi
    hapd_tries=$((hapd_tries + 1))
    ( trap "" HUP; exec "$HAPD_BIN" /tmp/ap.config.bcm0 >/tmp/hostapd_bcm0.log 2>&1 ) </dev/null &
    echo "hostapd restored on bcm0 (#$hapd_tries)" >> "$LOG"
}

start_temp_dev() {
    echo "temp_dev: activating on-demand bcm2 hotspot + SSH" >> "$LOG"
    ensure_sshd
    ensure_pf_bcm2
    if [ -s "$D/wpa.conf" ]; then
        if pidin arg 2>/dev/null | grep "[w]pa_supplicant-2.5-wapi" | grep -q "wifi_dev/wpa\.conf"; then
            echo "temp_dev: managed wpa_supplicant already running on bcm2" >> "$LOG"
        else
            stock_wpas=$(pidin arg 2>/dev/null | awk '$2 ~ /wpa_supplicant-2\.5-wapi/ && !/wifi_dev\/wpa\.conf/ {print $1}')
            if [ -n "$stock_wpas" ]; then
                # 严禁 kill 原厂 wpa_supplicant（会触发 connectionmanager 重载 devnp-qwdi 顶断 bcm0/CarPlay 并杀掉新进程）
                # 改为零杀进程模式：由 touareg_netd 直接经 /var/run/wpa_supplicant/bcm2 控制套接字热注入热点配置
                echo "temp_dev: stock wpa_supplicant active (pids=$stock_wpas) -> zero-kill ctrl_interface mode (delegated to touareg_netd)" >> "$LOG"
            else
                ( trap "" HUP; exec "$WPA_BIN" -D qwdi -i bcm2 -c "$D/wpa.conf" >/tmp/wpa_bcm2.log 2>&1 ) </dev/null &
                echo "wpa_supplicant started on bcm2 (on-demand)" >> "$LOG"
                sleep 3
                ensure_hostapd_bcm0
            fi
        fi
    else
        echo "temp_dev: wpa.conf missing (sshd ready, bcm2 skipped)" >> "$LOG"
    fi
}

TEMP_REMAIN=/tmp/wifi_dev_temp_remain

stop_temp_dev() {
    echo "temp_dev: deactivating bcm2 hotspot + SSH (restoring zero-interference CarPlay)" >> "$LOG"
    had_our_wpa=0
    for p in $(pidin arg 2>/dev/null | awk '$2 ~ /wpa_supplicant-2\.5-wapi/ && /wifi_dev\/wpa\.conf/ {print $1}'); do
        kill "$p" 2>/dev/null
        had_our_wpa=1
    done
    # 仅在我方自启 wpa_supplicant、我方曾为 wpa.conf 拉起 dhcp.client、或仍存我方 wpa_ctrl 注入 ID 表时清理 bcm2 DHCP/IP；
    # 绝不依赖可能跨进程残留的 /tmp/wpa_bcm2_ctrl_state，确保原厂中控 WLAN 托管热点 IP 零误摘且 wpa_ctrl 反向竞态零漏清（Discussion #35）
    if [ "$had_our_wpa" -eq 1 ] || [ "${our_bcm2_dhcp:-0}" -eq 1 ] || [ -f /tmp/wpa_ctrl_netids ]; then
        stop_bcm2_dhcp
        old_ip=$(ifconfig bcm2 2>/dev/null | awk '/inet / && !/inet6/ {print $2; exit}')
        if [ -n "$old_ip" ] && [ "$old_ip" != "0.0.0.0" ]; then
            ifconfig bcm2 delete "$old_ip" 2>/dev/null
        fi
    else
        echo "temp_dev: stock WLAN owns bcm2 (had_our_wpa=0, our_bcm2_dhcp=0) -> preserving bcm2 IP, stopping sshd only" >> "$LOG"
    fi
    our_bcm2_dhcp=0
    stop_sshd_listener
    if [ -s "${PF_SNAP:-/tmp/pf_before_bcm2.conf}" ] && [ -x "${PFCTL:-}" ]; then
        if "$PFCTL" -nf "${PF_SNAP:-/tmp/pf_before_bcm2.conf}" >/dev/null 2>&1; then
            "$PFCTL" -f "${PF_SNAP:-/tmp/pf_before_bcm2.conf}" >> "$LOG" 2>&1 && echo "temp_dev: pf restored from snapshot" >> "$LOG"
        fi
        rm -f "${PF_SNAP:-/tmp/pf_before_bcm2.conf}"
    fi
    pf_tries=0
    rm -f "$TEMP_ON" "$TEMP_OFF" "$TEMP_REMAIN" /tmp/wpa_bcm2_ctrl_state
    if [ "$had_our_wpa" -eq 1 ]; then
        sleep 1
        ensure_hostapd_bcm0
    fi
}

# 后台独立守护循环
(
    trap "" HUP
    echo $$ > /tmp/wifi_dev_guard.pid

    # 等待原车整机开机完成（startupFinishedFlag；兼容部分不写该标记的 P2838：零干扰模式下满 15s 且 bcm0 获 10.x IP 即就绪）
    w=0
    while [ $w -lt 60 ]; do
        [ -e /tmp/startupFinishedFlag ] && break
        if [ ! -e "$D/auto_bcm2" ] && [ "$w" -ge 15 ]; then
            if ifconfig bcm0 2>/dev/null | grep -q "inet 10\."; then
                echo "boot wait: startupFinishedFlag absent at ${w}s, bcm0 10.x ready -> proceeding" >> "$LOG"
                break
            fi
        fi
        sleep 1
        w=$((w + 1))
    done

    # 若未显式开启 auto_bcm2，仅等 3s 让 bcm0 就绪后立刻启动 touareg_netd，绝不碰 qwdi / hostapd / pf！
    if [ -e "$D/auto_bcm2" ]; then
        sleep 20
    else
        sleep 3
    fi
    [ -e "$D/disable" ] && exit 0

    if [ -x "$D/touareg_netd" ]; then
        if ! pidin arg 2>/dev/null | grep -q "[t]ouareg_netd"; then
            ( trap "" HUP; exec "$D/touareg_netd" >/tmp/touareg_netd.log 2>&1 ) </dev/null &
            echo "touareg_netd started (bcm0:8080 primary, zero bcm2 scan)" >> "$LOG"
        fi
    fi

    dev_active=0
    was_bcm2_up=0
    our_bcm2_dhcp=0
    last_dhcp_ts=0
    last_req_sig=""
    temp_left=0
    tick=0

    while true; do
        [ -e "$D/disable" ] && break

        # 每 24 秒保活 touareg_netd
        if [ $((tick % 6)) -eq 0 ]; then
            if [ -x "$D/touareg_netd" ] && ! pidin arg 2>/dev/null | grep -q "[t]ouareg_netd"; then
                ( trap "" HUP; exec "$D/touareg_netd" >/tmp/touareg_netd.log 2>&1 ) </dev/null &
                echo "touareg_netd restarted" >> "$LOG"
            fi
        fi

        # 纯 ksh 倒计时判定临时开发模式（不依赖 date +%s，抗 GPS 校时跳变）
        want_dev=0
        if [ -e "$D/auto_bcm2" ]; then
            want_dev=1
            temp_left=0
        elif [ -e "$TEMP_OFF" ]; then
            rm -f "$TEMP_ON" "$TEMP_OFF" "$TEMP_REMAIN"
            temp_left=0
            last_req_sig=""
            want_dev=0
        elif [ -f "$TEMP_ON" ]; then
            cur_sig=$(cat "$TEMP_ON" 2>/dev/null)
            if [ -n "$cur_sig" ] && [ "$cur_sig" != "$last_req_sig" ]; then
                last_req_sig="$cur_sig"
                temp_left=1800
            fi
            if [ "$temp_left" -gt 0 ]; then
                want_dev=1
                echo "$temp_left" > "$TEMP_REMAIN"
                temp_left=$((temp_left - 4))
                if [ "$temp_left" -le 0 ]; then
                    rm -f "$TEMP_ON" "$TEMP_REMAIN"
                    temp_left=0
                    last_req_sig=""
                fi
            else
                rm -f "$TEMP_ON" "$TEMP_REMAIN"
                last_req_sig=""
                want_dev=0
            fi
        else
            temp_left=0
            last_req_sig=""
            want_dev=0
        fi

        # 按需启停 bcm2 热点 + SSH
        if [ "$want_dev" -eq 1 ]; then
            if [ "$dev_active" -eq 0 ]; then
                start_temp_dev
                dev_active=1
                was_bcm2_up=0
                our_bcm2_dhcp=0
            fi

            if [ $((tick % 6)) -eq 0 ]; then
                ensure_pf_bcm2
            fi

            # 无论自管 wpa.conf 还是原厂中控 WLAN 托管热点，只要 want_dev=1 且 bcm2 已拿到有效 IP 即确保无线 sshd 监听在该 IP（绝不碰有线 sshd）
            ifout=$(ifconfig bcm2 2>/dev/null)
            cur_ip=$(echo "$ifout" | awk '/inet / && !/inet6/ {print $2; exit}')
            if [ -n "$cur_ip" ] && [ "$cur_ip" != "0.0.0.0" ]; then
                ensure_sshd "$cur_ip"
            fi

            # 仅当存在自管 wpa.conf 时才代管 bcm2 DHCP；原厂中控 WLAN 托管热点时绝不干预其 DHCP 或摘除其 IP（Discussion #35）
            if [ -s "$D/wpa.conf" ]; then
                bcm2_linked=0
                if echo "$ifout" | grep -q "status: active"; then
                    bcm2_linked=1
                elif [ -f /tmp/wpa_bcm2_ctrl_state ] && grep -q "^CONNECTED" /tmp/wpa_bcm2_ctrl_state 2>/dev/null; then
                    bcm2_linked=1
                elif [ -f /tmp/wpa_bcm2.log ] && pidin arg 2>/dev/null | grep "[w]pa_supplicant-2.5-wapi" | grep -q "wifi_dev/wpa\.conf"; then
                    last_wpa=$(grep -E "CTRL-EVENT-CONNECTED|CTRL-EVENT-DISCONNECTED|QWDI_EVENT_DISASSOC|CTRL-EVENT-TERMINATING" /tmp/wpa_bcm2.log 2>/dev/null | tail -n 1)
                    case "$last_wpa" in
                        *CTRL-EVENT-CONNECTED*) bcm2_linked=1 ;;
                    esac
                fi
                if [ "$bcm2_linked" -eq 1 ]; then
                    if [ "$was_bcm2_up" -eq 0 ] || [ -z "$cur_ip" ] || [ "$cur_ip" = "0.0.0.0" ]; then
                        now_t=$((tick * 4))
                        if [ $((now_t - last_dhcp_ts)) -ge 15 ] || [ "$was_bcm2_up" -eq 0 ]; then
                            ensure_pf_bcm2
                            ifconfig bcm2 up 2>/dev/null
                            stop_bcm2_dhcp
                            ( trap "" HUP; exec /usr/sbin/dhcp.client -h touareg -H -n -R -t 1 -i bcm2 >/tmp/dhcp_bcm2.log 2>&1 ) </dev/null &
                            our_bcm2_dhcp=1
                            last_dhcp_ts=$now_t
                            echo "bcm2 active -> dhcp requested (prev_ip=$cur_ip)" >> "$LOG"
                        fi
                    fi
                    was_bcm2_up=1
                else
                    if [ "$was_bcm2_up" -eq 1 ]; then
                        stop_bcm2_dhcp
                        old_ip=$(echo "$ifout" | awk '/inet / && !/inet6/ {print $2; exit}')
                        if [ -n "$old_ip" ] && [ "$old_ip" != "0.0.0.0" ]; then
                            ifconfig bcm2 delete "$old_ip" 2>/dev/null
                        fi
                        echo "bcm2 disconnected (cleared $old_ip)" >> "$LOG"
                        was_bcm2_up=0
                        our_bcm2_dhcp=0
                    fi
                fi
            fi
        else
            if [ "$dev_active" -eq 1 ]; then
                stop_temp_dev
                dev_active=0
                was_bcm2_up=0
            fi
        fi

        # 控制内存日志大小 <= 512 KB
        if [ $((tick % 15)) -eq 0 ]; then
            for lf in /tmp/wpa_bcm2.log /tmp/hostapd_bcm0.log /tmp/touareg_netd.log /tmp/dhcp_bcm2.log "$LOG"; do
                if [ -f "$lf" ]; then
                    set -- $(ls -l "$lf")
                    [ -n "$5" ] && [ "$5" -gt 524288 ] && : > "$lf"
                fi
            done
        fi

        tick=$((tick + 1))
        sleep 4
    done
) </dev/null >/dev/null 2>&1 &

echo "VW_WiFi_Dev guard spawned (default CarPlay-clean zero-kill)"
