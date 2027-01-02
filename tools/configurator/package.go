// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
// Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md

package main

// The USB package model: which mod folders exist, where they are (Mods/ = flashed, 未选模块/ = left out),
// whether they carry uninstall.txt, and the info-box settings in dash.conf.

import (
	"errors"
	"fmt"
	"io/fs"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
)

const parkDir = "未选模块" // folders moved here are ignored by the ModKit (it only runs Mods/*)

type feature struct {
	ID   string   `json:"id"`
	Name string   `json:"name"`
	Desc string   `json:"desc"`
	Dirs []string `json:"dirs"`
}

var features = []feature{
	{"fullscreen", "全屏 CarPlay", "去掉中控屏两侧黑边，铺满 15 寸大屏（改款前国行 MH2p 专用，不匹配自动跳过）", []string{"VW_FullScreenCarPlay"}},
	{"carplay", "无线 CarPlay", "解锁原车隐藏的无线 CarPlay，上车免插线自动连（LawPaul 模块）", []string{"AppleCarPlay"}},
	{"aa", "Android Auto", "解锁原车隐藏的安卓投屏，适合海外版或安卓机用户（LawPaul 模块）", []string{"AndroidAuto"}},
	{"carlife", "全屏百度 CarLife 增强", "有线 CarLife 15 寸满屏（1664×736@20fps）+ 防崩护盾 + 挡风 HUD 联动，与 CarPlay 独立共存", []string{"VW_FullScreenCarLife"}},
	{"hud", "导航上 HUD", "把苹果/高德/百度地图的转向箭头、距离、路名和车道投射到前风挡抬头显示", []string{"VW_HUD_1_RouteGuidance", "VW_HUD_2_ClusterNav"}},
	{"cluster", "仪表地图 + 大字运动信息框", "CarPlay 地图投进 12 寸全液晶仪表中央，两侧定制 52 项真车数据、导航卡、原车便利增强与可选双主题皮肤（内置方向盘 OK 键智能切换）", []string{"VW_HUD_3_CarPlayCluster"}},
	{"voice", "Siri / 家庭控车", "车机原生 Apple HomeKit 35 配件 + Siri 快捷指令控车与忘关窗/门提醒，独占 99 槽位，支持无线/有线 CarPlay 私有链路", []string{"VW_VoiceClimate"}},
	{"siri", "语音键短按直接唤 Siri（试验）", "连 CarPlay 时短按方向盘语音键直接唤 Siri（试验项，个别固件可能同时触发原车语音）", []string{"VW_HUD_5_SiriShortPress"}},
	{"wifi5gfix", "老固件升 P2878 无线 5GHz 修复", "仅老版本（如 P9832）升 P2878 后出现“有线正常、无线连不上”时勾选", []string{"VW_Wireless5GHzFix"}},
	{"nobtauth", "去除蓝牙「输入用户名」弹窗", "屏蔽蓝牙连接时反复弹出的认证输入框，不影响通话、听歌与 CarPlay", []string{"VW_NoBtAuthPopup"}},
	{"nosimpopup", "屏蔽「SIM 仅用于数据」弹窗", "屏蔽投屏时反复弹出的 SIM 数据提示框，不影响车机联网与 SOS", []string{"VW_NoSimPopup"}},
	{"wifi", "手机无线控制台（CarPlay 零干扰版）", "连无线 CarPlay 直接打开 10.174.189.1:8080 调表/换皮肤/无线升级（无需填热点；按需临时开 SSH）", []string{"VW_WiFi_Dev"}},
}

// info-box catalogue; keys and labels must match g_items[] in src/cl_render/dash.c (build.sh checks the keys)
type item struct {
	Key    string `json:"key"`
	Label  string `json:"label"`
	Unit   string `json:"unit"`
	Sample string `json:"sample"`
	Group  string `json:"group"`
	Note   string `json:"note,omitempty"`
}

