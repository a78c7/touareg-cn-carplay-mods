# 途锐 MH2p 开源全车增强套件 — 自动化配置与皮肤开发规范（AGENTS.md）

> 只在车主授权范围内本机操作。不要索要、上传或在回答中复述私钥、管理口令、热点密码、配对数据、车辆备份或完整 U 盘。排障请先问车型、版本、时间和现象，仅使用车主检查并去掉个人信息的相关日志片段。
>
> 新版手机控制台在「设置」首行下载诊断包。v25.3 在「设置 → 高级与排障」，更早版本查看「日志」。文件名含 `sanitized` 也要检查，移除姓名、车架号、路名、位置、网络名和语音原文。请勿把原始诊断包、安装日志或行车记录发给 AI 或社区。

---

## 1. 写 v23 自定义皮肤前的硬规矩（API 已冻结）

1. **动笔前必须先完整阅读** `v23皮肤模板/THEME_API_SPEC.md` 与 `v23皮肤模板/my_theme.js`（参考官方双主题大字或黑胶音乐皮肤请一并阅读 `v23皮肤模板/Ultra双主题大字皮肤_my_theme.js`、`v23皮肤模板/vinyl_music_theme.js` 与 `v23皮肤模板/apple_music_demo.js`）。
2. **脚本 API 已冻结，严禁使用规范之外的字段或参数**：
   - 全总线**仅有 3 个 `*Raw` 字段**：`bus.rpmRaw`、`bus.speedRaw`、`bus.realSpeedRaw`；严禁对其他字段加 `*Raw` 后缀（如 `powerRaw`/`oilRaw`）。v25.0 新增越野罗盘真航向角字段 `bus.heading`（`0..359`）与就绪标志 `bus.ready.heading`、`bus.ready.incline`（无空悬车型自动降级）。
   - `bus.conf` **仅导出 8 个字段**（`show, r_show, bars, alpha, nav_box, tank_l, nav_side, accent`）；**严禁访问车机不存在的 `bus.conf.items` / `bus.conf.r_items` / `bus.conf.smooth`**。
   - `bus.nav.lanes` 当前版本车机固定返回空数组 `[]`，请勿依赖其绘制车道。
   - `ctx.poly` 填充在车机端采用三角扇**仅支持凸多边形**（≤ 64 顶点）；勿使用车机忽略的参数（如 `ctx.drawShader({alpha})`、`ctx.text({italic, glow, glowColor})`、`ctx.needle({glow})`、`ctx.drawNavCard({alpha})`、`ctx.line({cap})`、`ctx.arc({segments, gapDeg})`、`ctx.segBar({warnSegs, dynamicHeat})`）。
   - 做音乐皮肤时请保持播放/暂停毛玻璃参数 `blurOpt` 与封面 `alpha: 1.0` 恒定，防止切歌/暂停瞬间背景明暗跳闪；并主动提醒车主受苹果 iAP2 媒体总线限制，CarPlay 歌词约有 **0.5 秒延迟**。
3. 皮肤为单个纯文本 UTF-8 `.js` 文件，大小 **1 B ～ 128 KB**（建议 ≤ 64 KB），支持单皮肤（`THEME` + `render(ctx, bus, state)`）或单文件多皮肤包（`const THEMES = [...]`，最多 8 套）。
4. **严禁使用任何浏览器/宿主接口**：`window`、`document`、`fetch`、`XMLHttpRequest`、`WebSocket`、`localStorage`、`sessionStorage`、`eval`、`Function`、`importScripts`、`setTimeout`、`setInterval`（注释里提及没关系，正文代码禁止出现）。
5. 避开实车 `1920×639` 精确遮挡区（详见本 U 盘 `v23皮肤模板/CLUSTER_LAYOUT_SPEC.md`；仓库路径 `docs/reference/CLUSTER_LAYOUT_SPEC.md`；官方物理屏 12 英寸 `1920×720`，车机 Display 4 逻辑上报 `1920×722`）：顶部黑栏 `y = 0..82` + 导航栏 `y = 82..154` + 百度/苹果车道指引扩展带 `y = 154..190`（组件顶边请统一对齐 **`y >= 200`**）；左下挡位斜梯形 `(0,518)→(314,518)→(468,639)→(0,639)`；右下车速斜梯形 `(1612,518)→(1920,518)→(1920,639)→(1458,639)`；**底部正中常驻小路 `y = 580..639`（`x = 795..1130`，关 ACC 也常驻，全天候禁放文字/进度条）**；以及 `bus.sys.acc === true` 时的 ACC 扩展区 `x = 760..1160, y = 495..639`。左右翼黄金标准对齐框为 `x = 5..300` 与 `x = 1620..1915`（`y = 200..508`, `295×308`），中央全天候主舞台 `x = 312..1608, y = 200..512`，底部斜边夹缝安全槽 `x = 476..1448, y = 518..576`。
6. **车规仪表物理尺度与大字大图硬红线（严禁照桌面显示器感觉画小字！）**：
   - **物理换算尺**：途锐 12.3 寸仪表物理尺寸仅约 **`29 cm × 11 cm`**（约 `167 PPI`，**`1 mm ≈ 6.6 px`**），驾驶位视距 `75–80 cm`、余光仅 0.3 秒；真实安全区 `y = 200..508`（`308 px`）物理高度只有 **`4.6 厘米`**，同样像素在车上的视觉大小只有 27 寸桌面屏的约 **1/4**。
   - **最小字号 `>= 24px`**：全屏任何可读文字与标签**严禁 `< 24px`**（推荐辅助标签 `26–32px`、副读数 `34–48px`、核心主读数 `64–96px` 粗体），严禁画 `12–18px` 蚂蚁字或微缩说明。
   - **大图、少写点**：核心图形（车体/表盘/唱片等）必须占满所在卡片高度的 **`65%–90%`**（`200–280px`），禁止 `< 15px` 装饰细柱或邮票小图标；单屏主分区 **`≤ 3` 个**、每区最多 `1 个视觉主角 + 1 项大字辅助`，绝不把传感器有的字段全塞上屏。
   - **75 cm 视距模拟审图**：禁止凑近看 `1920×639` 原图就交卷；必须将预览图缩小到约 **1/3 屏宽** 扫一眼 0.5 秒，看不清的字和图一律砍掉或放大。
