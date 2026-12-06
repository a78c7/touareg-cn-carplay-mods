# 版本说明（发布时自动取对应版本的一节作为 Release 说明）

## v24.3.3-rc2
> **本版为 `v24.3.3` 公测候选第 2 版（Pre-release），直接替代已标警的 `v24.3.3-rc1`；已装车友在 8080「运维」页上传 `touareg-ota-v24.3.3-rc2.tar` 并点「软重启车机」即可无缝升级，并自动清理已退役的 `v23_always_clear` 残留开关。**

- **紧急根治 `test3`/`rc1` 白天高德误触冻屏 P0 Bug（Issue #14，`src/cl_render/v23_white_streak.h` + `src/cl_render/v23_gles.c`）**：
  - **斩断 650ms 超时放行 10 秒死循环**：补齐 `v23_gles.c` 护盾满 20 帧/650ms 超时放行分支遗漏的 `g_v23_probe.last_valid_slot = cur_slot`，彻底杜绝一次触发引发连续 ~15 轮（~10 秒）反复锁死的连锁冻屏；
  - **杜绝白天浅白高德地图误触发**：将 `v23_detect_white_streak_row` 启用条件由 `prev_nbright_pct < 85` 收紧至 `< 35`（仅暗/中性底图生效），纯白阈值由 `> 235` 提至 `>= 246`（排除高德正常暖白底色 `#F5F3EE`），跳过顶/底 8px UI 栏，并在 `v23_gles.c` 增加清晰白天地图切换护栏（`roi_edges >= 120 && roi_active_blks >= 6 && roi_nbright_pct >= 45`）。
- **白闪排查开关迭代与自动清理（`src/touareg_netd/` + `USB/未选模块/VW_HUD_3_CarPlayCluster/Update/install.sh`）**：
  - 实车日志与皮肤源码核实排除「每帧强制清屏（`v23_always_clear`）」，现将其移出 8080 面板并加入 OTA / U 盘自动清理白名单（共 12 项），升级本版自动清除残留；
  - 在 8080「运维」页新增 **`白闪 A/B 排查：10Hz 合成器节拍 (v23_rate10)`**（与原有 **`20fps 刷屏节拍 (v23_fps20)`** 并列，方便一键验证原厂 10Hz 合成器与 20fps 节拍对白闪的对照效果）。
- **完整继承 `v24.3.3-rc1` 全部功能与 6 项 P0 加固**：
  - 含方向盘 `OK` 键极简二态（裁撤独立 `VW_HUD_4_OkMapSwitch`）、「驾驶推荐全套」默认纳入 `8080` 零干扰无线控制台、`clusterd` 全量单调时钟 + SHM `fstat` 校验、`touareg_netd` 先内存验签后落盘 + 单批原子回滚、`MediaBridge` 零 `clearNotification` 句柄复用与 4 秒防抖、专辑封面延迟重试、无损 CarPlay 卸载保留 CarLife 及 `v23` 皮肤 API 冻结删齐。

## v24.3.3-rc1
> **本版为 `v24.3.3` 公测候选版（Pre-release），已装车友后续可直接通过 8080 无线 OTA 无缝升级至 `v24.3.3` 正式版。**  
> **Discussion #19 与 Issue #32 社区尾项全面收口 + 全链路 6 项 P0 底层安全与稳定性加固 + `v23` 皮肤 API 冻结与浏览器参考沙盒反向删齐止血**：本版本集中兑现社区实测反馈并根除第一性原理审计锁定的 6 项高危暗雷——裁撤多余的 `VW_HUD_4_OkMapSwitch` 假模块并将方向盘 `OK` 键重构为极简二态、「驾驶推荐全套」默认纳入 `8080` 零干扰无线控制台并修复 `--verify` 误要求 `wpa.conf` 与空选保存陷阱；全面加固 `clusterd` 单调时钟、`touareg_netd` 首次口令原地落盘、先内存验签后碰 eMMC 且自动清理退役排查开关的原子回滚 OTA 引擎、不误毁 CarLife 的无损 CarPlay 卸载，以及 `MediaBridge` 零 `clearNotification` 温和刷新与专辑封面失败延迟重试；同步冻结 `v23` 皮肤脚本 API 并反向删净 14 处幽灵字段/无效参数。已装 `v22.1+` 与 `8080` 无线控制台的车主直接上传 **`touareg-ota-v24.3.3-rc1.tar`** 并点「软重启车机」即可无缝更新全部核心组件；如需同步获取新版桌面「改装设置」、无损 CarPlay 卸载脚本与新版 `VW_WiFi_Dev` / `VW_HUD_3` 安装脚本，请下载本版 `zip` 包解压至 U 盘使用。