var catalogue = []item{
	{"power", "功率", "kW", "187", "动力", "发动机当前输出功率"},
	{"torque", "扭矩", "Nm", "402", "动力", "发动机当前扭矩"},
	{"rpm", "转速", "rpm", "2350", "动力", "附带冰青→琥珀→红线斜切运动刻度条"},
	{"pedal", "油门", "%", "42", "动力", "油门踏板开度"},
	{"brake", "制动压力", "bar", "0.0", "动力", ""},
	{"g", "G 值", "g", "+0.22", "加速度", "合成加速度，加速带 +、刹车带 -"},
	{"glong", "纵向 G", "g", "+0.21", "加速度", "+ 加速 / - 刹车"},
	{"glat", "横向 G", "g", "+0.08", "加速度", "转弯横向加速度"},
	{"t100", "0–100", "s", "6.8", "性能", "百公里加速：从静止起步自动计时，过 100 km/h 锁定成绩"},
	{"pmax", "最大功率", "kW", "212", "性能", "车机开机以来的最大值"},
	{"tqmax", "最大扭矩", "Nm", "448", "性能", "车机开机以来的最大值"},
	{"gmax", "最大 G 值", "g", "0.62", "性能", "车机开机以来的最大合成加速度"},
	{"speed", "车速", "km/h", "86", "行驶", ""},
	{"steer", "转向角", "°", "-12", "行驶", "方向盘转角（居中双向刻度条）"},
	{"gear", "挡位", "", "D6", "行驶", "P/R/N/D1-8/S1-8/M1-8/E（基于 3.0TSI ZF 8HP65A 实车齿比标定；2.0TSI/eHybrid 可能有偏差）"},
	{"oil", "机油温度", "°C", "96", "温度", "低温冰蓝 / 适温青绿 / 高温红刻度条"},
	{"gearbox", "变速箱油温", "°C", "78", "温度", ""},
	{"coolant", "冷却液温度", "°C", "90", "温度", ""},
	{"outside", "车外温度", "°C", "21", "温度", ""},
	{"cons", "当前消耗", "L/100km", "11.4", "油耗", "停车时自动切换为 L/h"},
	{"fuel", "燃油存量", "L", "41", "油耗", "油箱剩余升数（中规燃油 90 L / 中规 eHybrid 76 L / 欧规标配 75 L）"},
	{"range", "续驶里程", "km", "412", "油耗", ""},
	{"trip", "本次油耗", "L/100km", "9.8", "自启动起", "熄火超过 2 小时后重新开始"},
	{"tripdist", "本次里程", "km", "37", "自启动起", ""},
	{"tripspeed", "本次均速", "km/h", "42", "自启动起", ""},
	{"triptime", "本次时长", "h", "0:53", "自启动起", ""},
	{"refuel", "加油后油耗", "L/100km", "10.6", "自上次加油起", "加油后自动清零"},
	{"refueldist", "加油后里程", "km", "286", "自上次加油起", ""},
	{"refuelspeed", "加油后均速", "km/h", "48", "自上次加油起", ""},
	{"refueltime", "加油后时长", "h", "5:58", "自上次加油起", ""},
	{"total", "累计油耗", "L/100km", "11.2", "累计", "超 19h59m/99h59m 或 1999.9/9999.9 km 自动清空，亦可手动清零"},
	{"totaldist", "累计里程", "km", "1933", "累计", ""},
	{"totalspeed", "累计均速", "km/h", "51", "累计", ""},
	{"totaltime", "累计时长", "h", "37:51", "累计", ""},
	{"tripkm", "Trip", "km", "546.3", "行驶", "仪表 Trip 里程（用总里程推算，需在 dash.conf 设 trip_base＝Trip 清零时的总里程）"},
	{"tires", "四轮胎压", "bar", "2.3·2.2", "胎压与越野", "单行浓缩显示前桥均值·后桥均值胎压"},
	{"tiremap", "四轮胎压图", "", "", "胎压与越野", "按轮位显示胎压（bar），单选或搭配 1 项大字辅助均保持完整大车身，支持上下排序；小于 260×272 时降级为单行四轮胎压"},
	{"tpfl", "左前胎压", "bar", "2.3", "胎压与越野", "原车 RDK 直接胎压监测传感器数据"},
	{"tpfr", "右前胎压", "bar", "2.3", "胎压与越野", ""},
	{"tprl", "左后胎压", "bar", "2.2", "胎压与越野", ""},
	{"tprr", "右后胎压", "bar", "2.2", "胎压与越野", ""},
	{"pitch", "俯仰角", "°", "+1.2", "胎压与越野", "车身前后俯仰坡度角（需空气悬架，无空悬如中规 eHybrid 无上报；上坡 + / 下坡 -）"},
	{"roll", "侧倾角", "°", "-0.5", "胎压与越野", "车身左右侧倾坡度角（需空气悬架，无空悬如中规 eHybrid 无上报）"},
	{"alt", "海拔", "m", "68", "胎压与越野", "原车 GNSS 海拔高度"},
	{"realspeed", "真实车速", "km/h", "83", "行驶", "无虚高真实车速（可与表显欢乐表对照）"},
	{"yaw", "横摆角速", "°/s", "+6.2", "加速度", "车身横摆角速度（居中双向刻度条）"},
	{"cabin", "车内温度", "°C", "24.5", "温度", "车内空调实测温度（区间状态条）"},
	{"wfl", "左前轮速", "km/h", "83.2", "胎压与越野", "左前轮独立轮速（雨雪/越野打滑监测）"},
	{"wfr", "右前轮速", "km/h", "83.4", "胎压与越野", "右前轮独立轮速"},
	{"wrl", "左后轮速", "km/h", "83.1", "胎压与越野", "左后轮独立轮速"},
	{"wrr", "右后轮速", "km/h", "83.3", "胎压与越野", "右后轮独立轮速"},
	{"cond", "底盘工况", "", "OK", "胎压与越野", "热告警(HOT!) / ESP / EDS / HDC / KickDown(KD) / 滑行(CST) / 制动(BRK)"},
	{"heading", "航向", "°", "284", "胎压与越野", "原车 GNSS 实时真航向角（0–359°），无空悬车型倾角自动优雅替补"},
}

const (
	maxRows        = 10
	maxTireMapRows = 2 // AGENTS.md:23 — 1 visual protagonist + at most 1 auxiliary readout
)

type dashConf struct {
	Show    bool     `json:"show"`
	Bars    bool     `json:"bars"`
	Smooth  bool     `json:"smooth"`
	Accent  string   `json:"accent"`
	Items   []string `json:"items"`
	X       int      `json:"x"`
	Right   int      `json:"right"`
	MaxH    int      `json:"max_h"`
	Y       int      `json:"y"`
	Alpha   int      `json:"alpha"`
	TankL   int      `json:"tank_l"`
	LatFlip int      `json:"lat_flip"`
	Unknown []string `json:"unknown,omitempty"` // names in items= that are not in the catalogue
	// v19: right box (keys r_show / r_items in dash.conf; position r_x / r_y / r_right stays as in the file)
	RShow  bool     `json:"r_show"`
	RItems []string `json:"r_items"`
	RX     int      `json:"r_x"`
	RRight int      `json:"r_right"`
	RMaxH  int      `json:"r_max_h"`
	// v19.2+: car icon on the CarPlay cluster map (read by cl_render / clusterd from dash.conf)
	CarUp    int `json:"car_up"`    // rows the map is always moved up (0-150; 0-90 lossless crop, 91-150 extra shift with soft bottom fade)
	AccUp    int `json:"acc_up"`    // extra rows while adaptive cruise control is on (0-90; car_up + acc_up <= 150)
	AmapTurn int `json:"amap_turn"` // AMap turn compensation: 0 off, 1 on, 2 auto, 3 from the picture (recommended)
	// v20+: large-font navigation card (nav_box: 0 off, 1 auto on nav, 2 always-on standby card; nav_side / nav_tz)
	NavBox  int    `json:"nav_box"`
	NavSide string `json:"nav_side"` // "right" (default) or "left"
	NavTz   int    `json:"nav_tz"`
	// v25.0+: 原车便利增强（默认关闭，落盘于 VW_HUD_3_CarPlayCluster/Update/ 显式 on/off 标志文件）
	AutoSSOff         bool `json:"auto_ss_off"`         // 每次点火自动关闭自动启停（auto_ss_off / auto_ss_on）
	Turn360On         bool `json:"turn_360_on"`         // 低速转向联动原厂 360 全景（turn_360_on / turn_360_off）
	Radar360On        bool `json:"radar_360_on"`        // 雷达近距联动原厂 360 全景（radar_360_on / radar_360_off）
	DashOverlay       bool `json:"dash_overlay"`        // 未连 CarPlay 时在原车地图上透明叠加左右信息框（dash_overlay / dash_overlay_off）
	DashOverlayNative bool `json:"dash_overlay_native"` // 连 CarPlay 双击 OK 切原车地图也叠加信息框（dash_overlay_native / dash_overlay_native_off，约 1.5~2s 切换延迟）
	KeysZoom          bool `json:"keys_zoom"`
	HideOffroad       bool `json:"hide_offroad"`
	LifeKeep          bool `json:"life_keep"`
	KeepCar           bool `json:"keep_car"`     // 车上已有信息框布局时不覆盖（dash_keep.conf 与 dash.conf 内容相同即生效）
	OffroadAuto       bool `json:"offroad_auto"` // 越野模式自动展开全屏越野仪表（offroad_auto / offroad_auto_off，默认开启）
}

