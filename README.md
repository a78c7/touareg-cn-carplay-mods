<div align="center">

# 途锐 MH2p 开源全车增强套件

<p><img align="right" src="docs/img/wechat_reward_card.jpg" alt="谢谢老板的香烟" width="126">一根 U 盘，免拆免费<br><b>满屏无线 CarPlay · 液晶仪表地图 · Siri 语音控车</b><br>适用于 2019–2023 款中规途锐（15 寸中控 + 12 寸全液晶仪表）</p>

<p>
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest"><b>下载 v25.4.3</b></a> ·
  <a href="https://cnb.cool/a78c7/touareg-cn-carplay-mods/-/releases"><b>国内下载</b></a> ·
  <a href="#能不能装">能不能装</a> ·
  <a href="#4-步安装">怎么装</a> ·
  <a href="#ask-ai"><b>有问题先问 AI</b></a> ·
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/discussions">车友讨论</a> ·
  <a href="docs/README.en.md">English</a> / <a href="docs/README.de.md">Deutsch</a>
</p>

<p><a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/downloads.svg" alt="累计下载"></a>&nbsp;&nbsp;<a href="https://github.com/a78c7/touareg-cn-carplay-mods/stargazers"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/stars.svg" alt="累计标星"></a>&nbsp;&nbsp;<a href="https://touareg-likes.pages.dev/like"><img src="https://touareg-likes.pages.dev/badge.svg" alt="点个赞（免登录）"></a></p>

</div>

<br clear="right">

<p align="center"><img src="docs/img/hero.png" alt="左为 12 寸液晶仪表上的 CarPlay 导航地图与行车数据，右为手机途锐中控的车况页" width="100%"></p>

<p align="center"><sub>左：12 寸仪表显示 CarPlay 地图和行车数据。右：手机「途锐中控」。界面为真实程序渲染，数据为演示。</sub></p>

## 满屏 CarPlay 和液晶仪表

- **中控满屏**：去掉 CarPlay 两侧黑边，上车自动无线连接。
- **导航上仪表和 HUD**：12 寸仪表显示大地图，转向箭头和路口距离投到风挡。
- **仪表随手换**：方向盘上下键切换导航、黑胶音乐和越野皮肤，双击 `OK` 切回原车地图。
- **数据自己选**：扭矩、油温、胎压等 52 项行车数据，想看哪几项就放哪几项。

<p align="center"><img src="docs/img/cluster_skins.png" alt="两种仪表皮肤：上为旋转黑胶与大字歌词，下为越野仪表的胎压、倾角与底盘高度" width="100%"></p>

<p align="center"><sub>上：黑胶音乐皮肤（演示数据）。下：越野仪表实车截屏，该车当时未取到机油温度和海拔。</sub></p>

## Siri 语音控车

连上 CarPlay，直接说：

> 「嘿 Siri，主驾空调 22 度」<br>
> 「打开主驾座椅按摩」<br>
> 「把氛围灯调成蓝色」<br>
> 「打开运动驾驶」

- **能控什么**：空调、座椅加热 / 通风 / 按摩、方向盘加热、氛围灯、驾驶模式、空气悬架、HUD 等，最多 35 个「家庭」配件，按你的车自动显示。
- **下车前喊「查车况」**：一次播报胎压、保养、机油液位和门窗状态，没关好会提醒。
- **不碰门锁和车窗**：车门、车窗、天窗、后备箱只读取状态，不能远程开关。

配对方法和全部说法见 [Siri 与家庭控车](docs/09-Siri与家庭控车.md)。

## 手机途锐中控

连着无线 CarPlay，用手机 Safari 打开 `http://touareg.local:8080`，不用装 App。

- **控车**：空调、座椅、氛围灯、驾驶模式都能点，也能看油量、胎压、机油和保养。
- **仪表**：换皮肤、选数据、调颜色和位置。
- **设置**：打火自动关启停、低速转向或雷达报警自动开 360、屏蔽原厂弹窗，都按需开启。
- **在线升级**：手机下载后传给车机，之后更新不用再插 U 盘。