- **Discussion #19 社区体验全面收口（`src/hud-java/vwcn/NavZoom.java` + `tools/configurator/` + `USB/`）**：
  - **裁撤独立 `VW_HUD_4_OkMapSwitch` 模块，方向盘 `OK` 键升级极简二态**：自动探测车机是否装有自定义皮肤，底层沿用 `switch_off` 100% 兼容老车机：
    - **默认智能切换**（未启 `switch_off`）：装有自定义皮肤时 **双击 `OK`（480 ms 判窗）切下一套皮肤、三击 `OK` 切原车地图**（高频切皮肤前置为双击）；未装自定义皮肤或经典通道下 **0 延迟双击 `OK` 秒切原车地图**；
    - **专注切皮肤模式**（配置器或 `8080` 控制台开启 `switch_off`）：禁用 `OK` 切原车，**0 延迟双击 `OK` 切下一套皮肤**。
  - **「驾驶推荐全套」默认包含 `8080` 零干扰无线控制台 + 修复 `--verify` 误报 `wpa.conf` + 禁止空选保存**：桌面 GUI 与 CLI `--preset driver` / `full` 自动包含 `wifi`（免填热点即可保存）；CLI `--verify` 仅强制检查 `web.pin` 不再误要求 `wpa.conf`；GUI 全部模块为「不处理」且无有效写入时禁用「保存到 U 盘」按钮，根治空刷弹绿框陷阱。
- **核心守护、OTA 与安装链路 P0 全面加固（`src/clusterd/` + `src/touareg_netd/` + `USB/未选模块/VW_FullScreenCarPlay/` + `VW_HUD_3_CarPlayCluster/`）**：
  - **`clusterd` 全量切单调时钟 + SHM `fstat` 尺寸校验 + `v23_idle` 熔断闭环（`src/clusterd/clusterd.c`）**：全文件所有超时、冷却、存活与静止流看门狗计时全部切换为 `CLOCK_MONOTONIC`（彻底根治 GPS/NTP 授时跳变触发误杀黑屏）；`shm_open` 挂载前先做 `fstat` 尺寸校验消除冷启动 `SIGBUS`；`v23_idle` 20 秒启动超时强杀同步计入 `v23_fail_cnt` 熔断回退，防止无限重启死循环；
  - **修复 `/tmp/touareg_setup_pin` 在 QNX `/dev/shmem` `rename()` 必败反锁车主（`src/touareg_netd/touareg_netd.c`）**：改用专用 `write_tmp_file_inplace()` 原地写入初始口令文件并记录失败告警；
  - **离线 OTA 引擎全链路 P0 加固与旧排查开关自动清理（`src/touareg_netd/ota_pubkey.h` + `ota_util.h` + `touareg_netd.c` + `VW_HUD_3` `install.sh`）**：上传包改为先落内存 `/tmp` 并完成 Ed25519 多槽公钥验签（新增 2 槽公钥轮换表 `OTA_TRUSTED_PUBKEYS`）与 SHA-256 校验，**全部通过后再挂载 `/mnt/app` 写 eMMC**；每次备份前清空旧 `.ota_backup/` 并原子写入 `backup.manifest`，回滚严格按单批次还原杜绝跨代缝合；任一组件替换失败同事务自动回滚；禁止包内无匹配组件时 `installed == 0` 伪成功及误改 `ota_version`；`ota_version` 改原子写且 `has_ota_backup_files()` 适配 `get_app_root()`；OTA 落盘成功与 `VW_HUD_3` U 盘升级同步自动清理 11 项已退役历史排查开关（`v23_gl_finish`、`v23_map_rgba32`、`v23_force_zerocopy`、`v23_map_roi` 等）防止残留污染，同时完整保留当前 `v23_always_clear`/`v23_fps20` 等现役与用户开关；
  - **修复全屏 CarPlay 卸载误毁并存 CarLife（`USB/未选模块/VW_FullScreenCarPlay/Update/uninstall.sh`）**：取消整文件覆盖原厂 `viewhandler.zip` / `info.txt`，改为调用 `vhpatch revert` 原地无损撤销 CarPlay 补丁并原子清理 `info.txt` 对应键，完整保留同机 `VW_FullScreenCarLife`。
