// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
// Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md

package main

// v23 30fps AI custom theme configuration inside VW_HUD_3_CarPlayCluster/Update/:
//   - v23_mode                 : opt-in flag (default absent -> head unit runs stable v22.1 path)
//   - v23_idle / v23_idle_off  : optional idle custom theme when no CarPlay map stream (Issue #32)
//   - themes_user/my_theme.js  : optional single-file 1..8 skin JS bundle written once via USB flash

import (
	"bytes"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"unicode/utf8"
)

const v23MaxThemeBytes = 128 * 1024

type v23State struct {
	Enabled   bool   `json:"enabled"`
	Idle      bool   `json:"idle"`
	VinylSkin bool   `json:"vinylSkin"`
	UltraSkin bool   `json:"ultraSkin"`
	HasTheme  bool   `json:"hasTheme"`
	ThemeSize int    `json:"themeSize"`
	ThemeName string `json:"themeName"`
}

type v23ApplyReq struct {
	Enabled     bool   `json:"enabled"`
	Idle        bool   `json:"idle,omitempty"`
	IdleOff     bool   `json:"idleOff,omitempty"` // 显式写 v23_idle_off 覆盖车机已有开关（CLI --v23-idle off 或取消 U 盘已有 v23_idle）
	VinylSkin   bool   `json:"vinylSkin,omitempty"`
	UltraSkin   bool   `json:"ultraSkin,omitempty"`
	ThemeAction string `json:"themeAction"` // "keep" | "set" | "clear" | "vinyl" | "ultra"
	ThemeCode   string `json:"themeCode,omitempty"`

	AcceptSkinWarnings bool `json:"acceptSkinWarnings,omitempty"` // 车主看过体检警告后仍要保存
}

func embeddedVinylTheme() ([]byte, error) {
	b, err := web.ReadFile("web/vinyl_music_theme.js")
	if err != nil || len(b) == 0 {
		return nil, fmt.Errorf("内置黑胶音乐皮肤模板缺失：%v", err)
	}
	return b, nil
}

func embeddedUltraTheme() ([]byte, error) {
	b, err := web.ReadFile("web/ultra_dual_theme.js")
	if err != nil || len(b) == 0 {
		return nil, fmt.Errorf("内置 Ultra 双主题大字皮肤模板缺失：%v", err)
	}
	return b, nil
}

func isVinylMusicTheme(b []byte) bool {
	if len(b) == 0 {
		return false
	}
	if tpl, err := embeddedVinylTheme(); err == nil && bytes.Equal(bytes.TrimSpace(b), bytes.TrimSpace(tpl)) {
		return true
	}
	s := string(b)
	return strings.Contains(s, `id: "vinyl_music"`) && strings.Contains(s, `author: "touareg-cn-carplay-mods"`)
}

func isUltraDualTheme(b []byte) bool {
	if len(b) == 0 {
		return false
	}
	if tpl, err := embeddedUltraTheme(); err == nil && bytes.Equal(bytes.TrimSpace(b), bytes.TrimSpace(tpl)) {
		return true
	}
	s := string(b)
	return strings.Contains(s, `id: "ultra_nav_big"`) && strings.Contains(s, `id: "ultra_vinyl_music"`)
}

var (
	reV23BlockCmt = regexp.MustCompile(`(?s)/\*.*?\*/`)
	reV23LineCmt  = regexp.MustCompile(`//[^\n]*`)
	reV23Forbid   = regexp.MustCompile(`\b(window|document|fetch|XMLHttpRequest|WebSocket|localStorage|sessionStorage|eval|Function|importScripts|setTimeout|setInterval)\b`)
	reV23Name     = regexp.MustCompile(`(?:^|[\s,{])["']?name["']?\s*:\s*["']([^"']{1,60})["']`)
)

func (p pkg) v23Dir() string {
	d := p.modPath("VW_HUD_3_CarPlayCluster")
	if d == "" {
		return ""
	}
	return filepath.Join(d, "Update")
}

