// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
// Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md

package main

import (
	"os"
	"path/filepath"
	"testing"
)

func TestVoiceModLifecycleAndDefaultOff(t *testing.T) {
	root := makeFakeUSB(t)
	p := pkg{Root: root}

	// 1. 验证 voice 元数据注册正确
	vf, ok := featureByID("voice")
	if !ok {
		t.Fatalf("voice feature not registered in features")
	}
	if len(vf.Dirs) != 1 || vf.Dirs[0] != "VW_VoiceClimate" {
		t.Fatalf("expected voice Dirs=[VW_VoiceClimate], got %v", vf.Dirs)
	}

	// 2. 默认不勾选铁律：初始位于 未选模块/，状态为 skip
	st := p.state()
	if st.States["voice"] != "skip" {
		t.Fatalf("expected default voice state skip, got %q", st.States["voice"])
	}
	if isDir(filepath.Join(root, "Mods", "VW_VoiceClimate")) {
		t.Fatalf("VW_VoiceClimate must not be in Mods/ by default")
	}
	if !isDir(filepath.Join(root, parkDir, "VW_VoiceClimate")) {
		t.Fatalf("expected VW_VoiceClimate parked in %s/ by default", parkDir)
	}

	// 3. 稳妥预设（base / driver / full）绝不强推 voice（仅 max 预设或用户手动勾选时才安装）
	for _, preset := range []string{"base", "driver", "full"} {
		if code := runCLI([]string{"--root", root, "--preset", preset, "--verify"}); code != 0 {
			t.Fatalf("--preset %s failed with exit code %d", preset, code)
		}
		if loc, err := p.location("VW_VoiceClimate"); err != nil || loc != "park" {
			t.Fatalf("--preset %s must keep VW_VoiceClimate parked in %s/, got loc=%q err=%v", preset, parkDir, loc, err)
		}
		if v23 := p.readV23(); v23.UltraSkin {
			t.Fatalf("--preset %s must not auto-enable UltraSkin", preset)
		}
	}

	// 4. 单独安装 voice（独占 99 槽位，无前置模块依赖）-> 移入 Mods/ 且 verify 通过
	req := applyReq{Features: allSkipFeatures(), Dash: defaultDash()}
	req.Features["voice"] = "install"
	if _, _, err := p.apply(req); err != nil {
		t.Fatalf("apply voice=install alone failed: %v", err)
	}
	if !isDir(filepath.Join(root, "Mods", "VW_VoiceClimate")) {
		t.Fatalf("expected Mods/VW_VoiceClimate after install")
	}
	if isDir(filepath.Join(root, parkDir, "VW_VoiceClimate")) {
		t.Fatalf("VW_VoiceClimate should be moved out of %s/", parkDir)
	}
	if isFile(filepath.Join(root, "Mods", "VW_VoiceClimate", "uninstall.txt")) {
		t.Fatalf("unexpected uninstall.txt on voice install")
	}
	if rep := p.verify(); !rep.OK {
		t.Fatalf("expected verify OK for standalone voice install, got errors=%v", rep.Errors)
	}

	// 5. 与 HUD / 仪表地图 / 无线控制台共存
	req.Features["hud"] = "install"
	req.Features["cluster"] = "install"
	req.Features["voice"] = "install"
	if _, _, err := p.apply(req); err != nil {
		t.Fatalf("apply hud+cluster+voice coexistence failed: %v", err)
	}
	if rep := p.verify(); !rep.OK {
		t.Fatalf("expected verify OK for hud+cluster+voice coexistence, got errors=%v", rep.Errors)
	}

	// 6. 卸载 voice -> 写入 uninstall.txt 且不影响 HUD / 仪表地图
	req.Features["voice"] = "uninstall"
	if _, _, err := p.apply(req); err != nil {
		t.Fatalf("apply voice=uninstall failed: %v", err)
	}
	st = p.state()
	if st.States["voice"] != "uninstall" {
		t.Fatalf("expected voice state uninstall, got %q", st.States["voice"])
	}
	if !isFile(filepath.Join(root, "Mods", "VW_VoiceClimate", "uninstall.txt")) {
		t.Fatalf("expected uninstall.txt in Mods/VW_VoiceClimate")
	}
	if isFile(filepath.Join(root, "Mods", "VW_HUD_2_ClusterNav", "uninstall.txt")) {
		t.Fatalf("uninstalling voice must not touch VW_HUD_2_ClusterNav")
	}

	// 7. 切回 skip -> 移回 未选模块/ 并删除 uninstall.txt
	req.Features["voice"] = "skip"
	if _, _, err := p.apply(req); err != nil {
		t.Fatalf("apply voice=skip failed: %v", err)
	}
	if isDir(filepath.Join(root, "Mods", "VW_VoiceClimate")) {
		t.Fatalf("Mods/VW_VoiceClimate must be removed on skip")
	}
	if !isDir(filepath.Join(root, parkDir, "VW_VoiceClimate")) {
		t.Fatalf("expected VW_VoiceClimate moved back to %s/", parkDir)
	}
	if isFile(filepath.Join(root, parkDir, "VW_VoiceClimate", "uninstall.txt")) {
		t.Fatalf("uninstall.txt must be cleaned when switching voice back to skip")
	}

	// 8. CLI --install / --uninstall / --skip 与 --preset driver --install voice 组合验证
	if code := runCLI([]string{"--root", root, "--preset", "driver", "--install", "voice", "--verify"}); code != 0 {
		t.Fatalf("CLI --preset driver --install voice failed with exit code %d", code)
	}
	if !isDir(filepath.Join(root, "Mods", "VW_VoiceClimate")) {
		t.Fatalf("expected Mods/VW_VoiceClimate after CLI --install voice")
	}
	if code := runCLI([]string{"--root", root, "--uninstall", "voice", "--verify"}); code != 0 {
		t.Fatalf("CLI --uninstall voice failed with exit code %d", code)
	}
	if !isFile(filepath.Join(root, "Mods", "VW_VoiceClimate", "uninstall.txt")) {
		t.Fatalf("expected uninstall.txt after CLI --uninstall voice")
	}
	if code := runCLI([]string{"--root", root, "--skip", "voice", "--verify"}); code != 0 {
		t.Fatalf("CLI --skip voice failed with exit code %d", code)
	}
	if _, err := os.Stat(filepath.Join(root, "Mods", "VW_VoiceClimate")); !os.IsNotExist(err) {
		t.Fatalf("expected Mods/VW_VoiceClimate removed after CLI --skip voice, err=%v", err)
	}
}
