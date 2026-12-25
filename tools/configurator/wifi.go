// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
// Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md

package main

// 手机无线控制台（VW_WiFi_Dev）配置读写、热点十六进制编码（含 iOS 弯撇号兼容）及本地 Ed25519 密钥对生成。

import (
	"bytes"
	"crypto/ed25519"
	"crypto/rand"
	"crypto/sha256"
	"encoding/base64"
	"encoding/binary"
	"encoding/hex"
	"encoding/pem"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"runtime"
	"strings"
)

type wifiNet struct {
	SSID string `json:"ssid"`
	PSK  string `json:"psk"`
}

type wifiState struct {
	Networks  []wifiNet `json:"networks"`
	Pin       string    `json:"pin"`
	AutoBcm2  bool      `json:"autoBcm2"`
	EnableSSH bool      `json:"enableSSH"`
	HasKeys   bool      `json:"hasKeys"`
	PubKeyFP  string    `json:"pubKeyFP,omitempty"`
}

type wifiReq struct {
	Networks  []wifiNet `json:"networks"`
	Pin       string    `json:"pin"`
	AutoBcm2  bool      `json:"autoBcm2"`
	EnableSSH bool      `json:"enableSSH"`
	RegenKey  bool      `json:"regenKey"`
}

type wifiApplyOut struct {
	KeySavedDir string
	PrivKeyText string
	GuideText   string
}

func randomPin6() string {
	out := make([]byte, 6)
	var b [1]byte
	for i := range out {
		for {
			_, _ = rand.Read(b[:])
			if i == 0 {
				if b[0] < 252 { // 首位 1~9 无偏拒绝采样（252 = 28 * 9，消除 0->8 偏差）
					out[0] = '1' + (b[0] % 9)
					break
				}
			} else if b[0] < 250 { // 后 5 位 0~9 无偏拒绝采样（250 = 25 * 10）
				out[i] = '0' + (b[0] % 10)
				break
			}
		}
	}
	return string(out)
}

func (p pkg) wifiUpdateDir() string {
	return filepath.Join(p.modPath("VW_WiFi_Dev"), "Update")
}

// 读取 U 盘现有的无线配置回显到网页表单
func (p pkg) readWifi() wifiState {
	dir := p.wifiUpdateDir()
	st := wifiState{Networks: []wifiNet{}}
	if b, err := os.ReadFile(filepath.Join(dir, "web.pin")); err == nil {
		st.Pin = strings.TrimSpace(string(b))
	}
	if st.Pin == "" {
		st.Pin = randomPin6()
	}

	// 解析已有 wpa.conf，并自动合并紧邻的 iOS 弯撇号副本行
	if b, err := os.ReadFile(filepath.Join(dir, "wpa.conf")); err == nil {
		parsed := parseWpaNetworks(string(b))
		for _, n := range parsed {
			if len(st.Networks) > 0 {
				prev := st.Networks[len(st.Networks)-1]
				if prev.PSK == n.PSK && strings.ReplaceAll(prev.SSID, "'", "\xe2\x80\x99") == n.SSID {
					continue
				}
			}
			st.Networks = append(st.Networks, n)
		}
	}

	st.AutoBcm2 = isFile(filepath.Join(dir, "auto_bcm2"))

	akPath := filepath.Join(dir, "authorized_keys")
	hkPath := filepath.Join(dir, "ssh_host_ed25519_key")
	noSSH := isFile(filepath.Join(dir, "no_ssh"))
	if akBytes, err := os.ReadFile(akPath); err == nil && isFile(hkPath) {
		ak := strings.TrimSpace(string(akBytes))
		if ak != "" {
			st.HasKeys = true
			st.PubKeyFP = pubKeyFingerprint(ak)
			if !noSSH {
				st.EnableSSH = true
			}
		}
	}
	return st
}