- **Issue #32 专辑封面收口、`MediaBridge` 温和刷新与 `navbox.c` / `default_classic` 精修（`src/cl_render/v23_media.h` + `src/hud-java/vwcn/MediaBridge.java` + `navbox.c` + `v23_sandbox.h`）**：
  - **修复 `MediaBridge` 句柄未复用与重连 3 连发（`MediaBridge.java`）**：复用缓存服务句柄实现真正零 `clearNotification` 的 4-attr 温和刷新（仅异常时才全量重建）；改用单调 tick 计数与 4 秒防抖合并重连刷新；区分 `DeviceInfo` 字段迟到首次补齐与真实换机，防止误清已收到的媒体与封面缓存，并输出脱敏字段变动摘要；
  - **专辑封面源图尺寸诊断与失败延迟重试**：解码日志补充输出源图真实宽高 `sw×sh`、文件字节数、耗时与重试次数；首次解码失败后按单调时钟延迟 `300 ms` 自动重试最多 2 次（共 3 次），彻底解决 iPhone 半写封面瞬间误判成白框占位且绝不死循环；
  - **修复内置默认经典皮肤左导航卡叠画重影 + 支持 `nav_box=2` 常驻待机卡**：`V23_DEFAULT_CLASSIC_JS` 改为左右栏严格互斥绘制导航卡与信息框，并对齐超时报错文案 `>80ms`；`navbox.c` 初始口令弹窗地址同步由过时 `touareg.local:8080` 更新为 **`10.174.189.1:8080`**。
- **`v23` 皮肤 API 冻结、浏览器参考沙盒反向删齐止血与文档/仓库瘦身（`tools/preview/` + `USB/AGENTS.md` + `README*.md` + `tools/test-packs/`）**：
  - **冻结皮肤脚本 API 并反向删净 14 处幽灵字段/无效参数**：明确浏览器预览器为**布局与数据结构参考沙盒**（停止虚假 1:1 像素等价与 60fps 宣传，实话实说写明**车机实车默认稳锁 30fps** 且 `ctx.poly` 填充仅支持凸多边形）；彻底删除文档与沙盒中真机不存在的 `bus.conf.items/r_items/smooth` 及 14 个非列表 `*Raw`（仅保留 `rpmRaw`/`speedRaw`/`realSpeedRaw`），标明 `bus.nav.lanes` 固定返回 `[]`，删净 `ctx.drawShader({alpha})` / `ctx.text({italic, glow, glowColor})` / `ctx.needle({glow})` / `ctx.drawNavCard({alpha})` / `ctx.arc({segments, gapDeg})` / `ctx.segBar({warnSegs, dynamicHeat})` / `ctx.line({cap})` 等静默丢弃参数；
  - **补齐媒体接口与对齐真机细节**：`my_theme.js` 补全全部 `bus.media.*` 与 `ctx.drawCoverBlur`/`drawCover`/`drawMediaText` 说明；修复 `apple_music_demo.js` 封面顶边安全区（`y=176 → y=200`）；对齐模拟器 Shader Uniform 归一化分母（`rpm/7000`, `speed/240`, `power/265`）、`80ms` 硬中断、`y=200` 报错横幅、`uturn` 掉头箭头与三方逐字节同步；
  - **斩断 AI 协作文档漂移与仓库瘦身**：更新 `USB/AGENTS.md` 与中/英/德三语 `README`（修复英/德文档遗留 `touareg.local:8080`、移除 `VW_HUD_4_OkMapSwitch`、对齐 OK 键二态与零干扰推荐全套）；清空主干 `tools/test-packs/` 滞留的 10 个测试 `.zip`（后续测试包统一走 GitHub Pre-release）。
- **发布产物与二进制校验和**：
  - 本版全部发布压缩包（`touareg-cn-carplay-mods-v24.3.3-rc1.zip`、`touareg-ota-v24.3.3-rc1.tar`）的精确 SHA-256 请以 GitHub Release 附带的 **`SHA256SUMS.txt`** 为准；车机端各 QNX ARMv7 二进制与 Java 1.4 (`48.0`) 组件校验和以离线 OTA 包内 Ed25519 官方签名清单 **`manifest.sha256`** 为准（全部通过 ABI、主机 ASan+UBSan、Go `-race` 与 `cppcheck` 全量门禁）。