7. **帧率与超时硬指标**：**车机实车默认稳锁 `30 fps`**（动画请基于 `bus.sys.dt` / `bus.sys.time`）。冷车未就绪数值必须结合 `bus.ready.*` 做显示兜底；建议单帧脚本耗时 `< 10 ms`，车机端 QuickJS 单帧硬中断上限为 **`80 ms`**（线程 CPU 时间；连续异常 0 黑屏回退内置经典版并在 `y = 200` 弹报错横幅）。写完后先用 `v23皮肤模板/preview.html` 参考沙盒验证布局与数据结构，再上车实测。

---

## 2. Siri / Apple「家庭」34 配件控车（`VW_VoiceClimate`，99 槽位）与原车便利开关

1. **独立 99 槽位模块（`voice` → `VW_VoiceClimate`）**：
   - 默认位于 `未选模块/VW_VoiceClimate`（不自动强推），勾选安装（或用 `--preset max` / `--install voice`）即移入 `Mods/`；独占 OSGi **99 槽位**，与 97 槽位（`VWClusterNav_v6.jar`）和 98 槽位（`VWPopupFilter.jar`）零冲突；覆盖升级完整保留车机 `/mnt/persist_new/vw_homekit/state.dat`（34 配件配对无损）。
   - **架构与端口**：`VWVoiceClimate.jar` 监听 **TCP `:6001`**（浅色全车遥控面板 + 离线中文多意图语音引擎 + 3 条匿名签名快捷指令内网直下），`vw_homekit` 监听 **TCP `:7100`**（原生 HAP-IP R2 35 配件桥接，按原车 `ViewOptions` 自动过滤）；两者均**严格限制仅在车机私有 CarPlay 链路可达**（外部 Wi-Fi/公网拒绝），`vw_homekit` 为独立非商业实现（**非 Apple MFi 认证**）。
   - **安全红线**：车窗/天窗/车门/后备箱为 **100% 纯只读忘关检测**（零解锁/升降窗能力）；空悬升降与驾驶模式依赖原车 ECU 限速与互锁，行车切勿分心操作；开发者接口 `/probe_all_vo` 含车架号 VIN 与蓝牙/Wi-Fi 名称，外发前必须手工脱敏。
   - **配对黄金提示（回复车主必带）**：强烈建议在 iPhone「家庭」App 右上角 `+` →「添加家庭」**专门新建名为「途锐」的独立家庭**，再切进「途锐」家庭添加配件 `TouaregAC`（默认配对码 **`202-61-129`**），**不要直接加进日常「我的家」**（避免下车后 34 个灰色「未响应」污染家里设备；Siri 原生支持跨家庭语音控车）。
   - **3 条匿名签名中文快捷指令**：位于本包 `iPhone快捷指令/` 目录（亦可在连 CarPlay 后访问 `http://touareg.local:8080`「控车」页或 `http://touareg.local:6001/` 底部一键下载）——`查车况.shortcut`（喊 3 字一步直达）、`途锐控车.shortcut`（原 `途锐全车AI控车` 改短，旧快捷指令仍兼容）与 `途锐下车查车快照.shortcut`（建议绑定 iPhone 快捷指令自动化「断开 CarPlay 时 · 立即运行」）。