func parseWpaNetworks(text string) []wifiNet {
	var out []wifiNet
	inBlock := false
	var curSSID, curPSK string
	for _, raw := range strings.Split(strings.ReplaceAll(text, "\r\n", "\n"), "\n") {
		line := strings.TrimSpace(raw)
		if line == "" || strings.HasPrefix(line, "#") {
			continue
		}
		if strings.HasPrefix(line, "network=") && strings.Contains(line, "{") {
			inBlock = true
			curSSID, curPSK = "", ""
			continue
		}
		if inBlock && line == "}" {
			if curSSID != "" && curPSK != "" {
				out = append(out, wifiNet{SSID: curSSID, PSK: curPSK})
			}
			inBlock = false
			continue
		}
		if !inBlock {
			continue
		}
		k, v, ok := confKV(line)
		if !ok {
			continue
		}
		switch k {
		case "ssid":
			if strings.HasPrefix(v, "\"") && strings.HasSuffix(v, "\"") && len(v) >= 2 {
				curSSID = v[1 : len(v)-1]
			} else if rawBytes, err := hex.DecodeString(v); err == nil {
				curSSID = string(rawBytes)
			}
		case "psk":
			if strings.HasPrefix(v, "\"") && strings.HasSuffix(v, "\"") && len(v) >= 2 {
				curPSK = v[1 : len(v)-1]
			}
		}
	}
	return out
}

func cleanWifiNets(in []wifiNet) []wifiNet {
	var out []wifiNet
	for _, n := range in {
		s := strings.TrimSpace(n.SSID)
		k := n.PSK
		if s == "" && k == "" {
			continue
		}
		out = append(out, wifiNet{SSID: s, PSK: k})
	}
	return out
}

func validateWifi(w wifiReq) error {
	nets := cleanWifiNets(w.Networks)
	if len(nets) > 5 {
		return errors.New("最多填写 5 个热点")
	}
	if w.AutoBcm2 && len(nets) == 0 {
		return errors.New("勾选「开机自动连手机热点」时，请至少填写 1 个手机热点名称和密码")
	}
	for i, n := range nets {
		if n.SSID == "" {
			return fmt.Errorf("第 %d 个热点的名称不能为空", i+1)
		}
		if len(n.SSID) > 32 {
			return fmt.Errorf("热点「%s」名称过长（Wi-Fi 标准上限 32 字节，约 10 个汉字）", n.SSID)
		}
		if len(n.PSK) < 8 || len(n.PSK) > 63 {
			return fmt.Errorf("热点「%s」密码长度需为 8～63 位", n.SSID)
		}
		for j := 0; j < len(n.PSK); j++ {
			c := n.PSK[j]
			if c < 0x20 || c > 0x7e || c == '"' || c == '\\' {
				return fmt.Errorf("热点「%s」密码只能包含常规英文、数字或符号，且不能含双引号或反斜杠", n.SSID)
			}
		}
	}
	pin := strings.TrimSpace(w.Pin)
	if len(pin) < 6 || len(pin) > 16 {
		return errors.New("手机网页管理口令请设为 6～16 位数字或英文字母")
	}
	for i := 0; i < len(pin); i++ {
		c := pin[i]
		if !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
			return errors.New("手机网页管理口令只能包含数字或英文字母")
		}
	}
	return nil
}

func buildWpaConf(nets []wifiNet) string {
	var b strings.Builder
	b.WriteString("ctrl_interface=/var/run/wpa_supplicant\n")
	for _, n := range nets {
		writeBlock := func(ssid string) {
			b.WriteString("\nnetwork={\n")
			b.WriteString("    ssid=" + hex.EncodeToString([]byte(ssid)) + "\n")
			b.WriteString("    scan_ssid=1\n")
			b.WriteString("    psk=\"" + n.PSK + "\"\n")
			b.WriteString("    key_mgmt=WPA-PSK\n")
			b.WriteString("}\n")
		}
		writeBlock(n.SSID)
		// 兼容 iOS 个人热点默认使用的弯撇号 ’ (\xe2\x80\x99)
		if strings.Contains(n.SSID, "'") {
			writeBlock(strings.ReplaceAll(n.SSID, "'", "\xe2\x80\x99"))
		}
	}
	return b.String()
}

