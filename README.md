<div align="center">

# 途锐 MH2p 开源全车增强套件

<p><img align="right" src="docs/img/wechat_reward_card.jpg" alt="微信扫码赞赏（自愿请喝杯咖啡）" width="126">适用于 2019–2023 款中规途锐（15 寸中控大屏 + 12 寸全液晶仪表）<br>一根 U 盘免拆直刷，原车系统免升级，全套免费开源。</p>

<p>
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest"><b>下载最新版</b></a> ·
  <a href="#功能与开关入口速查表">开关速查</a> ·
  <a href="#能不能装">能不能装</a> ·
  <a href="#4-步安装">4 步安装</a> ·
  <a href="#常见问题与进阶说明">常见问题</a> ·
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/discussions">车友讨论</a> ·
  <a href="docs/RELEASE_NOTES.md">更新日志</a> ·
  <a href="docs/README.en.md">English</a> ·
  <a href="docs/README.de.md">Deutsch</a>
</p>

<p><a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/downloads.svg" alt="累计下载"></a>&nbsp;&nbsp;<a href="https://github.com/a78c7/touareg-cn-carplay-mods/stargazers"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/stars.svg" alt="累计标星"></a>&nbsp;&nbsp;<a href="https://touareg-likes.pages.dev/like"><img src="https://touareg-likes.pages.dev/badge.svg" alt="点个赞（免登录）"></a></p>

</div>

<br clear="right">

<div align="center">
  <img src="docs/img/cluster.png" alt="途锐 12 寸全液晶仪表 CarPlay 大地图、行车数据与路口导航卡布局效果预览" width="94%">
  <br>
  <sub>12 寸全液晶仪表布局效果预览：CarPlay 地图自动居中，左右对称显示实时行车数据与路口导航卡。</sub>
</div>

> [!TIP]
> **遇到问题怎么办？（最快 10 秒解决）**  
> 装车、调设置、配 Siri 或改皮肤有任何疑问，不用翻文档也不用干等回复——直接把下面这句话发给豆包、DeepSeek、ChatGPT 等任意 AI 就能解答（装车报错顺手把 U 盘 `Logs` 里的日志也发给它）：
>
> `请先看这个项目：https://github.com/a78c7/touareg-cn-carplay-mods ，直接帮我解决：[这里写你的问题]`
>
> （如果用电脑 AI 工具，直接把解压后的文件夹丢给它问就行；AI 搞不定再来 GitHub 提 Issue 并附上 U 盘 `Logs` 日志。）

---

## 装完得到什么（4 大场景板块）

1. **大屏与仪表**：15 寸满屏无线 CarPlay（去掉中控两侧原厂黑边并解锁原车无线自动连接）、12 寸全液晶仪表大地图与 52 项实车数据（含越野罗盘真航向角、倾角与海拔）、前风挡抬头导航（HUD）；可选装 **Ultra 双主题大字皮肤**（全屏大字导航 + 苹果大封面黑胶音乐）或 0 闪烁黑胶音乐皮肤；安卓车主亦可选装有线 15 寸满屏百度 CarLife+ 增强（带 HUD）与 Android Auto 解锁。
2. **Siri / Apple「家庭」34 配件语音控车与忘关提醒（按需选装 · 独占 99 槽位）**：连 CarPlay 后直接在 iPhone「家庭」App 与 Siri 控制最多 34 个原生配件（三区空调/风速/除雾/内外循环/空气净化、主副驾座椅加热/通风/按摩、方向盘加热、30 色氛围灯、7 种驾驶模式、空悬最高/最低、自动启停、抬头显示与雪地模式、车内/车外/机油温度、剩余油量、驻车状态，按原车硬件自动过滤），附带车窗/天窗/车门/后备箱**纯只读忘关检测**、`:6001` 浅色遥控面板与 2 条免 App 已签名快捷指令（详见 [`docs/09`](docs/09-Siri与家庭控车.md)）。
3. **原车便利与减烦（默认关闭 · 按需勾选）**：开机静默关闭自动启停（冷启仅关一次，不与手动重开打架）、低速前进挡打转向灯自动拉起原厂 360 全景（1.2 秒去抖防闪与红灯超时保护，无硬件自动跳过）、屏蔽 3 类原厂烦人弹窗（蓝牙登录框 / SIM 仅用于数据 / 众行家主用户提示框）、方向盘语音键短按直接唤 Siri。
4. **手机 `8080` 无线管理与离线 OTA**：连着无线 CarPlay 在手机浏览器打开 `http://10.174.189.1:8080`，即可实时调 52 项仪表数据、看行车副屏、热切皮肤、一键开关启停/360 便利功能、导脱敏诊断包以及官方数字签名离线升级，免开热点、免反复插拔 U 盘。

