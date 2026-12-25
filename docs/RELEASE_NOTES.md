# 版本说明（发布时自动取对应版本的一节作为 Release 说明）

## v25.4.4

### 车主速览

- **原厂仪表「音频」页支持显示 CarPlay 歌曲，左右框新增四轮胎压图**：连接 CarPlay 放歌时，原厂 12 寸仪表「音频」页可同步显示歌名、歌手、专辑与专辑封面，切回原车广播或其他音源后自动让权恢复原厂显示（手机控制台「设置 → 高级与排障」提供免重启关闭开关）；仪表左/右信息框只选四轮胎压时自动切为俯视车轮廓四轮胎压图（感谢车友 `@Ekosedon` 贡献）；同时改进冷启动待机皮肤容易被原车地图顶掉、手机上传皮肤误报成功及窄屏温度框溢出问题。
- **语音控车与苹果「家庭」更懂日常说法，手机端支持一键重置家庭配对**：在手机控制台「设置 → 高级与排障」新增「重置苹果家庭配对」按钮，删除配件或换机后免电脑 SSH 即可停稳一键清空重配；调整「家庭」中座椅加热/通风与空调风量的调节步长并增加矛盾指令防误关保护；同时修好问句误触发、悬架/驾驶模式听串和后排座椅提醒，阻止陌生网页借机控车。
- **无线 SSH、转向 360 与首次刷机更稳、诊断日志隐私保护更严**：修复无线调试偶发密钥被拒或后台服务未起的问题（兼容 Windows OneDrive 桌面路径与带 UTF-8 文件头的公钥），修复转弯 360 退回时偶发多弹一次画面的隐患；首次刷机前先校验剩余空间并保护原车开机程序，重刷 U 盘默认保留已调好的信息框布局，保存自定义皮肤前先自动体检；一键诊断包进一步收紧隐私脱敏（移除播放软件名与歌名长度并覆盖更多握手载荷与设备标识）。
- **实车验证与已知问题**：基础模块升级与无线 CarPlay 仪表、控车及 8080 控制台已在实车和 Apple Silicon Mac 完成验证；本版新增的原厂仪表「音频」页 CarPlay 曲目与封面适配、四轮胎压图、手机一键重置「家庭」配对、「家庭」档位步长与防误关保护，以及无线 SSH / 转向 360 修复已完成离线全栈单测与字节码门禁，欢迎车友升级实测反馈（原厂音频页若遇兼容异常可在 8080「高级与排障」一键关闭，无需回滚）。偶发 0.1 秒整屏瞬闪仍在独立排查中，本版未改仪表渲染底层。
- **怎么升级**：已装新版控制台的车友，在手机「设置 → 软件更新」直接在线升级并停车重启；首次安装或更新电脑「改装设置」工具与刷机保护底座请下载**完整包**。

<details>
<summary>选包、完整改动明细与门禁验证说明</summary>

### 下载和安装

