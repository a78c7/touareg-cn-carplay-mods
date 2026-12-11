<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/hero_banner_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/img/hero_banner_light.svg">
  <img src="docs/img/hero_banner.svg" alt="途锐 CarPlay 仪表改装包" width="340">
</picture>

# 途锐 CarPlay 仪表改装包

适用于 2019–2023 款中规途锐（15 寸中控 + 12 寸全液晶仪表）。一根 U 盘免拆直刷，原车系统免升级。

<p>
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest"><b>下载最新版</b></a> ·
  <a href="#能不能装与装前红线">能不能装</a> ·
  <a href="#4-步安装">4 步安装</a> ·
  <a href="#常见问题与进阶说明">常见问题</a> ·
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/discussions">车友讨论</a> ·
  <a href="RELEASE_NOTES.md">更新日志</a> ·
  <a href="README.en.md">English</a> ·
  <a href="README.de.md">Deutsch</a>
</p>

<p><a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/downloads.svg" alt="累计下载"></a>&nbsp;&nbsp;<a href="https://github.com/a78c7/touareg-cn-carplay-mods/stargazers"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/stars.svg" alt="累计标星"></a>&nbsp;&nbsp;<a href="https://touareg-likes.pages.dev/like"><img src="https://touareg-likes.pages.dev/badge.svg" alt="点个赞（免登录）"></a></p>

<p><a href="#支持作者"><img src="docs/img/badges/sponsor.svg" alt="微信赞赏：自愿请喝杯咖啡"></a></p>

</div>

<div align="center">
  <img src="docs/img/cluster.png" alt="途锐 12 寸全液晶仪表 CarPlay 大地图、行车数据与路口导航卡实测布局" width="94%">
  <br>
  <sub>12 寸全液晶仪表实测布局：CarPlay 地图自动居中，左右对称显示实时行车数据与路口导航卡。</sub>
</div>

---

## 装完得到什么

- **15 寸满屏无线 CarPlay**：去掉中控两侧原厂黑边铺满宽屏，解锁原车无线自动连接。
- **12 寸仪表大地图与行车数据**：苹果、高德、百度地图投进仪表中央（高德车标自动居中），两侧自由搭配 51 项实车数据、路口导航卡，并支持按需开启自定义皮肤。
- **前风挡抬头导航（HUD）**：转向箭头、距离与路名同步投射前风挡（需原车带抬头显示）。
- **手机无线调表与升级**：连着无线 CarPlay 即可在手机浏览器打开 `http://10.174.189.1:8080` 调数据、换皮肤、离线升级，免开热点、免反复插拔 U 盘。

按需选装：安卓有线 **15 寸满屏百度 CarLife+ 增强与抬头导航**（与 CarPlay 独立共存）、屏蔽蓝牙登录框与「SIM 仅用于数据」弹窗、方向盘语音键短按唤 Siri。

---

<a id="notice"></a>

## 能不能装与装前红线

- **能装**：**2019–2023 款中规改款前途锐**，须同时具备 **15 寸中控大屏 + 12 寸全液晶仪表**。原车任何 `P` 版固件免升级直刷，不匹配项自动安全跳过。
- **不能装**：9.2 寸小屏 + 机械指针仪表的**领航（特别）版**、**2025–2026 款中规改款新途锐**、欧版 2024+ 改款及老款二代途锐（7P）。

**装前 4 条硬门槛：**

1. **原车直刷，别买网传 `2878` 整机系统包**：无需提前升系统；闲鱼等渠道的非官方整机系统包有黑屏变砖与后台暗桩漏电风险（确需升系统只去 4S 店）。
2. **高德上仪表需 iPhone 12 及以上 + iOS 17.4+**：高德官方第二屏硬件门槛，旧机型仅中控显示（苹果自带地图 `iOS 15.4+` 即可上仪表；高德暂不下发车道线，看车道可用百度或苹果地图）。
3. **拔掉外接无线 CarPlay 转换盒**：第三方转换盒普遍不转发仪表第二屏画面，请直接用本包解锁的原车无线或插数据线。
4. **改装店刷过车或二手车**：部分商业改装包留有开机自动还原程序，会导致刷完仪表不出图甚至停放亏电；装完打开 U 盘 `Logs/` 即可自动识别（排查见 [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10) 与 [`docs/07`](docs/07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥)）。