// ---- 纯标准库生成 OpenSSH Ed25519 密钥对（零外部依赖） ----

func sshPutUint32(b *bytes.Buffer, v uint32) {
	var tmp [4]byte
	binary.BigEndian.PutUint32(tmp[:], v)
	b.Write(tmp[:])
}

func sshPutBytes(b *bytes.Buffer, s []byte) {
	sshPutUint32(b, uint32(len(s)))
	b.Write(s)
}

func sshPutString(b *bytes.Buffer, s string) {
	sshPutBytes(b, []byte(s))
}

func genEd25519OpenSSH(comment string) (privPEM string, pubAuthorized string, err error) {
	pub, priv, err := ed25519.GenerateKey(rand.Reader)
	if err != nil {
		return "", "", err
	}
	return encodeEd25519OpenSSH(pub, priv, comment)
}

func encodeEd25519OpenSSH(pub ed25519.PublicKey, priv ed25519.PrivateKey, comment string) (string, string, error) {
	var pubWire bytes.Buffer
	sshPutString(&pubWire, "ssh-ed25519")
	sshPutBytes(&pubWire, pub)

	pubLine := "ssh-ed25519 " + base64.StdEncoding.EncodeToString(pubWire.Bytes())
	if comment != "" {
		pubLine += " " + comment
	}
	pubLine += "\n"

	var rnd [4]byte
	if _, err := rand.Read(rnd[:]); err != nil {
		return "", "", err
	}
	check := binary.BigEndian.Uint32(rnd[:])

	var privBlock bytes.Buffer
	sshPutUint32(&privBlock, check)
	sshPutUint32(&privBlock, check)
	sshPutString(&privBlock, "ssh-ed25519")
	sshPutBytes(&privBlock, pub)
	sshPutBytes(&privBlock, priv) // 64 bytes: seed(32) || pub(32)
	sshPutString(&privBlock, comment)
	for pad := byte(1); privBlock.Len()%8 != 0; pad++ {
		privBlock.WriteByte(pad)
	}

	var outer bytes.Buffer
	outer.WriteString("openssh-key-v1\x00")
	sshPutString(&outer, "none")
	sshPutString(&outer, "none")
	sshPutString(&outer, "")
	sshPutUint32(&outer, 1)
	sshPutBytes(&outer, pubWire.Bytes())
	sshPutBytes(&outer, privBlock.Bytes())

	pemBytes := pem.EncodeToMemory(&pem.Block{
		Type:  "OPENSSH PRIVATE KEY",
		Bytes: outer.Bytes(),
	})
	return string(pemBytes), pubLine, nil
}

func pubKeyFingerprint(pubLine string) string {
	fields := strings.Fields(pubLine)
	if len(fields) < 2 {
		return ""
	}
	raw, err := base64.StdEncoding.DecodeString(fields[1])
	if err != nil {
		return ""
	}
	sum := sha256.Sum256(raw)
	return "SHA256:" + strings.TrimRight(base64.StdEncoding.EncodeToString(sum[:]), "=")
}

func desktopKeyDirCandidates(home, goos string, getenv func(string) string) []string {
	var cands []string
	add := func(p string) {
		if p == "" {
			return
		}
		for _, prev := range cands {
			if prev == p {
				return
			}
		}
		cands = append(cands, p)
	}
	if goos == "windows" {
		// Windows 开启 OneDrive 桌面同步时，用户实际看到的桌面在 OneDrive 下，%USERPROFILE%\Desktop 可能是空的。
		for _, envKey := range []string{"OneDrive", "OneDriveConsumer", "OneDriveCommercial"} {
			if od := strings.TrimSpace(getenv(envKey)); od != "" {
				add(filepath.Join(od, "Desktop"))
				add(filepath.Join(od, "桌面"))
			}
		}
		add(filepath.Join(home, "OneDrive", "Desktop"))
		add(filepath.Join(home, "OneDrive", "桌面"))
		add(filepath.Join(home, "Desktop"))
	} else {
		add(filepath.Join(home, "Desktop"))
	}
	return cands
}

