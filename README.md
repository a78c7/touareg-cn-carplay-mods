<div align="center">

# 途锐 CarPlay 仪表改装包

<p><img align="right" src="docs/img/wechat_reward_card.jpg" alt="微信扫码赞赏（自愿请喝杯咖啡）" width="126">适用于 2019–2023 款中规途锐（15 寸中控大屏 + 12 寸全液晶仪表）<br>一根 U 盘免拆直刷，原车系统免升级，免费开源。</p>

<p>
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest"><b>下载最新版</b></a> ·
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

---

## 装完得到什么

- **15 寸满屏无线 CarPlay**：去掉中控两侧原厂黑边铺满宽屏，解锁原车无线自动连接。
- **12 寸仪表大地图与 52 项实车数据**：苹果、高德、百度地图投进仪表中央（高德、百度车标自动居中），两侧自由搭配 52 项实车数据（含越野罗盘真航向角、倾角与海拔）及路口导航卡。
- **前风挡抬头导航（HUD）**：转向箭头、距离、路名与车道同步投射前风挡（需原车带抬头显示）。
- **手机无线调表与升级**：连着无线 CarPlay 在手机浏览器打开 `http://10.174.189.1:8080`，即可实时调数据框、看行车副屏、换皮肤、离线升级，免开热点、免反复插拔 U 盘。

**按需选装（默认关闭，可在「改装设置」或手机网页一键勾选）**：开机自动关闭自动启停、低速打转向灯联动原厂 360 全景、旋转黑胶唱片音乐皮肤、安卓有线 15 寸满屏百度 CarLife+ 增强与抬头导航、Android Auto 投屏解锁、屏蔽 3 类原厂烦人弹窗（蓝牙登录框 / SIM 仅用于数据 / 众行家主用户提示框）、方向盘语音键短按唤 Siri。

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
  <img src="docs/img/configurator.png" alt="途锐改装设置电脑端界面" width="94%">
  <br>
  <sub>双击 U 盘里的「改装设置」，点右上角「一键选『驾驶推荐全套』」并保存，无需手改任何文件。</sub>
</div>

<br>

1. **准备 U 盘**：准备一个 **32 GB 以内、FAT32 格式** 的 U 盘（新盘通常默认即是，程序顶部会自动核查）。
2. **下载并解压到根目录**：在 **[Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest)** 下载 `touareg-cn-carplay-mods-版本.zip`（别点最底下的 `Source code`），把解压出的 `Data`、`Meta`、`Mods`、`未选模块` 和 `改装设置` **直接放在 U 盘第一层**，不要多套文件夹。
3. **运行「改装设置」并保存（必做）**：双击 U 盘里的 `改装设置（Windows）.exe` 或 `改装设置（Mac）.command`，点 **「一键选『驾驶推荐全套』」**，设一个 6～16 位管理口令后点 **「保存到 U 盘」**。所有模块默认关闭，不保存直接插车不会安装。（首次打开如遇系统拦截：Windows 点「更多信息 → 仍要运行」；Mac 在「系统设置 → 隐私与安全性」点「仍要打开」。）
4. **上车插盘自动完成**：安全弹出 U 盘 → 发动车辆 → 插进**前排扶手箱或中控下方的数据 USB 口**（后排仅充电不可用，勿接转接头或延长线）。等约 10 秒车机自动重启安装，提示移除介质后拔出 U 盘即生效。

> [!IMPORTANT]
> 首次刷「全屏 CarPlay」时，车机黑底白字 `DO NOT PAY FOR THIS SOFTWARE` 画面会因校验 14 MB 原厂皮肤包而**静止停留 1～3 分钟**，属正常现象，期间**千万不要晃动、拔出 U 盘或熄火**。

连上 CarPlay 后，按方向盘右键切到仪表「导航」页即可看到大地图与数据框；想隐藏两侧原厂半透明圆表盘获得全宽视野，在 15 寸中控车机 **「设置 → 组合仪表」** 里关闭即可。如首次刷完中控仍有黑边，在 iPhone CarPlay 设置里「忽略此车」重连一次即可。

---

<a id="常见问题与进阶说明"></a>

<details>
<summary><b>日常操作、高频排障与一键卸载还原</b></summary>