func normAccent(s string) string {
	t := strings.TrimSpace(s)
	if strings.HasPrefix(t, "#") {
		t = t[1:]
	}
	if len(t) != 6 {
		return "#22d3ee"
	}
	for i := 0; i < 6; i++ {
		c := t[i]
		if !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) {
			return "#22d3ee"
		}
	}
	return "#" + strings.ToLower(t)
}

func defaultDash() dashConf {
	return dashConf{
		Show:        true,
		Bars:        true,
		Smooth:      true,
		Accent:      "#22d3ee",
		Items:       []string{"power", "torque", "g", "rpm", "oil", "gearbox"},
		X:           5,
		Right:       300,
		MaxH:        308,
		RX:          1620,
		RRight:      1915,
		RMaxH:       308,
		Y:           200,
		Alpha:       200,
		TankL:       90,
		RItems:      []string{},
		CarUp:       35,
		AccUp:       55,
		AmapTurn:    3,
		NavBox:      1,
		NavSide:     "right",
		NavTz:       8,
		OffroadAuto: true,
	}
}

type pkg struct{ Root string }

func (p pkg) path(parts ...string) string {
	return filepath.Join(append([]string{p.Root}, parts...)...)
}

func isDir(p string) bool  { st, err := os.Stat(p); return err == nil && st.IsDir() }
func isFile(p string) bool { st, err := os.Stat(p); return err == nil && !st.IsDir() }

// writeFileSync 写入后立刻 fsync 落盘，降低 FAT32 U 盘未安全弹出时截断/0 字节风险
func writeFileSync(path string, data []byte, perm os.FileMode) error {
	f, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_TRUNC, perm)
	if err != nil {
		return err
	}
	_, werr := f.Write(data)
	serr := f.Sync()
	cerr := f.Close()
	if werr != nil {
		return werr
	}
	if serr != nil {
		return serr
	}
	return cerr
}

// where a mod folder is now: "mods", "park" or "" (missing); error if it is in both places
func (p pkg) location(dir string) (string, error) {
	m, k := isDir(p.path("Mods", dir)), isDir(p.path(parkDir, dir))
	switch {
	case m && k:
		return "", fmt.Errorf("「%s」在 Mods 和 %s 里各有一份，请删掉其中一个", dir, parkDir)
	case m:
		return "mods", nil
	case k:
		return "park", nil
	}
	return "", nil
}

func (p pkg) modPath(dir string) string {
	if loc, _ := p.location(dir); loc == "park" {
		return p.path(parkDir, dir)
	}
	return p.path("Mods", dir)
}

// current state of a feature on the drive: install / uninstall / skip / missing / mixed
func (p pkg) featureState(f feature) (string, error) {
	st := ""
	for _, d := range f.Dirs {
		loc, err := p.location(d)
		if err != nil {
			return "", err
		}
		s := "missing"
		switch loc {
		case "mods":
			s = "install"
			if isFile(p.path("Mods", d, "uninstall.txt")) {
				s = "uninstall"
			}
		case "park":
			s = "skip"
		}
		if st == "" {
			st = s
		} else if st != s {
			st = "mixed"
		}
	}
	return st, nil
}

// ---- dash.conf ----

func normName(s string) string {
	return strings.Map(func(r rune) rune {
		if r == ' ' || r == '\t' || r == '|' || r == '　' {
			return -1
		}
		return r
	}, s)
}

func lookupItem(name string) (string, bool) {
	n := normName(name)
	for _, it := range catalogue {
		if n == it.Key || n == normName(it.Label) {
			return it.Key, true
		}
	}
	return "", false
}

func (p pkg) dashPath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "dash.conf")
}

func (p pkg) dashKeepPath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "dash_keep.conf")
}

func (p pkg) switchOffPath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "switch_off")
}

func (p pkg) switchOnPath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "switch_on")
}

func (p pkg) autoSSOffPath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "auto_ss_off")
}

func (p pkg) autoSSOnPath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "auto_ss_on")
}

func (p pkg) turn360OnPath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "turn_360_on")
}

func (p pkg) turn360OffPath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "turn_360_off")
}

func (p pkg) radar360OnPath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "radar_360_on")
}

func (p pkg) radar360OffPath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "radar_360_off")
}

func (p pkg) udThemePath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "ud_theme")
}

func (p pkg) udThemeOffPath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "ud_theme_off")
}

func (p pkg) dashOverlayPath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "dash_overlay")
}

