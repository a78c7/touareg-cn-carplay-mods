// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
// Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md

package main

import (
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
)

func TestOpenSSHKeyGenAndWpaConf(t *testing.T) {
	priv, pub, err := genEd25519OpenSSH("test-owner")
	if err != nil {
		t.Fatalf("genEd25519OpenSSH: %v", err)
	}
	tmp := t.TempDir()
	privFile := filepath.Join(tmp, "id_ed25519")
	if err := os.WriteFile(privFile, []byte(priv), 0o600); err != nil {
		t.Fatal(err)
	}
	// 使用系统真实的 ssh-keygen 校验私钥完整性并反推公钥比对
	if _, err := exec.LookPath("ssh-keygen"); err == nil {
		derived, err := exec.Command("ssh-keygen", "-y", "-f", privFile).CombinedOutput()
		if err != nil {
			t.Fatalf("ssh-keygen -y failed: %v\n%s", err, string(derived))
		}
		wantFields := strings.Fields(pub)
		gotFields := strings.Fields(string(derived))
		if len(gotFields) < 2 || gotFields[0] != wantFields[0] || gotFields[1] != wantFields[1] {
			t.Fatalf("derived pubkey mismatch:\ngot:  %s\nwant: %s", string(derived), pub)
		}
	}

	// 测试含英文单引号及 5 个热点的双向生成与解析去重
	conf := buildWpaConf([]wifiNet{
		{SSID: "Phone's Hotspot", PSK: "12345678"},
		{SSID: "HomeWiFi_5G", PSK: "abcdefgh99"},
		{SSID: "Net3", PSK: "pass33333"},
		{SSID: "Net4", PSK: "pass44444"},
		{SSID: "Net5", PSK: "pass55555"},
	})
	rawNets := parseWpaNetworks(conf)
	if len(rawNets) != 6 {
		t.Fatalf("expected 6 raw wpa blocks (5 networks + curly apostrophe variant), got %d", len(rawNets))
	}

	// 模拟 readWifi 合并回显
	p := pkg{Root: tmp}
	upDir := filepath.Join(tmp, "未选模块", "VW_WiFi_Dev", "Update")
	if err := os.MkdirAll(upDir, 0o755); err != nil {
		t.Fatal(err)
	}
	_ = os.WriteFile(filepath.Join(upDir, "wpa.conf"), []byte(conf), 0o600)
	_ = os.WriteFile(filepath.Join(upDir, "web.pin"), []byte("654321\n"), 0o600)

	st := p.readWifi()
	if st.Pin != "654321" || len(st.Networks) != 5 || st.Networks[0].SSID != "Phone's Hotspot" || st.Networks[4].SSID != "Net5" {
		t.Fatalf("unexpected readWifi state: %+v", st)
	}
}

