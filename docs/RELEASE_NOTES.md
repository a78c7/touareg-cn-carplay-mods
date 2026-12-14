# 版本说明（发布时自动取对应版本的一节作为 Release 说明）

## v25.3

### 车主速览

- **新增纯黑原厂风格全屏越野仪表 + 方向盘按键统一（已实车验通）**：切到越野/雪地模式自动弹出纯黑全屏越野仪表（带俯仰/侧倾、空气悬挂目标高度、前轮转角与超温告警），同时常驻内置皮肤槽位；现在车上直接按**方向盘上下键切皮肤、双击 `OK` 键秒切原车地图**，告别繁琐组合键。
- **「途锐中控」手机入口合一，支持添加桌面图标（本地全套仿真门禁已过）**：连 CarPlay 后只需打开 `http://touareg.local:8080` 一个网址，全新浅色/夜间双主题把「控车」「仪表」「设置」装进同一页，点 Safari「分享 → 添加到主屏幕」即可像 App 一样全屏用（原 `6001` 后台继续静默保留，老快捷指令完全不受影响）。
- **新增原车地图透明叠加信息框 + 找回无流待机皮肤（本地全套仿真门禁已过）**：未连 CarPlay 时可在原车仪表地图上透明叠加左右行车信息框，也可选装切回原车地图时继续保留（带约 1.5～2 秒切换提示）；同步补齐无 CarPlay 地图流时的待机皮肤开关，老版升级自动衔接。
- **修好 Siri 控车 3 大高频痛点，升级至 35 个原生家庭配件（本地全套仿真门禁已过）**：修复短按方向盘语音键唤 Siri 后一直倾听不执行（[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）、方向盘加热关不掉和相对调档失效（[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14) / [#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)），并新增独立「空调制冷」配件支持单关 A/C 不误关整套空调；文档同步补齐原生 Siri 与快捷指令语音速查表（含 5 种座椅按摩模式 × 3 档力度）。
- **启停升级每次打火自动关、360 响应更干脆 & 怎么升级**：自动启停改为每次熄火再打火都自动关一次（等红灯不误触，[#47](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/47)），低速转向/雷达 360 触发更干脆并交由原厂自退（[#47](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/47) / [#49](https://github.com/a78c7/touareg-cn-carplay-mods/issues/49)）；需要更新 Siri 控车模块或新版电脑工具请下载 **`touareg-cn-carplay-mods-v25.3.zip`** 用 U 盘刷一次（老配置与家庭配对自动保留），只升仪表/越野/统一中控页的老车主直接上传 **`touareg-ota-v25.3.tar`** 手机在线升级即可。

<details>
<summary>底层实现细节与校验和（开发者 / 进阶查证展开）</summary>

> **验证范围说明（实事求是）**：
> - **已实车验通**：纯黑原厂 HUD 全屏越野仪表（30 fps 稳定、0 熔断）、内置常驻「越野仪表」皮肤槽位与方向盘上下键切换皮肤均已在途锐 CR7 实车验证通过；
> - **本地全套仿真与自动化门禁通过（待车友实车反馈）**：`8080`/`6001` 统一入口反代与类 PWA、`dash_overlay` / `dash_overlay_native`、`v23_idle` 补回与平滑迁移、`PttSiriInterceptor` 松手闭环、`ClimateController` 方向盘加热与 35 配件独立 `ClimateAC`、`AutoStartStop` KL15 每点火周期重置、`TurnAssist360` 极简拉起与原厂自退、`sloginfo` 去噪均已通过 7 道全栈自动化门禁（Go `-race`、6 套 C ASan+UBSan、`vw_homekit` 23/23 HAP R2 E2E、Java 1.4 294 项 E2E、`cppcheck` 12 核、QNX ARMv7 ABI 8/8、QNX Shell 46/46 与 16 场景商改沙盒）。

- **纯黑原厂 HUD 全屏越野仪表与方向盘按键统一（`src/cl_render/{v23_offroad.h,v23_gles.c,cluster.c,dash.c}` + `src/clusterd/clusterd.c` + `src/hud-java/vwcn/{ExtraDSI.java,Dash.java,NavZoom.java}` + `docs/reference/CLUSTER_LAYOUT_SPEC.md`）**：
  - `ExtraDSI.java` 接入 `DSICarDrivingCharacteristics` 驾驶模式、空气悬架 5 档高度/目标档/升降态/四角行程、原车侧倾软硬告警阈值及 `DSIGeneralVehicleStates` 昼夜态，经 `Dash.java` 扩展写入 Seqlock SHM 与 `/tmp/dash.state`；
  - `v23_offroad.h` 实现 1:1 纯黑径向暗角原厂 HUD 全屏越野仪表（≥24px 车规大字硬红线）：修正右侧倾读数、琥珀色呼吸空气悬架目标线、动态 EDS/ESP/HDC + `前轮回正`/`左转/右转 X°` 前轮转角徽标、顶部超温实红告警横幅；
  - `v23_gles.c` 永久将 `builtin_offroad`（「越野仪表」）追加至皮肤循环列表并 100 ms 轮询 `/tmp/v23_theme_select`（手动上下键切入不写 `/tmp/v23_offroad_shown`，自动越野或 `8080` 试看预览才写）；`offroad_auto` 默认关闭，切越野/雪地模式自动弹出，双击 `OK` 退出；
  - `NavZoom.java` 统一方向盘唯一默认交互并清理退役标志 `switch_off`/`ud_theme`/`zoom_flip`：CarPlay 仪表在位时上下键（▲/▼）直接切皮肤、双击 `OK` 0 延迟切原车地图（自动越野下退出越野），切回原车地图后上下键自动透传原车缩放。
- **「途锐中控」统一车主入口收敛（`:8080` 反代 `:6001` + 类 PWA，`src/touareg_netd/{touareg_netd.c,web_ui.html,web_ui_data.h}` + `tools/tests/test_netd.c`）**：
  - `touareg_netd.c` 新增本机环回反向代理 `handle_car_proxy()`，严格白名单转发 `/api/car/{caps,snapshot,status,ac,ext,voice,shortcut/ai,shortcut/snapshot}` 至 `127.0.0.1:6001`（非阻塞 `connect()` ≤400 ms + 总超时默认 1200 ms 防拖死主循环；`:6001` 未装/离线优雅返回 `{"ok":false,"installed":false}`，超时返回 `504`；保留二进制快捷指令 `Content-Disposition` 下载；原生 `:6001` 后台完整静默保留兼容既有快捷指令）；
  - **鉴权与行车锁分层**：全部 `/api/car/*` 走 `web.pin`（`X-Pin`）鉴权、POST 写操作强制校验 `X-Requested-With: touareg-webui`；经 8080 鉴权后的车内舒适控车（`/api/car/ac|ext|voice`）放行行车中操作（供副驾/车主正常调节），而全部系统开关、仪表布局、皮肤上传与 OTA 写入继续严格执行车速 > 3 km/h `403` 只读锁；
  - `web_ui.html` 重构为明亮干净浅色默认 + 夜间模式「途锐中控」，顶层收敛为 **「控车」「仪表」「设置」** 3 标签，工程项（宽画布、SSH、备用热点、原始日志、脱敏诊断包、回滚、`safe_mode`）全部收进「设置」底部默认折叠区 **「高级与排障」**；补齐 `apple-mobile-web-app-capable`、`apple-mobile-web-app-title`（「途锐中控」）、内联 128×128 PNG `apple-touch-icon`、视口安全区、可关闭 Safari 添加桌面引导条与 `localStorage` 口令记忆；仪表页预留壁纸选图扩展位；`test_netd.c` 新增完整反代/离线/超时/白名单/行车锁分层回归单测。
- **原车地图透明叠加信息框（`dash_overlay` / `dash_overlay_native`，#48）与无流待机皮肤 `v23_idle` 补回（#32）**：
  - `Rebind.java` 新增 `nativeoverlay<ids>` / `nativeunoverlay` 并持久化 `userNative`（`/tmp/vwcn_user_native`），保证 `applyToggle` 与 `restoreCarPlayOnNavStart` 基于 `userNative` 准确判定；`clusterd.c` 新增 `dash_overlay`（未连 CarPlay 时在原车仪表地图 `33` 透明叠加 52 项左右信息框）与 `dash_overlay_native`（连 CarPlay 双击 OK 切回原车地图时继续叠加信息框，默认关闭，开启自动联动 `dash_overlay`，兼容 `offroad_auto` 并在前端显式告知约 1.5～2 秒切换延迟）；
  - 补齐 `v23_idle` 在 `touareg_netd`（`/api/toggle`、`/api/status`、`/api/diag`）、`web_ui.html`、桌面配置器与 `VW_HUD_3` `install.sh` 的全链路入口；`ota_util.h`、`touareg_netd.c` 与 `install.sh` 在清理退役 `gles60_mode` 前自动将 `v24.x` 的 `v23_mode + gles60_mode` 平滑迁移为 `v23_idle`。
- **Siri / Apple「家庭」控车 3 项实锤修复 + 35 配件升级（Issues #14 / #16，`src/voice-climate/` + `docs/09-Siri与家庭控车.md`）**：
  - **短按方向盘语音键唤 Siri 补发松手信号（#14）**：`PttSiriInterceptor.java` 新增常驻释放线程，在短按调用 `KeyHandler.onLongPressed()` 后异步等待 `isCarplayActive() || wasSiriStart()` 就绪 + 稳定窗后自动补发 `KeyHandler.onLongReleased()`（`ButtonUp`），根治唤起 Siri 后一直倾听需再按一次的卡顿；
  - **方向盘加热关闭修复与相对调档（#14 / #16）**：`ClimateController.java` 关闭方向盘加热时仅置 `heating=false` 并保留有效 `1..3` 档位（不再发送导致部分 ECU 拒收的非法 `heatingStep=0`），补齐 `adjustSteeringWheelHeatRelative()` 与 `SWH CB` 回传日志；`VoiceParser.java` 补齐方向盘加热相对加减档；`vw_homekit.c` 对齐 1~3 档百分比映射区间；
  - **独立 A/C 制冷开关（34 → 35 配件，#14）**：`vw_homekit.c` 与 `car_bridge.c` 新增 `aid=35` `ClimateAC`（「空调制冷」开关，`c#` 自动递增无需删桥重配），`VoiceParser.java` 新增词边界保护兼容无斜杠 `"ac"` / `"a c"`；`VoiceClimateE2ETest` 扩充至 **294 项全绿**；`docs/09-Siri与家庭控车.md` 新增原生 Siri vs `途锐全车AI控车` 速查对照表（含 5 种座椅按摩模式 × 3 档力度）。
- **每点火周期关启停、360 极简拉起交原厂自退、`sloginfo` 去噪与研发门禁升级（D#47 / #49 / #50 / #14）**：
  - `AutoStartStop.java` 反射订阅 `DSIPowerManagement.ATTR_CLAMPSIGNAL`（KL15/KL50），仅在检测到真实熄火再点火（`clamp15: true -> false -> true` 且起动机释放）后重置本周期状态机，等红灯自动启停熄火绝不误触，无该服务时优雅退化为开机单次；
  - `TurnAssist360.java` 缩短转向确认窗（`MIN_SUSTAIN_MS = 200ms`），雷达简化为前进挡低速（`0..12 km/h`）+ 真实发声报警（`ac=1`）+ 前/前侧 8 探头持续 `150ms`（红区 `100ms`）即拉起，拉起后交由原车自退，保留 P/N 挡保护、R 挡/PLA 让权与手关防重弹锁；
  - `touareg_netd.c` 升级 `diag_slog_line_match()` 剔除常规 `[AirPlay]`/`[ScreenStream]`/`[AudioStream]`/`[SI]` 连接与切流状态刷屏并收窄 `"fault"` 词边界（不再误命中 `default`），显著释放诊断尾窗；
  - 新增根目录 `AGENTS.md`（车机门禁 + 车规大字大图硬红线 + 发版规范）与 `tools/check_qnx_sh.py`（46 份 QNX 脚本全量门禁，并入 `pre_release_check.sh` 阶段 5）。
- **本版车机核心产物、可选控车模块与皮肤/快捷指令校验和（全部通过 QNX 6.6 ARMv7 ABI 8/8、QNX Shell 46/46、Java `48.0` Foundation 1.1 4/4、Host ASan+UBSan、HAP 23/23 E2E、Java 294 项 E2E、Go `-race`、`cppcheck` 12 核与 16 场景商改沙盒全量门禁）**：
  - `cl_render`（`1,542,756 B`，**本版重编**：纯黑原厂 HUD 全屏越野仪表 + 内置皮肤槽位 + `v25.3`）：`a33fa71fc5fcc1ff2368945961b6bb91267ace0659d6d37ce34e039d49ea6be1`
  - `clusterd`（`34,560 B`，**本版重编**：`offroad_auto` + `dash_overlay` / `dash_overlay_native` + `v25.3`）：`b8f654c0cc7ed4f60b4ade4676416fd16bdaeef9ffdff4c2b5620b7157b7597f`
  - `touareg_netd`（`227,276 B`，**本版重编**：「途锐中控」统一入口 + `/api/car/*` 反代 + 类 PWA + `dash_overlay_native` / `v23_idle` / `offroad_auto` + `sloginfo` 去噪 + `v25.3`）：`4ec40a3bd5a63ae41f8d7d912e2a01434f65e5ed0431f7fc21f71121fe33a713`
  - `VWClusterNav_v6.jar`（`127,897 B`，97 槽，**本版重编**：越野 DSI 遥测 + 方向盘统一按键 + `nativeoverlay` + KL15 每点火周期关启停 + 转向/雷达 360 原厂自退 + `v25.3`）：`bf0bc50f311cfde35ecbf740fe07beb6a677f3743b69d0be9163e4ebf36c0b90`
  - `VWVoiceClimate.jar`（`173,834 B`，99 槽，**本版同源重编**：Siri 短按补发松手 + 方向盘加热关停与相对调档 + 无斜杠 `ac` 解析）：`64fa953d7768f47ca1f213d341ffc989303a46f4f2338515586d459bbadfa1b3`
  - `vw_homekit`（`194,620 B`，QNX ARMv7 HAP-IP，**本版同源重编**：35 配件独立 `ClimateAC` 制冷开关 + 方向盘加热百分比对齐）：`7932fd46a49cfba3534d235137ba3161583a3f0da7c32676d41c3440b1b1af2a`
  - `cl_probe.so`（`50,984 B`，与 `v25.0` 一致）：`76d440bd26f9f95b07b2ba16882f9ce05eaa36042f2dc83b6baf6a775d047666`
  - `vhpatch` / `vhpatch_carlife`（`63,048 B`，与 `v25.0` 一致）：`e897a991e3a56e90564fe72214032f8e3318c860f4f69c2470d70b4b092a67ea`
  - `carlife_probe.so`（`29,992 B`，与 `v25.0` 一致）：`22db73b8e96017da6fdc9d677c62f1b420ec2302d9adad092f405ffe89038963`
  - `VWPopupFilter.jar`（`6,166 B`，98 槽/让权，与 `v25.0` 一致）：`065c6c6b0f55257ac8bd3bf8c3461479299b6cc33ee89d4e24c61899e3b38db1`
  - `ultra_dual_theme.js`（`17,975 B`，与 `v25.0` 一致）：`1e7ab13268ad2e617ba220c83ad0cdfd0535205d77a59128fa7cd0bc68a70a2f`
  - `vinyl_music_theme.js`（`16,194 B`，与 `v25.0` 一致）：`d142ac0abbf4600200c950af310140cc59482cb73b6cd9172dd112e0717e5d1d`
  - `途锐全车AI控车.shortcut`（`22,404 B`，匿名签名）：`a5966ef6b610a8925c50d0079cf56133fc580e87cd8d34af6e97b2a1ab78b800`
  - `途锐下车查车快照.shortcut`（`23,239 B`，匿名签名）：`91c297d5cd7afcd607e9b20d1f40533cd05a14d389e84450ae71335ff54e9778`
  - 发布压缩包（`touareg-cn-carplay-mods-v25.3.zip`、`touareg-ota-v25.3.tar`）的精确 SHA-256 以 GitHub Release 附带的 **`SHA256SUMS.txt`** 与 OTA 包内官方签名清单 **`manifest.sha256`** 为准。

</details>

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

## 历史版本归档

`v24.3.3` 及更早（`v18` ～ `v24.3.3`）的完整历史更新日志已移至 **[`docs/CHANGELOG_ARCHIVE.md`](CHANGELOG_ARCHIVE.md)**。
