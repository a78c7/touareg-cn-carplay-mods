// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0

package main

import (
	"bytes"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func skinWith(body string) string {
	return "const THEME = { id: \"t\", name: \"测试\" };\nfunction render(ctx, bus, state) {\n  ctx.clear(8, 12, 18, 1);\n  " + body + "\n}\n"
}

const skinOKText = `ctx.text("车速", 960, 340, { size: 40, align: "center" });`

func TestSkinCheckRejects(t *testing.T) {
	cases := []struct {
		name, code, want, line string
		hard                   bool
	}{
		{"语法错", skinWith(`ctx.text("a", 960, 340, { size: 72);`), "LOAD", "4", true},
		{"带 markdown 标记", "```js\n" + skinWith(skinOKText) + "```\n", "LOAD", "", true},
		{"没有画面函数", `const THEME = { id: "a" }; // render`, "LOAD", "", true},
		{"数据名写错直接显示", skinWith(`ctx.text(bus.speedKmh + " km/h", 960, 340, { size: 72 });`), "BAD_TEXT", "4", true},
		{"数据名写错后取整", skinWith(`ctx.text(Math.round(bus.oilTemp) + "°C", 960, 340, { size: 72 });`), "BAD_TEXT", "4", true},
		{"除零算出 Infinity", skinWith(`ctx.text((1 / 0) + " km/h", 960, 340, { size: 72 });`), "BAD_TEXT", "4", true},
		{"数据名写错用于长度", skinWith(skinOKText + ` ctx.rect(400, 300, bus.oilTemp * 2, 20, { fill: "#fff" });`), "BAD_NUMBER", "4", false},
		{"对不存在的字段取小数", skinWith(`ctx.text(bus.oilTemp.toFixed(0), 960, 340, { size: 72 });`), "RUNTIME", "4", true},
		{"不存在的画笔", skinWith(`ctx.fillText("a", 960, 340);`), "RUNTIME", "4", true},
		{"画面里死循环", skinWith(`while (true) {}`), "TIMEOUT", "", true},
		{"加载时死循环", "while (true) {}\n" + skinWith(skinOKText), "TIMEOUT", "", true},
		{"内存很快用完", skinWith(skinOKText + ` state.a = state.a || []; for (let i = 0; i < 20000; i++) state.a.push({ x: i });`), "MEMORY", "", true},
		{"内存慢慢上涨", skinWith(skinOKText + ` state.a = state.a || []; state.a.push(bus.speed);`), "LEAK", "", true},
		{"无限递归", skinWith(`function f(n) { return f(n + 1) + 1; } f(0);`), "RECURSION", "", true},
		{"跑 5 秒后报错", skinWith(skinOKText + ` state.n = (state.n || 0) + 1; if (state.n > 150) bus.foo.bar;`), "RUNTIME", "4", true},
		{"只在倒车时报错", skinWith(skinOKText + ` if (bus.gear === "R") bus.foo.bar;`), "RUNTIME", "4", true},
		{"只在底盘工况触发时报错", skinWith(skinOKText + ` if (bus.cond.esp && bus.cond.brakeHot && bus.cond.gearboxWarn) bus.foo.bar;`), "RUNTIME", "4", true},
		{"只有底色", skinWith(``), "BLANK", "", true},
		{"只有底板", skinWith(`ctx.rect(0, 0, 1920, 639, { fill: "#101b2e" });`), "BLANK", "", true},
		{"断开地图后空白", skinWith(`ctx.drawMap(0, 0, 1920, 639);`), "BLANK", "", false},
		{"只在放歌时显示的皮肤", skinWith(`if (bus.media.active) ctx.text("音乐", 960, 340, { size: 48, align: "center" });`), "BLANK", "", false},
		{"仅画专辑封面无兜底", skinWith(`ctx.drawCover(760, 220, 240, 240, { alpha: 1 });`), "BLANK", "", false},
		{"字太小", skinWith(skinOKText + ` ctx.text("油温 95", 960, 440, { size: 12 });`), "SMALL_TEXT", "4", false},
		{"画在顶部黑栏", skinWith(skinOKText + ` ctx.text("你好", 960, 60, { size: 40 });`), "HIDDEN", "4", false},
		{"压住左下挡位", skinWith(skinOKText + ` ctx.text("油温 95", 60, 590, { size: 40 });`), "HIDDEN", "4", false},
		{"压住底部小路", skinWith(skinOKText + ` ctx.text("油温 95", 960, 620, { size: 40, align: "center" });`), "HIDDEN", "4", false},
		{"开 ACC 时被挡", skinWith(skinOKText + ` ctx.text("油温 95", 960, 550, { size: 40, align: "center" });`), "HIDDEN", "4", false},
		{"画出屏幕右边", skinWith(skinOKText + ` ctx.text("油温 95", 1900, 340, { size: 60 });`), "HIDDEN", "4", false},
		{"光效代码过长", "const THEME = { id: 't', name: 't', shader: '" + strings.Repeat("x", 9000) + "' };\nfunction render(ctx, bus) { " + skinOKText + " }", "SHADER_BIG", "", false},
	}
	for _, c := range cases {
		c := c
		t.Run(c.name, func(t *testing.T) {
			t.Parallel()
			r, err := runSkinCheck(c.code)
			if err != nil {
				t.Fatal(err)
			}
			err = r.toError(c.code)
			var is *skinIssue
			if !errors.As(err, &is) {
				t.Fatal("应当有结论")
			}
			if len(r.Warns) > 0 {
				r = r.Warns[0]
			}
			if is.Hard != c.hard {
				t.Fatalf("%s hard=%v, want %v", c.want, is.Hard, c.hard)
			}
			if r.Code != c.want || (c.line != "" && r.Line != c.line) {
				t.Fatalf("got %+v, want %s line %s", r, c.want, c.line)
			}
			msg := err.Error()
			if !strings.Contains(msg, skinAIMark) || strings.Contains(msg, "未知问题") {
				t.Fatalf("说明不完整：%s", msg)
			}
			t.Logf("%s", strings.SplitN(msg, "\n\n", 2)[0])
		})
	}
}

func TestSkinCheckAccepts(t *testing.T) {
	cases := map[string]string{
		"普通文字":          skinWith(skinOKText),
		"滑入动画":          skinWith(skinOKText + ` state.x = Math.min(960, (state.x || -300) + 120); ctx.text("欢迎", state.x, 440, { size: 40 });`),
		"有上限的历史曲线":      skinWith(skinOKText + ` state.h = state.h || []; state.h.push(bus.rpm); if (state.h.length > 2500) state.h.shift();`),
		"小号符号":          skinWith(skinOKText + ` ctx.text("●", 960, 440, { size: 14 });`),
		"避开 ACC 后上移":    skinWith(`ctx.text("油温 95", 960, bus.sys.acc ? 470 : 560, { size: 40, align: "center" });`),
		"新语法":           skinWith(`const a = bus.nav?.road ?? "--"; state.k ??= 1; ctx.text(a || "--", 960, 340, { size: 40 });`),
		"品牌词含 Infinity": skinWith(`ctx.text("Infinity Audio", 960, 340, { size: 48, align: "center" });`),
		"底盘工况标志非负":      skinWith(`if (bus.cond.flags < 0) bus.foo.bar; ctx.text(bus.cond.kickdown ? "KICK" : "OK", 960, 340, { size: 48, align: "center" });`),
	}
	for _, dir := range []string{"../preview", "web"} {
		files, _ := filepath.Glob(filepath.Join(dir, "*.js"))
		if len(files) == 0 {
			t.Fatalf("%s 下没有皮肤", dir)
		}
		for _, f := range files {
			b, err := os.ReadFile(f)
			if err != nil {
				t.Fatal(err)
			}
			cases[f] = string(b)
		}
	}
	for name, code := range cases {
		name, code := name, code
		t.Run(name, func(t *testing.T) {
			t.Parallel()
			r, err := runSkinCheck(code)
			if err != nil || r.Code != "OK" || len(r.Warns) > 0 {
				t.Fatalf("误拦：%+v %v", r, err)
			}
		})
	}
}

var (
	skinSoft = skinWith(skinOKText + ` ctx.text("油温 95", 960, 440, { size: 12 });`)
	skinHard = skinWith(`bus.foo.bar;`)
)

func TestSkinWarningsNeedOwnerConsent(t *testing.T) {
	set := func(code string, accept bool) error {
		return validateV23(v23ApplyReq{Enabled: true, ThemeAction: "set", ThemeCode: code, AcceptSkinWarnings: accept})
	}
	if err := set(skinSoft, false); err == nil || !strings.HasPrefix(err.Error(), "皮肤能运行，但") {
		t.Fatalf("字偏小应先提醒：%v", err)
	}
	if err := set(skinSoft, true); err != nil {
		t.Fatalf("车主确认后应放行：%v", err)
	}
	// 小问题在前、真错误在后，不能因为先记了警告就漏掉错误。
	late := skinWith(skinOKText + ` ctx.text("油温 95", 960, 440, { size: 12 }); if (bus.gear === "R") bus.foo.bar;`)
	for _, code := range []string{skinHard, late} {
		var is *skinIssue
		if err := set(code, true); !errors.As(err, &is) || !is.Hard {
			t.Fatalf("真错误不能靠确认放行：%v", err)
		}
	}
}

// U 盘里原有、这次没换的皮肤只提醒，不挡保存、自检和弹出。
func TestKeptThemeOnlyWarns(t *testing.T) {
	for name, code := range map[string]string{"字偏小": skinSoft, "跑不起来": skinHard} {
		root := t.TempDir()
		if err := os.MkdirAll(filepath.Join(root, "Mods", "VW_HUD_3_CarPlayCluster", "Update"), 0o755); err != nil {
			t.Fatal(err)
		}
		p := pkg{Root: root}
		dir := filepath.Join(p.v23Dir(), "themes_user")
		if err := os.MkdirAll(dir, 0o755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(filepath.Join(dir, "my_theme.js"), []byte(code), 0o644); err != nil {
			t.Fatal(err)
		}
		keep := v23ApplyReq{Enabled: true, ThemeAction: "keep"}
		if err := validateV23(keep); err != nil {
			t.Fatalf("%s：不该挡保存：%v", name, err)
		}
		if w := p.keptThemeWarning(keep); !strings.HasPrefix(w, "⚠️") || !strings.Contains(w, "第 4 行") {
			t.Fatalf("%s：应有提醒：%q", name, w)
		}
		if w := p.keptThemeWarning(v23ApplyReq{Enabled: true, ThemeAction: "clear"}); w != "" {
			t.Fatalf("%s：清除皮肤时不用提醒：%q", name, w)
		}
		rep := p.verify()
		if strings.Contains(strings.Join(rep.Errors, ""), "皮肤") || !strings.Contains(strings.Join(rep.Warnings, ""), "⚠️") {
			t.Fatalf("%s：自检应只警告：%+v", name, rep)
		}
	}
}

// 车机沙盒、构建脚本或产物改了却忘记重新生成 WASM，体检结论就会和车上不一致。
// skincheck/sources.sha256 格式（两行，由 skincheck/build.sh 生成）：
//
//	<sha256>  sources
//	<sha256>  skincheck.wasm
func TestSkinCheckWasmMatchesCarSources(t *testing.T) {
	const s = "../../src/cl_render/"
	files := []string{"skincheck/build.sh", "skincheck/skincheck.c", s + "v23_sandbox.h"}
	for _, f := range []string{"cutils.c", "cutils.h", "dtoa.c", "dtoa.h", "libregexp-opcode.h", "libregexp.c", "libregexp.h",
		"libunicode-table.h", "libunicode.c", "libunicode.h", "list.h", "quickjs-atom.h", "quickjs-opcode.h", "quickjs.c", "quickjs.h"} {
		files = append(files, s+"quickjs/"+f)
	}
	h := sha256.New()
	for _, f := range files {
		b, err := os.ReadFile(f)
		if err != nil {
			t.Fatal(err)
		}
		h.Write(bytes.ReplaceAll(b, []byte("\r\n"), []byte("\n")))
	}
	gotSources := hex.EncodeToString(h.Sum(nil))

	wasmBytes, err := os.ReadFile("skincheck/skincheck.wasm")
	if err != nil {
		t.Fatal(err)
	}
	wasmSum := sha256.Sum256(wasmBytes)
	gotWasm := hex.EncodeToString(wasmSum[:])

	raw, err := os.ReadFile("skincheck/sources.sha256")
	if err != nil {
		t.Fatal(err)
	}
	recorded := map[string]string{}
	for _, line := range strings.Split(strings.TrimSpace(string(raw)), "\n") {
		fields := strings.Fields(line)
		if len(fields) == 2 {
			recorded[fields[1]] = fields[0]
		}
	}
	if recorded["sources"] != gotSources || recorded["skincheck.wasm"] != gotWasm {
		t.Fatalf("skincheck.wasm 与源码/构建脚本摘要不一致（sources=%s vs %s, wasm=%s vs %s），请运行 sh tools/configurator/skincheck/build.sh 重新生成",
			gotSources, recorded["sources"], gotWasm, recorded["skincheck.wasm"])
	}
}
