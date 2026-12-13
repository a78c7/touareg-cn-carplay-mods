# 版本说明（发布时自动取对应版本的一节作为 Release 说明）

## v25.2

### 车主速览

- **新增雷达近距自动弹原厂 360（默认关闭）**：前进低速靠近前/前侧障碍物、雷达响起并逼近到约 45 厘米时自动弹出 360 全景，驶离或挂 P 挡自动收起；等红灯停着不误弹，手动点关后不再反复弹出，在手机 `8080 → 运维` 或电脑「改装设置」里勾选即可开启。
- **新增方向盘上下键直接切皮肤（默认关闭）**：装有自定义皮肤时，按方向盘右侧上下键直接切换上/下一套皮肤，不用再双击 `OK` 键；未装皮肤或切回原车地图时自动恢复正常地图缩放。
- **优化方向盘语音键短按直唤 Siri**：同时装了 Siri 控车时彻底消除新老功能打架，短按一下直接唤出 Siri 且不弹原厂大众语音，再短按一下正常关闭。
- **修复插线有线 CarPlay 下控车面板打不开（[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）**：插线使用有线 CarPlay 时，手机打开控车网页和苹果「家庭」控车全部秒连可用；`8080` 诊断包同步补收控车日志方便排障。
- **怎么升级**：需要更新 Siri / 家庭有线控车或新版电脑工具的车主，下载 **`touareg-cn-carplay-mods-v25.2.zip`** 拷进 U 盘刷一次（老配置与家庭配对自动保留）；只升级雷达 360 与方向盘上下键切皮肤的老车主，直接上传 **`touareg-ota-v25.2.tar`** 手机在线升级即可。

<details>
<summary>底层实现细节与校验和（开发者 / 进阶查证展开）</summary>

> **雷达近距红区/45 cm 自动弹原厂 360（`radar_360_on`，7 重防误触 + 实车毫秒级日志标定）+ 方向盘上下键直接切皮肤（`ud_theme`）+ 方向盘语音键短按直唤 Siri 97/99 槽位防双触发让位 + Issue `#14` 有线 CarPlay 纯 IPv6 全链路打通（`vw_homekit` `carplay0` IPv6 mDNS + `touareg.local` `AAAA` 广播 + 单进程 `poll()` `[::]:6001 -> 127.0.0.1:6001` 透明代理 + 403 源 IP 日志 + `8080` 诊断包补收控车日志）**：本版全部核心能力均经途锐 CR7 实车有线 + 无线全链路实测验收。

- **雷达近距自动弹原厂 360（`src/hud-java/vwcn/TurnAssist360.java` + `src/touareg_netd/` + `tools/configurator/` + `USB/未选模块/VW_HUD_3_CarPlayCluster/Update/install.sh`）**：
  - 与「低速转向联动 360」共享单状态机，新增独立默认关闭开关 `radar_360_on`（未开启时不订阅雷达 16 探头与蜂鸣器回调，零额外总线开销；支持 `/tmp/radar360_probe` 诊断日志）；
  - **7 重防误触 + 实车毫秒级标定**：仅前进挡行进中（`0.5–12 km/h`，等红灯静止绝不弹）+ 蜂鸣发声（`DSIGeneralVehicleStates.ATTR_ACOUSTICPARKINGSYSTEM=6`）+ 前/前侧 8 探头精确匹配（排除 `11..15` 故障/越界码）：极近红区 `level==3`（`≤29 cm`）`100 ms` 瞬弹、中近橙区 `level==2` 且精确距离 `1..45 cm` 持续 `250 ms` 提前弹出；
  - 原厂已弹左侧 OPS 小雷达条（`popup=4`）时直接调用 `showParkingPopup(8/3, 2, 2, 15, 0)` 一步升级 360（实车实测 34 cm 触发后 `279 ms` 点亮四路影像，800 ms 未亮自动补发 `setPDCPLASystemState` 兜底）；R 挡/PLA 绝对放手；手动关闭后锁死至车速 `≥20 km/h` 或 60 秒且离开近距区；退场时若仍在黄/橙区优雅降回 OPS 小条，挂 P/N 挡立即收起。
- **方向盘上下键直接切换自定义皮肤（`src/hud-java/vwcn/NavZoom.java` + `src/touareg_netd/` + `tools/configurator/` + `install.sh`）**：
  - 新增默认关闭开关 `ud_theme`（持久化 `/mnt/app/eso/bin/apps/cluster/ud_theme` + 临时 `/tmp/vwcn_ud_theme`，`refreshConfig()` 每 2s 刷新，回调线程零 Flash `stat()`）；
  - 在 `v23` 自定义皮肤激活态下，截获方向盘右侧上下键 `incrementZoomIndex` / `decrementZoomIndex`（300 ms 单调时钟防抖，同步吞掉伴随的 `deactivateAutozoom` 防误计 OK 键），直接写 `"next #seq"` / `"prev #seq"` 至 `/tmp/v23_theme_select`（遵循 `zoom_flip` 方向设置）；开启后 OK 键双击不再占用切皮肤等待窗，未启 `switch_off` 时 0 延迟双击切原车地图；无自定义皮肤或切回原车地图时自动回退正常地图缩放。
- **方向盘语音键短按直唤 Siri 97/99 槽位协同让位（`src/voice-climate/src/vwvc/PttSiriInterceptor.java` + `src/hud-java/vwcn/SiriShort.java` + `VoiceClimateE2ETest.java`）**：
  - 槽位 99 `PttSiriInterceptor` 成功 hook `SystemKeyUtil.mapKeyId2Listeners` 拦截原厂大众语音后，设置同 JVM 属性 `vw.ptt.siri.hooked=1`（`restoreAllHooks()` 时置 `"0"`）；
  - 槽位 97 `SiriShort` 检测到该属性时静默让位，根治双装 97+99 槽位且开启 `siri_short` 时二次触发把 Siri 秒关的冲突；仅装 97 槽位的老用户仍走 `SiriShort` 兜底，100% 向后兼容；`VoiceClimateE2ETest` 扩充至 **273 项全绿**。
- **Issue `#14` 有线 CarPlay 纯 IPv6 全链路打通与控车诊断补盲（`src/voice-climate/` + `src/touareg_netd/touareg_netd.c` + `tools/tests/`）**：
  - **实车定位 QNX 6.6 + IBM J9 `foun11` 双重限制**：实车实测有线 CarPlay 私有口 `carplay0` 为纯 IPv6 链路本地接口（`v4=0, v6=1`），且 QNX `net.inet6.ip6.v6only=1` 下原厂 J9 `ServerSocket` 仅支持 IPv4、Java `MdnsResponder` 亦无法发现纯 IPv6 `carplay0`；
  - **C 层 `vw_homekit` 全栈治本**：`hap_mdns.c` 自动发现纯 IPv6 `carplay0`/`ncm*`（清零 BSD/QNX KAME 嵌入 scope_id）、广播 `AAAA` 并补发 `touareg.local` 别名 `A`/`AAAA` 应答；`vw_homekit.c` 新增独立 `[::]:7100` HAP 监听及单进程非阻塞 `poll()` 透明代理 `[::]:6001 -> 127.0.0.1:6001`（最多 4 路并发、30s 空闲回收，复用 CarPlay IPv6 scope 白名单，非 CarPlay 接口直接回 403 并记源 IP）；实车有线 CarPlay 验证 `fe80::` 直连 `:7100` 与 `:6001` 全部秒通；
  - **`VoiceHttpServer.java` & `MdnsResponder.java` 同步加固**：兼容 IPv6 链路本地/`::1`/IPv4-mapped 鉴权与 `AAAA` 编码，403 拒绝时精确记录源 IP 与网卡并在响应中提示无线地址；`touareg_netd.c` 的 `SYS_LOG_ALLOW` 纳入 `vw_voice_climate.log` 与 `vw_homekit.log`，随 `8080` 诊断包自动脱敏采集。
- **本版车机核心产物、可选控车模块与皮肤/快捷指令校验和（全部通过 QNX 6.6 ARMv7 ABI、`ldqnx.so.2`、Java `48.0` Foundation 1.1、Host ASan+UBSan、HAP 23/23 E2E、Java 273 项 E2E、Go `-race`、`cppcheck` 12 核与 16 场景商改沙盒全量门禁）**：
  - `VWClusterNav_v6.jar`（`122,424 B`，97 槽，**本版重编**：雷达 45 cm 提前弹 360 + 上下键切皮肤 `ud_theme` + `SiriShort` 让位 + `v25.2`）：`ec3de3bfdc0847871d10422da4d2269af8de6a769944dab64a3f216e92809395`
  - `touareg_netd`（`194,500 B`，**本版重编**：`radar_360_on`/`ud_theme` 开关 + 诊断包补收控车日志 + `v25.2`）：`6ae603fcf9c29d62f5ea023269118511058b3ffd310800b7c0c467b7275dfe96`
  - `VWVoiceClimate.jar`（`169,733 B`，99 槽，**本版同源重编**：`PttSiriInterceptor` 协同标志 + IPv6/403 源 IP 日志）：`93139176b764cf06060523e6bc8068e8c5b947d8dd13da26013e4d265d642c1f`
  - `vw_homekit`（`194,620 B`，QNX ARMv7 HAP-IP，**本版同源重编**：纯 IPv6 `carplay0` mDNS + `touareg.local` `AAAA` + `[::]:7100` & `[::]:6001` 透明代理）：`09239361c83f2e23529312fc7bbf20f3df6859e786bbc8a2fd98453df9aa5de8`
  - `cl_render`（`1,514,060 B`，与 `v25.0` 一致）：`4cdbbe50270b7e80f200df86c1fe5e04e5c29257904d87ac85e80bf97d3ba5be`
  - `clusterd`（`26,364 B`，与 `v25.0` 一致）：`b56d52d69f58d01052e7636e8118b884485ae80439dc81fc7732c205812027c4`
  - `cl_probe.so`（`50,984 B`，与 `v25.0` 一致）：`76d440bd26f9f95b07b2ba16882f9ce05eaa36042f2dc83b6baf6a775d047666`
  - `vhpatch` / `vhpatch_carlife`（`63,048 B`，与 `v25.0` 一致）：`e897a991e3a56e90564fe72214032f8e3318c860f4f69c2470d70b4b092a67ea`
  - `carlife_probe.so`（`29,992 B`，与 `v25.0` 一致）：`22db73b8e96017da6fdc9d677c62f1b420ec2302d9adad092f405ffe89038963`
  - `VWPopupFilter.jar`（`6,166 B`，98 槽/让权，与 `v25.0` 一致）：`065c6c6b0f55257ac8bd3bf8c3461479299b6cc33ee89d4e24c61899e3b38db1`
  - `ultra_dual_theme.js`（`17,975 B`，与 `v25.0` 一致）：`1e7ab13268ad2e617ba220c83ad0cdfd0535205d77a59128fa7cd0bc68a70a2f`
  - `vinyl_music_theme.js`（`16,194 B`，与 `v25.0` 一致）：`d142ac0abbf4600200c950af310140cc59482cb73b6cd9172dd112e0717e5d1d`
  - `途锐全车AI控车.shortcut`（`22,404 B`，匿名签名）：`a5966ef6b610a8925c50d0079cf56133fc580e87cd8d34af6e97b2a1ab78b800`
  - `途锐下车查车快照.shortcut`（`23,239 B`，匿名签名）：`91c297d5cd7afcd607e9b20d1f40533cd05a14d389e84450ae71335ff54e9778`
  - 发布压缩包（`touareg-cn-carplay-mods-v25.2.zip`、`touareg-ota-v25.2.tar`）的精确 SHA-256 以 GitHub Release 附带的 **`SHA256SUMS.txt`** 与 OTA 包内官方签名清单 **`manifest.sha256`** 为准。

</details>

## v25.1

### 车主速览

- **手机传皮肤自动开引擎**：在手机 `8080` 网页保存自定义皮肤时，会自动帮您打开皮肤引擎，重启就能直接生效，不再出现“传完没反应”。
- **语音控空气悬挂加了车速保护**：降到最低（装载模式）仅限停车或低速可用，升到最高（举升模式）车速超过 30 km/h 自动拦截，防止行车误喊；驾驶模式和启停照常随时可调。
- **修复地图上移设置超限（[#44](https://github.com/a78c7/touareg-cn-carplay-mods/issues/44)）**：调节仪表地图上移数值时自动限制上限，不会再填超失效，顺手加强了白闪排查日志（[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）。
- **怎么升级**：首次安装或要更新 Siri 控车与电脑工具，下载 **`touareg-cn-carplay-mods-v25.1.zip`** 拷进 U 盘刷一次（老配置和家庭配对自动保留）；已装 `8080` 只升级无线控制台的老车主，直接用 **`touareg-ota-v25.1.tar`** 手机在线升级。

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

- **新增 Siri / Apple「家庭」全车控车（可选装）**：连 CarPlay 后可直接喊 Siri 控制三区空调、座椅加热/通风/按摩、方向盘加热、30 色氛围灯、7 种驾驶模式、空气悬挂升降、启停和抬头显示，并附带手机控车页与 2 条快捷指令（支持下车忘关车窗/天窗/车门/后备箱提醒；建议在「家庭」App 单独建一个「途锐」家庭配对，详见 [控车指南](https://github.com/a78c7/touareg-cn-carplay-mods/blob/main/docs/09-Siri%E4%B8%8E%E5%AE%B6%E5%BA%AD%E6%8E%A7%E8%BD%A6.md)）。
- **新增开机自动关启停 & 低速打灯弹 360（默认关闭）**：在电脑「改装设置」或手机 `8080 → 运维` 勾选即可开启，无对应硬件车型自动跳过。
- **新增大字双主题皮肤、黑胶音乐皮肤与指南针航向**：仪表数据扩至 52 项（新增实时航向角），支持选装大字导航 + 旋转黑胶音乐皮肤，方向盘双击 `OK` 键切换。
- **车机更稳更省内存**：修好了高德白天偶发闪白、左信息框瞬闪和切屏掉帧，节省约 30 MB 内存。
- **怎么升级**：首次安装或要装 Siri 控车/新版电脑工具，下载 **`touareg-cn-carplay-mods-v25.0.zip`** 用 U 盘刷入；已装 `8080` 只升底座的老车主可直接用 **`touareg-ota-v25.0.tar`** 手机在线升级。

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

## 历史版本归档

`v24.3.2` 及更早（`v18` ～ `v24.3.2`）的完整历史更新日志已移至 **[`docs/CHANGELOG_ARCHIVE.md`](CHANGELOG_ARCHIVE.md)**。