func (p pkg) dashOverlayOffPath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "dash_overlay_off")
}

func (p pkg) dashOverlayNativePath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "dash_overlay_native")
}

func (p pkg) dashOverlayNativeOffPath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "dash_overlay_native_off")
}

func (p pkg) offroadAutoPath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "offroad_auto")
}

func (p pkg) offroadAutoOffPath() string {
	return filepath.Join(p.modPath("VW_HUD_3_CarPlayCluster"), "Update", "offroad_auto_off")
}

func confKV(line string) (string, string, bool) {
	t := strings.TrimSpace(line)
	if t == "" || strings.HasPrefix(t, "#") {
		return "", "", false
	}
	i := strings.IndexByte(t, '=')
	if i < 0 {
		return "", "", false
	}
	return strings.TrimSpace(t[:i]), strings.TrimSpace(t[i+1:]), true
}

func (p pkg) optionPath(mod, key string) string {
	return filepath.Join(p.modPath(mod), "Update", key)
}

func (p pkg) setOption(mod, key string, on bool) error {
	path := p.optionPath(mod, key)
	if on {
		return writeFileSync(path, []byte("1\n"), 0644)
	}
	if err := os.Remove(path); err != nil && !errors.Is(err, os.ErrNotExist) {
		return err
	}
	return nil
}

func (p pkg) readDash() (dashConf, bool) {
	d := defaultDash()
	d.LifeKeep = isFile(p.optionPath("VW_FullScreenCarLife", "keep_view"))
	d.KeysZoom = isFile(p.optionPath("VW_HUD_3_CarPlayCluster", "keys_zoom"))
	d.HideOffroad = isFile(p.optionPath("VW_HUD_3_CarPlayCluster", "hide_offroad"))
	b, err := os.ReadFile(p.dashPath())
	if err != nil {
		return d, false
	}
	if k, e := os.ReadFile(p.dashKeepPath()); e == nil && len(k) > 0 && string(k) == string(b) {
		d.KeepCar = true // dash.conf 若被手工改过，两份内容不同，以手工改的为准
	}
	for _, line := range strings.Split(string(b), "\n") {
		k, v, ok := confKV(line)
		if !ok {
			continue
		}
		if k == "accent" {
			if len(v) > 1 {
				if i := strings.IndexByte(v[1:], '#'); i >= 0 {
					v = strings.TrimSpace(v[:i+1])
				}
			}
		} else if i := strings.IndexByte(v, '#'); i >= 0 {
			v = strings.TrimSpace(v[:i])
		}
		n, nerr := strconv.Atoi(v)
		switch k {
		case "items", "r_items":
			var list []string
			seen := map[string]bool{}
			hasTireMap := false
			for _, s := range strings.Split(v, ",") {
				if strings.TrimSpace(s) == "" {
					continue
				}
				if key, ok := lookupItem(s); ok {
					if seen[key] {
						continue
					}
					seen[key] = true
					if len(list) < maxRows {
						list = append(list, key)
						if key == "tiremap" {
							hasTireMap = true
						}
					}
				} else {
					d.Unknown = append(d.Unknown, strings.TrimSpace(s))
				}
			}
			if hasTireMap && len(list) > maxTireMapRows {
				var clamped []string
				aux := 0
				for _, key := range list {
					if key == "tiremap" {
						clamped = append(clamped, key)
					} else if aux < maxTireMapRows-1 {
						aux++
						clamped = append(clamped, key)
					}
				}
				list = clamped
			}
			if list == nil {
				list = []string{}
			}
			if k == "items" {
				d.Items = list
			} else {
				d.RItems = list
			}
		case "r_show":
			if nerr == nil {
				d.RShow = n != 0
			}
		case "show", "info":
			if nerr == nil {
				d.Show = n != 0
			}
		case "bars":
			if nerr == nil {
				d.Bars = n != 0
			}
		case "smooth":
			if nerr == nil {
				d.Smooth = n != 0
			}
		case "accent":
			d.Accent = normAccent(v)
		case "x", "info_x":
			if nerr == nil {
				d.X = n
			}
		case "right":
			if nerr == nil {
				d.Right = n
			}
		case "max_h":
			if nerr == nil {
				d.MaxH = n
			}
		case "r_x", "r_info_x":
			if nerr == nil {
				d.RX = n
			}
		case "r_right":
			if nerr == nil {
				d.RRight = n
			}
		case "r_max_h":
			if nerr == nil {
				d.RMaxH = n
			}
		case "y", "info_y":
			if nerr == nil {
				if n == 164 || n == 172 {
					n = 200
				}
				d.Y = n
			}
		case "alpha", "info_alpha":
			if nerr == nil {
				d.Alpha = n
			}
		case "tank_l":
			if nerr == nil {
				d.TankL = n
			}
		case "lat_flip":
			if nerr == nil {
				d.LatFlip = n
			}
		case "car_up":
			if nerr == nil {
				d.CarUp = n
			}
		case "acc_up":
			if nerr == nil {
				d.AccUp = n
			}
		case "amap_turn":
			if nerr == nil {
				d.AmapTurn = n
			}
		case "nav_box":
			if nerr == nil {
				d.NavBox = clamp(n, 0, 2)
			}
		case "nav_side":
			lv := strings.ToLower(strings.TrimSpace(v))
			if lv == "left" || lv == "0" {
				d.NavSide = "left"
			} else {
				d.NavSide = "right"
			}
		case "nav_tz":
			if nerr == nil {
				d.NavTz = n
			}
		}
	}
	d.CarUp, d.AccUp = clampCarAccUp(d.CarUp, d.AccUp)
	d.AutoSSOff = isFile(p.autoSSOffPath())
	d.Turn360On = isFile(p.turn360OnPath())
	d.Radar360On = isFile(p.radar360OnPath())
	d.DashOverlayNative = isFile(p.dashOverlayNativePath())
	d.DashOverlay = isFile(p.dashOverlayPath()) || d.DashOverlayNative
	d.OffroadAuto = !isFile(p.offroadAutoOffPath())
	return d, true
}

