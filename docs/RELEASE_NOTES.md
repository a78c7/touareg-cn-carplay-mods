# 版本说明（发布时自动取对应版本的一节作为 Release 说明）

## v25.1

### 车主速览

- **手机 `8080` 上传 `.js` 皮肤防呆升级（再也不用怕忘了开引擎）**：在 `8080 → 运维` 点击 **固化保存** 上传自定义 `.js` 皮肤时，若尚未开启 `v23 皮肤引擎`，系统会自动顺手为您开启并提醒软重启生效；使用 **内存热试跑** 且未开启引擎时，也会醒目提醒需先开启引擎或直接点固化保存，告别“传完没反应却不知道原因”。
- **Siri / 家庭控车新增空气悬挂精准车速护栏 & 后台配对保护**：
  - **空气悬挂最低（装载模式）**：仅在挂 P 挡驻车或车速 `≤ 5 km/h` 时允许开启，行车超速自动拦截提醒（关闭随时放行）；
  - **空气悬挂最高（举升模式）**：保留 D 挡低速越野举升刚需，车速 `≤ 30 km/h` 正常放行、超过 `30 km/h` 代码侧直接拦截（关闭随时放行）；驾驶模式与启停开关继续保持行车随时可调；
  - 保留开箱即用的固定配对码 `202-61-129` 与老用户无损免重配，底层静默新增连续输错配对码的冷却防试错保护（正常配对完全无感）。
