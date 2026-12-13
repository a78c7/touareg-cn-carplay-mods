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
			Show:     true,
			Bars:     true,
			Smooth:   true,
			Accent:   "#d926ef",
			Items:    []string{"realspeed", "rpm", "yaw", "cabin", "cond"},
			RShow:    true,
			RItems:   []string{"tires", "wfl", "wfr", "wrl", "wrr", "pitch", "roll", "alt", "heading"},
			X:        5,
			Y:        200,
			Alpha:    200,
			TankL:    90,
			LatFlip:  0,
			CarUp:    35,
			AccUp:    55,
			AmapTurn: 3,
			NavBox:   2,
			NavSide:  "right",
			NavTz:    8,
			OkSwitch: true,
			AutoSSOff:  false,
			Turn360On:  false,
			Radar360On: false,
		},
	}

	if len(catalogue) != 52 {
		t.Fatalf("expected 52 telemetry items in catalogue (including heading), got %d", len(catalogue))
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
	if isFile(filepath.Join(clUpd, "switch_off")) || !isFile(filepath.Join(clUpd, "switch_on")) {
		t.Fatalf("expected switch_off absent and switch_on present for smart OK mode")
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
	if !got.Bars || !got.Smooth || !got.OkSwitch || got.AutoSSOff || got.Turn360On || got.Radar360On || got.NavBox != 2 || got.NavSide != "right" || got.Accent != "#d926ef" {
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

	// 关闭运动条、平滑动画并切换 OK 键为「专注切皮肤模式」（写入 switch_off、删 switch_on）
	req.Dash.OkSwitch = false
	req.Dash.Bars = false
	req.Dash.Smooth = false
	if _, _, err := p.apply(req); err != nil {
		t.Fatalf("re-apply failed: %v", err)
	}
	if !isFile(filepath.Join(clUpd, "switch_off")) || isFile(filepath.Join(clUpd, "switch_on")) {
		t.Fatalf("expected switch_off present and switch_on absent for focus-theme OK mode")
	}
	got2, _ := p.readDash()
	if got2.Bars || got2.Smooth || got2.OkSwitch {
		t.Fatalf("expected Bars=false Smooth=false OkSwitch=false, got %+v", got2)
	}

	// 再次切回「默认智能切换」（清理 switch_off、写回 switch_on）
	req.Dash.OkSwitch = true
	if _, _, err := p.apply(req); err != nil {
		t.Fatalf("re-apply smart ok mode failed: %v", err)
	}
	if isFile(filepath.Join(clUpd, "switch_off")) || !isFile(filepath.Join(clUpd, "switch_on")) {
		t.Fatalf("expected switch_off removed and switch_on written when restoring smart OK mode")
	}
	if got3, _ := p.readDash(); !got3.OkSwitch {
		t.Fatalf("expected OkSwitch=true after restoring smart mode, got %+v", got3)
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
	if !st.Dash.OkSwitch || !st.Dash.Bars || !st.Dash.Smooth {
		t.Fatalf("expected OkSwitch=true (smart switch default), Bars=true, Smooth=true by default, got OkSwitch=%v Bars=%v Smooth=%v", st.Dash.OkSwitch, st.Dash.Bars, st.Dash.Smooth)
	}
	if st.Dash.AutoSSOff || st.Dash.Turn360On || st.Dash.Radar360On || st.V23.VinylSkin || st.V23.UltraSkin || st.V23.Enabled {
		t.Fatalf("expected AutoSSOff/Turn360On/Radar360On/VinylSkin/UltraSkin/V23 all default OFF on real USB, got AutoSSOff=%v Turn360On=%v Radar360On=%v VinylSkin=%v UltraSkin=%v V23=%v",
			st.Dash.AutoSSOff, st.Dash.Turn360On, st.Dash.Radar360On, st.V23.VinylSkin, st.V23.UltraSkin, st.V23.Enabled)
	}
	if st.Dash.CarUp != 35 || st.Dash.AccUp != 55 || st.Dash.CarUp+st.Dash.AccUp > 90 {
		t.Fatalf("expected CarUp=35 AccUp=55 (sum<=90) by default, got CarUp=%d AccUp=%d", st.Dash.CarUp, st.Dash.AccUp)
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
		{"sum_over_90_preserves_car_up", 60, 50, 60, 30},
		{"both_over_90_clamps_to_90_0", 120, 90, 90, 0},
		{"negative_and_over_90", -10, 110, 0, 90},
		{"exact_90_boundary", 35, 55, 35, 55},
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
			if got.CarUp != tc.wantCar || got.AccUp != tc.wantAcc || got.CarUp+got.AccUp > 90 {
				t.Fatalf("readDash got CarUp=%d AccUp=%d, want %d %d", got.CarUp, got.AccUp, tc.wantCar, tc.wantAcc)
			}
		})
	}

	// 手工构造超限 dash.conf，验证 readDash() 读取时也强制钳位（保留 car_up、裁切 acc_up）
	rawCases := []struct {
		name    string
		body    string
		wantCar int
		wantAcc int
	}{
		{"raw_sum_over_90", "items=rpm,speed\ncar_up=70\nacc_up=50\n", 70, 20},
		{"raw_huge_values", "items=rpm,speed\ncar_up=150\nacc_up=95\n", 90, 0},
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
			if got.CarUp != tc.wantCar || got.AccUp != tc.wantAcc || got.CarUp+got.AccUp > 90 {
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