---

## 功能与开关入口速查表

| 功能 | 默认状态 | 电脑端「改装设置」精确入口 | 手机 `8080` / `:6001` 精确入口 |
| :--- | :---: | :--- | :--- |
| **开机自动关闭自动启停** | 默认关闭 | `① 选装功能`（或 `② 仪表盘与皮肤`）→ **原车便利增强** → `开机自动关闭自动启停` | `http://10.174.189.1:8080` → **运维** → **原车便利增强** → `开机自动关闭自动启停` |
| **低速转向联动原厂 360** | 默认关闭 | `① 选装功能`（或 `② 仪表盘与皮肤`）→ **原车便利增强** → `低速转向联动原厂 360 全景` | `http://10.174.189.1:8080` → **运维** → **原车便利增强** → `低速转向联动原厂 360 全景` |
| **Siri / 家庭 34 配件控车** | 默认关闭 | `① 选装功能` → **Siri / 家庭控车**（或顶栏点 **「一键选：满血全功能」**） | 装/卸走 U 盘配置器；刷完在 iPhone「家庭」新建 **「途锐」** 配对 `TouaregAC`（`202-61-129`），Safari 开 **`http://touareg.local:6001/`** 遥控并下快捷指令 |
| **Ultra 大字 / 黑胶皮肤** | 默认关闭 | `② 仪表盘与皮肤` → **仪表皮肤预设 & 自定义皮肤** 下拉选择（点「满血全功能」自动预置 Ultra 皮肤） | `http://10.174.189.1:8080` → **运维** → 开 `v23 皮肤引擎` 并在 **黑胶音乐皮肤选装 & 自定义皮肤热调试** 上传 `.js` 热试跑或固化 |
| **方向盘 `OK` 键切换** | 默认开启<br>（智能切换） | `② 仪表盘与皮肤` → **方向盘右侧 OK 键手势**（智能切换 / 专注切皮肤） | `http://10.174.189.1:8080` → **运维** → **仪表功能开关** → `专注切皮肤模式 (switch_off)` |
| **蓝牙 / SIM / 众行家弹窗屏蔽** | 默认关闭 | `① 选装功能` → 勾选蓝牙/SIM 弹窗屏蔽模块 | 众行家主用户提示框：`8080` → **运维** → **仪表功能开关** → `屏蔽众行家「已注册主用户」弹窗` |
| **离线无线升级（OTA）** | 装 `8080` 即用 | `① 选装功能` → 勾选「手机无线控制台」（两档预设均已自动包含） | `http://10.174.189.1:8080` → **运维** → **离线无线升级 (OTA) & 一键回滚** |

---

<a id="notice"></a>

## 能不能装

- ✅ **能装**：**2019–2023 款中规改款前途锐**（必须同时带 **15 寸中控大屏 + 12 寸全液晶仪表**）。原车任意 P 版系统免升级直刷，不匹配项自动跳过。
- ❌ **不能装**：9.2 寸小屏 + 机械指针的领航（特别）版、2025–2026 款中规改款新途锐、欧版 2024+ 改款、老款二代途锐（7P）。

**装前 4 条注意：**

1. **别去买网传的 2878 整机系统包**：本包支持原车系统直刷；非官方整机系统包有黑屏变砖和暗桩亏电风险（真要升系统只去 4S 店）。
2. **高德上仪表需 iPhone 12 及以上 + iOS 17.4+**：这是高德官方硬件限制，旧机型仅中控显示（苹果自带地图 iOS 15.4+ 即可上仪表；看车道线可用百度或苹果地图）。
3. **先拔掉外接无线 CarPlay 盒子**：第三方转换盒大多不转发仪表画面，直接用本包解锁的原车无线或插数据线即可。
4. **改装店刷过车或二手车先看日志**：部分商业改装包留有开机自动还原暗桩，会导致装完仪表不出图或停放亏电（装完打开 U 盘 `Logs/` 即可自动识别，详见下方排障折叠区）。

