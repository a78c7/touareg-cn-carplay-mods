// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
// Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md

package main

// 皮肤体检：保存前用车机同一份沙盒代码（skincheck/skincheck.wasm）真正跑一遍皮肤。
// 网页保存、CLI --deploy-theme、--verify 都经过 validateV23，因此共用这一道检查。

import (
	"context"
	_ "embed"
	"errors"
	"fmt"
	"strings"
	"sync"
	"time"

	"github.com/tetratelabs/wazero"
	"github.com/tetratelabs/wazero/imports/wasi_snapshot_preview1"
)

// Embedded skincheck.wasm is separately licensed under CC BY-NC-SA 4.0 without Additional Terms
// (see docs/licenses/LICENSE.ADDITIONAL-TERMS.md and docs/licenses/THIRD_PARTY_NOTICES.md).
//
//go:embed skincheck/skincheck.wasm
var skinCheckWasm []byte

// 错误说明里，这一行之后是给 AI 的内容；网页据此拆出「复制给 AI」按钮。
const skinAIMark = "【发给 AI 的说明】"

const skinCheckTimeout = 90 * time.Second

// 编译一次、反复使用；每次体检仍是全新的实例，互不影响。
var skinCompiled = wazero.NewCompilationCache()

type skinResult struct {
	Code, Detail, Line, Theme, Scene string
	Count                            int
	Warns                            []skinResult
}

var skinCache struct {
	sync.Mutex
	code string
	err  error
	ok   bool
}

// checkSkin 返回 nil 表示通过。同一份皮肤在一次保存中会被校验多次，缓存最近一次结论。
func checkSkin(code string) error {
	skinCache.Lock()
	defer skinCache.Unlock()
	if skinCache.ok && skinCache.code == code {
		return skinCache.err
	}
	res, err := runSkinCheck(code)
	if err != nil {
		return fmt.Errorf("皮肤体检程序没能跑起来，这个皮肤没有保存：%v", err)
	}
	skinCache.code, skinCache.err, skinCache.ok = code, res.toError(code), true
	return skinCache.err
}

// carClock 是按执行量走的时钟，结论不受电脑快慢影响。QuickJS 每执行约 1 万次循环或调用
// 查一次表，这里每查一次算 1 毫秒，所以车机的单帧 80 毫秒上限约等于 80 万次循环。
// 这是对车机算力的粗略估计，用来拦死循环，不代表实车帧率。
func carClock() func() int64 {
	var ns int64
	return func() int64 {
		ns += int64(time.Millisecond)
		return ns
	}
}

func runSkinCheck(code string) (skinResult, error) {
	var res skinResult
	ctx, cancel := context.WithTimeout(context.Background(), skinCheckTimeout)
	defer cancel()
	// 默认（!race）使用解释器引擎，避免未签名 Mac/Windows 二进制分配 RWX / MAP_JIT 内存页；仅 -race 单测切编译引擎防超时。
	rt := wazero.NewRuntimeWithConfig(ctx, skinCheckRuntimeConfig().WithCompilationCache(skinCompiled).WithCloseOnContextDone(true).WithMemoryLimitPages(1024))
	defer rt.Close(context.Background())
	if _, err := wasi_snapshot_preview1.Instantiate(ctx, rt); err != nil {
		return res, err
	}
	// 只给时钟，不给文件、网络和环境变量。
	mod, err := rt.InstantiateWithConfig(ctx, skinCheckWasm,
		wazero.NewModuleConfig().WithStartFunctions("_initialize").WithSysWalltime().WithNanotime(carClock(), 1000))
	if err != nil {
		return res, err
	}
	p, err := mod.ExportedFunction("skin_alloc").Call(ctx, uint64(len(code)))
	if err != nil {
		return res, err
	}
	if p[0] == 0 || !mod.Memory().Write(uint32(p[0]), []byte(code)) {
		return res, errors.New("内存不足")
	}
	out, err := mod.ExportedFunction("skin_check").Call(ctx, p[0], uint64(len(code)))
	if err != nil {
		if ctx.Err() != nil {
			return skinResult{Code: "TIMEOUT", Detail: "total"}, nil
		}
		if strings.Contains(err.Error(), "stack overflow") {
			return skinResult{Code: "RECURSION"}, nil
		}
		return res, err
	}
	raw, ok := mod.Memory().Read(uint32(out[0]), 4096)
	if !ok {
		return res, errors.New("读取结果失败")
	}
	text := string(raw)
	if i := strings.IndexByte(text, 0); i >= 0 {
		text = text[:i]
	}
	lines := strings.Split(strings.ToValidUTF8(text, ""), "\n")
	res.Code = lines[0]
	for _, l := range lines[1:] {
		k, v, _ := strings.Cut(l, "=")
		switch k {
		case "warn":
			if f := strings.SplitN(v, "\t", 5); len(f) == 5 {
				res.Warns = append(res.Warns, skinResult{Code: f[0], Line: f[1], Theme: f[2], Scene: f[3], Detail: f[4]})
			}
		case "count":
			fmt.Sscan(v, &res.Count)
		case "detail":
			res.Detail = v
		case "line":
			res.Line = v
		case "theme":
			res.Theme = v
		case "scene":
			res.Scene = v
		}
	}
	if res.Code == "" || res.Code == "INTERNAL" {
		return res, errors.New("体检结果异常")
	}
	return res, nil
}

// skinIssue 是体检结论。Hard 表示车上跑不起来或画面明显坏掉，必须修；否则只是警告，车主确认后可以继续。
type skinIssue struct {
	Hard bool
	text string
}

