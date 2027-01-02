// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
// Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md

package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestV21SportBarsAndChassisDashRoundTrip(t *testing.T) {
	tmp := t.TempDir()
	// 模拟无预置空 Mods/ 目录时也能从 未选模块/ 正常移入 Mods/
	for _, d := range []string{
		"Data", "Meta",
		"未选模块/VW_FullScreenCarPlay",
		"未选模块/AppleCarPlay",
		"未选模块/AndroidAuto",
		"未选模块/VW_FullScreenCarLife",
		"未选模块/VW_HUD_1_RouteGuidance",
		"未选模块/VW_HUD_2_ClusterNav",
		"未选模块/VW_HUD_3_CarPlayCluster/Update",
		"未选模块/VW_VoiceClimate/Update",
		"未选模块/VW_HUD_5_SiriShortPress/Update",
		"未选模块/VW_Wireless5GHzFix",
		"未选模块/VW_NoBtAuthPopup/Update",
		"未选模块/VW_NoSimPopup/Update",
		"未选模块/VW_WiFi_Dev/Update",
	} {
		if err := os.MkdirAll(filepath.Join(tmp, d), 0o755); err != nil {
			t.Fatal(err)
		}
	}

	seedPayload(t, tmp)
	p := pkg{Root: tmp}

	// 验证前置依赖校验：单独装 cluster / siri 而未勾 hud 应被后端拒绝
	badReq := applyReq{
		Features: map[string]string{
			"fullscreen": "skip", "carplay": "skip", "aa": "skip", "carlife": "skip",
			"hud": "skip", "cluster": "install", "voice": "skip", "siri": "skip",
			"wifi5gfix": "skip", "nobtauth": "skip", "nosimpopup": "skip", "wifi": "skip",
		},
		Dash: defaultDash(),
	}
	if _, _, err := p.apply(badReq); err == nil {
		t.Fatalf("expected dependency validation error when cluster=install without hud")
	}
	badSiri := badReq
	badSiri.Features = map[string]string{
		"fullscreen": "skip", "carplay": "skip", "aa": "skip", "carlife": "skip",
		"hud": "skip", "cluster": "skip", "voice": "skip", "siri": "install",
		"wifi5gfix": "skip", "nobtauth": "skip", "nosimpopup": "skip", "wifi": "skip",
	}
	if _, _, err := p.apply(badSiri); err == nil {
		t.Fatalf("expected dependency validation error when siri=install without hud")
	}

	req := applyReq{
		Features: map[string]string{
			"fullscreen": "install",
			"carplay":    "install",
			"aa":         "skip",
			"carlife":    "skip",
			"hud":        "install",
			"cluster":    "install",
			"voice":      "skip",
			"siri":       "install",
			"wifi5gfix":  "skip",
			"nobtauth":   "skip",
			"nosimpopup": "skip",
			"wifi":       "skip",
		},
		Dash: dashConf{
			Show:       true,
			Bars:       true,
			Smooth:     true,
			Accent:     "#d926ef",
			Items:      []string{"realspeed", "rpm", "yaw", "cabin", "cond"},
			RShow:      true,
			RItems:     []string{"tires", "wfl", "wfr", "wrl", "wrr", "pitch", "roll", "alt", "heading"},
			X:          5,
			Y:          200,
			Alpha:      200,
			TankL:      90,
			LatFlip:    0,
			CarUp:      35,
			AccUp:      55,
			AmapTurn:   3,
			NavBox:     2,
			NavSide:    "right",
			NavTz:      8,
			AutoSSOff:  false,
			Turn360On:  false,
			Radar360On: false,
		},
	}

	if len(catalogue) != 53 {
		t.Fatalf("expected 52 telemetry items and one tire diagram, got %d", len(catalogue))
	}
	if _, ok := lookupItem("heading"); !ok {
		t.Fatalf("expected heading to exist in catalogue")
	}
	if k, ok := lookupItem("航向"); !ok || k != "heading" {
		t.Fatalf("expected label 航向 to resolve to heading, got %q ok=%v", k, ok)
	}

	if _, _, err := p.apply(req); err != nil {
		t.Fatalf("apply v21 dash failed: %v", err)
	}
	if !isDir(filepath.Join(tmp, "Mods", "VW_HUD_5_SiriShortPress")) {
		t.Fatalf("expected VW_HUD_5_SiriShortPress in Mods/ when siri=install")
	}
	clUpd := filepath.Join(tmp, "Mods", "VW_HUD_3_CarPlayCluster", "Update")
	if isFile(filepath.Join(clUpd, "switch_off")) || isFile(filepath.Join(clUpd, "switch_on")) || isFile(filepath.Join(clUpd, "ud_theme")) {
		t.Fatalf("expected legacy switch_off/switch_on/ud_theme cleaned by unified steering-wheel keys")
	}
	if isFile(filepath.Join(clUpd, "auto_ss_off")) || !isFile(filepath.Join(clUpd, "auto_ss_on")) {
		t.Fatalf("expected auto_ss_off absent and auto_ss_on present by default")
	}
	if isFile(filepath.Join(clUpd, "turn_360_on")) || !isFile(filepath.Join(clUpd, "turn_360_off")) {
		t.Fatalf("expected turn_360_on absent and turn_360_off present by default")
	}
	if isFile(filepath.Join(clUpd, "radar_360_on")) || !isFile(filepath.Join(clUpd, "radar_360_off")) {
		t.Fatalf("expected radar_360_on absent and radar_360_off present by default")
	}

	got, found := p.readDash()
	if !found {
		t.Fatalf("expected dash.conf to be found")
	}
	if !got.Bars || !got.Smooth || got.AutoSSOff || got.Turn360On || got.Radar360On || got.NavBox != 2 || got.NavSide != "right" || got.Accent != "#d926ef" {
		t.Fatalf("unexpected dash fields: %+v", got)
	}
	if strings.Join(got.Items, ",") != "realspeed,rpm,yaw,cabin,cond" {
		t.Fatalf("unexpected left items: %v", got.Items)
	}
	if strings.Join(got.RItems, ",") != "tires,wfl,wfr,wrl,wrr,pitch,roll,alt,heading" {
		t.Fatalf("unexpected right items: %v", got.RItems)
	}

	// 开启三项原车便利增强（auto_ss_off / turn_360_on / radar_360_on）并验证显式 on/off 互斥落盘与读取往返
	req.Dash.AutoSSOff = true
	req.Dash.Turn360On = true
	req.Dash.Radar360On = true
	if _, _, err := p.apply(req); err != nil {
		t.Fatalf("apply assist flags failed: %v", err)
	}
	if !isFile(filepath.Join(clUpd, "auto_ss_off")) || isFile(filepath.Join(clUpd, "auto_ss_on")) {
		t.Fatalf("expected auto_ss_off present and auto_ss_on absent when AutoSSOff=true")
	}
	if !isFile(filepath.Join(clUpd, "turn_360_on")) || isFile(filepath.Join(clUpd, "turn_360_off")) {
		t.Fatalf("expected turn_360_on present and turn_360_off absent when Turn360On=true")
	}
	if !isFile(filepath.Join(clUpd, "radar_360_on")) || isFile(filepath.Join(clUpd, "radar_360_off")) {
		t.Fatalf("expected radar_360_on present and radar_360_off absent when Radar360On=true")
	}
	if gotAssist, _ := p.readDash(); !gotAssist.AutoSSOff || !gotAssist.Turn360On || !gotAssist.Radar360On {
		t.Fatalf("expected AutoSSOff=true Turn360On=true Radar360On=true, got %+v", gotAssist)
	}

	// 再次关闭原车便利增强，确认切回显式关闭标志（auto_ss_on / turn_360_off / radar_360_off）
	req.Dash.AutoSSOff = false
	req.Dash.Turn360On = false
	req.Dash.Radar360On = false
	if _, _, err := p.apply(req); err != nil {
		t.Fatalf("disable assist flags failed: %v", err)
	}
	if isFile(filepath.Join(clUpd, "auto_ss_off")) || !isFile(filepath.Join(clUpd, "auto_ss_on")) {
		t.Fatalf("expected auto_ss_off removed and auto_ss_on restored")
	}
	if isFile(filepath.Join(clUpd, "turn_360_on")) || !isFile(filepath.Join(clUpd, "turn_360_off")) {
		t.Fatalf("expected turn_360_on removed and turn_360_off restored")
	}
	if isFile(filepath.Join(clUpd, "radar_360_on")) || !isFile(filepath.Join(clUpd, "radar_360_off")) {
		t.Fatalf("expected radar_360_on removed and radar_360_off restored")
	}

	// 关闭运动条、平滑动画并确认残留的 switch_off/ud_theme 会被自动清理
	_ = writeFileSync(filepath.Join(clUpd, "switch_off"), []byte{}, 0o644)
	_ = writeFileSync(filepath.Join(clUpd, "ud_theme"), []byte("1\n"), 0o644)
	req.Dash.Bars = false
	req.Dash.Smooth = false
	if _, _, err := p.apply(req); err != nil {
		t.Fatalf("re-apply failed: %v", err)
	}
	if isFile(filepath.Join(clUpd, "switch_off")) || isFile(filepath.Join(clUpd, "ud_theme")) {
		t.Fatalf("expected legacy switch_off and ud_theme cleaned on apply")
	}
	got2, _ := p.readDash()
	if got2.Bars || got2.Smooth {
		t.Fatalf("expected Bars=false Smooth=false, got %+v", got2)
	}

	// Switch to record mode and verify AI guide contains 34 real sensor columns
	if _, err := p.setUsbMode("record"); err != nil {
		t.Fatalf("setUsbMode(record) failed: %v", err)
	}
	guideBytes, err := os.ReadFile(filepath.Join(tmp, "drive_logs", aiGuideName))
	if err != nil {
		t.Fatalf("read aiGuide failed: %v", err)
	}
	for _, col := range []string{"pitch_deg", "roll_deg", "alt_m", "tp_fl", "ZF 8HP65A"} {
		if !strings.Contains(string(guideBytes), col) {
			t.Fatalf("aiGuide missing %q", col)
		}
	}
}