2. **原车便利增强开关（默认均关闭，自动识别硬件）**：
   - **每次点火自动关闭自动启停（`auto_ss_off`）**：每次点火（含短时熄火再启动）静默关闭一次，等红灯启停不误触、不与手动重开打架；无启停车型自动跳过。
   - **低速转向联动原厂 360 全景（`turn_360_on`）**：低速（≤ 15 km/h）前进挡打转向灯第 1 下瞬弹原厂 360（200ms 防抖、倒挡/三闪不误触、手关不复弹），交由原厂超速/手动自退；无 360 车型自动跳过。
   - **雷达近距联动原厂 360 全景（`radar_360_on`）**：低速前进挡（0–12 km/h）前/前侧雷达报警发声自动弹 360，交由原厂自退（手关不复弹、纯后雷达不误弹）；无 360 自动跳过。
   - 电脑端「改装设置」首页及 Tab 2 显眼高亮卡片支持一键勾选（CLI：`--auto-ss-off on|off`、`--turn-360 on|off`、`--radar-360 on|off`），刷入后在手机 `http://10.174.189.1:8080` → **设置** → **原车便利增强** 亦可随时热开关。

---

## 3. 唯一推荐部署方式：调用本目录「改装设置」命令行模式

使用完整发布包自带的「改装设置」，不要使用源码树或把新旧版混在同一盘。先确认车主希望安装、卸载或保持不动的项目，至少选一项安装或卸载。更换预设时核对已有选择，保留本车备份。

- 新包以 `__PendingData` 和 `__PendingMeta` 待配置。保存时程序核查目录、模块依赖和所选文件，成功后才切到 `Data` 和 `Meta`。仅看到目录存在无法证明自检通过。
- `_Data` 和 `_Meta` 表示行车记录盘。先在图形界面退出记录模式，再核对模块并重新保存。保留根目录 `smartphone_env.awk`，不要单独搬模块或手动改名来开启刷机。
- 目录不完整、重复、保存失败或自检未过时，禁止插车。保留本车原盘，换空白 FAT32 盘重新完整解压。自检针对 U 盘文件，无法验证车机实际安装结果。

> **重要变更汇总（统一方向盘按键 · 零冗余开关）**：
> - **方向盘按键已统一为唯一默认（无需配置，已裁撤 `VW_HUD_4_OkMapSwitch` 及 `switch_off`/`ud_theme`/`zoom_flip` 旧开关）**：
>   - **方向盘上下键（▲/▼）** = 直接切换自定义皮肤（取消无用的 CarPlay 地图缩放；切回原车地图后自动透传原车地图缩放）；
>   - **方向盘双击 `OK` 键** = **0 延迟**直接切换 CarPlay 仪表 ↔ 原车仪表地图（越野仪表显示中时双击 `OK` 退回地图）。
> - **无线控制台（`wifi`）** 支持无线 CarPlay 直连 `http://10.174.189.1:8080`，可不填热点。CLI 选装时若缺 `web.pin`，程序会生成 6 位随机口令。请车主在本机「改装设置 → 手机无线控制台」自行查看，不要在日志或对话中显示口令。U 盘可能含车机主机密钥，电脑桌面可能存有登录私钥，请勿外传。
> - **两档核心预设**：`--preset driver`（或 `full`：驾驶推荐全套，经典稳妥，不含 HomeKit/启停/360）；`--preset max`（或 `ultra`：满血全功能，在推荐全套基础上叠加 `voice` Siri/家庭控车 + Ultra 双主题大字皮肤 + `v23_mode`，启停/360 仍默认关闭按需追加 `--auto-ss-off on` / `--turn-360 on`）。

> 注意：执行带 `--eject` 的命令前先 `cd /`（Mac）或 `Set-Location $env:TEMP`（Windows），避免当前终端工作目录占用 U 盘导致无法自动弹出。

### A. 写好皮肤后一键部署 + 自检 + 安全弹出（最常用）
- **macOS**：
  ```sh
  cd / && "/Volumes/<U盘名>/改装设置（Mac）.command" --deploy-theme "/tmp/my_theme.js" --verify --eject
  ```
- **Windows (PowerShell)**：
  ```powershell
  Set-Location $env:TEMP; & "E:\改装设置（Windows）.exe" --deploy-theme "C:\path\to\my_theme.js" --verify --eject
  ```