func TestValidateWifiPinPolicy(t *testing.T) {
	baseNet := []wifiNet{{SSID: "MyHotspot", PSK: "12345678"}}

	for _, bad := range []string{"", "1234", "12345", "12345678901234567", "1234 56", "abc-123"} {
		if err := validateWifi(wifiReq{Networks: baseNet, Pin: bad}); err == nil {
			t.Fatalf("expected pin %q to be rejected", bad)
		}
	}
	for _, good := range []string{"654321", "Touareg2026", "Ab12Cd34Ef56Gh78"} {
		if err := validateWifi(wifiReq{Networks: baseNet, Pin: good}); err != nil {
			t.Fatalf("expected pin %q to pass, got error: %v", good, err)
		}
	}
	// v24.2+ CarPlay 零干扰模式允许不预填热点（无线 CarPlay 直连 10.174.189.1:8080 开箱即用）
	if err := validateWifi(wifiReq{Networks: nil, Pin: "886622"}); err != nil {
		t.Fatalf("expected 0 hotspots with valid PIN to pass, got error: %v", err)
	}
	// 勾选「开机自动连手机热点」时必须至少填写 1 个热点
	if err := validateWifi(wifiReq{Networks: nil, Pin: "886622", AutoBcm2: true}); err == nil {
		t.Fatalf("expected AutoBcm2 without hotspots to be rejected")
	}
	if err := validateWifi(wifiReq{Networks: baseNet, Pin: "886622", AutoBcm2: true}); err != nil {
		t.Fatalf("expected AutoBcm2 with hotspot to pass, got error: %v", err)
	}
	// 验证 writeWifi / readWifi 对 auto_bcm2 与 no_auto_bcm2 的往返切换
	tmp := t.TempDir()
	p := pkg{Root: tmp}
	if _, _, err := p.writeWifi(wifiReq{Networks: baseNet, Pin: "886622", AutoBcm2: true}); err != nil {
		t.Fatalf("writeWifi(AutoBcm2=true): %v", err)
	}
	upDir := p.wifiUpdateDir()
	if !isFile(filepath.Join(upDir, "auto_bcm2")) || isFile(filepath.Join(upDir, "no_auto_bcm2")) {
		t.Fatalf("expected auto_bcm2 present and no_auto_bcm2 absent")
	}
	if st := p.readWifi(); !st.AutoBcm2 {
		t.Fatalf("expected readWifi AutoBcm2=true, got false")
	}
	if _, _, err := p.writeWifi(wifiReq{Networks: baseNet, Pin: "886622", AutoBcm2: false}); err != nil {
		t.Fatalf("writeWifi(AutoBcm2=false): %v", err)
	}
	if isFile(filepath.Join(upDir, "auto_bcm2")) || !isFile(filepath.Join(upDir, "no_auto_bcm2")) {
		t.Fatalf("expected auto_bcm2 removed and no_auto_bcm2 present")
	}
	if st := p.readWifi(); st.AutoBcm2 {
		t.Fatalf("expected readWifi AutoBcm2=false, got true")
	}
	// v24.3.3 零干扰保存（清空热点 -> 删除 wpa.conf，仅保留 web.pin）后 verify 必须 100% 通过
	fakeRoot := makeFakeUSB(t)
	fp := pkg{Root: fakeRoot}
	req := applyReq{Features: allSkipFeatures(), Dash: defaultDash(), Wifi: wifiReq{Networks: nil, Pin: "886622"}}
	req.Features["wifi"] = "install"
	if _, _, err := fp.apply(req); err != nil {
		t.Fatalf("apply zero-interference wifi failed: %v", err)
	}
	if isFile(filepath.Join(fp.wifiUpdateDir(), "wpa.conf")) {
		t.Fatalf("expected wpa.conf absent in zero-interference mode")
	}
	if !isFile(filepath.Join(fp.wifiUpdateDir(), "web.pin")) {
		t.Fatalf("expected web.pin present in zero-interference mode")
	}
	if rep := fp.verify(); !rep.OK {
		t.Fatalf("expected verify OK without wpa.conf, got errors=%v", rep.Errors)
	}
	// 若用户填了热点名称但漏填有效密码，仍必须拦截
	if err := validateWifi(wifiReq{Networks: []wifiNet{{SSID: "MyHotspot", PSK: "123"}}, Pin: "886622"}); err == nil {
		t.Fatalf("expected short PSK to be rejected")
	}
	rp := randomPin6()
	if len(rp) != 6 || rp[0] == '0' {
		t.Fatalf("unexpected randomPin6: %q", rp)
	}
	// 验证 randomPin6 首位 1~9 均匀分布（无历史 0->8 的 20% 偏差）
	var firstCnt [10]int
	const samples = 1800
	for i := 0; i < samples; i++ {
		pin := randomPin6()
		if len(pin) != 6 || pin[0] < '1' || pin[0] > '9' {
			t.Fatalf("invalid randomPin6 sample: %q", pin)
		}
		firstCnt[pin[0]-'0']++
	}
	for d := 1; d <= 9; d++ {
		if firstCnt[d] < 120 || firstCnt[d] > 290 {
			t.Fatalf("randomPin6 first-digit %d count=%d looks biased (expected ~200 of %d)", d, firstCnt[d], samples)
		}
	}
}