func saveKeyToDesktop(privPEM, pubLine string) string {
	home, err := os.UserHomeDir()
	if err != nil || home == "" {
		return ""
	}
	base := home
	for _, cand := range desktopKeyDirCandidates(home, runtime.GOOS, os.Getenv) {
		if isDir(cand) {
			base = cand
			break
		}
	}
	outDir := filepath.Join(base, "途锐无线SSH密钥")
	if err := os.MkdirAll(outDir, 0o700); err != nil {
		return ""
	}
	privPath := filepath.Join(outDir, "touareg_ed25519")
	pubPath := filepath.Join(outDir, "touareg_ed25519.pub")
	guidePath := filepath.Join(outDir, "无线连接说明.txt")

	type stagedFile struct {
		tmp  string
		dst  string
		data []byte
		perm os.FileMode
	}
	files := []stagedFile{
		{tmp: privPath + ".tmp", dst: privPath, data: []byte(privPEM), perm: 0o600},
		{tmp: pubPath + ".tmp", dst: pubPath, data: []byte(pubLine), perm: 0o644},
		{tmp: guidePath + ".tmp", dst: guidePath, data: []byte(buildWifiGuide(outDir)), perm: 0o644},
	}
	cleanup := func() {
		for _, f := range files {
			_ = os.Remove(f.tmp)
		}
	}
	// 先全部写入临时文件再逐个替换，避免写到一半失败留下私钥与公钥错配的半成品
	for _, f := range files {
		if err := os.WriteFile(f.tmp, f.data, f.perm); err != nil {
			cleanup()
			return ""
		}
	}
	for _, f := range files {
		if err := os.Rename(f.tmp, f.dst); err != nil {
			cleanup()
			return ""
		}
	}
	return outDir
}

func buildWifiGuide(keyDir string) string {
	keyFile := "touareg_ed25519"
	if keyDir != "" {
		keyFile = filepath.Join(keyDir, "touareg_ed25519")
	}
	return fmt.Sprintf(`【途锐 MH2p 手机无线控制台与临时 SSH 连接】

停车后连接无线 CarPlay，用 Safari 打开 http://touareg.local:8080 或 http://10.174.189.1:8080。
请输入保存 U 盘时设置的管理口令。忘记时可在电脑上打开本车 U 盘的「改装设置」，进入「手机无线控制台」查看。

【仅供本车车主使用】
登录私钥文件为 %s
请只在自己信任的电脑上保管，留意桌面是否与云盘同步。U 盘还可能含有车机主机密钥、管理口令、热点密码和车辆备份。
不要把私钥、密钥目录、口令或完整 U 盘发给任何人，也不要上传到 AI、群聊或公开仓库。

【需要电脑调试时】
1. 在控制台「设置 → 高级与排障」配置备用热点，按需点「临时开热点 / SSH（30 分钟）」。
2. 让电脑和车机连接同一受信任热点。用本机 SSH 客户端选择上述登录私钥，主机 touareg.local，端口 2012，用户名 root。
3. 调试结束后在控制台关闭临时连接。日常使用控制台无需开启 SSH。

【反馈故障时】
新版「设置」首行可下载诊断包，v25.3 在「设置 → 高级与排障」。先在本机检查，只分享与故障有关、已删除个人信息的几行。
请去掉车架号、姓名、路名、位置、网络名称、语音内容和凭据。不要上传原始日志或备份。
`, keyFile)
}