func TestRealUSBPackageAllDefaultOffAndUninstallable(t *testing.T) {
	realUSB := filepath.Clean("../../USB")
	if !isDir(filepath.Join(realUSB, "Data")) {
		t.Skip("real ../../USB directory not present in this test environment")
	}
	p := pkg{Root: realUSB}
	st := p.state()
	if len(st.Errors) > 0 {
		t.Fatalf("unexpected USB package errors: %v", st.Errors)
	}
	if len(features) != 12 {
		t.Fatalf("expected 12 streamlined features (incl. optional VW_VoiceClimate, VW_HUD_4_OkMapSwitch retired), got %d", len(features))
	}
	if isDir(filepath.Join(realUSB, parkDir, "VW_HUD_4_OkMapSwitch")) || isDir(filepath.Join(realUSB, "Mods", "VW_HUD_4_OkMapSwitch")) {
		t.Fatalf("retired VW_HUD_4_OkMapSwitch directory must not exist in USB/")
	}
	for _, f := range features {
		if st.States[f.ID] != "skip" {
			t.Fatalf("real USB feature %s (%s) must default to skip (off), got %q", f.ID, f.Name, st.States[f.ID])
		}
		for _, d := range f.Dirs {
			upDir := filepath.Join(realUSB, parkDir, d, "Update")
			if !isFile(filepath.Join(upDir, "install.sh")) {
				t.Fatalf("missing install.sh in %s", upDir)
			}
			if !isFile(filepath.Join(upDir, "uninstall.sh")) {
				t.Fatalf("missing uninstall.sh in %s", upDir)
			}
		}
	}
	if !st.Dash.Bars || !st.Dash.Smooth {
		t.Fatalf("expected Bars=true, Smooth=true by default, got Bars=%v Smooth=%v", st.Dash.Bars, st.Dash.Smooth)
	}
	if st.Dash.AutoSSOff || st.Dash.Turn360On || st.Dash.Radar360On || st.Dash.DashOverlayNative || st.V23.VinylSkin || st.V23.UltraSkin || st.V23.Enabled {
		t.Fatalf("expected AutoSSOff/Turn360On/Radar360On/DashOverlayNative/VinylSkin/UltraSkin/V23 all default OFF on real USB, got AutoSSOff=%v Turn360On=%v Radar360On=%v DashOverlayNative=%v VinylSkin=%v UltraSkin=%v V23=%v",
			st.Dash.AutoSSOff, st.Dash.Turn360On, st.Dash.Radar360On, st.Dash.DashOverlayNative, st.V23.VinylSkin, st.V23.UltraSkin, st.V23.Enabled)
	}
	if st.Dash.CarUp != 35 || st.Dash.AccUp != 55 || st.Dash.CarUp+st.Dash.AccUp > 90 {
		t.Fatalf("expected CarUp=35 AccUp=55 (sum<=90) by default, got CarUp=%d AccUp=%d", st.Dash.CarUp, st.Dash.AccUp)
	}
}