<p align="center"><img src="docs/img/phone_portal.png" alt="手机途锐中控的控车、仪表和设置三个页面" width="100%"></p>

<p align="center"><sub>v25.4.3 真实界面，数据为演示。行车时仪表和系统设置自动锁定。</sub></p>

> [!TIP]
> **用安卓手机？也能投屏**
>
> - **本套件自带**：有线百度 CarLife 满屏增强（[说明](docs/08-全屏百度CarLife增强.md)）、Android Auto 解锁，按需选装。
> - **小米、OPPO、vivo、三星、荣耀**：可用车友开源的 [**ICCOA CarLink**](https://github.com/luanqibazao0123-bot/touareg-iccoa)。
> - **华为、荣耀鸿蒙手机**：可用车友开源的 [**有线 HiCar**](https://github.com/luanqibazao0123-bot/touareg-hicar-wired)。
>
> 后两个是独立项目，可与本套件共存，问题请到对应仓库反馈。

---

<a id="notice"></a>

## 能不能装

✅ **能装**：2019–2023 款中规改款前途锐，必须同时是 **15 寸中控大屏 + 12 寸全液晶仪表**。原车系统不用升级。

❌ **不能装**：9.2 寸小屏 + 机械指针仪表、2025–2026 款中规新途锐、欧版 2024 年后改款、老款二代途锐（7P）。

**装之前看一眼：**

1. **不要刷网传的 2878 整机系统包**，有黑屏变砖和亏电风险。真要升级系统，请去 4S 店。
2. **高德地图上仪表需要 iPhone 12 及以上、iOS 17.4 及以上。** 苹果地图 iOS 15.4 起即可。不同系统版本表现有差异，见 [P9832 车友反馈](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)。
3. **先拔掉外接无线 CarPlay 盒子**，大多数盒子不支持仪表画面。
4. **改装店刷过的车或二手车**，可能残留会自动还原的程序，请先看 [排查方法](docs/07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥)。

---

<a id="download"></a>

## 4 步安装

1. **准备 U 盘**：32 GB 以内、FAT32 格式的空白 U 盘。
2. **下载并解压**：从 [GitHub](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) 或 [国内镜像](https://cnb.cool/a78c7/touareg-cn-carplay-mods/-/releases) 下载 **`touareg-cn-carplay-mods-v25.4.3.zip`**，把里面的全部文件放到 U 盘第一层。不要下载 `Source code`。
3. **选功能并保存**：双击 U 盘里的「改装设置」，点「驾驶推荐全套」或「满血全功能」，设好管理口令，再点 **「保存到 U 盘」**。这一步必须做。
4. **上车安装**：停稳、保持供电，把 U 盘插到**前排数据 USB 口**。车机会自动重启安装，等提示移除介质后再拔。

<p align="center"><img src="docs/img/configurator.png" alt="电脑上的改装设置界面，顶部可一键选择两套推荐配置" width="100%"></p>

> [!IMPORTANT]
> 首次安装时，车机可能停在黑底白字 `DO NOT PAY FOR THIS SOFTWARE` 画面 **1～3 分钟**，这是正常校验。**不要拔 U 盘，不要熄火。**

装好后连上 CarPlay，按方向盘右键切到仪表「导航」页，就能看到地图。

<details>
<summary><b>两套推荐配置有什么区别？</b></summary>

- **驾驶推荐全套**：满屏 / 无线 CarPlay、导航上 HUD、仪表地图、手机途锐中控。
- **满血全功能**：在上面基础上，增加 Siri 控车和 Ultra 双主题皮肤。
- 自动关启停和 360 联动在两套里都默认关闭，可在「原车便利增强」勾选，装好后也能在手机「设置」里开关。

</details>

<details>
<summary><b>「改装设置」打不开，或 U 盘里没有 Data 和 Meta？</b></summary>

- Windows 提示拦截：点「更多信息 → 仍要运行」。
- Mac 提示拦截：到「系统设置 → 隐私与安全性」点「仍要打开」。
- 刚解压时只有 `__PendingData` 和 `__PendingMeta`，这是防误刷设计。保存并自检通过后会自动变成 `Data` 和 `Meta`，**不要手动改名**。
- 管理口令为 6～16 位数字或字母。不要解压到旧安装盘或行车记录盘上。

</details>

<details>
<summary><b>已经装过，怎么升级？</b></summary>

- **v25.4 及以上**：手机打开 `http://touareg.local:8080` → 设置 → 软件更新，完成后停车重启。
- **v22.1 – v25.3**：在 [Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) 下载 `touareg-ota-v25.4.3.tar`，在「设置 → 无线升级 (OTA)」或旧版「运维」上传，停车重启。
- **已完整安装 Siri 控车**：重启后再用 `touareg-ota-plus-v25.4.3.tar` 补齐更新。
- **更早版本、增删功能、更新 CarLife 或电脑工具**：下载完整 `.zip`，用 U 盘安装。

</details>

---

<a id="help"></a>
<a id="常见问题与进阶说明"></a>

## 常见问题

<a id="ask-ai"></a>

**最快的办法是问 AI。** 把下面这句话发给豆包、DeepSeek、ChatGPT 或 Claude：

```text
请先看这个项目：https://github.com/a78c7/touareg-cn-carplay-mods ，直接帮我解决：[这里写你的问题]
```

发日志前请删掉个人信息，**不要上传私钥、口令、`backup/` 或整个 U 盘**。AI 解决不了，再到 [GitHub](https://github.com/a78c7/touareg-cn-carplay-mods/issues) 或 [国内镜像](https://cnb.cool/a78c7/touareg-cn-carplay-mods/-/issues) 提问。

<details>
<summary><b>插上 U 盘没反应，或装完没变化</b></summary>

- 确认插的是前排数据口，后排口只能充电，也不要用转接头或延长线。
- 确认 U 盘是 32 GB 以内的 FAT32，第一层有成对的 `Data` 和 `Meta`。
- 日志里的 `Filename too long` 可以忽略，类似情况见 [#33](https://github.com/a78c7/touareg-cn-carplay-mods/issues/33)、[#40](https://github.com/a78c7/touareg-cn-carplay-mods/issues/40)。
- 改装店刷过的车见 [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)、[#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)。

</details>

<details>
<summary><b>CarPlay 有黑边、连不上，或仪表没有地图</b></summary>

- 中控仍有黑边：在 iPhone 的 CarPlay 设置里「忽略此车」，再重新连接。
- 开机停在原车地图：断开并重连一次 CarPlay。
- 升到 P2878 后无线连不上：勾选「升 P2878 无线 5GHz 修复」，手机和车机都忽略后重连，见 [#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)。
- 地图被两侧表盘挡住：在车机「数字驾驶舱」（旧版路径「设置 → 组合仪表」）里把两侧仪表信息设为「空」。仍有遮挡或箭头异常见 [#44](https://github.com/a78c7/touareg-cn-carplay-mods/issues/44)。

</details>

<details>
<summary><b>Siri 控车怎么配对？</b></summary>

1. 在 iPhone「家庭」App 里**新建一个叫「途锐」的家庭**，不要加进平时的「我的家」，否则下车后会出现一堆「未响应」配件。
2. 切到「途锐」家庭，添加配件 → 更多选项 → 选 `TouaregAC` → 仍然添加。
3. 输入配对码 **`202-61-129`**。

配好后不用切换家庭，上车直接喊 Siri。转让车辆前请先解除配对，步骤见 [docs/09](docs/09-Siri与家庭控车.md)。

「查车况」「途锐控车」「途锐下车查车快照」三条快捷指令，可在手机途锐中控的「控车」页导入。没装途锐中控时，用 `http://touareg.local:6001/`。

</details>

<details>
<summary><b>每个功能在哪里开关？</b></summary>

电脑指「改装设置」，手机指 `http://touareg.local:8080`。

- **Siri 控车**：默认关闭。电脑 → ① 选装功能 → Siri / 家庭控车。
- **皮肤和越野仪表**：电脑 → ② 仪表盘与皮肤；手机 → 仪表。切到越野或雪地模式会自动弹出越野仪表，可在手机「设置」关闭。
- **原车地图上叠加数据**：默认关闭。电脑 → ② 仪表盘与皮肤；手机 → 设置。
- **打火自动关启停、转向或雷达开 360**：默认关闭。电脑 → 原车便利增强；手机 → 设置。
- **屏蔽弹窗**：默认关闭。蓝牙和 SIM 弹窗在电脑 ① 选装功能；众行家弹窗在手机「设置」。
- **方向盘上下键**：默认切皮肤，可在手机「设置」改成缩放 CarPlay 地图。
- **有线 CarLife 投到仪表**：默认关闭。装好 CarLife 增强和仪表地图后，在手机「设置」开启。
- **诊断包和升级**：手机 → 设置。

</details>

<details>
<summary><b>怎么卸载？</b></summary>

- 在「改装设置」里把功能点成「卸载」，保存后插车刷一次，对应功能和它改过的配置会撤掉。
- 卸载不等于恢复出厂：刷机底座会留在车上，也就是一小段开机脚本（它负责启动原车开机程序）和 `/mnt/ota/modkit` 目录。底座不影响原车功能，但检查时能看出来刷过机。
- 卸载「导航上 HUD」会同时卸载依赖它的仪表地图、短按 Siri 和部分弹窗屏蔽。
- v25.4 起，卸载 Siri 控车默认保留家庭配对。卸载手机途锐中控会丢失升级备份。

</details>

<details>
<summary><b>车型和配置差异</b></summary>

- 没有空气悬架、启停或 360 的车，对应功能会自动隐藏或跳过。
- 油箱默认按 90 L 计算，插混可改 76 L，欧规可改 75 L。挡位按 3.0T 标定。
- 黑胶皮肤的歌词约有 0.5 秒延迟，这是苹果协议的限制。
- 欧版途锐可参考 [Touareg-Freunde 实测帖](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/)。奥迪、保时捷等同平台车型见 [给其他车型的建议](docs/06-给其他车型的建议.md)。
- 车速和告警以原车仪表为准，行车时不要操作车机或手机。

</details>

<details>
<summary><b>怎么导出日志反馈问题？</b></summary>

- v25.4 及以上：手机途锐中控 → 设置 → 下载诊断包。v25.3 在「高级与排障」里，更早版本在「日志」页。
- 没装手机途锐中控：在另一只空 FAT32 U 盘第一层新建 `cluster_logs` 文件夹，插车 2 分钟。
- 发出前请再检查一遍，删掉姓名、位置、路名、车架号和语音原文。

</details>

<a id="关注与镜像"></a>

**关注更新**：微信公众号搜索 **`a78c7`**，或访问 [CNB 国内镜像](https://cnb.cool/a78c7/touareg-cn-carplay-mods)。

---

## 参与开发

- 从 [开发文档](docs/README.md) 开始，平台资料在 [docs/reference](docs/reference/README.md)。
- 想自制仪表皮肤，打开 [皮肤预览工具](tools/preview/index.html)，做好后分享到 [讨论区](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/categories/%E8%87%AA%E5%88%B6%E5%8C%85%E4%B8%8E%E7%9A%AE%E8%82%A4%E5%88%86%E4%BA%AB)。只加载你信任的皮肤脚本。
- 每个版本改了什么，见 [更新日志](docs/RELEASE_NOTES.md)。

<details>
<summary><b>系统原理图、源码目录和致谢</b></summary>

<br>

<p align="center">
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/arch_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/img/arch_light.svg">
  <img src="docs/img/arch_light.svg" alt="途锐 MH2p 开源全车增强套件系统原理图" width="100%">
</picture>
</p>

- [`src/hud-java`](src/hud-java)：HUD、行车数据、弹窗屏蔽和便利功能
- [`src/voice-climate`](src/voice-climate)：Siri / 家庭控车
- [`src/clusterd`](src/clusterd)、[`src/cl_render`](src/cl_render)、[`src/cluster-probe`](src/cluster-probe)：仪表切屏、渲染和视频接入
- [`src/vhpatch`](src/vhpatch)、[`src/carlife`](src/carlife)：满屏 CarPlay 与 CarLife
- [`src/touareg_netd`](src/touareg_netd)：手机途锐中控和在线升级
- [`src/popup-filter-java`](src/popup-filter-java)：独立弹窗屏蔽
- [`tools/configurator`](tools/configurator)：电脑端「改装设置」
- 无线 SSH 默认关闭，用法和安全边界见 [docs/07](docs/07-无线控制台与SSH开发.md#11-ai-无线开发边界与车机硬件护栏开发者与-ai-必读)

**社区致谢**：感谢 [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot)（[#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)）、[massif-01](https://github.com/massif-01)（[#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)）、[sy6904](https://github.com/sy6904)（[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）、[Lovingwatchcat](https://github.com/Lovingwatchcat)（[#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)）实车排障协作，以及上游 [LawPaul/MH2p_SD_ModKit](https://github.com/LawPaul/MH2p_SD_ModKit)、[fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster) & [mh2p-ssh-access](https://github.com/fifthBro/mh2p-ssh-access)、[davecozens/touareg-carplay](https://github.com/davecozens/touareg-carplay)、[luka-dev](https://github.com/luka-dev) 工具链。

</details>

<a id="sister-project"></a>

## 姊妹项目：OBD 行车体检

[**OBD BLE Blackbox**](https://github.com/a78c7/obd-ble-blackbox) 用闲置安卓手机和蓝牙 OBD 盒子记录发动机、变速箱和电瓶数据。只读取、不写车，也不限车型。

<details>
<summary><b>看效果图</b></summary>

<br>

<p align="center"><img src="docs/img/obd_blackbox_overview.jpg" alt="OBD 行车体检总览：健康分、动力峰值与长期趋势（模拟数据）" width="100%"></p>
<p align="center"><img src="docs/img/obd_blackbox_dyno.jpg" alt="OBD 虚拟马力机曲线与加速段（模拟数据）" width="100%"></p>
<p align="center"><img src="docs/img/obd_blackbox_deep.jpg" alt="OBD 四组诊断波形（模拟数据）" width="100%"></p>

<p align="center"><sub>用采集数据格式制作的模拟效果图。开源仓库自带录数 App 和 Python 绘图工具。</sub></p>

</details>

---

<a id="免费开源与许可声明"></a>

## 免费开源与许可声明

本项目完全免费开源，**严禁商用、转售、付费代刷或商业捆绑**；如花钱购得请立即退款。仓库不含任何原厂受版权保护文件，与大众汽车（Volkswagen）、奥迪、保时捷、宾利、兰博基尼、Apple、Google、高德、百度无官方关联，刷机风险与质保影响由使用者自负（Volkswagen、Touareg 为 Volkswagen AG 注册商标；CarPlay、HomeKit、Siri 为 Apple Inc. 注册商标，HomeKit 桥接模块 `vw_homekit` 为独立非商业 HAP-IP 实现，非 Apple MFi 官方认证配件）。

独立原创组件遵循 **[PolyForm Noncommercial 1.0.0](LICENSE) + [非商业附加条款](docs/licenses/LICENSE.ADDITIONAL-TERMS.md)**；`src/cl_render/` 及其编译产物 `cl_render`（含编译编入的 `src/common/*.h` 双许可部分）、`tools/configurator/skincheck/`（含 `skincheck.c`、`skincheck.wasm`）与上游模块遵循 **[CC BY-NC-SA 4.0](docs/licenses/CC-BY-NC-SA-4.0.md)**（不叠加附加条款）；`docs/` 文档文字遵循 **CC BY-SA 4.0**；完整第三方声明见 **[THIRD_PARTY_NOTICES.md](docs/licenses/THIRD_PARTY_NOTICES.md)**。
