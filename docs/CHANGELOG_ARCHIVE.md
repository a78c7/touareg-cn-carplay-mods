# 历史版本说明归档（v18 ～ v25.2）

[← 返回近期版本说明（v25.3+）](RELEASE_NOTES.md)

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

## v24.3.2

> **高德白天纯白闪护盾 v2 + `v23` 仪表渲染大提速（3 槽缓存内存预拷贝 + 3 槽私有纹理池）+ SHM V2 防覆盖/防假死全链路加固 + `VW_WiFi_Dev` 零杀进程 `wpa_ctrl` 热注入（`AP_SCAN 1` + 零隐私诊断，彻底消除临时热点闪断 CarPlay，Discussion #19）+ 老用户覆盖升级复用既有主机密钥修复（Issue #21）**：本版一次性合并 5 个车机核心组件的底层提速、抗白闪与网络稳定性大升级。

- **高德白天纯白闪护盾 v2 + `v23` 仪表渲染大提速与稳定性全链路加固（`src/cl_render/v23_gles.c` + `cluster.c` + `v23_media.h`）**：新增 `tile_whiteout` 突变检测（最长护盾 650 ms / 20 帧）；非零拷贝路径升级为 1 块 `nvmap` 暂存 + 3 槽常规 cached 内存（`cpu_buf[3]`）+ 3 槽私有 GL 纹理池省 ~15 MB 显存；新增字形图集 75% 高水位预重置与 `BeginSequence` 分辨率变化优雅重启。
- **SHM V2 防写入中覆盖扩展区 + `cl_probe.so v24.3.2` 防回绕/防假死硬化**：新增 100% 向后兼容 `ext_magic` + `write_begin` 尾部扩展区、独立 `cl_nal_pack.h` 防御 32 位回绕与 30 s 假死重连。
- **`VWClusterNav_v6.jar` 与 `clusterd v24.3.2` 防误抢屏精修**：`Rebind.java` 增补 `RESTORE_LOCK` 与后台实时核验 `getActiveDisplayables(4)` 防无谓重绘。
- **`touareg_netd v24.3.2` + `VW_WiFi_Dev` 零杀进程 `wpa_ctrl` 热注入（#19）与升级旧密钥复用修复（#21）**：禁止 `kill` 原厂 `wpa_supplicant` 改为 `/var/run/wpa_supplicant/bcm2` 动态热注入与显式 `AP_SCAN 1` + 零隐私 `wpa_diag`；覆盖升级自动复用既有 `$D/ssh_host_ed25519_key`。
- **车机 QNX 6.6 ARMv7 二进制 & Java 1.4 校验和**：
  - `cl_render`（`1,526,440 B`）：`d37491bf85414fcc49030e4e0118797765b2f8f1c34320a0803254293264be44`
  - `cl_probe.so`（`56,900 B`）：`6b494d0a59b182490dc08fbf284ce344081009874eb2d6667621b03dad2b2914`
  - `clusterd`（`28,532 B`）：`04d59e4ab005e4f08ca45df0a6184be2237ec46ce2c72c3256cb9a843d430d6f`
  - `VWClusterNav_v6.jar`（`85,717 B`）：`a73433ad6ba2a1dd9d63a1b714e506d2b8d8f5ea523a11646461c41e42493d4a`
  - `touareg_netd`（`157,564 B`）：`04703251c8f7d123b77c1ec67d3e31c0f09638030a5a8a19b7ca3dcf32856114`
  - `VWPopupFilter.jar`（`4,536 B`）：`fe192806e4465c1d83318ca314a19d8ab3526673b3987417e295f5254c5c5b81`

## v24.3.1

> **实车日志锁定 3 项关键热修（`v23` 专辑封面/毛玻璃永远黑框 + `v24.3` `touareg_netd` QNX 链接器 ABI 修正 + `VW_WiFi_Dev` 临时热点被原厂 `wpa_supplicant` 拦截/180s 降频与 `P2838` 8080 启动干等 63s，Discussion #19 & Issue #21）+ 全系 CR7 浅色 UI 统一 / 吸顶模拟仪表 / 手机 5 列 2 字防重叠控制台 / 零隐私主页新图**：本补丁版直接合并了社区实车诊断包锁定的底层 Bug 热修与最新交互视觉翻新。已装 `v22.1+` 与 `8080` 无线控制台的车主上传 **`touareg-ota-v24.3.1.tar`** 并点「软重启车机」即可立刻点亮 `v23` 专辑封面毛玻璃底图并启用新版防重叠控制台（`v24.3` 误带 Linux 链接器的 `touareg_netd` 已在本版彻底重建为标准 QNX 6.6 `/usr/lib/ldqnx.so.2`）；如需同步生效「临时开启热点 / SSH」与 `P2838` 快速就绪脚本修复，请下载本版 `zip` 包通过 U 盘覆盖刷入一次 **`VW_WiFi_Dev`**。

- **修复 `v23` 专辑封面与毛玻璃底图永远停在音符占位图（`src/cl_render/v23_gles.c` + `tools/tests/test_v23_theme.c`，Discussion #19）**：
  - **补齐 `allow_cover_decode` 按需解码门控**：此前结构体清零后全代码库漏将 `allow_cover_decode` 置 `1`，导致异步封面解码线程从未被唤醒、全车型封面始终黑框/音符占位。现已在主循环按用户皮肤激活状态自动开启（内置默认经典皮肤仍保持 0 开销），并在 `v23_op_draw_cover_blur()` / `v23_op_draw_cover()` 入口加兜底唤醒；
  - **新增纯数字封面诊断字段与主机单测**：`/tmp/theme_status.json` 更新 `engine_ver: "v24.3.1-music"` 并追加零隐私诊断字段 `media_cover` / `media_dec_ok` / `media_dec_fail`；`tools/tests/test_v23_theme.c` 新增基于 `tools/preview/apple_music_demo.js` 的 3 项音乐原语 ASan + UBSan 单元测试。
- **修复 `v24.3` `touareg_netd` 误带 Linux 动态链接器 ABI 问题 + 精确识别受管 `wpa_supplicant` & 锁定临时热点 `5s` 快扫（`src/touareg_netd/touareg_netd.c`）**：
  - **标准 QNX 6.6 工具链重建 `touareg_netd`**：修复 `v24.3` 二进制误带 `/usr/lib/ld.so.1` 在 QNX 6.6 车机无法启动的问题，重新通过标准交叉编译链产出 `/usr/lib/ldqnx.so.2` + `DT_HASH + GNU_HASH` 标准可执行文件，并 100% 内嵌最新 `web_ui.html`；
  - **精确区分原厂与受管 `wpa_supplicant` 进程**：`refresh_proc_flags()` 升级为 `pidin -F '%n %A'`（512B 行缓冲）精确匹配 `wpa_supplicant` + `wifi_dev/wpa.conf`，避免把开启中控 WLAN 后的原厂空配置进程误报为 `wpa_running=1`；
  - **按需临时热点绝不降频至 `180s`**：主循环判定 30 分钟临时热点模式（`temp_dev_remain > 0`）期间始终锁定 `SCAN_INTERVAL=5s` 快连；仅旧版常驻模式（`auto_bcm2`）在空闲满 45s 后按 CarPlay/车速节流为 `180s / 20s`；两者均为 0 时绝不干预原厂 `wpa_supplicant`。
- **修复 `VW_WiFi_Dev` 临时热点被原厂进程拦截 & 缩短 `P2838` 8080 就绪等待（`USB/未选模块/VW_WiFi_Dev/{Persist,Update}/install.sh`，Discussion #19 & Issue #21）**：
  - **精确接管与安全清理**：`ensure_hostapd_bcm0()` 精确匹配 `ap.config.bcm0`（兼容原车移动热点 `bcm1`）；`start_temp_dev()` 精确检查带 `wifi_dev/wpa.conf` 的受管进程，若发现原厂空配置 `wpa_supplicant` 占着 `bcm2` 先温和释放并清理控制套接字后再拉起受管进程；`stop_temp_dev()` 仅停止带 `wifi_dev/wpa.conf` 的进程并仅在确实停止过受管进程时才清 `bcm2` IP 与恢复 `bcm0`，杜绝误杀原厂进程及无故撞断 `bcm0` 4 秒；
  - **无 `startupFinishedFlag` 车型提前就绪**：针对部分 `P2838` 固件开机不写 `/tmp/startupFinishedFlag` 导致零干扰模式干等 63s 才启 `8080` 的问题，开机满 15s 且 `bcm0` 已获 `10.x` 地址即提前结束等待并拉起 `touareg_netd`；`ota_version` 同步更新为 `v24.3.1`。
- **全系 CR7 科技蓝明亮浅色 UI 统一、吸顶模拟仪表、手机 5 列 2 字防重叠与零隐私主页新图**：
  - **桌面「改装设置」顶部 12 寸模拟仪表盘默认吸顶 + 滚动自动紧凑收窄**，编辑 51 项仪表数据时无需来回翻页即可实时对照；浏览器 1:1 模拟器（`tools/preview/index.html`）同步统一为 CR7 科技蓝浅色风格；
  - **手机 `8080` 无线控制台窄屏排版根治**：顶栏标签改为 5 列等宽 2 字标签（`仪表 | 大屏 | 运维 | 日志 | 网络`），卡片标题增加 `flex-wrap: wrap`，彻底消除窄屏手机标签折行重叠；
  - **全套主页与文档配图 100% 模拟零隐私零元数据翻新**：同步重制 `cluster.png`、`configurator.png`、`wireless_console.png`。
- **车机 QNX 6.6 ARMv7 二进制 & Java 1.4 校验和（全部实测通过 `/usr/lib/ldqnx.so.2`、`DT_HASH+GNU_HASH`、ABI 与 Java `48.0` 校验）**：
  - `cl_render`（`1,522,308 B`，修复封面解码门控 + `v24.3.1-music` 诊断字段）：`767713c5b1b547f77e331d2dc6ea65f3a49976211d20594e6bfbb52411008aff`
  - `touareg_netd`（`145,268 B`，标准 QNX `ldqnx.so.2` 重建 + `wpa.conf` 精确识别/5s 锁频 + 5 列 2 字防重叠界面）：`d282eee1238d2b0ac120f113f1942560b3e7cd8dab6f5fa694b6eb25f48af619`
  - `cl_probe.so`（`56,940 B`，与 `v24.2` 一致）：`e3aca05ad265b125d0e74947eb2932cd28227449bcbe8668fe460498342c2461`
  - `clusterd`（`28,532 B`，与 `v24.2` 一致）：`bc70fbd5881aec2ddcbed5df9bd3e2df88156e60575379a0c6069436b9335174`
  - `VWClusterNav_v6.jar`（`85,194 B`，与 `v24.2` 一致）：`d2d3b7f72c6fbb23f456475ce3999563cc223202cd3638e611f83d64d327aa39`
  - `VWPopupFilter.jar`（`4,536 B`，与 `v24.2` 一致）：`fe192806e4465c1d83318ca314a19d8ab3526673b3987417e295f5254c5c5b81`

## v24.3

> **桌面「改装设置」全新交互重构（顶部常驻 12 寸途锐模拟仪表盘、免翻页所见即所得）+ 车机 `8080` 无线控制台与 1:1 模拟器全系明亮浅色风格统一 + 无线控制台免填热点零门槛保存 + 全套文档与零隐私效果图翻新**：本次升级重点优化普通车主的装机与调表体验——打开 U 盘「改装设置」即可在顶部看到实时联动的途锐 12 寸全液晶仪表模拟屏（支持日/夜地图、导航/巡航、ACC 避让切换，点击左右框直接编辑，无需反复翻页找预览图）；`8080` 手机控制台（支持一键切换夜间）与浏览器 1:1 试驾模拟器同步升级为统一明亮风格；修复勾选「手机无线控制台」时仍强制填热点的历史校验（现支持 0 热点保存、直接走无线 CarPlay `10.174.189.1:8080`），并补齐发布包内 `v23皮肤模板/apple_music_demo.js`。已装 `v22.1+` 与 `8080` 无线控制台的车主直接上传 `touareg-ota-v24.3.tar` 并点「软重启车机」即可体验全新明亮版手机控制台；如需体验新版电脑端「改装设置」，直接下载本版 `zip` 包解压到 U 盘即可。

- **桌面「改装设置」交互与视觉全面升级（`tools/configurator/`）**：
  - **顶部常驻实时途锐 12 寸模拟仪表盘**：支持日/夜地图、导航中/巡航、ACC 巡航遮挡避让实时预览，直接点击模拟屏左框/右框切换编辑侧，勾选项、氛围灯主色、车标上移高度、大字导航卡与 `W-HUD` 徽章改动毫秒级所见即所得，彻底告别旧版要往下翻三四页才能看预览的割裂感；
  - **清晰 4 标签分区 + 底部常驻保存栏**：收拢为「① 选装功能 / ② 仪表盘与皮肤 / ③ 无线控制台 / ④ U 盘工具」，2 列核心与扩展功能卡片一目了然，底部固定栏实时汇总待刷项并一键「保存到 U 盘」；
  - **无线控制台免填热点零门槛保存（`wifi.go` + `wifi_test.go`）**：对齐 `v24.2` CarPlay 零干扰架构，安装 `VW_WiFi_Dev` 时仅需填写 6～16 位管理口令即可保存（热点列表默认留空可选，仅在需要电脑 SSH 调试时按需填写）；
  - **发布包模板补齐（`tools/make_release.sh`）**：正式 `zip` 包的 `v23皮肤模板/` 目录同步附带 `apple_music_demo.js` 音乐封面歌词范例。
- **全系界面统一明亮浅色风格 + 手机端排版加固（`src/touareg_netd/web_ui.html` + `tools/preview/index.html`）**：
  - **`touareg_netd v24.3` 手机 `8080` 控制台**：默认切换为清爽明亮浅色界面并与桌面端风格对齐，顶栏新增 `🌙 夜间 / ☀ 日间` 一键切换（本地记忆）；修复窄屏手机下 `Wi-Fi/SSH` 标签换行、行驶中红色只读徽章挤压顶栏按钮与 SSH 命令断词问题；
  - **1:1 浏览器试驾模拟器（`tools/preview/index.html` & `web/v23_preview.html`）**：外围操作台同步升级为明亮清爽风格，保留中间 1920×639 车机黑底屏幕区。
- **仓库门面与版本记录精简整理**：
  - 更新 `docs/img/configurator.png` 与 `docs/img/wireless_console.png` 为 100% 模拟零隐私 2x 高清界面图；
  - 精简 `README.md` / `README.en.md` / `README.de.md` 并同步 `v24.2+` CarPlay 零干扰直连说明；将 `v23.6` 及更早历史更新日志归档至 [`docs/CHANGELOG_ARCHIVE.md`](CHANGELOG_ARCHIVE.md)。
- **车机 QNX 6.6 ARMv7 二进制 & Java 1.4 校验和（全部通过 `DT_HASH+GNU_HASH`、ABI 与 Java `48.0` 校验）**：
  - `touareg_netd`（`165,748 B`，更新明亮界面与 `v24.3`）：`117cc7568d0152fd085c71dbc0c01baa01cb24b1ac783b756a632817a9b15339`
  - `cl_probe.so`（`56,940 B`，与 `v24.2` 一致）：`e3aca05ad265b125d0e74947eb2932cd28227449bcbe8668fe460498342c2461`
  - `cl_render`（`1,522,308 B`，与 `v24.2` 一致）：`0830f71e579cc054be702f227c4701377f274525e418ade5a4f7403f7b8eb6e0`
  - `clusterd`（`28,532 B`，与 `v24.2` 一致）：`bc70fbd5881aec2ddcbed5df9bd3e2df88156e60575379a0c6069436b9335174`
  - `VWClusterNav_v6.jar`（`85,194 B`，与 `v24.2` 一致）：`d2d3b7f72c6fbb23f456475ce3999563cc223202cd3638e611f83d64d327aa39`
  - `VWPopupFilter.jar`（`4,536 B`，与 `v24.2` 一致）：`fe192806e4465c1d83318ca314a19d8ab3526673b3987417e295f5254c5c5b81`

## v24.2
> **手机无线控制台重构为「CarPlay 零干扰 + 按需临时热点/SSH」模式 + `v23` 零闪屏仪表引擎 `RGB565`/动态 ROI 提帧与 CarPlay 音乐封面歌词桥接 + `cl_probe.so` 非阻塞防卡死诊断增强 + 去除默认 `vis0` 防黑屏全套对齐**：`VW_WiFi_Dev v24.2` 开机默认不再扫描 `bcm2` 热点、不再改写原厂 `pf` 防火墙、不再常驻 `sshd`，彻底消除博通单芯片后台扫频对无线 CarPlay（`bcm0`）的干扰；手机连无线 CarPlay 直接打开 `http://10.174.189.1:8080`（HTTP/1.1 Keep-Alive 长连接复用）即可调表与升级，仅在需要电脑 SSH 调试时点击网页「临时开启热点 / SSH（30 分钟）」按需拉起并自动回收。同时 `cl_render` 在 `v24.1` 零黑闪双纹理基础上升级 `RGB565` 上传、动态可见区 ROI 裁剪、智能 `glFinish` 及 CarPlay 音乐封面/歌名/歌词主题接口；`cl_probe.so` 接收循环改非阻塞 `poll(200ms)` 防止静默期阻塞唤醒命令；`clusterd` 与 `VWClusterNav_v6.jar` 同步去除默认 `vis0` 强制切屏。已装 `v22.1+` 与 `8080` 无线控制台的车主直接上传 `touareg-ota-v24.2.tar` 并点「软重启车机」即可完成核心组件离线升级；若要同时启用新版零干扰开机守护脚本，推荐通过 U 盘覆盖刷入 `VW_WiFi_Dev` 一次。

- **手机无线控制台重构为「CarPlay 零干扰 + 按需临时热点/SSH」（`src/touareg_netd/` + `USB/未选模块/VW_WiFi_Dev/`）**：
  - **开机默认零 `bcm2` 扫频、零 `pfctl` 改写、零 `sshd`**：`touareg_netd v24.2` 主监听 CarPlay 无线网卡 `bcm0`（`10.174.189.1:8080`，6 槽 HTTP/1.1 Keep-Alive 池，不触碰原厂 `pf` `max-src-conn 8` 限流），无需开手机热点即可直接调仪表与传皮肤；无 `wpa.conf` 时亦允许直接刷入安装，热点配置可在 8080 网页后补；
  - **按需临时开启热点 / SSH（30 分钟自动回收）**：在 8080 网页「开发 / SSH」页点一下按钮即按需拉起 `sshd`（端口 2012）、`pf bcm2` 规则与 `wpa_supplicant`（纯 `ksh` 算术倒计时，不依赖墙上时钟），点击「立即关闭」、倒计时结束或车机重启后自动彻底清理回到零干扰状态（兼容老用户建 `auto_bcm2` 保持开机常开热点）；
  - **跨固件与可靠性加固**：`Persist/install.sh` 补充 `P2497` 固件通过 `/tmp/wpa_bcm2.log`（`CTRL-EVENT-CONNECTED`）判定热点联机的兜底逻辑；`touareg_netd` 加固 `/dev/shmem` 倒计时文件读取防止并发截断闪烁。