func (p pkg) readV23() v23State {
	var st v23State
	dir := p.v23Dir()
	if dir == "" {
		return st
	}
	tp := filepath.Join(dir, "themes_user", "my_theme.js")
	var themeBytes []byte
	if b, err := os.ReadFile(tp); err == nil && len(b) > 0 {
		themeBytes = b
		st.HasTheme = true
		st.ThemeSize = len(b)
		if m := reV23Name.FindSubmatch(b); len(m) >= 2 {
			st.ThemeName = string(m[1])
		} else {
			st.ThemeName = "my_theme.js"
		}
	}
	// 与车机 install.sh 保持一致：有 v23_mode，或存在非空自定义皮肤/v23_idle 且未显式写 v23_off，均视作启用 v23
	st.Idle = isFile(filepath.Join(dir, "v23_idle"))
	st.Enabled = isFile(filepath.Join(dir, "v23_mode")) || ((st.HasTheme || st.Idle) && !isFile(filepath.Join(dir, "v23_off")))
	st.VinylSkin = st.Enabled && st.HasTheme && isVinylMusicTheme(themeBytes)
	st.UltraSkin = st.Enabled && st.HasTheme && isUltraDualTheme(themeBytes)
	return st
}

func validateV23(r v23ApplyReq) error {
	if r.ThemeAction != "" && r.ThemeAction != "keep" && r.ThemeAction != "set" && r.ThemeAction != "clear" && r.ThemeAction != "vinyl" && r.ThemeAction != "ultra" {
		return fmt.Errorf("无效的 v23 皮肤操作：%s", r.ThemeAction)
	}
	wantVinyl := r.VinylSkin || r.ThemeAction == "vinyl"
	wantUltra := r.UltraSkin || r.ThemeAction == "ultra"
	if wantVinyl && wantUltra {
		return fmt.Errorf("黑胶音乐皮肤与 Ultra 双主题大字皮肤不能同时启用，请二选一")
	}
	if wantVinyl {
		b, err := embeddedVinylTheme()
		if err != nil {
			return err
		}
		return validateV23(v23ApplyReq{Enabled: true, ThemeAction: "set", ThemeCode: string(b)})
	}
	if wantUltra {
		b, err := embeddedUltraTheme()
		if err != nil {
			return err
		}
		return validateV23(v23ApplyReq{Enabled: true, ThemeAction: "set", ThemeCode: string(b)})
	}
	if r.ThemeAction != "set" {
		return nil
	}
	if len(r.ThemeCode) == 0 || len(r.ThemeCode) > v23MaxThemeBytes {
		return fmt.Errorf("自定义皮肤大小不合法（当前 %d B，需 1 B ～ 128 KB）", len(r.ThemeCode))
	}
	if !utf8.ValidString(r.ThemeCode) {
		return fmt.Errorf("自定义皮肤文件必须是 UTF-8 纯文本")
	}
	stripped := reV23LineCmt.ReplaceAllString(reV23BlockCmt.ReplaceAllString(r.ThemeCode, ""), "")
	if m := reV23Forbid.FindString(stripped); m != "" {
		return fmt.Errorf("自定义皮肤包含车机禁止接口：%s（仅允许使用 ctx / bus 绘制）", m)
	}
	if !strings.Contains(stripped, "render") && !strings.Contains(stripped, "THEMES") {
		return fmt.Errorf("自定义皮肤缺少 THEMES 数组或 render(ctx, bus) 函数")
	}
	err := checkSkin(r.ThemeCode)
	var is *skinIssue
	if errors.As(err, &is) && !is.Hard && r.AcceptSkinWarnings {
		return nil
	}
	return err
}

// keptThemeWarning 检查 U 盘里原有、这次没换的皮肤。只提醒，不挡车主保存别的设置（车机自己会退回默认仪表）。
func (p pkg) keptThemeWarning(r v23ApplyReq) string {
	if !r.Enabled || (r.ThemeAction != "" && r.ThemeAction != "keep") || r.VinylSkin || r.UltraSkin || p.v23Dir() == "" {
		return ""
	}
	b, err := os.ReadFile(filepath.Join(p.v23Dir(), "themes_user", "my_theme.js"))
	if err != nil || len(b) == 0 {
		return ""
	}
	return skinWarning(validateV23(v23ApplyReq{Enabled: true, ThemeAction: "set", ThemeCode: string(b)}))
}

func skinWarning(err error) string {
	if err == nil {
		return ""
	}
	head, msg := "上车后可能显示不正常，或退回默认仪表", err.Error()
	var is *skinIssue
	if errors.As(err, &is) {
		_, msg, _ = strings.Cut(is.brief(), "\n")
		if !is.Hard {
			head = "能运行，但有几处可能看不清或显示不全"
		}
	}
	return "⚠️ U 盘里的自定义皮肤" + head + "。其他设置不受影响，可以换成修好的皮肤，或恢复默认皮肤。\n" + msg
}