func TestWifiUpdateScriptWithoutQnxTr(t *testing.T) {
	scriptPath := filepath.Join("..", "..", "USB", "未选模块", "VW_WiFi_Dev", "Update", "install.sh")
	raw, err := os.ReadFile(scriptPath)
	if err != nil {
		t.Fatalf("read Update/install.sh: %v", err)
	}
	if strings.Contains(string(raw), "tr -d") {
		t.Fatalf("Update/install.sh still invokes missing QNX tr command")
	}

	// 在禁止 tr 的模拟环境下验证 CRLF 密钥安装与既有非托管公钥保留
	tmp := t.TempDir()
	fakeBin := filepath.Join(tmp, "bin")
	if err := os.MkdirAll(fakeBin, 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(fakeBin, "tr"), []byte("#!/bin/sh\nexit 127\n"), 0o755); err != nil {
		t.Fatal(err)
	}
	modAcc := filepath.Join(tmp, "usb_ak")
	akDst := filepath.Join(tmp, "authorized_keys")
	_ = os.WriteFile(akDst, []byte("ssh-rsa AAAAB3NzaOldWiredKey wired@laptop\nssh-ed25519 AAAAC3OldManaged VW_WiFi_Dev_Managed\n"), 0o600)
	_ = os.WriteFile(modAcc, []byte("# comment\r\n\r\nssh-ed25519 AAAAC3NewKey1 owner@mac\r\n"), 0o644)

	snippet := `
set -e
export PATH="` + fakeBin + `:$PATH"
AK="` + akDst + `"
MOD_AK="` + modAcc + `"
grep -v "VW_WiFi_Dev_Managed" "$AK" > "$AK.new" 2>/dev/null || : > "$AK.new"
awk '{
    sub(/\r$/, "")
    if ($0 ~ /^[ \t]*$/ || $0 ~ /^[ \t]*#/) next
    if ($0 ~ /VW_WiFi_Dev_Managed/) print $0
    else print $0 " VW_WiFi_Dev_Managed"
}' "$MOD_AK" >> "$AK.new"
mv -f "$AK.new" "$AK"
`
	if out, err := exec.Command("sh", "-c", snippet).CombinedOutput(); err != nil {
		t.Fatalf("awk authorized_keys install failed: %v\n%s", err, string(out))
	}
	got, err := os.ReadFile(akDst)
	if err != nil {
		t.Fatal(err)
	}
	s := string(got)
	if strings.Contains(s, "\r") || !strings.Contains(s, "AAAAB3NzaOldWiredKey") || !strings.Contains(s, "AAAAC3NewKey1 owner@mac VW_WiFi_Dev_Managed") || strings.Contains(s, "AAAAC3OldManaged") {
		t.Fatalf("unexpected merged authorized_keys:\n%s", s)
	}
}

func extractPreflightFunc(t *testing.T, scriptPath string) string {
	t.Helper()
	raw, err := os.ReadFile(scriptPath)
	if err != nil {
		t.Fatalf("read %s: %v", scriptPath, err)
	}
	s := string(raw)
	start := strings.Index(s, "preflight_readonly_check() {")
	if start < 0 {
		t.Fatalf("%s: preflight_readonly_check not found", scriptPath)
	}
	end := strings.Index(s[start:], "\n}\n")
	if end < 0 {
		t.Fatalf("%s: preflight_readonly_check closing brace not found", scriptPath)
	}
	return s[start : start+end+2]
}

