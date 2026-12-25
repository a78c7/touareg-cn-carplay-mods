// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
package main

import (
	"encoding/json"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strings"
	"testing"
)

func seedPayload(t *testing.T, root string) {
	t.Helper()
	seed := func(name string) {
		path := filepath.Join(root, name)
		if isFile(path) {
			return
		}
		if err := os.MkdirAll(filepath.Dir(path), 0755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(path, []byte("sample"), 0644); err != nil {
			t.Fatal(err)
		}
	}
	seed("smartphone_env.awk")
	seed(filepath.Join("Mods", bootGuardDir, "Update", "install.sh"))
	for _, s := range modkitFiles {
		seed(s)
	}
	for _, f := range features {
		for _, d := range f.Dirs {
			for _, act := range []string{"install", "uninstall"} {
				for _, file := range requiredFiles(d, act) {
					seed(filepath.Join(parkDir, d, file))
				}
			}
		}
	}
}
func TestUSBLayout(t *testing.T) {
	p := pkg{Root: makeFakeUSB(t)}
	if e := p.switchLayout("pending"); e != nil {
		t.Fatal(e)
	}
	if p.verify().OK || checkRoot(p.Root) != nil {
		t.Fatal("pending state invalid")
	}
	if runCLI([]string{"--root", p.Root, "--preset", "driver"}) != 0 || !p.verify().OK {
		t.Fatal("first save")
	}
	if _, e := p.setUsbMode("record"); e != nil {
		t.Fatal(e)
	}
	if runCLI([]string{"--root", p.Root, "--preset", "driver"}) == 0 {
		t.Fatal("wrote in record mode")
	}
	if _, e := p.setUsbMode("flash"); e != nil || p.usbMode() != "pending" {
		t.Fatal("reactivated without review")
	}
	if e := os.Mkdir(p.path("Data"), 0755); e != nil {
		t.Fatal(e)
	}
	if _, e := p.setUsbMode("record"); e == nil || checkRoot(p.Root) == nil {
		t.Fatal("mixed layout accepted")
	}
}
func TestConflictingPlans(t *testing.T) {
	p := pkg{Root: makeFakeUSB(t)}
	for _, args := range [][]string{{"--install", "cluster", "--uninstall", "hud"}, {"--install", "wifi", "--skip", "wifi"}, {"--uninstall", "hud"}, {"--vinyl-skin", "on", "--skip", "cluster"}} {
		if runCLI(append([]string{"--root", p.Root}, args...)) == 0 || p.usbMode() != "flash" {
			t.Fatal(args)
		}
	}
	if e := os.WriteFile(p.path(parkDir, "VW_HUD_1_RouteGuidance", "Update", "install.sh"), nil, 0644); e != nil {
		t.Fatal(e)
	}
	if e := p.beginUpdate(map[string]string{"hud": "install"}); e == nil {
		t.Fatal("accepted truncated module")
	}
	if e := os.Mkdir(p.path("Mods", "VW_ShopAudit"), 0755); e != nil {
		t.Fatal(e)
	}
	if e := p.beginUpdate(nil); e == nil || !strings.Contains(e.Error(), "体检") {
		t.Fatal(e)
	}
}

func TestWriteFailureLeavesNoFlashTrigger(t *testing.T) {
	p := pkg{Root: makeFakeUSB(t)}
	if err := os.Mkdir(p.path(parkDir, "VW_WiFi_Dev", "Update", "web.pin"), 0755); err != nil {
		t.Fatal(err)
	}
	req := applyReq{Features: allSkipFeatures(), Dash: defaultDash(), Wifi: wifiReq{Pin: "123456"}}
	req.Features["wifi"] = "install"
	if _, _, e := p.apply(req); e == nil || p.usbMode() != "pending" || p.verify().OK {
		t.Fatal("write failure did not disable flash")
	}
	if err := os.Remove(p.path("Mods", "VW_WiFi_Dev", "Update", "web.pin")); err != nil {
		t.Fatal(err)
	}
	logs, _, e := p.apply(req)
	if e != nil || !p.verify().OK || strings.Contains(strings.Join(logs, " "), "123456") {
		t.Fatalf("retry failed or exposed PIN: %v", e)
	}
}

func TestShippedLayout(t *testing.T) {
	p := pkg{Root: filepath.Join("..", "..", "USB")}
	for _, action := range []string{"install", "uninstall"} {
		want := map[string]string{}
		for _, f := range features {
			want[f.ID] = action
		}
		if err := p.checkPlan(want); err != nil {
			t.Fatal(err)
		}
	}
}

func TestSlot97Ownership(t *testing.T) {
	if _, e := exec.LookPath("awk"); e != nil {
		t.Skip(e)
	}
	b, e := os.ReadFile("../../USB/未选模块/VW_HUD_2_ClusterNav/Update/uninstall.sh")
	if e != nil {
		t.Fatal(e)
	}
	m := regexp.MustCompile("(?s)OWN_97=\\$\\(awk [^']+'(.*?)' \"\\$B\"\\)").FindSubmatch(b)
	if len(m) != 2 {
		t.Fatal("missing owner check")
	}
	good := "Bundle.Name.97 = VWClusterNav\r\nBundle.Activator.97 = vwcn.Activator\r\n"
	for input, want := range map[string]string{good: "1", "": "0", strings.Replace(good, "VWClusterNav", "Unknown", 1): "0", good + good: "0", good + "Bundle.Name.97=Other\n": "0"} {
		cmd := exec.Command("awk", "-v", "bid=97", "-v", "bname=VWClusterNav", "-v", "bact=vwcn.Activator", string(m[1]))
		cmd.Stdin = strings.NewReader(input)
		b, e := cmd.CombinedOutput()
		if e != nil || strings.TrimSpace(string(b)) != want {
			t.Fatalf("%s => %s (%v)", input, b, e)
		}
	}
}

func TestSharedConfigurationScopes(t *testing.T) {
	if _, e := exec.LookPath("awk"); e != nil {
		t.Skip(e)
	}
	edit := func(s, mod, op string, ok bool) string {
		t.Helper()
		cmd := exec.Command("awk", "-v", "mod="+mod, "-v", "op="+op, "-f", "../../USB/smartphone_env.awk")
		cmd.Stdin = strings.NewReader(s)
		out, e := cmd.CombinedOutput()
		if ok != (e == nil) || ok && !json.Valid(out) {
			t.Fatalf("unexpected %s/%s outcome %v %s", mod, op, e, out)
		}
		return string(out)
	}
	src := "{\"carplay\": {\"envs\":[]}, \"carlife\":{\"envs\":[\"A=b,c\"]}, \"other\":{\"envs\":[\"X=1\"]}}\n"
	hud := edit(src, "hud", "add", true)
	if !strings.Contains(hud, "dio_cluster.so") || edit(hud, "hud", "add", true) != hud {
		t.Fatal("non-idempotent HUD")
	}
	both := edit(edit(hud, "cluster", "add", true), "life", "add", true)
	if !strings.Contains(both, "cl_probe.so") || !strings.Contains(both, "carlife_probe.so") {
		t.Fatal("missing module")
	}
	if edit(edit(both, "cluster", "remove", true), "life", "remove", true) != hud {
		t.Fatal("other slot changed")
	}
	if edit(edit(both, "hud", "remove", true), "life", "remove", true) != src {
		t.Fatal("did not restore empty envs")
	}
	for _, bad := range []string{`{"carplay":{},"other":{"envs":[]}}`, `{"carplay":{"envs":["LD_PRELOAD=third"]}}`, `{"carplay":{"envs":[],"envs":[]}}`, `{"carplay":{"child":{"envs":[]}}}`} {
		edit(bad, "hud", "add", false)
	}
}

func TestWiFiPendingOTAGuard(t *testing.T) {
	b, err := os.ReadFile("../../USB/未选模块/VW_WiFi_Dev/Update/uninstall.sh")
	if err != nil {
		t.Fatal(err)
	}
	s := string(b)
	guard := strings.Index(s, "if [ -e /mnt/app/eso/bin/apps/.ota_pending ]; then")
	write := strings.Index(s, "mount -uw /mnt/app")
	if guard < 0 || guard >= write || !strings.Contains(s[guard:write], "exit 1\nfi") ||
		!strings.Contains(s[guard:write], "控制台回滚恢复") {
		t.Fatal("unfinished OTA must block uninstall before write access")
	}
	for _, op := range []string{"slay -f touareg_netd", "rm -rf"} {
		if strings.Index(s, op) < write {
			t.Fatal("unsafe uninstall operation before guard", op)
		}
	}
}

func TestBootGuardRequired(t *testing.T) {
	p := pkg{Root: makeFakeUSB(t)}
	if e := os.Rename(p.path("Mods", bootGuardDir), p.path("moved")); e != nil {
		t.Fatal(e)
	}
	if e := p.beginUpdate(map[string]string{"carplay": "install"}); e == nil || !strings.Contains(e.Error(), bootGuardDir) {
		t.Fatalf("flash enabled without the boot guard: %v", e)
	}
}

func TestKeepCarLayoutMarker(t *testing.T) {
	p := pkg{Root: makeFakeUSB(t)}
	if d, _ := p.readDash(); d.KeepCar {
		t.Fatal("kept without a marker")
	}
	d := defaultDash()
	d.KeepCar = true
	if e := p.writeDash(d); e != nil {
		t.Fatal(e)
	}
	a, _ := os.ReadFile(p.dashPath())
	b, _ := os.ReadFile(p.dashKeepPath())
	if got, _ := p.readDash(); !got.KeepCar || string(a) != string(b) {
		t.Fatal("marker not written")
	}
	if e := os.WriteFile(p.dashPath(), append(a, []byte("alpha=99\n")...), 0644); e != nil {
		t.Fatal(e)
	}
	if got, _ := p.readDash(); got.KeepCar {
		t.Fatal("hand-edited layout would be ignored on the car")
	}
	d.KeepCar = false
	if e := p.writeDash(d); e != nil || isFile(p.dashKeepPath()) {
		t.Fatalf("marker left behind: %v", e)
	}
	if d, _ := (pkg{Root: filepath.Join("..", "..", "USB")}).readDash(); !d.KeepCar {
		t.Fatal("shipped package must keep the layout already on the car")
	}
}