func (p pkg) writeWifi(w wifiReq) ([]string, wifiApplyOut, error) {
	var logs []string
	var out wifiApplyOut
	dir := p.wifiUpdateDir()
	if err := os.MkdirAll(dir, 0o755); err != nil {
		return nil, out, err
	}
	nets := cleanWifiNets(w.Networks)
	pin := strings.TrimSpace(w.Pin)

	if err := writeFileSync(filepath.Join(dir, "web.pin"), []byte(pin+"\n"), 0o600); err != nil {
		return nil, out, err
	}
	if len(nets) > 0 {
		if err := writeFileSync(filepath.Join(dir, "wpa.conf"), []byte(buildWpaConf(nets)), 0o600); err != nil {
			return nil, out, err
		}
		logs = append(logs, fmt.Sprintf("已写入 %d 个备用热点，管理口令请在无线控制台设置中查看", len(nets)))
	} else {
		if err := os.Remove(filepath.Join(dir, "wpa.conf")); err != nil && !os.IsNotExist(err) {
			return nil, out, err
		}
		logs = append(logs, "已设置 CarPlay 直连模式，管理口令请在无线控制台设置中查看")
	}
	autoBcm2Path := filepath.Join(dir, "auto_bcm2")
	noAutoBcm2Path := filepath.Join(dir, "no_auto_bcm2")
	if w.AutoBcm2 && len(nets) > 0 {
		if err := writeFileSync(autoBcm2Path, []byte("1\n"), 0o644); err != nil {
			return logs, out, err
		}
		_ = os.Remove(noAutoBcm2Path)
		logs = append(logs, "热点连接模式：开机自动连手机热点（旧版常开模式，插 SIM 卡不受影响）")
	} else {
		_ = os.Remove(autoBcm2Path)
		if err := writeFileSync(noAutoBcm2Path, []byte("1\n"), 0o644); err != nil {
			return logs, out, err
		}
	}

	akPath := filepath.Join(dir, "authorized_keys")
	hkPath := filepath.Join(dir, "ssh_host_ed25519_key")
	hkPubPath := filepath.Join(dir, "ssh_host_ed25519_key.pub")
	noSSHPath := filepath.Join(dir, "no_ssh")

	if !w.EnableSSH {
		if err := writeFileSync(noSSHPath, nil, 0o644); err != nil {
			return logs, out, err
		}
		_ = os.Remove(akPath)
		_ = os.Remove(hkPath)
		_ = os.Remove(hkPubPath)
		logs = append(logs, "无线开发终端（端口 2012）：关闭（仅开启 8080 网页控制台）")
		return logs, out, nil
	}

	_ = os.Remove(noSSHPath)
	if !isFile(hkPath) {
		hPriv, hPub, err := genEd25519OpenSSH("mh2p-host")
		if err != nil {
			return logs, out, fmt.Errorf("生成车机主机密钥失败：%v", err)
		}
		if err := writeFileSync(hkPath, []byte(hPriv), 0o600); err != nil {
			return logs, out, err
		}
		if err := writeFileSync(hkPubPath, []byte(hPub), 0o644); err != nil {
			return logs, out, err
		}
	}

	if !isFile(akPath) || w.RegenKey {
		uPriv, uPub, err := genEd25519OpenSSH("touareg-owner")
		if err != nil {
			return logs, out, fmt.Errorf("生成登录密钥对失败：%v", err)
		}
		if err := writeFileSync(akPath, []byte(uPub), 0o600); err != nil {
			return logs, out, err
		}
		savedDir := saveKeyToDesktop(uPriv, uPub)
		out.KeySavedDir = savedDir
		out.PrivKeyText = uPriv
		out.GuideText = buildWifiGuide(savedDir)
		if savedDir != "" {
			logs = append(logs, "无线开发终端（端口 2012）：开启，专属私钥已存到电脑「"+savedDir+"」（U 盘含车机主机密钥，请勿外传）")
		} else {
			logs = append(logs, "无线开发终端（端口 2012）：开启，请点击下方按钮下载专属私钥文件")
		}
	} else {
		logs = append(logs, "无线开发终端（端口 2012）：开启（保留 U 盘已配置的专属公钥）")
	}
	return logs, out, nil
}