- **`v23` 仪表渲染引擎提帧与 CarPlay 音乐封面/歌词桥接（`src/cl_render/` + `src/hud-java/vwcn/MediaBridge.java` + `tools/preview/`）**：
  - **零闪屏提帧通道（`RGB565` + 动态 ROI + 智能 `glFinish`）**：在 `v24.1` 纯 Pitch-Linear + 双私有纹理乒乓零闪屏基础上，自动探测 Tegra VIC `YV12 -> RGB565` 硬件转换（带宽减半）并结合主题实际可见区域动态裁剪 ROI + 缓存 RAM Pack，全屏不透明地图跳过阻塞式 `glFinish`（仅局部透明/清屏帧自动同步），在保持 30fps 零闪屏的同时显著降低 GPU 负载；
  - **CarPlay 音乐封面与歌词主题接口**：新增 `MediaBridge.java` 监听原车媒体信息并通过 `/tmp/media_cp.state` 与 `v23_media.h`（内置公有领域 `stb_image.h` 解码）向自定义主题暴露歌名、歌手、专辑、进度与封面纹理，配套 `tools/preview/apple_music_demo.js` 范例与预览器/文档更新。
- **`cl_probe.so v24.2` 接收防阻塞与断链诊断增强（`src/cluster-probe/cl_probe.c`）**：
  - 将流 111 接收主循环改为 `poll(200 ms)` 非阻塞轮询，流静默期间仍及时处理 `/tmp/cl_alt_cmd`（使 `clusterd` 看门狗发送的 `wake` 唤醒命令真正生效），并在静默期输出每 2 秒心跳与慢写耗时诊断日志；端口优选列表调整为 `6200 / 6100 / 5010 / 6000`（避开 `7100` 等其它本机端口）。
- **`clusterd v24.2` + `VWClusterNav_v6.jar` 防黑屏全套对齐（`src/clusterd/clusterd.c` + `src/hud-java/vwcn/Rebind.java`）**：
  - 统一去除默认 `vis0` 强制切屏并增加 `clusterd` `LD_LIBRARY_PATH` 自愈，降低切屏黑屏概率。
- **车机 QNX 6.6 ARMv7 二进制 & Java 1.4 校验和（全部通过 `DT_HASH+GNU_HASH`、ABI 与 Java `48.0` 校验）**：
  - `cl_probe.so`（`56,940 B`）：`e3aca05ad265b125d0e74947eb2932cd28227449bcbe8668fe460498342c2461`
  - `cl_render`（`1,522,308 B`）：`0830f71e579cc054be702f227c4701377f274525e418ade5a4f7403f7b8eb6e0`
  - `clusterd`（`28,532 B`）：`bc70fbd5881aec2ddcbed5df9bd3e2df88156e60575379a0c6069436b9335174`
  - `VWClusterNav_v6.jar`（`85,194 B`）：`d2d3b7f72c6fbb23f456475ce3999563cc223202cd3638e611f83d64d327aa39`
  - `touareg_netd`（`145,268 B`）：`bbfb1efc17dfe4351e70288ba22f82de8fe3566a2d7ce15cf03d9100dffa0b94`
  - `VWPopupFilter.jar`（`4,536 B`，与 `v24.1` 一致）：`fe192806e4465c1d83318ca314a19d8ab3526673b3987417e295f5254c5c5b81`

## v24.1
> **彻底根治 `v23` 皮肤引擎偶发单帧黑闪（#14 经 9 轮实车 A/B 对照 100% 锁定根因）+ 双私有纹理乒乓缓冲优化帧率 + 修复偶发 44~54 ms 调度抖动导致的 1 帧换肤变形闪动**：通过国行 `P2869` 实车 9 轮严谨对照（含同开机开关翻转与 `glFinish()` 复测），100% 坐实 Tegra K1 上跨上下文 `EGL_KHR_image_pixmap` 硬件零拷贝是引起偶发单帧黑闪的唯一根因，而纯 Pitch-Linear + `glTexSubImage2D` 路径全程 0 闪屏。`v24.1` 默认切回 0 闪屏的 `glTexSubImage2D` 路径并升级为**双私有纹理交替上传（`map_tex_fb[2]`）**解除单纹理 CPU/GPU 互等掉帧；同时将单帧脚本硬中断阈值从 `35 ms` 放宽至 `80 ms`，并将偶发 1~2 帧超时改为**直接跳过本帧送显稳住上一帧用户皮肤**，彻底消除临时切画默认皮肤造成的 1 帧变形闪动。已装 `v22.1+` 与 `8080` 无线控制台的车主直接上传 `touareg-ota-v24.1.tar` 并点「软重启车机」即可完成升级。