## v24.3.2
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

## v24.3.1
> **实车日志锁定 3 项关键热修（`v23` 专辑封面/毛玻璃永远黑框 + `v24.3` `touareg_netd` QNX 链接器 ABI 修正 + `VW_WiFi_Dev` 临时热点被原厂 `wpa_supplicant` 拦截/180s 降频与 `P2838` 8080 启动干等 63s，Discussion #19 & Issue #21）+ 全系 CR7 浅色 UI 统一 / 吸顶模拟仪表 / 手机 5 列 2 字防重叠控制台 / 零隐私主页新图**：本补丁版直接合并了社区实车诊断包锁定的底层 Bug 热修与最新交互视觉翻新。已装 `v22.1+` 与 `8080` 无线控制台的车主上传 **`touareg-ota-v24.3.1.tar`** 并点「软重启车机」即可立刻点亮 `v23` 专辑封面毛玻璃底图并启用新版防重叠控制台（`v24.3` 误带 Linux 链接器的 `touareg_netd` 已在本版彻底重建为标准 QNX 6.6 `/usr/lib/ldqnx.so.2`）；如需同步生效「临时开启热点 / SSH」与 `P2838` 快速就绪脚本修复，请下载本版 `zip` 包通过 U 盘覆盖刷入一次 **`VW_WiFi_Dev`**。

- **修复 `v23` 专辑封面与毛玻璃底图永远停在音符占位图（`src/cl_render/v23_gles.c` + `tests/test_v23_theme.c`，Discussion #19）**：
  - **补齐 `allow_cover_decode` 按需解码门控**：此前结构体清零后全代码库漏将 `allow_cover_decode` 置 `1`，导致异步封面解码线程从未被唤醒、全车型封面始终黑框/音符占位。现已在主循环按用户皮肤激活状态自动开启（内置默认经典皮肤仍保持 0 开销），并在 `v23_op_draw_cover_blur()` / `v23_op_draw_cover()` 入口加兜底唤醒；
  - **新增纯数字封面诊断字段与主机单测**：`/tmp/theme_status.json` 更新 `engine_ver: "v24.3.1-music"` 并追加零隐私诊断字段 `media_cover` / `media_dec_ok` / `media_dec_fail`；`tests/test_v23_theme.c` 新增基于 `tools/preview/apple_music_demo.js` 的 3 项音乐原语 ASan + UBSan 单元测试。
- **修复 `v24.3` `touareg_netd` 误带 Linux 动态链接器 ABI 问题 + 精确识别受管 `wpa_supplicant` & 锁定临时热点 `5s` 快扫（`src/touareg_netd/touareg_netd.c`）**：
  - **标准 QNX 6.6 工具链重建 `touareg_netd`**：修复 `v24.3` 二进制误带 `/usr/lib/ld.so.1` 在 QNX 6.6 车机无法启动的问题，重新通过标准交叉编译链产出 `/usr/lib/ldqnx.so.2` + `DT_HASH + GNU_HASH` 标准可执行文件，并 100% 内嵌最新 `web_ui.html`；
  - **精确区分原厂与受管 `wpa_supplicant` 进程**：`refresh_proc_flags()` 升级为 `pidin -F '%n %A'`（512B 行缓冲）精确匹配 `wpa_supplicant` + `wifi_dev/wpa.conf`，避免把开启中控 WLAN 后的原厂空配置进程误报为 `wpa_running=1`；
  - **按需临时热点绝不降频至 `180s`**：主循环判定 30 分钟临时热点模式（`temp_dev_remain > 0`）期间始终锁定 `SCAN_INTERVAL=5s` 快连；仅旧版常驻模式（`auto_bcm2`）在空闲满 45s 后按 CarPlay/车速节流为 `180s / 20s`；两者均为 0 时绝不干预原厂 `wpa_supplicant`。