---

## 4 步安装

<div align="center">
  <img src="docs/img/configurator.png" alt="途锐改装设置电脑端界面（两档预设、Siri/家庭控车选装与原车便利增强卡片）" width="94%">
  <br>
  <sub>双击 U 盘里的「改装设置」，顶栏可选「一键选：驾驶推荐全套」或「一键选：满血全功能」，原车便利增强（启停/360）显眼直观且默认关闭按需勾选，无需手改任何文件。</sub>
</div>

<br>

1. **准备 U 盘**：准备一个 **32 GB 以内、FAT32 格式** 的 U 盘（新盘通常默认即是，程序顶部会自动核查）。
2. **下载并解压到根目录**：在 **[Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest)** 下载 `touareg-cn-carplay-mods-版本.zip`（别点最底下的 `Source code`），把解压出的 `Data`、`Meta`、`Mods`、`未选模块` 和 `改装设置` **直接放在 U 盘第一层**，不要多套文件夹。
3. **运行「改装设置」并保存（必做）**：双击 U 盘里的 `改装设置（Windows）.exe` 或 `改装设置（Mac）.command`，刚打开时全部模块默认未选，在顶栏按需二选一：
   - **「一键选：驾驶推荐全套」**（稳妥经典）：全屏/无线 CarPlay + 导航上 HUD + 仪表地图 + `8080` 无线控制台（不含 HomeKit 控车，不改动启停/360）；
   - **「一键选：满血全功能」**：在推荐全套基础上叠加 **「Siri / 家庭控车（99 槽）」** 并预置 **Ultra 双主题大字皮肤**（启停/360 仍默认关闭，可在页面顶部高亮的 **「原车便利增强」** 按需勾选，或上车后在 `8080 → 运维` 随时热开关）。
   - 设好 6～16 位 `8080` 管理口令后点 **「保存到 U 盘」**（首次打开如遇拦截：Windows 点「更多信息 → 仍要运行」；Mac 在「系统设置 → 隐私与安全性」点「仍要打开」）。
4. **上车插盘自动完成**：安全弹出 U 盘 → 发动车辆 → 插进**前排扶手箱或中控下方的数据 USB 口**（后排仅充电不可用，勿接转接头或延长线）。等约 10 秒车机自动重启安装，提示移除介质后拔出 U 盘即生效。

> [!IMPORTANT]
> 首次刷「全屏 CarPlay」时，车机黑底白字 `DO NOT PAY FOR THIS SOFTWARE` 画面会因校验 14 MB 原厂皮肤包而**静止停留 1～3 分钟**，属正常现象，期间**千万不要晃动、拔出 U 盘或熄火**。

连上 CarPlay 后，按方向盘右键切到仪表「导航」页即可看到大地图与数据框；想隐藏两侧原厂半透明圆表盘获得全宽视野，在 15 寸中控车机 **「设置 → 组合仪表」** 里关闭即可。如首次刷完中控仍有黑边，在 iPhone CarPlay 设置里「忽略此车」重连一次即可。

---

<a id="常见问题与进阶说明"></a>

<details>
<summary><b>日常操作、高频排障与一键卸载还原</b></summary>

