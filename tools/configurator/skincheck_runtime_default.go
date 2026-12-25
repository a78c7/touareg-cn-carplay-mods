// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
// Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md

//go:build !race

package main

import "github.com/tetratelabs/wazero"

// 正式构建与常规单测均使用解释器引擎（非 JIT），避免未签名 Mac/Windows 可执行文件申请 RWX / MAP_JIT 可执行内存页。
func skinCheckRuntimeConfig() wazero.RuntimeConfig {
	return wazero.NewRuntimeConfigInterpreter()
}