- **修复 `VW_WiFi_Dev` 临时热点被原厂进程拦截 & 缩短 `P2838` 8080 就绪等待（`USB/未选模块/VW_WiFi_Dev/{Persist,Update}/install.sh`，Discussion #19 & Issue #21）**：
  - **精确接管与安全清理**：`ensure_hostapd_bcm0()` 精确匹配 `ap.config.bcm0`（兼容原车移动热点 `bcm1`）；`start_temp_dev()` 精确检查带 `wifi_dev/wpa.conf` 的受管进程，若发现原厂空配置 `wpa_supplicant` 占着 `bcm2` 先温和释放并清理控制套接字后再拉起受管进程；`stop_temp_dev()` 仅停止带 `wifi_dev/wpa.conf` 的进程并仅在确实停止过受管进程时才清 `bcm2` IP 与恢复 `bcm0`，杜绝误杀原厂进程及无故撞断 `bcm0` 4 秒；
  - **无 `startupFinishedFlag` 车型提前就绪**：针对部分 `P2838` 固件开机不写 `/tmp/startupFinishedFlag` 导致零干扰模式干等 63s 才启 `8080` 的问题，开机满 15s 且 `bcm0` 已获 `10.x` 地址即提前结束等待并拉起 `touareg_netd`；`ota_version` 同步更新为 `v24.3.1`。
- **全系 CR7 科技蓝明亮浅色 UI 统一、吸顶模拟仪表、手机 5 列 2 字防重叠与零隐私主页新图**：
  - **桌面「改装设置」顶部 12 寸模拟仪表盘默认吸顶 + 滚动自动紧凑收窄**，编辑 51 项仪表数据时无需来回翻页即可实时对照；浏览器 1:1 模拟器（`tools/preview/index.html` & `web/v23_preview.html`）同步统一为 CR7 科技蓝浅色风格（默认日间地图、隐藏工程标尺与折叠高级调试）；
  - **手机 `8080` 无线控制台窄屏排版根治**：顶栏标签改为 5 列等宽 2 字标签（`仪表 | 大屏 | 运维 | 日志 | 网络`），卡片标题增加 `flex-wrap: wrap`，彻底消除窄屏手机标签折行重叠；
  - **全套主页与文档配图 100% 模拟零隐私零元数据翻新**：新增 `docs/img/carplay_preview.png`（真实 CR7 无边框 W-HUD + 原厂黑边对比 + 15 寸满屏 CarPlay 3D 城市场景），同步重制 `cluster.png`、`carlife_preview.png`、`configurator.png`、`wireless_console.png`，并将 CarLife 预览收拢至首页一键展开折叠区。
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
  - 精简 `README.md` / `README.en.md` / `README.de.md` 并同步 `v24.2+` CarPlay 零干扰直连说明；将 `v23.6` 及更早历史更新日志归档至 [`docs/CHANGELOG_ARCHIVE.md`](docs/CHANGELOG_ARCHIVE.md)。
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
  - 新增独立仓库工具箱 [`tools/shop-recovery/`](tools/shop-recovery/README.md)（`VW_ShopAudit` 深度只读审计 / `VW_ShopTakeover` 零损定点接管 / `VW_ShopRollback` 一键无损还原，附 8 场景自动化沙盒测试）。
- **车机 QNX 6.6 ARMv7 二进制 & Java 1.4 校验和（全部通过 `DT_HASH+GNU_HASH`、ABI 与 Java `48.0` 校验）**：
  - `cl_render`（`1,473,128 B`）：`bea8be3c763f0151c8b25cff34e96244f511f4b1cb9c2e6892fd58db93becfce`
  - `clusterd`（`28,396 B`）：`33711d6b1bdfde791b13c06fd56e2aa84897185082ab343c97d89c16554b1467`
  - `cl_probe.so`（`56,752 B`）：`6644a2e62e8534ba2648ea3116453a99431d88003e18ff97903f5b72ce4fdb99`
  - `VWClusterNav_v6.jar`（`76,097 B`，与 `v23.6` 一致）：`7d650a2db10d36fde4a8e631eadc4ab355d598e10fe13b68f9e0fb411761a359`
  - `touareg_netd`（`141,168 B`，与 `v23.6` 一致）：`5e881269083c59f0fb8a1abaf40e8af1a99fd933bd28fee389bb9d4353094f05`
  - `VWPopupFilter.jar`（`4,536 B`，与 `v23.6` 一致）：`fe192806e4465c1d83318ca314a19d8ab3526673b3987417e295f5254c5c5b81`

## 历史版本归档

`v23.6` 及更早（`v18` ～ `v23.6`）的完整历史更新日志已移至 **[`docs/CHANGELOG_ARCHIVE.md`](docs/CHANGELOG_ARCHIVE.md)**。