---

## 4 步安装

<div align="center">
  <img src="docs/img/configurator.png" alt="途锐改装设置电脑端界面" width="94%">
  <br>
  <sub>双击 U 盘里的「改装设置」，点右上角「一键选『驾驶推荐全套』」并保存，无需手改任何文件。</sub>
</div>

<br>

1. **准备 U 盘**：准备一个 **32 GB 以内、FAT32 格式** 的 U 盘（新盘通常默认即是，「改装设置」顶部也会自动核查）。
2. **下载并解压到根目录**：前往 **[Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest)** 下载 **`touareg-cn-carplay-mods-版本.zip`**（勿点底部的 `Source code`），把解压出的 `Data`、`Meta`、`Mods`、`未选模块` 和 `改装设置` **直接放在 U 盘第一层**，不要多套文件夹。
3. **运行「改装设置」保存（必做）**：双击 U 盘里的 `改装设置（Windows）.exe` 或 `改装设置（Mac）.command`，点 **「一键选『驾驶推荐全套』」**，设一个 6～16 位管理口令后点 **「保存到 U 盘」**。（所有模块默认关闭，不保存直接插车不会安装；首次打开如遇未签名拦截，Windows 点「更多信息 → 仍要运行」，Mac 在「系统设置 → 隐私与安全性」点「仍要打开」。）
4. **上车插盘自动完成**：安全弹出 U 盘 → **发动车辆** → 插进**前排扶手箱或中控下方数据 USB 口**（后排仅充电不可用，勿接集线器或延长线）。等约 10 秒车机自动重启安装（全程数分钟，期间勿操作），提示移除介质后拔出 U 盘即生效。

连上 CarPlay 后，按方向盘右键切到仪表「导航」页即可完整显示大地图与数据框；如需隐藏两侧半透明方框/圆表盘获得全宽铺满视野，请在 15 寸中控车机 **「设置 → 组合仪表」** 中关闭/隐藏。如首次刷完中控仍有黑边，在 iPhone CarPlay 设置里「忽略此车」重连一次即可。

---

<a id="常见问题与进阶说明"></a>

<details>
<summary><b>日常操作、排障与一键卸载还原</b></summary>

