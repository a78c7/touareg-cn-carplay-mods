<div align="center">

# 途锐 MH2p 开源全车增强套件

<p><img align="right" src="docs/img/wechat_reward_card.jpg" alt="谢谢老板的香烟" width="126">适用于 2019–2023 款中规途锐（15 寸中控大屏 + 12 寸全液晶仪表）<br><b>Siri 语音控全车</b> · 15 寸满屏无线 CarPlay · 12 寸越野/大字黑胶仪表 · 手机统一「途锐中控」· 一根 U 盘免拆直刷，全套免费开源。</p>

<p>
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest"><b>下载最新版 (v25.4.2)</b></a> ·
  <a href="https://cnb.cool/a78c7/touareg-cn-carplay-mods/-/releases"><b>国内镜像 (CNB)</b></a> ·
  <a href="#能不能装">能不能装</a> ·
  <a href="#4-步安装">4 步安装</a> ·
  <a href="#常见问题与进阶说明">常见问题</a> ·
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/discussions">车友讨论</a> ·
  <a href="#关注与镜像">公众号 a78c7</a> ·
  <a href="docs/README.en.md">English</a> / <a href="docs/README.de.md">Deutsch</a>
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
> **华为 / 安卓车主免盒子投屏推荐（车友独立开源 · 与本套件共存）**  
> 本套件主打苹果 CarPlay 与全车仪表/控车增强；如果你用**小米、OPPO、vivo、三星、荣耀**等安卓机，可以直接刷车友 [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot) 开源的 **[touareg-iccoa（原生 ICCOA CarLink）](https://github.com/luanqibazao0123-bot/touareg-iccoa)**（插线即用，加一根 RTL8761B 蓝牙棒就能无线投屏），用**华为 / 荣耀鸿蒙手机**的可以刷他的 **[touareg-hicar-wired（原生有线华为 HiCar）](https://github.com/luanqibazao0123-bot/touareg-hicar-wired)**（插前排 USB 口直接 60 帧硬解投屏）。两套都免买外接盒子、支持单 U 盘直刷和一键卸载，和本套件及原厂 CarPlay 互不冲突（属第三方独立项目，安装与问题反馈请前往对应仓库）。

---

## 【最新主打】Siri / Apple「家庭」35 配件语音控车

- **开口即控全车（按需选装 · 独占 99 槽）**：连 CarPlay 直接喊 *「嘿 Siri，主驾空调 22 度 / 关闭空调制冷 / 打开主驾按摩 / 氛围灯换冰蓝色 / 切运动模式」*，按原车硬件自动过滤最多 35 个原生 HomeKit 配件（含桥接器与最多 34 个配件：三区空调/独立 A/C 制冷/风速/除雾/空气净化、座椅加热/通风/按摩、方向盘加热、30 色氛围灯、7 种驾驶模式、空悬最高/最低、启停、HUD 与雪地模式）。
- **「查车况」一步直达 + 忘关提醒（100% 纯只读）**：车窗、天窗、车门、后备箱仅做纯只读状态检测（零解锁/升降窗能力），断开 CarPlay 自动存停车快照并在忘关时响铃强提醒；**v25.4.2 新增 3 字快捷指令「查车况」**，按方向盘语音键喊「查车况」一步播报胎压、保养、机油液位和门窗后备箱（免二次对话）。
- **「途锐中控」统一面板与 3 条免 App 快捷指令**：装了 `8080` 无线控制台后，车内 Safari 打开 **`http://touareg.local:8080`**（→「控车」，同时静默保留 `:6001` 兼容未装 `8080` 的车主与快捷指令），可触控全车、**一眼查看机油液位与保养里程/天数卡片**，并一键导入 3 条匿名签名中文快捷指令（**`查车况`** + **`途锐控车`**（原 `途锐全车AI控车` 仍兼容，支持一句多控与 5 种按摩 × 3 档力度）+ **`途锐下车查车快照`**，详见 [`docs/09`](docs/09-Siri与家庭控车.md)）。

<div align="center">
  <img src="docs/img/voice_console.png" alt="途锐 :6001 浅色全车控车面板与免 App 快捷指令下载区" width="620">
  <br>
  <sub>原生 <code>http://touareg.local:6001/</code> 浅色遥控面板（后台静默保留，兼容未装 8080 的车友与快捷指令）；已装 8080 的车友直接用下方统一 <code>http://touareg.local:8080</code> → 「控车」即可（v25.4.2 已补齐机油液位与保养卡片）。</sub>
</div>

---

## 15 寸满屏无线 CarPlay · 12 寸纯黑越野 / 大字黑胶仪表 · 抬头 HUD

- **中控满屏 + 原车无线 + 风挡 HUD**：去掉 15 寸中控两侧原厂黑边并解锁原车无线 CarPlay 自动连接，高德/苹果/百度转向箭头与路口距离直接投上原厂抬头显示。
- **12 寸全液晶大地图、纯黑原厂风格越野仪表与双主题大字皮肤**：内置 52 项实车数据与**纯黑原厂 HUD 风格全屏越野仪表**（**v25.4.2 已完成实车校准**：修复上下坡俯仰角方向、罗盘东西真航向、原厂 GPS 实时海拔及不连 CarPlay 时独立越野体验；切越野/雪地自动弹出，平时按**方向盘上下键直接切皮肤、双击 `OK` 键 0 延迟秒切原车地图**）；支持未连 CarPlay 或切回原车地图时透明叠加左右行车信息框，并可选装 **Ultra 双主题大字皮肤**（全屏大字导航 + 苹果大封面旋转黑胶 56px 歌词，歌词受 iAP2 协议限制约 0.5 秒延迟）。
- **安卓双方案独立共存**：安卓车主可选装有线 15 寸满屏 **百度 CarLife+ 增强**（带防崩护盾与 HUD 转向箭头，详见 [`docs/08`](docs/08-全屏百度CarLife增强.md)）或 **Android Auto** 解锁。

<div align="center">
  <img src="docs/img/offroad_hud_demo.jpg" alt="途锐 12 寸全液晶仪表纯黑原厂 HUD 风格全屏越野仪表实车截屏" width="880">
  <br>
  <sub><b>纯黑原厂风格全屏越野仪表（实车截屏）</b>：波箱/机油温、实车校准后的真实海拔与上下坡俯仰/侧倾、四轮胎压与前轮转角、空气悬挂 5 档高度与目标线；切越野/雪地自动展开，平时按方向盘上下键随时切入。</sub>
</div>

<br>

<div align="center">
  <img src="docs/img/ultra_skin_demo.jpg" alt="Ultra 双主题大字仪表皮肤预览：全屏大字导航版与苹果大封面黑胶音乐版" width="880">
  <br>
  <sub>可选 <code>ultra_dual_theme.js</code> 双主题演示：上为全屏大字导航 + 左右信息框，下为苹果大封面旋转黑胶 + 56px 歌词。</sub>
</div>

---

## 「途锐中控」统一入口 · 每次打火自动关启停 · 低速转向/雷达 360

- **一个入口搞定控车 / 调表 / 升级（支持添加到手机主屏幕）**：连着无线 CarPlay 在手机 Safari 打开 `http://touareg.local:8080`（或 `http://10.174.189.1:8080`），点「分享 → 添加到主屏幕」即可像原生 App 一样全屏打开；顶层精简为 **「控车」「仪表」「设置」** 3 个标签，统一控车、看机油液位/保养与实时行车副屏、调 52 项仪表数据、热切皮肤及在「设置」首行一键导脱敏诊断包（系统/仪表/OTA 车速 > 3 km/h 严格只读锁；经口令鉴权后的车内空调/座椅控车支持行车中副驾正常调节）。
- **原车便利与减烦（默认关闭 · 按需勾选）**：每次打火自动关闭一次自动启停（等红灯启停不误触、不抢手动重开）、低速前进挡打转向灯或前雷达报警自动拉起原厂 360 全景并交由原厂自退（无硬件自动跳过），并可屏蔽蓝牙/SIM/众行家 3 类原厂烦人弹窗及短按语音键直唤 Siri。
- **手机免代理在线一键更新 & 签名离线升级（OTA）**：**v25.4+ 起支持在「设置 → 软件更新」直接在线检查并升级**（国内免代理多节点直连 + 哈希与 Ed25519 双重验签，确认后手机自动下载传给车机，装好停车手动重启），同时保留离线 `.tar` 手动上传与一键回滚，告别反复插拔 U 盘。

<div align="center">
  <img src="docs/img/wireless_console.png" alt="途锐中控 8080 统一入口：左为全车遥控与忘关快照，右为皮肤快切与 52 项仪表配置" width="620">
  <br>
  <sub><code>http://touareg.local:8080</code>「途锐中控」统一入口（3 标签：控车 / 仪表 / 设置）：支持 Safari「添加到主屏幕」像 App 一样全屏使用，直走 CarPlay 局域网，不扫热点、不改防火墙、不常驻 SSH。</sub>
</div>

---

<a id="notice"></a>

## 能不能装

- ✅ **能装**：**2019–2023 款中规改款前途锐 CR**（必须同时带 **MH2p 15 寸中控大屏 + 12 寸全液晶仪表**）。原车任意 P 版系统免升级直刷，不匹配项自动跳过。
- ❌ **不能装**：9.2 寸小屏 + 机械指针的领航（特别）版、2025–2026 款中规改款新途锐、欧版 2024+ 改款、老款二代途锐（7P）。

**装前 4 条注意：**

1. **别去买网传的 2878 整机系统包**：本包支持原车系统直刷；非官方整机系统包有黑屏变砖和暗桩亏电风险（真要升系统只去 4S 店）。不同 P 版与地图表现存在差异（如 [P9832 车友](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7) 反馈苹果/谷歌地图能上仪表、高德/百度未显示）。
2. **高德上仪表需 iPhone 12 及以上 + iOS 17.4+**：这是高德官方硬件限制，旧机型仅中控显示（苹果自带地图 iOS 15.4+ 即可上仪表；看车道线可用百度或苹果地图）。
3. **先拔掉外接无线 CarPlay 盒子**：第三方转换盒大多不转发仪表画面，直接用本包解锁的原车无线或插数据线即可。
4. **改装店刷过车或二手车先看日志**：部分商业改装包留有开机自动还原暗桩，会导致装完仪表不出图或停放亏电（装完打开 U 盘 `Logs/` 即可自动识别，详见下方排障折叠区与 [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)）。

---

<a id="download"></a>

## 4 步安装

<div align="center">
  <img src="docs/img/configurator.png" alt="途锐改装设置电脑端界面（两档预设、Siri/家庭控车选装与原车便利增强卡片）" width="880">
  <br>
  <sub>双击 U 盘里的「改装设置」，顶栏可选「一键选：驾驶推荐全套」或「一键选：满血全功能」，原车便利增强（启停/360）默认关闭按需勾选，无需手改任何文件。</sub>
</div>

<br>

1. **准备全新空白 U 盘**：准备一个 **32 GB 以内、FAT32 格式** 的空白 U 盘（新盘通常默认即是，程序顶部会自动核查；请勿往旧安装盘或行车记录盘上覆盖解压）。
2. **下载并解压到根目录**：在 **[Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest)** 展开 Assets 下载 **`touareg-cn-carplay-mods-v25.4.2.zip`**（别点最底下的 `Source code`），把解压出的全部文件 **直接放在 U 盘第一层**，不要多套文件夹。
   - **防误刷提示**：`v25.4+`（含 `v25.4.2`）解压后初始显示 `__PendingData` 和 `__PendingMeta`（未配置不会误触发刷机），运行下方「改装设置」保存并自检通过后才会自动生成成对的 `Data`、`Meta`（**切勿手动改名**）。
3. **运行「改装设置」并保存（必做）**：双击 U 盘里的 `改装设置（Windows）.exe` 或 `改装设置（Mac）.command`，刚打开时全部模块默认未选，在顶栏按需二选一：
   - **「一键选：驾驶推荐全套」**（稳妥经典）：全屏/无线 CarPlay + 导航上 HUD + 仪表地图 + `8080` 无线控制台（不含 HomeKit 控车，不改动启停/360）；
   - **「一键选：满血全功能」**：在推荐全套基础上叠加 **「Siri / 家庭控车（99 槽）」** 并预置 **Ultra 双主题大字皮肤**（越野仪表自动展开默认开启，启停/360 仍默认关闭，可在页面顶部高亮的 **「原车便利增强」** 按需勾选，或上车后在 `http://touareg.local:8080` → **「设置」** 随时热开关）。
   - 设好 6～16 位 `8080` 管理口令后点右下角 **「保存到 U 盘」**，确认提示保存成功且根目录生成成对的 `Data`、`Meta`（首次打开如遇拦截：Windows 点「更多信息 → 仍要运行」；Mac 在「系统设置 → 隐私与安全性」点「仍要打开」）。
4. **上车插盘自动完成**：安全弹出 U 盘 → 通风处停稳车辆并保持供电 → 插进**前排扶手箱或中控下方的数据 USB 口**（后排仅充电不可用，勿接转接头或延长线）。等约 10 秒车机自动重启安装，**等提示移除介质后再拔盘**，重启后逐项确认生效。

> [!NOTE]
> **老用户免插盘无线升级（已装 `8080` 控制台）**：
> - **已装 `v25.4+`**：连 CarPlay 打开 `http://touareg.local:8080` → **「设置 → 软件更新」**，手机自动国内直连下载并传给车机（默认正式版，测试版自选），完成后停车手动重启；已完整装有 Siri / 家庭控车的车辆可用扩展包 `touareg-ota-plus-v25.4.2.tar` 补齐更新。
> - **已装 `v22.1–v25.3`**：在 [Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) 下载官方签名兼容包 `touareg-ota-v25.4.2.tar`，在「设置 → 无线升级 (OTA)」或旧版「运维」手动上传并停车重启（重启后即可使用新版在线更新或再上传扩展包补齐控车）。首次装、增删模块或更新 CarLife / 电脑工具请走上方完整 `.zip`。

> [!IMPORTANT]
> 首次刷「全屏 CarPlay」时，车机黑底白字 `DO NOT PAY FOR THIS SOFTWARE` 画面会因校验 14 MB 原厂皮肤包而**静止停留 1～3 分钟**，属正常现象，期间**千万不要晃动、拔出 U 盘或熄火**。

连上 CarPlay 后，按方向盘右键切到仪表「导航」页即可看到大地图与数据框；想隐藏两侧原厂半透明圆表盘获得全宽视野，在 15 寸中控车机 **「设置 → 组合仪表」** 里关闭即可。如首次刷完中控仍有黑边，在 iPhone CarPlay 设置里「忽略此车」重连一次即可。

> [!TIP]
> **遇到问题怎么办？（最快 10 秒解决）**  
> 装车、调设置、配 Siri 或改皮肤有任何疑问，不用翻文档也不用干等回复——直接把下面这句话发给豆包、DeepSeek、ChatGPT 等任意 AI 就能解答（装车报错可附上脱敏后的相关日志片段，**切勿上传私钥、口令、`backup/` 或含个人隐私的原始文件**）：
>
> `请先看这个项目：https://github.com/a78c7/touareg-cn-carplay-mods ，直接帮我解决：[这里写你的问题]`
>
> （如果用电脑 AI 工具，直接把解压后的文件夹丢给它问就行；AI 搞不定再来 GitHub 或 [CNB 国内镜像](https://cnb.cool/a78c7/touareg-cn-carplay-mods/-/issues) 提 Issue 并附上脱敏诊断片段。）

<a id="关注与镜像"></a>

> [!NOTE]
> **国内高速镜像与微信公众号**  
> - **国内直连镜像**：访问 GitHub 不便的车友，可直接从 **[CNB 国内镜像](https://cnb.cool/a78c7/touareg-cn-carplay-mods)** 浏览文档、下载 **[Releases 安装包](https://cnb.cool/a78c7/touareg-cn-carplay-mods/-/releases)** 或直接提交 **[CNB Issue](https://cnb.cool/a78c7/touareg-cn-carplay-mods/-/issues)**（代码与发版包自动同步，两边 Issue 均会定期巡检回复）。  
> - **微信公众号 `a78c7`**：后续发版日志、功能演示和图文使用说明也会同步发布在微信公众号搜索 **`a78c7`**，用着顺手欢迎转给身边途锐车友。

---

<a id="help"></a>
<a id="常见问题与进阶说明"></a>

<details>
<summary><b>功能与开关入口速查表</b></summary>

<br>

| 功能 | 默认状态 | 电脑端「改装设置」精确入口 | 手机 `8080` / `:6001` 精确入口 |
| :--- | :---: | :--- | :--- |
| **Siri / 家庭 35 配件控车** | 默认关闭 | `① 选装功能` → **Siri / 家庭控车**（或顶栏点 **「一键选：满血全功能」**） | 装/卸走 U 盘配置器；刷完在 iPhone「家庭」新建 **「途锐」** 配对 `TouaregAC`（`202-61-129`），Safari 开 **`http://touareg.local:8080`** → **「控车」**（未装 8080 时开 `:6001`）遥控、看机油液位/保养并下 3 条快捷指令 |
| **越野仪表 / Ultra 大字 / 黑胶皮肤** | 越野自动展开默认开<br>皮肤引擎按需开 | `② 仪表盘与皮肤` → **仪表皮肤预设 & 自定义皮肤** 下拉选择、越野自动弹出 & 无流待机皮肤（点「满血全功能」自动预置 Ultra 皮肤） | `http://touareg.local:8080` → **仪表** 切换皮肤或上传 `.js` 热试跑/固化；**设置** 开关 `越野模式自动展开越野仪表` / `无地图流待机皮肤` |
| **原车地图透明叠加信息框** | 默认关闭 | `② 仪表盘与皮肤` → 勾选 `原车地图叠加信息框`（可选叠加 `切回原车地图时继续保留信息框`） | `http://touareg.local:8080` → **设置** → 勾选 `原车地图叠加信息框` / `切回原车地图继续叠加` |
| **每次打火自动关闭自动启停** | 默认关闭 | `① 选装功能`（或 `② 仪表盘与皮肤`）→ **原车便利增强** → `开机/打火自动关闭自动启停` | `http://touareg.local:8080` → **设置** → `自动关闭自动启停` |
| **低速转向 & 雷达联动原厂 360** | 默认关闭 | `① 选装功能`（或 `② 仪表盘与皮肤`）→ **原车便利增强** → `低速转向联动原厂 360` / `雷达近距自动弹 360` | `http://touareg.local:8080` → **设置** → `低速转向联动 360` / `雷达近距自动弹 360` |
| **方向盘按键手势（已统一）** | 默认开启<br>（零开关） | 方向盘**上下键（▲/▼）= 直接切皮肤**，**双击 `OK` = 0 延迟切原车地图**（自动越野下退出越野） | 切回原车地图后方向盘上下键自动恢复原车地图缩放（开原车地图叠加时切回可能约 1.5–2 秒） |
| **蓝牙 / SIM / 众行家弹窗屏蔽** | 默认关闭 | `① 选装功能` → 勾选蓝牙/SIM 弹窗屏蔽模块 | 众行家主用户提示框：`http://touareg.local:8080` → **设置** → `屏蔽众行家主用户弹窗` |
| **在线/离线无线升级（OTA）与诊断** | 装 `8080` 即用 | `① 选装功能` → 勾选「手机无线控制台」（两档预设均已自动包含） | `http://touareg.local:8080` → **设置** → 首行一键下**脱敏诊断包**；**软件更新**在线一键升或手动传兼容包/扩展包（旧版在「运维」，回滚与临时 SSH 在底部折叠区「高级与排障」） |

</details>

<details>
<summary><b>日常操作、Siri 独立家庭配对避坑、高频排障与一键卸载</b></summary>

- **Siri / Apple「家庭」配对置顶避坑（强烈建议 · 详见 [`docs/09`](docs/09-Siri与家庭控车.md)）**：
  - 请先在 iPhone「家庭」App 右上角 `+` → **「添加家庭」**，**专门新建一个名为「途锐」的独立家庭**，再切到「途锐」家庭里点 `+` →「添加配件」→「更多选项...」→ 选中 `TouaregAC` →「仍然添加」→ 输入配对码 **`202-61-129`**，**不要直接加进平时的「我的家」**。这样离车后「我的家」不会被 35 个灰色「未响应」配件刷屏；同时 Apple Siri 原生支持**跨家庭语音识别**，上车连 CarPlay 直接喊 Siri 无需切换家庭即可控车。
  - **统一网页遥控、3 条快捷指令与安全边界**：连 CarPlay 后在 Safari 打开 **`http://touareg.local:8080`**（→「控车」，未装 `8080` 时仍可直连 **`http://touareg.local:6001/`**）可触控全车、查看机油液位/保养并一键下载 **`查车况`**、**`途锐控车`**（原 `途锐全车AI控车` 仍兼容）与 **`途锐下车查车快照`**（亦可在发布包 `iPhone快捷指令/` AirDrop 导入）。车窗/天窗/车门/后备箱 100% **纯只读忘关检测**（零解锁/升降窗能力，数据可能不全请停车确认实车）；仅车机私有 CarPlay 链路可达，非 Apple MFi 官方认证配件；空悬/驾驶模式行车限速由代码护栏与原车 ECU 双重负责，行车切勿分心操作。
- **方向盘按键与内置越野 / 自定义皮肤**：在 CarPlay 仪表在位时，**方向盘上下键（▲/▼）直接切皮肤**（含内置纯黑原厂风格越野仪表、Ultra 大字皮肤与黑胶皮肤），**双击 `OK` 键 0 延迟秒切原车地图**（自动越野页下双击退出越野；切回原车地图后上下键自动恢复原车缩放）。支持通过 `v23皮肤模板/` 与 [`tools/preview/index.html`](tools/preview/index.html) 自制 30fps 皮肤并分享到 **[讨论区「自制包与皮肤分享」](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/categories/%E8%87%AA%E5%88%B6%E5%8C%85%E4%B8%8E%E7%9A%AE%E8%82%A4%E5%88%86%E4%BA%AB)**（只加载可信脚本，第三方包风险自负）；10Hz 传感器 CSV 录制可在「改装设置 → ④ U 盘工具」用专用记录盘切换（确认根目录无 `Data`/`Meta`）。
- **免插盘无线升级（OTA）与一键无损卸载**：
  - `v25.4+` 直接在 `8080 → 设置 → 软件更新` 手机免代理在线升级（支持 Ed25519 签名校验 + 一键回滚）；`v22.1–v25.3` 先手动上传 `touareg-ota-v25.4.2.tar` 并重启，完整装有 Siri / 家庭控车的可再用 `touareg-ota-plus-v25.4.2.tar` 补齐更新；更早版本或首次选装/增删功能请下载 `.zip` 走 U 盘配置器刷一次。
  - 打开「改装设置」把要移除的功能点为「卸载」，核对联动项保存后插车刷一次即可原样还原（卸载「导航上 HUD」会同步卸载依赖它的仪表地图、短按 Siri 与部分弹窗过滤；**`v25.4+` 卸载 99 槽位「Siri / 家庭控车」默认保留家庭配对**，转让车辆前请先按 [`docs/09`](docs/09-Siri与家庭控车.md) 解除配对；卸载控制台会丢失升级备份）。
- **车型差异、安卓投屏与欧版同平台**：
  - 俯仰/侧倾角需原车带空气悬架（无空悬自动隐藏）；自动关启停与转向/雷达 360 自动识别硬件，无对应配置自动跳过；油箱容积默认 90 L（插混可改 76 L、欧规 75 L）；挡位齿比按 3.0T 标定。连续异常自动安全切回原车状态，`8080` 车速 > 3 km/h 自动只读；**行车期间严禁操作车机或手机控制台，车速与告警灯以原车仪表为准**。
  - 安卓有线满屏百度 CarLife+ 增强（`1664×736@20fps` + 防崩护盾 + 蓝牙防抢焦点 + 可选 HUD，仪表保持原厂，详见 [`docs/08`](docs/08-全屏百度CarLife增强.md)）与 Android Auto 解锁均与 CarPlay 独立共存；欧版途锐（如 P2869，见 [Touareg-Freunde 实测帖](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/)）及奥迪、保时捷 PCM 5、宾利、兰博基尼同平台 MH2p 车机自动跳过国行专属补丁（详见 [`docs/06`](docs/06-给其他车型的建议.md)）。
- **高频排障与反馈日志**：
  - 只提示有更新、没重启、日志为空：核对前排 USB 数据口、≤ 32 GB FAT32、U 盘根目录第一层及是否点击「保存到 U 盘」生成成对 `Data`/`Meta`（日志里的 `Filename too long` 可忽略，类似见 [#33](https://github.com/a78c7/touareg-cn-carplay-mods/issues/33)、[#40](https://github.com/a78c7/touareg-cn-carplay-mods/issues/40)）；
  - 升 P2878 后有线正常、无线连不上：勾选「升 P2878 无线 5GHz 修复」并手机车机双端忽略重连（[#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)）；仪表遮挡或箭头异常见 [#44](https://github.com/a78c7/touareg-cn-carplay-mods/issues/44)；
  - 偶发开机停在原车地图：断开重连一次 CarPlay 即可；改装店刷过车/二手车冲突见 [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)、[#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16) 与 [`docs/07` 冲突排查](docs/07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥)；
  - 反馈请导 **`v25.4+` `8080 → 设置` 首行**的脱敏诊断包（`touareg_diag_sanitized.txt`；v25.3 在 `设置 → 高级与排障`，更早版本在 `日志`），未装控制台则在另一只空 FAT32 盘根目录建 `cluster_logs` 文件夹插车 2 分钟提取。**发资料前请再次检查并删去姓名、位置、路名、车架号与语音原文；严禁公开上传私钥、口令、本车 `backup/` 原厂备份、未脱敏原始日志或整个 U 盘。**

</details>

<details>
<summary><b>8080 设置与 OTA 页、系统原理图、无线 SSH、开发者文档与社区致谢</b></summary>

<br>

<div align="center">
  <img src="docs/img/wireless_console_ops.png" alt="途锐中控 8080 设置页：原车便利增强、越野仪表、原车地图叠加与签名离线 OTA" width="620">
  <br>
  <sub><code>8080 → 设置</code> 页：实时热开关启停 / 转向与雷达 360 / 越野仪表 / 原车地图叠加，一键在线/离线签名 OTA 升级，工程项整齐折叠在底部「高级与排障」（<a href="docs/img/console_settings_preview.png">查看新版设置页预览</a>）。</sub>
</div>

<br>

<div align="center">
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/arch_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/img/arch_light.svg">
  <img src="docs/img/arch_light.svg" alt="途锐 MH2p 开源全车增强套件系统原理图（含 97/98/99 三槽位与 HomeKit 控车链路）" width="92%">
</picture>
</div>

- **完整更新日志**：详见 [`docs/RELEASE_NOTES.md`](docs/RELEASE_NOTES.md)。
- **按需无线 SSH（`:2012`）**：仅电脑或 AI 助手连车调试时使用——在「改装设置」勾选开启 SSH（本车专属 Ed25519 私钥自动保存至电脑桌面，不留 U 盘），调试时在 `8080 → 设置 → 高级与排障` 点「临时开启热点 / SSH（30 分钟）」，到期或重启自动关闭（硬件护栏见 [`docs/07` 第 11 节](docs/07-无线控制台与SSH开发.md#11-ai-无线开发边界与车机硬件护栏开发者与-ai-必读)）。

| 开发实战记录（[`docs/01~09`](docs/README.md)） | MH2p 平台参考（[`docs/reference/`](docs/reference/README.md)） | 核心源码目录（[`src/` & `tools/`](src)） |
| :--- | :--- | :--- |
| • [01 调试环境与工具](docs/01-调试环境与工具.md)<br>• [02 CarPlay 导航上 HUD](docs/02-CarPlay导航上HUD.md)<br>• [03 CarPlay 地图上仪表](docs/03-CarPlay地图上仪表.md)<br>• [04 仪表信息框与行车记录](docs/04-仪表信息框.md)<br>• [05 全屏补丁与 U 盘包](docs/05-全屏CarPlay与U盘包.md)<br>• [06 给其他车型的建议](docs/06-给其他车型的建议.md)<br>• [07 无线控制台与 SSH 开发](docs/07-无线控制台与SSH开发.md)<br>• [08 全屏百度 CarLife 增强](docs/08-全屏百度CarLife增强.md)<br>• [09 Siri 与家庭控车](docs/09-Siri与家庭控车.md) | • [R1 系统结构与防火墙](docs/reference/R1-系统结构与文件位置.md)<br>• [R2 HMI（J9 Java 与 BAP）](docs/reference/R2-HMI-J9-Java.md)<br>• [R3 车辆数据接口实测表](docs/reference/R3-车辆数据接口.md)<br>• [R4 显示屏编号与 dmdt](docs/reference/R4-显示系统.md)<br>• [R5 CarPlay / iAP2 双栈](docs/reference/R5-CarPlay与iAP2.md)<br>• [仪表 1920×639 几何规范](docs/reference/CLUSTER_LAYOUT_SPEC.md) | • [`src/hud-java`](src/hud-java)：HMI 插件、52 项遥测、弹窗屏蔽与便利增强<br>• [`src/popup-filter-java`](src/popup-filter-java)：独立装机弹窗过滤过渡壳<br>• [`src/voice-climate`](src/voice-climate)：99 槽位 Siri/HomeKit 35 项控车与忘关检测<br>• [`src/cluster-probe`](src/cluster-probe)：双屏解密与有线钩子<br>• [`src/clusterd`](src/clusterd)：仪表切屏守护与 Seqlock 状态总线<br>• [`src/cl_render`](src/cl_render)：硬解、信息框与 30fps GLES2/QuickJS<br>• [`src/vhpatch`](src/vhpatch)：全屏 CarPlay / CarLife 统一补丁器<br>• [`src/carlife`](src/carlife)：百度 CarLife 探针与补丁构建<br>• [`src/touareg_netd`](src/touareg_netd)：8080 控制台与在线/签名 OTA<br>• [`tools/configurator`](tools/configurator)：本地「改装设置」 |

- **社区致谢**：感谢 [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot)（[#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)）、[massif-01](https://github.com/massif-01)（[#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)）、[sy6904](https://github.com/sy6904)（[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）、[Lovingwatchcat](https://github.com/Lovingwatchcat)（[#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)）实车排障协作，以及上游 [LawPaul/MH2p_SD_ModKit](https://github.com/LawPaul/MH2p_SD_ModKit)、[fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster) & [mh2p-ssh-access](https://github.com/fifthBro/mh2p-ssh-access)、[davecozens/touareg-carplay](https://github.com/davecozens/touareg-carplay)、[luka-dev](https://github.com/luka-dev) 工具链。

</details>

---

<a id="sister-project"></a>

## 姊妹项目：OBD BLE Blackbox（零耗电行车体检黑匣子）

如果你手里有闲置安卓机和蓝牙 OBD 盒子（如 Vgate vLinker MC+），想在不刷车机、**100% 纯只读不写 ECU** 的前提下，补齐车机仪表读不到的发动机与变速箱底层数据（涡轮增压、高负荷点火退角、中冷进气温/三元排温、高压油轨、故障码与 12V 电瓶长期衰减趋势），可以搭配同作者独立开源的 **[a78c7/obd-ble-blackbox](https://github.com/a78c7/obd-ble-blackbox)**（通用不限车型，上车 3～5 秒蓝牙芯片硬件级自动唤醒开录，离车彻底退出零耗电，支持纯本地 CSV 导出、Python 自动体检绘图或对接私有云看板）。

<details>
<summary><b>展开查看行车体检与驾驶舱效果图（3 张 · 脱敏模拟数据演示）</b></summary>

<br>

<div align="center">
  <img src="docs/img/obd_blackbox_overview.jpg" alt="OBD 行车体检总览看板：健康分圆环、动力峰值与跨行程健康趋势（脱敏模拟演示）" width="780">
  <br>
  <sub><b>总览体检与长期趋势</b>：健康分与大白话点评、动力峰值卡片、长期燃油修正（±5% 黄金区）及纯只读 ECU/TCU 状态。</sub>
</div>

<br>

<div align="center">
  <img src="docs/img/obd_blackbox_dyno.jpg" alt="OBD 行程档案与虚拟马力机 Virtual Dyno 曲线及高光加速段（脱敏模拟演示）" width="780">
  <br>
  <sub><b>行程档案 & 虚拟马力机（Virtual Dyno）</b>：按转速自动绘制净马力/扭矩/增压曲线，并自动抠出大油门高光加速段。</sub>
</div>

<br>

<div align="center">
  <img src="docs/img/obd_blackbox_deep.jpg" alt="OBD 4 组时间轴联动深潜诊断波形：动力增压、点火空燃比、进排温散热、油轨燃油修正（脱敏模拟演示）" width="780">
  <br>
  <sub><b>4 组时间轴同步深潜诊断</b>：动力/增压、点火提前角/宽域空燃比（λ）、中冷进气温/真实水温/三元排温、高压油轨与长短期燃油修正联动缩放。</sub>
</div>

<br>

> *说明：以上 3 张为搭配 `obd-ble-blackbox` 采集数据构建的浅色 Web 驾驶舱脱敏模拟效果图（不含任何实车隐私与真实时间信息）；开源仓库本身开箱即带 Android 零耗电录数 App、免服务器纯本地模式、零依赖 Python 体检绘图工具（`analyze_obd.py` / `trend_obd.py`）与私有云接收端，详见 [a78c7/obd-ble-blackbox](https://github.com/a78c7/obd-ble-blackbox)。*

</details>

---

<a id="免费开源与许可声明"></a>

## 免费开源与许可声明

本项目完全免费开源，**严禁商用、转售、付费代刷或商业捆绑**；如花钱购得请立即退款。仓库不含任何原厂受版权保护文件，与大众汽车（Volkswagen）、奥迪、保时捷、宾利、兰博基尼、Apple、Google、高德、百度无官方关联，刷机风险与质保影响由使用者自负（Volkswagen、Touareg 为 Volkswagen AG 注册商标；CarPlay、HomeKit、Siri 为 Apple Inc. 注册商标，HomeKit 桥接模块 `vw_homekit` 为独立非商业 HAP-IP 实现，非 Apple MFi 官方认证配件）。

独立原创组件遵循 **[PolyForm Noncommercial 1.0.0](LICENSE) + [非商业附加条款](docs/licenses/LICENSE.ADDITIONAL-TERMS.md)**；`src/cl_render/` 及其编译产物 `cl_render`（含编译编入的 `src/common/*.h` 双许可部分）与上游模块遵循 **[CC BY-NC-SA 4.0](docs/licenses/CC-BY-NC-SA-4.0.md)**（不叠加附加条款）；`docs/` 文档文字遵循 **CC BY-SA 4.0**；完整第三方声明见 **[THIRD_PARTY_NOTICES.md](docs/licenses/THIRD_PARTY_NOTICES.md)**。
