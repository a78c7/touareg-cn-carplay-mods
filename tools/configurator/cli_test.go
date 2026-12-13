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

func makeFakeUSB(t *testing.T) string {
	t.Helper()
	root := t.TempDir()
	for _, d := range []string{"Data", "Meta", "Mods", parkDir} {
		if err := os.MkdirAll(filepath.Join(root, d), 0o755); err != nil {
			t.Fatal(err)
		}
	}
	for _, f := range features {
		for _, dir := range f.Dirs {
			upd := filepath.Join(root, parkDir, dir, "Update")
			if err := os.MkdirAll(upd, 0o755); err != nil {
				t.Fatal(err)
			}
		}
	}
	// 放一份自定义 dash.conf 以验证 --deploy-theme 不会误覆盖
	dashPath := filepath.Join(root, parkDir, "VW_HUD_3_CarPlayCluster", "Update", "dash.conf")
	if err := os.WriteFile(dashPath, []byte("items=rpm,oil\nshow=1\ncar_up=55\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	return root
}

func TestCLIDeployThemeAndVerify(t *testing.T) {
	root := makeFakeUSB(t)
	p := pkg{Root: root}

	// 1. 初始状态全部在「未选模块」，自检必须报错（防止空刷）
	rep0 := p.verify()
	if rep0.OK {
		t.Fatalf("expected verify failure when Mods is empty")
	}

	// 2. 放一个非法皮肤（含 window），--deploy-theme 应拒绝且不改动目录
	badTheme := filepath.Join(t.TempDir(), "bad.js")
	if err := os.WriteFile(badTheme, []byte("const THEME={name:'x'}; function render(){ return window.innerWidth; }"), 0o644); err != nil {
		t.Fatal(err)
	}
	if code := runCLI([]string{"--root", root, "--deploy-theme", badTheme}); code == 0 {
		t.Fatalf("expected non-zero exit for invalid theme")
	}
	if loc, _ := p.location("VW_HUD_3_CarPlayCluster"); loc != "park" {
		t.Fatalf("expected VW_HUD_3_CarPlayCluster untouched in park, got %q", loc)
	}

	// 3. 放一个 Mac 隐藏文件，跑合法皮肤部署 + 自检
	junk := filepath.Join(root, "._Data")
	_ = os.WriteFile(junk, []byte("junk"), 0o644)
	goodTheme := filepath.Join(t.TempDir(), "my_theme.js")
	goodCode := "const THEMES = [{ id: 'neon', name: '暗夜霓虹', render(ctx, bus) { ctx.clear(0,0,0,1); } }];\n"
	if err := os.WriteFile(goodTheme, []byte(goodCode), 0o644); err != nil {
		t.Fatal(err)
	}
	if code := runCLI([]string{"--root", root, "--deploy-theme", goodTheme, "--verify", "--json"}); code != 0 {
		t.Fatalf("expected 0 exit for valid --deploy-theme, got %d", code)
	}

	// 验证依赖自动补齐、皮肤写入、v23_mode 存在、dash.conf 保留、Mac 垃圾已清
	for _, d := range []string{"VW_HUD_1_RouteGuidance", "VW_HUD_2_ClusterNav", "VW_HUD_3_CarPlayCluster"} {
		if loc, _ := p.location(d); loc != "mods" {
			t.Fatalf("expected %s in mods, got %q", d, loc)
		}
	}
	upd := filepath.Join(root, "Mods", "VW_HUD_3_CarPlayCluster", "Update")
	if !isFile(filepath.Join(upd, "v23_mode")) || isFile(filepath.Join(upd, "v23_off")) {
		t.Fatalf("expected v23_mode present and v23_off absent")
	}
	gotDash, err := os.ReadFile(filepath.Join(upd, "dash.conf"))
	if err != nil || !strings.Contains(string(gotDash), "car_up=55") {
		t.Fatalf("expected existing dash.conf preserved, got %q err=%v", string(gotDash), err)
	}
	if isFile(junk) {
		t.Fatalf("expected macOS junk file %s removed", junk)
	}

	// 4. 模拟未安全弹出导致皮肤截断为 0 字节 -> verify 必须抓出来
	if err := os.WriteFile(filepath.Join(upd, "themes_user", "my_theme.js"), nil, 0o644); err != nil {
		t.Fatal(err)
	}
	repTrunc := p.verify()
	if repTrunc.OK {
		t.Fatalf("expected verify failure on 0-byte truncated my_theme.js")
	}
}

func TestCLIVerifyCatchesMissingDepAndRecordMode(t *testing.T) {
	root := makeFakeUSB(t)
	p := pkg{Root: root}

	// 手工只移 VW_HUD_3_CarPlayCluster 进 Mods（漏掉 HUD_1 / HUD_2）-> verify 应报错
	if err := os.Rename(
		filepath.Join(root, parkDir, "VW_HUD_3_CarPlayCluster"),
		filepath.Join(root, "Mods", "VW_HUD_3_CarPlayCluster"),
	); err != nil {
		t.Fatal(err)
	}
	rep := p.verify()
	if rep.OK {
		t.Fatalf("expected verify failure when hud dependency is missing")
	}

	// 用 --preset full 一键修好 -> verify 应通过
	if code := runCLI([]string{"--root", root, "--preset", "full", "--verify"}); code != 0 {
		t.Fatalf("expected --preset full to succeed, got %d", code)
	}

	// 切到行车记录模式 -> verify 应报阻塞错误
	if _, err := p.setUsbMode("record"); err != nil {
		t.Fatal(err)
	}
	repRec := p.verify()
	if repRec.OK {
		t.Fatalf("expected verify failure in record mode")
	}
}

func TestCLIPresetDriverIncludesWifiZeroInterferenceVerify(t *testing.T) {
	root := makeFakeUSB(t)
	p := pkg{Root: root}

	// 1. --preset driver 应纳入 wifi（8080 零干扰无线控制台）且不依赖 mapswitch，自动生成 web.pin 且不写 wpa.conf，--verify 100% 通过
	if code := runCLI([]string{"--root", root, "--preset", "driver", "--verify", "--json"}); code != 0 {
		t.Fatalf("expected --preset driver --verify to succeed, got %d", code)
	}
	for _, d := range []string{
		"VW_FullScreenCarPlay", "AppleCarPlay",
		"VW_HUD_1_RouteGuidance", "VW_HUD_2_ClusterNav", "VW_HUD_3_CarPlayCluster",
		"VW_WiFi_Dev",
	} {
		if loc, _ := p.location(d); loc != "mods" {
			t.Fatalf("expected %s in Mods/ after --preset driver, got %q", d, loc)
		}
	}
	wdir := p.wifiUpdateDir()
	if !isFile(filepath.Join(wdir, "web.pin")) {
		t.Fatalf("expected web.pin created by --preset driver")
	}
	if isFile(filepath.Join(wdir, "wpa.conf")) {
		t.Fatalf("expected no wpa.conf in zero-interference CarPlay direct mode")
	}
	if rep := p.verify(); !rep.OK {
		t.Fatalf("expected verify OK without wpa.conf in zero-interference mode, got errors=%v", rep.Errors)
	}

	// 2. 开启 auto_bcm2 却缺 wpa.conf 时 verify 应拦截；移除 auto_bcm2 后再次通过
	if err := os.WriteFile(filepath.Join(wdir, "auto_bcm2"), []byte("1\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	if rep := p.verify(); rep.OK {
		t.Fatalf("expected verify failure when auto_bcm2 is enabled without wpa.conf")
	}
	_ = os.Remove(filepath.Join(wdir, "auto_bcm2"))
	if rep := p.verify(); !rep.OK {
		t.Fatalf("expected verify OK after removing auto_bcm2, got errors=%v", rep.Errors)
	}

	// 3. 缺 web.pin 时 verify 必须报错
	if err := os.Remove(filepath.Join(wdir, "web.pin")); err != nil {
		t.Fatal(err)
	}
	if rep := p.verify(); rep.OK {
		t.Fatalf("expected verify failure when web.pin is missing")
	}
}

func TestCLILegacyMapswitchIgnoredAndOkModeTwoState(t *testing.T) {
	root := makeFakeUSB(t)
	p := pkg{Root: root}

	// 1. 外部旧脚本传 --install fullscreen,cluster,mapswitch 时应平滑忽略 mapswitch 不崩溃，且自动补齐 hud
	if code := runCLI([]string{"--root", root, "--install", "fullscreen,cluster,mapswitch", "--verify"}); code != 0 {
		t.Fatalf("expected legacy mapswitch ID to be gracefully ignored, got exit %d", code)
	}
	if loc, _ := p.location("VW_HUD_1_RouteGuidance"); loc != "mods" {
		t.Fatalf("expected hud dependency auto-installed, got %q", loc)
	}

	// 2. --ok-mode focus 写入 switch_off 并删 switch_on；--ok-mode smart 清理 switch_off 并写 switch_on
	if code := runCLI([]string{"--root", root, "--ok-mode", "focus", "--verify"}); code != 0 {
		t.Fatalf("expected --ok-mode focus to succeed, got %d", code)
	}
	if !isFile(p.switchOffPath()) || isFile(p.switchOnPath()) {
		t.Fatalf("expected switch_off present and switch_on absent after --ok-mode focus")
	}
	if d, _ := p.readDash(); d.OkSwitch {
		t.Fatalf("expected readDash().OkSwitch=false in focus mode")
	}

	if code := runCLI([]string{"--root", root, "--ok-mode", "smart", "--verify"}); code != 0 {
		t.Fatalf("expected --ok-mode smart to succeed, got %d", code)
	}
	if isFile(p.switchOffPath()) || !isFile(p.switchOnPath()) {
		t.Fatalf("expected switch_off absent and switch_on present after --ok-mode smart")
	}
	if d, _ := p.readDash(); !d.OkSwitch {
		t.Fatalf("expected readDash().OkSwitch=true in smart mode")
	}
}

func TestCLIV25AssistFlagsAndVinylSkin(t *testing.T) {
	root := makeFakeUSB(t)
	p := pkg{Root: root}

	// 1. 一键通过 CLI 选装黑胶音乐皮肤 + 开启自动关启停 + 开启低速转向 360
	if code := runCLI([]string{
		"--root", root,
		"--vinyl-skin", "on",
		"--auto-ss-off", "on",
		"--turn-360", "on",
		"--radar-360", "on",
		"--ud-theme", "on",
		"--verify", "--json",
	}); code != 0 {
		t.Fatalf("expected v25 CLI flags to succeed, got %d", code)
	}

	// 自动补齐 hud + cluster
	for _, d := range []string{"VW_HUD_1_RouteGuidance", "VW_HUD_2_ClusterNav", "VW_HUD_3_CarPlayCluster"} {
		if loc, _ := p.location(d); loc != "mods" {
			t.Fatalf("expected %s in mods, got %q", d, loc)
		}
	}
	if !isFile(p.autoSSOffPath()) || isFile(p.autoSSOnPath()) {
		t.Fatalf("expected auto_ss_off present and auto_ss_on absent")
	}
	if !isFile(p.turn360OnPath()) || isFile(p.turn360OffPath()) {
		t.Fatalf("expected turn_360_on present and turn_360_off absent")
	}
	if !isFile(p.radar360OnPath()) || isFile(p.radar360OffPath()) {
		t.Fatalf("expected radar_360_on present and radar_360_off absent")
	}
	if !isFile(p.udThemePath()) || isFile(p.udThemeOffPath()) {
		t.Fatalf("expected ud_theme present and ud_theme_off absent")
	}
	v23 := p.readV23()
	if !v23.Enabled || !v23.VinylSkin || !v23.HasTheme {
		t.Fatalf("expected VinylSkin enabled via CLI, got %+v", v23)
	}
	dash, _ := p.readDash()
	if !dash.AutoSSOff || !dash.Turn360On || !dash.Radar360On || !dash.UdTheme {
		t.Fatalf("expected AutoSSOff/Turn360On/Radar360On/UdTheme true via CLI, got %+v", dash)
	}

	// 2. 通过 CLI 全部关闭回默认状态
	if code := runCLI([]string{
		"--root", root,
		"--vinyl-skin", "off",
		"--auto-ss-off", "off",
		"--turn-360", "off",
		"--radar-360", "off",
		"--ud-theme", "off",
		"--verify",
	}); code != 0 {
		t.Fatalf("expected v25 CLI off flags to succeed, got %d", code)
	}
	if isFile(p.autoSSOffPath()) || !isFile(p.autoSSOnPath()) {
		t.Fatalf("expected auto_ss_off removed and auto_ss_on present")
	}
	if isFile(p.turn360OnPath()) || !isFile(p.turn360OffPath()) {
		t.Fatalf("expected turn_360_on removed and turn_360_off present")
	}
	if isFile(p.radar360OnPath()) || !isFile(p.radar360OffPath()) {
		t.Fatalf("expected radar_360_on removed and radar_360_off present")
	}
	if isFile(p.udThemePath()) || !isFile(p.udThemeOffPath()) {
		t.Fatalf("expected ud_theme removed and ud_theme_off present")
	}
	v23Off := p.readV23()
	if v23Off.Enabled || v23Off.VinylSkin || v23Off.UltraSkin || v23Off.HasTheme {
		t.Fatalf("expected VinylSkin disabled via CLI, got %+v", v23Off)
	}
}

func TestCLIPresetMaxAndUltraSkin(t *testing.T) {
	root := makeFakeUSB(t)
	p := pkg{Root: root}

	// 1. 互斥校验：--vinyl-skin on 与 --ultra-skin on 不能同时指定
	if code := runCLI([]string{"--root", root, "--vinyl-skin", "on", "--ultra-skin", "on"}); code == 0 {
		t.Fatalf("expected non-zero exit when both --vinyl-skin on and --ultra-skin on are given")
	}

	// 2. --preset max：安装推荐全套 + voice（VW_VoiceClimate）+ Ultra 双主题大字皮肤，但不强开启停/360
	if code := runCLI([]string{"--root", root, "--preset", "max", "--verify", "--json"}); code != 0 {
		t.Fatalf("expected --preset max --verify to succeed, got %d", code)
	}
	for _, d := range []string{
		"VW_FullScreenCarPlay", "AppleCarPlay",
		"VW_HUD_1_RouteGuidance", "VW_HUD_2_ClusterNav", "VW_HUD_3_CarPlayCluster",
		"VW_VoiceClimate", "VW_WiFi_Dev",
	} {
		if loc, _ := p.location(d); loc != "mods" {
			t.Fatalf("expected %s in Mods/ after --preset max, got %q", d, loc)
		}
	}
	v23 := p.readV23()
	if !v23.Enabled || !v23.UltraSkin || v23.VinylSkin || !v23.HasTheme {
		t.Fatalf("expected UltraSkin enabled after --preset max, got %+v", v23)
	}
	dash, _ := p.readDash()
	if dash.AutoSSOff || dash.Turn360On || dash.Radar360On {
		t.Fatalf("expected --preset max to keep AutoSSOff/Turn360On/Radar360On default OFF, got %+v", dash)
	}

	// 3. --ultra-skin off 恢复经典通道，不影响已装模块
	if code := runCLI([]string{"--root", root, "--ultra-skin", "off", "--verify"}); code != 0 {
		t.Fatalf("expected --ultra-skin off --verify to succeed, got %d", code)
	}
	v23Off := p.readV23()
	if v23Off.Enabled || v23Off.UltraSkin || v23Off.HasTheme {
		t.Fatalf("expected UltraSkin cleared after --ultra-skin off, got %+v", v23Off)
	}

	// 4. --ultra-skin on 自动补齐 hud + cluster
	root2 := makeFakeUSB(t)
	p2 := pkg{Root: root2}
	if code := runCLI([]string{"--root", root2, "--ultra-skin", "on", "--verify"}); code != 0 {
		t.Fatalf("expected --ultra-skin on --verify to succeed, got %d", code)
	}
	for _, d := range []string{"VW_HUD_1_RouteGuidance", "VW_HUD_2_ClusterNav", "VW_HUD_3_CarPlayCluster"} {
		if loc, _ := p2.location(d); loc != "mods" {
			t.Fatalf("expected %s auto-installed by --ultra-skin on, got %q", d, loc)
		}
	}
	if st := p2.readV23(); !st.Enabled || !st.UltraSkin {
		t.Fatalf("expected UltraSkin=true after --ultra-skin on, got %+v", st)
	}
}