// writeDash keeps the comments of the existing file and replaces/adds the value lines
func (p pkg) writeDash(d dashConf) error {
	path := p.dashPath()
	b, err := os.ReadFile(path)
	if err != nil {
		if !errors.Is(err, fs.ErrNotExist) {
			return err
		}
		b = []byte("# 仪表信息框设置（由「改装设置」程序生成）\n")
	}
	show, bars, smooth, rshow := 0, 0, 0, 0
	if d.Show {
		show = 1
	}
	if d.Bars {
		bars = 1
	}
	if d.Smooth {
		smooth = 1
	}
	if d.RShow {
		rshow = 1
	}
	navbox := clamp(d.NavBox, 0, 2)
	navside := "right"
	if strings.EqualFold(strings.TrimSpace(d.NavSide), "left") {
		navside = "left"
	}
	carUp, accUp := clampCarAccUp(d.CarUp, d.AccUp)
	vals := []struct{ k, v string }{
		{"items", strings.Join(d.Items, ",")},
		{"show", strconv.Itoa(show)},
		{"bars", strconv.Itoa(bars)},
		{"smooth", strconv.Itoa(smooth)},
		{"accent", normAccent(d.Accent)},
		// x/right/max_h on both sides are preview-only. Preserve manual settings.
		{"y", "200"},
		{"alpha", strconv.Itoa(clamp(d.Alpha, 0, 255))},
		{"tank_l", strconv.Itoa(clamp(d.TankL, 0, 200))},
		{"lat_flip", strconv.Itoa(clamp(d.LatFlip, 0, 1))},
		{"r_items", strings.Join(d.RItems, ",")},
		{"r_show", strconv.Itoa(rshow)},
		{"car_up", strconv.Itoa(carUp)},
		{"acc_up", strconv.Itoa(accUp)},
		{"amap_turn", strconv.Itoa(clamp(d.AmapTurn, 0, 3))},
		{"nav_box", strconv.Itoa(navbox)},
		{"nav_side", navside},
		{"nav_tz", strconv.Itoa(clamp(d.NavTz, -12, 14))},
	}
	obsolete := map[string]bool{"media_box": true, "ultra_theme": true, "rpm_bar": true, "toast": true}
	aliases := map[string]string{"info": "show", "info_y": "y", "info_alpha": "alpha"}
	done := map[string]bool{}
	var out []string
	text := strings.ReplaceAll(string(b), "\r\n", "\n")
	lines := strings.Split(strings.TrimRight(text, "\n"), "\n")
	for _, line := range lines {
		k, val, ok := confKV(line)
		if ok {
			if obsolete[k] {
				continue
			}
			if k == "r_y" && (strings.TrimSpace(val) == "164" || strings.TrimSpace(val) == "172") {
				out = append(out, "r_y=200")
				continue
			}
			if a, isA := aliases[k]; isA {
				k = a
			}
			found := false
			for _, kv := range vals {
				if kv.k == k {
					found = true
					if !done[k] {
						out = append(out, k+"="+kv.v)
						done[k] = true
					}
				}
			}
			if found {
				continue // replaced, or a duplicate of an already written key
			}
		}
		out = append(out, line)
	}
	for _, kv := range vals {
		if !done[kv.k] {
			out = append(out, kv.k+"="+kv.v)
		}
	}
	conf := []byte(strings.Join(out, "\n") + "\n")
	if err := writeFileSync(path, conf, 0o644); err != nil {
		return err
	}
	if d.KeepCar {
		if err := writeFileSync(p.dashKeepPath(), conf, 0o644); err != nil {
			return err
		}
	} else if err := os.Remove(p.dashKeepPath()); err != nil && !errors.Is(err, fs.ErrNotExist) {
		return err
	}
	for key, on := range map[string]bool{"keys_zoom": d.KeysZoom, "hide_offroad": d.HideOffroad} {
		if err := p.setOption("VW_HUD_3_CarPlayCluster", key, on); err != nil {
			return err
		}
		if err := p.setOption("VW_HUD_3_CarPlayCluster", key+"_off", !on); err != nil {
			return err
		}
	}
	// Clear retired flags from older USB layouts.
	for _, legacy := range []string{p.switchOffPath(), p.switchOnPath(), p.udThemePath(), p.udThemeOffPath()} {
		if err := os.Remove(legacy); err != nil && !errors.Is(err, fs.ErrNotExist) {
			return err
		}
	}
	// v25.0 原车便利增强：在 U 盘显式写入 on/off 互斥标志，避免老车主静默升级时原车机配置被误清
	if d.AutoSSOff {
		if err := os.Remove(p.autoSSOnPath()); err != nil && !errors.Is(err, fs.ErrNotExist) {
			return err
		}
		if err := writeFileSync(p.autoSSOffPath(), []byte("1\n"), 0o644); err != nil {
			return err
		}
	} else {
		if err := os.Remove(p.autoSSOffPath()); err != nil && !errors.Is(err, fs.ErrNotExist) {
			return err
		}
		if err := writeFileSync(p.autoSSOnPath(), []byte("1\n"), 0o644); err != nil {
			return err
		}
	}
	if d.Turn360On {
		if err := os.Remove(p.turn360OffPath()); err != nil && !errors.Is(err, fs.ErrNotExist) {
			return err
		}
		if err := writeFileSync(p.turn360OnPath(), []byte("1\n"), 0o644); err != nil {
			return err
		}
	} else {
		if err := os.Remove(p.turn360OnPath()); err != nil && !errors.Is(err, fs.ErrNotExist) {
			return err
		}
		if err := writeFileSync(p.turn360OffPath(), []byte("1\n"), 0o644); err != nil {
			return err
		}
	}
	if d.Radar360On {
		if err := os.Remove(p.radar360OffPath()); err != nil && !errors.Is(err, fs.ErrNotExist) {
			return err
		}
		if err := writeFileSync(p.radar360OnPath(), []byte("1\n"), 0o644); err != nil {
			return err
		}
	} else {
		if err := os.Remove(p.radar360OnPath()); err != nil && !errors.Is(err, fs.ErrNotExist) {
			return err
		}
		if err := writeFileSync(p.radar360OffPath(), []byte("1\n"), 0o644); err != nil {
			return err
		}
	}
	if d.DashOverlayNative {
		d.DashOverlay = true
	}
	if d.DashOverlay {
		if err := os.Remove(p.dashOverlayOffPath()); err != nil && !errors.Is(err, fs.ErrNotExist) {
			return err
		}
		if err := writeFileSync(p.dashOverlayPath(), []byte("1\n"), 0o644); err != nil {
			return err
		}
	} else {
		if err := os.Remove(p.dashOverlayPath()); err != nil && !errors.Is(err, fs.ErrNotExist) {
			return err
		}
		if err := writeFileSync(p.dashOverlayOffPath(), []byte("1\n"), 0o644); err != nil {
			return err
		}
	}
	if d.DashOverlayNative {
		if err := os.Remove(p.dashOverlayNativeOffPath()); err != nil && !errors.Is(err, fs.ErrNotExist) {
			return err
		}
		if err := writeFileSync(p.dashOverlayNativePath(), []byte("1\n"), 0o644); err != nil {
			return err
		}
	} else {
		if err := os.Remove(p.dashOverlayNativePath()); err != nil && !errors.Is(err, fs.ErrNotExist) {
			return err
		}
		if err := writeFileSync(p.dashOverlayNativeOffPath(), []byte("1\n"), 0o644); err != nil {
			return err
		}
	}
	if d.OffroadAuto {
		if err := os.Remove(p.offroadAutoOffPath()); err != nil && !errors.Is(err, fs.ErrNotExist) {
			return err
		}
		if err := writeFileSync(p.offroadAutoPath(), []byte("1\n"), 0o644); err != nil {
			return err
		}
	} else {
		if err := os.Remove(p.offroadAutoPath()); err != nil && !errors.Is(err, fs.ErrNotExist) {
			return err
		}
		if err := writeFileSync(p.offroadAutoOffPath(), []byte("1\n"), 0o644); err != nil {
			return err
		}
	}
	return nil
}

