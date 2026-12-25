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

func TestV23ConfigRoundTrip(t *testing.T) {
	root := t.TempDir()
	upd := filepath.Join(root, "Mods", "VW_HUD_3_CarPlayCluster", "Update")
	if err := os.MkdirAll(upd, 0o755); err != nil {
		t.Fatal(err)
	}
	p := pkg{Root: root}

	// Default state: v23_mode off, vinyl_skin off, ultra_skin off, no custom theme
	st0 := p.readV23()
	if st0.Enabled || st0.VinylSkin || st0.UltraSkin || st0.HasTheme {
		t.Fatalf("expected default off, got %+v", st0)
	}

	// Reject forbidden API (eval / setTimeout / setInterval) even outside comments
	for _, bad := range []string{
		"const THEME={id:'x'}; function render(){ eval('1'); }",
		"const THEME={id:'x'}; function render(){ setTimeout(function(){}, 10); }",
		"const THEME={id:'x'}; function render(){ setInterval(function(){}, 10); }",
	} {
		if err := validateV23(v23ApplyReq{
			Enabled: true, ThemeAction: "set", ThemeCode: bad,
		}); err == nil {
			t.Fatalf("expected forbidden API error for %q", bad)
		}
	}

	// Allow comments mentioning forbidden APIs (just like my_theme.js header instructions)
	goodTheme := "/* 禁止使用 window / eval */\nconst THEMES = [{ id: 's1', name: '红黑运动', render(ctx, bus) { ctx.clear(0,0,0,1); ctx.text(bus.gear, 960, 340, { size: 72 }); } }];\n"
	if err := validateV23(v23ApplyReq{Enabled: true, ThemeAction: "set", ThemeCode: goodTheme}); err != nil {
		t.Fatalf("unexpected validation err: %v", err)
	}
	if _, err := p.writeV23(v23ApplyReq{Enabled: true, ThemeAction: "set", ThemeCode: goodTheme}); err != nil {
		t.Fatal(err)
	}
	st1 := p.readV23()
	if !st1.Enabled || !st1.HasTheme || st1.ThemeName != "红黑运动" || st1.ThemeSize != len(goodTheme) {
		t.Fatalf("unexpected state after write: %+v", st1)
	}

	// Oversize > 128KB rejected
	if err := validateV23(v23ApplyReq{Enabled: true, ThemeAction: "set", ThemeCode: strings.Repeat("a", v23MaxThemeBytes+1)}); err == nil {
		t.Fatal("expected oversize rejection")
	}

	// Turn off v23_mode while keeping custom theme -> writes v23_off so install.sh respects opt-out
	if _, err := p.writeV23(v23ApplyReq{Enabled: false, ThemeAction: "keep"}); err != nil {
		t.Fatal(err)
	}
	if !isFile(filepath.Join(upd, "v23_off")) || isFile(filepath.Join(upd, "v23_mode")) {
		t.Fatalf("expected v23_off present and v23_mode removed")
	}
	stOff := p.readV23()
	if stOff.Enabled || !stOff.HasTheme {
		t.Fatalf("expected disabled with kept theme, got %+v", stOff)
	}

	// Simulate AI manually dropping my_theme.js without v23_mode or v23_off -> treated as enabled (matches install.sh auto-enable)
	_ = os.Remove(filepath.Join(upd, "v23_off"))
	stAuto := p.readV23()
	if !stAuto.Enabled || !stAuto.HasTheme {
		t.Fatalf("expected auto-enabled when theme exists without v23_off, got %+v", stAuto)
	}

	// Turn off v23_mode + clear theme -> removes v23_off too
	if _, err := p.writeV23(v23ApplyReq{Enabled: false, ThemeAction: "clear"}); err != nil {
		t.Fatal(err)
	}
	if isFile(filepath.Join(upd, "v23_off")) || isFile(filepath.Join(upd, "v23_mode")) {
		t.Fatalf("expected both v23_mode and v23_off absent after clear")
	}
	st2 := p.readV23()
	if st2.Enabled || st2.HasTheme {
		t.Fatalf("expected cleared state, got %+v", st2)
	}
}