func TestDashTireMap(t *testing.T) {
	for label, want := range map[string]string{"四轮胎压图": "tiremap", "四轮胎压": "tires"} {
		if key, ok := lookupItem(label); !ok || key != want {
			t.Fatalf("lookupItem(%q) = %q, want %q", label, key, want)
		}
	}
	p := pkg{Root: t.TempDir()}
	if err := os.MkdirAll(filepath.Dir(p.dashPath()), 0o755); err != nil {
		t.Fatal(err)
	}
	req := applyReq{Features: map[string]string{}, Dash: defaultDash()}
	for _, f := range features {
		req.Features[f.ID] = "skip"
	}
	req.Features["cluster"], req.Features["hud"] = "install", "install"
	req.Dash.Items = []string{"tiremap", "oil"}
	req.Dash.RShow = true
	req.Dash.RItems = []string{"oil", "tiremap"}
	if err := validate(req); err != nil {
		t.Fatal(err)
	}
	if err := p.writeDash(req.Dash); err != nil {
		t.Fatal(err)
	}
	got, ok := p.readDash()
	if !ok || strings.Join(got.Items, ",") != "tiremap,oil" || strings.Join(got.RItems, ",") != "oil,tiremap" {
		t.Fatalf("tire diagram order changed: left=%v right=%v", got.Items, got.RItems)
	}
	req.Dash.Items = []string{"tiremap", "oil", "rpm"}
	if validate(req) == nil {
		t.Fatal("tire diagram with >1 auxiliary readout accepted on left")
	}
	req.Dash.Items = []string{"tiremap", "oil"}
	req.Dash.RItems = []string{"oil", "tiremap", "rpm"}
	if validate(req) == nil {
		t.Fatal("tire diagram with >1 auxiliary readout accepted on right")
	}
	req.Dash.RItems = []string{"oil", "rpm", "gearbox", "speed", "power", "torque", "alt", "fuel", "tires", "cons"}
	if err := validate(req); err != nil {
		t.Fatalf("10 ordinary items rejected: %v", err)
	}
	req.Dash.Items = []string{"tiremap", "tiremap"}
	if validate(req) == nil {
		t.Fatal("duplicate tire diagram accepted")
	}
	// Chinese alias must not bypass canonical duplicate or 2-item tiremap checks.
	req.Dash.Items = []string{"四轮胎压图", "oil", "rpm"}
	if validate(req) == nil {
		t.Fatal("Chinese alias tiremap with >1 auxiliary readout accepted")
	}
	req.Dash.Items = []string{"tiremap", "四轮胎压图"}
	if validate(req) == nil {
		t.Fatal("mixed key and Chinese alias duplicate tiremap accepted")
	}
	// Legacy dash.conf with duplicate or extra items around tiremap normalizes in relative order.
	if err := os.WriteFile(p.dashPath(), []byte("items=oil,四轮胎压图,rpm,tiremap\nr_items=tiremap,tiremap,speed,oil\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	norm, ok := p.readDash()
	if !ok || strings.Join(norm.Items, ",") != "oil,tiremap" || strings.Join(norm.RItems, ",") != "tiremap,speed" {
		t.Fatalf("legacy tiremap dash.conf not normalized: left=%v right=%v", norm.Items, norm.RItems)
	}
	// A 11th+ tiremap (or Chinese alias) beyond maxRows must not truncate the kept 10 ordinary items.
	ten := "power,torque,g,rpm,speed,oil,coolant,outside,fuel,range"
	if err := os.WriteFile(p.dashPath(), []byte("items="+ten+",tiremap\nr_items="+ten+",四轮胎压图\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	kept, ok := p.readDash()
	if !ok || strings.Join(kept.Items, ",") != ten || strings.Join(kept.RItems, ",") != ten {
		t.Fatalf("11th tiremap truncated ordinary 10 items: left=%v right=%v", kept.Items, kept.RItems)
	}
}

func TestDashPreviewGeometry(t *testing.T) {
	p := pkg{Root: t.TempDir()}
	if err := os.MkdirAll(filepath.Dir(p.dashPath()), 0o755); err != nil {
		t.Fatal(err)
	}
	d, _ := p.readDash()
	if d.X != 5 || d.Right != 300 || d.MaxH != 308 || d.RX != 1620 || d.RRight != 1915 || d.RMaxH != 308 {
		t.Fatalf("unexpected default geometry: %+v", d)
	}
	const custom = "info_x=41\nright=300\nmax_h=272 # left\nr_info_x=1655\nr_right=0\nr_max_h=271\n"
	if err := os.WriteFile(p.dashPath(), []byte(custom), 0o644); err != nil {
		t.Fatal(err)
	}
	// Applying a preset must not overwrite manual geometry with UI defaults.
	d.Items = []string{"tpfl", "tpfr", "tprl", "tprr"}
	if err := p.writeDash(d); err != nil {
		t.Fatal(err)
	}
	got, ok := p.readDash()
	if !ok || got.X != 41 || got.Right != 300 || got.MaxH != 272 || got.RX != 1655 || got.RRight != 0 || got.RMaxH != 271 {
		t.Fatalf("unexpected saved geometry: %+v", got)
	}
}

func TestDashCarUpAccUpSumClamp(t *testing.T) {
	tmp := t.TempDir()
	upd := filepath.Join(tmp, "Mods", "VW_HUD_3_CarPlayCluster", "Update")
	if err := os.MkdirAll(upd, 0o755); err != nil {
		t.Fatal(err)
	}
	p := pkg{Root: tmp}

	cases := []struct {
		name    string
		inCar   int
		inAcc   int
		wantCar int
		wantAcc int
	}{
		{"amap_extra_up_within_150", 130, 20, 130, 20},
		{"sum_over_150_preserves_car_up", 140, 30, 140, 10},
		{"both_over_limit_clamps_to_150_0", 180, 95, 150, 0},
		{"negative_and_over_90_acc", -10, 110, 0, 90},
		{"exact_90_lossless_boundary", 35, 55, 35, 55},
		{"under_90_unchanged", 30, 40, 30, 40},
	}
	for _, tc := range cases {
		t.Run("write_"+tc.name, func(t *testing.T) {
			d := defaultDash()
			d.CarUp = tc.inCar
			d.AccUp = tc.inAcc
			if err := p.writeDash(d); err != nil {
				t.Fatalf("writeDash failed: %v", err)
			}
			raw, err := os.ReadFile(p.dashPath())
			if err != nil {
				t.Fatalf("read written dash.conf failed: %v", err)
			}
			txt := string(raw)
			wantCarLine := "car_up=" + itoaSimple(tc.wantCar)
			wantAccLine := "acc_up=" + itoaSimple(tc.wantAcc)
			if !strings.Contains(txt, wantCarLine+"\n") || !strings.Contains(txt, wantAccLine+"\n") {
				t.Fatalf("written dash.conf mismatch: want %s and %s, got:\n%s", wantCarLine, wantAccLine, txt)
			}
			got, ok := p.readDash()
			if !ok {
				t.Fatalf("readDash failed")
			}
			if got.CarUp != tc.wantCar || got.AccUp != tc.wantAcc || got.CarUp+got.AccUp > 150 {
				t.Fatalf("readDash got CarUp=%d AccUp=%d, want %d %d", got.CarUp, got.AccUp, tc.wantCar, tc.wantAcc)
			}
		})
	}

	// 手工构造超限 dash.conf，验证 readDash() 读取时也强制钳位（car_up<=150, acc_up<=90, 合计<=150）
	rawCases := []struct {
		name    string
		body    string
		wantCar int
		wantAcc int
	}{
		{"raw_sum_over_150", "items=rpm,speed\ncar_up=135\nacc_up=40\n", 135, 15},
		{"raw_huge_values", "items=rpm,speed\ncar_up=200\nacc_up=95\n", 150, 0},
		{"raw_negative_car", "items=rpm,speed\ncar_up=-8\nacc_up=95\n", 0, 90},
	}
	for _, tc := range rawCases {
		t.Run("read_"+tc.name, func(t *testing.T) {
			if err := os.WriteFile(p.dashPath(), []byte(tc.body), 0o644); err != nil {
				t.Fatal(err)
			}
			got, ok := p.readDash()
			if !ok {
				t.Fatalf("readDash failed")
			}
			if got.CarUp != tc.wantCar || got.AccUp != tc.wantAcc || got.CarUp+got.AccUp > 150 {
				t.Fatalf("readDash(%s) got CarUp=%d AccUp=%d, want %d %d", tc.name, got.CarUp, got.AccUp, tc.wantCar, tc.wantAcc)
			}
		})
	}
}

func itoaSimple(n int) string {
	if n == 0 {
		return "0"
	}
	neg := n < 0
	if neg {
		n = -n
	}
	var b [20]byte
	i := len(b)
	for n > 0 {
		i--
		b[i] = byte('0' + n%10)
		n /= 10
	}
	if neg {
		i--
		b[i] = '-'
	}
	return string(b[i:])
}