- **地图上移调节防超限联动（[#44](https://github.com/a78c7/touareg-cn-carplay-mods/issues/44)）& 白闪诊断更清晰（[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）**：电脑端「改装设置」与手机 `8080` 调「常驻上移 / 开 ACC 上移」时，新增大白话实时余量提示并自动联动防超上限 `90`，彻底杜绝误填超限；`8080` 脱敏诊断包同步补齐低噪显示底层白闪排查关键词。
- **老技术文档全面同步 `v25` 现行架构**：全量清完 `docs/01~08` 与 `docs/reference/` 中过时的旧架构叙述与站内断链，补齐全仓源码统一许可头，并将控车 C/Java 测试全面纳入云端 CI 门禁。
- **升级建议**：
  - **已装 `v22.1+` 和 `8080` 无线控制台、仅更新无线控制台体验的车主**：直接下载 **`touareg-ota-v25.1.tar`** 在 `8080 → 运维` 离线无线升级并软重启即可；
  - **已装或新装「Siri / 家庭控车（99 槽）」且希望获取新版空悬精准车速护栏与后台配对保护，或需要新版桌面「改装设置」的车主**：下载 **`touareg-cn-carplay-mods-v25.1.zip`** 解压到 U 盘刷一次即可（原有配置与 HomeKit `state.dat` 配对全部自动保留，无需重配）。

<details>
<summary>底层实现细节与校验和（开发者 / 进阶查证展开）</summary>

> **`8080` 上传皮肤自动开启 `v23_mode` 防呆 + `VW_VoiceClimate` 空气悬挂精准车速护栏（装载 ≤5 km/h 或 P 挡、举升 ≤30 km/h）与 `vw_homekit` 无感配对冷却保护 + `#44` `car_up + acc_up <= 90` 前后端联动与强钳位 + `#14` `sloginfo` 分层白闪关键词 + 公仓全量同源重编 & CI 7 阶段全栈门禁 + 老文档与源码许可头彻底收口**：本次维护与加固版本在不改变任何老用户配置与 HomeKit 配对兼容性的前提下，补齐了多处高频防呆、行车安全护栏、同源可复现编译与自动化回归覆盖。

- **手机 `8080` 上传皮肤自动开启 `v23_mode` 防呆（`src/touareg_netd/touareg_netd.c` + `web_ui.html` + `tools/tests/test_netd.c`）**：
  - `POST /api/theme/save`：皮肤原子落盘成功后，在同一次 `/mnt/app` 可写挂载窗口内检测 `v23_mode` 标记缺失时自动创建并 `fsync` 落盘，返回 `{"ok":true,"auto_enabled_v23":true,...}`，前端同步勾选 `#tg_v23_mode` 并绿字提示软重启生效；已开启时返回 `auto_enabled_v23:false`；
  - `POST /api/theme/live`：严格保持 0 次闪存写入，未开启 `v23_mode` 时返回 `{"ok":true,"v23_mode_off":true,...}` 并在前端以醒目橙字提示先开引擎或改点固化保存；顺手修复前端 401 分支未定义回调问题；`test_netd.c` 新增 4 组防呆单测全覆盖。
- **空气悬挂代码侧精准车速护栏与 `vw_homekit` 配对冷却保护（`src/voice-climate/` + `USB/未选模块/VW_VoiceClimate/`）**：
  - **`VehicleExtController.java` 精准车速护栏**：通过 `readFreshDashSnapshotForGuard()` 仅采信 5 秒内刷新的实时 `/tmp/dash.state`（不复用过期驻车缓存；单装 99 槽位无 `dash.state` 时交由原车底盘 ECU 互锁兜底）：`setSuspensionLoading(true)` 仅允许 P 挡驻车或车速 `<= 5 km/h` 放行，超速或非 P 挡缺车速直接拦截并返回 `409 Conflict` / HAP `-70402`；`setSuspensionLift(true)` 保留 D 挡越野举升刚需，精准限定车速 `<= 30 km/h` 放行、`> 30 km/h` 代码侧拦截；关闭操作（`false`）随时放行，驾驶模式与启停开关不加驻车锁；`VoiceClimateE2ETest` 扩充至 **259 项全绿**；
  - **`vw_homekit.c` 无感配对冷却保护**：完整保持固定 `g_device_id = "14:72:A1:C0:71:00"`、固定配对码 `202-61-129` 与 `state.dat` v1/v2/v3 结构 100% 兼容；基于 `CLOCK_MONOTONIC` 为 `/pair-setup` M3 认证新增连续 5 次失败触发 60 秒冷却（`HAP_ERR_BUSY 0x07`，支持 `--pair-lockout-sec`）及累计 100 次上限（`HAP_ERR_MAX_TRIES 0x05`），认证成功立即清零；`test_hap_e2e.py` 扩至 **23/23 全绿**（含纯 Python 标准库 RFC 回退与 `cryptography` 双路径校验）；
  - **公仓同源重编**：直接经公仓 `src/voice-climate/build.sh all` 重新编译产出同源 `VWVoiceClimate.jar`（`165,934 B`）与自动 strip 瘦身后的 `vw_homekit`（`186,420 B`）。
- **社区待修项 `#44` 与 `#14` 闭环（`src/touareg_netd/` + `tools/configurator/` + `tools/tests/test_netd.c`）**：
  - **`#44` `car_up + acc_up <= 90` 联动与强钳位**：`8080` `web_ui.html` 与桌面配置器 `index.html` 均新增大白话实时余量提示及双向防超限联动；`touareg_netd.c` 与 `tools/configurator/package.go` 在读写双端统一强钳位（各自 `[0, 90]`，相加超 90 保留 `car_up`、裁切 `acc_up = 90 - car_up`），补全 Go 与 C 边界单测；
  - **`#14` `diag_slog_line_match()` 分层白闪排查关键词**：保留既有心跳噪声过滤，新增低风险 `"underrun"` / `"underflow"` 与中风险 `"nvhost"` / `"nvrm"` / `"nvdc"` / `"nvwsi"`（显式暂不纳入 `"lvds"` 防刷屏），并在 `test_netd.c` 补齐正反例测试。
- **7 阶段云端/本地统一门禁、老文档同步与源码许可卫生收口**：
  - `tools/tests/pre_release_check.sh` 升级为 7 阶段：新增 `vw_homekit` 宿主机 ASan+UBSan 编译与 23/23 HAP E2E、`cppcheck` 扩至 12 个 C 核心（纳入 `vw_homekit` 5 核心，0 告警）、新增 Java 1.4 `VoiceClimateE2ETest` 门禁（`.github/workflows/{ci,release}.yml` 接入 Temurin JDK 8 与 `python3-cryptography` 强执行）；
  - 全量清理 `docs/01~08`、`docs/reference/R1~R5`、`CLUSTER_LAYOUT_SPEC.md`、`docs/README.md` 过时架构描述（清除 `gles60`/60fps/EGLImage 零拷贝/旧 `bcm2`/旧 `mkstubs` 误导，补齐 52 项遥测、Seqlock SHM、3 槽纹理池、97/98/99 槽位与真实 DSI 属性名，全量 100+ 站内链接 0 断链）；删除 0 引用孤儿工具 `tools/screen/{scrinfo,winlist}.c`；为 70+ 原创与改编 C/Java/Go 源码严守协议边界补齐标准 SPDX 许可头与清理过时头注释。
- **本版车机核心产物、可选控车模块与皮肤/快捷指令校验和（全部通过 QNX 6.6 ARMv7 ABI、`ldqnx.so.2`、Java `48.0` Foundation 1.1、Host ASan+UBSan、HAP 23/23 E2E、Java 259 项 E2E、Go `-race`、`cppcheck` 12 核与 16 场景商改沙盒全量门禁）**：
  - `touareg_netd`（`194,500 B`，**本版重编**：自动开 `v23_mode` 防呆 + `#44` 钳位 + `#14` 分层日志词 + `v25.1`）：`e9c32c11656a66b9dcafa20fef000204f346a88c6a1ee0fe8812dd091ae59f95`
  - `VWVoiceClimate.jar`（`165,934 B`，99 槽，**本版同源重编**：空悬精准车速护栏）：`4aaee2f4a212aa239d5c53fe74ba4a3df17991ab2885c23221a651c7605526d8`
  - `vw_homekit`（`186,420 B`，QNX ARMv7 HAP-IP，**本版同源重编**：配对冷却保护 + strip 瘦身）：`d71149f4fc72f172939dc7d00e9a9bb701606a1522fa84a15730b57eb600b67f`
  - `cl_render`（`1,514,060 B`，与 `v25.0` 一致）：`4cdbbe50270b7e80f200df86c1fe5e04e5c29257904d87ac85e80bf97d3ba5be`
  - `clusterd`（`26,364 B`，与 `v25.0` 一致）：`b56d52d69f58d01052e7636e8118b884485ae80439dc81fc7732c205812027c4`
  - `cl_probe.so`（`50,984 B`，与 `v25.0` 一致）：`76d440bd26f9f95b07b2ba16882f9ce05eaa36042f2dc83b6baf6a775d047666`
  - `vhpatch` / `vhpatch_carlife`（`63,048 B`，与 `v25.0` 一致）：`e897a991e3a56e90564fe72214032f8e3318c860f4f69c2470d70b4b092a67ea`
  - `carlife_probe.so`（`29,992 B`，与 `v25.0` 一致）：`22db73b8e96017da6fdc9d677c62f1b420ec2302d9adad092f405ffe89038963`
  - `VWClusterNav_v6.jar`（`113,657 B`，97 槽，与 `v25.0` 一致）：`3b2ff44723a5a5b19b9c78d7ef46f76ab4e2e4c3e6eee0e02b0f16a3a62420db`
  - `VWPopupFilter.jar`（`6,166 B`，98 槽/让权，与 `v25.0` 一致）：`065c6c6b0f55257ac8bd3bf8c3461479299b6cc33ee89d4e24c61899e3b38db1`
  - `ultra_dual_theme.js`（`17,975 B`，与 `v25.0` 一致）：`1e7ab13268ad2e617ba220c83ad0cdfd0535205d77a59128fa7cd0bc68a70a2f`
  - `vinyl_music_theme.js`（`16,194 B`，与 `v25.0` 一致）：`d142ac0abbf4600200c950af310140cc59482cb73b6cd9172dd112e0717e5d1d`
  - `途锐全车AI控车.shortcut`（`22,404 B`，匿名签名）：`a5966ef6b610a8925c50d0079cf56133fc580e87cd8d34af6e97b2a1ab78b800`
  - `途锐下车查车快照.shortcut`（`23,239 B`，匿名签名）：`91c297d5cd7afcd607e9b20d1f40533cd05a14d389e84450ae71335ff54e9778`
  - 发布压缩包（`touareg-cn-carplay-mods-v25.1.zip`、`touareg-ota-v25.1.tar`）的精确 SHA-256 以 GitHub Release 附带的 **`SHA256SUMS.txt`** 与 OTA 包内官方签名清单 **`manifest.sha256`** 为准。

</details>

## v25.0

### 车主速览

> 本版正式升级定位为 **「途锐 MH2p 开源全车增强套件」**，一次性合入 **底层架构瘦身提稳 + 原生 Siri / Apple「家庭」34 配件控车 + 忘关窗门提醒 + 原车便利增强（启停/360）+ Ultra 双主题大字皮肤**。

- **① 大屏与仪表更稳、更省内存，新增 Ultra 双主题大字皮肤 & 越野罗盘真航向角**：清理大批冗余旧代码并切换高速内存通道（省约 30 MB 内存），根治左框偶发瞬闪、高德白天闪白、高速 1 秒误缩放与切屏掉帧；仪表新增第 52 项数据 **实时真航向角（`0°～359°`）**（无空悬自动隐藏倾角不误导）；在「改装设置」可选装全新 **Ultra 双主题大字皮肤**（`ultra_dual_theme.js`，全屏大字导航 + 苹果大封面旋转黑胶，全部字号 ≥24px、播放/暂停 0 闪烁）或公开版 **0 闪烁黑胶音乐皮肤**（注：受车机 iAP2 媒体总线限制，CarPlay 歌词约有 **0.5 秒延迟**）。
- **② 新增 Siri / Apple「家庭」34 配件控车、忘关检测与 2 条免 App 快捷指令（默认关闭 · 按需选装）**：在电脑端「改装设置」勾选「Siri / 家庭控车」或点 **「一键选：满血全功能」** 即可安装（独占 99 槽位，与 97 HUD/仪表、98 弹窗屏蔽零冲突；老用户升级自动保留既有配对）。支持三区空调/风速/除雾/内外循环/空气净化、主副驾座椅加热/通风/按摩、方向盘加热、30 色氛围灯、7 种驾驶模式、空悬最高/最低、自动启停、抬头显示与雪地模式、车内/车外/机油温度、剩余油量与驻车状态（按原车硬件自动过滤），并支持车窗/天窗/车门/后备箱**纯只读忘关检测**、`:6001` 浅色遥控面板及 2 条已签名快捷指令（`途锐全车AI控车` + `途锐下车查车快照`）。详见 [`docs/09-Siri与家庭控车.md`](09-Siri与家庭控车.md)。
  - **配对置顶避坑（强烈建议）**：请先在 iPhone「家庭」App 右上角 `+` →「添加家庭」**专门新建名为「途锐」的独立家庭**，再切进「途锐」家庭点 `+` →「添加配件」→「更多选项...」→ 选 `TouaregAC` →「仍然添加」→ 输入配对码 `202-61-129`，**不要添加进日常「我的家」**——下车后不会满屏灰色「未响应」污染家里设备，且 Siri 原生支持跨家庭语音控车（`:6001` 网页用于遥控面板与一键下载 2 条快捷指令）。
- **③ 新增原车便利增强（默认关闭 · 按需开启）**：
  - **开机自动关闭自动启停**：冷启车机就绪后自动静默关一次，之后手动重开绝不干涉；无启停车型自动跳过。
  - **原厂 360 影像低速转向自动联动**：低速（≤ 15 km/h）前进挡打转向灯自动拉起原厂 360 俯视影像，带 1.2 秒防闪烁与红灯久停超时保护，退出平滑回 CarPlay 不黑屏；无 360 车型自动跳过。
- **④ 手机 `8080` 无线控制台与电脑配置器双端升级**：电脑端「改装设置」提供 **「一键选：驾驶推荐全套」**（经典稳妥，不含 HomeKit/启停/360）与 **「一键选：满血全功能」**（叠加 Siri/家庭控车 + Ultra 双主题大字皮肤，启停/360 仍默认关闭）两档预设，并在首页显著位置提供「原车便利增强」卡片；手机 `8080 → 运维` 同步支持随时热开关启停/360 与签名离线 OTA。

#### 功能与开关入口速查表

| 功能 | 默认状态 | 电脑端「改装设置」精确入口 | 手机 `8080` / `:6001` 精确入口 |
| :--- | :---: | :--- | :--- |
| **开机自动关闭自动启停** | 默认关闭 | `① 选装功能` / `② 仪表盘与皮肤` → **原车便利增强** | `8080` → **运维** → **原车便利增强** → `auto_ss_off` |
| **低速转向联动原厂 360** | 默认关闭 | `① 选装功能` / `② 仪表盘与皮肤` → **原车便利增强** | `8080` → **运维** → **原车便利增强** → `turn_360_on` |
| **Siri / 家庭 34 配件控车** | 默认关闭 | `① 选装功能` → **Siri / 家庭控车**（或 **一键选：满血全功能**） | U 盘刷入后在「途锐」独立家庭配对 `TouaregAC`（`202-61-129`），Safari 开 `http://touareg.local:6001/` |
| **Ultra 大字 / 黑胶皮肤** | 默认关闭 | `② 仪表盘与皮肤` → **仪表皮肤预设 & 自定义皮肤** 下拉选择 | `8080` → **运维** → 开 `v23 皮肤引擎` 并在 **黑胶音乐皮肤选装 & 自定义皮肤热调试** 上传 `.js` |
| **方向盘 `OK` 键切换** | 默认开启（智能） | `② 仪表盘与皮肤` → **方向盘右侧 OK 键手势** | `8080` → **运维** → **仪表功能开关** → `专注切皮肤模式 (switch_off)` |

- **升级建议**：
  - **已装 `v22.1+` 和 `8080` 无线控制台、仅升级核心底座的老用户**：直接上传 **`touareg-ota-v25.0.tar`** 并点「软重启车机」即可平滑升级（原有布局、口令与开关全部保留，启停/360 可直接在 `8080 → 运维` 开关）；
  - **首次安装、需要全新「Siri / 家庭控车（99 槽）」、新版桌面「改装设置」或内置 `iPhone快捷指令/` 的车主**：下载 **`touareg-cn-carplay-mods-v25.0.zip`** 解压到 FAT32 U 盘，通过桌面配置器勾选并刷入一次即可（既有配置与 HomeKit `state.dat` 配对全部自动保留）。

<details>
<summary>底层实现细节与校验和（开发者 / 进阶查证展开）</summary>

> **第一性原理架构大瘦身（车机核心底座省约 ~30 MB 内存）+ `lo0` UDP / 无锁 Seqlock SHM 零落盘状态总线 + 正式开源 99 槽位 `VW_VoiceClimate`（`VWVoiceClimate.jar` + QNX ARMv7 原生 HAP-IP `vw_homekit` 34 配件 + 纯只读忘关检测 + 2 条匿名签名快捷指令）+ `Ultra 双主题大字皮肤`（0 闪烁恒定毛玻璃）+ 3 项实车实锤原厂便利能力（开机静默关启停 / 低速转向 360 联动 / 越野罗盘真航向角）+ 全链路安全与编译/ABI/J9 门禁硬化**：本版以实车底层探测证据为锚完成全栈升级；老用户 OTA 升级 100% 保持 6 项核心白名单与配置无损（且绝不触碰 HMI 99 号槽位），新增的 `VW_VoiceClimate`（99 槽位）与 `Ultra 双主题大字皮肤` 随正式 U 盘包可选装交付，并继续保留 `8080` 内 `v23_rate10` / `v23_fps20` 对照开关供白闪排查使用。

- **C 渲染引擎与核心进程第一性原理大瘦身（`src/cl_render/` + `src/clusterd/` + `src/cluster-probe/` + `src/vhpatch/` + `src/carlife/`）**：
  - **彻底切除历史死代码与冗余占用**：删除 `gles60.c`、重复 `vhpatch_carlife.c` / `carlife_shm.h` / 重复 `aeabi_shim.h`（统一抽至 `src/common/aeabi_shim.h`）；从 `cluster.c`（4,537 → 2,303 行）彻底切除保时捷 `canim` 开机动画、`<zlib.h>`/`libz.so.2` 依赖、4.9 MB `canim_buf`、Android Auto `cpvc_shm`/`display`/`shmem`、僵尸 `mixer`/`scr_siblings`/`NvMedia2D` 占位与历史 `test`/`idle_logo`；从 `v23_gles.c` 切除已证实必闪的 5 槽 EGLImage 零拷贝与 ROI 状态机；从 `cl_probe.c` 切除 8 MB `g_gop` 死缓冲；将 `vhpatch` 合并为统一多 Profile（`--profile=carplay|carlife` + `argv[0]` 自动识别，均强制类/常量 `tag` 防跨视图误匹配）。
  - **实车法医级 4 项闪屏与抗抖动根治（`v23_white_streak.h` + `v23_gles.c` + `dash.c` + `navbox.c` + `clusterd.c` + `cl_wired_rg.c` + `carlife_probe.c` + `Bridge.java`）**：① 修复左信息框跨线程单调时钟下溢误隐身并补齐 `dash_tex[2][3]` / `nav_tex[3]` 3 槽乒乓纹理池；② 新增同坐标逐像素底图纯白蒸发判据 `v23_detect_white_evap()`（`cur_pw248>=75% && jump>=18% && evap>=60% && nw_drop>=60%`，不受 `is_crisp_day_map` 与 `prev_nbright>=35` 限制，保留 650ms 超时放行护栏），经实车全部真白闪 + 留蓝湖半清空实拍原图 100% 拦截验证；③ `clusterd.c` 与 `navbox.c` / `v23_gles.c` 统一校验 `/tmp/cluster_cp.state` 完整性标记 `current_slot:` 并加 2s / 1000ms 单调时钟退出防抖，同时去除 `cl_wired_rg.c` / `carlife_probe.c` / `clusterd.c` 写 `/tmp` 时的先 `O_TRUNC` 清零（改原地单次 `write()` + `ftruncate()`），根治高速 1 秒误切 `va 1→0` 与右侧导航卡瞬灭；④ 依据实车 `slog` 线程优先级分布（原厂音视频/屏幕/UI 全在 `[11~21]`），恢复 `cl_render` 解码与 GL 线程为默认 `[10]`（后台 `carpos` / 封面 / 字库留 `[8]`）并将 `1920×639` VIC `screen_blit` 后置到 `skip_copy`/高载冷却判断之后，同步将 `Bridge.java` 4 路 `/fs/usb*` 应急探测节流至 `5s`。
  - **纯 C 经典模式 + QuickJS 持久化 `bus` 零分配 + `mmap` 字体**：`v23_gles.c` 新增纯 C `v23_render_classic_c()`，未装自定义皮肤时彻底免建常驻 QuickJS 沙箱并按需延迟初始化/释放 `v23_media` 解码线程；自定义皮肤模式下复用持久化 `bus_obj` + `JSAtom` 缓存 + `prev_bus` 差分，稳态每帧堆分配归零；`navbox.c` 改为 `mmap(PROT_READ, MAP_SHARED)` 只读映射 16 MB 中文字库；修复 `carpos` 锁保护、`cl_wired.c` 竞态与 `IT_TIRES` 右侧胎压读取缺陷，所有核心 C 模块去除 `-w` 并在 `-Wall -Wextra -Werror` 下 0 告警通过。
  - **`lo0` UDP (`127.0.0.1:47201`) + 无锁 Seqlock SHM (`/touareg_dash_shm`)**：新增 `src/common/touareg_state_shm.h`，`VWClusterNav` 经 `lo0` 推送 `D`(遥测)/`M`(媒体)/`K`(按键) UDP 报文给 `clusterd`，`clusterd` 零锁写入 Seqlock SHM 并节流单次 `write()` 镜像至 `/tmp/{dash,media}.state`（兼容外部诊断读取），`cl_render` / `touareg_netd` 优先无锁读 SHM 并保留文件回退；消除每 150ms 全量 `open+write+close` 临时文件开销。
- **Java HMI 重构与 3 项实车实锤原厂便利新能力（`src/hud-java/` + `src/popup-filter-java/`）**：
  - **Bundle 97 整合弹窗屏蔽 + 4 线程收敛 + 零 J9 字节码漂移**：`PopupFilter`（`DirectSender implements SystemEventSender`，零动态代理装箱）合并入 Bundle 97（保留 `VWPopupFilter.jar` 供单独装机使用，检测到 `VWClusterNav_v6.jar` 在位即 0 线程让权）；收敛全包为 4 条守护线程，全面切换单调时钟 `MonoTick`，删除 148 行反射生成器改用极简手写编译桩 + 新增 `tools/check_j9_jar.py` 在编译期与 CI 强验 `major=48.0` 及 J2ME Foundation Profile 1.1 API 白名单；删除 `KeyProbe` 死代码、精简 `Mapper`（8,352 组穷举等价验证）、修复 `Rebind` 空指针与 `SiriShort` 9 秒锁死/监听器泄漏。
  - **开机自动关闭自动启停（`AutoStartStop.java`）**：订阅 `DSICarEco`（`ATTR_EAVIEWOPTIONS` + `ATTR_EASTARTSTOP`），探测硬件支持后经 `ssok=1` 上报给 `8080`；开启 `auto_ss_off` 且冷启就绪后延时 1.5s 仅静默调用 `setEAStartStop(false)` 一次（最多 1 次重试，设 `doneThisBoot` 锁），车主手动重开绝不再干预。
  - **越野罗盘真航向角与非空悬降级（`ExtraDSI.java` + `Dash.java` + `dash.c`）**：接入实车实锤 `DSIPositionInformation.directionAngle`（`0°～359°`，同步输出第 52 项遥测 `heading`/`航向` 及 `bus.heading`、`bus.ready.heading`），订阅 `ATTR_TADVIEWOPTIONS` 输出 `incok`/`bus.ready.incline`，无空悬车型俯仰/侧倾自动降级不显示假 `0°`。
  - **原厂 360 低速转向联动（`TurnAssist360.java`）**：缓存 400ms 实车 `blinkingState` 脉冲并设 **1.2s 去抖保持窗**（≥2 脉冲或持续 ≥600ms 触发，屏蔽高速 3 闪 `highwayBlinkingState` 与双闪后 2s 锁）；仅限前进挡（`D/S/M/E/B`）且车速 `≤ 15 km/h` 生效，挂倒挡主动放弃控制权不误关倒车影像，原地静止超 15s 自动收起并锁定当前红灯停滞周期（直到灭灯或车辆重新起步解除），手动关屏后锁定当前周期并进入 15s 冷却，单次结束冷却 2.5s；主控路径直调实车字节码实锤的 `DSICarParkingSystem.setPDCPLASystemState`（纯 VPS 车型自动回退 `setVPSSystemState`），并基于真实泊车硬件态（`pdcActive / vpsActive / disp0Has17`）设置关闭卡死超 3s 兜底与会话级熔断，不以退出后常驻 Display 0 `[16]` 误触发熔断。
- **无线控制台、黑胶选装皮肤、桌面配置器与 U 盘脚本加固（`src/touareg_netd/` + `tools/configurator/` + `tools/preview/` + `USB/`）**：
  - **`touareg_netd` 瘦身、安全硬化与社区实车排障补盲（Issue #14 / Discussion #35）**：切除 12 个已完结 Discussion #19 `wpa_ctrl` 诊断探测（含 1.8s 阻塞抓包），保留核心零杀进程热注入与 `our_managed` 保护；新增 Fail-Safe 行车锁（车速信号未知时对 OTA 上传/回滚/软重启要求显式确认 `X-Confirm-Parked: 1`）、客户端 `O_NONBLOCK` 防慢连接拖死、`/var/run/touareg_app.lock` 跨进程 `flock`、`CLOCK_MONOTONIC` 计时、无偏随机 PIN 与 `auto_ss_off`/`turn_360_on` 硬件能力门控开关；自动清理 13 项退役开关（含 `gles60_mode`）；`/api/diag` 采集 `sloginfo` 过滤 4 类高频 1Hz/5s 心跳噪声（保留异常逃生阀）并将读取上限提至 `8 MB` / 超时 `2.5s` 且显式标出 `read_capped` 截断；`/api/live` 文件回退路径补齐 `CLOCK_MONOTONIC` 帧号 `n=` 递增活性判定，免疫 1970→2026 授时跳变误报离线。
  - **公开版黑胶音乐皮肤选装化（`tools/preview/vinyl_music_theme.js`）**：保持默认经典全屏导航不变，在桌面「改装设置」新增「可选装：黑胶音乐皮肤」开关，固定 `blurOpt` 与 `coverSpin.alpha = 1.0` 彻底根治播放/暂停毛玻璃亮度闪烁，并在界面与说明中显式提示「约 0.5 秒歌词延迟」。
  - **桌面配置器瘦身、HUD 车道哨兵修复与 U 盘/商改脚本原子化（Discussion #35 / Issue #42 / Issue #43）**：删除配置器内嵌的 ~2,850 行重复预览文件，统一读取发布包 `v23皮肤模板/`；全仓统一单一版本真相源 `VERSION`；删除 2 个空 `Post/` 目录（每次 U 盘刷机省 ~40s）；修复 `Lane.resolveMainAngle()` 处理非推荐车道 `dir=1000` 哨兵值时误算非法 BAP 字节导致 HUD 缺箭头的缺陷；全套 `USB/**/*.sh` 升级原子 `.new -> mv` 写入（`VW_FullScreenCarPlay`/`CarLife` 改先写 `$VH.new` 落盘验补丁成功后再覆盖原厂 `viewhandler.zip`，防止首刷碰松 U 盘破坏原包）、`VW_HUD_2` 仅安全退役自有 Bundle 98 绝不触碰 99 号槽位、`VW_WiFi_Dev` 独立隔离无线 `sshd`（不误杀有线 `172.16.250.248:2012` SSH）并快照还原 `pf` 防火墙规则；商改三件套（`VW_ShopTakeover`/`Rollback`/`Audit`）补齐双层嵌套入口支持、`abort_safe` 中止保护与回滚保留原厂 `servicemgrmibhigh0`（沙盒扩至 16 场景）。
- **99 槽位 Siri / Apple HomeKit 控车模块与 Ultra 双主题大字皮肤正式开源（`src/voice-climate/` + `USB/未选模块/VW_VoiceClimate/` + `tools/preview/ultra_dual_theme.js` + `tools/configurator/`）**：
  - **独立 99 槽位架构（零冲突、老配对无损）**：`VWVoiceClimate.jar`（纯 Java 1.4 `major=48.0`，IBM J9 `foun11` 兼容，内嵌 2 条匿名签名 `.shortcut` 供 `:6001` 直下）通过本机回环 `127.0.0.1:6001` 驱动 QNX 6.6 ARMv7 原生 HAP-IP 桥接守护进程 `vw_homekit`（监听 TCP `:7100`，Monocypher BSD-2-Clause/CC0 实现 SRP-3072 / Ed25519 / X25519 / ChaCha20-Poly1305；独立非商业实现，非 Apple MFi 认证）；安装/卸载脚本严格做 99 槽位冲突校验且完整保留 `/mnt/persist_new/vw_homekit/state.dat`。
  - **34 个原生 HomeKit 配件 + 100% 纯只读忘关检测**：按原车 `ViewOptions` 动态过滤 34 配件（1 Bridge + 33 功能/传感器），支持 `EVENT/1.0` 变更推送与 `c#` 自动递增；窗/天窗/车门/后备箱仅只读采样（日常控车业务不绑定 `DSICarComfort`，全仓零门锁/窗/尾门写入调用与 HomeKit `LockMechanism` 服务，仅显式触发 `/probe_all_vo` 只读探针时临时只读订阅其 `ViewOptions` 并自动释放，`/ext` 拒绝 `boot_open`）；空悬升降与驾驶模式受原车 ECU 限速与互锁保护；`vw_homekit` 与 `:6001` 均严格限制于车机私有 CarPlay 链路，外部 Wi-Fi/公网直接拒绝。
  - **Ultra 双主题大字皮肤（`tools/preview/ultra_dual_theme.js`）与配置器两档预设**：内置 `ultra_nav_big`（满屏大字导航 + 原版信息框）与 `ultra_vinyl_music`（大封面旋转黑胶 + 56px 歌词，锁定恒定毛玻璃 `blurOpt` 与 `alpha=1.0` 根治播放/暂停亮度闪烁，全部字号 ≥24px），通过 QuickJS ASan+UBSan 全量单测；桌面配置器新增「一键选：驾驶推荐全套」「一键选：满血全功能」（CLI `--preset max` / `--ultra-skin` / `--install voice`）、首页独立高亮「原车便利增强」卡片及 `v23皮肤模板/Ultra双主题大字皮肤_my_theme.js`、`iPhone快捷指令/` 自动打包与 `state.dat` 防泄黑名单。
- **全套测试、QNX ABI 与 J9 字节码自动化门禁（`tests/` + `tools/check_{qnx_abi,j9_jar}.py` + `.github/workflows/`）**：
  - 新增 `test_vhpatch`（ASan+UBSan，验证双 Profile 独立安装/共存/无损回滚与 `tag` 保护）、多线程 Seqlock SHM 5,000 次并发无损压测、黑胶皮肤与 `ultra_dual_theme.js` 0 闪烁及持久化 `bus` 回归测试、`bundles.properties` 97/98/99 三槽位共存与防误覆盖沙盒测试；`check_qnx_abi.py` 扩展至 8 份车机二进制、`check_j9_jar.py` 扩展至 4 份 JAR（含 `--pkg vwvc`），统一 CI 与本地 `tools/tests/pre_release_check.sh` 唯一门禁。
- **车机核心产物、可选模块与皮肤/快捷指令校验和（全部通过 QNX 6.6 ARMv7 ABI、`ldqnx.so.2`、Java `48.0` Foundation 1.1、Host ASan+UBSan 6 套件、Go `-race`、`cppcheck` 与 16 场景商改沙盒全量门禁）**：
  - `cl_render`（`1,514,060 B`）：`4cdbbe50270b7e80f200df86c1fe5e04e5c29257904d87ac85e80bf97d3ba5be`
  - `touareg_netd`（`190,404 B`）：`ddf200796d3f4bdd0a348bdc1e98e8eb65d2732606349c30dd3d4f2e405bcb93`
  - `clusterd`（`26,364 B`）：`b56d52d69f58d01052e7636e8118b884485ae80439dc81fc7732c205812027c4`
  - `cl_probe.so`（`50,984 B`）：`76d440bd26f9f95b07b2ba16882f9ce05eaa36042f2dc83b6baf6a775d047666`
  - `vhpatch`（`63,048 B`）：`e897a991e3a56e90564fe72214032f8e3318c860f4f69c2470d70b4b092a67ea`
  - `vhpatch_carlife`（`63,048 B`，与 `vhpatch` 同源码自动按 `argv[0]` 切 Profile）：`e897a991e3a56e90564fe72214032f8e3318c860f4f69c2470d70b4b092a67ea`
  - `carlife_probe.so`（`29,992 B`）：`22db73b8e96017da6fdc9d677c62f1b420ec2302d9adad092f405ffe89038963`
  - `VWClusterNav_v6.jar`（`113,657 B`，97 槽）：`3b2ff44723a5a5b19b9c78d7ef46f76ab4e2e4c3e6eee0e02b0f16a3a62420db`
  - `VWPopupFilter.jar`（`6,166 B`，98 槽/让权）：`065c6c6b0f55257ac8bd3bf8c3461479299b6cc33ee89d4e24c61899e3b38db1`
  - `VWVoiceClimate.jar`（`165,203 B`，99 槽，可选装 `VW_VoiceClimate`）：`aee2f4c54e22a8ce16395690391cf999311ce967fa62c806d69f0efdd29731b2`
  - `vw_homekit`（`196,685 B`，QNX ARMv7 HAP-IP 34 配件守护，可选装 `VW_VoiceClimate`）：`b50847bc490882275337d8648218b1a7d108e174a4e41c6745e8997850b013d0`
  - `ultra_dual_theme.js`（`17,975 B`，可选装 Ultra 双主题大字皮肤，恒定毛玻璃 0 闪烁）：`1e7ab13268ad2e617ba220c83ad0cdfd0535205d77a59128fa7cd0bc68a70a2f`
  - `vinyl_music_theme.js`（`16,194 B`，可选装 0 闪烁黑胶音乐皮肤）：`d142ac0abbf4600200c950af310140cc59482cb73b6cd9172dd112e0717e5d1d`
  - `途锐全车AI控车.shortcut`（`22,404 B`，匿名签名）：`a5966ef6b610a8925c50d0079cf56133fc580e87cd8d34af6e97b2a1ab78b800`
  - `途锐下车查车快照.shortcut`（`23,239 B`，匿名签名）：`91c297d5cd7afcd607e9b20d1f40533cd05a14d389e84450ae71335ff54e9778`
  - 发布压缩包（`touareg-cn-carplay-mods-v25.0.zip`、`touareg-ota-v25.0.tar`）的精确 SHA-256 以 GitHub Release 附带的 **`SHA256SUMS.txt`** 与 OTA 包内官方签名清单 **`manifest.sha256`** 为准。

</details>

## v24.3.3

### 车主速览

- **修复地图不居中与高德/百度配置被截断（[#44](https://github.com/a78c7/touareg-cn-carplay-mods/issues/44)）**：彻底修复配置文件读到 2 KB 以后被截断的问题，默认配置里的百度自动居中与高德自动居中全部恢复生效。
- **告别白天高德冻屏、高速晃地图与大皮肤误回退（[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）**：根治白天高德地图护盾误触冻屏、夜间高速误判停流缩放晃地图，以及冷启动或原厂定时抢占把好皮肤误踢回默认版的问题；8080 控制台新增原厂 10Hz 节拍对照开关供白闪排查。
- **方向盘 `OK` 键更顺手、黑胶皮肤会转、专辑封面更稳（[#19](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/19) / [#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16) / [#32](https://github.com/a78c7/touareg-cn-carplay-mods/issues/32)）**：精简合并为两态逻辑——装了自定义皮肤时双击 `OK` 切皮肤、三击切原车地图（无皮肤时双击直接切原车），也可开启「专注切皮肤」禁用切原车；皮肤新增黑胶封面旋转，保存相同皮肤零闪屏不重载。
- **装机、无线升级与商改排查更省心（[#35](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/35) / [#39](https://github.com/a78c7/touareg-cn-carplay-mods/issues/39)）**：桌面「驾驶推荐全套」自动带上 8080 无线控制台（免填热点直接保存）；无线 OTA 改为先在内存验完官方签名再写车机、失败自动回滚；卸载全屏 CarPlay 不再误伤同机 CarLife；8080 诊断包自动抹除手机名和 MAC 隐私并补全关键日志头尾。
- **升级建议**：已装 `v22.1+` 和 `8080` 无线控制台的车主，直接上传 **`touareg-ota-v24.3.3.tar`** 并点「软重启车机」即可无缝升级；首次安装或需要新版桌面「改装设置」的车主，下载 **`touareg-cn-carplay-mods-v24.3.3.zip`** 解压到 U 盘使用。

<details>
<summary>底层实现细节与校验和（开发者 / 进阶查证展开）</summary>

> **Discussion #19 / Discussion #35 / Issue #14 / Issue #16 / Issue #32 社区核心痛点全面收口 + 全链路 6 项 P0 底层安全与稳定性加固 + 8080 诊断包脱敏补盲与头尾保留 + 夜间高速看门狗防误唤醒与 `carpos_worker` 降优防跳帧 + 皮肤热重载防抖去重与黑胶旋转 + `v23` 皮肤 API 冻结 + 首页与排障指引重构**：本版已完整整合 `v24.3.3-rc1` / `rc2` / `rc3` 实车验证成果与最新加固，根治白天高德 `WHITE_SHIELD` 误触冻屏（实车白天高德导航全程验证误触归零）、修复夜间高速看门狗 600 kbps 误唤醒晃地图与 `carpos_worker` 抢占 CPU 顶爆 80ms 跳帧、新增 `8080` 白闪 10Hz 合成器对照开关（`v23_rate10`）、补齐 `8080` 诊断包 `cl_probe.log` 设备名/MAC 隐私脱敏、`carlife_probe.log` 收集与 >12KB 日志前 4KB 握手头+后 10KB 尾部保留（及 `dio_cluster.log` 重复 `in_payload (RG)` 折叠）、新增 `ctx.drawCover({ rotationDeg })` 黑胶旋转、落地 4 项皮肤热重载防抖/内容哈希 0 闪屏去重/单次落盘与诊断日志加固、补齐封面脱敏诊断滚动日志与清空竞态保护、修复商改体检与配置器皮肤名解析误判，并修正全仓「隐藏两侧圆表盘」实车路径与补记 `P2661` 实车验证。已装 `v22.1+` 与 `8080` 无线控制台的车主直接上传 **`touareg-ota-v24.3.3.tar`** 并点「软重启车机」即可无缝升级全部核心组件（并自动清理 12 项退役排查开关）；如需同步获取新版桌面「改装设置」、无损 CarPlay 卸载脚本与新版 `VW_WiFi_Dev` / `VW_HUD_3` 安装脚本，请下载本版 `zip` 包解压至 U 盘使用。

- **白天高德白横条护盾误触根治与白闪排查迭代（Issue #14，`src/cl_render/v23_white_streak.h` + `v23_gles.c` + `src/touareg_netd/`）**：
  - **斩断 650 ms 超时放行 10 秒死循环**：补齐 `v23_gles.c` 护盾满 20 帧/650 ms 超时放行分支遗漏的 `g_v23_probe.last_valid_slot = cur_slot`，杜绝一次触发引发连续 ~15 轮反复锁死冻屏；
  - **杜绝白天浅白高德地图误触发**：将 `v23_detect_white_streak_row` 启用条件由 `prev_nbright_pct < 85` 收紧至 `< 35`（仅暗/中性底图生效），纯白阈值提至 `>= 246`（排除高德正常暖白底色 `#F5F3EE`），跳过顶/底 8 px UI 栏，并增加清晰白天地图切换护栏（`roi_edges >= 120 && roi_active_blks >= 6 && roi_nbright_pct >= 45`）；实车白天高德导航全程验证 `white_streak` 误触归零；
  - **排查开关精简与 `v23_rate10` 暴露**：将已实测排除的 `v23_always_clear` 从 `8080` 前端面板移出并纳入 OTA / U 盘自动清理白名单（共 12 项，后端保留接口兼容）；在 `8080`「运维」页新增 **`白闪 A/B 排查：10Hz 合成器节拍 (v23_rate10)`**（与 **`20fps 刷屏节拍 (v23_fps20)`** 并列，方便欧版 `P2869` 等车友一键切换原厂 10Hz 合成器节拍）；
  - **根治高速夜间看门狗误唤醒、`carpos_worker` 抢占跳帧与 `cl_probe.so` 退出期防崩溃加固（Issue #14，`src/clusterd/clusterd_wd.h` + `clusterd.c` + `src/cl_render/cluster.c` + `src/cluster-probe/cl_probe.c` + `wired/cl_wired.c`）**：行车静止流看门狗阈值由 `< 600 kbps × 6s` 收紧为真停流级别 **`< 120 kbps (15 KB/s) × 12s`**、冷却拉宽至 `60s`（含 NaN 车速防误判），且改为分级无感唤醒（第 1 级仅发轻量 `idr` 强制关键帧，60s 未恢复再温和升 `wake 1`，彻底取消高速自动发 `wake 2` 缩放晃地图）；高德车标后台扫描线程 `carpos_worker` 显式降优 2 级至 `base - 3`（与封面异步解码线程同级，GL 渲染线程维持 `base - 1` 守住无线音频零卡顿底线）；`cl_probe.c` 增补 `g_sess_lk` + `g_sess_inflight` 在途命令排空（消除 `TearDown` 异步销毁 `session` 时的跨线程 UAF）、补齐 `pthread_attr_destroy`，并与 `cl_wired.c` 共同补齐 `__attribute__((destructor))` 关机停线程保护，降低熄火/重启间隙产 `dio_manager` core 风险；
  - **皮肤冷启动超时与原厂 5s 抢占误杀根治（Issue #14，`src/cl_render/v23_sandbox.h` + `v23_gles.c`）**：将冷启动皮肤编译加载超时 `V23_LOAD_TIMEOUT_US` 由 `120 ms` 放宽至 `1000 ms` 线程 CPU 时间（配合 `5000 ms` 挂钟上限）并与单帧执行超时彻底区分报错文案（杜绝冷启异步加载中文字库期编译大皮肤误报“单帧 >80ms”回退）；QuickJS `80 ms` 单帧熔断升级为 **`CLOCK_THREAD_CPUTIME_ID` 线程 CPU 时间**（QNX 6.6 下兼容 `pthread_getcpuclockid` 兜底，常规帧零 syscall 快路径）配合 `500 ms` 挂钟硬上限防死等，彻底免疫原厂 `5.000s` 周期高优守护进程抢占导致的挂钟超时误杀与假掉帧，诊断日志同步输出 `cpu`/`wall` 双耗时；
  - **全网通杀 `cl.conf` / `dash.conf` 缓冲截断根治（Issue #44，`src/common/cl_conf_parse.h` + `src/clusterd/clusterd.c` + `src/cluster-probe/cl_probe.c` + `src/cl_render/cluster.c`）**：彻底移除 `clusterd.c` 与 `cl_probe.c` 读 `cl.conf`（`2048 B`）与 `dash.conf`（`8192 B`）的固定缓冲，统一重构为逐行 `fgets` 流式解析（自动排空超长注释行并上报超长非注释行告警），同步加固 `cluster.c` 配置行缓冲至 `512 B` 并增补单测与构建期校验，确保默认 `cl.conf`（`2,089 B`，含 `rule=百度,1,3` / `rule=Apple,*,2` / `rule=*,*,1`）及超 `8 KB` 的 `dash.conf`（含末尾 `amap_turn=3`）100% 完整解析不截断，彻底恢复百度地图自动左移居中与高德视觉自动居中；
- **皮肤热重载 4 项防抖/去重加固与黑胶旋转支持（Issue #14 / Issue #16，`src/cl_render/v23_theme_watch.h` + `v23_sandbox.h` + `v23_gles.c` + `src/touareg_netd/touareg_netd.c` + `tools/preview/`）**：
  - **`ctx.drawCover({ rotationDeg })` 黑胶旋转（Issue #16）**：在 `v23_sandbox.h` 与 `v23_gles.c` 新增 `rotationDeg` 选项（经 `isfinite` 校验与 `fmodf(degrees, 360.0f)` 归一化，支持跨 `360°` 持续累加旋转且安全兜底 `NaN`/`Infinity`，在屏幕像素空间围绕封面中心刚体旋转避免宽屏拉伸），同步更新浏览器参考沙盒与 `THEME_API_SPEC.md` / `my_theme.js` 并保持三方逐字节一致；
  - **`stat()` 瞬态错误隔离与 `saved` 4 轮缺失防抖**：`v23_theme_watch.h` 严格区分真实缺失（`ENOENT`/`ENOTDIR`/0 字节）与瞬态 I/O 错误（`EINTR`/`EBUSY`/`EAGAIN`/`EIO`），遇瞬态错沿用上一轮有效指纹跳过本轮；固化皮肤缺失须连续 4 次轮询（约 1 秒）才回退内置经典版，彻底根除 `/mnt/app` 瞬态抖动引发的隐性重载闪屏；
  - **64 位 FNV-1a 内容哈希 0 闪屏去重**：读取待重载皮肤后若 `using_user && !fallback_active` 且长度与 64 位 FNV-1a 哈希与运行中代码完全一致（如热试跑 → 固化保存、重复点击保存），仅更新来源字段、清哨兵并刷新 `theme_status.json`，跳过销毁重建 QuickJS 沙箱与全量纹理重传；
  - **收敛 `/api/theme/live` 写竞态与补齐诊断可观测性**：`touareg_netd` 先在内存收齐完整 HTTP body（上限 128 KB）后单次 `write()` 落盘 `/tmp/theme_live.js` 再递增写 `/tmp/v23_theme_live_seq`（上传中断不破坏旧热试跑皮肤），`cl_render` 以 `seq` 为新版本提交完成信号并在 `seq` 0 字节暂态沿用上次序号跳过本轮；`v23_diag()` 增加单调毫秒时间戳 `[%llu]`、`theme loaded ok` 附 `src/mt/sz/ino`、切回内置补打诊断日志，`touareg_netd` 对成功的 `/api/theme/live`、`/api/theme/save`、`/api/theme/select(reset)` 补打脱敏状态日志（仅操作类型与字节数，不含皮肤正文）。
- **Discussion #19 社区体验全面收口与商改/配置器加固（`src/hud-java/vwcn/NavZoom.java` + `tools/configurator/` + `tools/shop-recovery/` + `USB/`）**：
  - **裁撤独立 `VW_HUD_4_OkMapSwitch` 模块，方向盘 `OK` 键升级极简二态**：自动探测车机是否装有自定义皮肤，底层沿用 `switch_off` 100% 兼容老车机：
    - **默认智能切换**（未启 `switch_off`）：装有自定义皮肤时 **双击 `OK`（480 ms 判窗）切下一套皮肤、三击 `OK` 切原车地图**；未装自定义皮肤或经典通道下 **0 延迟双击 `OK` 秒切原车地图**；
    - **专注切皮肤模式**（配置器或 `8080` 控制台开启 `switch_off`）：禁用 `OK` 切原车，**0 延迟双击 `OK` 切下一套皮肤**。
  - **「驾驶推荐全套」默认纳入 `8080` 零干扰无线控制台 + 配置器与商改/HiCar 体检补盲（Issues #16/#39/#41/#42）**：桌面 GUI 与 CLI `--preset driver` / `full` 自动包含 `wifi`（免填热点即可保存）；CLI `--verify` 仅强制检查 `web.pin` 不再误要求 `wpa.conf`；GUI 全部模块为「不处理」且无有效写入时禁用「保存到 U 盘」按钮；`tools/configurator/v23.go` 兼容 JSON 风格皮肤名键名并防误匹配 `username`/`filename`；`VW_HUD_1` / `VW_WiFi_Dev` `preflight_readonly_check` 与 `VW_ShopAudit` 扩展扫描 `dio_manager*` 全列表（精准捕获 `dio_manager.real` 商业/HiCar 壳）及 `bundles.properties` 槽位 `97` 第三方占用提示，`VW_ShopAudit` 同步增加 `dio_manager` vs `dio_manager.org`/`dio_manager.real` 的 `cmp -s` 一致性核对（QNX RAM 盘缺少 `cmp` 时自动降级至 `cksum`+大小比对）并过滤正常 `ChallengeResponseAuthentication=no` 误报、跳过 `autorunner` 二进制图片；`VW_HUD_2_ClusterNav/Persist/install.sh` 检测到 `VWClusterNav_v6.jar` 缺失时显式写孤儿 `Persist` 告警；`touareg_netd` 在原厂 `mode=stock` 下不再落盘 `/tmp/wpa_bcm2_ctrl_state`，且 `VW_WiFi_Dev/Persist/install.sh` 的 `stop_temp_dev()` 通过 `had_our_wpa`/`our_bcm2_dhcp`/`wpa_ctrl_netids` 精确判定托管归属，原厂中控 WLAN 托管热点下到期仅停 `sshd`，不再误删原厂 `bcm2` IP（Discussion #35）。
- **核心守护、OTA 与安装链路 6 项 P0 全面加固（`src/clusterd/` + `src/touareg_netd/` + `USB/未选模块/`）**：
  - **`clusterd` 全量切单调时钟 + SHM `fstat` 尺寸校验 + `v23_idle` 熔断闭环**：全文件超时、冷却、存活与静止流看门狗计时切换为 `CLOCK_MONOTONIC`（根治 GPS/NTP 授时跳变误杀黑屏）；`shm_open` 挂载前校验 `fstat` 消除冷启动 `SIGBUS`；`v23_idle` 20 秒启动超时强杀计入 `v23_fail_cnt` 熔断回退；
  - **修复 `/tmp/touareg_setup_pin` 在 QNX `/dev/shmem` `rename()` 必败反锁车主**：改用专用 `write_tmp_file_inplace()` 原地写入初始口令文件并记录告警；
  - **离线 OTA 引擎全链路 P0 加固与 12 项退役开关自动清理（`ota_pubkey.h` + `ota_util.h` + `touareg_netd.c` + `VW_HUD_3` `install.sh`）**：上传包先落内存 `/tmp` 完成 2 槽 Ed25519 公钥轮换表（`OTA_TRUSTED_PUBKEYS`）验签与 SHA-256 校验，**全部通过后再挂载 `/mnt/app` 写 eMMC**；每次备份前清空旧 `.ota_backup/` 并原子写入 `backup.manifest` 实现单批严格原子回滚（并收紧回滚版本号读取截断边界，消除 GCC `-Werror=format-truncation` 告警）；任一组件替换失败同事务自动回滚；禁止 `installed == 0` 伪成功及误改 `ota_version`；OTA 成功与 `VW_HUD_3` U 盘升级同步自动清理 12 项已退役历史排查开关；
  - **修复全屏 CarPlay 卸载误毁并存 CarLife（`VW_FullScreenCarPlay/Update/uninstall.sh`）**：改为调用 `vhpatch revert` 原地无损撤销 CarPlay 补丁并将 `info.txt` 中 `Layout.Carplay.Canvas_Dimension` 对应键值原地还原回原厂 `1152/592`，完整保留同机 `VW_FullScreenCarLife`。
- **Issue #32 专辑封面全链路收口、`MediaBridge` 温和刷新与内置经典皮肤精修（`src/cl_render/v23_media.h` + `src/hud-java/vwcn/MediaBridge.java` + `navbox.c` + `v23_sandbox.h`）**：
  - **`MediaBridge` 句柄复用与重连防抖**：复用缓存服务句柄实现零 `clearNotification` 的 4-attr 温和刷新；单调 tick 计数 + 4 秒防抖合并重连刷新；区分 `DeviceInfo` 首次补齐与真实换机，防止误清已收到的媒体与封面缓存；
  - **专辑封面脱敏滚动诊断、延迟重试与清空竞态加固**：解码日志输出源图宽高 `sw×sh`、文件字节数与耗时，并新增脱敏滚动日志 `/tmp/v23_cover.log` 接入 `8080` 诊断包白名单；解码失败按单调时钟延迟 `300 ms` 自动重试最多 2 次；消除切歌/清空封面竞态并将 `/tmp/media.state` 解析缓冲扩大至 `4096 B` 防截断；
  - **内置默认经典皮肤与弹窗精修**：`V23_DEFAULT_CLASSIC_JS` 左右栏严格互斥绘制导航卡与信息框，支持 `nav_box=2` 常驻待机卡；`navbox.c` 初始口令提示地址更新为 **`10.174.189.1:8080`**。
- **`v23` 皮肤 API 冻结、首页第一性原理重构与仓库瘦身（`tools/preview/` + `README*.md` + `.github/` + `tools/test-packs/`）**：
  - **冻结皮肤脚本 API 并删净 24 处幽灵字段/无效参数**：明确浏览器预览器为布局与数据结构参考沙盒（实车默认稳锁 `30fps`、`ctx.poly` 仅支持凸多边形），彻底删除真机不存在的 3 项 `bus.conf.items/r_items/smooth`、14 个非列表 `*Raw` 与 7 处静默丢弃绘图参数，补齐全部 `bus.media.*` 接口说明并对齐 `apple_music_demo.js` 顶边安全区（`y=200`）与三方逐字节同步；
  - **首页视觉、实车指引纠偏与仓库瘦身**：第一性原理精简中/英/德三语 `README`、新增 GitHub Issue 排障表单与发版防下错指引、同步更新 `USB/AGENTS.md`，清空主干 `tools/test-packs/` 滞留的 10 个历史测试 `.zip`；修正三语 `README`、`docs/03`、`docs/reference/R4` 与 `tools/make_release.sh` 共 6 处隐藏全宽地图两侧半透明圆表盘的实车路径（须在 15 寸中控 **「设置 → 组合仪表」** 关闭，而非短按 `VIEW` 键，Discussion #35），并在 `docs/05` 补记 `MH2p_CN_VWG36_P2661` 实车免升级跑通 12 寸仪表 + 百度地图第二屏 + HUD + 5 车道线验证记录。
- **`8080` 诊断包隐私脱敏补盲与冷启握手头保留（Discussion #19 / Discussion #35，`src/touareg_netd/ota_util.h` + `touareg_netd.c`）**：
  - **补盲 `cl_probe.log` 设备名、`deviceID` 与 6 段 MAC 脱敏（零误伤皮肤名与时间戳）**：`diag_sanitize_line` 新增脱敏 `SessionSetup` pretty-print JSON 行中的 `"name" : "..."`、`"deviceID"`、独立 `ssid=` 键值及行内独立 6 段 `XX:XX:XX:XX:XX:XX` MAC 地址为 `[REDACTED]`，同时严格放行 `theme_status.json` 紧凑皮肤名、`bssid=`、3 段时间戳（`00:01:53`）与常规十六进制报文；
  - **>12 KB 日志前 4 KB 握手头 + 后 10 KB 尾部保留、`dio_cluster.log` 十六进制折叠、`carlife_probe.log` 收集与脱敏 `sloginfo` 关键尾段（Issues #14 / #19 / #35）**：`/api/diag` 对超过 `12 KB` 的白名单日志改采「前 `4 KB` 握手头 + 省略字节分隔行 + 后 `10 KB` 尾部」（按完整行与 UTF-8 字符边界对齐，12~14 KB 重叠区无缝衔接不重复，严守 `256 KB` 总上限），对 `dio_cluster.log` 重复刷屏的 `in_payload (RG)` 十六进制行自动折叠仅保留首末条与准确计数，防止 `Identify` / `INJECT: 0x5200` 与首断 `TearDown` 被尾部刷屏顶出；新增 `execv` + 非阻塞 `poll`（1.5s 硬超时防卡死）采集 QNX `sloginfo` 经关键词过滤（`screen`/`displaymanager`/`nvmap`/`WFD`/`dio_manager`/`dumper` 等）并逐行脱敏的最新尾段（单块上限 `12 KB`，非 QNX 静默跳过）；同时将 `/tmp/carlife_probe.log` 补入 `8080` 白名单与 `VW_HUD_2` / `VW_HUD_3` U 盘日志收集清单（存在即收、缺省零影响）。
- **车机核心产物校验和与验证（全部通过 QNX ARMv7 ABI、`ldqnx.so.2`、`DT_HASH+GNU_HASH`、0 直接 `gl*`、Java `48.0`、Host ASan+UBSan GCC/Clang、Go `-race` 与 `cppcheck` 全量门禁）**：
  - `cl_render`（`1,538,800 B`）：`7cfdcb27d2e51c15cbbbad193bd04b3f9945b0dad879536d0a959585153f2831`
  - `touareg_netd`（`194,476 B`）：`8743180862053bbd1076ecd82d2ecc676800ccbcb943abf908b9e322a01f41b0`
  - `clusterd`（`22,116 B`）：`70c3ed1f5160cf459e59bafbb56e1f70be2ba9aba10a2c3673a8a756d5430d71`
  - `cl_probe.so`（`50,972 B`）：`9e536d34d56bf1fdf4e79eaee211dfb79eabef36eefffbc11e4026c37040de78`
  - `VWClusterNav_v6.jar`（`90,029 B`）：`c26430e2338cb704ecda03b2f810d21351cdd84e0502809ce53722a798122bd6`
  - `VWPopupFilter.jar`（`4,865 B`）：`60a8ddab64f4e7e9728ddc82009894b6f6416656d5059294def9e534f412bb6e`
  - 发布压缩包（`touareg-cn-carplay-mods-v24.3.3.zip`、`touareg-ota-v24.3.3.tar`）的精确 SHA-256 以 GitHub Release 附带的 **`SHA256SUMS.txt`** 与 OTA 包内官方签名清单 **`manifest.sha256`** 为准。

</details>

## v24.3.2

### 车主速览

- **高德白天白闪护盾 + 仪表渲染大提速**：新增针对高德白天瓦片重绘纯白闪的自动稳帧护盾；升级缓存内存预拷贝与 3 槽纹理池，降低仪表帧率抖动并节省约 15 MB 显存。
- **彻底消除临时热点闪断 CarPlay（[#19](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/19)）**：改用原厂 `wpa_supplicant` 零杀进程热注入连热点，不再重启网卡顶断无线 CarPlay。
- **修复老用户覆盖升级 8080 拒连（[#21](https://github.com/a78c7/touareg-cn-carplay-mods/issues/21)）**：覆盖升级 `VW_WiFi_Dev` 时自动复用车机已有密钥，不再误报缺密钥退出。
- **升级建议**：老用户上传 **`touareg-ota-v24.3.2.tar`** 软重启即可；如需同步生效零杀进程热点脚本，顺手 U 盘覆盖刷一次 `VW_WiFi_Dev`。

<details>
<summary>底层实现细节与校验和（开发者 / 进阶查证展开）</summary>

> **高德白天纯白闪护盾 v2 + `v23` 仪表渲染大提速（3 槽缓存内存预拷贝 + 3 槽私有纹理池）+ SHM V2 防覆盖/防假死全链路加固 + `VW_WiFi_Dev` 零杀进程 `wpa_ctrl` 热注入（`AP_SCAN 1` + 零隐私诊断，彻底消除临时热点闪断 CarPlay，Discussion #19）+ 老用户覆盖升级复用既有主机密钥修复（Issue #21）**：本版一次性合并 5 个车机核心组件的底层提速、抗白闪与网络稳定性大升级。已装 `v22.1+` 与 `8080` 无线控制台的车主直接上传 **`touareg-ota-v24.3.2.tar`** 并点「软重启车机」即可无缝更新全部 5 个核心组件；如需同步生效零杀进程 `bcm2` 开机守护脚本与升级旧密钥复用修复，建议顺手下载本版 `zip` 包通过 U 盘覆盖刷入一次 **`VW_WiFi_Dev`**。

- **高德白天纯白闪护盾 v2 + `v23` 仪表渲染大提速与稳定性全链路加固（`src/cl_render/v23_gles.c` + `cluster.c` + `v23_media.h`）**：
  - **高德纯白瓦片重绘护盾 v2（`WHITE_SHIELD`，经典 `v22` 与 `v23` 共用）**：针对实车抓拍证实的高德白天瓦片重绘瞬间突变为 99% 纯白帧现象，在经典白底空帧规则外新增 `tile_whiteout` 突变检测（高亮度 ≥ 240、亮像素 ≥ 94%、边缘锐减至上帧 1/3 以下且亮占比骤增 ≥ 15%），最长护盾保持 650 ms / 20 帧无缝稳住上一有效帧；持续超 650 ms 的正常浅白界面自动放行防卡死；默认禁止解码线程同步写 PPM（仅显式建 `/tmp/v23_dump_shield` 时抓拍）；
  - **渲染路径大提速（卸载 GL 非缓存读阻塞 + 省 ~15 MB 显存）**：非零拷贝路径升级为 **1 块 `nvmap` 暂存 + 3 槽常规 cached 内存（`cpu_buf[3]`）**，由解码线程完成 uncached VRAM → cached RAM 预拷贝，配合 **3 槽私有 GL 纹理池**与默认全图直传（建 `v23_map_roi` 可启实验局部 ROI），大幅降低单帧地图上传耗时；`/tmp/theme_status.json` 升级 `engine_ver: "v24.3.2-music"` 并新增 `map_copy_ms` / `map_roi_mode` / `shm_overruns` 字段；
  - **GL 与硬解边界加固**：新增字形图集帧头 75% 高水位预重置并孤立旧存储（`v23_atlas_orphan_and_reset`）杜绝帧中覆写；`force_clear_next` 防止跳帧后半成品残留；运行中分辨率变化由 `BeginSequence` 优雅退出交由 `clusterd` 无缝重建而不误触熔断；`DecodePicture`/`DisplayPicture` 严格校验表面索引与 VIC Blit 错误码；补齐 `SIGTERM`/`SIGINT` 优雅退出与 `v23_media.h` 后台线程信号屏蔽。
- **SHM V2 防写入中覆盖扩展区 + `cl_probe.so v24.3.2` 防回绕/防假死硬化（`src/cl_render/cluster_h264_shm.h` + `src/cluster-probe/cl_probe.c` + `cl_nal_pack.h`）**：
  - **100% 向后兼容的 SHM V2 尾部扩展区（`ext_magic` + `write_begin`）**：写端 `memcpy` 入环前先原子宣告 `write_begin`，读端 `memcpy` 后调用共享 `cluster_shm_check_mid_overrun()` 精确捕获高码率 IDR 写中覆盖（与旧版 `cl_probe.so` 混装时自动退回 512 KB 保守警戒带，绝不越界访问）；冷启动先等待 `fstat >= CLUSTER_SHM_BASE_SIZE` 消除 0 字节 `SIGBUS` 竞态；
  - **`cl_probe.so` 协议与网络硬化**：抽出独立 `cl_nal_pack.h` 防御 32 位整数回绕并严校 `lensz=1/2/4` 扩展边界；TCP 半包持续 30 s 无字节（连接假死）时自动中止重连而不误杀正常静默画面；逐包心跳写入全程保留 `EXT_V2` 标志位。
- **`VWClusterNav_v6.jar` 与 `clusterd v24.3.2` 防误抢屏精修（`src/hud-java/vwcn/Rebind.java` + `src/clusterd/clusterd.c`）**：
  - `Rebind.java` 引入 `RESTORE_LOCK` 串行保护恢复状态；仅由 `activeContext` 事件触发时在后台线程先实时查 `getActiveDisplayables(4)` 确认仪表屏确实离位再下发 `showDisplayables`（已在位直接跳过，减少无谓重绘抖动，同时捕获途锐固件偶发 NPE 兜底）；`clusterd` 同步更新至 `v24.3.2`。
- **`touareg_netd v24.3.2` + `VW_WiFi_Dev` 零杀进程 `wpa_ctrl` 热注入（`AP_SCAN 1` + 零隐私诊断，#19）与升级旧密钥复用修复（#21）**：
  - **零杀进程热注入、彻底消除临时热点闪断 CarPlay（#19）**：检测到开启中控 WLAN 后的原厂空配置 `wpa_supplicant` 占槽 `bcm2` 时，**严禁 `kill` 原厂进程**（避免触发 `connectionmanager` 重载博通 `devnp-qwdi` 顶断 `bcm0` 4 秒），改为由 `touareg_netd` 直接经 `/var/run/wpa_supplicant/bcm2` 控制套接字动态下发 `ADD_NETWORK` / `SET_NETWORK` / `ENABLE_NETWORK`，关闭时仅 `REMOVE_NETWORK` + `DISCONNECT` 并还原原厂 `ap_scan`，原厂进程毫发无伤；
  - **显式 `AP_SCAN 1` + `SELECT_NETWORK` 强拉与零隐私 `wpa_diag`**：注入前查询原厂 `ap_scan`/`country` 并显式下发 `AP_SCAN 1` + `RECONNECT` + `REASSOCIATE`（修复原厂 `ap_scan=0/2` 导致只扫不连）；未联机时节流输出零隐私 `wpa_diag`（`ap_scan`、`LIST_NETWORKS` 状态、2.4G/5G 扫描数及目标热点命中频段/信号/加密方式，严禁输出任何 SSID/MAC/密码），扫到目标热点自动补发 `SELECT_NETWORK`；
  - **修复老用户覆盖升级 `VW_WiFi_Dev` 误报 `host key missing` 导致 `8080` 拒连（#21）**：`USB/未选模块/VW_WiFi_Dev/Update/install.sh` 改为同时检查 U 盘与车机既有 `$D/ssh_host_ed25519_key`（`-s` 非空），已装旧版的老用户覆盖升级不再提前退出，根除新版 `Persist` 与旧版 `touareg_netd` 错配；`Persist/install.sh` 与 `ota_version` 统一同步至 `v24.3.2`。
- **主机端 ASan + UBSan 单元测试扩充至 5/5（`tests/test_glitch_fixes.c` + `tests/test_netd.c` + `tests/run_c_tests.sh`）**：
  - 新增 `test_glitch_fixes` 验证 SHM V2 ABI / 写中覆盖 / 旧版回退、`cl_nal_pack.h` 回绕防御与 `v23` 3 槽池 / `WHITE_SHIELD` / 图集保护；`test_netd` 扩充真实 `AF_UNIX` 模拟原厂 `wpa_supplicant`（验证 `AP_SCAN 1` 切换与还原、`LIST_NETWORKS`/`SCAN_RESULTS` 零隐私脱敏及 UTF-8 SSID 匹配）。
- **车机 QNX 6.6 ARMv7 二进制 & Java 1.4 校验和（全部实测通过 `/usr/lib/ldqnx.so.2`、`DT_HASH+GNU_HASH`、零直接 `gl*` 未定义符号与 Java `48.0` 校验）**：
  - `cl_render`（`1,526,440 B`，高德纯白闪护盾 v2 + 3 槽缓存预拷贝/私有纹理池提速 + SHM V2 + `v24.3.2-music`）：`d37491bf85414fcc49030e4e0118797765b2f8f1c34320a0803254293264be44`
  - `cl_probe.so`（`56,900 B`，SHM V2 `write_begin` + `cl_nal_pack.h` + TCP 30s 假死保护 + `v24.3.2`）：`6b494d0a59b182490dc08fbf284ce344081009874eb2d6667621b03dad2b2914`
  - `clusterd`（`28,532 B`，`v24.3.2` 对齐）：`04d59e4ab005e4f08ca45df0a6184be2237ec46ce2c72c3256cb9a843d430d6f`
  - `VWClusterNav_v6.jar`（`85,717 B`，`Rebind.java` 防误抢屏后台核验 + Java 1.4 `48.0`）：`a73433ad6ba2a1dd9d63a1b714e506d2b8d8f5ea523a11646461c41e42493d4a`
  - `touareg_netd`（`157,564 B`，标准 QNX `ldqnx.so.2` + 零杀进程 `wpa_ctrl` `AP_SCAN 1` 与零隐私诊断 + `v24.3.2`）：`04703251c8f7d123b77c1ec67d3e31c0f09638030a5a8a19b7ca3dcf32856114`
  - `VWPopupFilter.jar`（`4,536 B`，与 `v24.3.1` 一致）：`fe192806e4465c1d83318ca314a19d8ab3526673b3987417e295f5254c5c5b81`

</details>

## 历史版本归档

`v24.3.1` 及更早（`v18` ～ `v24.3.1`）的完整历史更新日志已移至 **[`docs/CHANGELOG_ARCHIVE.md`](CHANGELOG_ARCHIVE.md)**。