func clamp(v, lo, hi int) int {
	if v < lo {
		return lo
	}
	if v > hi {
		return hi
	}
	return v
}

// clampCarAccUp 强制保证地图常驻上移 car_up ∈ [0,150]、开 ACC 再上移 acc_up ∈ [0,90] 且合计 <= 150（保留 car_up、裁切 acc_up）
func clampCarAccUp(carUp, accUp int) (int, int) {
	carUp = clamp(carUp, 0, 150)
	accUp = clamp(accUp, 0, 90)
	if carUp+accUp > 150 {
		accUp = 150 - carUp
	}
	return carUp, accUp
}

// ---- macOS metadata files (._* AppleDouble, .DS_Store): the head unit's updater trips over them ----

var skipMeta = map[string]bool{".Spotlight-V100": true, ".fseventsd": true, ".Trashes": true, "System Volume Information": true, "$RECYCLE.BIN": true}

func (p pkg) macJunk() []string {
	var out []string
	filepath.WalkDir(p.Root, func(path string, d fs.DirEntry, err error) error {
		if err != nil {
			return nil
		}
		name := d.Name()
		if d.IsDir() {
			if path != p.Root && skipMeta[name] {
				return filepath.SkipDir
			}
			return nil
		}
		if strings.HasPrefix(name, "._") || name == ".DS_Store" {
			out = append(out, path)
		}
		return nil
	})
	sort.Strings(out)
	return out
}

// ---- apply ----

type applyReq struct {
	Features map[string]string `json:"features"` // id -> install / uninstall / skip
	Dash     dashConf          `json:"dash"`
	V23      v23ApplyReq       `json:"v23"`
	Wifi     wifiReq           `json:"wifi"`
}

func validate(r applyReq) error {
	for _, f := range features {
		switch r.Features[f.ID] {
		case "install", "uninstall", "skip":
		default:
			return fmt.Errorf("「%s」没有选择", f.Name)
		}
	}
	if r.Features["wifi"] == "install" {
		if err := validateWifi(r.Wifi); err != nil {
			return err
		}
	}
	if r.Features["carlife"] == "install" && r.Dash.LifeKeep && r.Features["hud"] == "uninstall" {
		return errors.New("商改 CarLife 导航不能同时卸载导航上 HUD")
	}
	if r.Features["cluster"] == "install" && r.Features["hud"] != "install" {
		return errors.New("装「仪表地图 + 大字运动信息框」时「导航上 HUD」也要选安装")
	}
	if r.Features["siri"] == "install" && r.Features["hud"] != "install" {
		return errors.New("装「方向盘语音键短按直接唤 Siri」时「导航上 HUD」也要选安装")
	}
	if r.Features["hud"] == "uninstall" && (r.Features["cluster"] != "uninstall" || r.Features["siri"] != "uninstall") {
		return errors.New("卸载「导航上 HUD」时，「仪表地图 + 大字运动信息框」与「语音键短按唤 Siri」也要一起卸载")
	}
	if len(r.Dash.Items) > maxRows {
		return fmt.Errorf("信息框最多 %d 项", maxRows)
	}
	if len(r.Dash.RItems) > maxRows {
		return fmt.Errorf("右边信息框最多 %d 项", maxRows)
	}
	if r.Features["cluster"] == "install" {
		if err := validateV23(r.V23); err != nil {
			return err
		}
		if r.Dash.Show && len(r.Dash.Items) == 0 {
			return errors.New("左边信息框至少选一项，或者关掉左边框")
		}
		if r.Dash.RShow && len(r.Dash.RItems) == 0 {
			return errors.New("右边信息框至少选一项，或者关掉右边框")
		}
	}
	for _, list := range [][]string{r.Dash.Items, r.Dash.RItems} {
		seen := map[string]bool{}
		for _, k := range list {
			canon, ok := lookupItem(k)
			if !ok || seen[canon] {
				return fmt.Errorf("信息框项目有误：%s", k)
			}
			seen[canon] = true
		}
		if seen["tiremap"] && len(list) > maxTireMapRows {
			return fmt.Errorf("含「四轮胎压图」时最多选 %d 项（胎压图 + 1 项辅助）", maxTireMapRows)
		}
	}
	return nil
}