func TestShopPreflightReadonlyCheck(t *testing.T) {
	if _, err := exec.LookPath("sh"); err != nil {
		t.Skip("sh not available")
	}
	hudFn := extractPreflightFunc(t, filepath.Join("..", "..", "USB", "未选模块", "VW_HUD_1_RouteGuidance", "Update", "install.sh"))
	wifiFn := extractPreflightFunc(t, filepath.Join("..", "..", "USB", "未选模块", "VW_WiFi_Dev", "Update", "install.sh"))
	if hudFn != wifiFn {
		t.Fatalf("preflight_readonly_check diverged between VW_HUD_1_RouteGuidance and VW_WiFi_Dev")
	}

	runCase := func(t *testing.T, setup func(appRoot, otaRoot string)) string {
		t.Helper()
		tmp := t.TempDir()
		appRoot := filepath.Join(tmp, "app")
		otaRoot := filepath.Join(tmp, "ota")
		for _, d := range []string{
			filepath.Join(appRoot, "eso", "bin", "apps"),
			filepath.Join(appRoot, "eso", "hmi", "lsd"),
			filepath.Join(appRoot, "root", ".ssh"),
			filepath.Join(otaRoot, "modkit", "Mods"),
		} {
			if err := os.MkdirAll(d, 0o755); err != nil {
				t.Fatal(err)
			}
		}
		setup(appRoot, otaRoot)
		cmd := exec.Command("sh", "-c", hudFn+"\npreflight_readonly_check\n")
		cmd.Env = append(os.Environ(),
			"PREFLIGHT_APP_ROOT="+appRoot,
			"PREFLIGHT_OTA_ROOT="+otaRoot,
		)
		out, err := cmd.CombinedOutput()
		if err != nil {
			t.Fatalf("preflight_readonly_check failed: %v\n%s", err, string(out))
		}
		return string(out)
	}

	elfStub := []byte("\x7fELF\x01\x01\x01\x00")

	t.Run("stock_clean", func(t *testing.T) {
		out := runCase(t, func(appRoot, _ string) {
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "servicemgrmibhigh"), elfStub, 0o755)
		})
		if !strings.Contains(out, "entry: stock ELF") || !strings.Contains(out, "preflight: clean") || strings.Contains(out, "WARN:") {
			t.Fatalf("unexpected stock output:\n%s", out)
		}
	})

	t.Run("isolated_public_file", func(t *testing.T) {
		out := runCase(t, func(appRoot, otaRoot string) {
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "servicemgrmibhigh"), elfStub, 0755)
			_ = os.WriteFile(filepath.Join(otaRoot, "challenge.pub"), []byte("pub"), 0644)
		})
		if strings.Contains(out, "WARN:") || !strings.Contains(out, "INFO: standalone challenge.pub") {
			t.Fatal(out)
		}
	})
	t.Run("modkit_clean", func(t *testing.T) {
		out := runCase(t, func(appRoot, _ string) {
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "servicemgrmibhigh"), []byte("#!/bin/ksh\n/mnt/ota/modkit/modkit_persist.sh &\n"), 0o755)
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "servicemgrmibhigh0"), elfStub, 0o755)
		})
		if !strings.Contains(out, "entry: standard ModKit script") || !strings.Contains(out, "preflight: clean") || strings.Contains(out, "WARN:") {
			t.Fatalf("unexpected modkit output:\n%s", out)
		}
	})

	t.Run("shop_variant_a_issue10", func(t *testing.T) {
		out := runCase(t, func(appRoot, _ string) {
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "servicemgrmibhigh"), []byte("#!/bin/sh\n/eso/bin/servicemgrmibhigh0 &\nslay -9 sshd\n"), 0o755)
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "servicemgrmibhigh0"), elfStub, 0o755)
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "del"), []byte("x"), 0o644)
		})
		if !strings.Contains(out, "WARN: suspected shop / third-party servicemgrmibhigh") ||
			!strings.Contains(out, "WARN: suspected shop anti-tamper files (del/shadow)") ||
			strings.Contains(out, "servicemgrmibhigh0 is MISSING") {
			t.Fatalf("unexpected variant A output:\n%s", out)
		}
	})

	t.Run("shop_variant_b_issue16", func(t *testing.T) {
		out := runCase(t, func(appRoot, otaRoot string) {
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "servicemgrmibhigh"), []byte("#!/bin/sh\non -p 63 /eso/hmi/lsd/.j &\n/eso/bin/servicemgrmibhigh_orgapp &\n"), 0o755)
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "servicemgrmibhigh_orgapp"), elfStub, 0o755)
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "apps", "dio_manager"), elfStub, 0o755)
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "apps", "dio_manager.org"), elfStub, 0o755)
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "hmi", "lsd", ".j"), elfStub, 0o755)
			_ = os.WriteFile(filepath.Join(otaRoot, "challenge.pub"), []byte("pub"), 0o644)
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "autorunner"), []byte("#!/bin/sh\n"), 0o755)
			_ = os.WriteFile(filepath.Join(appRoot, "root", ".ssh", "authorized_keys"), []byte("ssh-rsa AAAAB3NzaC1yc2EAAAADAQABAAABAQDemImkw== rsa-key-20210318\n"), 0o600)
		})
		for _, want := range []string{
			"WARN: suspected shop / third-party servicemgrmibhigh",
			"WARN: servicemgrmibhigh0 is MISSING while servicemgrmibhigh is not ELF",
			"error: unknown patch state",
			"servicemgrmibhigh_orgapp",
			"WARN: suspected shop payload/hook files (.j / challenge.pub / autorunner)",
			"WARN: suspected shop dio_manager replacement detected",
			"dio_manager.org",
			"rsa-key-20210318",
		} {
			if !strings.Contains(out, want) {
				t.Fatalf("variant B output missing %q:\n%s", want, out)
			}
		}
	})

	t.Run("shop_small_dio_manager_without_org", func(t *testing.T) {
		out := runCase(t, func(appRoot, _ string) {
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "servicemgrmibhigh"), elfStub, 0o755)
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "apps", "dio_manager"), elfStub, 0o755)
		})
		if !strings.Contains(out, "WARN: dio_manager size is unusually small") {
			t.Fatalf("expected small dio_manager warning, got:\n%s", out)
		}
	})

	t.Run("shop_hicar_dio_real_and_slot97_conflict", func(t *testing.T) {
		out := runCase(t, func(appRoot, _ string) {
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "servicemgrmibhigh"), elfStub, 0o755)
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "apps", "dio_manager"), elfStub, 0o755)
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "apps", "dio_manager.real"), elfStub, 0o755)
			cfgDir := filepath.Join(appRoot, "eso", "hmi", "lsd", "config")
			_ = os.MkdirAll(cfgDir, 0o755)
			_ = os.WriteFile(filepath.Join(cfgDir, "bundles.properties"), []byte(
				"Bundle.Startup.Lateload = 97\n"+
					"Bundle.Name.97 = SmartizionIntegration.jar\n"+
					"Bundle.Activator.97 = com.smartizion.Activator\n",
			), 0o644)
		})
		for _, want := range []string{
			"WARN: suspected shop / HiCar dio_manager replacement detected",
			"dio_manager.real",
			"WARN: dio_manager size is unusually small",
			"WARN: bundles.properties slot 97 is occupied by a third-party bundle",
			"SmartizionIntegration",
		} {
			if !strings.Contains(out, want) {
				t.Fatalf("HiCar/slot97 output missing %q:\n%s", want, out)
			}
		}
	})

	t.Run("own_slot97_vwcn_no_false_warn", func(t *testing.T) {
		out := runCase(t, func(appRoot, _ string) {
			_ = os.WriteFile(filepath.Join(appRoot, "eso", "bin", "servicemgrmibhigh"), elfStub, 0o755)
			cfgDir := filepath.Join(appRoot, "eso", "hmi", "lsd", "config")
			_ = os.MkdirAll(cfgDir, 0o755)
			_ = os.WriteFile(filepath.Join(cfgDir, "bundles.properties"), []byte(
				"Bundle.Name.97=VWClusterNav_v6.jar\n"+
					"Bundle.Activator.97=vwcn.Activator\n",
			), 0o644)
		})
		if strings.Contains(out, "WARN:") || !strings.Contains(out, "preflight: clean") {
			t.Fatalf("own VWClusterNav slot 97 falsely triggered warning:\n%s", out)
		}
	})
}