- **方向盘 `OK` 键切换**：未装自定义皮肤时**双击 `OK`** 切原车地图；装有 Ultra 大字皮肤或黑胶音乐皮肤时**双击 `OK`** 切下一套皮肤、**三击 `OK`** 切原车地图（可在「改装设置」或 `8080 → 运维` 改为专注切皮肤模式）。
- **一键无损卸载**：打开「改装设置」把要移除的功能点为「卸载」，保存后插车刷一次即可原样还原（卸载「导航上 HUD」会同步卸载依赖它的仪表地图与短按 Siri；卸载 99 槽位「Siri / 家庭控车」不影响 97/98 槽位）。
- **车型差异与安全保护**：俯仰/侧倾角需原车带空气悬架（无空悬自动隐藏不误导）；开机自动关启停与转向联动 360 会自动识别硬件，无对应配置自动跳过；油箱容积默认燃油版 90 L（插混可改 76 L、欧规 75 L）；挡位齿比按 3.0T 标定。连续异常会自动安全切回原车状态，`8080` 网页在车速大于 3 km/h 时自动锁为只读；**行车期间严禁操作车机或手机控制台，车速与告警灯以原车仪表为准**。
- **高频排障**：
  - 插 U 盘没反应：核对 U 盘 ≤ 32 GB、FAT32 格式，且 `Data`、`Meta` 在根目录第一层（日志里的 `Filename too long` 提示可忽略）；
  - 老系统升级 P2878 后有线正常、无线连不上：勾选「升 P2878 无线 5GHz 修复」并手机车机双端忽略重连（[#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)）；
  - 偶发开机停在原车地图：断开重连一次 CarPlay 即可；
  - 改装店刷过车或二手车冲突排查：见 [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)、[#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16) 与 [`docs/07` 冲突排查章节](docs/07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥)。
- **反馈问题附日志**：已装无线控制台在 `http://10.174.189.1:8080` → **日志** 点「下载脱敏诊断包」（`touareg_diag_sanitized.txt`）；未装则在空 U 盘根目录新建 `cluster_logs` 文件夹插车 2 分钟提取。**严禁公开上传本车 `backup/` 原厂备份目录或未脱敏的单文件原始日志。**

</details>

<details>
<summary><b>Siri / 家庭控车配对避坑、可选仪表皮肤、无线升级与百度 CarLife</b></summary>

- **Siri / Apple「家庭」34 配件控车（按需选装 · 详见 [`docs/09`](docs/09-Siri与家庭控车.md)）**：
  - **配对置顶避坑（强烈建议）**：请先在 iPhone「家庭」App 右上角 `+` → **「添加家庭」**，**专门新建一个名为「途锐」的独立家庭**，再切到「途锐」家庭里点 `+` →「添加配件」→「更多选项...」→ 选中 `TouaregAC` →「仍然添加」→ 输入配对码 **`202-61-129`**，**不要直接加进平时的「我的家」**。这样离车后「我的家」不会被 34 个灰色「未响应」配件刷屏；同时 Apple Siri 原生支持**跨家庭语音识别**，上车连 CarPlay 直接喊 Siri 无需切换家庭即可控车。
  - **`:6001` 遥控面板与 2 条免 App 快捷指令**：连 CarPlay 后在手机 Safari 打开 **`http://touareg.local:6001/`**（或 `http://10.174.189.1:6001/`）可直接触控全车，并展开底部一键下载导入 **`途锐全车AI控车`**（一句多控）与 **`途锐下车查车快照`**（可绑「断开 CarPlay」自动化，记录车况/停车位并在忘关窗/天窗/车门/后备箱时响铃强提醒；亦可在发布包 `iPhone快捷指令/` 目录 AirDrop 导入）。
  - **安全边界**：车窗/天窗/车门/后备箱 100% **纯只读忘关检测**（零解锁/升降窗能力）；仅车机私有 CarPlay 链路可达，非 Apple MFi 官方认证配件；空悬/驾驶模式行车限速由原车 ECU 负责，行车切勿分心操作。

<div align="center">
  <img src="docs/img/voice_console.png" alt="途锐 :6001 浅色全车控车面板与 2 条免 App 快捷指令下载区" width="90%">
  <br>
  <sub>车机 <code>http://touareg.local:6001/</code> 浅色遥控面板：按本车硬件自动过滤功能，底部一键下载 2 条匿名签名中文快捷指令。</sub>
</div>

<br>

- **官方可选皮肤与自定义皮肤（默认关闭 · 按需开启）**：可在「改装设置 → ② 仪表盘与皮肤」一键选装 **Ultra 双主题大字皮肤**（`ultra_dual_theme.js`，含「全屏大字导航」+「苹果大封面黑胶音乐」，全部字号 ≥24px、播放/暂停恒定毛玻璃 0 闪烁，双击 `OK` 秒切）或 **旋转黑胶唱片音乐皮肤**（`vinyl_music_theme.js`；注：受车机 iAP2 媒体总线限制，CarPlay 歌词存在约 **0.5 秒延迟**）。也支持用 AI 写任意风格皮肤并通过 `v23皮肤模板/` 与浏览器沙盒 [`tools/preview/index.html`](tools/preview/index.html) 预览（实车稳锁 30fps）。欢迎发到 **[讨论区「自制包与皮肤分享」](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/categories/%E8%87%AA%E5%88%B6%E5%8C%85%E4%B8%8E%E7%9A%AE%E8%82%A4%E5%88%86%E4%BA%AB)**（第三方包风险自负）。如需录制 10Hz 传感器 CSV，可在「改装设置 → ④ U 盘工具」一键切换。

<div align="center">
  <img src="docs/img/ultra_skin_demo.jpg" alt="Ultra 双主题大字仪表皮肤预览：全屏大字导航版与苹果大封面黑胶音乐版" width="90%">
  <br>
  <sub>官方可选 <code>ultra_dual_theme.js</code> 双主题演示（上：全屏大字导航 + 原版左右框；下：苹果大封面旋转黑胶 + 56px 歌词；双击方向盘 <code>OK</code> 键盲切，歌词约 0.5 秒延迟）。</sub>
</div>

<br>

- **老用户免插盘无线升级（OTA）**：已装 v22.1 及以上无线控制台的车主，在 [Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) 下载 `touareg-ota-版本.tar`，连无线 CarPlay 打开 `http://10.174.189.1:8080` → **运维** → **离线无线升级**（官方 Ed25519 签名校验 + 一键回滚）。更早版本或首次选装「Siri / 家庭控车」请下载 `.zip` 走 U 盘配置器刷一次（既有配置与 HomeKit 配对自动保留）。
- **安卓投屏（有线百度 CarLife+ 增强 / Android Auto）**：安卓车主可在「改装设置」勾选「全屏百度 CarLife 增强」（如需风挡抬头箭头同步勾「导航上 HUD」），解锁 1664×736@20fps 15 寸满屏、防崩护盾与蓝牙听歌防抢焦点，与 CarPlay 独立共存（仅支持有线 USB，12 寸仪表保持原厂，详见 [`docs/08`](docs/08-全屏百度CarLife增强.md)）；海外版或支持 Android Auto 的安卓机也可勾选「Android Auto」模块解锁。
- **欧版与同平台 MH2p 车型**：欧版途锐（如 P2869，参考德国 [Touareg-Freunde 实测帖](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/)）及奥迪、保时捷 PCM 5、宾利、兰博基尼同平台车机运行时会自动跳过国行专属补丁，无线控制台与开发文档可直接复用。

</details>

<details>
<summary><b>手机 8080 控制台、系统原理图、无线 SSH、开发者文档与社区致谢</b></summary>

<br>

<div align="center">
  <img src="docs/img/wireless_console.png" alt="途锐 8080 手机无线控制台仪表配置与实时副屏界面" width="92%">
  <br>
  <sub>手机无线控制台（<code>http://10.174.189.1:8080</code>）：直走无线 CarPlay 局域网（<code>bcm0</code>），默认不扫热点、不改防火墙、不常驻 SSH；停车（≤ 3 km/h）可写，行车自动只读。</sub>
</div>

<br>

<div align="center">
  <img src="docs/img/wireless_console_ops.png" alt="途锐 8080 运维页：原车便利增强（自动关启停/低速转向 360）与签名离线 OTA" width="92%">
  <br>
  <sub><code>8080 → 运维</code> 页：实时开关「开机自动关闭自动启停」与「低速转向联动原厂 360 全景」，并支持皮肤热试跑与签名离线 OTA 升级。</sub>
</div>

<br>

<div align="center">
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/arch_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/img/arch_light.svg">
  <img src="docs/img/arch_light.svg" alt="途锐 MH2p 开源全车增强套件系统原理图（含 97/98/99 三槽位与 HomeKit 控车链路）" width="96%">
</picture>
</div>

- **按需无线 SSH（`:2012`）**：仅电脑或 AI 助手连车调试时使用——在「改装设置」勾选开启 SSH（本车专属 Ed25519 私钥自动保存至电脑桌面，不留 U 盘），调试时在 `8080` → **网络** 点「临时开启热点 / SSH（30 分钟）」，到期或重启自动关闭（硬件护栏见 [`docs/07` 第 11 节](docs/07-无线控制台与SSH开发.md#11-ai-无线开发边界与车机硬件护栏开发者与-ai-必读)）。

| 开发实战记录（[`docs/01~09`](docs/README.md)） | MH2p 平台参考（[`docs/reference/`](docs/reference/README.md)） | 核心源码目录（[`src/` & `tools/`](src)） |
| :--- | :--- | :--- |
| • [01 调试环境与工具](docs/01-调试环境与工具.md)<br>• [02 CarPlay 导航上 HUD](docs/02-CarPlay导航上HUD.md)<br>• [03 CarPlay 地图上仪表](docs/03-CarPlay地图上仪表.md)<br>• [04 仪表信息框与行车记录](docs/04-仪表信息框.md)<br>• [05 全屏补丁与 U 盘包](docs/05-全屏CarPlay与U盘包.md)<br>• [06 给其他车型的建议](docs/06-给其他车型的建议.md)<br>• [07 无线控制台与 SSH 开发](docs/07-无线控制台与SSH开发.md)<br>• [08 全屏百度 CarLife 增强](docs/08-全屏百度CarLife增强.md)<br>• [09 Siri 与家庭控车](docs/09-Siri与家庭控车.md) | • [R1 系统结构与防火墙](docs/reference/R1-系统结构与文件位置.md)<br>• [R2 HMI（J9 Java 与 BAP）](docs/reference/R2-HMI-J9-Java.md)<br>• [R3 DSI 车辆数据实测表](docs/reference/R3-车辆数据接口.md)<br>• [R4 显示屏编号与 dmdt](docs/reference/R4-显示系统.md)<br>• [R5 CarPlay / iAP2 双栈](docs/reference/R5-CarPlay与iAP2.md)<br>• [仪表 1920×639 几何规范](docs/reference/CLUSTER_LAYOUT_SPEC.md) | • [`src/hud-java`](src/hud-java)：HMI 插件、52 项遥测、弹窗屏蔽与便利增强<br>• [`src/popup-filter-java`](src/popup-filter-java)：独立装机弹窗过滤过渡壳<br>• [`src/voice-climate`](src/voice-climate)：99 槽位 Siri/HomeKit 34 配件控车与忘关检测<br>• [`src/cluster-probe`](src/cluster-probe)：双屏解密与有线钩子<br>• [`src/clusterd`](src/clusterd)：仪表切屏守护与 Seqlock 状态总线<br>• [`src/cl_render`](src/cl_render)：硬解、信息框与 30fps GLES2/QuickJS<br>• [`src/vhpatch`](src/vhpatch)：全屏 CarPlay / CarLife 统一补丁器<br>• [`src/carlife`](src/carlife)：百度 CarLife 探针与补丁构建<br>• [`src/touareg_netd`](src/touareg_netd)：8080 控制台与签名 OTA<br>• [`tools/configurator`](tools/configurator)：本地「改装设置」 |

- **社区致谢**：感谢 [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot)（[#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)）、[massif-01](https://github.com/massif-01)（[#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)）、[sy6904](https://github.com/sy6904)（[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）、[Lovingwatchcat](https://github.com/Lovingwatchcat)（[#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)）实车排障协作，以及上游 [LawPaul/MH2p_SD_ModKit](https://github.com/LawPaul/MH2p_SD_ModKit)、[fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster) & [mh2p-ssh-access](https://github.com/fifthBro/mh2p-ssh-access)、[davecozens/touareg-carplay](https://github.com/davecozens/touareg-carplay)、[luka-dev](https://github.com/luka-dev) 工具链。

</details>

---

## 免费开源与许可声明

本项目完全免费开源，**严禁商用、转售、付费代刷或商业捆绑**；如花钱购得请立即退款。仓库不含任何原厂受版权保护文件，与大众汽车（Volkswagen）、奥迪、保时捷、宾利、兰博基尼、Apple、Google、高德、百度无官方关联，刷机风险与质保影响由使用者自负（Volkswagen、Touareg 为 Volkswagen AG 注册商标；CarPlay、HomeKit、Siri 为 Apple Inc. 注册商标，HomeKit 桥接模块 `vw_homekit` 为独立非商业 HAP-IP 实现，非 Apple MFi 官方认证配件）。

独立原创组件遵循 **[PolyForm Noncommercial 1.0.0](LICENSE) + [非商业附加条款](docs/licenses/LICENSE.ADDITIONAL-TERMS.md)**；`src/cl_render/` 及其编译产物 `cl_render`（含编译编入的 `src/common/*.h` 双许可部分）与上游模块遵循 **[CC BY-NC-SA 4.0](docs/licenses/CC-BY-NC-SA-4.0.md)**（不叠加附加条款）；`docs/` 文档文字遵循 **CC BY-SA 4.0**；完整第三方声明见 **[THIRD_PARTY_NOTICES.md](docs/licenses/THIRD_PARTY_NOTICES.md)**。
