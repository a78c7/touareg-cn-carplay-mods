// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
// Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md

package main

// 无界面命令行模式：供本地 AI 助手（Claude Code / Cursor / Codex / Antigravity 等）或脚本一键部署皮肤、
// 选装模块、自检校验、清理 Mac 隐藏文件、刷盘与安全弹出 U 盘。
// 双击启动（无命令行参数）或仅传入目录路径时，仍保持原有网页图形界面行为。

import (
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strings"
)

type verifyReport struct {
	OK                bool              `json:"ok"`
	Root              string            `json:"root"`
	UsbMode           string            `json:"usbMode"`
	Vol               volInfo           `json:"vol"`
	States            map[string]string `json:"states"`
	V23               v23State          `json:"v23"`
	AutoSSOff         bool              `json:"autoSSOff"`
	Turn360On         bool              `json:"turn360On"`
	Radar360On        bool              `json:"radar360On"`
	DashOverlay       bool              `json:"dashOverlay"`
	DashOverlayNative bool              `json:"dashOverlayNative"`
	OffroadAuto       bool              `json:"offroadAuto"`
	MacJunk           int               `json:"macJunk"`
	Logs              []string          `json:"logs,omitempty"`
	Errors            []string          `json:"errors,omitempty"`
	Warnings          []string          `json:"warnings,omitempty"`
	Ejected           string            `json:"ejected,omitempty"`
}

func hasCLIFlags(args []string) bool {
	for _, a := range args {
		if strings.HasPrefix(a, "-") {
			return true
		}
	}
	return false
}

func featureByID(id string) (feature, bool) {
	for _, f := range features {
		if f.ID == id {
			return f, true
		}
	}
	return feature{}, false
}

func splitIDs(s string) []string {
	var out []string
	for _, part := range strings.Split(s, ",") {
		k := strings.TrimSpace(strings.ToLower(part))
		if k != "" {
			out = append(out, k)
		}
	}
	return out
}

func (p pkg) cleanMacJunk() int {
	n := 0
	for _, j := range p.macJunk() {
		if os.Remove(j) == nil {
			n++
		}
	}
	return n
}

func (p pkg) setFeatureStates(want map[string]string) ([]string, error) {
	var logs []string
	for _, f := range features {
		w, ok := want[f.ID]
		if !ok {
			continue
		}
		for _, d := range f.Dirs {
			loc, err := p.location(d)
			if err != nil {
				return nil, err
			}
			if loc == "" && w != "skip" {
				return nil, fmt.Errorf("U 盘里找不到「%s」文件夹（%s），请重新复制完整的改装包", f.Name, d)
			}
		}
	}
	for _, f := range features {
		w, ok := want[f.ID]
		if !ok {
			continue
		}
		for _, d := range f.Dirs {
			loc, _ := p.location(d)
			if loc == "" {
				continue
			}
			if w == "skip" && loc == "mods" {
				if err := os.MkdirAll(p.path(parkDir), 0o755); err != nil {
					return logs, err
				}
				if err := os.Rename(p.path("Mods", d), p.path(parkDir, d)); err != nil {
					return logs, fmt.Errorf("移动 %s 失败：%v", d, err)
				}
				logs = append(logs, fmt.Sprintf("%s：移到「%s」（本次不刷）", d, parkDir))
			} else if w != "skip" && loc == "park" {
				if err := os.MkdirAll(p.path("Mods"), 0o755); err != nil {
					return logs, err
				}
				if err := os.Rename(p.path(parkDir, d), p.path("Mods", d)); err != nil {
					return logs, fmt.Errorf("移动 %s 失败：%v", d, err)
				}
				logs = append(logs, fmt.Sprintf("%s：移入 Mods", d))
			}
			u := filepath.Join(p.modPath(d), "uninstall.txt")
			if w == "uninstall" {
				if !isFile(u) {
					if err := writeFileSync(u, nil, 0o644); err != nil {
						return logs, err
					}
				}
				logs = append(logs, fmt.Sprintf("%s：卸载（已放 uninstall.txt）", d))
			} else {
				if isFile(u) {
					if err := os.Remove(u); err != nil {
						return logs, err
					}
					logs = append(logs, fmt.Sprintf("%s：删掉 uninstall.txt", d))
				}
				if w == "install" {
					logs = append(logs, fmt.Sprintf("%s：安装", d))
				}
			}
		}
	}
	_ = os.Remove(p.path(parkDir))
	return logs, nil
}

func (p pkg) verify() verifyReport {
	rep := p.verifyContents()
	if rep.UsbMode == "pending" {
		rep.Errors = append(rep.Errors, "待配置，请先保存有效模块再插车")
		rep.OK = false
	}
	return rep
}

