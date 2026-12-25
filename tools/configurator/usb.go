// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
package main

import (
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"strings"
)

// Only the directory names change. The signed ModKit payload stays byte-for-byte intact.
var usbPrefix = map[string]string{"flash": "", "record": "_", "pending": "__Pending"}

func (p pkg) usbMode() string {
	mode := ""
	for name, prefix := range usbPrefix {
		count := 0
		for _, base := range []string{"Data", "Meta"} {
			fi, err := os.Lstat(p.path(prefix + base))
			if os.IsNotExist(err) {
				continue
			}
			if err != nil || !fi.IsDir() {
				return "invalid"
			}
			count++
		}
		if count == 0 {
			continue
		}
		if count != 2 || mode != "" {
			return "invalid"
		}
		mode = name
	}
	if mode == "" {
		return "invalid"
	}
	return mode
}

var errLayout = errors.New("刷机目录缺失、重复或不完整。请勿插车，将原盘备份后在空白 U 盘重新完整解压，避免混用新旧目录")

// Disable Meta first, enable it last. A failed second rename must not produce a success message.
func (p pkg) switchLayout(to string) error {
	from := p.usbMode()
	dst, ok := usbPrefix[to]
	if from == "invalid" || !ok {
		return errLayout
	}
	if from == to {
		return nil
	}
	src := usbPrefix[from]
	names := []string{"Meta", "Data"}
	if to == "flash" {
		names = []string{"Data", "Meta"}
	}
	moved := 0
	rollback := func(cause error) error {
		for i := moved - 1; i >= 0; i-- {
			if err := os.Rename(p.path(dst+names[i]), p.path(src+names[i])); err != nil {
				return fmt.Errorf("目录切换失败且未能完整恢复，请勿插车（%v）：%w", cause, err)
			}
		}
		return cause
	}
	for _, s := range names {
		if err := os.Rename(p.path(src+s), p.path(dst+s)); err != nil {
			return rollback(err)
		}
		moved++
	}
	if p.usbMode() != to {
		return rollback(errLayout)
	}
	syncFS()
	return nil
}

func (p pkg) setUsbMode(mode string) ([]string, error) {
	switch mode {
	case "record":
		if p.usbMode() == "invalid" {
			return nil, errLayout
		}
		if err := os.MkdirAll(p.path(logDir), 0755); err != nil {
			return nil, err
		}
		if err := writeFileSync(p.path(logDir, aiGuideName), []byte(aiGuide), 0644); err != nil {
			return nil, err
		}
		if err := p.switchLayout(mode); err != nil {
			return nil, err
		}
		return []string{"已切换为行车记录 U 盘，刷机目录已停用，行车数据记到 " + logDir}, nil
	case "flash":
		if p.usbMode() != "record" {
			return nil, errors.New("请先选择模块并保存")
		}
		if err := p.switchLayout("pending"); err != nil {
			return nil, err
		}
		return []string{"已退出记录模式，请核对模块并保存后再插车。原记录保留。"}, nil
	default:
		return nil, errors.New("无法识别的 U 盘用途")
	}
}

// 底座改开机入口前的保险：按名字排在所有模块之后运行，空间不够或备份不完整就让底座停手
const bootGuardDir = "zz_BootGuard"

var moduleFiles = map[string][]string{
	"VW_FullScreenCarPlay":    {"common.sh", "fullscreen.patch", "vhpatch"},
	"VW_FullScreenCarLife":    {"common.sh", "carlife_fullscreen.patch", "vhpatch_carlife", "carlife_probe.so"},
	"AndroidAuto":             {"aafix.jar", "fix_partition_1008"},
	"VW_HUD_1_RouteGuidance":  {"dio_cluster.so"},
	"VW_HUD_2_ClusterNav":     {"VWClusterNav_v6.jar"},
	"VW_HUD_3_CarPlayCluster": {"cl_probe.so", "cl_render", "clusterd", "cl.conf", "cl.sh", "dash.conf"},
	"VW_WiFi_Dev":             {"touareg_netd"},
	"VW_NoBtAuthPopup":        {"VWPopupFilter.jar"},
	"VW_NoSimPopup":           {"VWPopupFilter.jar"},
	"VW_VoiceClimate":         {"VWVoiceClimate.jar", "vw_homekit"},
}

func requiredFiles(dir, action string) []string {
	out := []string{"Update/" + action + ".sh"}
	if action == "install" || strings.HasPrefix(dir, "VW_FullScreen") {
		for _, file := range moduleFiles[dir] {
			out = append(out, "Update/"+file)
		}
	}
	switch dir {
	case "AndroidAuto", "AppleCarPlay":
		out = append(out, "Post/"+action+".sh")
	case "VW_HUD_2_ClusterNav", "VW_HUD_3_CarPlayCluster", "VW_WiFi_Dev":
		if action == "install" {
			out = append(out, "Persist/install.sh")
		}
	}
	return out
}