func (p pkg) apply(r applyReq) ([]string, wifiApplyOut, error) {
	var wout wifiApplyOut
	if err := validate(r); err != nil {
		return nil, wout, err
	}
	if err := p.beginUpdate(r.Features); err != nil {
		return nil, wout, err
	}
	log, err := p.setFeatureStates(r.Features)
	if err != nil {
		return log, wout, err
	}
	if r.Features["cluster"] == "install" {
		if w := p.keptThemeWarning(r.V23); w != "" {
			log = append(log, w)
		}
	}
	if r.Features["carlife"] == "install" {
		if err := p.setOption("VW_FullScreenCarLife", "keep_view", r.Dash.LifeKeep); err != nil {
			return log, wout, err
		}
		if r.Dash.LifeKeep {
			log = append(log, "CarLife 商改兼容：仅支持已核对的 1680×760 视图，保留画面配置。需已安装导航上 HUD 或本次同时安装。")
		}
	}
	if r.Features["wifi"] == "install" {
		if loc, _ := p.location("VW_WiFi_Dev"); loc != "" {
			wlog, wo, err := p.writeWifi(r.Wifi)
			if err != nil {
				return log, wout, fmt.Errorf("写入无线配置失败：%v", err)
			}
			log = append(log, wlog...)
			wout = wo
		}
	}
	if r.Features["cluster"] == "install" {
		if loc, _ := p.location("VW_HUD_3_CarPlayCluster"); loc != "" {
			if err := p.writeDash(r.Dash); err != nil {
				return log, wout, fmt.Errorf("写 dash.conf 失败：%v", err)
			}
			names := func(keys []string) string {
				out := make([]string, 0, len(keys))
				for _, k := range keys {
					for _, it := range catalogue {
						if it.Key == k {
							out = append(out, strings.ReplaceAll(it.Label, "|", ""))
						}
					}
				}
				return strings.Join(out, "、")
			}
			if r.Dash.KeepCar {
				log = append(log, "信息框布局：车上已有布局时保留车上的，下面的布局只用于第一次安装")
			} else {
				log = append(log, "信息框布局：用下面的布局覆盖车上现有的")
			}
			if r.Dash.Show {
				log = append(log, "左边信息框："+names(r.Dash.Items))
			} else {
				log = append(log, "左边信息框：不显示")
			}
			if r.Dash.RShow {
				log = append(log, "右边信息框："+names(r.Dash.RItems))
			} else {
				log = append(log, "右边信息框：不显示")
			}
			log = append(log, fmt.Sprintf("运动刻度进度条：%s（阻尼平滑动画：%s）",
				map[bool]string{true: "开启", false: "关闭"}[r.Dash.Bars],
				map[bool]string{true: "开启", false: "关闭"}[r.Dash.Smooth]))
			if r.Dash.NavBox > 0 {
				sideTxt := "右框"
				if strings.EqualFold(strings.TrimSpace(r.Dash.NavSide), "left") {
					sideTxt = "左框"
				}
				modeTxt := "仅导航时弹出"
				if r.Dash.NavBox >= 2 {
					modeTxt = "常驻（未导航显示待机框）"
				}
				log = append(log, fmt.Sprintf("大字导航信息卡：放%s · %s（UTC%+d）", sideTxt, modeTxt, clamp(r.Dash.NavTz, -12, 14)))
			} else {
				log = append(log, "大字导航信息卡：关闭")
			}
			if r.Dash.KeysZoom {
				log = append(log, "方向盘上下键缩放 CarPlay 地图（需地图支持），双击 OK 切原车地图")
			} else {
				log = append(log, "方向盘上下键切皮肤，双击 OK 切原车地图")
			}
			if r.Dash.HideOffroad {
				log = append(log, "手动切换皮肤时跳过越野仪表")
			}
			if r.Dash.AutoSSOff {
				log = append(log, "每次点火自动关闭自动启停（auto_ss_off）：开启（含短时熄火再启动，等红灯启停不误触，无启停车型自动跳过）")
			} else {
				log = append(log, "每次点火自动关闭自动启停（auto_ss_off）：关闭（保持原车默认）")
			}
			if r.Dash.Turn360On {
				log = append(log, "低速转向联动原厂 360 全景（turn_360_on）：开启（低速打转向灯自动开 360，交由原厂超速/手动自退，无 360 自动跳过）")
			} else {
				log = append(log, "低速转向联动原厂 360 全景（turn_360_on）：关闭（保持原车默认）")
			}
			if r.Dash.Radar360On {
				log = append(log, "雷达近距联动原厂 360 全景（radar_360_on）：开启（低速前进遇近距雷达发声自动开 360，交由原厂自退，无 360 自动跳过）")
			} else {
				log = append(log, "雷达近距联动原厂 360 全景（radar_360_on）：关闭（保持原车默认）")
			}
			if r.Dash.DashOverlay {
				log = append(log, "原车地图透明叠加信息框（dash_overlay）：开启（未连 CarPlay 时在原车地图上透明浮显左右 52 项信息框）")
			} else {
				log = append(log, "原车地图透明叠加信息框（dash_overlay）：关闭（未连 CarPlay 时保持纯原车地图）")
			}
			if r.Dash.OffroadAuto {
				log = append(log, "越野模式自动全屏越野仪表（offroad_auto）：开启（旋钮切越野/雪地/沙地/砾石模式自动展开大字极简全屏越野仪表）")
			} else {
				log = append(log, "越野模式自动全屏越野仪表（offroad_auto）：关闭")
			}
			v23Logs, err := p.writeV23(r.V23)
			if err != nil {
				return log, wout, fmt.Errorf("写入 v23 皮肤配置失败：%v", err)
			}
			log = append(log, v23Logs...)
		}
	}
	if len(log) == 0 {
		log = append(log, "所有模块均保持「不处理」（已全部存放在「未选模块」，默认不开启任何改装）")
	}
	n := 0
	for _, j := range p.macJunk() {
		if os.Remove(j) == nil {
			n++
		}
	}
	if n > 0 {
		log = append(log, fmt.Sprintf("清理了 %d 个 Mac 隐藏文件（._* / .DS_Store）", n))
	}
	syncFS()
	for _, action := range r.Features {
		if action == "install" || action == "uninstall" {
			return log, wout, p.finishUpdate()
		}
	}
	return log, wout, nil
}