### B. 首次选装预设（稳妥推荐全套 / 满血全功能）
- **稳妥经典（驾驶推荐全套，不含 HomeKit）**：
  ```sh
  cd / && "/Volumes/<U盘名>/改装设置（Mac）.command" --preset driver --verify --eject
  ```
- **满血全功能（推荐全套 + Siri/家庭控车 + Ultra 双主题大字皮肤）**：
  ```sh
  cd / && "/Volumes/<U盘名>/改装设置（Mac）.command" --preset max --verify --eject
  ```
  - `--preset` 全部取值：`base`（基础四件套，不含无线控制台）、`driver` / `full`（驾驶推荐全套，含 `8080` 无线控制台，不含 HomeKit）、`max` / `ultra`（满血全功能：推荐全套 + `voice` Siri/家庭控车 + `ultra_dual_theme.js` + `v23_mode`）、`none`（清空预设选择，须搭配具体安装或卸载项，不能单独制盘）。
  - 按项选装使用 `--install` / `--uninstall`（全部 12 个功能 ID：`fullscreen, carplay, aa, carlife, hud, cluster, voice, siri, wifi5gfix, nobtauth, nosimpopup, wifi`；无 `mapswitch`）。
  - 附加开关参数：
    - `--auto-ss-off on|off`（每次点火自动关闭自动启停）
    - `--turn-360 on|off`（低速转向联动原厂 360 全景）
    - `--radar-360 on|off`（雷达近距发声联动原厂 360 全景）
    - `--dash-overlay on|off`（未连 CarPlay 时原车地图透明叠加左右信息框）
    - `--offroad-auto on|off`（旋钮切越野/雪地/沙地/砾石模式自动展开大字全屏越野仪表，默认开启）
    - `--ultra-skin on|off`（选装 Ultra 双主题大字皮肤，自动写 `ultra_dual_theme.js` 并开 `v23_mode`）
    - `--vinyl-skin on|off`（选装 0 闪烁黑胶音乐皮肤，与 `--ultra-skin on` / `--deploy-theme` 互斥）

### C. 仅自检与清理（检查是否漏文件/空刷/残留隐藏文件）
- 加 `--clean --verify`（可追加 `--json` 获取结构化结果）。若返回退出码非 `0`，**必须修复全部阻塞错误后再让车主上车刷机**。

---

## 4. 文件核对清单（不能替代保存和自检）

1. ModKit 在 `Mods/` 选取模块。同一模块只能在 `Mods/`、`未选模块/` 二者之一。即使没有模块或只放商改体检，开启刷机入口仍可能写入车机启动文件，不能用来做只读检查。
2. 安装 `VW_HUD_3_CarPlayCluster` 时，`VW_HUD_1_RouteGuidance` 与 `VW_HUD_2_ClusterNav` 也必须在 `Mods/` 中（首次安装缺少前置会中止）；已无 `VW_HUD_4_OkMapSwitch` 模块。
3. 安装或卸载 `VW_VoiceClimate`（99 槽位）完全独立，不依赖 `VW_HUD_*`；严禁将本车个人 `state.dat` 放进 U 盘或对外分享。
4. 自定义皮肤必须放在：`Mods/VW_HUD_3_CarPlayCluster/Update/themes_user/my_theme.js`（非空 UTF-8，≤ 128 KB），且同级 `Update/` 目录下应建立 `v23_mode` 标记文件（并确保无 `v23_off`）；方向盘按键已统一为上下键切皮肤 + 双击 OK 秒切原车地图，勿手动创建已退役的 `switch_off`/`ud_theme`/`zoom_flip`。
5. 若启用 `VW_WiFi_Dev`，需确认 `Update/web.pin` 已配置 6～16 位数字或字母口令（零干扰模式无需 `wpa.conf`）。
6. 未经车主明确要求，不要篡改或覆盖其已定制好的 `dash.conf`。
7. macOS 必须清理 U 盘中所有 `._*` 与 `.DS_Store` 文件（会干扰车机升级程序）。
8. 写完必须执行 `sync` 并安全弹出 U 盘。

---

## 5. 回复车主的最后一步铁律

- **严禁在写完文件后直接说“现在拔 U 盘就行”**。
- 必须确认 `--verify` 返回通过、且已完成安全弹出（或明确提示车主：先点系统 ⏏ /「安全删除硬件」待图标消失后再拔），防止 FAT32 写缓存未落盘导致文件损坏。
- `Logs/<模块名>.log` 外层 `Done` 不检查模块退出码，须查看本次 `Start` 与 `Done` 之间的错误或跳过原因，停车核对实际功能。部分成功或异常时请保留原盘，不要反复覆盖。若提示 OTA 未完成，请先用手机控制台回滚恢复，再卸载无线控制台。