func requireFile(path string) error {
	st, err := os.Lstat(path)
	if err != nil || !st.Mode().IsRegular() || st.Size() == 0 {
		return fmt.Errorf("文件缺失、为空或不是普通文件：%s，请重新完整解压", path)
	}
	return nil
}

func (p pkg) checkPlan(want map[string]string) error {
	mode := p.usbMode()
	if mode == "invalid" {
		return errLayout
	}
	if mode == "record" {
		return errors.New("请先退出行车记录模式，再选择并保存模块")
	}
	for _, rel := range modkitFiles {
		if err := requireFile(p.path(usbPrefix[mode] + rel)); err != nil {
			return err
		}
	}
	plan := map[string]string{}
	known := map[string]bool{}
	for _, f := range features {
		st, err := p.featureState(f)
		if err != nil {
			return err
		}
		if next, ok := want[f.ID]; ok {
			st = next
		}
		if st == "mixed" {
			return fmt.Errorf("「%s」子模块状态不一致，请明确选择安装、卸载或不处理", f.Name)
		}
		plan[f.ID] = st
		for _, d := range f.Dirs {
			known[d] = true
			if st != "install" && st != "uninstall" {
				continue
			}
			if d == "VW_HUD_1_RouteGuidance" || d == "VW_HUD_3_CarPlayCluster" || d == "VW_FullScreenCarLife" {
				if err := requireFile(p.path("smartphone_env.awk")); err != nil {
					return err
				}
			}
			for _, file := range requiredFiles(d, st) {
				if err := requireFile(filepath.Join(p.modPath(d), file)); err != nil {
					return err
				}
			}
			if fi, e := os.Lstat(filepath.Join(p.modPath(d), "uninstall.txt")); e == nil && !fi.Mode().IsRegular() || e != nil && !os.IsNotExist(e) {
				return fmt.Errorf("%s 的卸载标记异常，请重新解压", d)
			}
		}
	}
	known[bootGuardDir] = true
	if err := requireFile(p.path("Mods", bootGuardDir, "Update", "install.sh")); err != nil {
		return err
	}
	entries, err := os.ReadDir(p.path("Mods"))
	if err != nil && !os.IsNotExist(err) {
		return err
	}
	for _, item := range entries {
		if item.Type()&os.ModeSymlink != 0 || item.IsDir() && !known[item.Name()] {
			return fmt.Errorf("Mods 中存在额外目录或链接 %s，请移出后再保存。商改体检也会触发底座写入，不能作为只读操作", item.Name())
		}
	}
	if (plan["cluster"] == "install" || plan["siri"] == "install") && plan["hud"] != "install" {
		return errors.New("仪表地图与短按 Siri 需要同时安装 HUD")
	}
	if plan["hud"] == "uninstall" && (plan["cluster"] != "uninstall" || plan["siri"] != "uninstall") {
		return errors.New("卸载 HUD 必须同时卸载仪表地图与短按 Siri")
	}
	return nil
}

func (p pkg) beginUpdate(want map[string]string) error {
	if err := p.checkPlan(want); err != nil {
		return err
	}
	return p.switchLayout("pending")
}

// Require a fresh read of actual files before enabling the signed updater.
func (p pkg) finishUpdate() error {
	if p.usbMode() != "pending" {
		return errLayout
	}
	rep := p.verifyContents()
	if !rep.OK {
		return errors.New("未启用刷机，请勿插车：" + strings.Join(rep.Errors, "；"))
	}
	return p.switchLayout("flash")
}

var modkitFiles = []string{
	"Data/ExceptionList.fec_2017327-0730/0/fecswap",
	"Data/ExceptionList.fec_2017327-0730/0/installer.txt",
	"Data/ExceptionList.fec_2017327-0730/0/modkit_install.sh",
	"Data/ExceptionList.fec_2017327-0730/0/modkit_persist.sh",
	"Data/ExceptionList.fec_2017327-0730/0/servicemgrmibhigh.sh",
	"Data/ExceptionList.fec_2017327-0730/0/splashscreen.jpg",
	"Data/MMX2P_POSTSCRIPT.script_2021623-0210/0/installer.txt",
	"Data/MMX2P_POSTSCRIPT.script_2021623-0210/0/modkit.sh",
	"Meta/ExceptionList/9999.0.0.mnf",
	"Meta/ExceptionList/fec/9999.0.0.mnf",
	"Meta/MMX2P_POSTSCRIPT/1.0.0.mnf",
	"Meta/MMX2P_POSTSCRIPT/script/1.0.0.mnf",
	"Meta/auto.mnf",
	"Meta/auto.mnf.cks",
	"Meta/auto.mnf_cks_S.sig",
}