func (e *skinIssue) Error() string { return e.text }

// brief 是去掉「发给 AI」部分的短说明。
func (e *skinIssue) brief() string {
	s, _, _ := strings.Cut(e.text, "\n\n"+skinAIMark)
	return s
}

func (r skinResult) toError(code string) error {
	if r.Code == "OK" && len(r.Warns) == 0 {
		return nil
	}
	list, hard := r.Warns, false
	if r.Code != "OK" {
		r.Warns = nil
		list, hard = []skinResult{r}, true
	}
	var human, ai strings.Builder
	for _, x := range list {
		what, fix := x.explain()
		// 行号落在文件之外，说明是沙盒自己追加的收尾代码，不给车主看。
		var n int
		where := ""
		if fmt.Sscan(x.Line, &n); n > 0 && n <= strings.Count(code, "\n")+1 {
			where = fmt.Sprintf("第 %d 行", n)
		}
		if x.Theme != "" && r.Count > 1 {
			where = "「" + x.Theme + "」" + where
		}
		human.WriteString("\n问题：" + what)
		ai.WriteString("- 问题：" + what + "\n")
		if where != "" {
			human.WriteString("\n位置：" + where)
			ai.WriteString("  位置：" + where + "\n")
		}
		if x.Scene != "" {
			human.WriteString("\n出现时机：" + x.Scene)
			ai.WriteString("  模拟场景：" + x.Scene + "\n")
		}
		human.WriteString("\n")
		ai.WriteString("  改法：" + fix + "\n")
	}
	head := "皮肤体检没通过，没有保存到 U 盘。"
	if !hard {
		head = "皮肤能运行，但有下面的问题，还没有保存。可以先改好，也可以确认后继续保存。"
	}
	return &skinIssue{Hard: hard, text: head + "\n" + strings.TrimSpace(human.String()) + "\n\n" + skinAIMark + "\n" +
		"我的途锐仪表皮肤 my_theme.js 在「改装设置」的皮肤体检里发现了问题，请修好后把完整文件发给我。\n" + ai.String() +
		"- 只改出错的地方，其他画面保持不变。规则以 THEME_API_SPEC.md 为准，不要使用里面没有的字段和方法。"}
}

func (r skinResult) explain() (what, fix string) {
	switch r.Code {
	case "LOAD":
		if strings.Contains(r.Detail, "render") {
			return "找不到能用的画面函数（" + r.Detail + "）", "按规范定义 THEME 加 render(ctx, bus, state)，或者 THEMES 数组，每一套都要有 render。"
		}
		return "代码加载不了，多半是语法错误（" + r.Detail + "）", "修正语法。文件里只能有 JavaScript 代码，不要带 ``` 标记或说明文字。"
	case "RUNTIME":
		return "运行时报错（" + r.Detail + "）", "核对这一行用到的 bus 字段和 ctx 方法，必须是规范里列出的名字。数据没来时先看 bus.ready。"
	case "TIMEOUT":
		if r.Detail == "load" {
			return "加载时卡死，多半是写了停不下来的循环", "去掉顶层代码里的死循环或过重的计算。"
		}
		return "画一帧的时间太长，多半是写了停不下来的循环", "检查 render 里的 while / for 循环，保证能结束，单帧控制在 10 毫秒内。"
	case "MEMORY":
		return "占用内存超过车机上限 4 MB", "不要在 render 里不断往数组或 state 里加东西，保存历史数据时要限制长度。"
	case "LEAK":
		return "内存只涨不降，在车上开大约 " + r.Detail + " 分钟就会超过 4 MB 上限", "找出每帧都在增加的数组或对象，限制长度，例如超过 200 项就删掉最旧的。"
	case "RECURSION":
		return "函数一直在调用自己，停不下来", "检查递归函数，加上结束条件。"
	case "BAD_TEXT":
		return "仪表上会显示「" + r.Detail + "」这样的错误文字", "多半是数据名写错。核对 bus 字段名，数据没来时显示「--」。"
	case "BAD_NUMBER":
		return "有位置、大小或数值算出来不是有效数字，图形会画错地方", "多半是数据名写错，或者除以了 0。核对这一行用到的 bus 字段名。"
	case "SMALL_TEXT":
		size, text, _ := strings.Cut(r.Detail, "|")
		return "文字「" + text + "」只有 " + size + " 号，开车时看不清", "所有文字的 size 至少 24，标签建议 26 到 32，主要数字建议 64 到 96。"
	case "HIDDEN":
		return r.Detail + "有一半以上被原车画面挡住，或者画到了屏幕外", "把它移进安全区：左右框 x=5..300 或 x=1620..1915，中间 x=312..1608，都用 y=200..508。bus.sys.acc 为 true 时，还要避开 x=760..1160、y=495 以下。"
	case "BLANK":
		if r.Detail == "partial" {
			return "在部分场景下画面是空的（除底色外没有内容）", "如果这是刻意只在连 CarPlay 或播放音乐时显示的皮肤，可以确认继续保存；否则请在 bus.sys.mapLive 为 false 或未播放音乐时也画出车速等基础信息。"
		}
		return "画面是空的，除了底色什么都没有", "每种状态都要画出内容。bus.sys.mapLive 为 false 时没有地图，要自己画车速等信息。"
	case "SHADER_BIG":
		return "光效代码 shader 超过 8 KB，车机不会显示", "精简 shader，控制在 8 KB 以内。"
	}
	return "未知问题（" + r.Code + " " + r.Detail + "）", "请对照 THEME_API_SPEC.md 逐项检查。"
}