func TestWifiPersistStopTempDevPreservesStockWlanIP(t *testing.T) {
	if _, err := exec.LookPath("sh"); err != nil {
		t.Skip("sh not available")
	}
	raw, err := os.ReadFile(filepath.Join("..", "..", "USB", "未选模块", "VW_WiFi_Dev", "Persist", "install.sh"))
	if err != nil {
		t.Fatalf("read Persist/install.sh: %v", err)
	}
	s := string(raw)
	start := strings.Index(s, "stop_temp_dev() {")
	if start < 0 {
		t.Fatalf("stop_temp_dev not found")
	}
	end := strings.Index(s[start:], "\n}\n")
	if end < 0 {
		t.Fatalf("stop_temp_dev closing brace not found")
	}
	fn := s[start : start+end+2]

	runStop := func(t *testing.T, ourDhcp string, preStateFile bool) string {
		t.Helper()
		tmp := t.TempDir()
		logFile := filepath.Join(tmp, "persist.log")
		traceFile := filepath.Join(tmp, "trace.log")
		if preStateFile {
			_ = os.WriteFile("/tmp/wpa_bcm2_ctrl_state", []byte("CONNECTED\n"), 0o644)
			t.Cleanup(func() { _ = os.Remove("/tmp/wpa_bcm2_ctrl_state") })
		}
		script := `
LOG="` + logFile + `"
TEMP_ON="` + filepath.Join(tmp, "temp_on") + `"
TEMP_OFF="` + filepath.Join(tmp, "temp_off") + `"
TEMP_REMAIN="` + filepath.Join(tmp, "temp_rem") + `"
was_bcm2_up=1
our_bcm2_dhcp=` + ourDhcp + `
pidin() { echo "123 /mnt/app/armle/usr/sbin/wpa_supplicant-2.5-wapi -D qwdi -i bcm2 -c /tmp/stock.conf"; }
stop_bcm2_dhcp() { echo "STOP_DHCP" >> "` + traceFile + `"; }
stop_sshd_listener() { echo "STOP_SSHD" >> "` + traceFile + `"; }
ensure_hostapd_bcm0() { echo "RESTORE_HAPD" >> "` + traceFile + `"; }
ifconfig() {
    if [ "$1" = "bcm2" ] && [ "$2" = "delete" ]; then
        echo "IFCONFIG_DELETE $3" >> "` + traceFile + `"
        return 0
    fi
    echo "bcm2: flags=8843 status: active"
    echo "        inet 192.168.43.88 netmask 0xffffff00"
}
` + fn + "\nstop_temp_dev\n"

		cmd := exec.Command("sh", "-c", script)
		if out, err := cmd.CombinedOutput(); err != nil {
			t.Fatalf("stop_temp_dev failed: %v\n%s", err, string(out))
		}
		traceBytes, _ := os.ReadFile(traceFile)
		return string(traceBytes)
	}

	t.Run("stock_wlan_even_with_stale_ctrl_state_preserves_ip", func(t *testing.T) {
		trace := runStop(t, "0", true)
		if !strings.Contains(trace, "STOP_SSHD") {
			t.Fatalf("expected STOP_SSHD, got:\n%s", trace)
		}
		if strings.Contains(trace, "IFCONFIG_DELETE") || strings.Contains(trace, "STOP_DHCP") || strings.Contains(trace, "RESTORE_HAPD") {
			t.Fatalf("stock WLAN bcm2 IP or DHCP must NOT be touched even if stale wpa_bcm2_ctrl_state exists, got:\n%s", trace)
		}
	})

	t.Run("wpa_ctrl_injected_dhcp_cleaned_even_after_netids_unlinked", func(t *testing.T) {
		trace := runStop(t, "1", false)
		for _, want := range []string{"STOP_DHCP", "IFCONFIG_DELETE 192.168.43.88", "STOP_SSHD"} {
			if !strings.Contains(trace, want) {
				t.Fatalf("expected %q when our_bcm2_dhcp=1 (reverse race), got:\n%s", want, trace)
			}
		}
		if strings.Contains(trace, "RESTORE_HAPD") {
			t.Fatalf("zero-kill wpa_ctrl mode must not restart hostapd, got:\n%s", trace)
		}
	})
}

