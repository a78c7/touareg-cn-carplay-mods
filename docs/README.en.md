# VW Touareg MH2p enhancements

[Compatibility](#compatibility) · [Downloads](#download) · [Install](#4-step-install) · [Help](#faq) · [中文](../README.md) · [Deutsch](README.de.md)

For **2019–2023 pre-facelift Touareg CR models sold in China** with MH2p, a 15-inch centre display and a 12-inch Digital Cockpit. Add full-screen wireless CarPlay, a map in the cluster and directions on the windscreen HUD. Siri control is optional. Source available, free for personal non-commercial use.

![Cluster layout preview with vehicle data on the left and the next turn on the right](img/cluster.png)

## Compatibility

- Check the model year, both displays and software version. Excludes the 9.2-inch unit with analogue gauges, the 7P, the Chinese 2025–2026 facelift and European facelift models from 2024.
- **Used car or previous modifications?** Check [possible conflicts](07-无线控制台与SSH开发.md) and [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10) first. Avoid unofficial P2878 firmware packages.
- Results vary by firmware and app. One [P9832 owner](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7) saw Apple and Google Maps in the cluster but no AMap or Baidu map. A [European P2869 owner](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/) also reports success. These are individual reports. See [other MH2p vehicles](06-给其他车型的建议.md).

The configurator, phone interface, local voice commands and shortcuts use Chinese. The Chinese labels below match the controls.

<a id="download"></a>

## Choose a download

**First install, adding or removing features, CarLife or desktop tool updates** — choose **touareg-cn-carplay-mods-v25.4.2.zip**. Check the assets on the release page and skip GitHub’s `Source code` archives.

**Wireless console v22.1–v25.3** — upload the official signed `touareg-ota-v25.4.2.tar` in 设置 → 无线升级 (OTA) or 运维. Restart manually while parked and check again. The older v25.3 TAR excludes Siri and Apple Home.

**In v25.4+**, open 设置 → 软件更新 (Software update). Stable is the default, beta is optional. After confirmation the phone downloads and transfers the update. Restart manually while parked. If both Siri and Apple Home are fully installed, use `touareg-ota-plus-v25.4.2.tar` to complete the update. Keep your Siri shortcut for vehicle queries. [Updates and recovery in Chinese](07-无线控制台与SSH开发.md)

**v25.4.2 bugfix release**: Verified in-car fixes for inverted uphill/downhill pitch, inverted compass heading and missing live altitude (“--”), plus fixes for standalone off-road cluster exit without CarPlay, theme card clipping, accidental voice triggers and direct browser updates in mainland China. Also adds a one-step “查车况” Siri shortcut (with the voice shortcut shortened to “途锐控车”, keeping older shortcuts compatible) and oil-level & service-interval status cards on the 8080 Control tab. All 7 head-unit components are updated.

[**Open Releases and expand Assets**](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) · [Release notes](RELEASE_NOTES.md)

> **Check the package version.** The [v25.3 ZIP](https://github.com/a78c7/touareg-cn-carplay-mods/releases/tag/v25.3) contains `Data` and `Meta` immediately after extraction and can start installation before configuration. The v25.4+ package (including v25.4.2) starts with `__PendingData` and `__PendingMeta`. Saving an installation or removal creates `Data` and `Meta`. Never rename them yourself.

## 4-step install

1. Use a **new, empty FAT32 USB drive of 32 GB or less**. Never extract onto an old installation or logging drive.
2. Extract **everything** directly to the drive’s top level. You should see `Mods`, `未选模块` and the configurator without opening another folder.
3. Run `改装设置（Windows）.exe` or `改装设置（Mac）.command` from the drive. Choose a preset below or individual modules. For the phone console, set a 6–16 character passcode using letters or digits. Click **保存到 U 盘** (Save to USB) at the bottom right. Check the success message, selected modules and the pair `Data` and `Meta`. Stop if saving fails or old and new directories coexist.
4. Eject the drive safely. Park in a ventilated area and keep power stable. Plug into a **front USB data port** under the centre console or in the armrest, without adapters. The unit usually restarts after about 10 seconds. **Remove the drive when prompted** and check each feature after restart.

> On the first full-screen installation, `DO NOT PAY FOR THIS SOFTWARE` may stay on screen for **1–3 minutes** during verification. Do not move the plug, remove the drive or cut power. If the car only detects an update and never restarts, see [Help](#faq).

### Which preset?

- **一键选：驾驶推荐全套** (Recommended) includes full-screen and wireless CarPlay, HUD directions, the cluster map and the phone console. Siri control is separate.
- **一键选：满血全功能** (Extended) also selects Siri / Apple Home and the Ultra dual theme.
- A fresh package starts with no modules selected. Automatic start/stop deactivation, turn and parking sensor triggers for the factory 360° camera are off by default. The automatic off-road display is on by default. Review the final selection before saving.

<details>
<summary>Desktop configurator and Save button</summary>

Choose the preset at the top. Check ① 选装功能 (Features) and ② 仪表盘与皮肤 (Cluster and themes). Save at the bottom. [Full-size screenshot](img/configurator.png)

![Configurator with preset buttons at the top and Save at the bottom right](img/configurator.png)

</details>

## First drive

While parked, connect CarPlay, use the right steering-wheel button to select Navigation in the cluster and start an Apple Maps route. The map, HUD arrows and lane guidance depend on the app and fitted equipment.

- **▲ / ▼** cycle themes with the theme engine active. On the factory map they control zoom.
- **Double-press OK** to switch maps, or dismiss the automatic off-road view or preview. With the factory-map overlay enabled, switching back can take about 1.5–2 seconds.
- **Phone console** · Connect to CarPlay and open `http://touareg.local:8080` in Safari. On wireless CarPlay you can also try `http://10.174.189.1:8080`. Share → Add to Home Screen creates a shortcut. Use the controls only when parked. Rely on the factory speedometer and warnings.

<p align="center"><img src="img/wireless_console.png" width="580" alt="The 8080 console showing 控车 (Vehicle) and 仪表 (Cluster) with the optional control module installed"></p>

<a id="faq"></a>

## Troubleshooting and privacy

- **No restart, empty Logs** · Check the data port, FAT32 format, folder layout and save confirmation. See [#33](https://github.com/a78c7/touareg-cn-carplay-mods/issues/33) and [#40](https://github.com/a78c7/touareg-cn-carplay-mods/issues/40).
- **No map after installation** · Disconnect third-party adapters and use native wired or wireless CarPlay. Start navigation after connecting. Try Apple Maps first. Earlier AMap tests cited iPhone 12 and iOS 17.4 or later. Check current app requirements. See [#44](https://github.com/a78c7/touareg-cn-carplay-mods/issues/44) for alignment or guidance issues.
- **Black bars or wireless failure** · Remove pairing on both sides and reconnect. If wired works but wireless fails after P2878, check 升 P2878 无线 5GHz 修复. To hide the round gauges check 设置 → 组合仪表 (Instrument cluster) on the centre screen.
- **Interrupted installation or missing modules** · Keep the drive and vehicle backup. Avoid repeated installs. Search [existing issues](https://github.com/a78c7/touareg-cn-carplay-mods/issues), then report model year, firmware, package version, connection type, symptoms and time. [Report a problem](https://github.com/a78c7/touareg-cn-carplay-mods/issues/new/choose) · [Discussions](https://github.com/a78c7/touareg-cn-carplay-mods/discussions)

**Review before sharing.** Download diagnostics from the top of 设置 (Settings) in v25.4+. In v25.3 open 设置 → 高级与排障 (Advanced and troubleshooting). Older versions use 日志 (Logs). Without a console, create only `cluster_logs` at the root of another empty FAT32 drive and insert it for about two minutes to collect logs locally.

Remove names, locations, roads, VIN and voice transcripts even from `sanitized` files. Share only relevant excerpts. **Never send private keys, passwords, backups, raw logs or drive contents to forums, chats or AI tools.** In v25.3 a spoken query may be interpreted as a command. Verify the actual vehicle state, especially doors and windows.

## Features and settings

![Off-road cluster screenshot with wheel position, inclination, temperatures, altitude and suspension height](img/offroad_hud_demo.jpg)

The off-road display appears in the instrument cluster. Enable 设置 → 越野模式自动展开越野仪表 for automatic display in off-road, snow or sand mode. Use ▲ / ▼ to leave a manually selected off-road theme.

<details>
<summary>Cluster data, Ultra navigation and vinyl music themes</summary>

- 仪表 (Cluster) offers 52 data choices and theme selection or upload. Availability depends on equipment. Pitch and roll depend on suspension signals. Gear estimates use 3.0 T ratios. Adjust the default 90 L tank size to match your car, e.g. 76 L or 75 L.
- Enable the factory map overlay in 设置. A separate switch keeps it after switching back to the factory map. When disconnected, an enabled standby theme takes precedence.
- See `v23皮肤模板`, the [preview](../tools/preview/index.html) and [theme API](../tools/preview/THEME_API_SPEC.md). Follow the key assignments above if an older preview differs. Load only trusted scripts. [Share themes](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/categories/%E8%87%AA%E5%88%B6%E5%8C%85%E4%B8%8E%E7%9A%AE%E8%82%A4%E5%88%86%E4%BA%AB)

![Ultra map and vinyl music layouts. Lyrics depend on the app and may lag.](img/ultra_skin_demo.jpg)

</details>

<details>
<summary>Pair Siri and Apple Home with the optional control module</summary>

1. Connect CarPlay. In Apple Home choose + → Add Home and create a separate home for the car to keep offline accessories out of your household view.
2. In that home choose + → Add Accessory → More Options. Verify the vehicle, select `TouaregAC` and enter `202-61-129`.
3. Try setting the driver’s temperature to 22°C. Seat ventilation, massage, heated steering wheel and ambient lighting depend on equipment. The count of 35 includes one bridge and up to 34 accessories, including read-only sensors.

Availability varies between 控车 (Vehicle), Apple Home and the three Chinese shortcuts in `iPhone快捷指令` for one-step status checks, voice controls and parking snapshots. See the [feature guide](09-Siri与家庭控车.md). Door, window, roof and tailgate reminders may be incomplete. They cannot unlock the car or move windows.

If you installed only the control module, use `http://touareg.local:6001/`. [Standalone controls](img/voice_console.png)

</details>

<details>
<summary>Start/stop, factory 360° camera, voice key, pop-ups and Android</summary>

- 设置 lets you disable start/stop once per ignition cycle and call up the factory camera at low forward speeds on a turn signal or audible front or front-side parking alert. The factory system controls exit. Check surroundings yourself.
- Configure the Siri short press and primary-user prompt in 设置. Select Bluetooth and SIM filters in ① 选装功能 on the computer. [v25.3 Settings](img/wireless_console_ops.png) · [Preview of the new Settings page (sample data)](img/console_settings_preview.png)
- [Wired Baidu CarLife+](08-全屏百度CarLife增强.md) adds full-screen projection and optional HUD directions. The cluster keeps the factory map. Android Auto is a separate option.

</details>

<details>
<summary>Rollback, removal and logging</summary>

- Use matching signed TAR files from this project. Check each component after updating. Rollback depends on available backups and only covers the updated components.
- In the full ZIP select 卸载 (Remove), review dependencies, save and repeat installation. Removing HUD affects cluster maps, voice shortcuts and some filters. Removing vehicle controls clears HomeKit pairing in v25.3. Version v25.4+ retains pairing, so [unpair before selling the car](09-Siri与家庭控车.md). Removing the console deletes update backups. Save your settings first.
- Choose ④ U 盘工具 (USB tools) to record [trip data](04-仪表信息框.md). Use a separate logging drive without active `Data` or `Meta` folders.

</details>

<details>
<summary>Technical documentation, architecture and credits</summary>

The engineering notes are in Chinese. Enable SSH separately if needed. Temporary access is in 设置 → 高级与排障. Keep the private key on your computer.

[01 · Debugging](01-调试环境与工具.md) · [02 · HUD](02-CarPlay导航上HUD.md) · [03 · Cluster map](03-CarPlay地图上仪表.md) · [04 · Telemetry](04-仪表信息框.md) · [05 · USB](05-全屏CarPlay与U盘包.md) · [06 · Other cars](06-给其他车型的建议.md) · [07 · SSH](07-无线控制台与SSH开发.md) · [08 · CarLife](08-全屏百度CarLife增强.md) · [09 · Siri](09-Siri与家庭控车.md)

[Platform reference](reference/README.md) · [R1](reference/R1-系统结构与文件位置.md) · [R2](reference/R2-HMI-J9-Java.md) · [R3](reference/R3-车辆数据接口.md) · [R4](reference/R4-显示系统.md) · [R5](reference/R5-CarPlay与iAP2.md) · [Layout](reference/CLUSTER_LAYOUT_SPEC.md)

[hud-java](../src/hud-java) · [popup-filter-java](../src/popup-filter-java) · [voice-climate](../src/voice-climate) · [cluster-probe](../src/cluster-probe) · [clusterd](../src/clusterd) · [cl_render](../src/cl_render) · [vhpatch](../src/vhpatch) · [carlife](../src/carlife) · [touareg_netd](../src/touareg_netd) · [configurator](../tools/configurator)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/arch_dark.svg">
  <img src="img/arch_light.svg" alt="System architecture" width="880">
</picture>

- **Credits**: Thanks to [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot) ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)), [massif-01](https://github.com/massif-01) ([#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)), [sy6904](https://github.com/sy6904) ([#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)), [Lovingwatchcat](https://github.com/Lovingwatchcat) ([#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)), and upstream authors [LawPaul/MH2p_SD_ModKit](https://github.com/LawPaul/MH2p_SD_ModKit), [fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster) & [mh2p-ssh-access](https://github.com/fifthBro/mh2p-ssh-access), [davecozens/touareg-carplay](https://github.com/davecozens/touareg-carplay), and [luka-dev](https://github.com/luka-dev).
</details>

<a id="sister-project"></a>

## Related project and support

[OBD BLE Blackbox](https://github.com/a78c7/obd-ble-blackbox) records engine and transmission data using an Android phone and a Bluetooth OBD adapter. It supports local CSV and Python charts and works independently.

<p align="center"><a href="https://github.com/a78c7/obd-ble-blackbox"><img src="img/obd_blackbox_overview.jpg" width="460" alt="OBD trip dashboard with simulated data"></a></p>

<p><a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/downloads.svg" alt="Total Downloads"></a> <img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/stars.svg" alt="GitHub Stars"> <a href="https://touareg-likes.pages.dev/like"><img src="https://touareg-likes.pages.dev/badge.svg" alt="Likes"></a></p>

<details>
<summary>Optional WeChat tip</summary>

<img src="img/wechat_reward_card.jpg" alt="Optional WeChat tip" width="160">

</details>

## License & Disclaimer

Independent of the Volkswagen Group, Apple, Google, AMap and Baidu. The HomeKit bridge is not Apple MFi certified. Modifications may affect warranty coverage. Use at your own risk. Commercial resale, paid installations and commercial bundling are prohibited.

Original components are licensed under **[PolyForm Noncommercial 1.0.0](../LICENSE) + [Additional Terms](licenses/LICENSE.ADDITIONAL-TERMS.md)**. `src/cl_render/` and its compiled `cl_render` binary (including dual-licensed `src/common/*.h` headers compiled into it) and upstream modules are licensed under **[CC BY-NC-SA 4.0](licenses/CC-BY-NC-SA-4.0.md)** without additional terms. `docs/` text is under **CC BY-SA 4.0**. See **[THIRD_PARTY_NOTICES.md](licenses/THIRD_PARTY_NOTICES.md)** for the full notices.