func (p pkg) writeV23(r v23ApplyReq) ([]string, error) {
	dir := p.v23Dir()
	if dir == "" {
		return nil, fmt.Errorf("找不到 VW_HUD_3_CarPlayCluster/Update 目录")
	}
	var logs []string
	userDir := filepath.Join(dir, "themes_user")
	themePath := filepath.Join(userDir, "my_theme.js")
	action := r.ThemeAction
	if action != "set" {
		if r.UltraSkin && action != "vinyl" {
			action = "ultra"
		} else if r.VinylSkin && action != "ultra" {
			action = "vinyl"
		}
	}
	switch action {
	case "vinyl":
		vb, err := embeddedVinylTheme()
		if err != nil {
			return logs, err
		}
		if err := os.MkdirAll(userDir, 0o755); err != nil {
			return logs, err
		}
		if err := writeFileSync(themePath, vb, 0o644); err != nil {
			return logs, err
		}
		r.Enabled = true
		logs = append(logs, fmt.Sprintf("黑胶音乐皮肤（选装）：已写入公开版双主题 vinyl_music_theme.js（%.1f KB，含约 0.5 秒歌词延迟；方向盘上下键可在经典导航地图 ↔ 黑胶音乐间切换）", float64(len(vb))/1024.0))
	case "ultra":
		ub, err := embeddedUltraTheme()
		if err != nil {
			return logs, err
		}
		if err := os.MkdirAll(userDir, 0o755); err != nil {
			return logs, err
		}
		if err := writeFileSync(themePath, ub, 0o644); err != nil {
			return logs, err
		}
		r.Enabled = true
		logs = append(logs, fmt.Sprintf("Ultra 双主题大字皮肤（选装）：已写入 ultra_dual_theme.js（%.1f KB，全元素 ≥24px 大字高对比度，含约 0.5 秒歌词延迟；方向盘上下键可在全屏地图 ↔ 大封面黑胶音乐间切换）", float64(len(ub))/1024.0))
	case "set":
		if err := os.MkdirAll(userDir, 0o755); err != nil {
			return logs, err
		}
		if err := writeFileSync(themePath, []byte(r.ThemeCode), 0o644); err != nil {
			return logs, err
		}
		logs = append(logs, fmt.Sprintf("已写入自定义 AI 皮肤到 U 盘：themes_user/my_theme.js（%.1f KB，上车插 U 盘一次生效）", float64(len(r.ThemeCode))/1024.0))
	case "clear":
		if isFile(themePath) {
			if err := os.Remove(themePath); err != nil {
				return logs, err
			}
		}
		_ = os.Remove(userDir)
		logs = append(logs, "已清除 U 盘自定义皮肤（保持经典全屏导航 + 原版左右信息框）")
	}

	if r.Idle {
		r.Enabled = true
	}

	flagPath := filepath.Join(dir, "v23_mode")
	offPath := filepath.Join(dir, "v23_off")
	if r.Enabled {
		if err := writeFileSync(flagPath, []byte("1\n"), 0o644); err != nil {
			return logs, err
		}
		if isFile(offPath) {
			_ = os.Remove(offPath)
		}
		logs = append(logs, "v23 皮肤引擎：已启用（30fps 双纹理稳态，异常自动退回经典通道）")
	} else {
		if isFile(flagPath) {
			if err := os.Remove(flagPath); err != nil {
				return logs, err
			}
		}
		if isFile(themePath) {
			if err := writeFileSync(offPath, []byte("1\n"), 0o644); err != nil {
				return logs, err
			}
		} else if isFile(offPath) {
			_ = os.Remove(offPath)
		}
		logs = append(logs, "v23 皮肤引擎：关闭（默认保持经典全屏导航 + 原版左右信息框）")
	}

	idlePath := filepath.Join(dir, "v23_idle")
	idleOffPath := filepath.Join(dir, "v23_idle_off")
	if r.Idle {
		if isFile(idleOffPath) {
			_ = os.Remove(idleOffPath)
		}
		if err := writeFileSync(idlePath, []byte("1\n"), 0o644); err != nil {
			return logs, err
		}
		logs = append(logs, "无地图流 / 断联待机皮肤（v23_idle）：已开启（未连 CarPlay 或连单屏盒子时仪表显示待机皮肤）")
	} else {
		hadIdle := isFile(idlePath)
		if hadIdle {
			if err := os.Remove(idlePath); err != nil {
				return logs, err
			}
		}
		if hadIdle || r.IdleOff {
			if err := writeFileSync(idleOffPath, []byte("1\n"), 0o644); err != nil {
				return logs, err
			}
			logs = append(logs, "无地图流 / 断联待机皮肤（v23_idle）：已显式关闭（无 CarPlay 地图流时退回原车地图）")
		}
	}
	return logs, nil
}