func (p pkg) verifyContents() verifyReport {
	dash, _ := p.readDash()
	rep := verifyReport{
		OK:                true,
		Root:              p.Root,
		UsbMode:           p.usbMode(),
		Vol:               volumeInfo(p.Root),
		States:            map[string]string{},
		V23:               p.readV23(),
		AutoSSOff:         dash.AutoSSOff,
		Turn360On:         dash.Turn360On,
		Radar360On:        dash.Radar360On,
		DashOverlay:       dash.DashOverlay,
		DashOverlayNative: dash.DashOverlayNative,
		OffroadAuto:       dash.OffroadAuto,
		MacJunk:           len(p.macJunk()),
	}

	if err := p.checkPlan(nil); err != nil {
		rep.Errors = append(rep.Errors, err.Error())
	}
	activeCount := 0
	for _, f := range features {
		st, err := p.featureState(f)
		if err != nil {
			rep.Errors = append(rep.Errors, err.Error())
			rep.States[f.ID] = "error"
			continue
		}
		rep.States[f.ID] = st
		if st == "mixed" {
			rep.Errors = append(rep.Errors, fmt.Sprintf("「%s」子模块状态不一致（部分在 Mods、部分在 %s），请重新统一设置", f.Name, parkDir))
		}
		if st == "install" || st == "uninstall" {
			activeCount++
		}
	}

	if activeCount == 0 {
		rep.Errors = append(rep.Errors, "Mods/ 中没有任何待刷模块（全部在「未选模块」中），插车会空刷")
	}

	// v23 皮肤完整性检查
	if dir := p.v23Dir(); dir != "" {
		themePath := filepath.Join(dir, "themes_user", "my_theme.js")
		if isFile(themePath) {
			b, err := os.ReadFile(themePath)
			if err != nil {
				rep.Errors = append(rep.Errors, fmt.Sprintf("读取自定义皮肤失败：%v", err))
			} else if len(b) == 0 {
				rep.Errors = append(rep.Errors, "自定义皮肤 themes_user/my_theme.js 为空文件（0 字节，可能是上次未安全弹出写残），请重新写入")
			} else if err := validateV23(v23ApplyReq{Enabled: true, ThemeAction: "set", ThemeCode: string(b)}); err != nil {
				// 体检问题只提醒：车机会自己退回默认仪表，不该挡住其他设置和弹出 U 盘。
				var is *skinIssue
				if errors.As(err, &is) {
					rep.Warnings = append(rep.Warnings, skinWarning(err))
				} else {
					rep.Errors = append(rep.Errors, "自定义皮肤校验未通过："+err.Error())
				}
			}
			if isFile(filepath.Join(dir, "v23_off")) && !isFile(filepath.Join(dir, "v23_mode")) {
				rep.Warnings = append(rep.Warnings, "U 盘存在自定义皮肤 my_theme.js，但 v23 已被显式关闭（v23_off），上车将运行 v22.1 经典通道")
			}
		}
		if rep.States["cluster"] == "install" && isFile(themePath) && !isFile(filepath.Join(dir, "v23_mode")) && !isFile(filepath.Join(dir, "v23_off")) {
			rep.Warnings = append(rep.Warnings, "缺少显式 v23_mode 标志文件（新版 install.sh 会自动兜底开启，仍建议用 --v23 on 补齐）")
		}
		if isFile(filepath.Join(dir, "v23_idle")) && isFile(filepath.Join(dir, "v23_off")) && !isFile(filepath.Join(dir, "v23_mode")) {
			rep.Warnings = append(rep.Warnings, "U 盘已开启待机皮肤（v23_idle），但 v23 皮肤引擎被显式关闭（v23_off），上车待机皮肤不会激活")
		}
		if rep.V23.Enabled && rep.V23.Idle && rep.DashOverlay {
			rep.Warnings = append(rep.Warnings, "U 盘同时开启了待机皮肤（v23_idle）与原车地图透明信息框（dash_overlay）：未连 CarPlay 时待机皮肤优先，关闭待机皮肤后透明信息框自动生效")
		}
	}

	// Wi-Fi 模块完整性检查（v24.2+ 零干扰无线控制台默认不写 wpa.conf，仅强制校验 web.pin；仅当启用 auto_bcm2 时才需 wpa.conf）
	if rep.States["wifi"] == "install" {
		wdir := p.wifiUpdateDir()
		if pin, e := os.ReadFile(filepath.Join(wdir, "web.pin")); e != nil || validateWifi(wifiReq{Pin: string(pin)}) != nil {
			rep.Errors = append(rep.Errors, "已选装「手机无线控制台（VW_WiFi_Dev）」，但缺少或未正确设置 web.pin 网页管理口令，请运行「改装设置」保存口令")
		}
		if isFile(filepath.Join(wdir, "auto_bcm2")) && !isFile(filepath.Join(wdir, "wpa.conf")) {
			rep.Errors = append(rep.Errors, "已开启「开机自动连手机热点（auto_bcm2）」，但缺少 wpa.conf 热点配置，请至少填写 1 个手机热点或关闭 auto_bcm2")
		}
	}

	if rep.MacJunk > 0 {
		rep.Warnings = append(rep.Warnings, fmt.Sprintf("发现 %d 个 Mac 隐藏文件（._* / .DS_Store），可能干扰车机升级程序，请加 --clean 清理", rep.MacJunk))
	}
	if rep.Vol.FS != "" && !rep.Vol.FAT {
		rep.Warnings = append(rep.Warnings, fmt.Sprintf("当前分区格式为 %s，车机仅识别 FAT32 U 盘", rep.Vol.FS))
	}
	if rep.Vol.Mount != "" && !rep.Vol.IsRoot {
		rep.Warnings = append(rep.Warnings, fmt.Sprintf("当前目录（%s）不是磁盘根目录（%s）；插车前请确保 Data/Meta/Mods 在 U 盘第一层", p.Root, rep.Vol.Mount))
	}

	rep.OK = len(rep.Errors) == 0
	return rep
}