- **方向盘 `OK` 键切换**：内置智能切换——未装自定义皮肤时**双击 `OK`** 切原车地图；装有自定义皮肤时**双击 `OK`** 切下一套皮肤、**三击 `OK`** 切原车地图（可在配置器或 `8080` 改为专注切皮肤模式）。
- **一键无损卸载**：打开「改装设置」把要移除的功能点为 **「卸载」**，保存后插车刷一次即可原样还原（卸载「导航上 HUD」会同步卸载依赖它的仪表地图与短按 Siri）。
- **硬件差异与安全保护**：俯仰/侧倾角需原车带空气悬架（插混 eHybrid 无此上报）；油箱容积默认燃油版 `90 L`（插混可在配置器改为 `76 L`、欧规 `75 L`）；挡位齿比按 3.0T 标定。运行时守护进程在内存计数执行 3 次崩溃自动熔断退回原车，`8080` 控制台在车速 `> 3 km/h` 时自动锁为只读；行车期间严禁操作车机或控制台，车速与告警灯以原车仪表为准。
- **高频排障**：插 U 盘无反应请核对 `≤ 32 GB FAT32` 且 `Data`/`Meta` 在根目录第一层（`_ModKit_Update.log` 中的 `Filename too long` 可忽略）；老固件（如 `P9832`）升 `P2878` 后有线正常无线连不上，勾选「升 P2878 无线 5GHz 修复」并双端重连（[#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)）；偶发开机停在原车地图，断开重连一次 CarPlay 即可。
- **反馈附日志**：已装无线控制台在 `http://10.174.189.1:8080` → **日志** 导出自动脱敏的 `touareg_diag_sanitized.txt`；未装则在 U 盘根目录新建 `cluster_logs` 文件夹插车 2 分钟提取。**严禁公开上传本车 `backup/` 原厂备份目录。**

</details>

<details>
<summary><b>老用户无线升级、自定义皮肤与有线百度 CarLife</b></summary>

- **老用户无线升级（免插 U 盘）**：已装 `v22.1+` 无线控制台的车主，在 [Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) 下载 **`touareg-ota-版本.tar`**，连无线 CarPlay 打开 `http://10.174.189.1:8080` → **运维** → **离线无线升级**（校验官方 Ed25519 签名，支持一键回滚）。`v22.01` 及更早版本请先用 `.zip` 走 U 盘覆盖刷一次（原有配置自动保留）。
- **自定义仪表皮肤（默认关闭 · 按需开启）**：安装包内附 `v23皮肤模板/` 与浏览器离线预览沙盒 [`tools/preview/index.html`](tools/preview/index.html)（实车默认稳锁 `30fps` 零闪屏），支持用 AI 编写多皮肤并在「改装设置」或 `8080` 导入，调好的皮肤欢迎发到 **[讨论区「自制包与皮肤分享」](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/categories/%E8%87%AA%E5%88%B6%E5%8C%85%E4%B8%8E%E7%9A%AE%E8%82%A4%E5%88%86%E4%BA%AB)**（第三方包刷入风险自负）。如需录制 10Hz 传感器 CSV，可在「改装设置 → U 盘工具」一键切换为行车记录 U 盘。

<div align="center">
  <img src="docs/img/v23_skin_demo.jpg" alt="v23 自定义皮肤引擎官方范例（苹果毛玻璃音乐封面与实时歌词）" width="90%">
  <br>
  <sub>官方内置范例 <code>apple_music_demo.js</code>（浏览器沙盒预览效果，默认关闭，按需导入开启；实车锁 30fps，最终观感以上车实测为准）。</sub>
</div>

<br>

- **有线百度 CarLife+ 增强**：安卓车主在「改装设置」勾选「全屏百度 CarLife 增强」（需挡风抬头箭头同步勾「导航上 HUD」），解锁 `1664×736@20fps` 15 寸满屏、防崩护盾与蓝牙听歌防抢焦点；受原厂协议限制仅支持有线 USB，12 寸仪表保持原厂（详见 [`docs/08`](docs/08-全屏百度CarLife增强.md)）。
- **欧版与同平台 MH2p 车型**：欧版途锐（如 `P2869`，参考德国 [Touareg-Freunde 实测帖](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/)）及奥迪、保时捷 PCM 5、宾利、兰博基尼同平台车机运行时会自动安全跳过国行专属补丁，无线控制台与开发文档可直接复用。

</details>

<details>
<summary><b>系统原理图、无线 SSH、开发者文档与社区致谢</b></summary>

<br>

<div align="center">
  <img src="docs/img/wireless_console.png" alt="途锐 8080 手机无线控制台界面" width="92%">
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

- **按需无线 SSH（`:2012`）**：仅在电脑或 AI 助手连车调试时使用——在「改装设置」勾选开启 SSH（本车专属 Ed25519 私钥自动保存至电脑桌面，不留 U 盘），调试时在 `8080` → **网络** 点「临时开启热点 / SSH（30 分钟）」，到期或重启自动关闭（硬件护栏见 [`docs/07` 第 11 节](docs/07-无线控制台与SSH开发.md#11-ai-无线开发边界与车机硬件护栏开发者与-ai-必读)）。

| 开发实战记录（[`docs/01~08`](docs/README.md)） | MH2p 平台参考（[`docs/reference/`](docs/reference/README.md)） | 核心源码目录（[`src/` & `tools/`](src)） |
| :--- | :--- | :--- |
| • [01 调试环境与工具](docs/01-调试环境与工具.md)<br>• [02 CarPlay 导航上 HUD](docs/02-CarPlay导航上HUD.md)<br>• [03 CarPlay 地图上仪表](docs/03-CarPlay地图上仪表.md)<br>• [04 仪表信息框与行车记录](docs/04-仪表信息框.md)<br>• [05 全屏补丁与 U 盘包](docs/05-全屏CarPlay与U盘包.md)<br>• [06 给其他车型的建议](docs/06-给其他车型的建议.md)<br>• [07 无线控制台与 SSH 开发](docs/07-无线控制台与SSH开发.md)<br>• [08 全屏百度 CarLife 增强](docs/08-全屏百度CarLife增强.md) | • [R1 系统结构与防火墙](docs/reference/R1-系统结构与文件位置.md)<br>• [R2 HMI（J9 Java 与 BAP）](docs/reference/R2-HMI-J9-Java.md)<br>• [R3 DSI 车辆数据实测表](docs/reference/R3-车辆数据接口.md)<br>• [R4 显示屏编号与 dmdt](docs/reference/R4-显示系统.md)<br>• [R5 CarPlay / iAP2 双栈](docs/reference/R5-CarPlay与iAP2.md)<br>• [仪表 1920×639 几何规范](docs/reference/CLUSTER_LAYOUT_SPEC.md) | • [`src/hud-java`](src/hud-java)：HMI 插件与 51 项遥测<br>• [`src/popup-filter-java`](src/popup-filter-java)：Bundle 98 弹窗过滤<br>• [`src/cluster-probe`](src/cluster-probe)：双屏解密与有线钩子<br>• [`src/clusterd`](src/clusterd)：仪表切屏守护<br>• [`src/cl_render`](src/cl_render)：硬解、信息框与 GLES2/QuickJS<br>• [`src/vhpatch`](src/vhpatch)：全屏 CarPlay 就地补丁器<br>• [`src/carlife`](src/carlife)：百度 CarLife 探针与补丁器<br>• [`src/touareg_netd`](src/touareg_netd)：8080 控制台与签名 OTA<br>• [`tools/configurator`](tools/configurator)：本地「改装设置」 |

- **社区致谢**：感谢 [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot)（[#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)）、[massif-01](https://github.com/massif-01)（[#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)）、[sy6904](https://github.com/sy6904)（[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）、[Lovingwatchcat](https://github.com/Lovingwatchcat)（[#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)）实车排障协作，以及上游 [LawPaul/MH2p_SD_ModKit](https://github.com/LawPaul/MH2p_SD_ModKit)、[fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster) & [mh2p-ssh-access](https://github.com/fifthBro/mh2p-ssh-access)、[davecozens/touareg-carplay](https://github.com/davecozens/touareg-carplay)、[luka-dev](https://github.com/luka-dev) 工具链。

</details>

---

## 免费开源与许可声明

本项目完全免费开源，**严禁商用、转售、付费代刷或商业捆绑**；如花钱购得请立即退款。仓库不含任何原厂受版权保护文件，与大众汽车（Volkswagen）、奥迪、保时捷、宾利、兰博基尼、Apple、Google、高德、百度无官方关联，刷机风险与质保影响由使用者自负（`Volkswagen`、`Touareg` 为 Volkswagen AG 注册商标；`CarPlay` 为 Apple Inc. 注册商标）。

独立原创组件遵循 **[PolyForm Noncommercial 1.0.0](LICENSE) + [非商业附加条款](LICENSE.ADDITIONAL-TERMS.md)**；`src/cl_render/` 及其编译产物 `cl_render` 与上游模块遵循 **[CC BY-NC-SA 4.0](LICENSES/CC-BY-NC-SA-4.0.md)**（不叠加附加条款）；`docs/` 文档文字遵循 **CC BY-SA 4.0**；完整第三方声明见 **[THIRD_PARTY_NOTICES.md](LICENSES/THIRD_PARTY_NOTICES.md)**。

---

<a id="支持作者"></a>

## 支持作者

如果这套工具帮你省下了折腾时间或改装费，欢迎微信扫码自愿请作者喝杯咖啡（金额随心）：

<div align="center">
  <img src="docs/img/wechat_reward.jpg" alt="微信赞赏码（为爱发电）" width="220">
  <br>
  <sub>所有功能完全免费开源，无任何付费解锁内容；赞赏纯属自愿，不含一对一远程指导或售后支持。</sub>
</div>