func TestV23ThemeNameRegex(t *testing.T) {
	cases := []struct {
		desc string
		code string
		want string // "" 表示不应匹配，readV23 回退为 "my_theme.js"
	}{
		{
			desc: "标准 JS 键名 + 双引号中文",
			code: `const THEME = { id: 't1', name: "中文名", render(ctx, bus) {} };`,
			want: "中文名",
		},
		{
			desc: "JSON 风格双引号键名（Issue #16 黑胶皮肤）",
			code: "const THEME = {\n  \"id\": \"vinyl\",\n  \"name\": \"CarPlay 黑胶播放器\",\n  render(ctx, bus) {}\n};\n",
			want: "CarPlay 黑胶播放器",
		},
		{
			desc: "JSON 风格紧贴花括号无空格",
			code: `const THEME = {"name": "CarPlay 黑胶播放器", render(ctx, bus) {}};`,
			want: "CarPlay 黑胶播放器",
		},
		{
			desc: "单引号键名 + 单引号值",
			code: `const THEME = { id: 'x', 'name': 'x', render(ctx, bus) {} };`,
			want: "x",
		},
		{
			desc: "顶格 name 键名",
			code: `name: "顶格皮肤"`,
			want: "顶格皮肤",
		},
		{
			desc: "不误匹配 JSON 风格 username",
			code: `const cfg = { "username": "foo", render(ctx, bus) {} };`,
			want: "",
		},
		{
			desc: "不误匹配 filename",
			code: `const cfg = { filename: "bar", render(ctx, bus) {} };`,
			want: "",
		},
		{
			desc: "username/filename 在前时跳过并正确提取后续真实 name",
			code: `const cfg = { "username": "foo", filename: "bar", "name": "CarPlay 黑胶播放器", render(ctx, bus) {} };`,
			want: "CarPlay 黑胶播放器",
		},
	}

	root := t.TempDir()
	themeDir := filepath.Join(root, "Mods", "VW_HUD_3_CarPlayCluster", "Update", "themes_user")
	if err := os.MkdirAll(themeDir, 0o755); err != nil {
		t.Fatal(err)
	}
	themePath := filepath.Join(themeDir, "my_theme.js")
	p := pkg{Root: root}

	for _, tc := range cases {
		m := reV23Name.FindStringSubmatch(tc.code)
		got := ""
		if len(m) >= 2 {
			got = m[1]
		}
		if got != tc.want {
			t.Errorf("[%s] reV23Name mismatch: got %q, want %q (code=%q)", tc.desc, got, tc.want, tc.code)
		}

		if err := os.WriteFile(themePath, []byte(tc.code), 0o644); err != nil {
			t.Fatal(err)
		}
		st := p.readV23()
		wantName := tc.want
		if wantName == "" {
			wantName = "my_theme.js"
		}
		if st.ThemeName != wantName {
			t.Errorf("[%s] readV23 ThemeName mismatch: got %q, want %q", tc.desc, st.ThemeName, wantName)
		}
	}
}