func printCLIUsage(w io.Writer) {
	fmt.Fprintf(w, `途锐 MH2p 改装设置 %s — 无界面命令行模式（供 AI 助手与脚本自动化部署）

常用命令：
  1) 一键校验并部署自定义 v23 皮肤 + 清理垃圾 + 自检 + 安全弹出：
     --deploy-theme <my_theme.js 路径> --verify --eject

  2) 按预设或指定模块选装并自检：
     --preset driver --verify --eject
     --install fullscreen,carplay,hud,cluster,wifi --verify

  3) 仅自检 U 盘（含清理 Mac 隐藏文件）：
     --clean --verify

全部参数：
  --root <目录>          指定改装包 / U 盘根目录（默认使用程序所在目录）
  --preset <值>          快捷选装预设：base（基础四件套）| driver / full（驾驶推荐全套，含 8080 控制台，不含 HomeKit）| max / ultra（满血全功能：推荐全套 + Siri/家庭控车 + Ultra 双主题大字皮肤）| none（全部不处理）
  --install <ID列表>     逗号分隔功能 ID 设为安装并自动补齐前置依赖
  --uninstall <ID列表>   逗号分隔功能 ID 设为卸载
  --skip <ID列表>        逗号分隔功能 ID 设为不处理
  --auto-ss-off <on|off> 每次点火自动关闭自动启停（含短时熄火再启动，等红灯启停不误触，无启停车型自动跳过，默认关闭）
  --turn-360 <on|off>    低速转向联动原厂 360 全景（低速打转向灯自动开 360，交由原厂超速/手动自退，无 360 自动跳过，默认关闭）
  --radar-360 <on|off>   雷达近距联动原厂 360 全景（低速前进挡遇前/前侧雷达报警发声自动开 360，交由原厂自退，无 360 自动跳过，默认关闭）
  --dash-overlay <on|off> 未连 CarPlay 时在原车仪表地图上透明叠加左右 52 项信息框（10fps 对齐原厂，默认关闭）
  --offroad-auto <on|off> 旋钮切越野/雪地/沙地/砾石模式自动展开大字极简全屏越野仪表（默认开启）
  --vinyl-skin <on|off>  选装公开版黑胶音乐皮肤（默认关闭保持经典全屏导航+原版左右框；开启自动装入 vinyl_music_theme.js 并启用 v23_mode，注意：CarPlay 歌词存在约 0.5 秒延迟）
  --ultra-skin <on|off>  选装 Ultra 双主题大字皮肤（≥24px 高对比度大字：全屏地图 + 苹果大封面黑胶音乐，默认关闭；开启自动装入 ultra_dual_theme.js 并启用 v23_mode）
  --deploy-theme <路径>  校验并写入自定义 themes_user/my_theme.js，自动启用 hud+cluster+v23_mode（保留现有 dash.conf）
  --allow-skin-warnings  车主看过体检警告仍要安装时，与 --deploy-theme 一起用（跑不起来的皮肤仍会拦下）
  --v23 <on|off>         显式开启或关闭 v23 自定义皮肤引擎
  --v23-idle <on|off>    开启或关闭无地图流 / 断联待机皮肤（未连 CarPlay 或连单屏盒子时显示待机皮肤；on 会联动启用 v23_mode）
  --clear-theme          清除 U 盘自定义皮肤 themes_user/my_theme.js
  --clean                清理 Mac 隐藏文件（._* / .DS_Store）并强制刷盘
  --verify / --status    自检 U 盘目录、模块依赖、v23 皮肤合法性与垃圾文件（异常返回退出码 1）
  --eject                强制刷盘后向系统发送安全弹出 U 盘指令（仅对可移动 U 盘生效）
  --json                 以 JSON 格式输出结果

可用功能 ID：
  fullscreen, carplay, aa, carlife, hud, cluster, voice, siri, wifi5gfix, nobtauth, nosimpopup, wifi
`, version)
}