// ---- USB mode (v18+ drive log) ----
// "flash": Data/Meta present, inserting the drive in the car starts the ModKit update.
// "record": Data/Meta renamed to _Data/_Meta (ModKit ignores the drive) and a drive_logs folder exists: the drive can
// stay plugged in and the car appends a CSV per trip to drive_logs (needs VW_HUD_2 on the car).

const logDir = "drive_logs"

const aiGuideName = "给AI分析行车记录.txt"
const aiGuide = `【怎么用】
用 Excel 或 Numbers 在本机打开 drive_logs 中的 CSV。文件名日期可能从 1970 年开始，可参考修改时间及文件大小。
行车记录可反映个人行程和驾驶习惯。请勿把原始记录、备份、口令、密钥或整盘内容发给其他人或 AI。
需要帮助时，先另存一份只含问题时段、必要列的副本，检查并移除车辆标识、位置、日期等个人信息；优先分享汇总数据。

【提问模板】
以下是途锐的部分行车数据，约每秒 10 行。只分析我提供的片段，缺失的列不做推断。
1. 概括这段记录的时长、里程、平均车速、最高车速和怠速时间占比；
2. 驾驶习惯：急加速、急刹车（纵向加速度超过 ±3 m/s² 算一次）各多少次，大致在第几分钟；
3. 动力：出现过的最大功率、最大扭矩，以及当时的转速、车速、油门；
4. 油耗：按"当前消耗"估算这段记录的平均油耗，并说明这个估算的局限；
5. 温度与胎压：机油、变速箱油、冷却液温度多久到正常工作温度，四轮胎压随里程的变化情况；
6. 有没有看起来不正常的数据（数值跳变、长时间为空等），可能是什么原因。
用中文回答，先给结论，再给依据；不确定的地方直接说不确定。

【文件格式】
第 1 行以 # 开头是说明（车机时钟从 1970 年开始，日期不可信），第 2 行是列名（共 34 列，均为车机真实物理传感器数据），之后每行一个时刻。
空格子 = 车机当时没给这个值。

【各列含义】
t_ms         车机开机后的毫秒数（时间轴，相邻两行约 100 毫秒）
spd_kmh      仪表显示车速 km/h（一般比真实车速高几个百分点）
real_spd_kmh 真实车速 km/h（分析速度、里程用这一列）
rpm          发动机转速
power_kw     发动机输出功率 kW（车机计算值）
torque_nm    发动机扭矩 N·m
pedal_pct    油门踏板开度 %
brake_bar    制动压力 bar（踩刹车时 > 0）
steer_deg    方向盘转角 度（正负表示左右）
yaw_dps      横摆角速度 度/秒
ax_ms2       纵向加速度 m/s²（正 = 加速，负 = 减速）
ay_g         横向加速度 g
lever        换挡杆位置：1 = P，2 = R，3 = N，4 = D，5 = S，6 = M，8 = E（经济模式）
gear         挡位：根据 3.0TSI ZF 8HP65A 实车齿比标定输出 1～8 挡（2.0TSI / eHybrid 纯电段可能有偏差；P/R/N 或刚起步未锁止时可能为 0）
gearbox_c    变速箱油温 °C
oil_c        机油温度 °C（冷车时可能为空）
coolant_c    冷却液温度 °C
cons         当前消耗，单位见 cons_unit；车机报的上限是 40.9 L/100km，大于这个数时也显示 40.9
cons_unit    0 = L/100km，1 = km/L，2 = L/h（停车时车机改用 L/h）
tank_pct     油箱剩余 %（中规燃油 90 L / 中规 eHybrid 76 L / 欧规标配 75 L）
outside_c    车外温度 °C
range_km     续驶里程 km
wheel1_kmh … wheel4_kmh  四个车轮的轮速 km/h
acc          1 = 自适应巡航（ACC）正在控车，0 = 没有（只是待命时也是 0）
pitch_deg    车身俯仰坡度角 度（需空气悬架，无空悬如中规 eHybrid 为空；正 = 抬头上坡，负 = 低头下坡）
roll_deg     车身侧倾坡度角 度（需空气悬架，无空悬如中规 eHybrid 为空）
alt_m        GNSS 海拔高度 米
tp_fl, tp_fr, tp_rl, tp_rr  左前、右前、左后、右后轮胎真实胎压 bar

【已知的无效值（分析前请先去掉）】
real_spd_kmh = 655.3 是"无数据"（多出现在停车很久后的第一行），不是真实车速
gearbox_c = -58 是"还没准备好"（刚启动时出现几行）
coolant_c 正常行驶时一直是 90：这是仪表显示用的平滑值，不是传感器原始值，看不出 90 上下的小变化
行与行之间相隔几秒到几十分钟、而前后车速和转速都是 0：是熄火停车，不是丢数据

【不包含】
增压压力、点火角、爆震、空燃比、进气温度等发动机内部数据（要用 OBD 诊断工具读）；原厂 65 号胎压模块固件默认屏蔽了轮内温度上报，因此不含胎温列。
`