func TestVinylSkinOptInRoundTrip(t *testing.T) {
	root := t.TempDir()
	upd := filepath.Join(root, "Mods", "VW_HUD_3_CarPlayCluster", "Update")
	if err := os.MkdirAll(upd, 0o755); err != nil {
		t.Fatal(err)
	}
	p := pkg{Root: root}

	// 1) 默认关闭
	st0 := p.readV23()
	if st0.Enabled || st0.VinylSkin || st0.HasTheme {
		t.Fatalf("expected vinyl_skin default off, got %+v", st0)
	}

	// 2) 校验并选装公开版黑胶音乐皮肤 -> 写入 vinyl_music_theme.js + v23_mode，无 v23_off
	reqOn := v23ApplyReq{Enabled: true, VinylSkin: true, ThemeAction: "vinyl"}
	if err := validateV23(reqOn); err != nil {
		t.Fatalf("validateV23(vinyl) failed: %v", err)
	}
	logs, err := p.writeV23(reqOn)
	if err != nil {
		t.Fatalf("writeV23(vinyl) failed: %v", err)
	}
	if !strings.Contains(strings.Join(logs, "\n"), "0.5 秒歌词延迟") {
		t.Fatalf("expected 0.5s lyric latency note in vinyl logs, got %v", logs)
	}
	if !isFile(filepath.Join(upd, "v23_mode")) || isFile(filepath.Join(upd, "v23_off")) {
		t.Fatalf("expected v23_mode present and v23_off absent after vinyl opt-in")
	}
	st1 := p.readV23()
	if !st1.Enabled || !st1.VinylSkin || !st1.HasTheme || st1.ThemeSize < 4000 {
		t.Fatalf("expected VinylSkin=true after opt-in, got %+v", st1)
	}
	// 验证写入内容不含任何暂停明暗闪烁开关且 author 为公开仓
	raw, err := os.ReadFile(filepath.Join(upd, "themes_user", "my_theme.js"))
	if err != nil {
		t.Fatal(err)
	}
	if !strings.Contains(string(raw), `author: "touareg-cn-carplay-mods"`) ||
		strings.Contains(string(raw), "blurPaused") || strings.Contains(string(raw), "coverPaused") {
		t.Fatalf("vinyl_music_theme.js failed public / anti-flicker invariant check")
	}

	// 3) 取消选装（清除皮肤并关闭 v23_mode）-> 恢复默认经典通道
	if _, err := p.writeV23(v23ApplyReq{Enabled: false, VinylSkin: false, ThemeAction: "clear"}); err != nil {
		t.Fatal(err)
	}
	st2 := p.readV23()
	if st2.Enabled || st2.VinylSkin || st2.UltraSkin || st2.HasTheme {
		t.Fatalf("expected vinyl_skin cleared, got %+v", st2)
	}
}

func TestUltraSkinOptInRoundTrip(t *testing.T) {
	root := t.TempDir()
	upd := filepath.Join(root, "Mods", "VW_HUD_3_CarPlayCluster", "Update")
	if err := os.MkdirAll(upd, 0o755); err != nil {
		t.Fatal(err)
	}
	p := pkg{Root: root}

	// 1) 默认关闭
	st0 := p.readV23()
	if st0.Enabled || st0.UltraSkin || st0.VinylSkin || st0.HasTheme {
		t.Fatalf("expected ultra_skin default off, got %+v", st0)
	}

	// 2) 互斥校验：不能同时开启 vinylSkin 与 ultraSkin
	if err := validateV23(v23ApplyReq{Enabled: true, VinylSkin: true, UltraSkin: true}); err == nil {
		t.Fatalf("expected mutual exclusion error for vinylSkin + ultraSkin")
	}

	// 3) 校验并选装 Ultra 双主题大字皮肤 -> 写入 ultra_dual_theme.js + v23_mode，无 v23_off
	reqOn := v23ApplyReq{Enabled: true, UltraSkin: true, ThemeAction: "ultra"}
	if err := validateV23(reqOn); err != nil {
		t.Fatalf("validateV23(ultra) failed: %v", err)
	}
	logs, err := p.writeV23(reqOn)
	if err != nil {
		t.Fatalf("writeV23(ultra) failed: %v", err)
	}
	if !strings.Contains(strings.Join(logs, "\n"), "Ultra 双主题大字皮肤") {
		t.Fatalf("expected Ultra skin log message, got %v", logs)
	}
	if !isFile(filepath.Join(upd, "v23_mode")) || isFile(filepath.Join(upd, "v23_off")) {
		t.Fatalf("expected v23_mode present and v23_off absent after ultra opt-in")
	}
	st1 := p.readV23()
	if !st1.Enabled || !st1.UltraSkin || st1.VinylSkin || !st1.HasTheme || st1.ThemeSize < 4000 {
		t.Fatalf("expected UltraSkin=true VinylSkin=false after opt-in, got %+v", st1)
	}
	// 验证写入内容含两套 Ultra 主题且无播放/暂停明暗跳闪样式
	raw, err := os.ReadFile(filepath.Join(upd, "themes_user", "my_theme.js"))
	if err != nil {
		t.Fatal(err)
	}
	s := string(raw)
	if !strings.Contains(s, `id: "ultra_nav_big"`) || !strings.Contains(s, `id: "ultra_vinyl_music"`) ||
		strings.Contains(s, "blurPlay") || strings.Contains(s, "blurPause") {
		t.Fatalf("ultra_dual_theme.js failed dual-theme / anti-flicker invariant check")
	}

	// 4) 切换到黑胶皮肤 -> UltraSkin=false, VinylSkin=true
	if _, err := p.writeV23(v23ApplyReq{Enabled: true, VinylSkin: true, ThemeAction: "vinyl"}); err != nil {
		t.Fatal(err)
	}
	stVinyl := p.readV23()
	if !stVinyl.Enabled || !stVinyl.VinylSkin || stVinyl.UltraSkin {
		t.Fatalf("expected clean switch from ultra to vinyl, got %+v", stVinyl)
	}

	// 5) 清除恢复默认经典通道
	if _, err := p.writeV23(v23ApplyReq{Enabled: false, ThemeAction: "clear"}); err != nil {
		t.Fatal(err)
	}
	st2 := p.readV23()
	if st2.Enabled || st2.VinylSkin || st2.UltraSkin || st2.HasTheme {
		t.Fatalf("expected ultra_skin cleared, got %+v", st2)
	}
}

