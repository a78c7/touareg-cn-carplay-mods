// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
// Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md

//go:build race

package main

import "github.com/tetratelabs/wazero"

// 仅在 `go test -race` 下切换编译引擎，避免竞态插桩把纯 Go 解释器拖慢 ~5 倍而触发 90 秒体检超时。
func skinCheckRuntimeConfig() wazero.RuntimeConfig {
	return wazero.NewRuntimeConfigCompiler()
}
