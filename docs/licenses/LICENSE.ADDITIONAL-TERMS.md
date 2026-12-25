# touareg-cn-carplay-mods 附加条款 / Additional Terms

Required Notice: Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)

Required Notice: Original components in this repository are licensed under the PolyForm Noncommercial License 1.0.0 (`LICENSE`) with the Additional Terms in `LICENSE.ADDITIONAL-TERMS.md`. Any commercial use, reselling, paid installation service, or commercial bundling is strictly prohibited.

---

## 中文

### 适用范围

本条款自 **v22.0** 起适用于本仓库中标为「PolyForm Noncommercial 1.0.0 + 附加条款」的全部独立原创代码、编译产物、配置器、离线预览器、快捷指令、安装脚本与发布包（以下统称「本软件」），包括但不限于 `src/hud-java`、`src/popup-filter-java`、`src/cluster-probe`（含独立重写的 `wired/cl_wired*.c`）、`src/clusterd`、`src/touareg_netd`、`src/vhpatch`、`src/carlife`、`src/voice-climate`（含 `VWVoiceClimate.jar`、`vw_homekit`、快捷指令生成脚本及随包提供的 `.shortcut` 快捷指令）、`src/common`、`tools/`（含桌面配置器 Go 源码、离线预览器及 `ultra_dual_theme.js` / `vinyl_music_theme.js` 等原创皮肤模板，**不含下文第三条第 1 款明确豁免的 `tools/configurator/skincheck/`**）及全部 `VW_*` 模块脚本（含 `VW_VoiceClimate`）。

本软件按 PolyForm Noncommercial License 1.0.0（全文见根目录 `LICENSE`）授权，并附加以下条款。附加条款与 PolyForm 通用条款不一致时，以本附加条款为准。

### 一、严禁任何形式的商用、售卖与付费代刷

任何人或机构均不得将本软件用于任何商业或营利目的，包括但不限于：

1. 直接或间接出售本软件、U 盘刷机包、OTA 升级包、修改版或包含本软件的任何合集；
2. 以付费下载、积分兑换、VIP 会员、付费群门槛、付费代刷、付费远程/上门刷机、激活码、授权码、加密锁等任何形式收取费用；
3. 将本软件作为赠品、附带软件或卖点，用于捆绑抬高 U 盘、刷机线、无线盒子、改装件或其他商品/服务的价格；
4. 抹去、篡改、遮挡或绕过本软件内置的作者署名、免费开源声明、GitHub 官方地址与许可文件。

### 二、非商业免费分享要求

个人车主之间无偿免费分享本软件时，必须同时满足以下条件：

1. 保持完全免费，不得附加任何隐性收费或引流变现；
2. 保留完整的官方仓库地址（`https://github.com/a78c7/touareg-cn-carplay-mods`）以及 `LICENSE`、`LICENSE.ADDITIONAL-TERMS.md` 与 `LICENSES/` 文件；
3. 不得冒充作者或官方授权渠道，不得删改配置器、网页控制台、日志或文档中的免费开源声明。

### 三、其他

1. 基于 `fifthBro/mh2p-cluster` 改编的 `src/cl_render/` 整体代码及其编译产物 `cl_render`，以及引用 `src/cl_render/v23_sandbox.h` 的 `tools/configurator/skincheck/`（含 `skincheck.c` 及其编译产物 `skincheck.wasm`，即使经 `//go:embed` 作为聚合组件随桌面配置器一并打包分发，亦单独适用原许可），统一适用 **CC BY-NC-SA 4.0**，**不叠加本附加条款**（`src/common/*.h` 在随 `cl_render` 编译分发时同步按 CC BY-NC-SA 4.0 双许可授权；内嵌的 `dash_font.h` 遵循 SIL OFL 1.1、`stb_truetype.h` 与 `stb_image.h` 遵循 Public Domain / MIT、`quickjs/` 遵循 MIT；编译 `skincheck.wasm` 静态链入的 `wasi-libc` 遵循 Apache-2.0 WITH LLVM-exception / MIT (`musl`) / BSD-2-Clause (`cloudlibc`)，LLVM `compiler-rt` 遵循 Apache-2.0 WITH LLVM-exception）；`src/voice-climate/vw_homekit/third_party/` 内嵌的 `Monocypher` 遵循 BSD-2-Clause / CC0-1.0；其余第三方组件（如 `LawPaul/MH2p_SD_ModKit`、`fifthBro/mh2p-cluster`、`Noto Sans CJK`、`stb`、`zlib`、`TweetNaCl`、`QuickJS`、`Monocypher`、`wazero`、`wasi-libc`、`LLVM compiler-rt` 等）均各自保留原许可证，详见 `LICENSES/THIRD_PARTY_NOTICES.md` 与 `LICENSES/wasi-libc_LLVM_NOTICE.txt`。
2. `docs/` 技术文档文字继续允许按 **CC BY-SA 4.0** 署名并相同方式共享。
3. 本条款不影响此前历史版本在发布时已授予的许可。
4. 中英文文本如有歧义，以中文版本为准。