func TestV23IdleRoundTrip(t *testing.T) {
	root := t.TempDir()
	upd := filepath.Join(root, "Mods", "VW_HUD_3_CarPlayCluster", "Update")
	if err := os.MkdirAll(upd, 0o755); err != nil {
		t.Fatal(err)
	}
	p := pkg{Root: root}

	// 1) 全新 U 盘默认关闭且不写 v23_idle_off（保障升级老车机无损保留/迁移）
	if _, err := p.writeV23(v23ApplyReq{Enabled: false, Idle: false, ThemeAction: "keep"}); err != nil {
		t.Fatal(err)
	}
	if isFile(filepath.Join(upd, "v23_idle")) || isFile(filepath.Join(upd, "v23_idle_off")) {
		t.Fatalf("expected neither v23_idle nor v23_idle_off on fresh untouched USB")
	}

	// 2) 开启 v23_idle（即使 Enabled=false）-> 自动联动开启 v23_mode，写入 v23_idle
	if _, err := p.writeV23(v23ApplyReq{Enabled: false, Idle: true, ThemeAction: "keep"}); err != nil {
		t.Fatal(err)
	}
	if !isFile(filepath.Join(upd, "v23_mode")) || !isFile(filepath.Join(upd, "v23_idle")) || isFile(filepath.Join(upd, "v23_idle_off")) {
		t.Fatalf("expected v23_mode and v23_idle present, v23_idle_off absent")
	}
	stOn := p.readV23()
	if !stOn.Enabled || !stOn.Idle {
		t.Fatalf("expected Enabled=true Idle=true, got %+v", stOn)
	}

	// 3) 曾开启过 v23_idle 后取消勾选 -> 删除 v23_idle 并写入 v23_idle_off 显式覆盖车机端
	if _, err := p.writeV23(v23ApplyReq{Enabled: true, Idle: false, ThemeAction: "keep"}); err != nil {
		t.Fatal(err)
	}
	if !isFile(filepath.Join(upd, "v23_mode")) || isFile(filepath.Join(upd, "v23_idle")) || !isFile(filepath.Join(upd, "v23_idle_off")) {
		t.Fatalf("expected v23_mode kept, v23_idle removed, v23_idle_off written")
	}
	stOff := p.readV23()
	if !stOff.Enabled || stOff.Idle {
		t.Fatalf("expected Enabled=true Idle=false, got %+v", stOff)
	}
}