func runCLI(args []string) int {
	fs := flag.NewFlagSet("touareg-configurator", flag.ContinueOnError)
	fs.SetOutput(os.Stderr)
	var (
		rootFlag              string
		presetFlag            string
		installFlag           string
		uninstallFlag         string
		skipFlag              string
		okModeFlag            string
		autoSSFlag            string
		turn360Flag           string
		radar360Flag          string
		udThemeFlag           string
		dashOverlayFlag       string
		dashOverlayNativeFlag string
		offroadAutoFlag       string
		vinylSkinFlag         string
		ultraSkinFlag         string
		deployTheme           string
		allowSkinWarnings     bool
		v23Flag               string
		v23IdleFlag           string
		clearTheme            bool
		cleanFlag             bool
		verifyFlag            bool
		statusFlag            bool
		ejectFlag             bool
		jsonFlag              bool
		helpFlag              bool
	)
	fs.StringVar(&rootFlag, "root", "", "改装包 / U 盘根目录")
	fs.StringVar(&presetFlag, "preset", "", "快捷预设：base | driver | full | max | ultra | none")
	fs.StringVar(&installFlag, "install", "", "要安装的功能 ID（逗号分隔）")
	fs.StringVar(&uninstallFlag, "uninstall", "", "要卸载的功能 ID（逗号分隔）")
	fs.StringVar(&skipFlag, "skip", "", "设为不处理的功能 ID（逗号分隔）")
	fs.StringVar(&okModeFlag, "ok-mode", "", "方向盘 OK 键手势模式：smart | focus")
	fs.StringVar(&autoSSFlag, "auto-ss-off", "", "开机自动关闭自动启停：on | off")
	fs.StringVar(&turn360Flag, "turn-360", "", "低速转向联动原厂 360 全景：on | off")
	fs.StringVar(&radar360Flag, "radar-360", "", "雷达近距联动原厂 360 全景：on | off")
	fs.StringVar(&udThemeFlag, "ud-theme", "", "方向盘上下键直接切换自定义皮肤：on | off")
	fs.StringVar(&dashOverlayFlag, "dash-overlay", "", "未连 CarPlay 时原车地图透明叠加左右信息框：on | off")
	fs.StringVar(&dashOverlayNativeFlag, "dash-overlay-native", "", "连 CarPlay 双击切原车地图也叠加信息框（约 1.5～2 秒切换延迟）：on | off")
	fs.StringVar(&offroadAutoFlag, "offroad-auto", "", "越野模式自动展开全屏越野仪表：on | off")
	fs.StringVar(&vinylSkinFlag, "vinyl-skin", "", "选装公开版黑胶音乐皮肤（约 0.5 秒歌词延迟）：on | off")
	fs.StringVar(&ultraSkinFlag, "ultra-skin", "", "选装 Ultra 双主题大字皮肤（≥24px 高对比度大字）：on | off")
	fs.StringVar(&deployTheme, "deploy-theme", "", "校验并部署自定义 v23 皮肤 .js")
	fs.BoolVar(&allowSkinWarnings, "allow-skin-warnings", false, "车主确认后，带着体检警告安装皮肤")
	fs.StringVar(&v23Flag, "v23", "", "开启或关闭 v23：on | off")
	fs.StringVar(&v23IdleFlag, "v23-idle", "", "开启或关闭无地图流待机皮肤（v23_idle）：on | off")
	fs.BoolVar(&clearTheme, "clear-theme", false, "清除 U 盘自定义皮肤")
	fs.BoolVar(&cleanFlag, "clean", false, "清理 Mac 隐藏文件并刷盘")
	fs.BoolVar(&verifyFlag, "verify", false, "自检 U 盘是否可安全刷机")
	fs.BoolVar(&statusFlag, "status", false, "同 --verify")
	fs.BoolVar(&ejectFlag, "eject", false, "刷盘并安全弹出 U 盘")
	fs.BoolVar(&jsonFlag, "json", false, "以 JSON 格式输出")
	fs.BoolVar(&helpFlag, "help", false, "显示帮助")
	fs.BoolVar(&helpFlag, "h", false, "显示帮助")

	if err := fs.Parse(args); err != nil {
		return 2
	}
	if helpFlag {
		printCLIUsage(os.Stdout)
		return 0
	}

	var root string
	var err error
	if rootFlag != "" {
		root, err = filepath.Abs(rootFlag)
	} else if fs.NArg() > 0 && isDir(fs.Arg(0)) {
		root, err = filepath.Abs(fs.Arg(0))
	} else {
		root, err = exeRoot()
	}
	if err == nil {
		err = checkRoot(root)
	}
	if err != nil {
		emitCLIError(jsonFlag, err.Error())
		return 1
	}

	p := pkg{Root: root}
	var logs []string
	mutated := false

	// 1. 先预读并校验待部署皮肤与开关参数（校验不通过时不改 U 盘任何文件）
	parseOnOff := func(flagName, raw string) (bool, bool, error) {
		if raw == "" {
			return false, false, nil
		}
		switch strings.ToLower(strings.TrimSpace(raw)) {
		case "on", "1", "true":
			return true, true, nil
		case "off", "0", "false":
			return false, true, nil
		default:
			return false, false, fmt.Errorf("无效的 %s 值（仅支持 on / off）：%s", flagName, raw)
		}
	}
	autoSSVal, hasAutoSS, perr := parseOnOff("--auto-ss-off", autoSSFlag)
	if perr != nil {
		emitCLIError(jsonFlag, perr.Error())
		return 1
	}
	turn360Val, hasTurn360, perr := parseOnOff("--turn-360", turn360Flag)
	if perr != nil {
		emitCLIError(jsonFlag, perr.Error())
		return 1
	}
	radar360Val, hasRadar360, perr := parseOnOff("--radar-360", radar360Flag)
	if perr != nil {
		emitCLIError(jsonFlag, perr.Error())
		return 1
	}
	udThemeVal, hasUdTheme, perr := parseOnOff("--ud-theme", udThemeFlag)
	if perr != nil {
		emitCLIError(jsonFlag, perr.Error())
		return 1
	}
	dashOverlayVal, hasDashOverlay, perr := parseOnOff("--dash-overlay", dashOverlayFlag)
	if perr != nil {
		emitCLIError(jsonFlag, perr.Error())
		return 1
	}
	dashOverlayNativeVal, hasDashOverlayNative, perr := parseOnOff("--dash-overlay-native", dashOverlayNativeFlag)
	if perr != nil {
		emitCLIError(jsonFlag, perr.Error())
		return 1
	}
	if hasDashOverlayNative && dashOverlayNativeVal && hasDashOverlay && !dashOverlayVal {
		emitCLIError(jsonFlag, "--dash-overlay off 与 --dash-overlay-native on 不能同时指定（连 CarPlay 切原车叠框依赖透明叠加信息框）")
		return 1
	}
	offroadAutoVal, hasOffroadAuto, perr := parseOnOff("--offroad-auto", offroadAutoFlag)
	if perr != nil {
		emitCLIError(jsonFlag, perr.Error())
		return 1
	}
	vinylVal, hasVinyl, perr := parseOnOff("--vinyl-skin", vinylSkinFlag)
	if perr != nil {
		emitCLIError(jsonFlag, perr.Error())
		return 1
	}
	ultraVal, hasUltra, perr := parseOnOff("--ultra-skin", ultraSkinFlag)
	if perr != nil {
		emitCLIError(jsonFlag, perr.Error())
		return 1
	}
	v23IdleVal, hasV23Idle, perr := parseOnOff("--v23-idle", v23IdleFlag)
	if perr != nil {
		emitCLIError(jsonFlag, perr.Error())
		return 1
	}
	if hasV23Idle && v23IdleVal {
		switch strings.ToLower(strings.TrimSpace(v23Flag)) {
		case "off", "0", "false":
			emitCLIError(jsonFlag, "--v23 off 与 --v23-idle on 不能同时指定（待机皮肤需依赖 v23 皮肤引擎）")
			return 1
		}
	}
	if hasVinyl && vinylVal && hasUltra && ultraVal {
		emitCLIError(jsonFlag, "--vinyl-skin on 与 --ultra-skin on 不能同时指定，请二选一")
		return 1
	}
	if ((hasVinyl && vinylVal) || (hasUltra && ultraVal)) && deployTheme != "" {
		emitCLIError(jsonFlag, "--vinyl-skin / --ultra-skin on 与 --deploy-theme 不能同时指定，请二选一")
		return 1
	}
	var themeCode string
	if deployTheme != "" {
		b, rerr := os.ReadFile(deployTheme)
		if rerr != nil {
			emitCLIError(jsonFlag, fmt.Sprintf("读取皮肤文件失败（%s）：%v", deployTheme, rerr))
			return 1
		}
		themeCode = string(b)
		if verr := validateV23(v23ApplyReq{Enabled: true, ThemeAction: "set", ThemeCode: themeCode, AcceptSkinWarnings: allowSkinWarnings}); verr != nil {
			msg := "皮肤校验失败：" + verr.Error()
			var is *skinIssue
			if errors.As(verr, &is) && !is.Hard {
				msg += "\n\n如果车主看过以上问题仍要安装，加上 --allow-skin-warnings 重新运行。请先问车主，不要替车主决定。"
			}
			emitCLIError(jsonFlag, msg)
			return 1
		}
	}

	// 2. 处理模块选装状态变更
	want := map[string]string{}
	presetMax := false
	if presetFlag != "" {
		switch strings.ToLower(strings.TrimSpace(presetFlag)) {
		case "base":
			for _, f := range features {
				want[f.ID] = "skip"
			}
			for _, id := range []string{"fullscreen", "carplay", "hud", "cluster"} {
				want[id] = "install"
			}
		case "full", "driver":
			for _, f := range features {
				want[f.ID] = "skip"
			}
			for _, id := range []string{"fullscreen", "carplay", "hud", "cluster", "wifi"} {
				want[id] = "install"
			}
		case "max", "ultra":
			for _, f := range features {
				want[f.ID] = "skip"
			}
			for _, id := range []string{"fullscreen", "carplay", "hud", "cluster", "wifi", "voice"} {
				want[id] = "install"
			}
			presetMax = true
		case "none":
			for _, f := range features {
				want[f.ID] = "skip"
			}
		default:
			emitCLIError(jsonFlag, "无效的 --preset 值（仅支持 base / driver / full / max / ultra / none）："+presetFlag)
			return 1
		}
	}
	if presetMax && !hasUltra && !hasVinyl && deployTheme == "" && !clearTheme && v23Flag == "" {
		hasUltra = true
		ultraVal = true
	}

	explicit := map[string]string{}
	applyIDs := func(raw, state string) error {
		for _, id := range splitIDs(raw) {
			if id == "mapswitch" {
				logs = append(logs, "提示：mapswitch（VW_HUD_4_OkMapSwitch）已于 v24.3.3 合并进仪表内置方向盘 OK 键智能切换，已自动忽略（如需禁用 OK 切原车请用 --ok-mode focus）")
				continue
			}
			if _, ok := featureByID(id); !ok {
				return fmt.Errorf("未知功能 ID：%s", id)
			}
			if prev, ok := explicit[id]; ok && prev != state {
				return fmt.Errorf("功能 %s 同时指定了不同操作，请只选一种", id)
			}
			explicit[id] = state
			want[id] = state
		}
		return nil
	}
	if err := applyIDs(installFlag, "install"); err != nil {
		emitCLIError(jsonFlag, err.Error())
		return 1
	}
	if err := applyIDs(uninstallFlag, "uninstall"); err != nil {
		emitCLIError(jsonFlag, err.Error())
		return 1
	}
	if err := applyIDs(skipFlag, "skip"); err != nil {
		emitCLIError(jsonFlag, err.Error())
		return 1
	}

	themeInstall := deployTheme != "" || vinylVal || ultraVal
	v23on, hasV23, e := parseOnOff("--v23", v23Flag)
	if e != nil {
		emitCLIError(jsonFlag, e.Error())
		return 1
	}
	if themeInstall && (clearTheme || hasV23 && !v23on) {
		emitCLIError(jsonFlag, "选装皮肤不能同时清空或关闭皮肤")
		return 1
	}
	if themeInstall {
		want["cluster"] = "install"
	}
	if want["cluster"] == "install" || want["siri"] == "install" {
		if want["hud"] != "install" {
			logs = append(logs, "自动补齐前置依赖：hud（导航上 HUD）")
		}
		want["hud"] = "install"
	}
	for id, requested := range explicit {
		if want[id] != requested {
			emitCLIError(jsonFlag, "所选功能与 "+id+" 的显式操作冲突，请检查前置依赖")
			return 1
		}
	}
	editing := len(want) > 0 || hasV23 || hasV23Idle || clearTheme || hasVinyl || hasUltra || okModeFlag != "" || hasUdTheme || hasAutoSS || hasTurn360 || hasRadar360 || hasDashOverlay || hasDashOverlayNative || hasOffroadAuto
	if editing {
		if err := p.beginUpdate(want); err != nil {
			emitCLIError(jsonFlag, err.Error())
			return 1
		}
	}
	if len(want) > 0 {
		mlogs, merr := p.setFeatureStates(want)
		if merr != nil {
			emitCLIError(jsonFlag, merr.Error())
			return 1
		}
		logs = append(logs, mlogs...)
		// 若选装了 wifi（含 --preset driver / full）但 U 盘尚无 web.pin，自动初始化零干扰 CarPlay 直连配置（免填热点）
		if want["wifi"] == "install" {
			if loc, _ := p.location("VW_WiFi_Dev"); loc != "" {
				wdir := p.wifiUpdateDir()
				if _, e := os.Lstat(filepath.Join(wdir, "web.pin")); os.IsNotExist(e) {
					wlogs, _, werr := p.writeWifi(wifiReq{Pin: randomPin6()})
					if werr != nil {
						emitCLIError(jsonFlag, "初始化无线控制台默认口令失败："+werr.Error())
						return 1
					}
					logs = append(logs, wlogs...)
				}
			}
		}
		mutated = true
	}

	// 2.5. 已退役的旧方向盘开关（--ok-mode / --ud-theme）：优雅兼容忽略并清理残留文件
	if okModeFlag != "" {
		if loc, _ := p.location("VW_HUD_3_CarPlayCluster"); loc != "" {
			_ = os.Remove(p.switchOffPath())
			_ = os.Remove(p.switchOnPath())
		}
		logs = append(logs, "提示：--ok-mode 已退役（现已统一为唯一默认：方向盘上下键 ▲/▼ 直接切皮肤，双击 OK 键 0 延迟切原车地图），已自动清理旧标记")
		mutated = true
	}

	// 2.6. 原车便利增强开关（--auto-ss-off / --turn-360，显式写 on/off 标志文件）
	if hasAutoSS {
		if loc, _ := p.location("VW_HUD_3_CarPlayCluster"); loc == "" {
			emitCLIError(jsonFlag, "U 盘里找不到 VW_HUD_3_CarPlayCluster 文件夹，无法设置 --auto-ss-off")
			return 1
		}
		if autoSSVal {
			_ = os.Remove(p.autoSSOnPath())
			if err := writeFileSync(p.autoSSOffPath(), []byte("1\n"), 0o644); err != nil {
				emitCLIError(jsonFlag, "写入 auto_ss_off 失败："+err.Error())
				return 1
			}
			logs = append(logs, "开机自动关闭自动启停（auto_ss_off）：开启（冷启静默关闭一次，无启停车型自动跳过）")
		} else {
			_ = os.Remove(p.autoSSOffPath())
			if err := writeFileSync(p.autoSSOnPath(), []byte("1\n"), 0o644); err != nil {
				emitCLIError(jsonFlag, "写入 auto_ss_on 失败："+err.Error())
				return 1
			}
			logs = append(logs, "开机自动关闭自动启停（auto_ss_off）：关闭（保持原车默认）")
		}
		mutated = true
	}
	if hasTurn360 {
		if loc, _ := p.location("VW_HUD_3_CarPlayCluster"); loc == "" {
			emitCLIError(jsonFlag, "U 盘里找不到 VW_HUD_3_CarPlayCluster 文件夹，无法设置 --turn-360")
			return 1
		}
		if turn360Val {
			_ = os.Remove(p.turn360OffPath())
			if err := writeFileSync(p.turn360OnPath(), []byte("1\n"), 0o644); err != nil {
				emitCLIError(jsonFlag, "写入 turn_360_on 失败："+err.Error())
				return 1
			}
			logs = append(logs, "低速转向联动原厂 360 全景（turn_360_on）：开启（低速打转向灯自动开 360，交由原厂超速/手动自退，无 360 自动跳过）")
		} else {
			_ = os.Remove(p.turn360OnPath())
			if err := writeFileSync(p.turn360OffPath(), []byte("1\n"), 0o644); err != nil {
				emitCLIError(jsonFlag, "写入 turn_360_off 失败："+err.Error())
				return 1
			}
			logs = append(logs, "低速转向联动原厂 360 全景（turn_360_on）：关闭（保持原车默认）")
		}
		mutated = true
	}
	if hasRadar360 {
		if loc, _ := p.location("VW_HUD_3_CarPlayCluster"); loc == "" {
			emitCLIError(jsonFlag, "U 盘里找不到 VW_HUD_3_CarPlayCluster 文件夹，无法设置 --radar-360")
			return 1
		}
		if radar360Val {
			_ = os.Remove(p.radar360OffPath())
			if err := writeFileSync(p.radar360OnPath(), []byte("1\n"), 0o644); err != nil {
				emitCLIError(jsonFlag, "写入 radar_360_on 失败："+err.Error())
				return 1
			}
			logs = append(logs, "雷达近距联动原厂 360 全景（radar_360_on）：开启（低速前进挡遇前/前侧雷达报警发声自动开 360，交由原厂自退，无 360 自动跳过）")
		} else {
			_ = os.Remove(p.radar360OnPath())
			if err := writeFileSync(p.radar360OffPath(), []byte("1\n"), 0o644); err != nil {
				emitCLIError(jsonFlag, "写入 radar_360_off 失败："+err.Error())
				return 1
			}
			logs = append(logs, "雷达近距联动原厂 360 全景（radar_360_on）：关闭（保持原车默认）")
		}
		mutated = true
	}
	if hasUdTheme {
		_ = udThemeVal
		if loc, _ := p.location("VW_HUD_3_CarPlayCluster"); loc != "" {
			_ = os.Remove(p.udThemePath())
			_ = os.Remove(p.udThemeOffPath())
		}
		logs = append(logs, "提示：--ud-theme 已退役（方向盘上下键 ▲/▼ 现已永久默认直接切皮肤，无需再配置），已自动清理旧标记")
		mutated = true
	}
	if hasDashOverlay {
		if loc, _ := p.location("VW_HUD_3_CarPlayCluster"); loc == "" {
			emitCLIError(jsonFlag, "U 盘里找不到 VW_HUD_3_CarPlayCluster 文件夹，无法设置 --dash-overlay")
			return 1
		}
		if dashOverlayVal {
			_ = os.Remove(p.dashOverlayOffPath())
			if err := writeFileSync(p.dashOverlayPath(), []byte("1\n"), 0o644); err != nil {
				emitCLIError(jsonFlag, "写入 dash_overlay 失败："+err.Error())
				return 1
			}
			logs = append(logs, "原车地图透明叠加信息框（dash_overlay）：开启（未连 CarPlay 时在原车仪表地图上透明浮显左右 52 项真车数据框）")
		} else {
			_ = os.Remove(p.dashOverlayPath())
			if err := writeFileSync(p.dashOverlayOffPath(), []byte("1\n"), 0o644); err != nil {
				emitCLIError(jsonFlag, "写入 dash_overlay_off 失败："+err.Error())
				return 1
			}
			_ = os.Remove(p.dashOverlayNativePath())
			_ = writeFileSync(p.dashOverlayNativeOffPath(), []byte("1\n"), 0o644)
			logs = append(logs, "原车地图透明叠加信息框（dash_overlay）：关闭（未连 CarPlay 时保持纯原车地图，同步关闭连 CarPlay 切原车叠框）")
		}
		mutated = true
	}
	if hasDashOverlayNative {
		if loc, _ := p.location("VW_HUD_3_CarPlayCluster"); loc == "" {
			emitCLIError(jsonFlag, "U 盘里找不到 VW_HUD_3_CarPlayCluster 文件夹，无法设置 --dash-overlay-native")
			return 1
		}
		if dashOverlayNativeVal {
			_ = os.Remove(p.dashOverlayOffPath())
			_ = os.Remove(p.dashOverlayNativeOffPath())
			if err := writeFileSync(p.dashOverlayPath(), []byte("1\n"), 0o644); err != nil {
				emitCLIError(jsonFlag, "联动写入 dash_overlay 失败："+err.Error())
				return 1
			}
			if err := writeFileSync(p.dashOverlayNativePath(), []byte("1\n"), 0o644); err != nil {
				emitCLIError(jsonFlag, "写入 dash_overlay_native 失败："+err.Error())
				return 1
			}
			logs = append(logs, "连 CarPlay 双击切原车地图叠框（dash_overlay_native）：开启（已联动开启透明信息框；双击切换会有约 1.5～2 秒延迟）")
		} else {
			_ = os.Remove(p.dashOverlayNativePath())
			if err := writeFileSync(p.dashOverlayNativeOffPath(), []byte("1\n"), 0o644); err != nil {
				emitCLIError(jsonFlag, "写入 dash_overlay_native_off 失败："+err.Error())
				return 1
			}
			logs = append(logs, "连 CarPlay 双击切原车地图叠框（dash_overlay_native）：关闭（保持 0.3 秒极速纯原车地图切换）")
		}
		mutated = true
	}
	if hasOffroadAuto {
		if loc, _ := p.location("VW_HUD_3_CarPlayCluster"); loc == "" {
			emitCLIError(jsonFlag, "U 盘里找不到 VW_HUD_3_CarPlayCluster 文件夹，无法设置 --offroad-auto")
			return 1
		}
		if offroadAutoVal {
			_ = os.Remove(p.offroadAutoOffPath())
			if err := writeFileSync(p.offroadAutoPath(), []byte("1\n"), 0o644); err != nil {
				emitCLIError(jsonFlag, "写入 offroad_auto 失败："+err.Error())
				return 1
			}
			logs = append(logs, "越野模式自动全屏越野仪表（offroad_auto）：开启（旋钮切越野/雪地/沙地/砾石模式自动展开全屏越野仪表）")
		} else {
			_ = os.Remove(p.offroadAutoPath())
			if err := writeFileSync(p.offroadAutoOffPath(), []byte("1\n"), 0o644); err != nil {
				emitCLIError(jsonFlag, "写入 offroad_auto_off 失败："+err.Error())
				return 1
			}
			logs = append(logs, "越野模式自动全屏越野仪表（offroad_auto）：关闭")
		}
		mutated = true
	}

	// 3. 处理 v23 开关、待机皮肤（v23_idle）、内置双主题皮肤选装与自定义皮肤写入
	if deployTheme != "" || v23Flag != "" || hasV23Idle || clearTheme || hasVinyl || hasUltra {
		curV23 := p.readV23()
		req := v23ApplyReq{
			Enabled:     curV23.Enabled,
			Idle:        curV23.Idle,
			ThemeAction: "keep",
		}
		if hasVinyl {
			if vinylVal {
				req.Enabled = true
				req.VinylSkin = true
				req.UltraSkin = false
				req.ThemeAction = "vinyl"
			} else if !(hasUltra && ultraVal) {
				req.Enabled = false
				req.Idle = false
				req.VinylSkin = false
				if curV23.VinylSkin || curV23.HasTheme {
					req.ThemeAction = "clear"
				}
			}
		}
		if hasUltra {
			if ultraVal {
				req.Enabled = true
				req.UltraSkin = true
				req.VinylSkin = false
				req.ThemeAction = "ultra"
			} else if !(hasVinyl && vinylVal) {
				req.Enabled = false
				req.Idle = false
				req.UltraSkin = false
				if curV23.UltraSkin || curV23.HasTheme {
					req.ThemeAction = "clear"
				}
			}
		}
		if deployTheme != "" {
			req.Enabled = true
			req.VinylSkin = false
			req.UltraSkin = false
			req.ThemeAction = "set"
			req.ThemeCode = themeCode
			req.AcceptSkinWarnings = allowSkinWarnings
		}
		if clearTheme {
			req.VinylSkin = false
			req.UltraSkin = false
			req.ThemeAction = "clear"
			req.ThemeCode = ""
		}
		if v23Flag != "" {
			switch strings.ToLower(strings.TrimSpace(v23Flag)) {
			case "on", "1", "true":
				req.Enabled = true
			case "off", "0", "false":
				req.Enabled = false
				req.Idle = false
			default:
				emitCLIError(jsonFlag, "无效的 --v23 值（仅支持 on / off）："+v23Flag)
				return 1
			}
		}
		if hasV23Idle {
			req.Idle = v23IdleVal
			if v23IdleVal {
				req.Enabled = true
			} else {
				req.IdleOff = true
			}
		}
		vlogs, verr := p.writeV23(req)
		if verr != nil {
			emitCLIError(jsonFlag, "写入 v23 配置失败："+verr.Error())
			return 1
		}
		logs = append(logs, vlogs...)
		mutated = true
	}

	// 4. 清理 Mac 隐藏文件 + 刷盘
	if mutated || cleanFlag {
		if n := p.cleanMacJunk(); n > 0 {
			logs = append(logs, fmt.Sprintf("清理了 %d 个 Mac 隐藏文件（._* / .DS_Store）", n))
		}
		syncFS()
		logs = append(logs, "已强制同步写入缓存到磁盘（sync）")
	}

	// 5. 自检（写操作后默认也附带自检，或显式 --verify / --status）
	if editing {
		if err := p.finishUpdate(); err != nil {
			emitCLIError(jsonFlag, err.Error())
			return 1
		}
	}
	rep := p.verify()
	rep.Logs = logs

	// 6. 仅在无阻塞错误时才执行安全弹出
	if ejectFlag {
		if !rep.OK {
			rep.Errors = append(rep.Errors, "存在上述阻塞错误，已取消自动弹出 U 盘，请修复后再弹出")
		} else {
			mnt, eerr := scheduleEject(p.Root)
			if eerr != nil {
				rep.Warnings = append(rep.Warnings, "未能自动弹出 U 盘："+eerr.Error()+"（请手动点安全弹出后再拔）")
			} else {
				rep.Ejected = mnt
				rep.Logs = append(rep.Logs, fmt.Sprintf("已发送安全弹出 U 盘指令（%s），请待系统图标消失后再拔出", mnt))
			}
		}
	}

	if jsonFlag {
		enc := json.NewEncoder(os.Stdout)
		enc.SetIndent("", "  ")
		_ = enc.Encode(rep)
	} else {
		printVerifyText(rep)
	}
	if !rep.OK {
		return 1
	}
	return 0
}