- **方向盘 `OK` 键切换**：未装自定义皮肤时**双击 `OK`** 切原车地图；装有自定义皮肤或黑胶音乐皮肤时**双击 `OK`** 切下一套皮肤、**三击 `OK`** 切原车地图（可在「改装设置」或 `8080` 改为专注切皮肤模式）。
- **一键无损卸载**：打开「改装设置」把要移除的功能点为「卸载」，保存后插车刷一次即可原样还原（卸载「导航上 HUD」会同步卸载依赖它的仪表地图与短按 Siri）。
- **车型差异与安全保护**：俯仰/侧倾角需原车带空气悬架（无空悬自动隐藏不误导）；开机自动关启停与转向联动 360 会自动识别硬件，无对应配置自动跳过；油箱容积默认燃油版 90 L（插混可改 76 L、欧规 75 L）；挡位齿比按 3.0T 标定。连续异常会自动安全切回原车状态，`8080` 网页在车速大于 3 km/h 时自动锁为只读；**行车期间严禁操作车机或手机控制台，车速与告警灯以原车仪表为准**。
- **高频排障**：
  - 插 U 盘没反应：核对 U 盘 ≤ 32 GB、FAT32 格式，且 `Data`、`Meta` 在根目录第一层（日志里的 `Filename too long` 提示可忽略）；
  - 老系统升级 P2878 后有线正常、无线连不上：勾选「升 P2878 无线 5GHz 修复」并手机车机双端忽略重连（[#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)）；
  - 偶发开机停在原车地图：断开重连一次 CarPlay 即可；
  - 改装店刷过车或二手车冲突排查：见 [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)、[#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16) 与 [`docs/07` 冲突排查章节](docs/07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥)。
- **反馈问题附日志**：已装无线控制台在 `http://10.174.189.1:8080` → **日志** 点「下载脱敏诊断包」（`touareg_diag_sanitized.txt`）；未装则在空 U 盘根目录新建 `cluster_logs` 文件夹插车 2 分钟提取。**严禁公开上传本车 `backup/` 原厂备份目录或未脱敏的单文件原始日志。**

</details>

<details>
<summary><b>老用户无线升级、黑胶音乐皮肤、百度 CarLife 与同平台车型</b></summary>

- **老用户免插盘无线升级**：已装 v22.1 及以上无线控制台的车主，在 [Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) 下载 `touareg-ota-版本.tar`，连无线 CarPlay 打开 `http://10.174.189.1:8080` → **运维** → **离线无线升级**（内置官方数字签名防篡改校验，并支持一键回滚上一版）。更早版本请先用 `.zip` 走 U 盘覆盖刷一次（配置自动保留）。
- **黑胶音乐皮肤与自定义皮肤（默认关闭 · 按需开启）**：可在「改装设置」一键选装内置**旋转黑胶唱片音乐皮肤**（`vinyl_music_theme.js`，受车机媒体总线限制歌词约有 0.5 秒延迟），也支持用 AI 写任意风格皮肤并通过 `v23皮肤模板/` 与浏览器沙盒 [`tools/preview/index.html`](tools/preview/index.html) 预览（实车稳锁 30fps 零闪屏）。调好的皮肤欢迎发到 **[讨论区「自制包与皮肤分享」](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/categories/%E8%87%AA%E5%88%B6%E5%8C%85%E4%B8%8E%E7%9A%AE%E8%82%A4%E5%88%86%E4%BA%AB)**（第三方包风险自负）。如需录制 10Hz 行车传感器 CSV，可在「改装设置 → U 盘工具」一键切换为行车记录 U 盘。

<div align="center">
  <img src="docs/img/v23_skin_demo.jpg" alt="内置可选装旋转黑胶唱片音乐皮肤预览（实时歌词、毛玻璃背景与路口导航卡）" width="90%">
  <br>
  <sub>官方可选装双主题 <code>vinyl_music_theme.js</code> 预览（默认关闭，可在「改装设置」一键选装；实车锁 30fps，歌词约有 0.5 秒延迟，最终观感以上车实测为准）。</sub>
</div>

<br>

- **安卓投屏（有线百度 CarLife+ 增强 / Android Auto）**：安卓车主可在「改装设置」勾选「全屏百度 CarLife 增强」（如需风挡抬头箭头同步勾「导航上 HUD」），解锁 1664×736@20fps 15 寸满屏、防崩护盾与蓝牙听歌防抢焦点，与 CarPlay 独立共存（受原厂协议限制仅支持有线 USB，12 寸仪表保持原厂，详见 [`docs/08`](docs/08-全屏百度CarLife增强.md)）；海外版或支持 Android Auto 的安卓机也可按需勾选「Android Auto」模块解锁。
- **欧版与同平台 MH2p 车型**：欧版途锐（如 P2869，参考德国 [Touareg-Freunde 实测帖](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/)）及奥迪、保时捷 PCM 5、宾利、兰博基尼同平台车机运行时会自动跳过国行专属补丁，无线控制台与开发文档可直接复用。

</details>

<details>
<summary><b>手机控制台、系统原理图、无线 SSH、开发者文档与社区致谢</b></summary>

<br>

<div align="center">
  <img src="docs/img/wireless_console.png" alt="途锐 8080 手机无线控制台界面（52 项仪表配置、原车便利增强与行车实时副屏）" width="92%">
  <br>
  <sub>手机无线控制台（<code>http://10.174.189.1:8080</code>）：日常直走无线 CarPlay 局域网接口（<code>bcm0</code>），默认不扫热点、不改防火墙、不常驻 SSH；停车（≤ 3 km/h）可写，行车自动只读。</sub>
</div>

<br>

<div align="center">
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/arch_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/img/arch_light.svg">
  <img src="docs/img/arch_light.svg" alt="途锐 MH2p 车机改装系统原理图" width="96%">
</picture>
</div>

- **按需无线 SSH（`:2012`）**：仅电脑或 AI 助手连车调试时使用——在「改装设置」勾选开启 SSH（本车专属 Ed25519 私钥自动保存至电脑桌面，不留 U 盘），调试时在 `8080` → **网络** 点「临时开启热点 / SSH（30 分钟）」，到期或重启自动关闭（硬件护栏见 [`docs/07` 第 11 节](docs/07-无线控制台与SSH开发.md#11-ai-无线开发边界与车机硬件护栏开发者与-ai-必读)）。

| 开发实战记录（[`docs/01~08`](docs/README.md)） | MH2p 平台参考（[`docs/reference/`](docs/reference/README.md)） | 核心源码目录（[`src/` & `tools/`](src)） |
| :--- | :--- | :--- |
| • [01 调试环境与工具](docs/01-调试环境与工具.md)<br>• [02 CarPlay 导航上 HUD](docs/02-CarPlay导航上HUD.md)<br>• [03 CarPlay 地图上仪表](docs/03-CarPlay地图上仪表.md)<br>• [04 仪表信息框与行车记录](docs/04-仪表信息框.md)<br>• [05 全屏补丁与 U 盘包](docs/05-全屏CarPlay与U盘包.md)<br>• [06 给其他车型的建议](docs/06-给其他车型的建议.md)<br>• [07 无线控制台与 SSH 开发](docs/07-无线控制台与SSH开发.md)<br>• [08 全屏百度 CarLife 增强](docs/08-全屏百度CarLife增强.md) | • [R1 系统结构与防火墙](docs/reference/R1-系统结构与文件位置.md)<br>• [R2 HMI（J9 Java 与 BAP）](docs/reference/R2-HMI-J9-Java.md)<br>• [R3 DSI 车辆数据实测表](docs/reference/R3-车辆数据接口.md)<br>• [R4 显示屏编号与 dmdt](docs/reference/R4-显示系统.md)<br>• [R5 CarPlay / iAP2 双栈](docs/reference/R5-CarPlay与iAP2.md)<br>• [仪表 1920×639 几何规范](docs/reference/CLUSTER_LAYOUT_SPEC.md) | • [`src/hud-java`](src/hud-java)：HMI 插件、52 项遥测、弹窗屏蔽与便利增强<br>• [`src/popup-filter-java`](src/popup-filter-java)：独立装机弹窗过滤过渡壳<br>• [`src/cluster-probe`](src/cluster-probe)：双屏解密与有线钩子<br>• [`src/clusterd`](src/clusterd)：仪表切屏守护与 Seqlock 状态总线<br>• [`src/cl_render`](src/cl_render)：硬解、信息框与 30fps GLES2/QuickJS<br>• [`src/vhpatch`](src/vhpatch)：全屏 CarPlay / CarLife 统一补丁器<br>• [`src/carlife`](src/carlife)：百度 CarLife 探针与补丁构建<br>• [`src/touareg_netd`](src/touareg_netd)：8080 控制台与签名 OTA<br>• [`tools/configurator`](tools/configurator)：本地「改装设置」 |

- **社区致谢**：感谢 [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot)（[#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)）、[massif-01](https://github.com/massif-01)（[#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)）、[sy6904](https://github.com/sy6904)（[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）、[Lovingwatchcat](https://github.com/Lovingwatchcat)（[#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)）实车排障协作，以及上游 [LawPaul/MH2p_SD_ModKit](https://github.com/LawPaul/MH2p_SD_ModKit)、[fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster) & [mh2p-ssh-access](https://github.com/fifthBro/mh2p-ssh-access)、[davecozens/touareg-carplay](https://github.com/davecozens/touareg-carplay)、[luka-dev](https://github.com/luka-dev) 工具链。

</details>

---

## 免费开源与许可声明

本项目完全免费开源，**严禁商用、转售、付费代刷或商业捆绑**；如花钱购得请立即退款。仓库不含任何原厂受版权保护文件，与大众汽车（Volkswagen）、奥迪、保时捷、宾利、兰博基尼、Apple、Google、高德、百度无官方关联，刷机风险与质保影响由使用者自负（Volkswagen、Touareg 为 Volkswagen AG 注册商标；CarPlay 为 Apple Inc. 注册商标）。

独立原创组件遵循 **[PolyForm Noncommercial 1.0.0](LICENSE) + [非商业附加条款](docs/licenses/LICENSE.ADDITIONAL-TERMS.md)**；`src/cl_render/` 及其编译产物 `cl_render`（含编译编入的 `src/common/*.h` 双许可部分）与上游模块遵循 **[CC BY-NC-SA 4.0](docs/licenses/CC-BY-NC-SA-4.0.md)**（不叠加附加条款）；`docs/` 文档文字遵循 **CC BY-SA 4.0**；完整第三方声明见 **[THIRD_PARTY_NOTICES.md](docs/licenses/THIRD_PARTY_NOTICES.md)**。
