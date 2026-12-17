# 途锐 MH2p 增强套件

[能不能装](#能不能装) · [选包下载](#download) · [安装](#4-步安装) · [排障](#help) · [English](docs/README.en.md) · [Deutsch](docs/README.de.md)

适用于 **2019–2023 款中规改款前途锐 CR**，需要 MH2p、15 寸中控和 12 寸全液晶仪表。支持全屏无线 CarPlay、仪表地图和风挡导航，可选 Siri 控车。源码公开，个人非商业使用免费。

![CarPlay 仪表地图布局预览，左侧为车辆数据，右侧为路口提示](docs/img/cluster.png)

<a id="notice"></a>

## 能不能装

- **先核对年款、屏幕和系统版本。** 不适用于 9.2 寸小屏配机械仪表的领航版、二代 7P、中规 2025–2026 款改款车和欧规 2024 年起的改款车。
- **二手车、店里刷过或改装史不明**，先看[已有改装冲突排查](docs/07-无线控制台与SSH开发.md)和 [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)。别覆盖旧盘，也别为了装套件先买非官方 P2878 整机系统包。
- **不同 P 版和地图应用表现有差异。** [P9832 车友](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)反馈苹果和谷歌地图能上仪表，高德、百度未显示。[欧规 P2869](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/) 有成功案例，其他 MH2p 车型先看[移植说明](docs/06-给其他车型的建议.md)。个案不代表整车系都适配。

<a id="download"></a>

## 选包下载

**首次安装、增删功能、更新 CarLife 或电脑工具**，下载 **touareg-cn-carplay-mods-v25.4.2.zip**，不要选 GitHub 的 `Source code`。请以发布页实际附件为准。

**已装 v22.1 至 v25.3 无线控制台**，先在「设置 → 无线升级 (OTA)」或「运维」上传官方签名的 `touareg-ota-v25.4.2.tar`。停车手动重启，再检查更新。v25.3 旧包不含 Siri 和家庭控车程序。

**v25.4+ 手机升级**，打开「设置 → 软件更新」。默认正式版，测试版自选。确认后手机自动下载并传给车机，完成后停车手动重启。完整装有 Siri 和家庭控车的车可用 `touareg-ota-plus-v25.4.2.tar` 补齐更新，原快捷指令可继续查车。[升级和恢复](docs/07-无线控制台与SSH开发.md)

**v25.4.2 修复版**：实车修复越野仪表上下坡反了、罗盘指向反了、海拔一直显示「--」三大老毛病；修好不连 CarPlay 时独立越野仪表被误切回与主题卡片错位；新增 3 字一步直达的「查车况」快捷指令（原「途锐全车AI控车」改短为「途锐控车」，老快捷指令仍兼容），并在 8080 控车页补齐机油液位与保养里程/天数卡片，补齐国内免代理一键更新体验。本次 7 个车机核心程序全部同步更新。

[**打开发布页，展开 Assets 下载**](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) · [版本说明](docs/RELEASE_NOTES.md)

> **先看手里是哪一版。** [v25.3 完整包](https://github.com/a78c7/touareg-cn-carplay-mods/releases/tag/v25.3) 解压就有 `Data` 和 `Meta`，**未配置也可能触发安装**。v25.4+（含 v25.4.2）先显示 `__PendingData` 和 `__PendingMeta`，选好安装或卸载项并保存后才生成 `Data` 和 `Meta`。请勿手动改名。

## 4 步安装

1. **准备新盘。** 用一只全新、空白、容量不超过 32 GB 的 FAT32 U 盘。不要往旧安装盘或记录盘上覆盖解压。
2. **解压到第一层。** 打开 U 盘就能看到 `Mods`、`未选模块` 和「改装设置」。若还需先打开一层版本文件夹，请把**全部内容**移到盘根目录。
3. **在盘内配置并保存。** 运行 `改装设置（Windows）.exe` 或 `改装设置（Mac）.command`。新包初始未选模块。选下方预设或逐项勾选，使用手机控制台时设好 6–16 位数字或字母口令，点右下角 **「保存到 U 盘」**。确认保存成功、模块正确，且根目录有成对的 `Data`、`Meta`。如果保存失败或新旧目录混在一起，先别插车。
4. **停车安装。** 安全弹出 U 盘，在通风处停稳车辆并保持供电。插入前排扶手箱或中控下方的 USB 数据口，避开充电口和转接线。通常约 10 秒后车机会重启。**等提示移除介质后再拔盘**，重启后逐项确认选装功能。

> **安装已经开始？** 首次装全屏 CarPlay 时，黑底白字 `DO NOT PAY FOR THIS SOFTWARE` 可能停留 1–3 分钟。校验期间不要拔盘、晃动插头或断电。仅显示发现更新、没有重启，见[下方排障](#help)。

### 两个预设怎么选

- **一键选：驾驶推荐全套** 包含全屏和无线 CarPlay、导航上 HUD、仪表地图及手机控制台，不含 Siri 控车。
- **一键选：满血全功能** 另加 Siri / 家庭控车和 Ultra 大字双主题。
- 两种预设新装时，**自动关闭启停、转向联动 360 和雷达联动 360 默认都不开启**。越野仪表自动展开默认开启。保存前以页面勾选项为准。

<details>
<summary>查看「改装设置」电脑界面与按钮位置</summary>

顶部选预设，① 选装功能里核对安装项，② 仪表盘与皮肤里选显示内容，底部点「保存到 U 盘」。[查看原尺寸截图](docs/img/configurator.png)

![电脑配置器，顶部预设与底部保存按钮](docs/img/configurator.png)

</details>

## 装好后怎么用

连接 CarPlay，按方向盘右键切到仪表「导航」页，先用苹果地图启动一条路线。**仪表地图、风挡 HUD 箭头和车道提示**可能分别出现，取决于车辆配置和地图应用。

- **▲ / ▼** 在 CarPlay 仪表启用皮肤引擎时切皮肤，回到原车地图后恢复缩放。
- **双击 OK** 在 CarPlay 仪表和原车地图之间切换。自动展开的越野页或预览页会退出。原车地图也叠信息框时，切回画面可能要等约 1.5–2 秒。
- **手机入口** 连上车内 CarPlay 网络后，在 Safari 打开 `http://touareg.local:8080`，无线连接也可试 `http://10.174.189.1:8080`。可用「分享 → 添加到主屏幕」。开车时请勿操作，车速和告警以原车仪表为准。

<p align="center"><img src="docs/img/wireless_console.png" width="580" alt="途锐中控，控车和仪表两页，示例车辆已安装控车模块"></p>

<a id="help"></a>
<a id="常见问题与进阶说明"></a>

## 装不上、没画面或要反馈

- **只提示有更新，没重启，日志为空**，先查 USB 数据口、FAT32、根目录和保存结果。类似反馈见 [#33](https://github.com/a78c7/touareg-cn-carplay-mods/issues/33)、[#40](https://github.com/a78c7/touareg-cn-carplay-mods/issues/40)。
- **已安装但仪表没地图**，先拔掉外接无线盒，改用原车有线或无线直连。用苹果地图对比，连接后再开始导航。高德有机型和系统限制，早期项目记录为 iPhone 12、iOS 17.4 起，实际要求请查当前应用说明。仪表遮挡或箭头异常可参看 [#44](https://github.com/a78c7/touareg-cn-carplay-mods/issues/44)。
- **中控仍有黑边或 P2878 无线连接失败**，尝试在手机和车机两端删除配对再连。升级 P2878 后有线正常、无线失败，可查看配置器「升 P2878 无线 5GHz 修复」。想隐藏两侧圆表，查看中控「设置 → 组合仪表」。
- **安装中断、只有部分功能生效或怀疑有旧改装残留**，保留原盘和本车备份，别反复覆盖。先在[已有问题](https://github.com/a78c7/touareg-cn-carplay-mods/issues)里查同版本反馈，补充年款、系统版本、套件版本、有线或无线、出现时间和现象。[新建问题](https://github.com/a78c7/touareg-cn-carplay-mods/issues/new/choose) · [车友讨论](https://github.com/a78c7/touareg-cn-carplay-mods/discussions)

**发资料前先检查。** v25.4+ 在「设置」页首行下载诊断包。v25.3 在「设置 → 高级与排障」，更早版本查看「日志」。未装控制台可用另一只空 FAT32 盘，根目录只建 `cluster_logs`，插车约 2 分钟采集到本地。

即使文件名含 `sanitized`，也请删去姓名、位置、路名、车架号和语音原文，只分享相关片段。**不要向社区、聊天工具或 AI 上传私钥、口令、备份、原始日志或整个 U 盘。** v25.3 的语音查询可能被当成控制命令，停车确认实际状态，别仅凭网页判断门窗是否已关。

## 功能与设置

![越野仪表实车截屏，中央显示车轮与倾角，两侧显示温度、海拔和空悬高度](docs/img/offroad_hud_demo.jpg)

**越野仪表** 显示在驾驶员前方的液晶仪表上。启用「设置 → 越野模式自动展开越野仪表」后，切到越野、雪地或沙地模式可自动显示。手选越野皮肤可用上下键换回其他皮肤。

<details>
<summary>仪表与皮肤 · 信息框、Ultra 大字导航、黑胶音乐</summary>

- 在「仪表」挑选数据、切换或上传皮肤。可选 52 项数据，实车可读项取决于硬件。俯仰和侧倾需要对应空悬信号，挡位估算按 3.0T 标定。油箱默认 90 L，插混和欧规车型可按实车调整为 76 L 或 75 L。
- 在「设置」启用原车地图透明信息框，可另选切回原车地图也叠加。未连 CarPlay 时，启用待机皮肤会优先于信息框。
- 电脑端打开包内 `v23皮肤模板`，参考[预览工具](tools/preview/index.html)和[皮肤规范](tools/preview/THEME_API_SPEC.md)。旧预览器按键提示以本页说明为准。只加载可信脚本。[分享皮肤](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/categories/%E8%87%AA%E5%88%B6%E5%8C%85%E4%B8%8E%E7%9A%AE%E8%82%A4%E5%88%86%E4%BA%AB)

![Ultra 大字导航与黑胶音乐双主题，歌词显示取决于音乐应用，可能稍有延迟](docs/img/ultra_skin_demo.jpg)

</details>

<details>
<summary>Siri 和苹果「家庭」配对 · 可选控车模块</summary>

1. 连上 CarPlay，在 iPhone「家庭」点「+ → 添加家庭」，新建「途锐」，避免离车后日常家庭里出现许多离线配件。
2. 在「途锐」里点「+ → 添加配件 → 更多选项」，选择 `TouaregAC`。确认是本车设备后，按提示添加，配对码 `202-61-129`。
3. 先试「嘿 Siri，主驾空调 22 度」。按配置可用座椅通风、按摩、方向盘加热、氛围灯等。「35 项」含桥接器本身和至多 34 个配件，也包含只读传感器。

手机「控车」、苹果「家庭」和中文快捷指令可用功能不同，详见[控车对照](docs/09-Siri与家庭控车.md)。包内 `iPhone快捷指令` 提供「查车况」「途锐控车」（原「途锐全车AI控车」仍兼容）和「途锐下车查车快照」。门窗、天窗、后备箱只提供状态提醒，数据可能不全，不能解锁或升降车窗。

仅安装控车模块、没有手机控制台时，可用 `http://touareg.local:6001/`。[查看独立控车页](docs/img/voice_console.png)

</details>

<details>
<summary>启停、转向和雷达 360、语音键、弹窗、安卓手机</summary>

- 手机「设置」可单独启用每次点火关闭一次启停、低速前进挡打转向灯调出原厂全景、前方或前侧雷达发声调出全景。需要相应原车配置，退出由原厂控制。角度和障碍物请自行观察。
- 短按语音键唤 Siri 和屏蔽众行家主用户弹窗可在「设置」调整。蓝牙和 SIM 弹窗在电脑「① 选装功能」中选择。[查看 v25.3 设置页](docs/img/wireless_console_ops.png) · [新版设置页预览（模拟数据）](docs/img/console_settings_preview.png)
- 安卓可选[有线百度 CarLife+ 全屏增强](docs/08-全屏百度CarLife增强.md)，支持中控画面和可选 HUD 箭头，仪表保留原厂地图。也可选 Android Auto。商改主机请先确认现有模块。

</details>

<details>
<summary>升级、回滚与卸载会影响什么</summary>

- 只用本项目发布的对应版本签名 TAR。升级后逐项确认，回滚依赖车上仍有上一批备份，只覆盖这次更新范围。
- 卸载用完整 ZIP，在「改装设置」里把对应项目设为「卸载」，核对联动项并保存，再走插盘流程。移除 HUD 还会影响仪表地图、语音键和部分弹窗过滤。v25.3 卸载控车会清除家庭配对，v25.4+ 保留配对。[转让车辆前先解除配对](docs/09-Siri与家庭控车.md)。移除控制台会丢失升级备份。请先保留自己的配置。
- 记录行程可在电脑「④ U 盘工具」选择记录模式。确认根目录没有可启动安装的 `Data`、`Meta`，使用专用记录盘。详见[行车记录](docs/04-仪表信息框.md)。

</details>

<details>
<summary>技术资料、架构图与致谢</summary>

工程笔记与参考资料主要为中文。开发用 SSH 需另行启用，临时入口在「设置 → 高级与排障」。私钥只留在本机。

[01 · 调试](docs/01-调试环境与工具.md) · [02 · HUD](docs/02-CarPlay导航上HUD.md) · [03 · 仪表地图](docs/03-CarPlay地图上仪表.md) · [04 · 信息框](docs/04-仪表信息框.md) · [05 · USB](docs/05-全屏CarPlay与U盘包.md) · [06 · 其他车型](docs/06-给其他车型的建议.md) · [07 · SSH](docs/07-无线控制台与SSH开发.md) · [08 · CarLife](docs/08-全屏百度CarLife增强.md) · [09 · Siri](docs/09-Siri与家庭控车.md)

[平台参考](docs/reference/README.md) · [R1](docs/reference/R1-系统结构与文件位置.md) · [R2](docs/reference/R2-HMI-J9-Java.md) · [R3](docs/reference/R3-车辆数据接口.md) · [R4](docs/reference/R4-显示系统.md) · [R5](docs/reference/R5-CarPlay与iAP2.md) · [仪表布局](docs/reference/CLUSTER_LAYOUT_SPEC.md)

[hud-java](src/hud-java) · [popup-filter-java](src/popup-filter-java) · [voice-climate](src/voice-climate) · [cluster-probe](src/cluster-probe) · [clusterd](src/clusterd) · [cl_render](src/cl_render) · [vhpatch](src/vhpatch) · [carlife](src/carlife) · [touareg_netd](src/touareg_netd) · [configurator](tools/configurator)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/arch_dark.svg">
  <img src="docs/img/arch_light.svg" alt="系统架构图" width="880">
</picture>

- **社区致谢**：感谢 [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot)（[#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)）、[massif-01](https://github.com/massif-01)（[#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)）、[sy6904](https://github.com/sy6904)（[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）、[Lovingwatchcat](https://github.com/Lovingwatchcat)（[#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)）实车排障协作，以及上游 [LawPaul/MH2p_SD_ModKit](https://github.com/LawPaul/MH2p_SD_ModKit)、[fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster) & [mh2p-ssh-access](https://github.com/fifthBro/mh2p-ssh-access)、[davecozens/touareg-carplay](https://github.com/davecozens/touareg-carplay)、[luka-dev](https://github.com/luka-dev) 工具链。
</details>

<a id="sister-project"></a>

## 相关项目与支持

用闲置安卓手机和蓝牙 OBD 适配器记录发动机和变速箱数据，见 [OBD BLE Blackbox](https://github.com/a78c7/obd-ble-blackbox)。支持本地 CSV 和 Python 图表，独立使用，不要求安装本套件。

<p align="center"><a href="https://github.com/a78c7/obd-ble-blackbox"><img src="docs/img/obd_blackbox_overview.jpg" width="460" alt="OBD 行程总览的模拟数据示例"></a></p>

<p><a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/downloads.svg" alt="累计下载"></a> <img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/stars.svg" alt="累计标星"> <a href="https://touareg-likes.pages.dev/like"><img src="https://touareg-likes.pages.dev/badge.svg" alt="点个赞（免登录）"></a></p>

<details>
<summary>微信自愿打赏</summary>

<img src="docs/img/wechat_reward_card.jpg" alt="微信自愿打赏" width="160">

</details>

<a id="免费开源与许可声明"></a>

## 使用许可

本项目与大众汽车集团、Apple、Google、高德和百度无官方关联。HomeKit 桥接未经 Apple MFi 认证。改装可能影响质保，使用者自行评估风险。禁止商业转售、付费代刷和商业捆绑。

独立原创组件遵循 **[PolyForm Noncommercial 1.0.0](LICENSE) + [非商业附加条款](docs/licenses/LICENSE.ADDITIONAL-TERMS.md)**。`src/cl_render/` 及其编译产物 `cl_render`（含编译编入的 `src/common/*.h` 双许可部分）与上游模块遵循 **[CC BY-NC-SA 4.0](docs/licenses/CC-BY-NC-SA-4.0.md)**（不叠加附加条款）。`docs/` 文档文字遵循 **CC BY-SA 4.0**。完整第三方声明见 **[THIRD_PARTY_NOTICES.md](docs/licenses/THIRD_PARTY_NOTICES.md)**。