- **彻底根治 `v23` 自定义皮肤偶发单帧黑闪（`src/cl_render/v23_gles.c`，[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）**：
  - **默认切换至 0 闪屏 Pitch-Linear + `glTexSubImage2D` 路径**：9 轮实车对照（含同开机 `v23_no_zerocopy` 开关翻转与 `v23_gl_finish` 强同步复测）全部吻合——开启 `EGL_KHR_image_pixmap` 硬件零拷贝必闪、关闭零拷贝 0 闪。本版默认彻底关闭 `EGLImage` 跨上下文零拷贝（旧 `v23_no_zerocopy` / `v23_gl_finish` 残留标志无副作用，仅显式新建 `v23_force_zerocopy` 才启用实验零拷贝）；
  - **升级为双私有 GL 纹理乒乓缓冲（`map_tex_fb[2]`）**：由原单纹理 `map_tex_fb` 升级为 2 张纯内部私有 GLES2 纹理交替调用 `glTexSubImage2D` 上传（绝不引入 `EGLImage` 或跨上下文共享），避免写入与上一帧 GPU 采样互等，提升非零拷贝模式帧率流畅度；`/tmp/theme_status.json` 新增 `map_fb_bufs` 字段与 `engine_ver: "v24.1"`。
- **彻底消灭偶发调度抖动引起的“1 帧画面变形闪动”（`src/cl_render/v23_sandbox.h` + `v23_gles.c`）**：
  - **放宽单帧硬中断阈值与掉帧看门狗**：单帧硬中断 `V23_FRAME_TIMEOUT_US` 由 `35 ms` 放宽至 `80 ms`（30fps 稳态看门狗同步调整为 `>32 ms × 60 帧`），充分容忍 ARMv7/QNX 偶发调度、GC 与首次字形光栅化毛刺，同时保持对真实死循环的毫秒级熔断保护；
  - **偶发单帧超时稳帧不换肤**：首帧上屏后若偶发 1~2 帧超时，不再临时切画排版完全不同的内置默认皮肤 `fb_sb` 造成“1 帧变形闪动”，而是清理半成品后备缓冲并跳过本次 `eglSwapBuffers`，无缝保持上一帧用户皮肤画面（仅连续 3 帧死循环或脚本报错时立即回退内置默认经典版并弹红条）。
- **`8080` 无线控制台与版本号同步（`src/touareg_netd/` + `VW_WiFi_Dev/Update/install.sh`）**：
  - 清理 `v24.1-test1` 临时排障开关（`v23_no_zerocopy` / `v23_gl_finish`），`touareg_netd` 与 `install.sh` 写入版本号同步更新至 `v24.1`。
- **车机 QNX 6.6 ARMv7 二进制 & Java 1.4 校验和（全部通过 `DT_HASH+GNU_HASH` 与 ABI 校验）**：
  - `cl_render`（`1,473,128 B`）：`db98eee76e0179d1c9f0fd0c285164385e83dddbe550993812c8cf566be22bae`
  - `touareg_netd`（`141,168 B`）：`fe889460d32f8057a0deecc3256a7afe53af2c961648934c1a7b8e19ba45c34f`
  - `clusterd`（`22,088 B`，与 `v24.0` 一致）：`633b35c11878e197c33ed9c7d97f7594d5f4c2837b5b41d3303cb3528791d512`
  - `cl_probe.so`（`56,752 B`，与 `v24.0` 一致）：`6644a2e62e8534ba2648ea3116453a99431d88003e18ff97903f5b72ce4fdb99`
  - `VWClusterNav_v6.jar`（`76,551 B`，与 `v24.0` 一致）：`3e4eba1e8d2b6a1320cad805216132e0e802462536f473877a25b0f68c696073`
  - `VWPopupFilter.jar`（`4,536 B`，与 `v24.0` 一致）：`fe192806e4465c1d83318ca314a19d8ab3526673b3987417e295f5254c5c5b81`

## v24.0
> **首次新增「全屏百度 CarLife 原生增强」模块（15 寸点对点满屏 + 现代 CarLife+ 防崩护盾 + 挡风 HUD 转向箭头 + 蓝牙防抢焦点，默认关闭按需勾选、与 CarPlay 100% 独立共存）+ 根治仪表单帧黑闪（`30fps/rate30` 133ms 安全环深 & 恢复原厂 `NVWSI=0`，#14）+ CarPlay 期 `bcm2` 扫描节流 / MH2p GNSS 海拔 DSI 修复 / 多帧白闪黑匣子 + `#17` 商业改装暗桩变体 A 安全绕过与审计工具箱升级**：正式将实车验通的有线百度 CarLife 原生增强集成进主仓库（`VW_FullScreenCarLife`、`src/carlife/`、`docs/08` 及桌面「改装设置」独立勾选项）；同步合入仪表单帧整屏黑闪根治（#14）、CarPlay 期间降低 `bcm2` 后台扫频干扰、修复途锐 MH2p GNSS 海拔读取、增强白天多帧白闪自动抓拍，以及 `#17` `VW_ShopAudit v2~v4` 与变体 A 零损绕过/回滚工具箱。已装 `v22.1+` 与 `8080` 无线控制台的车主上传 `touareg-ota-v24.0.tar` 并点「软重启车机」即可完成核心组件离线升级；如需首次安装「全屏百度 CarLife 增强」，请下载本版 U 盘 `zip` 包通过桌面「改装设置」按需勾选刷入。

- **首次新增「全屏百度 CarLife 原生增强」独立模块（`VW_FullScreenCarLife` + `src/carlife/` + `tools/configurator/` + `docs/08-全屏百度CarLife增强.md`）**：
  - **15 寸点对点满屏与真帧率控制**：`vhpatch_carlife` 在车机本地原地修补 `skin3/viewhandler.zip` 内 `Cm_429C.jxe`（19 字节，`P2878` 精确表核对 + 其余国行 15 寸 `P` 版 `CARLIFE_MAIN` J9 字节码唯一指纹兜底，绝不触碰 CarPlay `Am.jxe`/`Cm_0409.jxe`），`skin3/info.txt` 画布扩至 `1673×748`（保留 CRLF），`carlife_probe.so` 协商 `1664×736@20fps`（16px 宏块对齐，`0x0001800C` 真帧率控制，支持 `res.conf` 持久化与 `/tmp/carlife_fps_req` 热切）；
  - **2016 原厂 SDK 防崩护盾、SPS/PPS 缓存与蓝牙防抢焦点**：Hook `CConnectManager::readCmdData` 在包头层安全吸收新版未知指令与 `13–19 KB` PNG 转向图包（`0x10031/33/34`），原生零崩溃 protobuf wire 解析 `0x00010030`；持续提取缓存 H.264 SPS/PPS 参数集；掩码 `ModuleStatus(NAVI=1 -> 0)` 消除原厂仪表「导航已在移动设备上激活」弹窗；内置可选 `bt_audio_lock` 开关屏蔽 CarLife 抢占 `RESOURCE_AUDIO_MEDIA`，稳住 `VW BT` 蓝牙听歌同时保持 USB PCM 导航语音直通；
  - **挡风 HUD 转向箭头与 1 秒自动清屏（与 CarPlay 100% 独立共存）**：主动完成 `0x00018043 -> 0x00010044 -> 0x00018045` 订阅握手并将 74 项转向码映射至 `/tmp/cluster_cp.state`（勾选「导航上 HUD」即同步点亮挡风 HUD），通过 `SPAWN_SETSID | SPAWN_NOZOMBIE` 独立守护子进程抗 `SIGKILL` 实现拔线约 1 秒自动清 HUD；仅改 `"carlife"` 块且在桌面「改装设置」中默认关闭按需勾选（仅支持有线 USB，原厂无线 CarLife 为空壳；协议仅单路视频，不支持 12 寸仪表第二屏地图）。
- **根治 CarPlay 仪表单帧整屏黑闪（`src/cl_render/cluster.c` + `v23_gles.c` + `src/clusterd/clusterd.c`，`02f3ddb`，[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）**：
  - **Display 4 帧率网格对齐 `30fps / rate30`（`133.3 ms` 安全环深）**：投屏激活期默认将 Display 4 合成器设为 `rate30`（`33.3 ms`/帧，与 iPhone CarPlay 仪表流 1:1 同步且较 `rate10` 仍丝滑 3 倍），配合 4 缓冲把安全环深从 `66.7 ms` 翻倍至 `133.3 ms`，彻底覆盖主屏整分唤醒 `WFD_COMMIT_ENTIRE_DEVICE` 的 `70~100 ms` 阻塞窗（建 `v23_rate60` / `v23_rate10` 可按需切换，断开仍恢复原厂 `rate10`）；
  - **恢复原厂默认 `NVWSI_ENABLE_BUFFER_SYNC_OPTS=0`**：避免对 `displaymanager` 接管窗口 `58` 注入非原厂 `SCREEN_MODE_FIFO` 引发单帧整屏黑闪（建 `v23_nvwsi_fifo` 可实验开启）；`theme_status.json` 同步上报 `target_fps` 与 `nvwsi_fifo` 实时状态。
- **CarPlay 期 `bcm2` Wi-Fi 扫描节流 + MH2p GNSS 海拔 DSI 修复 + 多帧白闪黑匣子（`8ef7886`）**：
  - **`bcm2` 动态 `SCAN_INTERVAL` 节流（`src/touareg_netd/touareg_netd.c`）**：当 `bcm2` 热点客户端未关联超过 `45 s` 时，通过控制套接字动态调大 `wpa_supplicant` 扫描间隔（CarPlay 推流或车速 `>= 5 km/h` 时拉长至 `180 s`，驻车空闲 `20 s`，关联或断开恢复 `5 s`），降低后台扫频对同片博通 RSDB 无线 CarPlay 链路的瞬时干扰；
  - **修复 MH2p GNSS 海拔（`alt`）无上报（`src/hud-java/vwcn/ExtraDSI.java` + `docs/reference/R3-车辆数据接口.md`）**：优先订阅途锐 MH2p 原厂实际推送的 `de.vw.mib.dsi.nav.DSIPositionInformation` / `org.dsi.ifc.nav.DSIPositionInformation`（`ATTR_SOPOSPOSITION = 1`），仅在旧版 MIB2 回退 `org.dsi.ifc.navigation.DSINavigation`（`28`），并过滤冷车无卫星时的初始 `0` 值；
  - **多帧瞬态白闪黑匣子抓拍（`src/cl_render/v23_gles.c`）**：在既有单帧脉冲检测之外新增 `luma_hist` / `white_pct` 连续帧监测，覆盖白天浅底高德地图下 `1~5` 帧（`0.05~0.25 s`）瞬态全屏白闪回落并自动保存 4 帧用于定位。
- **`#17` 商业改装暗桩工具箱升级（`tools/shop-recovery/`：`VW_ShopAudit v2~v4` + `VW_ShopBypassA` / `VW_ShopBypassARollback`）**：
  - **`VW_ShopAudit v2~v4` 只读深度体检**：提速约 `20×` 避免 SWDL 超时、修正 `file_size_bytes`，全面扩展只读扫描范围至 `/mnt/app/eso/bin` 全目录、`.pers` / `lsd.sh`、`/mnt/system/etc/autorunner`、`/mnt/app/etc/scripts`、`/mnt/ota/{app,system,ot,.boot}`、自定义 JAR 与非原厂文件；
  - **变体 A 零损绕过与一键回滚（`VW_ShopBypassA` / `VW_ShopBypassARollback`）**：针对 `#10` / `#17` 变体 A（109B `servicemgrmibhigh` 被底层定时覆写，但 `servicemgrmibhigh0` 与 `dio_manager` 均为纯原厂 ELF），先强校验拒绝变体 B 并备份清单至 `ShopBackupA/orig/MANIFEST.txt`，再将原厂 `servicemgrmibhigh0` 原子备份为 `servicemgrmibhigh0.real` 并部署轻量防重入 wrapper 拉起 `modkit_persist.sh`；配套 `VW_ShopBypassARollback` 验明原厂 ELF 及清单后 30 秒原子还原恢复标准 ModKit U 盘刷机兼容；沙盒测试 `test_shop_recovery.sh` 扩展至 13 个场景全部通过。
- **U 盘安装脚本版本号同步**：
  - `VW_WiFi_Dev/Update/install.sh` 写入的 `ota_version` 同步更新至 `v24.0`。
- **车机 QNX 6.6 ARMv7 二进制 & Java 1.4 校验和（全部通过 `DT_HASH+GNU_HASH`、ABI 与 Java `48.0` 校验）**：
  - `carlife_probe.so`（`29,992 B`，新增 CarLife U 盘模块）：`005b55df68e83712124c65166d18a2ee3918b45fa3c96ecda65f8e3df5bb5b33`
  - `vhpatch_carlife`（`63,036 B`，新增 CarLife U 盘模块）：`30316208a309a94b410d144fa84256478646e3bf5817d73105e0be338a469757`
  - `VWClusterNav_v6.jar`（`76,551 B`）：`3e4eba1e8d2b6a1320cad805216132e0e802462536f473877a25b0f68c696073`
  - `cl_render`（`1,473,128 B`）：`06ffad3c9d6599e003e6b8031c44ce21120f13c303d14bcf14918425684ea831`
  - `clusterd`（`22,088 B`）：`633b35c11878e197c33ed9c7d97f7594d5f4c2837b5b41d3303cb3528791d512`
  - `touareg_netd`（`145,264 B`）：`33640ce1a5a9a95e57191f38e5729fe328718771a534e5d2e969528b202da456`
  - `cl_probe.so`（`56,752 B`，与 `v23.7` 一致）：`6644a2e62e8534ba2648ea3116453a99431d88003e18ff97903f5b72ce4fdb99`
  - `VWPopupFilter.jar`（`4,536 B`，与 `v23.7` 一致）：`fe192806e4465c1d83318ca314a19d8ab3526673b3987417e295f5254c5c5b81`
  - `vhpatch`（`73,116 B`，全屏 CarPlay U 盘模块，与 `v23.4` 一致）：`111c01c29cd9b5e3201f516df7dcae38bfbfda5a15a17c6e0bd1ec96804057c8`

## v23.7
> **指令级终极根治 0.1 秒大面积花屏与驻车快闪 + 恢复纯硬件零拷贝满血 60fps（~5% CPU、0 驱动报错）+ 合并 `#16` 商业双件套体检与零损接管工具箱**：通过对原厂固件（`gal`、`libairplay.so`、`displaymanager`、`/sbin/screen`、`screen-nvidia.so`、`libqnx-nvutil.so.1`、`libWFDnvidia.so`、`libnvwsi.so`）的完整指令级反汇编与实车毫秒级日志取证，一次性拔除造成“精确 0.1 秒”大面积红绿宏块花屏与原地驻车快闪的两类独立底层根因，同时修复 `v23.6` 因未缓存内存导致的 `glTexSubImage2D` 掉帧问题、恢复 5 槽纯 `SCREEN_USAGE_OPENGL_ES2` 零报错硬件零拷贝满血 60fps，并随本版正式打包 `v23.6` 之后合并入主干的 `#16` 商业改装暗桩只读检测与 `tools/shop-recovery` 零损接管/回滚工具箱。已装 `v22.1+` 与 `8080` 无线控制台的车主上传 `touareg-ota-v23.7.tar` 并点「软重启车机」即可完成升级。

- **根治行车 0.1 秒大面积红绿/宏块花屏（`src/cl_render/cluster.c`，经典模式与 `v23` 模式共用）**：
  - **修正 `_NVDSequenceInfo` 偏移误读**：原厂 `gal`（`0x107db0`）与 `libairplay.so`（`0xbac1e`–`0xbacee`）中 `si[4]` 为 `nDecodeBuffers`（iPhone 高德流为 `5`）、`si[5]` 为 `bProgSeq (= 1)`；此前误读 `si[5]` 导致 `NvMediaVideoDecoderCreateEx` 长期以 `maxReferences = 1` 运行，当 iPhone High Profile（稳态持有 4 参考帧）使用 `ref_idx_l0 >= 1` 时触发硬件参考槽越界单帧花屏。现按 `si[4]` 分配 `max_refs >= 8`、补传 `DecoderSetAttr(dec, 1, &prog_seq)` 并支持运行期动态重建；
  - **12 槽硬解池 + YV12 显存对齐 + 硬件栅栏补齐**：将 YV12 `BUFFER_SIZE` 修正为 `{W, align16(H)}`（消除驱动二次 `×1.5` 显存浪费），硬解池扩至 `12` 槽并禁止 `cb_alloc_picture` 强抢在显槽；针对 `screen-nvidia.so` `nv_blit` 仅识别 VIC 栅栏魔数而对 NVDEC 栅栏失明的问题，在 `cb_display_picture` 显式执行 `SurfaceWait` + `SurfaceLock/Unlock` 排空硬解 DMA；
  - **零扣帧显示与经典模式 8 槽 FIFO**：启用 `ParserSetAttr(parser, 4, 1, &zero_disp_delay)` + `parse_data[3] = 1` 消除驻车 1 帧扣留延迟；SHM 读游标改为单原子字 `total_bytes & (RING_SIZE - 1)` 派生；经典模式 `cl_pick_render_buf` 升级为 8 槽严格 FIFO 轮转，避免 `/sbin/screen` Mailbox 退化为 2 槽乒乓覆写。
- **根治驻车也出现的“精确 0.1 秒”快闪/露底（`src/clusterd/clusterd.c` + `src/cl_render/cluster.c`）**：
  - **解除 Display 4 的 10 Hz（100 ms = 0.1 s）合成限频**：反汇编 `displaymanager`（`0x5f2e4`–`0x5f740`）证实，此前 `clusterd` 下发 `hold58,33;rate10;st` 将仪表合成器锁在 10 Hz，导致 83% 渲染帧被丢弃且任何跨进程瞬态竞争都在屏上滞留整整 0.1 秒；现投屏激活期升为 **`hold58,33;rate60;st`** 释放真 60fps 上屏（断开 CarPlay 仍自动恢复原厂 `rate10`）；
  - **开启 `NVWSI_ENABLE_BUFFER_SYNC_OPTS=1`**：在 `clusterd` 拉起子进程与 `cl_render` 入口最早阶段注入该环境变量，开启 `libnvwsi.so` 原生 FIFO 保序缓冲区同步（建 `v23_no_nvwsi_fifo` 可回退），消除中控主屏唤醒并发锁竞争时的乱序回收与跳过顶层 `58` 露底。
- **恢复 ~5% CPU 满血 60fps 纯硬件零拷贝 + 内置 40 KB 像素黑匣子（`src/cl_render/v23_gles.c`）**：
  - **零驱动报错纯 `SCREEN_USAGE_OPENGL_ES2` 5 槽两级退役**：反汇编 `libqnx-nvutil.so.1`（`0x0c1c`）与 `libWFDnvidia.so`（`0xb590`）证实，主地图离屏 pixmap 仅设纯 `SCREEN_USAGE_OPENGL_ES2 (0x20)`（不混入 `READ/WRITE/NATIVE` `0x0E`）即可实现 `sloginfo` **0 条报错**、`~5%` CPU、满帧 **60 fps** 硬件零拷贝（彻底解决 `v23.6` 读取 Uncached 显存导致掉至 13–48 fps 的副作用），并扩为 5 槽两级退役（`free / ready / front / retired1 / retired2`，`swaps >= 2 && >= 30 ms`）加首帧未就绪零采样保护；
  - **伴生 `160×64`（`40 KB`）像素黑匣子**：同 `scr_ctx` 伴生纯 Pitch-Linear 微型画板，共用单次 `cl_flush_blits_idle()` 完成自动昼夜测光及三帧脉冲 `[prev, mid, next]` 异常检测（自动保存 `/tmp/glitch_0..2.ppm`，`/tmp/theme_status.json` 新增 `glitch_traps` 计数）。
- **`cl_probe.so` 原厂 NEON AEAD 包头验签 + 12B 双哨兵零扣帧 + 停止 30s 强刷 IDR（`src/cluster-probe/cl_probe.c`）**：
  - 动态调用 `libairplay.so` 导出的 `chacha20_poly1305_decrypt_all_64x64` 执行完整 128B 包头 AAD + 16B Poly1305 Tag 验签（含异构固件首 3 帧自动回退保护）并补齐 `p == n` 尾字节检查；
  - 每帧末尾追加原厂 12B 双哨兵 `00 00 00 01 09 e0 00 00 00 01 12 ff`，SHM 写入改为单字 `total_bytes & (SHM_RING - 1)` 派生偏移；稳态行车解耦 `6 MB` GOP 水位（改为 300s 温和兜底），停止高码率下每 30 秒强插大 IDR 冲击。
- **随本版正式打包 `#16` 商业改装暗桩检测增强与独立零损接管工具箱（`VW_HUD_1` / `VW_WiFi_Dev` + `tools/shop-recovery/`）**：
  - U 盘安装脚本只读体检新增探测缺失 `servicemgrmibhigh0`、商业 `.j` 隐藏载荷及 `dio_manager.org` / 小体积壳脚本（适配 `P2838` 等商业双件套实车场景，[#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)）；
  - 新增独立仓库工具箱 [`tools/shop-recovery/`](../tools/shop-recovery/README.md)（`VW_ShopAudit` 深度只读审计 / `VW_ShopTakeover` 零损定点接管 / `VW_ShopRollback` 一键无损还原，附 8 场景自动化沙盒测试）。
- **车机 QNX 6.6 ARMv7 二进制 & Java 1.4 校验和（全部通过 `DT_HASH+GNU_HASH`、ABI 与 Java `48.0` 校验）**：
  - `cl_render`（`1,473,128 B`）：`bea8be3c763f0151c8b25cff34e96244f511f4b1cb9c2e6892fd58db93becfce`
  - `clusterd`（`28,396 B`）：`33711d6b1bdfde791b13c06fd56e2aa84897185082ab343c97d89c16554b1467`
  - `cl_probe.so`（`56,752 B`）：`6644a2e62e8534ba2648ea3116453a99431d88003e18ff97903f5b72ce4fdb99`
  - `VWClusterNav_v6.jar`（`76,097 B`，与 `v23.6` 一致）：`7d650a2db10d36fde4a8e631eadc4ab355d598e10fe13b68f9e0fb411761a359`
  - `touareg_netd`（`141,168 B`，与 `v23.6` 一致）：`5e881269083c59f0fb8a1abaf40e8af1a99fd933bd28fee389bb9d4353094f05`
  - `VWPopupFilter.jar`（`4,536 B`，与 `v23.6` 一致）：`fe192806e4465c1d83318ca314a19d8ab3526673b3987417e295f5254c5c5b81`

## v23.6
> **根治 `v23` / 经典模式高码率残余花屏（消除英伟达 Tegra K1 显存属性冲突 + 硬解 8 槽参数同步隔离）+ 修复冷启动 `v23` 超时误退回 `v22`（`15 s` 容错与自动重试，#14）**：综合实车开机首秒显卡驱动日志与高德白天 `2688×960` 高码率（`3–8 Mbps`）实测，定位并拔除两处深层残余花屏根因——默认关闭触发 `/sbin/screen` NVIDIA `Sev 2` 报错的混合属性零拷贝、改为 2D/3D 显存物理隔离的标准纹理上传（仍满帧 60fps），并将硬解参数单按 8 槽独立隔离加落盘同步；同时合并 `clusterd` 冷启动 `15 s` 容错 + `6 s` 补发 `idr` + 1 次自动重试，消除冷车满载时误触发第 2 层保险丝回退旧版的问题。已装 `v22.1+` 与 `8080` 无线控制台的车主上传 `touareg-ota-v23.6.tar` 并点「软重启车机」即可完成升级。

- **彻底消除 Tegra K1 显存属性冲突引起的偶发 ~0.1s 红块/白横条（`src/cl_render/v23_gles.c`）**：
  - 实车开机首秒 `sloginfo` 证实：离屏地图画板同时挂载 `SCREEN_USAGE_NATIVE | SCREEN_USAGE_WRITE | SCREEN_USAGE_READ`（Pitch-Linear）与 `SCREEN_USAGE_OPENGL_ES2`（Block-Linear）时，`/sbin/screen` NVIDIA 驱动会连报 12 条 `Sev 2` 错误（`NV: USAGE_OPENGL_* is not supported with the USAGE_READ, USAGE_WRITE and USAGE_NATIVE.`），在高德白天高码率流下会导致 VIC 2D 写入、CPU 昼夜亮度采样与 GK20A 3D 纹理缓存偶发不一致；
  - `v23.6` 将 4 槽离屏地图桥（`free / ready / front / retired`）改为纯 Pitch-Linear 属性，默认通过 `glTexSubImage2D` 物理隔离上传至 GPU 独立 Block-Linear 纹理（仅在新地图帧到达时上传，带宽占比 `< 0.6%`，60fps 仪表合成丝毫不掉帧，驱动 `Sev 2` 报错归零；仍保留 `v23_force_zerocopy` 开关供实验对比）。
- **硬解 8 槽独立参数描述符 + 落盘同步（`src/cl_render/cluster.c`，经典模式与 `v23` 模式共用）**：
  - 将 `cb_decode_picture` 的 `bs_desc` 与 `nv_pi[1024]` 从单份静态变量改为按 `[MAX_SURFACES]`（8 槽）独立隔离，并在 `NvMediaVideoDecoderRender` 提交后立即对目标表面执行 `SurfaceWait` 同步落盘，彻底杜绝单次 `ParserParse` 多帧突发时后帧覆写前帧参数单或 `free(chunk)` 抢跑导致的偶发脏帧；
  - `cb_alloc_picture` 优先避让当前与上一显示表面（`g_pinned_didx` / `g_prev_pinned_didx`），避免刚完成 2D Blit 的 YV12 表面被立刻覆写。
- **修复冷启动 `v23` 60fps 引擎初始化超时误退回 `v22`（`src/clusterd/clusterd.c`，[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）**：
  - 将 `v23` 窗口就绪超时从 `8 s` 放宽至 **`15 s`**（兼容冷启动 CPU 满载时首帧 IDR + EGL + 字库 + 自定义皮肤编译耗时），并在第 `6 s` 未就绪时自动补发一次 `idr` 催帧；
  - 允许自动重试 `1` 次（连续 `2` 次 `15 s` 超时才触发第 2 层保险丝回退经典 `v22` 通道，就绪后自动清零失败计数）。
- **U 盘安装脚本版本号同步**：
  - `VW_WiFi_Dev/Update/install.sh` 写入的 `ota_version` 同步更新至 `v23.6`，`tools/make_release.sh` 内置说明自动跟随发版版本号。
- **车机 QNX 6.6 ARMv7 二进制 & Java 1.4 校验和（全部通过 `DT_HASH+GNU_HASH`、ABI 与 Java `48.0` 校验）**：
  - `cl_render`（`1,464,904 B`）：`a02554c322b3bb95d25659b3326e7eec5237f42969af22f39c443860602e8950`
  - `clusterd`（`28,396 B`）：`1f4fc4f299bba0dc65c55a1a86ee5609ee43f79c6633c9c3207b847e2c89082d`
  - `VWClusterNav_v6.jar`（`76,097 B`，与 `v23.5` 一致）：`7d650a2db10d36fde4a8e631eadc4ab355d598e10fe13b68f9e0fb411761a359`
  - `touareg_netd`（`141,168 B`，与 `v23.5` 一致）：`5e881269083c59f0fb8a1abaf40e8af1a99fd933bd28fee389bb9d4353094f05`
  - `cl_probe.so`（`56,608 B`，与 `v23.5` 一致）：`aa58b9e37d32dd09cfeff1765e9e0f2c5ef2a07777a4992174ff9f5519fe81ff`
  - `VWPopupFilter.jar`（`4,536 B`，与 `v23.5` 一致）：`fe192806e4465c1d83318ca314a19d8ab3526673b3987417e295f5254c5c5b81`

## v23.5
> **51 项实车真数据扩展（真实车速 / 车内温度 / 横摆角速 / 四轮独立轮速 / 底盘工况与热告警）+ 无功率/扭矩车型自动藏死 0 替补 + 氛围灯同款主题主色 + 油门非线性观感条 + 手机 `8080` 新增 Apple Bento「实时大屏」副屏模式**：结合社区实车只读审计反馈，在不新增车机负担、零侵入原车中控的前提下，将仪表信息框与 `v23` 皮肤数据总线从 `43` 项扩充至 **`51` 项**；自动探测部分出厂网关不下发功率/扭矩的车型，仪表原地替补实用真数据告别「死 0 格子」；桌面「改装设置」与手机 `8080` 无线控制台同步支持一键选择途锐常用氛围灯主色（`accent`），仪表信息框与默认 `60fps` 皮肤联动变色；油门进度条采用城市轻油门非线性观感曲线；手机 `8080` 新增「实时大屏」Tab，无需刷中控即可把手机/平板变成真 `10Hz` 实时副屏仪表。已装 `v22.1+` 与 `8080` 无线控制台的车主上传 `touareg-ota-v23.5.tar` 并点「软重启车机」即可完成升级。

- **新增 8 项实车真数据，总计 51 项自由定制（`Dash.java` + `dash.c` + `dash_font.h` + `v23` + 桌面「改装设置」+ `8080` + 模拟器）**：
  - **行驶与操控**：`realspeed`（真实无虚高车速，可与表显欢乐表对照）、`yaw`（横摆角速度 `°/s`，居中双向滑块条）、`wfl / wfr / wrl / wrr`（四轮独立轮速 `km/h`，雨雪/越野打滑监测）；
  - **座舱与工况**：`cabin`（车内空调实测温度 `°C`，冷/适温/热区间状态条）、`cond`（底盘工况与 3 路热告警综合指示：热告警 `HOT!` / `ESP` / `EDS` 差速锁 / `HDC` 陡坡缓降 / 地板油 `KD` / 空挡滑行 `CST` / 制动 `BRK` / `OK`）；
  - 上述 8 项全部同步加入桌面「改装设置」、手机 `8080` 控制台（含新增「真车速·底盘 6 项」快捷预设）以及 `v23` 皮肤总线（`bus.realSpeed`、`bus.yaw`、`bus.cabin`、`bus.wfl..wrr`、`bus.cond.*`）。
- **无功率/扭矩车型自动识别与原地替补，彻底消除「死 0 格子」（`ExtraDSI.java` + `Dash.java` + `dash.c` + `v23`）**：
  - `ExtraDSI.java` 新增高频 `ViewOptions`（属性 `12`）只读探测，`Dash.java` 配合行驶期连续帧动态双保险输出 `pok=0/1` 与 `tqok=0/1`；
  - 当检测到本车网关不下发功率/扭矩时（如部分 2.0T/特定网关配置），经典信息框自动原地替补同框尚未显示的真实车速/油门/车内温等真数据，`v23` 皮肤通过 `bus.ready.power` / `bus.ready.torque` 自动适配，3.0T 等有数车型 100% 保持原样。
- **氛围灯同款主题主色（`accent`）与油门非线性观感进度条（`dash.c` + `v23` + 配置器 + `8080`）**：
  - `dash.conf` 新增 `accent=#RRGGBB`（默认冰川青 `#22d3ee`），桌面「改装设置」与手机 `8080` 提供 6 个大众途锐常用氛围灯色预设（冰川青 / 香槟金 / 电光紫 / 大众 R 蓝 / 赛道红 / 极光绿）及自定义色板，同步作用于信息框顶边亮线、进度条基色以及 `v23` 皮肤 `bus.conf.accent`；
  - 油门进度条改为城市轻油门非线性观感曲线（数字仍显示真实油门百分比），日常 `10%–30%` 轻踩油门也能清晰看到动感呼吸。
- **手机 `8080` 无线控制台新增「实时大屏」副屏页面（`touareg_netd.c` + `web_ui.html`）**：
  - 新增受 `web.pin` 保护的轻量只读接口 `GET /api/live`（行车中只读可用），切入「实时大屏」Tab 即可查看 Apple 深空钛金 Bento 风格实时遥测，支持一键「全屏副屏」与「模拟演示」，不切入该页时零轮询零耗电，且自动隐藏本车无上报的功率/扭矩卡片。
- **平台参考文档沉淀（`docs/reference/R3` + `R4`）**：
  - 补录社区实车只读审计确认的中控 `Display 0 (LVDS1)` 五场景挂载矩阵、三硬件管线与 `/dev/rstp/keypanel → J9` 触控链路，以及部分车型无功率/扭矩与 MF 车内温度/工况字段实测说明。
- **车机 QNX 6.6 ARMv7 二进制 & Java 1.4 校验和（全部通过 `DT_HASH+GNU_HASH`、ABI 与 Java `48.0` 校验）**：
  - `VWClusterNav_v6.jar`（`76,097 B`）：`7d650a2db10d36fde4a8e631eadc4ab355d598e10fe13b68f9e0fb411761a359`
  - `cl_render`（`1,464,900 B`）：`4812cc74989614f54a975afd6e8c0eb07a2b8eeeb046f931b9ff4204360a60eb`
  - `touareg_netd`（`141,168 B`）：`5e881269083c59f0fb8a1abaf40e8af1a99fd933bd28fee389bb9d4353094f05`
  - `clusterd`（`24,344 B`，与 `v23.4` 一致）：`f46edfd3aa8259ac0e4f4a2b0793d7f15487565ce380550b7d211503a652982a8`
  - `cl_probe.so`（`56,608 B`，与 `v23.4` 一致）：`aa58b9e37d32dd09cfeff1765e9e0f2c5ef2a07777a4992174ff9f5519fe81ff`
  - `VWPopupFilter.jar`（`4,536 B`，与 `v23.4` 一致）：`fe192806e4465c1d83318ca314a19d8ab3526673b3987417e295f5254c5c5b81`

## v23.4
> **`v23` 60fps 零拷贝偶发花屏/闪条根治 + 百度/苹果地图车道指引顶栏永久避让 + 国行 15 寸 `P` 版全屏 CarPlay 跨版本适配 + `P2869` 仪表地图半秒规律闪屏修复 + 关键帧缓存水位调度**：彻底消除 `v23_mode` 下偶发 ~0.1s 大面积红块与白横条纹（双线程 `screen_context_t` 物理隔离 + 4 缓冲窗口 + 4 槽零拷贝带退役冷却）；左右信息框与右侧导航卡统一调整为 `y = 200..508`（高 `308 px`），永久预留百度/苹果下发车道指引时原车顶栏撑高至 `y ≈ 190` 的空位并支持老配置自动迁移；`vhpatch` 新增跨版本 J9 字节码指纹引擎，除 `P2878` 精确表外自动适配 `P2838`/`P2853`/`P2869`/`P2876`/`P2497`/`P9832` 等其余国行 15 寸 `P` 版并按固件版本分存备份防串车；修复 `P2869` 等固件 `Rebind.java` 的 `2 Hz` 周期重刷闪屏（#14）；将 `cl_probe.so` 稳态关键帧改为按 `6 MB` GOP 水位触发；补充 AI 皮肤底部地图边界与高德第二屏机型/第三方转换盒限制说明（#7 / #11 / #14）。已装 `v22.1+` 与 `8080` 无线控制台的车主上传 `touareg-ota-v23.4.tar` 并点「软重启车机」即可完成仪表与 HUD 核心组件升级；需要新全屏跨版本适配的老固件车主请用本版 U 盘包刷入 `VW_FullScreenCarPlay`。

- **根治 `v23` 60fps 零拷贝模式偶发 ~0.1s 白横条纹与大红块（`src/cl_render/cluster.c` + `src/cl_render/v23_gles.c`）**：
  - **跨线程 `screen_context_t` 100% 物理隔离**：`v23_mode` 下不再在解码主线程的 `g_dec.scr_ctx` 上创建 `post_win`，改由 GL 渲染线程自建独立 `own_ctx` + `own_win` 并屏蔽子线程 `SIGUSR1/SIGUSR2`，彻底消除 `eglSwapBuffers` 与 `screen_blit` 并发重入非线程安全命令环（实车黑匣子 7 分钟捕获 `5,911` 次碰撞降至 `0`）；
  - **4 缓冲显示窗口 + 4 槽零拷贝退役同步**：GL 窗口缓冲从 `2` 扩至 `4` 并配合 `16,667 us` 单调时钟网格稳锁 60fps（防双缓冲扫描线追尾及无 VSync 空转）；离屏零拷贝桥从 3 槽扩至 `4` 槽（`free / ready / front / retired`），退下槽位须完成至少 `1` 次 `eglSwapBuffers` 且满 `15.5 ms` 后才归还重写，切槽时重绑 `glEGLImageTargetTexture2DOES` 刷新 Tegra L2 纹理缓存；
  - **YV12 `2×2` 偶数裁剪对齐与异常帧拦截**：强制源裁剪矩形偶数边界对齐，按表面槽位校验 `DecoderRender` 与 `SurfaceWait` 状态拦截脏帧，并在首帧就绪后关闭常规流水日志、保留 `16 KB` 独立异常诊断配额。
- **永久避让百度/苹果地图原车车道指引扩展顶栏（`dash.c` + `navbox.c` + `cluster.c` + `v23_gles.c` + `v23_sandbox.h` + 配置器 & 预览器）**：
  - **全天候对称安全框 `y = 200..508`（高 `308 px`）**：实拍标定百度地图下发 BAP 车道指引时原车顶栏底边白线会向下撑高至 `y ≈ 189 ~ 190`；左右信息框、右侧导航卡（含实时导航/待机巡航/初始口令卡）、`v23` 内置默认皮肤与顶部提示横幅统一移至 `y = 200`（上下与顶栏底线及底部 `y = 518` 挡位/车速梯形均保留 `10 px` 呼吸缝），无论是否触发车道指引都绝不压线；
  - **保留大字号与运动条 + 老车免手改配置**：5 行（行高 `59 px`）保留 `46 px` 特大粗体数字 + `8 px` 运动条，6 行（行高 `49 px`）保留 `41 px` 大粗体 + `7 px` 运动条，1～10 行均不裁切；`dash.c`、`navbox.c` 与配置器自动将旧版默认 `y / r_y / nav_y = 164 / 172` 迁移至 `200`，升级即生效；浏览器模拟器同步标出 `y = 154..190` 车道指引扩展带。
- **全屏 CarPlay 跨版本自适应补丁与防串车备份（`src/vhpatch/vhpatch.c` + `VW_FullScreenCarPlay`）**：
  - **双模式就地打补丁**：`P2878` 继续优先走原精确 CRC 校验表（零改动）；`P2838`、`P2853`、`P2869`、`P2876`、`P2497`、`P9832` 等其余国行 15 寸 `P` 版自动启用严格 J9 字节码指纹引擎，全包扫描 `.jxe` 自动定位 CarPlay/Android Auto `1152×592` / `1224×656` 矩形与边框透明度（不怕偏移漂移、常量池重排、文件改名与图库 ID 变动），写前双重自检、遇到歧义或非 15 寸屏安全退出不改文件，支持无备份原地还原；
  - **刷机诊断与分固件备份**：`install.sh` / `uninstall.sh` 刷机日志新增 `vhpatch probe` 详细诊断输出，U 盘原厂备份改为按 `RELEASE_VERSION` 分存（`backup/viewhandler_${RELEASE_VERSION}.zip` 与 `info_${RELEASE_VERSION}.txt`，兼容旧版 `P2878` 备份），杜绝同一根 U 盘刷多台不同固件车辆时串车还原。
- **修复 `P2869` 等固件仪表地图每 ~0.5 秒周期闪屏（`src/hud-java/vwcn/Rebind.java` + `VWClusterNav_v6.jar`，[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）**：
  - 当底层原车地图窗口 `33` 处于 `vis=false` 时，部分固件 `showDisplayablesResult(4, ...)` 仅回报可见前缀 `[58]`；新增 `isActivePrefix()` 前缀在位守卫，只要顶层 `58` 稳居首位即不再误触发 `500 ms`（`2 Hz`）无限重刷，顶层被切走时仍 `<=100 ms` 自动拉回。
- **优化 `cl_probe.so` 稳态关键帧调度消除瞬时微掉帧（`src/cluster-probe/cl_probe.c`）**：
  - 无丢包稳态下不再固定每 `30 s` 强发 `forceKeyFrame`，改为当 `g_gop` 热重启秒开缓存达 `6 MB` 水位（上限 `8 MB`）时刷新、静止低码率放宽至 `180 s` 兜底，消除高码率叠加周期 IDR 引起的单帧掉帧。
- **补充 AI 皮肤底部地图边界规范及高德机型/无线转换盒说明（`CLUSTER_LAYOUT_SPEC.md` + `THEME_API_SPEC.md` + `my_theme.js` + 三语 `README` + `docs/03`）**：
  - 明确区分 `y = 495..639` 前景文字/进度条避让区与 `ctx.drawMap` 地图底图可绘范围（地图可直接延伸至 `y = 575` 乃至满铺 `639`，避免 AI 在 `495` 截断地图留出底部黑空挡）；补充高德第二屏需 **iPhone 12+ & iOS 17.4+** 及外插 U2W 无线转换盒不支持转发第二屏的排障说明。
- **车机 QNX 6.6 ARMv7 二进制 & Java 1.4 校验和（全部通过 `DT_HASH+GNU_HASH`、ABI 与 Java `48.0` 校验）**：
  - `VWClusterNav_v6.jar`（`72,481 B`）：`403006a3fb5f21352f8361821e65df42e43ae98d17bfb2e15e2f8596d4d8f301`
  - `cl_render`（`1,346,092 B`）：`6ea0ae33b32517ddf27d28442386ff880bc1631d3f40bff8b589576c369c58c2`
  - `touareg_netd`（`120,688 B`，与 `v23.1` 一致）：`47d6c6db23645751d7ad36232f8a7557923cdfe10d1b652d6861f7ff71b57d19`
  - `clusterd`（`24,344 B`，与 `v23.1` 一致）：`f46edfd3aa8259ac0e4f4a2b0793d7f15487565ce380550b7d211503a652982a8`
  - `cl_probe.so`（`56,608 B`）：`aa58b9e37d32dd09cfeff1765e9e0f2c5ef2a07777a4992174ff9f5519fe81ff`
  - `VWPopupFilter.jar`（`4,536 B`，与 `v23.1` 一致）：`fe192806e4465c1d83318ca314a19d8ab3526673b3987417e295f5254c5c5b81`
  - `vhpatch`（`73,116 B`，全屏 U 盘模块）：`111c01c29cd9b5e3201f516df7dcae38bfbfda5a15a17c6e0bd1ec96804057c8`

## v23.3
> **无线 SSH 安装脚本 QNX `tr` 缺失修复 + `sshd` 全网卡监听与 `pf` 防火墙第 3 级兜底 + 浏览器 1:1 模拟器转向修复 + iPhone 热点共存提示**：修复 `VW_WiFi_Dev` 安装脚本在无 `tr` 命令的 QNX 6.6 固件上写入 SSH 公钥报错的问题，增强异构固件 `sshd` 监听与 `pf` 在线规则兜底，修正桌面「改装设置」与独立预览模拟器中 CarPlay 地图弯道与方向盘反向的问题，并补充同一部 iPhone 开个人热点与无线 CarPlay 的单 Wi-Fi 限制说明。本次车机核心二进制与 `v23.2` 完全一致（未勾选无线开发终端或已正常连接 `8080` 的车主无需重刷；勾选了 SSH 开发终端或异构固件连不上 `8080/2012` 的车主用新版 U 盘覆盖刷入 `VW_WiFi_Dev` 即可）。

- **修复 `VW_WiFi_Dev` SSH 公钥写入依赖缺失 `tr` 命令及门禁补强（`VW_WiFi_Dev/Update/install.sh` + `tests/pre_release_check.sh`）**：
  - 途锐 MH2p 的 QNX 6.6 固件未内置 `tr` 工具；现将 `authorized_keys` 导入从 `tr -d '\r'` 改为原生 `awk` 去 `\r`、跳过空行/注释并幂等打标输出行数，同时将 `tr` 纳入 `pre_release_check.sh` 静态门禁（与 `wc`、`sed -i` 同级拦截）。
- **增强无线 SSH 监听与 `pf` 防火墙第 3 级在线规则兜底（`VW_WiFi_Dev/Persist/install.sh` + `wifi_test.go`）**：
  - `sshd` 启动显式附加 `-o ListenAddress=0.0.0.0`，确保跨子网/热点接口稳定监听 `2012` 端口；
  - `ensure_pf_bcm2()` 在静态底表（`/etc/pf.ecm0.conf`、`/etc/pf.mlan0.conf`、`/etc/pf.conf`）均未命中或预检不过时，新增基于 `pfctl -sr / -sn / -sq` 当前在线生效规则动态叠加 `bcm2` 放行的第 3 级兜底，并补充对应 Go 单元测试。
- **修复浏览器 1:1 模拟器 CarPlay 地图转向反相（`tools/configurator/web/v23_preview.html` + `tools/preview/index.html`）**：
  - 修正模拟器按左/右转时前方主干道、绿地与背景纵网偏转符号写反（导致车标往右转、道路往左撇）的问题；同时修正绿色导航主线在弯道处偏出白色主干道边缘及「前方左转」路口分支固定右折的视觉瑕疵。
- **补充单台 iPhone 个人热点与无线 CarPlay 共存说明（三语 `README` + `docs/07` + `tools/configurator`）**：
  - 在配置器界面、连接说明与文档中明确提示：同一部 iPhone 受单 Wi-Fi 通道限制，开启个人热点连 `8080/SSH` 时无法同时连无线 CarPlay（日常关掉热点即自动恢复，需边看导航边调试可插线用有线 CarPlay + 开热点，或用备用机开热点）。
- **车机 QNX 6.6 ARMv7 二进制 & Java 1.4 校验和（与 `v23.2` 完全一致）**：
  - `VWClusterNav_v6.jar`（`72,460 B`）：`48da5b662a29c55617c06b8579420bcc0ae9edcf49c991f8438ab78b5921cf10`
  - `cl_render`（`1,341,972 B`）：`48e5e0f595c23d4b5f98e1c109cf69576b3625d02d17f3b7d1ea5536b16f3468`
  - `touareg_netd`（`120,688 B`）：`47d6c6db23645751d7ad36232f8a7557923cdfe10d1b652d6861f7ff71b57d19`
  - `clusterd`（`24,344 B`）：`f46edfd3aa8259ac0e4f4a2b0793d7f15487565ce380550b7d211503a652982a8`
  - `cl_probe.so`（`56,608 B`）：`848da1b7e94d7fe39f60fa93fecea944b453b9ab9e1304c8d6d32917c4c7dc2f`
  - `VWPopupFilter.jar`（`4,536 B`）：`fe192806e4465c1d83318ca314a19d8ab3526673b3987417e295f5254c5c5b81`

## v23.2
> **胎压单位换算修复 + 已改装车暗桩只读体检 + 无线防火墙跨车型兼容 + 首页白话精简与社区分享支持**：修复车机胎压单位设为 `psi` / `kPa` 时仪表信息框胎压偏低的 Bug（#14），新增改装店遗留定时还原脚本与陌生 SSH 公钥只读体检告警（#10），改进无线控制台 `pf` 防火墙规则对无 `ecm0` 车型的兼容，同时将三语首页彻底精简为通俗大白话并开放 GitHub Discussions 社区自制包分享模板。已装 `v22.1+` 与 `8080` 无线控制台的车主直接上传 `touareg-ota-v23.2.tar` 并点「软重启车机」即可完成胎压修复升级；如需对已改装车执行刷机只读体检或更新无线持久化脚本，请使用 U 盘覆盖刷入一次。

- **修复胎压单位设为 `psi` / `kPa` 时数值偏低（`src/hud-java/vwcn/ExtraDSI.java` + `VWClusterNav_v6.jar`，[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）**：
  - 反汇编原厂 `HsmTargetCarService.dsiCarComfortUpdateRDKTireDisplay` 确认大众 DSI `CarConstants` 的 `pressureUnit` 枚举顺序（`0 = BAR` `0.1 bar/LSB`、`1 = PSI` `0.5 psi/LSB`、`2 = KPA` `10 kPa/LSB`）与 ASL 层不同；修正此前 `1`/`2` 分支对调及 `PSI` 漏乘 `0.5` 的问题，三种单位下仪表胎压均与原车完全一致。
- **新增已改装车 / 二手车刷机前只读体检（`VW_HUD_1_RouteGuidance` & `VW_WiFi_Dev` `Update/install.sh`，[#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)）**：
  - 在写入前只读检查 `/mnt/app/eso/bin/servicemgrmibhigh`（识别非 ELF 且不含 `modkit_persist` 的商业锁死脚本并自动脱敏打印前 15 行）、`servicemgrmibhigh0` ELF 完整性、`del`/`shadow` 定时还原伴生文件、第三方 Persist 模块 `sshd`/`challenge` 引用及 `/mnt/app/root/.ssh/authorized_keys` 非托管残留公钥，输出至 U 盘 `Logs/` 供零门槛排障（不写闪存、不阻断正常安装）。
- **增强 `VW_WiFi_Dev` 防火墙规则跨车型兼容性（`VW_WiFi_Dev/Persist/install.sh`）**：
  - 将 `ensure_pf_bcm2()` 从宽泛匹配 `on bcm2` 升级为精确校验 `pass in quick on bcm2 ... port = 8080`（及开启 SSH 时的 `2012`），并按实车 `ifconfig ecm0` 状态自适应轮询 `/etc/pf.ecm0.conf`、`/etc/pf.mlan0.conf` 与 `/etc/pf.conf`，兼容无 4G 模块的同平台 MH2p 车型。
- **首页大白话瘦身、免升系统防野包提示与社区自制包分享**：
  - 将底层逆向数据、固件演进差异（`P9832`～`P2878`）与排障技术细节统一归档至 `docs/05`、`docs/07` 与 `docs/reference/R3`；三语 `README` 改用通俗直白表述，明确原车 `P` 版免升系统直刷范围并警示切勿自行刷入网传非官方 `2878` 系统包；
  - 新增 `.github/DISCUSSION_TEMPLATE/自制包与皮肤分享.yml` 社区皮肤与模块包 `.zip` 分享表单模板及顶部导航直达入口。
- **车机 QNX 6.6 ARMv7 二进制 & Java 1.4 校验和（全部通过 `DT_HASH+GNU_HASH`、ABI 与 Java `48.0` 校验）**：
  - `VWClusterNav_v6.jar`（`72,460 B`）：`48da5b662a29c55617c06b8579420bcc0ae9edcf49c991f8438ab78b5921cf10`
  - `cl_render`（`1,341,972 B`，与 `v23.1` 一致）：`48e5e0f595c23d4b5f98e1c109cf69576b3625d02d17f3b7d1ea5536b16f3468`
  - `touareg_netd`（`120,688 B`，与 `v23.1` 一致）：`47d6c6db23645751d7ad36232f8a7557923cdfe10d1b652d6861f7ff71b57d19`
  - `clusterd`（`24,344 B`，与 `v23.1` 一致）：`f46edfd3aa8259ac0e4f4a2b0793d7f15487565ce380550b7d211503a652982a8`
  - `cl_probe.so`（`56,608 B`，与 `v23.1` 一致）：`848da1b7e94d7fe39f60fa93fecea944b453b9ab9e1304c8d6d32917c4c7dc2f`
  - `VWPopupFilter.jar`（`4,536 B`，与 `v23.1` 一致）：`fe192806e4465c1d83318ca314a19d8ab3526673b3987417e295f5254c5c5b81`

## v23.1
> **大众官方资料全仓库核实修复 + `v23` 皮肤引擎核心缺陷修复 + 首页清爽白底统一改版**：对照 2018.07 中规途锐原厂使用说明书（件号 `760012774AC`）与 2019–2026 大众官方公开资料完成全仓库交叉核实，集中修复了 `v23` 引擎挡位/转向/遥测 3 个真实功能缺陷、U 盘刷机 `ota_version` 滞后、配置器 Wi-Fi 热点截断与模拟器手势不一致，并统一许可证边界与全新清爽白底首页视觉。已装 `v22.1+` 与 `8080` 无线控制台的车主直接上传 `touareg-ota-v23.1.tar` 并点「软重启车机」即可完成升级。

- **修复 `v23` 60fps 皮肤引擎 3 处实车数据与图标缺陷（`src/cl_render/v23_gles.c` + `v23_sandbox.h`）**：
  - **补回经济模式 `E` 挡与完整换挡模式码**：对齐经典通道完整支持 `E`（经济模式）、`B`、全部 `S`/`M`/`D` 挡位及未就绪 `"-"` 兜底，不再将经济模式误显为 `D` / `D1`；
  - **修正 iAP2 转向枚举错位并补齐掉头/环岛绘制**：修正原枚举把掉头误映为左转、把环岛/下匝道误映为掉头的问题，并补齐 `uturn` 与 `roundabout` 转向箭头矢量绘制；
  - **修正 `fuel` 升数折算与 13 项行车电脑字段**：`bus->fuel` 按 `tank_l` 正确折算为升数（L），补齐全部 13 个行车电脑字段赋值，统一 ETA `+30s` 舍入 / 1970 时钟兜底与逐轮有效胎压判定。
- **修复多处实用细节与配置边界**：
  - **胎压高红刻度放宽至 `3.1 bar`**（`dash.c`）：避免满载冷胎压 `2.8–3.0 bar` 及高速热胎误报过压红区；
  - **修复 `VW_WiFi_Dev` 刷机版本号写入**：`install.sh` 的 `ota_version` 由滞后的 `v22.1` 修正并同步至 `v23.1`；
  - **默认偏移量与 Wi-Fi 热点一致**：全仓统一默认 `car_up = 35`、`acc_up = 55`（合计 `90 ≤ 90`）；桌面配置器前端热点扩展至 5 个，不再静默截断第 4–5 个热点；
  - **模拟器与实车手势一致**：两套离线预览模拟器与 `my_theme.js` 同步为双击/三连击 `OK` 切皮肤与最新遮挡区坐标，同步清理多处滞后 Beta 标签；补齐 `VW_HUD_3` / `VW_HUD_5` 安装前置校验。
- **全仓大众官方资料校准、许可证合规统一与首页清爽改版**：
  - 修正「国产途锐」与「12.3 寸虚拟座舱 / 物理屏 `1920×722`」等表述（官方物理屏为 12 英寸 `1920×720`，车机 Display 4 逻辑上报 `1920×722`），明确区分 2019–2023 改款前 15 寸 MH2p 与 9.2 寸领航版、欧版 MY2024+ MIB3 及中规 2025–2026 Asterix 新途锐，并补全油箱（`90 / 76 / 75 L`）与空悬/3.0T 标定边界；
  - 统一许可证归属：`src/cl_render/` 整体及编译产物 `cl_render` 遵循 **CC BY-NC-SA 4.0**（不叠加附加条款），全部独立原创组件保留 **PolyForm Noncommercial 1.0.0 + `LICENSE.ADDITIONAL-TERMS.md`**，在 `THIRD_PARTY_NOTICES.md` 补列 QuickJS；
  - 重制清爽白底统一视觉资产（双主题细线头标/系统原理图、日间仪表图、`v23` 新版配置器与浅色手机三联屏），精简三语首页大白话并补齐中英双语 GitHub About 与 20 个搜索标签。
- **车机 QNX 6.6 ARMv7 二进制 & Java 1.4 校验和（全部通过 `DT_HASH+GNU_HASH`、ABI 与 Java `48.0` 校验）**：
  - `cl_render`（`1,341,972 B`）：`48e5e0f595c23d4b5f98e1c109cf69576b3625d02d17f3b7d1ea5536b16f3468`
  - `touareg_netd`（`120,688 B`）：`47d6c6db23645751d7ad36232f8a7557923cdfe10d1b652d6861f7ff71b57d19`
  - `VWClusterNav_v6.jar`（`72,458 B`）：`c0b75574110f52cc922936e79cc698452df9609d33dfda8089a4d3b44dd21bb1`
  - `clusterd`（`24,344 B`）：`f46edfd3aa8259ac0e4f4a2b0793d7f15487565ce380550b7d211503a652982a8`
  - `cl_probe.so`（`56,608 B`）：`848da1b7e94d7fe39f60fa93fecea944b453b9ab9e1304c8d6d32917c4c7dc2f`

## v23.0
> **正式稳定版（实车全流程验通 · 55～59 fps 硬件零拷贝 AI 自定义皮肤 + 方向盘 OK 盲切皮肤 + 四色动态运动条 + `1920×639` 实车像素标定规范）**：在 2023 款国行途锐实车上完成全链路真机验收（`EGL_KHR_image_pixmap` 硬件零拷贝 55～59 fps、4 套复杂矢量与真 GLSL 光效皮肤热切、方向盘 NavBAP 按键实测、35 ms×3 帧保险丝与 `y=162` 避让横幅、正视像素标定）。默认安装仍不开启 `v23_mode`（100% 稳跑经典通道），勾选即享 60fps AI 皮肤且全程受车机三层自动保险丝保护。已装 `v22.1+` 与 `8080` 无线控制台的车主直接上传 `touareg-ota-v23.0.tar`（约 1.6 MB）并点「软重启车机」即可完成升级（因同时更新了 `VWClusterNav_v6.jar`）。

- **默认开启实车验通的 `EGL_KHR_image_pixmap` 硬件零拷贝（`v23_gles.c`，帧率直接翻倍至 `55～59 fps`）**：
  - 途锐 Tegra K1 真机实测带 `17 fps` 实时高德地图全屏监控 HUD 跑满 **`59 fps`**、GT 双炮筒 **`56 fps`**、赛博真 GLSL 显卡光效 **`55 fps`**，全程 0 反色 / 0 花屏 / 0 超时毛刺；
  - 现改为默认开启零拷贝，遇到不兼容驱动自动无缝退回 `glTexSubImage2D` 紧致上传（仍保留 `/mnt/app/eso/bin/apps/cluster/v23_no_zerocopy` 手动强制降级开关）。
- **方向盘 `OK` 键盲切多皮肤 + `8080` 控制台一键切换皮肤（`NavZoom.java` + `v23_gles.c` + `touareg_netd`）**：
  - **方向盘零延迟智能手势（方案 A）**：
    - 未选装「切原车地图」模块（默认态）且 `v23` 启用时：**双击 `OK` 键**零延迟立刻切换下一套皮肤（0.8 秒短冷却；单皮肤包在自定义皮肤 ↔ 内置默认经典间往返）；
    - 同时选装了「切原车地图」模块（`VW_HUD_4_OkMapSwitch`）且 `v23` 启用时：**双击 `OK` 切 CarPlay ↔ 原车地图**（480 ms 判定窗）、**三连击 `OK` 切下一套 v23 皮肤**，零冲突共存；
  - **`8080` 无线控制台多皮肤切换 UI**：`v23` 面板自动从 `/api/theme/status` 拉取实时 `FPS / 零拷贝状态 / 昼夜 / 当前皮肤` 并渲染多皮肤一键切换按钮及「内置默认经典」按钮；底层切换指令升级为内容 + 递增序号比对并自动 `chmod 0666`，彻底消除 QNX 1 秒 `st_mtime` 粒度与 `root/java` 跨用户写权限隐患。
- **信息框运动条升级为「整条平滑四色热力渐变」（`dash.c` + 浏览器 1:1 模拟器同步）**：
  - 转速（满 `6500`）、扭矩（满 `450`）、功率（满 `250`）、油门（`100%`）与制动（满 `60 bar`）斜切分段运动条不再前 70% 单调纯绿，改为已点亮格子随当前负载整条线性平滑变色：**`≤22%` 冰青绿 → `34%` 明黄（约 2200 rpm / 153 Nm）→ `56%` 亮橙（约 3640 rpm / 252 Nm）→ `≥80%` 烈红（约 5200 rpm / 360 Nm）**（注：满量程按 3.0TSI 官标 `250 kW / 450 N·m` 标定；2.0TSI 为 `180–195 kW / 370 N·m` 满油略低于顶格，中规 eHybrid 综合 `270 kW / 700 N·m` 及欧版 TDI 扭矩更高，属视觉参考区间），未亮槽继续保留暗红红线提示；经典 `v22.1` 通道与 `v23` 内置默认经典皮肤均直接受益。
- **移除 2 秒开机启动图直出地图（`cluster.c`，瘦身 287 KB 源码）**：
  - 删除 `src/cl_render/boot_canim_data.h` 及 `h264` 模式下 2 秒 `fifthBro` 开机启动图门控，连上 CarPlay 直接出地图免等待（CC BY-NC-SA 4.0 署名继续在 `README` 与 `LICENSES/THIRD_PARTY_NOTICES.md` 完整保留）。
- **途锐 `1920×639` 实车像素级精确几何规范入仓 + 模拟器参考线全面校准**：
  - 新增 [`docs/reference/CLUSTER_LAYOUT_SPEC.md`](reference/CLUSTER_LAYOUT_SPEC.md)（并随发布包打入 `v23皮肤模板/`），同步更新 `THEME_API_SPEC.md`、`my_theme.js`、`USB/AGENTS.md` 及浏览器 1:1 模拟器 `drawOemGuides`：修正顶部双层遮挡（`y=0..82` 全黑栏 + `y=82..154` 导航栏 + `y>=164` 安全顶线）、精确左右斜梯形底边（`468 / 1458`）、新增**全天候常驻底部正中小路禁区（`y=580..639`）** 以及左右 `295×344` 黄金对称对齐参考框。
- **修复车机 QNX 默认 `PATH` 缺 `/mnt/app/armle/bin/awk`**：
  - 修复 `VW_HUD_2` / `VW_HUD_3` Persist 启动脚本、`touareg_netd` 重置基线命令与 `tools/deploy_eth.sh` 在 QNX 运行态下因默认 `PATH` 缺 `/mnt/app/armle/bin` 导致裸 `awk` 计数报错的隐患。
- **车机 QNX 6.6 ARMv7 二进制 & Java 1.4 校验和（`src/build.sh` + `src/hud-java/build.sh`，已通过 `carlibs` 符号审计 0 新增缺失符号、`DT_HASH+GNU_HASH` 完整、29 个 Java class 全为 version `48`）**：
  - `cl_render`（`1,341,980 B`）：`ca73ffcbfdf8984b975b9719cf3821b8f2626b8ff8fb036a9098720f22a55c0e`
  - `touareg_netd`：`b50f4b6fb7f0cc22b849f1110b394cbd66b91b9909597e5ed87114d13a639ce3`
  - `VWClusterNav_v6.jar`：`db5807bb5c4613a61898ad0a8906c5d19932f4fa3e969881f12a26974be47540`
  - `clusterd`（与 `v23.0-beta.1` 一致）：`096a71c1b37bdcf9ebba3b1d3e66428af38488177c585ed0e3d7f4db695d4f64`
  - `cl_probe.so`（与 `v22.1` 一致）：`e260013df86291611225856c6f1c3c05a1d12857bfeaaa0514d1494192cbfa24`
- 包含 `v23.0-beta.4` ～ `v23.0-beta.1` 的全部内容。

## v23.0-beta.4
> **Pre-release 实车性能优化与超时容错升级版**：在 `v23.0-beta.3` 实车跑通 60fps 全屏 AI 皮肤与 CarPlay 地图切换的基础上，针对实车反馈的**复杂多组件皮肤运行数十秒偶发触发 10ms 硬中断回退**与**红条提示重叠原车路名**问题，完成底层 GLES2 渲染管线全面提速与容错升级。已装 `v22.1+` 与 `8080` 无线控制台的车主直接传 `touareg-ota-v23.0-beta.4.tar`（1.6 MB）10 秒无线升级即可。

- **GLES2 渲染管线大幅提速（`v23_gles.c`）**：
  - **预缓存全部 Shader 句柄 + 状态去重**：6 个内置 Shader 与用户 Shader 编译后一次性缓存全部 Attrib/Uniform Location，渲染主循环实现 **0 次** `glGetUniformLocation` / `glGetAttribLocation` 字符串查找，并跳过重复 `glUseProgram` / `glBindTexture`；
  - **文字与多段矢量合批绘制**：`ctx.text()` 整串合批（最多 64 字 1 次 `glDrawArrays`），`ctx.segBar()`、`ctx.ticks()`、`ctx.biBar()`、`ctx.rangeBar()` 与 `ctx.poly()` 描边全部合批绘制，大幅降低复杂皮肤在 Tegra K1 上的 Draw Call 数量；
  - **字形图集扩容 + O(1) 哈希查找**：动态字形图集由 256 槽扩至 **512 槽**并加入 `1024` 项开放寻址哈希表，彻底消除线性扫描与运行几十秒后图集写满重置造成的突发毛刺。
- **第 1 层保险丝超时容错升级（`v23_sandbox.h` + `v23_gles.c`）**：
  - 单帧硬中断由 `10 ms` 放宽至 **`35 ms`**（真正 `while(1)` 死循环仍 0.035 秒秒杀），偶发 1～2 帧抖动当帧补画内置默认版保 0 黑屏、不永久踢掉用户皮肤；仅当**连续 3 帧硬超时**、**JS 语法/运行报错**或**连续 60 帧 > 25 ms** 才永久回退默认皮肤。
- **顶部安全提示横幅避让原车路名区（`v23_gles.c`）**：
  - 报错/状态横幅从 `y = 66` 下移至黄金安全区 **`y = 162`**，不再与途锐原车顶部路名文字重叠。
- **车机 QNX 6.6 ARMv7 二进制校验和（`src/build.sh`，动态导入符号与实车跑通的 `v23.0-beta.3` 完全一致，0 缺失非弱符号）**：
  - `cl_render`：`93cf66d188bd295a9b0b54aa68a134ff2ca757a8462f16ca004c1d2e5107390b`
  - `touareg_netd`（与 `v23.0-beta.3` 一致）：`0c32cb18f532b85164ab512799c72cfe626b14ad72248ba63388792a4ed8a8bd`
  - `clusterd`（与 `v23.0-beta.1` 一致）：`096a71c1b37bdcf9ebba3b1d3e66428af38488177c585ed0e3d7f4db695d4f64`
  - `cl_probe.so`（与 `v22.1` 一致）：`e260013df86291611225856c6f1c3c05a1d12857bfeaaa0514d1494192cbfa24`
- 包含 `v23.0-beta.3`、`v23.0-beta.2` 与 `v23.0-beta.1` 的全部内容。

## v23.0-beta.3
> **Pre-release 实车崩溃关键修复版（强烈建议所有 `v23` 尝鲜车主升级）**：基于首台途锐实车运行日志（`/tmp/v23_fallback_v22` 触发第 2 层保险丝 0 黑屏退回 `v22.1`），定位并一次性修复了 `v23.0-beta.1/.2` 在途锐 Tegra K1 真机上启动即退出的 **2 个必崩 Bug + 2 处并发/兼容隐患**。已装 `v22.1+` 与 `8080` 无线控制台的车主直接传 `touareg-ota-v23.0-beta.3.tar` 10 秒无线升级即可（升级后需在 8080 点一次「刷新仪表渲染」或重启车机生效）。

- **修复实车必崩 Bug #1：`v23` 模式下传入空指针给 NVIDIA `SiblingCreate`（`cluster.c`）**：
  - `g_v23_mode` 下 `post_win` 仅分配 2 个 EGL 缓冲（`post_bufs[2..15]` 为 `NULL`），但旧版 `setup_screen()` 仍循环 `MAX_SURFACES` 次调用 `nv.SiblingCreate(device, post_bufs[i], ...)`，导致 Tegra K1 上启动瞬间空指针段错误；现已在 `v23` 模式下跳过无用的 `scr_siblings` / `canim_pixmap` / `boot_pixmap`，并同步放行 `cb_display_picture()` 解码帧投递。
- **修复实车必崩 Bug #2：QNX 子线程默认小栈上分配 ~150 KB 局部变量（`v23_gles.c`）**：
  - 将 `v23_run_gl_loop()` 中的 `v23_gl_ctx_t` 与双 QuickJS 沙盒（`fb_sb` + `user_sb`，合计 ~150 KB）全部改为堆分配（`calloc`），同时 `pthread_create` 显式设置 **1 MB** 栈大小，彻底根治 QNX ARMv7 子线程栈溢出。
- **消除 `post_win` 多线程启动竞态 + 默认稳走 `glTexSubImage2D` 紧致上传（`cluster.c` + `v23_gles.c`）**：
  - 将 `v23_map_setup()` 延后至 `setup_screen()` 全部主线程配置完成后再拉起 EGL 线程，并改为**首帧 `eglSwapBuffers()` 成功后才写 `/tmp/cl_render_ready`**（杜绝抢先切屏）；退出时正常 `pthread_join` 回收 GL 线程；`load_gl()` 增加 `dlsym` / `dlopen("libGLESv2.so.2")` 符号兜底；
  - 默认走 100% 稳妥的 `glTexSubImage2D` 路径（支持非紧致 `stride` 行拷贝，规避未实测过的 `EGL_NATIVE_PIXMAP_KHR` 驱动差异风险；仅在手动创建 `v23_zerocopy` 标志时尝试零拷贝）。
- **新增 `/tmp/v23_diag.log` 逐步落盘诊断（`v23_gles.c` + `touareg_netd` + `Persist/install.sh`）**：
  - `v23` 初始化的每一步（EGL 初始化、Shader 编译、字形图集、地图纹理、QuickJS 加载、首帧送显）均实时落盘到 `/tmp/v23_diag.log`，并自动纳入 `8080` 脱敏诊断包与 U 盘 `cluster_logs/` 采集。
- **车机 QNX 6.6 ARMv7 二进制校验和（`src/build.sh`，已通过真实车机 `carlibs` 符号审计：0 缺失非弱符号）**：
  - `cl_render`：`93b4fbfbc032497ef285413e710ea94d79b18f84c2c2adb821d3cc3d0baf1734`
  - `touareg_netd`：`0c32cb18f532b85164ab512799c72cfe626b14ad72248ba63388792a4ed8a8bd`
  - `clusterd`（与 `v23.0-beta.1` 一致）：`096a71c1b37bdcf9ebba3b1d3e66428af38488177c585ed0e3d7f4db695d4f64`
  - `cl_probe.so`（与 `v22.1` 一致）：`e260013df86291611225856c6f1c3c05a1d12857bfeaaa0514d1494192cbfa24`
- 包含 `v23.0-beta.2` 与 `v23.0-beta.1` 的全部内容。

## v23.0-beta.2
> **Pre-release 尝鲜防呆升级版**：在 `v23.0-beta.1` 基础上专项强化了 **U 盘安全弹出、刷机脚本自动开 `v23_mode` 兜底，以及本地 AI 助手（Claude Code / Cursor / Codex / Antigravity 等）零踩坑命令行部署能力**。车机 QNX 二进制与 `v23.0-beta.1` 完全一致，**已装 `v23.0-beta.1` 的车机无需重刷 OTA**；新制作刷机 U 盘或用 AI 写自定义皮肤的车主推荐直接下载本版 `.zip`。

- **刷机脚本自动兜底防漏开关（`VW_HUD_3_CarPlayCluster/Update/install.sh`）**：
  - 默认空包仍 100% 稳跑 `v22.1`；只要 U 盘存在非空自定义皮肤 `themes_user/my_theme.js` 且没有显式关闭标记（`v23_off`），刷机脚本会自动启用 `v23_mode`，彻底杜绝 AI 或手工放了皮肤却忘建 `v23_mode` 导致上车不出皮肤的问题（0 字节写残文件不会误开；在「改装设置」手动取消勾选 v23 会写入 `v23_off` 明确退回 `v22.1`）。
- **「改装设置」强制刷盘 + 一键安全弹出 U 盘 + 无界面 CLI 模式（`tools/configurator`）**：
  - 全部 U 盘文件写入升级为 `fsync` 立即落盘 + 系统 `sync`，保存成功后网页直接提供 **「⏏ 一键安全弹出 U 盘并退出」** 按钮（仅对可移动 U 盘启用，自动校验盘符/挂载点绝不误弹系统盘），避免 FAT32 写缓存未落盘时直接热拔导致皮肤截断或脏分区。
  - 新增无界面命令行模式（双击不带参数仍正常启动网页界面）：支持 `--deploy-theme <my_theme.js>`（自动校验 128 KB / UTF-8 / 禁用接口、补齐 `hud`+`cluster` 依赖、保留原有 `dash.conf`、写 `v23_mode`、清 Mac `._*` 隐藏文件）、`--preset base|full|none`、`--install/--uninstall/--skip`、`--clean`、`--verify/--status`（含 `--json`）与 `--eject`。
- **U 盘根目录内置 AI 部署规矩（`AGENTS.md` / `CLAUDE.md`）**：
  - 车主直接把 U 盘目录交给本地 AI 文字部署时，AI 会自动读取规范并调用「改装设置」命令行完成皮肤校验、依赖补齐、隐藏文件清理与安全弹出，杜绝漏移 `Mods/`、漏开关或未弹出直接拔盘。
- 包含 `v23.0-beta.1` 的全部内容与车机二进制（已补全 `v23_off` 与 CLI 自检全套 Go `-race` 单测）。

## v23.0-beta.1
> **Pre-release 尝鲜测试版说明**：本版本为下一代 `v23` 60fps AI 自定义皮肤架构的首个公开尝鲜包，**正式稳定版仍保持 `v22.1`**。**默认安装不启用 `v23_mode`，开机 100% 稳跑与 `v22.1` 完全一致的经典稳定通道**；仅当你在「改装设置」里主动勾选「启用 v23 60fps 皮肤引擎（Beta 尝鲜）」后才会切换进入新引擎，且全程受车机三层自动保险丝保护。

- **普通车主一站式零门槛体验（「改装设置」 + U 盘一次写入，无需连 8080 热点）**：
  - **「改装设置」（Mac / Windows）整合全流程（`tools/configurator`）**：
    - 新增 **「v23 60fps AI 自定义皮肤（Beta 尝鲜 · 可选）」** 面板，默认不勾选（稳跑 `v22.1`）；
    - 内置 **一键下载空白模板 `my_theme.js`**（文件头写满给 AI 看的坐标禁区、43 项车况变量与画笔规范，支持同一个文件用 `const THEMES = [...]` 写 1～8 套皮肤，并提醒 AI 写完引导你在浏览器预览）；
    - 内置 **1:1 浏览器试驾模拟器**（直接从「改装设置」点按钮打开，零额外文件；支持键盘 `W/S` 油门刹车、`A/D` 转向、空格一键弹射、`ACC 巡航底部居中遮挡区`模拟、冷车传感器未就绪模拟、拖拽加载 `my_theme.js` 与三层保险丝破坏测试）；
    - 导入 AI 写好的 `my_theme.js` 后，点一次「保存到 U 盘」即可把 `v23_mode` 与 `themes_user/my_theme.js` 写入 U 盘；上车插 U 盘一次刷入生效（不装 8080 无线控制台模块也能 100% 使用；取消勾选重刷一次 U 盘即可退回 `v22.1`，升级未提供新皮肤时自动保留车机原有皮肤）。
  - **独立离线预览包随压缩包附赠**：发布包 `v23皮肤模板/` 目录与仓库 `tools/preview/` 同步提供单文件零依赖 `preview.html`（108 KB，断网双击即用）+ `my_theme.js` + `THEME_API_SPEC.md`，方便直接分享给车友或 GitHub Discussions。
- **车机端统一单画布 60fps OpenGL ES 2.0 + QuickJS 零编译皮肤引擎（`cl_render` + `clusterd`）**：
  - **CarPlay 实时地图与 60fps 仪表同屏（窗口 `58`，`[58, 33]`）**：NVDEC 硬解 CarPlay 地图流（~20fps）经 `screen_blit` 写入三缓冲离屏 RGBX8888 表面，优先通过实车驱动原生 `EGL_KHR_image_pixmap` 零拷贝绑定为 GLES2 纹理（不兼容时自动无缝退回 20fps `glTexSubImage2D`），上层指针、圆弧、运动条、导航卡与文字全部由 Tegra K1 GPU 以 60fps VSync 合成；复用 `navbox.c` 已加载的原厂 `ZYHei_GB18030_c.ttf` + `VWTextCarUI-Bold.ttf` 升级为 `1024×1024` 共享 GLES2 动态字形图集；支持稀疏采样地图亮度 + 滞回防闪烁自动昼夜判定。
  - **默认只内置 1 套内置默认经典皮肤（`default_classic`）**：100% 沿用老用户 `dash.conf` 43 项勾选与大字导航卡；支持全部 17 个 `ctx.*` 高速画笔 + 可选 ≤ 8 KB 自定义 GLSL ES 1.00 光效着色器；冷车未就绪信号（`NaN/-999`）统一清洗为有限 `0` 并提供 `bus.ready.*`，杜绝 `.toFixed()` 抛错。
  - **三层自动保险丝保障（无需 8080 救砖）**：
    - **第 1 层（QuickJS 安全沙盒）**：纯核心 QuickJS（零 `quickjs-libc`/`pthread`/`assert`、物理移除 `eval`/`Function`），强制 **128 KB 单文件上限 + 4 MB 16B 对齐精确内存封顶 + 256 KB 栈上限 + 单帧 10 ms 硬中断强杀 + 掉帧看门狗 + 冷启动崩溃哨兵**；任一触发当帧 **0 黑屏** 补画内置默认经典皮肤并在仪表顶栏弹出报错原因与行号，坏 GLSL 光效仅降级关闭光效层；
    - **第 2 层（`clusterd` 秒退 `v22.1`）**：`v23` 渲染进程异常退出或 8 秒内未就绪，立即写 `/tmp/v23_fallback_v22` 并自动无缝拉起久经验证的 `v22.1` 经典 `screen_blit` 通道，本次行车照常看导航；
    - **第 3 层（原车地图硬兜底）**：30 秒内连续崩溃 3 次自动熔断回大众原车地图 `[33]`，行车中方向盘双击 `OK` 随时可手动切回原车地图。
- **8080 无线控制台（进阶可选）同步支持 `v23` 极客热调（`touareg_netd`）**：
  - 新增 `v23_mode` 开关、`/api/theme/status` 状态查询、流式 **128 KB** `/api/theme/live`（直写 `/tmp/theme_live.js` 内存盘，**0 次 eMMC 闪存写**，1 秒热生效）、`/api/theme/save` 停车固化保存与 `/api/theme/select` 风格切换（全部受 `X-Pin`、`X-Requested-With` 与车速停车锁保护）。
- **车机 QNX 6.6 ARMv7 二进制构建信息与校验和**（Ubuntu `clang 14.0.0` + `arm-linux-gnueabi-ld --hash-style=both` + `qnx65-armv7-toolchain`，`src/build.sh`）：
  - `cl_render`（含 QuickJS + GLES2 引擎，1.4 MB，0 非弱缺失符号 / 0 私有 `libm` 符号）：`768e8875f0b6047d2f74b273d1a5e2eec342da83e154fcb855c035c27fade116`
  - `clusterd`：`096a71c1b37bdcf9ebba3b1d3e66428af38488177c585ed0e3d7f4db695d4f64`
  - `touareg_netd`：`1154362bc7b52c4434e839485baf1c0a757aeab162b017ea7641b5413f2f1259`
  - `cl_probe.so`（与 `v22.1` 完全一致）：`e260013df86291611225856c6f1c3c05a1d12857bfeaaa0514d1494192cbfa24`
- **诚实透明的验证边界说明**：
  - ✅ **已全量实测通过**：独立离线 `preview.html`（真 Chrome 隔离零外链 0 报错）、`tools/configurator` Go `vet`/`-race` 单测、主机 4 套 C 单测（`test_wired_rg`/`test_ota`/`test_netd`/`test_v23_theme`，含 17 项 `ctx` 接口、7 项安全熔断、冷车兜底、72KB/140KB 限额、32KB 8080 流式上传、亮度自动昼夜，ASan + UBSan 全绿）、`cppcheck` 静态分析、QNX 6.6 ARMv7 真实交叉编译与 `carlibs_v1.tgz` 全量符号审计（0 缺失非弱符号、0 私有数学符号）。
  - ⚠️ **待实车最终复核（因此发为 Pre-release 且默认不启用 `v23_mode`）**：Tegra K1 实车 GLES2 60fps 帧率与 CPU 占用、`EGL_KHR_image_pixmap` 零拷贝命中率（未命中会自动降级 `glTexSubImage2D`）、CarPlay 重连切屏与实车中文字体图集观感、以及车机端三层保险丝真机触发表现。欢迎有兴趣尝鲜并愿意反馈脱敏诊断包的车友测试！

## v22.1
- **无线控制台全面安全加固 + OTA 官方 Ed25519 数字签名 + CI/测试与发布体系升级**：
  - **无线控制台 PIN 鉴权 Fail-Closed + 首次启动自动随机生成并上屏显示（`touareg_netd` + `cl_render`）**：
    - 彻底移除未配置 `web.pin` 时默认放行的历史兼容路径；`check_pin_auth()` 改为严格 **fail-closed**（无有效口令时返回 `503` 拒绝所有 `/api/` 请求）；
    - 为兼顾无痛上手与旧版升级：`touareg_netd` 启动时若检测到车机尚未配置 `web.pin`，自动使用 `/dev/urandom` 无偏生成 **6 位随机数字初始口令** 原子落盘并写入 `web.pin.unconfirmed` 与内存盘 `/tmp/touareg_setup_pin`（`0600`），由 `cl_render`（`navbox.c`）在仪表屏幕弹出高对比度大字口令卡片（即使 `nav_box=0` 也可显示，首次未登录即熄火重启仍会自动重显）；手机首次使用该口令登录 `8080` 成功后立即永久清除提示与标记；
    - 彻底取消 URL query `?pin=` 传参（文件与诊断包下载前端改为 `fetch` 带 `X-Pin` 请求头转 `Blob` 触发下载），消除浏览器历史与日志泄露口令的风险；
    - 限速由全局计数升级为**按来源 IP 独立的 16 槽防挤占静态表 + 阶梯指数退避（30s → 120s → 300s → 900s，1 小时无失败自动衰减降级）**，杜绝同 Wi-Fi 他人误输把车主锁死的拒绝服务问题与多 IP 轮换绕过；桌面「改装设置」新建口令要求提升至 **6～16 位**数字/字母（车机端继续兼容旧版已存在的 4～8 位口令）。
  - **离线无线升级（OTA）新增官方 Ed25519 数字签名与两阶段先验签后解包（`ed25519_verify.h` + `ota_pubkey.h` + `ota_util.h`）**：
    - 车机端内置 32 字节官方 Ed25519 公钥（单公钥设计，未来若需轮换公钥须通过 U 盘升级）；采用**两阶段先验签后解包**设计——第一阶段只读 tar 头与元数据并校验 32 位八进制防溢出、完成纯 C99 RFC 8032 Ed25519 验签（含 `S < L` 规范性检查）与 `version.txt` 校验，未通过不向 `.ota_stage` 写入任何解包组件；验签通过后再解包逐文件核对 SHA-256 并拒绝重复 tar 条目；
    - 官方 Release 打包脚本（`tools/make_release.sh`）与 GitHub Actions 自动使用仓库 Secret 私钥签名并核对公钥一致，私钥严格离线/存于独立密钥库、绝不进入 git；本地 SSH 开发者可在车机手动创建 `/mnt/app/eso/bin/apps/wifi_dev/allow_unsigned_ota` 测试未签名开发包（网页端绝不暴露该开关）。
  - **大体积桌面配置器二进制出库 + 发布校验和**：
    - 从 git 源码树移除 16.6 MB 的 `USB/改装设置（Mac）.command` 与 `USB/改装设置（Windows）.exe` 并加入 `.gitignore` 与 CI 拦截；每次发版由 GitHub Actions 从 `tools/configurator` 源码交叉编译打包，并随 Release 同步发布 **`SHA256SUMS.txt`** 供车主核对完整性。
  - **C 代码安全审计收尾 + 测试/静态分析体系升级**：
    - 全仓清理剩余 `strcpy` / `sprintf` 调用，顺带修复 `cluster.c` 调试日志截断写边界，并将 `touareg_netd.c` 全部 9 处常量 `system()` 统一收口并消除 GCC `-Werror=unused-result`；
    - 将内嵌在 YAML 中的测试抽离至独立 `tests/` 目录（`test_ota.c`、`test_netd.c`、`run_c_tests.sh`、`pre_release_check.sh`），全面覆盖 RFC 8032 Ed25519 向量、八进制溢出、先验签后解包、OTA 篡改/穿越/回滚、fail-closed PIN、首次随机生成与跨重启保显、按 IP 退避/衰减限速及 CSRF 拦截；CI 全面开启 **`-fsanitize=address,undefined`（ASan + UBSan）**、**`cppcheck`** 静态分析与 **`go vet` / `go test -count=1 -race`**。
- **旧用户升级路径与 PIN 兼容性说明（必读）**：
  - **重要：`v22.01` 及更早版本首次升级到 `v22.1` 必须使用 U 盘覆盖刷入**：旧版车机 `ota_util.h` 尚未内置 Ed25519 公钥，白名单不含 `manifest.sha256.sig`，直接上传新版 `touareg-ota-v22.1.tar` 会被旧版安全拒绝（不会损坏车机）；用 U 盘刷入 `v22.1` 之后，后续升级即可继续使用 `8080` 无线 OTA。
  - **已有 `web.pin` 的 `v20+` / `v22.01` 用户**：通过 U 盘覆盖刷入 `v22.1` 时，车机原有 `web.pin` **自动完整保留**（兼容原 4～8 位口令，正常开机零额外闪存写入），不会被锁在控制台外。
  - **极早期未配置过 `web.pin` 的旧版用户**：`VW_WiFi_Dev` 安装脚本不再误删或阻断升级；重启后 `touareg_netd` 会自动生成随机 6 位口令并在途锐仪表屏醒目显示（未登录即熄火重启仍会自动重显），手机照屏输入登录一次即永久隐藏（未装仪表模块的其他 MH2p 车型可通过 SSH 读取 `/mnt/app/eso/bin/apps/wifi_dev/web.pin`，或在电脑「改装设置」里自定义 6～16 位口令重刷）。
- **车机 QNX 6.6 ARMv7 二进制构建信息与校验和**（Ubuntu 22.04 `clang 14.0.0` + `arm-linux-gnueabi-ld` + `qnx65-armv7-toolchain`，`src/build.sh`）：
  - `touareg_netd`：`2d844e50c167c3ce785450fe12e0dbaa55a92c35d48b06d6bebd38e8ce7d97f2`
  - `cl_render`：`bf20e3fa9e5ce039e2acb03490cd60170e69d89c58a78fe5d89bcac25f002cef`
  - `clusterd`：`e88818a0cb4a7778b1cc9fc35845a67872dcf075f15ee002de2f9530982e1f90`
  - `cl_probe.so`：`e260013df86291611225856c6f1c3c05a1d12857bfeaaa0514d1494192cbfa24`
- **验证边界说明**：全套 QNX 6.6 ARMv7 二进制已完成交叉编译与 `readelf` 符号审计；macOS Clang 与 Linux GCC 下 ASan/UBSan 全量 C 单测、`cppcheck`、`go vet`/`go test -count=1 -race` 及真实 Ed25519 私钥签包 + 车机内置公钥验签回滚闭环均已通过；**`v22.01 → v22.1` U 盘升级保留旧 PIN、首次随机 PIN 上仪表屏显示与登录后清除、实车 OTA 签名包/篡改包拦截、实车回滚与 3 次崩溃安全模式共 5 项待上车实机最终复核**。
- 包含 v22.01 的全部内容

## v22.01
- **全面代码审计修复与细节打磨（含全量 `v22.0` 新特性）**：
  - **修复运动条阻尼平滑动画节奏（`cl_render`）**：调整 `cluster.c` 空闲补画与 `dash_tick()` 判定顺序避免丢弃已算好的收敛帧；修复 `dash.c` 从静止起步首帧 `dt` 偏大导致单步跳幅过大的问题，让 10Hz 遥测数据以 3～4 帧均匀平滑过渡。
  - **修复独立 GLES2 60fps 引擎 3 处车端兼容隐患（`gles60.c` + `Rebind.java`）**：修复发动机启停/熄火 `0 rpm` 时转速条卡在最后非零值不归零的问题；窗口格式与 EGL 配置对齐已验证的 `SCREEN_FORMAT_RGBX8888` 并为 `gl*` 符号解析增加 `dlsym` 兜底；双击 OK 键切回原车地图时自动暂停后台 60fps GPU 循环。
  - **改进语音键短按唤 Siri（试验，`SiriShort.java`）**：修复未装仪表地图模块（仅装 HUD + Siri 模块）时 `carplayOnline()` 恒为假的问题，新增 `/tmp/cluster_cp.state` 与 `DSICarPlayListener` 在线状态反射检测；配置器与控制台统一标明试验提示。
  - **加固启动熔断、无线控制台性能与脱敏过滤器**：调整 `VW_HUD_3` Persist 脚本先做安全模式/3 次崩溃熔断判定再创建启用标记，消除冷启动竞态窗口；`touareg_netd` 将状态轮询的 3 次 `pidin | grep` 合并为单次缓存快照并补齐跨品牌目录存在性检查；升级 `ota_util.h` 脱敏过滤器支持大小写不敏感的 `pin=`/`psk=`/`password=`/SSH 私钥行脱敏及独立 17 位 VIN、11 位手机号掩码；电脑端 `tools/preview/index.html` 增加老版浏览器圆角绘制兼容。
  - **严禁商业用途条款强化**：`LICENSE.ADDITIONAL-TERMS.md` 及桌面配置器/`8080` 控制台内置声明明确禁止任何形式的商用、售卖、付费代刷或商业捆绑；版本号采用单小数点规则（`v22.01` 小补丁 → `v22.1` 新功能 → `v23` 大换代）。
- **验证边界说明**：全套 QNX ARMv7 二进制、Java 1.4 JAR（major version `48`）及双端 Go 配置器已完成交叉编译、符号审计与 C/Go 单元测试及 `touareg-ota-v22.01.tar` 验签回滚回归；语音键短按 Siri、独立 `gles60_mode` 与实车 OTA 等车端新增交互待实车复核。
- 包含 v22.0 的全部内容

## v22.0
- **全链路安全熔断 + `8080` 离线无线升级（OTA）& 脱敏诊断 + 语音键短按 Siri + 10Hz 阻尼平滑与独立 GLES2 60fps 引擎**：
  - **全链路 3 次崩溃零损耗安全模式自动熔断（正常开机零 eMMC 写入）**：
    - 保护范围从原 `io-pkt` 扩展至全栈：J9 HMI 插件（Bundle `97` `VWClusterNav` + Bundle `98` `VWPopupFilter`）、`cl_probe.so`（`dio_manager`）以及 `clusterd` / `cl_render`（开机只读比对 `/mnt/crashlogs/` 崩溃计数基线 + 运行期 30 秒连崩 3 次熔断回退原车地图 `[33]`）；
    - 支持 `8080` 无线控制台顶部告警横幅、手动安全模式开关（`safe_mode`）及一键清除锁并刷新基线。
  - **手机 `8080` 无线控制台重磅升级（`touareg_netd` v22.0）**：
    - **离线无线升级（OTA）与一键回滚**：支持直接上传官方 Release 提供的 `touareg-ota-*.tar`（流式直写 `/mnt/app/eso/bin/apps/.ota_stage/pkg.tar`，绝不占 `/tmp` 内存、上限 6 MB），纯 C FIPS 180-4 SHA-256 逐文件校验 + 6 组件严格白名单 + 路径穿越/符号链接拦截，写入前自动备份至 `.ota_backup/`，支持网页一键回滚；
    - **一键脱敏排障诊断包（`GET /api/diag`）**：自动汇总版本、安全模式状态、配置文件、崩溃列表与关键日志尾段，自动脱敏 Wi-Fi 密码、管理口令、SSH 私钥、手机号与 17 位 VIN。
  - **方向盘语音键短按直接唤 Siri（试验，新增可选模块 `VW_HUD_5_SiriShortPress` + `8080` 实时开关 `siri_short`）**：
    - 连接 CarPlay 时短按方向盘语音键直接唤出手机 Siri（无需长按 2 秒），未连接 CarPlay 时保持原车语音，长按不受影响；支持仅装 HUD（无需仪表地图）即可检测 CarPlay 在线状态；注：部分固件下短按可能同时触发原车语音，属试验功能，默认存放于 `USB/未选模块/` 按需勾选（依赖 `VW_HUD_2_ClusterNav`）。
  - **10Hz 遥测 + 运动条阻尼平滑（`smooth=1`）+ 独立 GLES2 60fps 动画引擎（`gles60.c`）**：
    - 保留 `v21.1` 稳定的 `capture=h264` 地图投屏与窗口 `58`（`[58, 33]`）覆盖架构无需重写：`Dash.java` 采样提频至 `10Hz`，`dash.c` 新增 `smooth=1` 指数阻尼插值（运动条流畅收敛，稳态巡航自动降回 300ms 零额外 CPU 开销）；
    - 新增独立 OpenGL ES 2.0 硬件加速引擎 `src/cl_render/gles60.c`（`capture=gles60`，同一窗口 `58`，通过 `eglGetProcAddress` 动态解析 `gl*`、不硬链 `-lGLESv2`，`eglSwapInterval(dpy, 1)` 锁死 60fps VSync），作为全屏 60fps 动画仪表的试验通道与自定义主题模板（`8080` 网页可开关 `gles60_mode`）。
  - **电脑端离线 CSV 回放与布局预览器（`tools/preview/index.html`）+ AI 无线开发硬件/渲染护栏**：
    - 浏览器本地即可按 `1920×639` 还原左右 `295px` 信息框、导航卡与原厂斜边参考线，直观对比 `smooth=1` 与 5Hz 阶跃，支持拖入真实 `drive_logs/*.csv` 回放、一键导出 `dash.conf` 与截图分享到 GitHub Discussions；
    - `README.md` 与 `docs/07` 补齐车机 2 GB RAM、`/tmp` 内存盘、eMMC 零高频写、锁车断电与 CPU 软渲 vs GLES2 60fps 的明确开发界限；行车记录 U 盘折叠收纳为「进阶工具」并标注品牌正品 U 盘建议。
  - **自研有线 iAP2 导航解析器与免费开源提示完善**：
    - 有线 CarPlay 导航解析模块重构为独立自研实现（`src/cluster-probe/wired/cl_wired_rg.{h,c}`），并同步在桌面「改装设置」（Windows/Mac）、车机 `8080` 无线控制台与刷机脚本中内嵌醒目的免费开源提示。
- **验证边界说明**：全套 QNX ARMv7 二进制（`cl_probe.so` / `clusterd` / `cl_render` / `touareg_netd`）、Java 1.4 JAR（`VWClusterNav_v6.jar` / `VWPopupFilter.jar`，全类 major version `48`）及双端 Go 配置器已完成交叉编译、符号/哈希表审计、`cl_wired_rg` & `ota_util` C 单元测试与真实 `touareg-ota-v22.0.tar` 验签回滚回归；`v22.0` 新增车端交互项（语音键短按 Siri、独立 `gles60_mode` 与实车 OTA）待上车进一步实测复核。
- 包含 v21.1 的全部内容

## v21.1
- **国行途锐 P 版全系安全通刷（`MH2p_CN_VWG36_P*`）+ 根治 0.1s 仪表瞬闪原车地图 + 消除静止流 6 秒误断连**：
  - **国行途锐 P 版全系自动通刷与安全熔断**：
    - `VW_FullScreenCarPlay`、`VW_HUD_1/2/3/4`、`VW_Wireless5GHzFix` 全部由死锁 `P2878` 放开至国行途锐全部 P 版固件 **`MH2p_CN_VWG36_P*`**（覆盖 `P2878`、`P2876`、`P2838`、`P9832` 等，仍严格拦截海外及非途锐车型）；
    - **`cl_probe.so` 彻底消除 `0x3E4` 结构体硬编码偏移**：改为直接通过 PLT Hook 截获 `AirPlayReceiverSessionSetHomeKitSecurityContext(session, pairing)` 动态取得配对会话指针（并带 Thumb-2 指令自动探针兜底与安全熔断，未知版本不解引用野指针、不搞崩 CarPlay）；
    - **全屏与 Java 插件自动防呆**：`vhpatch` 原生校验 `viewhandler.zip` 大小、CRC32 与 38 字节指纹，皮肤不一致自动跳过不改任何文件；`Bridge.java` 补齐 `ListManager` / `ASLNavBAPAPI` / `aslPropertyManager` 判空保护。
  - **彻底修复仪表盘约 0.1 秒瞬闪回原车地图 / 透底闪烁（`cl_render` + `Rebind.java` 双层根治）**：
    - **`cl_render`（`cluster.c`）**：显式锁定窗口 `58` 为 `SCREEN_TRANSPARENCY_NONE`（杜绝底层原车地图 `33` 透底）；严格遵循 QNX Screen 缓冲所有权约定，每次送显前实时查询 `SCREEN_PROPERTY_RENDER_BUFFERS` 仅向真正的后缓冲绘制，**彻底移除空闲心跳向合成器重复提交当前 Front Buffer 的违规操作**；新增 `g_pinned_didx` 锁定最近一帧已解码 YV12 表面，防止 20ms 节流补帧或 300ms 信息框空闲重绘与下一帧 NVDEC 硬解争抢同一解码缓冲；
    - **`Rebind.java`（`VWClusterNav_v6.jar`）**：改为基于 `DSIProxy` 注册 `DSIDisplayManagementListener` 监听仪表屏 4 的 `showDisplayablesResult` / `activeContext` 事件驱动守护——平时 `[58, 33]` 在位时 **0 次多余 3 秒盲刷 `showDisplayables`**，原车切屏时 ≤100ms 立刻顶回，不再调用在仪表屏 4 必抛 `NullPointerException` 的 `widgets.DisplayManager.getActiveDisplayables(4)`（不可用固件自动降级 5 秒兜底）。
  - **修复静止画面 / 测试版 iOS 下误判断连跳回原车地图（`cl_probe.so` + `clusterd`）**：
    - `cl_probe.so` 在收到第二屏（stream 111）的**任意有效报文**（含每秒一次的 `op=5` 保活包及等待关键帧 `wait_idr` 期间）时，均递增 `/cluster_h264_shm` `flags` 高 24 位心跳计数（100% 兼容现有 SHM 布局），并修复 `op=0` 空载荷加密包（`bs==16`）漏增 `nonce` 导致后续解密永久错位的问题；
    - `clusterd` 将 `dio_manager` 崩溃兜底判据改为同时监控心跳计数与视频字节数且超时放宽至 10 秒，不再把等红灯/静止画面/iOS 停发视频帧超过 6 秒误杀切回原车地图（正常断开仍立即清标志 3 秒恢复原车地图）。
  - **电脑端「改装设置」更新至 `v21.1`**（Windows x64 / macOS Universal 双端同步重编）。
- 包含 v21.0.1 的全部内容

## v21.0.1
- **紧急稳定性、安全与体验热修复（强烈建议所有 `v21.0` 用户直接替换本版）**：
  - **修复桌面「改装设置」启动白板崩溃（Mac / Windows 均受影响）**：移除 `tools/configurator/web/index.html` 中遗留的 `$('maxrows')` 空节点引用，新增预览区「大字导航信息卡」实时可视化预览、修复 Windows OneDrive 桌面路径探测与 Wi-Fi SSID 32 字节标准校验，并去掉行车记录 AI 模板里的 3.0T 写死字样
  - **修复洁净车机首次冷刷持久化失败**：移除 `VW_WiFi_Dev`、`VW_NoSimPopup`、`VW_NoBtAuthPopup` 6 个 `Update/*.sh` 末尾多余的 `mount -ur /mnt/app`（防止把 `/mnt/app` 提前锁回只读导致上游 `modkit_install.sh` 写入 `servicemgrmibhigh` 失败）；同时修复 `VW_HUD_1` 卸载时误覆写 `VW_Wireless5GHzFix`、`VW_NoBtAuthPopup` 卸载误删 `v20.2` 旧版 SIM 屏蔽以及 `authorized_keys` 尾行缺失换行问题，并对 `sshd` 显式启用纯密钥认证加固
  - **修复手机无线控制台 3 处车机安全与体验缺陷（`touareg_netd` + `web_ui.html`）**：修复 QNX 32 位无符号 `time_t` 下溢导致的行车安全锁（>3 km/h）与 PIN 30 秒防爆破锁定双双失效问题、修补认证前 HTTP 请求体栈溢出漏洞、限制下载接口为普通 CSV/TXT 文件、消除前端日志文件名 XSS、修复 HTTP 下“复制 SSH 命令”失败与 429 错页问题，并将手机端 43 项指标升级为分类标签 + 推荐大字预设 + 8 秒定时状态轮询
  - **修复有线 CarPlay 导航/车道解析双重跳过 6 字节头（`cl_probe.so`）**：修正 `rg_core.inc` 重复跳过 iAP2 报文头导致的首 TLV 错位，移除日志中的明文 ChaCha20 密钥并在会话 TearDown 时清空悬空指针
  - **仓库轻瘦身、合规与整页视觉翻新**：合并 6 份重复 `aeabi_shim.h` 至 `src/common/`、清理过时旧产物与死文件、补齐发布包内附 `LICENSE`/`LICENSES/` 与免费开源说明、新增 `.github/workflows/ci.yml` 自动体检与发版现编配置器，并全面焕新 `v21` 仪表示意图、电脑端与三屏手机端界面图及 `README.md` 视觉排版
- 包含 v21.0 的全部内容

## v21.0
- **仪表大字粗体视觉重构 + 内嵌运动刻度进度条 + 左右等宽对称大字导航卡 + 43 项真实物理传感器遥测**：
  - **行车大字粗体与内嵌运动刻度条（`dash.c` + `gen_dash_font.py`）**：特别致谢社区车友 [@luanqibazao0123-bot](https://github.com/luanqibazao0123-bot)（[#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)）分享的实车视觉效果图与信息框仪表化创意！本次围绕行车余光一瞥即读重构排版 —— 1～5 项锁定 **`46px` Bold 粗体数字 + `24px` Bold 项目名**（6 项 `41px` Bold），左右两侧信息框字号**完全独立计算**，互不拖累缩小；左右卡片统一为**严格镜像等宽（`295px`：`x=5..300` 与 `r_x=1620..1915`）**，严丝合缝对齐左下挡位与右下车速斜边，并在动态数据行内嵌三类高精度运动刻度条（`bars=1`，可开关）：
    - **转速 / 功率 / 扭矩 / 油门 / 制动**：斜切平行四边形分段运动条（冰青色 → 琥珀色 → 暗红底/亮红红线尾段）
    - **G 值 / 纵向 G / 横向 G / 转向角 / 俯仰角 / 侧倾角**：带白色零位刻度的居中双向滑块条
    - **机油温度 / 变速箱油温 / 冷却液温度 / 胎压 / 燃油存量**：低温冰蓝 / 适温青绿 / 高温红连续区间状态条
  - **左右等宽大字导航信息卡与常驻待机模式（`navbox.c`）**：导航卡与左信息框严格等宽等高对齐（`295×344`），全面放大路口剩余距离、当前进入道路名称、下下路口预告以及底部 **剩余路程 / 剩余时间 / 预计到达** 三行大字；新增 **`nav_box=2` 常驻待机导航框模式**（可选「仅导航时弹出」或「常驻显示——未导航时展示巡航待机与当前道路，进退导航零跳动」）
  - **新增 8 项途锐真实物理底盘/越野/胎压数据（总计 43 项，零估算伪数据）+ 8AT 挡位（`D1～D8`）齿比标定**：
    - 通过实车验证只读接入 `de.vw.mib.dsi.carcomfort.DSICarComfort`（RDK 直接胎压监测）、`DSICarDrivingCharacteristics`（车身倾角，需配备空气悬架底盘；无空悬车型如中规 2021–2022 eHybrid 无上报）与 `DSINavigation`（GNSS 海拔），信息框新增 **`tires`（单行四轮胎压）、`tpfl/tpfr/tprl/tprr`（四轮独立胎压 bar，低压预警附 `!`）、`pitch`（俯仰角 `°`）、`roll`（侧倾角 `°`）、`alt`（海拔 `m`）**，所有车友均可在电脑端「改装设置」或手机 `8080` 无线控制台自由组合
    - 针对途锐 `DSICarVehicleStates` 原厂 `currentGear` 常报 `0` 的缺陷，基于 2023 款 3.0TSI 实车采埃孚 **ZF 8HP65A + 3.076 主减速比** 锁止齿比实时标定兜底输出 **`D1～D8` / `S1～S8`** 挡位（注：大众官方仅标称 8 速手自一体 Tiptronic / AG8 采埃孚 8AT，未公开全系统一主减速比；2.0TSI 或 eHybrid 纯电/混动模式下可能存在齿比或解耦偏差）；`10Hz` 行车记录 CSV 同步扩充至 **34 列**真实物理传感器数据
  - **交互减法与独立选装模块规范化（10 个模块默认全关、均可独立安装与卸载）**：
    - 方向盘右侧 `OK` 键 **2 秒内连按 2 下（双击）** 切换 CarPlay 地图与原车地图拆分为独立选装模块 `VW_HUD_4_OkMapSwitch`（默认放在 `USB/未选模块/` 不开启，按需选装）
    - 电脑端「改装设置」新增**前置依赖联动弹窗**：单独点选需要前置模块配合的功能时（如勾选「仪表地图」自动关联「导航上 HUD」，勾选「OK 双击切地图」自动关联前两项），自动弹窗提醒并同步勾选（卸载时反向联动）
  - **工程健壮性与安全加固**：
    - 修复旧版 `VW_ClusterNav` 升级至 `VW_HUD_2_ClusterNav` 时的双 Persist 循环遗留问题、`Rebind.java` 周期日志异常、`VW_WiFi_Dev` 卸载 `/mnt/ota` 挂载保护，并为 `touareg_netd` 补齐 CSRF 请求头校验与 PIN 口令防爆破限速
- 包含 v20.3 的全部内容

全套 `v21.0` 组件已在 2023 款途锐（`MH2p_CN_VWG36_P2878`）完成实车全流程验证（大字运动信息框、左右 `295px` 对称对齐、实时与常驻待机导航卡切换、四轮胎压/倾角实车直读），全部二进制与配置器均通过 Java 1.4（class version `48.0`）、ELF `DT_HASH` 与 `go test` 自动化回归检验。

## v20.3
- **新增可选模块「去除『输入用户名』弹窗（屏蔽蓝牙 OBEX 认证）」**（`VW_NoBtAuthPopup`，默认放在 `未选模块/` 不刷入，按需在「改装设置」里勾选）：
  - 经车友实车刷入 `VW_NoCarNet` 排除众行家线索，并对全车 `zh_CN.res`（4,164 条文案）、`viewhandler.zip`（1,246 个界面）与 `lsd.jxe`（47,135 个类）逐层定位，确认反复弹出的「输入用户名」纯英文浮动弹窗唯一对应蓝牙 OBEX 认证界面 `Busrlo.jxe`（`BLUETOOTH_UID_SPELLER_REQ__LatinOnly`），由 `TargetASLPhoneBluetoothObex.dsiObexAuthenticationAuthenticationRequired()` 发送 `BLUETOOTH_CONNECT_AUTH_REQUIRED`（P2878 上为 `132`）触发
  - 通过共享 HMI 弹窗过滤插件 **`VWPopupFilter.jar`**（Bundle `98`，源码位于 `src/popup-filter-java/`）+ 独立开关文件 `no_bt_auth` 精准拦截该事件；**不影响正常蓝牙配对（`131`/`144`）、蓝牙通话、蓝牙音乐与 CarPlay**
- **升级 Bundle `98` 为共享单代理弹窗过滤器（`VWPopupFilter`）**：
  - `VW_NoBtAuthPopup`（开关 `no_bt_auth`）与 `VW_NoSimPopup`（开关 `no_sim_dataonly`）共用单一 `VWPopupFilter.jar` 代理包装 `ServiceManager.systemEventSender`，彻底避免双模块同时安装时互相覆盖代理链；可任意独立安装/卸载（仅在最后一个开关也被卸载时才移除 Bundle `98`），并自动平滑迁移 `v20.2` 的旧版 `VWNoSimPopup.jar`
- **移除 `v20.2` 中的 `VW_NoCarNet` 模块**：经实车排查确认「输入用户名」弹窗并非众行家引起，故不再提供关闭众行家/隐藏顶栏「众」字图标的选项（此前刷过 `v20.2` `VW_NoCarNet` 的车友若需恢复顶栏「众」字图标，用 `v20.2` 包将其选为「卸载」刷一次即可）
- **「改装设置」程序更新至 `v20.3`**（Windows x64 / macOS Intel+Apple Silicon 通用二进制）
- 包含 v20.2 的全部内容

`VW_NoBtAuthPopup` / `VW_NoSimPopup` 共享插件已完成 Java 1.4 常量池审计、双事件模拟拦截测试、以及与 Bundle `97`（`VWClusterNav`）和 `v20.2` 旧版迁移的全排列往返回归校验，U 盘冷刷上车实测待进一步复核。

## v20.2
- **新增可选模块「去除『输入用户名』弹窗（关闭众行家）」**（`VW_NoCarNet`，默认放在 `未选模块/` 不刷入，按需在「改装设置」里勾选）：
  - 在 ModKit `Post` 阶段将 5F 众行家在线服务 HMI 开关（`0x5F22:0x0986` / `Dia_Anp_10894`）设为停用（`0`），随后由 ModKit 自动执行 `gem-reset` 生效，消除众行家服务过期或固件升级后反复弹出的「输入用户名」窗口及顶栏众行家图标
  - 不影响 Wi-Fi、蓝牙、CarPlay、Android Auto、HUD 与仪表地图；随时可在「改装设置」里选「卸载」写回 `1` 恢复原车（仍在用众行家 App 远程控车的车主请勿勾选）
- **新增可选模块「屏蔽『SIM 卡仅用于数据连接。』弹窗」**（`VW_NoSimPopup`，默认放在 `未选模块/` 不刷入，按需在「改装设置」里勾选）：
  - 独立 J9 Java 1.4（class version `48`）HMI OSGi 插件（Bundle `98`，源码位于 `src/nosim-java/`），启动时从车机当前 `lsd.jxe` 动态解析 `generated.de.vw.mib.asl.internal.phone.ASLPhoneSystemEventConstants.PHONE_SIM_DATAONLY`（P2878 上为 `1410020`），代理包装 `de.vw.mib.event.internal.ServiceManager.systemEventSender`，仅拦截该弹窗事件，其余所有 HMI 系统事件原样透传
  - 完整覆盖 CarPlay / Android Auto 连接及冷启动竞态两条触发路径，不影响 SIM 卡数据联网、蓝牙、CarPlay 与 SOS（日志 `/tmp/vw_nosim.log`，创建 `/tmp/vw_nosim_off` 可临时停用）
- **`bundles.properties` 双向正交编辑升级（Bundle `97` 与 `98` 互不干扰）**：
  - 同步升级 `VW_HUD_2_ClusterNav`（Bundle `97`）与 `VW_NoSimPopup`（Bundle `98`）的安装/卸载脚本，改用 POSIX `awk` 仅增删各自对应的 Bundle ID 与配置行，任意顺序安装、升级或卸载任一模块均不会覆盖或误删另一模块
- **「改装设置」程序更新至 `v20.2`**（Windows x64 / macOS Intel+Apple Silicon 通用二进制）：新增上述两个弹窗屏蔽模块的独立勾选开关与使用提示
- 包含 v20.1 的全部内容

两个弹窗屏蔽模块的精确地址与调用链已基于一台 2023 款途锐（`MH2p_CN_VWG36_P2878`）实机只读转储与 `lsd.jxe` 完整字节码核实，并完成 Java 1.4 常量池审计、模拟延迟 OSGi 注入拦截测试及原厂 `bundles.properties` 全排列往返回归校验；U 盘冷刷上车实测待进一步复核。

## v20.0
- **新增可选模块「手机无线控制台（可选 SSH 开发）」**（`VW_WiFi_Dev`，默认放在 `未选模块/` 不刷入，不影响直接裸刷 U 盘的车主）：
  - 利用车机闲置的 `bcm2` 客户端接口后台自动连接手机个人热点（`dhcp.client -n -R` 独立路由，不占用无线 CarPlay，也不影响原车 `ecm0` 4G 车联网；开机等待原厂初始化稳定后再启动，并带 `io-pkt` 崩溃熔断保护）
  - 内置 `touareg_netd`（`touareg.local` mDNS 响应 + 仅绑定 `bcm2:8080` 的手机网页控制台）：打开热点后手机浏览器访问 `http://touareg.local:8080` 即可修改左右仪表信息框、车标高度、宽画布、追加备用 Wi-Fi，或把 U 盘 `drive_logs` 里的行车记录 CSV 直接无线下载到手机发给 AI 分析（内置 4～8 位管理口令保护与车速 > 3 km/h 行车锁）
  - **按需分离无线 SSH（2012 端口）**：普通车主不勾选 SSH 时，车机仅开放 `8080` 网页控制台；进阶玩家勾选开启 SSH 时，「改装设置」在本机用标准库随机生成本车专属的 Ed25519 主机密钥与登录密钥对（私钥自动保存到电脑桌面 `途锐无线SSH密钥/`，不留在 U 盘里），电脑或手机端客户端免旧版算法参数直连
- **「改装设置」程序更新至 v20.0**（Windows x64 / macOS Intel+Apple Silicon 通用二进制）：集成手机热点配置（自动转十六进制并兼容 iPhone 弯撇号 `’`）、管理口令与本车专属密钥本地生成
- **开发笔记与平台参考合并**：原 `vw-mh2p-dev-notes` 的分章开发笔记（`01~06`）、新增 [07 无线控制台与 SSH 开发](07-无线控制台与SSH开发.md) 及 `reference/R1~R5` 平台参考手册完整并入本仓库 `docs/`，供同平台 **大众、奥迪（MIB2+ High）、保时捷（PCM 5）、宾利、兰博基尼（LIS III）** MH2p 车型参考
- 包含 v19.7 的全部内容

已在一台 2023 款途锐上验证车机热态下的手机热点关联、无线 SSH 登录、`touareg.local` 解析与 `8080` 网页状态读取；新版「改装设置」U 盘冷刷、锁车休眠后的冷启动自启、网页端保存写回 `dash.conf` 及安卓端客户端直连待进一步上车复核（iPhone 首次连接请开启「最大兼容性」并停留在「设置 → 个人热点」页面亮屏 3～5 秒）。

## v19.7
- HUD 路名：高德导航开始时的"请行驶到XX门"只显示"XX门"；几条路用空格隔开时（"A路 B路"）只显示第一条
- 仪表地图"看到更多路面"的设置（试验，默认不开）：`cl.conf` 里去掉 `#wide=2688`、`#view=85` 两行前面的 `#`。手机按 2688 宽画仪表地图，显示时缩到 85%，前方和两侧能多看到一截路；车标仍由显示程序平移到时钟下方
- 包含 v19.6 的全部内容

已在一台 2023 款途锐上实车验证（有线 CarPlay、高德导航）。车上已有 `cl.conf` 的，刷机不会覆盖它，要用新设置需在车上手动加这两行。

## v19.6
- **有线 CarPlay 也能上 HUD、仪表车标自动调整**：以前只有无线 CarPlay 有效。原因是有线时车机换了一套 iAP2 协议栈（Cinemo，走 USB），原来的导航数据钩子挂在无线那套上，看不到有线的数据，所以有线时 HUD 没有箭头，仪表也不知道在用哪个导航 App、是否在导航。现在 `cl_probe.so` 在 Cinemo 这边做同样的事：识别信息里加路线指引组件，请求导航数据，写进同一个状态文件，HUD 和仪表照常读取。手机拒绝修改后的识别信息时自动停用（到下次重启），不影响 CarPlay；在车机 `/mnt/app/eso/bin/apps/cluster/` 里放空文件 `wired_off` 可关闭
- HUD 路名去掉高德的"去往"（"去往XX路"→"XX路"）
- 仪表地图偶尔花屏：丢了一帧后先停在上一幅完整画面，等手机发来关键帧再继续（等待时每 2 秒请求一次），另外每 30 秒请求一次关键帧；显示程序发现数据被冲掉时也跳到最新数据等关键帧
- 高德车标识别只在高德会放车标的三个位置里找，误认更少
- 仪表日志按每次开机分文件夹保存到 U 盘（`cluster_logs/boot_1`、`boot_2`……），不再互相覆盖
- 试验：`cl.conf` 加 `wide=2400` 可让手机按更宽的仪表画地图，显示程序自己平移跟住高德车标；`view=90` / `85` 缩小显示看到更多路面。默认不开

已在一台 2023 款途锐上实车验证：有线 CarPlay 高德导航时的 HUD 箭头和路名、仪表车标自动居中、冷启动；无线 CarPlay 时的花屏恢复和关键帧请求（一次行程中未再出现花屏）。按开机分文件夹保存日志尚未用 U 盘刷机流程验证。

## v19.4.1
- 冷启动后仪表地图要晚 6 秒以上才出来：原因是显示程序启动慢（约 2.4 秒），错过了手机发来的关键帧。现在显示程序准备好后自己请关键帧，开机后地图一般 1～3 秒出来
- 信息框刚启动时不再显示无效的变速箱油温（-58）
- 「给AI分析行车记录.txt」写明行车记录里的几个无效值（车速 655.3、变速箱油温 -58 等），AI 分析时会先去掉
- 包含 v19.4 的全部内容

## v19.4
- **高德车标自动居中（默认开，仅高德需要）**：高德导航时会把车标往目的地方向挪约 3 厘米，车机拿不到目的地方向，没法提前补偿。现在显示程序每秒在仪表画面里找高德的车标（白天、夜间、车道级 3D 视图都能认），偏了约 3 秒挪回时钟下方。苹果地图、百度不受影响。不想要在「改装设置」的「高德车标位置」里选「关」
- **仪表地图偶尔不显示**：原因是显示程序的画面还没建好就切了仪表。现在等画面建好再切，6 秒没建好自动重启显示程序
- **信息框**：行车电脑项改为单行短名、和其它行一样大的字（本次 / 加油后 / 累计 + 油耗 / 里程 / 均速 / 时长）；宽度按每行计算，同样宽度能放更大的字
- **车标默认上移 35 行**，不挡仪表底部的驾驶辅助图案；开 ACC 时再自动上移
- **行车记录 U 盘**：`drive_logs` 里附「给AI分析行车记录.txt」（各列含义 + 提问模板），把 CSV 和它一起传给豆包、千问等 AI 就能分析
- 车机弹窗盖住 CarPlay 时不再 30 秒后断开（v19.3 的修复，已实车验证）

已在一台 2023 款途锐上实车验证。刷过旧版的车直接用新 U 盘覆盖刷入；车上的车标校准 `cl.conf` 保留，`dash.conf`（信息框和车标设置）会更新为 U 盘里的设置。

## v19.3
- 修复：车机显示原车界面（收音机、设置等）时，无线 CarPlay 每 30 秒断开重连一次，重连后如果还停在原车界面就一直循环。原因是仪表地图那路视频：中控画面停掉后，车机等手机发"心跳"，等不到 30 秒就断开；而仪表视频还在传，手机认为连接正在使用，不发心跳。现在只要仪表视频还在收，车机就不按超时断开；手机真的断了（仪表视频也停了），仍然按原来的 30 秒处理。不想要这个改动，在车机 `/mnt/app/eso/bin/apps/cluster/` 里放一个空文件 `ka_off`
- 高德转向补偿：CarPlay 断开重连时导航还在进行，高德有时不再把车标往转弯方向挪，补偿反而把车标推偏约 210 像素（实车截图对比：同一位置、同一个右转，补偿时偏左，不补偿时正好居中）。现在只对连上 CarPlay 之后才开始的导航做补偿；重连时已经在导航的，先不补偿，重新开始一次导航后恢复。手动选「开」的不受影响
- 仪表地图偶尔不显示（仪表上是原车地图）：以前只在开机后自动重启一次显示程序，重连 CarPlay 后也出现过，现在每次连上都在 20 秒时重启一次（仪表地图闪一下），重启后不再重复放大地图
- 包含 v19.2 的全部内容

尚未在车上验证。

## v19.2
- 仪表地图的车标位置，「改装设置」里新增三项（「仪表地图的车标位置」）：
  - **地图上移**：车标被仪表底部的驾驶辅助图案挡住时调大（默认 0）
  - **开 ACC 时再上移**：开自适应巡航时地图自动上移，关掉再慢慢移回去（默认 80 行）
  - **高德转向补偿** 自动 / 开 / 关：高德开了"车道级导航"时不会把车标往转弯方向挪，补偿反而把车标推偏。车机拿不到高德的设置，"自动"（默认）按高德有没有发车道信息判断（目前两台车的样本：发车道信息的那台就是不挪车标的），判断错了手动选开或关
  三项对高德、苹果、百度都有效，写在 `dash.conf` 里，每次刷机随 U 盘更新
- HUD 和仪表顶部的路名：百度导航"左转进入XX路"这类句子现在也只显示路名；以"沿""经"开头的真实路名（沿河大道、经X路等）不再被截掉第一个字
- 信息框「最大功率 / 最大扭矩」改为至少持续 0.3 秒的最高值，不再被深踩瞬间的冲高带偏
- 当前消耗：停车时车上偶尔报的无效值（32770）不再显示；行车电脑刚清零时平均消耗报的 3277.0 也不再显示
- 仪表地图可以用方向盘上下键缩放（试验）：仪表显示 CarPlay 地图时，原本给原车地图的缩放键改成发给手机。按下约 0.2 秒内响应（只有高德会执行，百度不响应缩放请求）。方向反了的话，在车机 `/mnt/app/eso/bin/apps/cluster/` 里放一个空文件 `zoom_flip`；不想要这个功能放 `zoom_off`
- 行车记录加一列 `acc`（ACC 是否开启）
- 车机重启后 CarPlay 自动重连、导航还在继续时，以前要重新开始一次导航车标位置才对（手机只在开始导航时发 App 名，重启后丢了）。现在记住上次的 App 名，重启后也能直接用
- 信息框新增「Trip」：仪表"行驶数据"里那个可清零的 Trip 里程（大众说明书官称「分里程表（里程）」）。仪表不把它发给车机，用总里程推算（`dash.conf` 的 `trip_base` 填 Trip 清零时的总里程）
- 左右两个框只共享行高：一个框的项目太宽放不下大字时，只有它自己换小一号字，另一个框字号不变，两个框高度也不变
- 车标默认位置左移 6 像素（实车截图核对：原来比仪表底部中间偏右约 6 像素）。已经装过的车不会覆盖自己的 `cl.conf`，需要的话手动把各 `area=` 的 x 减 6

尚未在车上验证。

## v19.1
U 盘安装脚本的修复，来自第一份在未改装车上完整刷机的日志（#2，感谢车主反馈）：
- 车机的 U 盘安装环境里没有 `wc` 命令，全屏 CarPlay、HUD、仪表地图在安装/卸载时"改前改后行数一致"的安全检查被跳过了（改动本身都正确写入）。现在改用 `awk` 计数，命令不可用时按检查失败处理，不改动文件
- 仪表地图安装日志里 `patched:` 一行因车机 `grep` 不支持 `-o` 报错，只影响日志显示，已修正
- 日志里 ModKit 打印的 `cp: ... Filename too long` 是 ModKit 自带复制命令的提示，重启后的 Post/Persist 脚本实际都已复制并运行，可以忽略

功能和 v19 相同；刷过 v19 且一切正常的车不用重刷。

## v19
- 仪表右下角（车速框上方）可以再放一个信息框，和左边一样任选项目、拖动排序，左右各自独立；两个框字号和高度都相同（项目少的框下面留空），左右对称
- 「改装设置」：信息框分「左边框 / 右边框」两页，效果示意同时显示两个框
- 左边框默认位置改成实车对齐后的位置（导航条下面，右边缘对齐挡位框的斜角，字号 36 px）
- 包含 v18.1 全部内容

右边框尚未在车上验证（位置按左边框对称估算，偏了可以改 `dash.conf` 的 `r_x`、`r_right`）。

## v18.1
第一次上车运行后的修复：
- 冷车时机油/冷却液/车外温度不再显示 -3276（车上报的无效值），和原车一样等有效值才显示
- 行车记录：车机每次开机时钟从 1970 年开始，文件重名时自动加 `_2`、`_3`，不会接到上一次的文件里

已在一台 2023 款途锐上验证：v18 插件加载、0–100 用的真实车速和四轮轮速读取、行车电脑三个存储器、行车记录写入 U 盘。仪表 CarPlay 地图上的 0–100/最大值显示和 U 盘刷机安装流程尚未在车上验证。

## v18
- 仪表信息框可选 0–100 计时、最大功率、最大扭矩、最大 G 值
- 行车记录：「改装设置」里一键把 U 盘改成行车记录 U 盘，约 10 次/秒记成 CSV
- 包含 v17 全部内容