---

## English

### Scope

Effective from **v22.0**, these Additional Terms apply to all independent original source code, compiled binaries, desktop configurator, offline previewer, shortcuts, installation scripts, and release packages in `a78c7/touareg-cn-carplay-mods` ("the Software") — including without limitation `src/hud-java`, `src/popup-filter-java`, `src/cluster-probe` (including the independently rewritten `wired/cl_wired*.c`), `src/clusterd`, `src/touareg_netd`, `src/vhpatch`, `src/carlife`, `src/voice-climate` (including `VWVoiceClimate.jar`, `vw_homekit`, shortcut generator scripts, and bundled `.shortcut` files), `src/common`, `tools/` (desktop configurator Go sources, offline previewer, and original theme templates including `ultra_dual_theme.js` and `vinyl_music_theme.js`, **excluding `tools/configurator/skincheck/` as carved out in Section 3.1 below**), and all `VW_*` module scripts (including `VW_VoiceClimate`) — licensed under the PolyForm Noncommercial License 1.0.0 (`LICENSE`). Where these Additional Terms conflict with the PolyForm Noncommercial License 1.0.0, these Additional Terms prevail.

### 1. Strict Prohibition on Commercial Use, Selling, and Paid Installation

No individual or entity may use the Software for any commercial or for-profit purpose, including but not limited to:

1. Selling the Software, USB flash packages, OTA update packages, modified builds, or any bundle containing the Software;
2. Charging fees in any form — including paid downloads, points/credits, VIP memberships, paid groups, paid on-site or remote flashing/installation services, activation codes, or license keys;
3. Bundling the Software as a selling point or "free bonus" to inflate the price of USB drives, cables, dongles, hardware, or other goods/services;
4. Removing, obscuring, or altering the built-in free/open-source notices, official repository URL, author attribution, or license files.

### 2. Conditions for Free Non-Commercial Sharing

When sharing the Software free of charge among individual vehicle owners, you must:

1. Keep it strictly free with no hidden fees or commercial monetization;
2. Preserve the official repository URL (`https://github.com/a78c7/touareg-cn-carplay-mods`) together with `LICENSE`, `LICENSE.ADDITIONAL-TERMS.md`, and `LICENSES/`;
3. Never impersonate the author or remove/modify any copyright or free-software notices.

### 3. Miscellaneous

1. The adapted `src/cl_render/` codebase derived from `fifthBro/mh2p-cluster` and its compiled binary `cl_render`, as well as `tools/configurator/skincheck/` (`skincheck.c` and its compiled WebAssembly module `skincheck.wasm`, which includes `src/cl_render/v23_sandbox.h` and remains separately licensed as a bundled Collection component even when packaged via `//go:embed` inside the desktop configurator), are licensed under **CC BY-NC-SA 4.0** without imposing these Additional Terms (shared headers in `src/common/*.h` are dual-licensed under CC BY-NC-SA 4.0 when compiled into `cl_render`; embedded third-party files retain their original licenses: `dash_font.h` under SIL OFL 1.1, `stb_truetype.h` and `stb_image.h` under Public Domain / MIT, `quickjs/` under MIT, `wasi-libc` statically linked into `skincheck.wasm` under Apache-2.0 WITH LLVM-exception / MIT (`musl`) / BSD-2-Clause (`cloudlibc`), and LLVM `compiler-rt` under Apache-2.0 WITH LLVM-exception). Embedded `Monocypher` files under `src/voice-climate/vw_homekit/third_party/` retain their upstream BSD-2-Clause / CC0-1.0 dual license. All other third-party components (including `LawPaul/MH2p_SD_ModKit`, `fifthBro/mh2p-cluster`, `Noto Sans CJK`, `stb`, `zlib`, `TweetNaCl`, `QuickJS`, `Monocypher`, `wazero`, `wasi-libc`, and `LLVM compiler-rt`) retain their respective upstream licenses as documented in `LICENSES/THIRD_PARTY_NOTICES.md` and `LICENSES/wasi-libc_LLVM_NOTICE.txt`.
2. Documentation text under `docs/` remains additionally available under **CC BY-SA 4.0**.
3. In case of discrepancy between Chinese and English versions, the Chinese text governs.