请用本页附件或[备用镜像](https://cnb.cool/a78c7/touareg-cn-carplay-mods/-/releases)，核对同版本 `SHA256SUMS.txt` 中的摘要。不要选 GitHub 的 Source code。操作前备份原版本和配置，停稳挂 P 挡并保持供电稳定。

- **完整包** `touareg-cn-carplay-mods-v25.4.4.zip` 用于首次安装，或更新皮肤模板、安装脚本、刷机保护底座和电脑工具。全部解压到空白 FAT32 U 盘根目录，在电脑上运行「改装设置」保存并自检通过后再插车。
- **兼容包** `touareg-ota-v25.4.4.tar` 含六项，只更新已装的仪表、导航、控制台及弹窗相关程序。
- **扩展包** `touareg-ota-plus-v25.4.4.tar` 含八项，供新版控制台且已完整安装 Siri、家庭控车的车辆使用。

### 本版修复与增强明细

- **原厂 12 寸仪表「音频」页 CarPlay 曲目与解耦式专辑封面适配（`src/hud-java/vwcn/{AudioBapBridge.java,MediaBridge.java,Activator.java,ServiceWorker.java}` + `HudReliabilityTest.java`）**：
  - 新增纯 Java 1.4 零独立线程 `AudioBapBridge`：以 ASL Datapool 声源（`1470 == 6` 且 `2910062 == 2`）为硬门禁，在 BAP `AudioSD`（LSG 49）委托层拦截 `CurrentStationInfo`（FctID 21）与 `PlayPosition`（FctID 52），原地填充 CarPlay 歌名/歌手/专辑与播放进度，并在 `MediaBridge` 增加零分配快照读取与 `trackSeq` 跟踪；
  - 专辑封面链路解耦并通过 `ServiceWorker` 执行文件校验与 3 次异常熔断，支持 8080「设置 → 高级与排障」一键开关（`audio_bap_off`，2 秒内同步关闭曲目与封面层免重启）以及 `/tmp/vwcn_audio_bap_off`、`/tmp/vwcn_coverart_mode` 热切换；切回非 CarPlay 声源或停止播放时自动发送 `NOPICTURE` 并让权恢复原厂委托；修复 `resolveDsiMethodName` 与跨线程状态可见性竞态。
- **HomeKit 座椅加热/通风与空调风量步长改造及矛盾指令防误关保护（`src/voice-climate/vw_homekit/vw_homekit.c` + `test_hap_e2e.py`）**：
  - 将座椅加热/通风、方向盘加热与空调风量 `RotationSpeed` 的 `minStep` 改为标准步长 `1`，`pct_to_seat3_level()` 兼容 Siri 直发 `1/2/3` 档位映射；
  - 对座椅/方向盘加热、空调风量与氛围灯新增同包矛盾指令保护（`On=true` 且 `RotationSpeed=0` / `Brightness=0` 时保持开启或默认档位，不误关设备）；
  - 持久化状态文件升级至 `v4`（`SCHEMA_CONFIG_MIN=8` / `HAP_SCHEMA_REV=8`），支持 `v1/v2/v3 -> v4` 无损迁移并自动递增 `c#`，已有配对无需删除重配即可刷新配件属性。
- **冷启动待机皮肤 60 秒独立空列表守卫与并发修复（`#32`/`#56`，`src/hud-java/vwcn/Rebind.java` + `HudReliabilityTest.java`）**：
  - 新增独立 `idleBootEmptyGuardUntilMono` 60 秒守卫与 `completeIdleOemProbe()`，并在发送 `idle58,33` 及 800 ms 等待窗之前提前布防，同时以 `RESTORE_LOCK` 串行化恢复路径，避免 `44～47 s` 晚到空列表 `[]` 或冷启窗口竞态顶回原车地图，且保留手动双击 `OK` 或切换原车页的即时让权。
- **8080 一键重置 Apple「家庭」配对与 `vw_homekit` 优雅退出防重存（`src/touareg_netd/` + `src/voice-climate/vw_homekit/vw_homekit.c` + `docs/09-Siri与家庭控车.md`）**：
  - 在 8080 控制台「设置 → 高级与排障 · 恢复与重启」新增「重置苹果家庭配对」按钮（Tier-2 驻车维护接口 `POST /api/action` `act=reset_homekit`，需 `X-Pin` + `X-Requested-With` + `confirm=1` + 驻车/安全模式门禁，未装模块且无状态文件时隐藏按钮并返回 404）；
  - `vw_homekit.c` 在 `state_save()` 与启动同步/主循环补齐 `!g_stop` 守卫，收到 `SIGTERM` 退出时不覆写刚删的 `state.dat`，随后由守护线程自动拉起重建全新未配对身份。
- **仪表左右信息框四轮胎压示意图（合入社区 PR #64，感谢 `@Ekosedon`，`src/cl_render/dash.c` + `src/touareg_netd/` + `tools/configurator/` + `tools/preview/` + `docs/04-仪表信息框.md`）**：
  - 当左/右信息框只选 `tpfl,tpfr,tprl,tprr` 四项且框体尺寸不小于 `260 × 272` 时，自动切为俯视车轮廓 + 四轮压值 + 异常告警高亮示意图；框体不足或开启导航卡片让位时自动退回列表模式；手机 8080 端、桌面「改装设置」与在线预览器同步新增「四轮胎压图」预设并保留手改框体尺寸。
- **诊断包隐私脱敏进一步收口、转向 360 退出态防误触与无线 SSH 修复（`#49`/`#70`/`CNB#2`/`CNB#4`，`src/touareg_netd/` + `src/hud-java/vwcn/TurnAssist360.java` + `USB/未选模块/VW_WiFi_Dev/` + `tools/configurator/wifi.go`）**：
  - `touareg_netd.c` 中 `append_media_state_summary()` 移除 `app=` 与 `title_len=`，改为布尔 `title_set=`；`SYS_LOG_ALLOW` 将 `wifi_dev_persist.log` 与 `touareg_netd.log` 提至最前防止大诊断包截断；
  - `ota_util.h` 补齐通用 `in_payload`/`out_payload` 及 `0x1d01`/`0xaa01`/`0xaa03`/`0x4e09`/`0x4e0b`/`0x4e0e` 十六进制载荷脱敏、`streamConnectionID`/`sessionCorrelationUUID`/`sessionUUID`/`screenUUID`、`clusterd.log` `auto va N (app=...)`、`$BDGGA`/`$GBGGA`/`$GPRMC`/`$GNRMC` NMEA 帧、`odo=`/`odometer` 与长值 `session=`/`pairing=` 脱敏（保留 `session=1`/`pairings=1` 等计数字段）；
  - `TurnAssist360.java` 在进入原厂视频后清除 `radarUpgradedFromOps` 并增加 `!seenParkingActiveAfterOpen` 守卫，避免 360 退回瞬间误触发无雷达兜底；
  - `VW_WiFi_Dev` `Update`/`Persist` 脚本剥离公钥 UTF-8 BOM 并校验 SSH 公钥前缀、统一 `/usr/sbin/sshd` 与 `/mnt/app/armle/usr/sbin/sshd` 路径、对经校验的非符号链接 `authorized_keys` 显式加 `-o StrictModes=no` 并校验 `sshd` 启动退出码、追加目录权限诊断日志；`tools/configurator/wifi.go` 在 Windows 优先检测 OneDrive 桌面并改为 `.tmp` 原子写盘；
  - 修正文档中仪表设置项文案（原车选单「空」）、`D#35` 引注及 `docs/09` 一键重置说明。
- **诊断包隐私脱敏加固、外部导航修复与 8080 皮肤加载校验（`#49`/`D#61`，`src/touareg_netd/` + `src/cl_render/v23_gles.c`）**：
  - `diag_sanitize_line()` 补齐 `sloginfo` 手机名与含空格/括号的 Bonjour `*.local.` 主机名、`vw_homekit` 配对 UUID 与 mDNS `sh=`、IPv6 `fe80::`、内联 JSON `macAddress`/`btMacAddress`/`deviceID`、连字符及 12 位无冒号 MAC、小写 17 位 VIN、`Cookie`/`Set-Cookie`、NMEA GPS 行以及 `cl_wired` 握手十六进制载荷脱敏（保留 `touareg.local` 与 `dash.state` `sh=` 不误伤，空路名不再误打 `[REDACTED]`）；
  - 修复 `bcm2_ctrl_tick()` 在关闭临时热点时误清外部导航 `g_ext_nav_active` 的遗留问题；补齐 `ota_util.h` `EINTR` 重试与体积上限校验、`POST /api/carlife` 原子写盘；
  - 仪表皮肤上传改为首帧渲染完成后再推进 `load_id` 公布状态，服务端增加 `/tmp/theme_status.json` 读撕裂重试与 `s_theme_live_seq` 重启去重，前端严格比对 `source` 通道且不再把 `before === null` 误判为成功；修复 320～390 px 窄屏 `.t-box` 溢出；「重设网页口令」更名「重新输入口令」；
  - 偶发 0.1 秒瞬闪（`#14`）不进本版生产渲染路径，已剔除未证实的试验开关与高频轮询钩子。
- **家庭与语音控车安全与语义加固（`src/voice-climate/`）**：
  - `VoiceParser.java` 修正过去式问句（「你关了空调吗」）、裸词/非悬架高度（「标准高度」「大灯高度降低」）、`MODE_NOUNS` 误把悬架切换改写为驾驶模式、Siri 句末标点与多子句、「因为」误触档位方向及缺失连接词；支持恢复标准高度时同步退出装载模式；
  - `VoiceHttpServer.java` 校验 `Host`/`Origin`/`Referer`，并将 `/probe_all_vo` 纳入浏览器 GET 防护；`bcm1`（`10.173.189.*`，含 IPv6 映射地址）按外部网络拒绝；
  - `vw_homekit` 删除或降级最后一个管理员时清空残留配对、重置 mDNS 状态并断开旧会话，启动时无管理员自动清理，补齐连接关闭守卫与敏感内存清零；
  - `VW_VoiceClimate` 装卸脚本支持断电残留 `.vc-prev`/`.vc-new` 自动恢复。
- **首次刷机保护、布局保留与桌面「改装设置」皮肤体检（`USB/` + `tools/configurator/` + `tools/preview/`）**：
  - 新增 `USB/Mods/zz_BootGuard/Update/install.sh`：底座替换开机程序前先双份试写校验，并拦截 0 字节 `servicemgrmibhigh.sh`，防止空间耗尽导致原车开机程序损坏；
  - `VW_HUD_3_CarPlayCluster` 重刷默认保留车上原有 `dash.conf` 布局（`dash_keep.conf`），卸载同步清理 `safe_mode` 与临时标记；
  - `tools/configurator/skincheck` 使用 `wazero` 解释器引擎运行车机同源 QuickJS 沙盒（避免未签名桌面二进制申请 RWX/`MAP_JIT` 内存页），修复 `bus.cond.*` 掩码、专辑封面可见性判断、`BAD_TEXT` 对品牌词 `Infinity` 的误拦与输出缓冲钳位，并将仅在部分场景空白的 CarPlay 专属/纯音乐皮肤降级为软警告；同步补全 `skincheck/` 的 CC BY-NC-SA 4.0 许可豁免及 `wasi-libc`/LLVM `compiler-rt` 第三方声明；
  - 皮肤预览器默认停车状态（`0 km/h · P`），修正 `VW_WiFi_Dev` `authorized_keys` 校验及多处文档/文案细节。
- **有线直连调试与门禁加固（`tools/wired_update.sh` + `tools/check_qnx_sh.py` + `tools/tests/`）**：
  - `tools/wired_update.sh` 补齐写入失败自动清理并挂回只读、真实墙钟超时、SSH 端口转发就绪探测、`/mnt/app` 与 `/mnt/ota` 双分区空间门禁、`iopkt_base_cores` 刷新与陈旧 `safe_mode` 清理、部分回滚全模块校验、`carsh` 显式 QNX `PATH` 及 macOS `axbridge` 自动检测；
  - `tools/check_qnx_sh.py` 默认纳入 `tools/wired_update.sh` 并识别 `"$SSH"` 与 `car`/`carsh` 远端命令段；`test_boot_guard.py` 与 `test_wired_update.py` 兼容 macOS 与 Linux；恢复完整 `AGENTS.md`。

</details>

## v25.4.3

### 车主速览

- **根治车不熄火下车再上车，无线 CarPlay 反复卡「未解锁」连不上**：开着车机自带移动热点时，原厂程序容易误认热点网卡并直接放弃连接；现已在底层过滤原车热点干扰，不关热点、不影响手机控制台与乘客上网也能顺畅重连。
- **修好停车怠速 8080 偶发「车速未知 · 设置只读」反复锁死（`#44`/`#53`）**：修正原车 P 挡静止时高频车速静默超过 2 秒以及 GPS 授时跳变误判失速的问题，挂 P 挡停稳后不再来回闪「车速未知」，一挂出 P 挡立刻恢复 2 秒严格行车锁。
- **修好冷启无流待机皮肤不显屏（含连发空列表场景），补齐黑胶/双主题歌词副行（`#32`/`#56`）**：车机刚通电原车地图还没就绪时，待机皮肤会在 60 秒冷启窗口内扛住原厂连续空屏抖动并在地图上线后自动补顶（仍保留手动切原车让权）；Ultra 双主题与黑胶皮肤在滚动歌词时，副行自动切为「歌名 — 歌手」并兼容时长小抖动。
- **新增有线 CarLife 零二次硬解仪表投屏（实车验证通过，默认关闭）**：基于 Tegra K1 硬件 VIC 直贴仪表 58 号窗，帧率稳守最跟手的 **20 fps**、默认**居中黄金框（`300,154 · 1320×485`）**零裁切对齐原厂两侧仪表；手机 8080 设置页直接提供开关与 6 档尺寸热切（依赖 `VWClusterNav_v6.jar`，投屏活跃时自动退让透明信息框/待机皮肤，断连后自动恢复）。
- **手机控制台新增多项实用功能**：控车页新增极简**「我保养了」保养倒计时卡片**（直接复用原车「累计」数据算出 200 小时 & 10,000 km 倒计时，无后台计时、车机零存盘，支持驻车一键清零原车「累计」），并补齐**主/副驾座椅按摩 5 种模式 × 3 档力度**快捷按钮（无按摩车型自动隐藏）；设置页直接开放「方向盘上下键改缩放 CarPlay 地图」与「手动切皮肤跳过越野仪表」在线开关，免再插电脑 U 盘；同步开放免 SSH 外部导航推送接口（原车与 CarPlay 导航保持最高优先让权）。
- **实车验证与已知问题**：P 挡怠速与通电未打火 8080 车速锁定、有线 CarLife 仪表投屏核心链路、冷启恢复 `[58,33]` 与无按摩硬件识别已实车验证；无线 CarPlay 热点防误报（带手机走远重连）、8080「我保养了」点击清零、新开关交互及歌词副行待车友实测反馈。**已知问题**：偶发整屏 0.1 秒瞬闪仍在定位共用显示合成底座，本版未改渲染底层。
- **怎么升级**：已装新版控制台的车友，在手机「设置 → 软件更新」直接在线升级并停车重启；旧版控制台请先手动上传**兼容包**（重启后再用**扩展包**补齐控车）；首次安装或更新电脑工具与 CarLife 下载**完整包**。

<details>
<summary>选包、全量修复与功能明细、门禁验证说明</summary>

### 下载和安装

请用本页附件或[备用镜像](https://cnb.cool/a78c7/touareg-cn-carplay-mods/-/releases)，核对同版本 `SHA256SUMS.txt` 中的摘要。不要选 GitHub 的 Source code。操作前备份原版本和配置，停稳挂 P 挡并保持供电稳定。

- **完整包** `touareg-cn-carplay-mods-v25.4.3.zip` 用于首次安装，或更新皮肤模板、安装脚本和电脑工具。全部解压到空白 FAT32 U 盘根目录，在电脑上运行「改装设置」保存并自检通过后再插车。
- **兼容包** `touareg-ota-v25.4.3.tar` 含六项，只更新已装的仪表、导航、控制台及弹窗相关程序。
- **扩展包** `touareg-ota-plus-v25.4.3.tar` 含八项，供新版控制台且已完整安装 Siri、家庭控车的车辆使用。

### 本版修复与增强明细

- **无线 CarPlay `bcm1` 竞态假报「未解锁」根治（`src/cluster-probe/cl_bonjour_filter.h` + `cl_probe.c`）**：
  - 在 `cl_probe.so` 中拦截 `DNSServiceBrowse` / `DNSServiceRefDeallocate`（仅针对 `_carplay-ctrl` 控制服务浏览），在回调包装层屏蔽原车移动热点 `bcm1`（`10.173.189.1`）的正常事件，放行无线 CarPlay `bcm0`、有线 CarPlay `carplay*`/`ncm*` 与错误恢复事件（`errorCode != 0`）；
  - 彻底阻断 `libairplay` `BonjourDevice_MergeInfo` 将 `bcm1` 覆盖至 `services[0]` 导致原厂 `dio_manager` 校验 `ifname == "bcm0"` 失败弃连并误报 `FAILED_DEVICE_LOCKED`；保留 `safe_mode` 旁路与 `/mnt/app/eso/bin/apps/cluster/bcm1_filter_off` 应急开关，日志不记录设备名，零影响 8080 控制台、HomeKit 或原车移动热点本身。
- **停车怠速 8080 偶发「车速未知 · 设置只读」反复锁死修复（`#44`/`#53`，`src/hud-java/vwcn/Dash.java` + `src/touareg_netd/touareg_netd.c`）**：
  - 移除 `Dash.freshSpeed()` 中违背 `MonoTick` 原则的墙钟（`System.currentTimeMillis()`）硬否决，杜绝 GPS/NTP 跳变或回拨误杀车速；
  - 实行分层有效期：`TurnAssist360`（`currentSpeed()`）与所有非 P 挡/行车态维持严格 2s 过期；仅在已确认挂 P 挡（`gm=1`）且表显/真速/四轮速全为 0 且订阅正常时允许遥测保持 `0.0`，一旦切出 P 挡、轮速起动或 `valid!=1` 立即切回严格锁定（并由 SHM 5s 单调时钟兜底）；新增 60s 限频掉速原因诊断日志（`reason=ttl|valid|state`）；
  - `touareg_netd` 主循环在无 SHM 文件回退态新增 2s 轻量帧号锚定，消除冷启墙钟跳变时 10s 状态轮询与 5s `obs_fresh` 窗口错配。
- **冷启无流待机皮肤 `v23_idle` 竞态修复与皮肤歌词状态机（`#32`/`#56`，`src/hud-java/vwcn/Rebind.java` + `tools/{preview,configurator/web}/{ultra_dual_theme,vinyl_music_theme}.js`）**：
  - `Rebind.java` 冷启补发窗口放宽至 60s，针对 `#56` 冷启 0.7s 内原厂连发多次空列表 `[]` 的场景保留有界重试额度（最多 5 次）不误写 `userNative=true`，原厂 `[33]` 首次就绪仍为单次补发，收到完整 `[58,33]` 确认或切非 `[33]` 原车页即刻解除；`vis1`/`st` 异常日志自动展开 `InvocationTargetException` 根因；
  - `ultra_dual_theme.js` 与 `vinyl_music_theme.js` 补齐切歌首帧歌名记忆、`±3s` 时长抖动容错及滚动歌词后副行自动切「歌名 — 歌手」状态机。
- **有线 CarLife 零二次硬解仪表投屏与 `clusterd` 窗口 58 互锁（`src/carlife/carlife_probe.c` + `src/clusterd/clusterd.c` + `src/touareg_netd/`）**：
  - 合并经实车验证的零二次硬解（Zero-Double-Decode）硬件 VIC `screen_blit` 仪表同屏能力，同时完整保留 `49b26d4` / `fd8d3f2` 全部 CarLife 修复（`keep_view` 兼容与未知转向码 `255` 区分）；
  - 默认关闭；开启后默认尺寸采用实车定案 `center`（`300,154, 1320×485` 整屏零裁切对齐原厂侧翼），帧率稳守 20 fps；新增持久化开关 `mirror_on` 与持久化尺寸 `mirror_crop`；
  - `clusterd.c` 中 `want_v23_idle` 与 `want_dash_overlay` 监测 `/tmp/carlife_mirror_active`，CarLife 投仪表活跃时自动退让 58 号窗且不发 `unhold` 抢屏，断连后自动恢复原有透明信息框/待机皮肤；
  - `8080` 设置页新增有线 CarLife 仪表投屏开关与 6 档尺寸热切（`POST /api/carlife` + `POST /api/toggle` `carlife_mirror`），注明依赖 `VWClusterNav_v6.jar` 且投屏时两侧使用原厂仪表信息、不可叠加自定义透明信息框。
- **8080 控车与在线开关升级 + 免 SSH 外部导航推送（`src/touareg_netd/` + `src/hud-java/vwcn/{Bridge.java,SiriShort.java}` + `tools/configurator/web/index.html`）**：
  - 控车页新增**「我保养了」保养倒计时与一键清零原车累计（BC2）**：零常驻后台线程、零车机持久存盘，直接复用原车「累计」遥测（`ld`/`lt`/`ls`/`cl`）经 `/api/status` 现场计算 200 小时 & 10,000 km 倒计时（自定义周期仅存手机浏览器 `localStorage`，临近变黄、超限变红）；驻车二次确认后经 `POST /api/action`（`act=reset_bc2`，受 `X-Pin` + `X-Requested-With` + 驻车锁保护）通知 `Dash.java` 反射读取 `DSICarKombi.BCMENUE_TWO` 常量调用 `resetBCMenue(int)`，兼容仅装仪表模块与双装车友；
  - 控车页补充主/副驾座椅按摩 5 模式（波浪/敲击/舒展/腰部/肩部）× 3 档力度快捷按钮，无按摩车型自动隐藏；
  - 设置页同步开放 `keys_zoom`（方向盘上下键改缩放 CarPlay 地图，D 挡低速弹出 360 期间照常缩放、挂 R 挡仍屏蔽）与 `hide_offroad`（手动切皮肤跳过越野仪表）在线开关并同步输出至 `/api/status` 与脱敏诊断包；
  - 开放 `POST /api/nav/push` 免 SSH 外部导航注入接口（复用 `X-Pin` + `X-Requested-With`、豁免行车锁、严格 JSON 白名单、原生 CarPlay/CarLife 与原车自带导航 409/读侧自动让权、15s 看门狗超时清屏、`SiriShort` 跳过 `@ext_nav` 防误判）；
  - 清理 `tools/configurator/web/index.html` 进阶折叠区残留的旧「三击 OK」文案。

### 实车验证、待反馈项与已知问题

- **已实车验证**：通电未打火（KL15=1）与 P 挡着车怠速 `8080` 车速稳为 `0.0` 且零 `speed dropped`；有线 CarLife 零二次硬解投仪表核心链路（20 fps、`center 300,154 · 1320×485`、释放回退）；冷启 `rebind` 恢复 `[58,33]`；无按摩硬件识别（`hasDrvMassage=false, hasPsgMassage=false`）。
- **待车友反馈**：开着原车热点带手机走远再回来重连（验证 `bonjour: filtered bcm1` 日志）；挂出 D 挡行车锁/回 P 挡解锁；`8080`「我保养了」点击清零原车累计（BC2）、按摩区隐藏、CarLife 开关热切与 `dash_overlay` 自动退让恢复、`keys_zoom`/`hide_offroad` 开关手感、`v23_idle` 冷启与歌词副行显示。
- **已知问题**：偶发整屏 0.1 秒瞬闪仍在定位共用显示合成底座（`58` 号窗），本版未改渲染底层。

### 自动化门禁验证

- 本地与交叉构建全量通过：Go `-race`、6 套 C ASan+UBSan（含新增 Bonjour `bcm1` 过滤、Ultra/Vinyl 歌词副行、`POST /api/nav/push` 与 `keys_zoom`/`hide_offroad` 回归测试）、`vw_homekit` 26/26 HAP R2 E2E、HUD 401 项单测、`cppcheck` 12 核、Node 控车/OTA 单测、QNX ARMv7 ABI、QNX Shell 与 J9 1.4 字节码门禁。

</details>

## v25.4.2

### 车主速览

- **彻底修好海拔显示、上下坡方向与罗盘东西方向（实车验证通过）**：对照原厂固件修正了俯仰角上下坡反转、罗盘东西镜像与海拔读取卡死，实车已稳定显示真实海拔、正确坡度与准确朝向。
- **全面修复仪表与越野体验**：统一方向盘转向进度条左右方向（实车确认），修复切到原车地图后越野弹不出、无流独立越野抢键、重连自动跳皮肤、待机圆环越顶遮挡与限滑/刹车高温误报，提升多处提示字号。
- **全面修复 Siri 语音、苹果「家庭」并升级查车顺手度**：新增 3 字「查车况」快捷指令（按方向盘语音键喊「查车况」一步播报胎压、保养、机油液位和门窗后备箱，免二次对话），原「途锐全车AI控车」改短为「途锐控车」（老快捷指令仍兼容）；手机控制台「控车」页补齐**机油液位**与**保养里程/天数**状态卡片，打开一眼看全车况；同步修好开机校时后查保养总答未知、喊「切换 ECO 模式」误开节能空调、语音切仪表地图第二次失灵、慢设备拖死「家庭」响应及在线更新检查弹窗。
- **实车验证与已知问题**：P 挡怠速与通电未打火 8080 车速锁定、有线 CarLife 仪表投屏核心链路、冷启恢复 `[58,33]` 与无按摩硬件识别已实车验证；无线 CarPlay 热点防误报（带手机走远重连）、8080「我保养了」点击清零、新开关交互及歌词副行待车友实测反馈。**已知问题**：偶发整屏 0.1 秒瞬闪仍在定位共用显示合成底座，本版未改渲染底层。
- **怎么升级**：已装新版控制台的车友，在手机「设置 → 软件更新」直接在线升级并停车重启；旧版控制台请先手动上传**兼容包**（重启后再用**扩展包**补齐控车）；首次安装或更新电脑工具与 CarLife 下载**完整包**。

<details>
<summary>选包、全量实锤修复明细、实车验证与恢复说明</summary>

### 下载和安装

请用本页附件或[备用镜像](https://cnb.cool/a78c7/touareg-cn-carplay-mods/-/releases)，核对同版本 `SHA256SUMS.txt` 中的摘要。不要选 GitHub 的 Source code。操作前备份原版本和配置，停稳挂 P 挡并保持供电稳定。

- **完整包** `touareg-cn-carplay-mods-v25.4.2.zip` 用于首次安装，或更新 CarLife、安装脚本和电脑工具。全部解压到空白 FAT32 U 盘根目录，在电脑上运行「改装设置」保存并自检通过后再插车。
- **兼容包** `touareg-ota-v25.4.2.tar` 含六项，只更新已装的仪表、导航、控制台及弹窗相关程序。旧控制台在「设置 → 无线升级 (OTA)」或「运维」手动上传签名包。
- **扩展包** `touareg-ota-plus-v25.4.2.tar` 含八项，供新版控制台且已完整安装 Siri、家庭控车的车辆使用。不会加装未选功能或覆盖配对与配置。

### 本版核心修复清单（对照原厂固件全栈体检 + 实车验收）

- **原厂传感器协议与方向全面校准（`src/hud-java/vwcn/{ExtraDSI.java,Dash.java,OriginalGps.java,Gga.java,Altitude.java}` + `src/cluster-probe/wired/altitude.h`）**：
  - **俯仰角上下坡翻正**：对照原厂 `OffroadDisplayPitchAngleController` 字节码，在 `ExtraDSI.java` 入口对 `TADCurrentPitchAngle` 统一取反，根治经典框、越野页、自定义皮肤、8080 与行车日志全链路上下坡颠倒；
  - **罗盘航向角东西修正**：对照原厂 `FixFormatBaseImpl.cnv2Orientation`，将 `PosPosition.directionAngle`（正北相对车头偏角）统一换算为标准顺时针真航向 `(360 - norm) % 360`；
  - **海拔全链路救活**：`OriginalGps.java` 解除初始 `suspended=true` 门控死锁、输出生命周期错误码与 `sPosition.elevation` 诊断、缩短重连退避并移除首帧 `priming` 吞帧；`Gga.java` 与 `wired/altitude.h` 修复多星系同帧（`$GPGGA` + `$GNGGA`）整批全杀、兼容北斗 `$BDGGA`/`$GBGGA` 与多句拆行、放宽驻车/惯导 `quality=6` 与 `HDOP <= 8.0`；`Altitude.java` 按数据源分设 TTL（GPS 3s / 有线 5s / 原厂导航 30s）；`wired/altitude.h` 修复降权写 `/tmp/vwcn_gga_alt.state` 遇 root 遗留文件 `EEXIST` 死锁；
  - **底盘与行车电脑枚举/哨兵过滤**：修正 `edsDisplay`（排除 `1=EDSNOTACTIVE`）与 `espStatusBrakeTemperature02`（排除 `COLD/WARM/WET`）误报；补齐 `CarBC*` 状态位与哨兵上限（续航 `<65532`、平均油耗 `<3276`、油箱 `0..100`、均速/里程上限、变速箱油温 `>=-40°C`）；修正空悬兜底常量与胎压告警码 `21/22`；
  - **HUD 可靠性与延迟点火启停复检**：合入行车中陈旧导航方向保护（30s 无变化自动撤下 + `hud: age_ms` 健康日志）与通电延迟点火后首次起动机自动启停复检。
- **仪表渲染、越野状态机与主题规范（`src/cl_render/` + `src/clusterd/clusterd.c` + `src/hud-java/vwcn/Rebind.java` + `tools/preview/`）**：
  - **转向角极性全链路统一**：实车确认左打 `steer > 0`，修正经典信息框双极条取反及预览器/API 文档口径；
  - **渲染稳定性与安全区**：新增纯 IEEE-754 O(1) `nav_math.h` 彻底消除 `nav_sinf`/`nav_cosf`/`nav_fmod` 暴露给 JS 主题的浮点 `while` 死循环；待机经典圆环与 `ultra_dual_theme.js` 下移缩径严守 `y=200..508` 安全区；顶部横幅、导航卡、歌词与默认 6 项信息框标签升级至 `>=24px`；
  - **状态机与降级修复**：`v23_theme_watch.h` 阻止重启重放残留 `next`/`prev` 幽灵切皮肤并补数字开头主题名尾界校验；`dash_parse` 拒收 `NaN`/`Inf` 保留哨兵；`v23_gles.c` 补齐 `gearbox < -40` 与 `cons >= 1000` 过滤；`dash.c` 胎压告警改按单轮最低判红并附 `!`、油箱钳 `0..100`；`v23_offroad.h` 补 `sm_hdg_inited` 防首帧甩动；`Rebind.java` + `clusterd.c` 修复切原车地图期间越野失效、`v23_idle` 接管漏写 `/tmp/vwcn_user_native` 及无 CarPlay 独立越野复用有流 `hold` 序列问题。
- **语音控车、Apple「家庭」与底层守护（`src/voice-climate/` + `src/cluster-probe/`）**：
  - **单调时钟防 1970→2026 校时炸穿**：新增 `vwvc.MonoTick`，彻底解决开机校时后保养整趟永久“未知”、门窗/后备箱瞬时过期及回拨锁死按需刷新；
  - **DSI 容错、语音词表与并发修复**：补齐全部 DSI 回调 `validFlag == 1` 检查、`ClimateController.isVoAvailable()` 放行 `state == 1`、语音切仪表地图改递增序号+时间戳、修正「ECO/节能模式」误开节能空调与含「当前/不/没」自然控车句误拦（同步保留「没开/未开」等纯状态零写入护栏）、后备箱复查放宽为单路有效即返回、`VehicleExtController` 补齐 9..13 挡位、`VoiceHttpServer` 提至 12 并发且满载速返 `503` 不阻塞 `accept()`；
  - **HomeKit 与有线 CarPlay 底层加固**：`vw_homekit.c` 为 `send_all()` 增加 1500 ms 超时防慢客户端冻结单线程事件循环、补齐 32 位 `Content-Length` 溢出校验、精准解析 JSON `"r"` 标志、`state_save()` 补 `fsync`、`conn_close()` 补断开原因日志、`hap_mdns.c` 补 `off < 0` 防护；`cl_wired.c` 持有 COM `AddRef`/`Release` 引用防快拔 UAF，`cl_probe.c` 为 `g_cluster_url` 加锁。
  - **快捷指令顺手化与 8080 车况卡片补齐（`build_shortcuts.py` + `VoiceParser.java` + `VehicleHealth.java` + `VehicleExtController.java` + `VoiceHttpServer.java` + `touareg_netd.c` + `web_ui.html`）**：新增 1 步直达的 `查车况.shortcut`（直接 `POST /voice` `{"q":"车况"}` 一步播报胎压/保养/机油液位/门窗后备箱，新增 `/shortcut/check` 与 `/api/car/shortcut/check`）；原 `途锐全车AI控车.shortcut` 改短为 `途锐控车.shortcut`（保留 `/shortcut/ai`、`/api/car/shortcut/ai` 与老快捷指令 100% 兼容）；`/snapshot` JSON 新增结构化 `oilLevel` 与 `service`（`oilChange`/`inspection`）字段，8080「控车」页补齐机油液位与保养里程/天数两张双主题状态卡片（无有效数据时优雅显示 `--`）。
- **8080 控制台、OTA 与 USB 安装脚本（`src/touareg_netd/` + `USB/` + `tools/`）**：
  - `web_ui.html` 将支持实时刷新缓存的 `cdn.jsdelivr.net` 置顶为 OTA 首选清单源（并对不可刷新缓存源返回的“已是当前版本”继续穿透核验），检查更新失败时同步弹顶部 `toast` 提示；`touareg_netd.c` 诊断包新增 LVDS 限量采样与安全模式文案澄清；
  - `VW_VoiceClimate` 装卸脚本补 `.ota_pending` 事务互斥检查；`VW_WiFi_Dev/Persist/install.sh` 修正 `pf` 快照 `queue`/`nat` 段顺序；`VW_FullScreenCarLife/Update/install.sh` 将 `info.txt` 预检提前到修改 `viewhandler.zip` 之前；补强 `check_qnx_sh.py` 与 `check_qnx_abi.py`。

### 实车验证与恢复说明

- **本版实车已验证**：途锐 CR7（P2878）实车通过有线调试与无线 CarPlay 验证——原厂 `EsoPosProviderFull` 海拔稳定出数（实测 27～33 m 符合当地高程）、俯仰角上下坡翻正、罗盘航向角与原车方位码一致、方向盘转向极性肉眼核对正确、8080 免梯子在线检查与升级链路通畅、mDNS 与单处语音键挂钩运行正常。
- **全量自动化门禁**：全套 7 个重编产物（`VWClusterNav_v6.jar`、`VWVoiceClimate.jar`、`vw_homekit`、`cl_probe.so`、`clusterd`、`cl_render`、`touareg_netd`）均通过 Go `-race`、6 套 C ASan+UBSan、`vw_homekit` 26/26 HAP R2 E2E、`VWVoiceClimate` 480/480 Java 1.4 E2E、HUD 382 + 海拔 75 单测、`cppcheck` 12 核、QNX ARMv7 ABI 8/8、QNX Shell 46/46、J9 字节码 4/4 与 16 场景商改沙盒门禁。
- **卸载重配提示**：`v25.4+` 卸载控车默认保留 Apple「家庭」配对状态；若离车离线时误删了「家庭」导致无法重配，可按《09-Siri与家庭控车》在车机连接状态移除桥接器或清理配对状态文件后重启。

</details>

## v25.4.1

### 车主速览

- 修复安全模式或仪表无车速信号时 8080 控制台误锁死，退出、回滚、急救 SSH 与软重启恢复可用。
- 修复国内无代理手机浏览器无法自动在线升级，改优先走 jsDelivr 多节点直连并按提交哈希校验。
- 本次为 v25.4 紧急热修，仅更新无线控制台程序，其余 9 个核心程序与 v25.4 完全一致。
- 已装 v25.4 可在「设置 → 软件更新」直接升，或手动上传兼容包/扩展包，装好后停车手动重启。

<details>
<summary>选包、热修明细、升级与恢复及验证范围</summary>

### 下载和安装

请用本页附件或[备用镜像](https://cnb.cool/a78c7/touareg-cn-carplay-mods/-/releases)，核对同版本 `SHA256SUMS.txt` 中的摘要。不要选 GitHub 的 Source code。操作前备份原版本和配置，停稳挂 P 挡并保持供电稳定。

- **完整包** `touareg-cn-carplay-mods-v25.4.1.zip` 也用于更新 CarLife、安装脚本和电脑工具。全部解压到空白 FAT32 U 盘根目录。初始目录为 `__PendingData` 和 `__PendingMeta`，在电脑上保存安装或卸载项、自检通过后才会生成 `Data` 和 `Meta`。不要手动改名。v25.3 旧包解压后就可能触发安装，切勿混用。
- **兼容包** `touareg-ota-v25.4.1.tar` 含六项，只更新已装的仪表、导航、控制台及弹窗相关程序。v22.1 至 v25.3 旧控制台在「设置 → 无线升级 (OTA)」或「运维」手动上传签名包。国内无代理且已装 v25.4 的车友，如自动检查受阻也可先通过折叠区外链手动下载本包上传，重启后即可恢复国内直连自动升级。更早版本或未装控制台请用完整 ZIP。
- **扩展包** `touareg-ota-plus-v25.4.1.tar` 含八项，仅供支持扩展包的新版控制台和已完整安装 Siri、家庭控车的车辆使用。旧版先用兼容包，按提示手动重启后再次检查更新，可补齐同版本控车程序。不会加装未选功能或覆盖配对和配置。

### 两项紧急热修与变更范围

- **修复安全模式或仪表遥测缺失时 8080 控制台自锁**：进入手动安全模式、触发崩溃自动熔断或清除安全模式等待重启期间，不再 403 锁死「退出安全模式 / 安全模式开关 / 临时急救 SSH / 一键回滚 / 软重启 / 安全模式下确认驻车后的 OTA 上传」；在 OTA 中断待恢复或刚完成回滚待重启时同样放行对应恢复与软重启。已知行车（车速 > 0 / > 3 km/h）仍严格硬拦截，非安全模式且缺车速遥测时普通行车敏感设置维持锁定。同步放宽 OTA 回滚备份清单 `count=` 条目上限（解除原 1–9 项单数字限制）。
- **修复国内无代理手机浏览器在线自动升级失败**：CNB Raw 线路因服务端跨域策略（CORS）无法供手机浏览器自动拉取，现改为优先走国内直连且支持跨域的 jsDelivr 多节点（清单与测速优先 Gcore → Fastly → CDN，大包优先 Fastly → Gcore → CDN），并按不可变提交哈希校验升级包防止缓存错配；保留 GitHub API / Raw 兜底与「设置 → 软件更新」折叠区 CNB 手动外链下载，并放宽弱网冷启动首字节超时。发版渠道保持 `schema: 2` 与既有字段向后兼容，新增发布后缓存刷新及全浏览器源 CORS + SHA-256 自动化门禁。
- **最小热修范围**：本版仅更新无线控制台 `touareg_netd`（及控制台安装脚本与渠道脚本），其余 9 个核心车机二进制与 JAR（`VWClusterNav_v6.jar`、`cl_render`、`cl_probe.so`、`clusterd`、`carlife_probe.so`、`VWPopupFilter.jar` ×2、`VWVoiceClimate.jar`、`vw_homekit`）与 `v25.4` 逐字节一致。

### 更新恢复与验证范围

- 每次更新后请停稳手动重启并核对实际功能。回滚仅覆盖最近一次操作中有备份的程序，不能一次撤销两次更新；v25.4+ 卸载控车默认保留家庭配对，转让车辆前请先解除配对。
- 本次两项热修已通过 QNX ARMv7 ABI、QNX Shell、宿主机 ASan+UBSan 单测、前端与多源 OTA 模拟测试、渠道脚本回归测试及无代理直连多源 CORS/完整性实测，尚未进行实车复测。
- 继承自 `v25.4` 的仪表防闪实际效果、原厂 GPS 持续有效海拔、360 原厂泊车接管、部分改装 CarLife 兼容性及真实断电恢复仍待实车验证；没有可靠高度时显示「--」。

</details>

## v25.4

### 车主速览

- 首装或增删功能选**完整 ZIP**。已装 v22.1 至 v25.3 控制台先手动上传**兼容包**，停车手动重启。
- 新版在「设置 → 软件更新」确认后，手机会下载并自动传给车机。沿用原 Siri 快捷指令可查胎压、机油量和保养。
- 减少语音问句误操作、低速 360 误弹和门窗状态误报。诊断包移到「设置」第一行，分享前请检查隐私。
- 调整仪表防闪和海拔读取，效果仍待实车确认。没有可靠高度时显示「--」。

<details>
<summary>选包、升级与恢复、技术变化及校验方法</summary>

### 下载和安装

请用本页附件或[备用镜像](https://cnb.cool/a78c7/touareg-cn-carplay-mods/-/releases)，核对同版本 `SHA256SUMS.txt` 中的摘要。不要选 GitHub 的 Source code。操作前备份原版本和配置，停稳挂 P 挡并保持供电稳定。

- **完整包** `touareg-cn-carplay-mods-v25.4.zip` 也用于更新 CarLife、安装脚本和电脑工具。全部解压到空白 FAT32 U 盘根目录。初始目录为 `__PendingData` 和 `__PendingMeta`，在电脑上保存安装或卸载项、自检通过后才会生成 `Data` 和 `Meta`。不要手动改名。v25.3 旧包解压后就可能触发安装，切勿混用。
- **兼容包** `touareg-ota-v25.4.tar` 含六项，只更新已装的仪表、导航、控制台及弹窗相关程序。v22.1 起的旧控制台在「设置 → 无线升级 (OTA)」或「运维」手动上传签名包。更早版本或未装控制台请用完整 ZIP。
- **扩展包** `touareg-ota-plus-v25.4.tar` 含八项，仅供支持扩展包的新版控制台和已完整安装 Siri、家庭控车的车辆使用。旧版先用兼容包，按提示手动重启后再次检查更新，可补齐同版本控车程序。不会加装未选功能或覆盖配对和配置。

### 更新和恢复

手机需要同时能访问车机和外网。默认正式版，测试版自选。手机检查版本、下载并校验文件，确认安装后自动传给车机，车机验签。下载失败会换线路，也可手动上传。测试线路成功只说明能读到版本文件。上传后若没收到确认，请先核对结果，避免重复提交。每次更新后手动重启并核对实际功能。

回滚仅覆盖最近一次操作中有备份的程序，不能一次撤销两次更新。若有未完成的操作，在「设置 → 高级与排障」尝试恢复，失败请保留错误和备份。卸载用完整 ZIP，移除控制台会删除升级备份。v25.4 卸载控车保留家庭配对，转让车辆前请先解除配对。

### 变化与验证范围

- 车速信号过期后停用依赖它的自动触发，调整 360 与原厂泊车画面的交接。查车区分实时值和存值，机油温度不用于推算油量。诊断下载仍需口令。
- 仪表小图复制失败时，满足条件才从同一帧主图补采。首帧提交成功后再报告就绪。海拔优先检查原厂定位报文，再检查有线 CarPlay 和原车导航高度。有效的零米和负海拔可显示，数据过期后清空。
- 本轮以历史记录回放和本地模拟为主。真实手机完整在线升级、断电恢复、部分改装 CarLife 兼容性、360 交接、防闪效果及原厂定位高度仍需实车验证。

</details>

## v25.3

### 车主速览

- 首次安装、增删功能或更新 Siri / 家庭控车，请下载 **touareg-cn-carplay-mods-v25.3.zip**，解压到空白 U 盘，运行「改装设置」保存后再插车。已装 v22.1 及以上无线控制台，只更新已有仪表和中控页，可选 **touareg-ota-v25.3.tar**。
- 新增纯黑越野仪表，上下键换皮肤，双击 OK 切原车地图。新装默认开启越野自动显示，可在设置中调整。原车地图信息框可单独开启。
- 手机上可以在「途锐中控」里切换控车、仪表和设置，支持日间和夜间模式。
- 新增独立空调制冷开关，调整语音按键、方向盘加热、自动启停和低速 360。启停及 360 联动需自行开启。
- **已知限制** 本版离线中文控车可能把问句当作操作，门窗提示也可能不完整。请自行检查车况，分享诊断片段前请删除个人信息。

<details>
<summary>底层实现细节与校验和（开发者 / 进阶查证展开）</summary>

> **验证范围说明（实事求是）**：
> - **已实车验通**：纯黑原厂 HUD 全屏越野仪表（30 fps 稳定、0 熔断）、内置常驻「越野仪表」皮肤槽位与方向盘上下键切换皮肤均已在途锐 CR7 实车验证通过；
> - **本地全套仿真与自动化门禁通过（待车友实车反馈）**：`8080`/`6001` 统一入口反代与类 PWA、`dash_overlay` / `dash_overlay_native`、`v23_idle` 补回与平滑迁移、`PttSiriInterceptor` 松手闭环、`ClimateController` 方向盘加热与 35 配件独立 `ClimateAC`、`AutoStartStop` KL15 每点火周期重置、`TurnAssist360` 极简拉起与原厂自退、`sloginfo` 去噪均已通过 7 道全栈自动化门禁（Go `-race`、6 套 C ASan+UBSan、`vw_homekit` 23/23 HAP R2 E2E、Java 1.4 294 项 E2E、`cppcheck` 12 核、QNX ARMv7 ABI 8/8、QNX Shell 46/46 与 16 场景商改沙盒）。

- **纯黑原厂 HUD 全屏越野仪表与方向盘按键统一（`src/cl_render/{v23_offroad.h,v23_gles.c,cluster.c,dash.c}` + `src/clusterd/clusterd.c` + `src/hud-java/vwcn/{ExtraDSI.java,Dash.java,NavZoom.java}` + `docs/reference/CLUSTER_LAYOUT_SPEC.md`）**：
  - `ExtraDSI.java` 接入 `DSICarDrivingCharacteristics` 驾驶模式、空气悬架 5 档高度/目标档/升降态/四角行程、原车侧倾软硬告警阈值及 `DSIGeneralVehicleStates` 昼夜态，经 `Dash.java` 扩展写入 Seqlock SHM 与 `/tmp/dash.state`；
  - `v23_offroad.h` 实现 1:1 纯黑径向暗角原厂 HUD 全屏越野仪表（≥24px 车规大字硬红线）：修正右侧倾读数、琥珀色呼吸空气悬架目标线、动态 EDS/ESP/HDC + `前轮回正`/`左转/右转 X°` 前轮转角徽标、顶部超温实红告警横幅；
  - `v23_gles.c` 永久将 `builtin_offroad`（「越野仪表」）追加至皮肤循环列表并 100 ms 轮询 `/tmp/v23_theme_select`（手动上下键切入不写 `/tmp/v23_offroad_shown`，自动越野或 `8080` 试看预览才写）；`offroad_auto` 新装默认开启，切越野/雪地模式自动弹出，双击 `OK` 退出；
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

## 历史版本归档

`v25.2` 及更早（`v18` ～ `v25.2`）的完整历史更新日志已移至 **[`docs/CHANGELOG_ARCHIVE.md`](CHANGELOG_ARCHIVE.md)**。