func TestDesktopKeyDirCandidatesWindowsVsUnix(t *testing.T) {
	env := map[string]string{
		"OneDrive":         `C:\Users\alice\OneDrive`,
		"OneDriveConsumer": `C:\Users\alice\OneDrive`,
	}
	winCands := desktopKeyDirCandidates(`C:\Users\alice`, "windows", func(k string) string { return env[k] })
	if len(winCands) < 3 {
		t.Fatalf("expected >=3 windows candidates, got %v", winCands)
	}
	if !strings.Contains(winCands[0], "OneDrive") {
		t.Fatalf("windows must prioritize OneDrive desktop over local Desktop, got %v", winCands)
	}
	if !strings.HasSuffix(winCands[len(winCands)-1], "Desktop") || strings.Contains(winCands[len(winCands)-1], "OneDrive") {
		t.Fatalf("windows fallback should end with plain Desktop, got %v", winCands)
	}
	macCands := desktopKeyDirCandidates("/home/alice", "darwin", func(k string) string { return env[k] })
	if len(macCands) != 1 || macCands[0] != filepath.Join("/home/alice", "Desktop") {
		t.Fatalf("darwin must only target ~/Desktop, got %v", macCands)
	}
}

func TestWifiUpdateStripsBomAndRejectsInvalidAuthorizedKeys(t *testing.T) {
	scriptPath := filepath.Join("..", "..", "USB", "未选模块", "VW_WiFi_Dev", "Update", "install.sh")
	raw, err := os.ReadFile(scriptPath)
	if err != nil {
		t.Fatalf("read Update/install.sh: %v", err)
	}
	s := string(raw)
	if !strings.Contains(s, `\357\273\277`) || !strings.Contains(s, "ssh-ed25519") {
		t.Fatalf("Update/install.sh must strip UTF-8 BOM and validate SSH key prefixes")
	}

	// Simulate the exact awk filter from Update/install.sh on a BOM-prefixed key + junk line
	tmp := t.TempDir()
	akFile := filepath.Join(tmp, "authorized_keys")
	content := "\xef\xbb\xbfssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAITestKeyData owner@car\r\n# comment\r\nnot-a-valid-key\r\n"
	if err := os.WriteFile(akFile, []byte(content), 0o600); err != nil {
		t.Fatal(err)
	}
	awkCmd := `awk 'NR==1{b="\357\273\277"; if(index($0,b)==1)$0=substr($0,length(b)+1)} {sub(/\r$/,""); sub(/^[ \t]+/,"")} /^$/ || /^#/ {next} !/^(ssh-ed25519|ssh-rsa|ecdsa-sha2-nistp(256|384|521))[ \t]+[A-Za-z0-9+\/=]+/ {next} /VW_WiFi_Dev_Managed/ {print $0; next} {print $0 " VW_WiFi_Dev_Managed"}' "$1"`
	out, err := exec.Command("sh", "-c", awkCmd, "sh", akFile).CombinedOutput()
	if err != nil {
		t.Fatalf("awk filter failed: %v\n%s", err, string(out))
	}
	got := strings.TrimSpace(string(out))
	want := "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAITestKeyData owner@car VW_WiFi_Dev_Managed"
	if got != want {
		t.Fatalf("unexpected filtered authorized_keys:\ngot:  %q\nwant: %q", got, want)
	}

	persistPath := filepath.Join("..", "..", "USB", "未选模块", "VW_WiFi_Dev", "Persist", "install.sh")
	pRaw, err := os.ReadFile(persistPath)
	if err != nil {
		t.Fatalf("read Persist/install.sh: %v", err)
	}
	ps := string(pRaw)
	for _, wantSub := range []string{"StrictModes=no", "sshd failed to start", "/mnt/app/armle/usr/sbin/sshd"} {
		if !strings.Contains(ps, wantSub) {
			t.Fatalf("Persist/install.sh missing %q", wantSub)
		}
	}
}