func emitCLIError(asJSON bool, msg string) {
	if asJSON {
		enc := json.NewEncoder(os.Stdout)
		enc.SetIndent("", "  ")
		_ = enc.Encode(verifyReport{OK: false, Errors: []string{msg}})
		return
	}
	fmt.Fprintln(os.Stderr, "错误：", msg)
}

func printVerifyText(rep verifyReport) {
	if len(rep.Logs) > 0 {
		fmt.Println("【已执行】")
		for _, l := range rep.Logs {
			fmt.Println("  ✓", l)
		}
	}
	fmt.Printf("【U 盘状态】%s（模式：%s", rep.Root, rep.UsbMode)
	if rep.Vol.FS != "" {
		fmt.Printf("，文件系统：%s", rep.Vol.FS)
	}
	fmt.Println("）")
	if len(rep.States) > 0 {
		var inst, uninst []string
		for _, f := range features {
			switch rep.States[f.ID] {
			case "install":
				inst = append(inst, f.ID)
			case "uninstall":
				uninst = append(uninst, f.ID)
			}
		}
		fmt.Printf("  待安装模块（Mods/）：%s\n", strings.Join(inst, ", "))
		if len(uninst) > 0 {
			fmt.Printf("  待卸载模块（Mods/）：%s\n", strings.Join(uninst, ", "))
		}
	}
	if rep.V23.UltraSkin {
		fmt.Printf("  Ultra 双主题大字皮肤（选装）：已启用（全元素 ≥24px 大字，约 0.5 秒歌词延迟，%.1f KB）\n", float64(rep.V23.ThemeSize)/1024.0)
	} else if rep.V23.VinylSkin {
		fmt.Printf("  黑胶音乐皮肤（选装）：已启用（公开版双主题，约 0.5 秒歌词延迟，%.1f KB）\n", float64(rep.V23.ThemeSize)/1024.0)
	} else if rep.V23.Enabled {
		if rep.V23.HasTheme {
			fmt.Printf("  v23 自定义皮肤引擎：已启用 · 自定义皮肤「%s」（%.1f KB）\n", rep.V23.ThemeName, float64(rep.V23.ThemeSize)/1024.0)
		} else {
			fmt.Println("  v23 自定义皮肤引擎：已启用 · 内置默认经典版")
		}
	} else {
		fmt.Println("  v23 自定义皮肤引擎：未启用（默认保持经典全屏导航 + 原版左右信息框）")
	}
	if rep.V23.Idle {
		fmt.Println("  无地图流待机皮肤（v23_idle）：已开启（未连 CarPlay 或连单屏盒子时自动切入待机皮肤）")
	}
	if rep.DashOverlay {
		fmt.Println("  原车地图透明叠加信息框（dash_overlay）：已开启（未连 CarPlay 时在原车地图上透明显示左右信息框）")
	}
	if rep.DashOverlayNative {
		fmt.Println("  连 CarPlay 双击切原车地图叠框（dash_overlay_native）：已开启（开启后双击切换会有约 1.5～2 秒延迟）")
	}
	if rep.OffroadAuto {
		fmt.Println("  越野模式全屏越野仪表（offroad_auto）：已开启（切越野/雪地/沙地/砾石模式自动展开全屏越野仪表）")
	} else {
		fmt.Println("  越野模式全屏越野仪表（offroad_auto）：已关闭")
	}
	if rep.AutoSSOff || rep.Turn360On || rep.Radar360On {
		fmt.Printf("  原车便利增强：开机自动关启停=%v · 低速转向360=%v · 雷达近距360=%v\n", rep.AutoSSOff, rep.Turn360On, rep.Radar360On)
	}
	if len(rep.Warnings) > 0 {
		fmt.Println("【提示】")
		for _, w := range rep.Warnings {
			fmt.Println("  !", w)
		}
	}
	if len(rep.Errors) > 0 {
		fmt.Println("【阻塞错误（未通过自检）】")
		for _, e := range rep.Errors {
			fmt.Println("  ✗", e)
		}
	} else {
		if rep.Vol.FAT && rep.Vol.IsRoot {
			fmt.Println("【结果】配置已通过自检，请安全弹出后再拔盘。")
		} else {
			fmt.Println("【结果】模块已通过自检。请确保文件位于 FAT32 U 盘根目录并再次自检。")
		}
	}
}
