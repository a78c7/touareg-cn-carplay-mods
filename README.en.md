<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/hero_banner_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/img/hero_banner_light.svg">
  <img src="docs/img/hero_banner.svg" alt="VW Touareg CR7 CarPlay & Digital Cockpit Mod Kit" width="340">
</picture>

# VW Touareg CarPlay & Cockpit Mod Kit

Single-USB, no-disassembly toolkit for pre-facelift CN VW Touareg CR7 (2019–2023, 15" Discover Premium + 12" Digital Cockpit). Installs directly on stock firmware.

<p>
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest"><b>Download Latest</b></a> ·
  <a href="#compatibility--before-you-start">Compatibility</a> ·
  <a href="#4-step-install">4-Step Install</a> ·
  <a href="#faq--advanced">FAQ</a> ·
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/discussions">Discussions</a> ·
  <a href="RELEASE_NOTES.md">Changelog</a> ·
  <a href="README.md">中文</a> ·
  <a href="README.de.md">Deutsch</a>
</p>

<p><a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/downloads.svg" alt="Downloads"></a>&nbsp;&nbsp;<a href="https://github.com/a78c7/touareg-cn-carplay-mods/stargazers"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/stars.svg" alt="Stars"></a>&nbsp;&nbsp;<a href="https://touareg-likes.pages.dev/like"><img src="https://touareg-likes.pages.dev/badge.svg" alt="Like (no login)"></a></p>

<p><a href="#support-the-author"><img src="docs/img/badges/sponsor.svg" alt="WeChat Tip: Optional Coffee"></a></p>

</div>

<div align="center">
  <img src="docs/img/cluster.png" alt="Touareg 12-inch Digital Cockpit CarPlay map, telemetry boxes, and turn card" width="94%">
  <br>
  <sub>12-inch Digital Cockpit layout: centered CarPlay map flanked by real-time vehicle telemetry and turn-by-turn guidance.</sub>
</div>

---

## What It Adds

- **15" Full-Screen & Wireless CarPlay**: Removes stock side black bars on the 15" display and enables native wireless CarPlay.
- **12" Digital Cockpit Map & Telemetry**: Projects Apple Maps, AMap, or Baidu Maps onto the cluster with 51 live vehicle metrics, turn cards, and optional custom themes.
- **Windshield HUD Guidance**: Sends turn arrows, distances, and road names to the factory head-up display (requires factory HUD).
- **Zero-Interference Mobile Console & OTA**: Open `http://10.174.189.1:8080` directly over wireless CarPlay (no hotspot needed) to customize gauges, switch themes, and apply Ed25519-signed offline updates.

Optional modules: wired **15" Full-Screen Baidu CarLife+ with HUD** (independent of CarPlay), Bluetooth login & "SIM data only" popup blockers, and short-press steering-wheel Siri.

---

<a id="notice"></a>

## Compatibility & Before You Start

- **Supported**: Pre-facelift **CN 2019–2023 VW Touareg CR7** with **15" Discover Premium (`MH2p_CN_VWG36_P*`) + 12" Digital Cockpit**. Flashes directly on any stock `P*` firmware (mismatched patches auto-skip safely).
- **Not Supported**: 9.2" Discover Pro + analog dials (base trims), **CN 2025–2026 Asterix facelift**, **EU MY2024+ MIB3 facelift**, and 2nd-gen Touareg (`7P`).

**Four rules before flashing:**

1. **Do not buy unofficial `2878` system firmware online**: Install directly on stock `P*` firmware. Unofficial full-firmware packs carry bricking and battery-drain risks (use an authorized dealer if you ever need a system update).
2. **AMap on cluster requires iPhone 12+ & iOS 17.4+**: Enforced by AMap for 2nd-screen output (Apple Maps works on `iOS 15.4+`; AMap does not transmit CarPlay lane guidance—use Apple or Baidu Maps for lanes).
3. **Unplug aftermarket wireless CarPlay dongles**: Most external dongles do not forward the 2nd screen to the cluster; use native wireless CarPlay unlocked by this kit or a USB cable.
4. **Previously shop-modified or used cars**: Commercial retrofit packs often leave boot-restore scripts that block startup or drain the battery. Check `Logs/` on the USB drive after flashing (see [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10) and [`docs/07`](docs/07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥)).

---

## 4-Step Install

<div align="center">
  <img src="docs/img/configurator.png" alt="Touareg offline configurator desktop interface" width="94%">
  <br>
  <sub>Run the offline configurator on the USB drive, click the one-click driver preset, and save.</sub>
</div>

<br>

1. **Prepare a USB drive**: Use a **≤ 32 GB FAT32** USB flash drive (the configurator checks format and root layout automatically).
2. **Extract to root**: Download **`touareg-cn-carplay-mods-<ver>.zip`** from **[Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest)** (do **not** download `Source code`) and extract `Data`, `Meta`, `Mods`, `未选模块`, and the configurator directly to the USB root.
3. **Run the configurator & save (required)**: Launch `改装设置（Windows）.exe` or `改装设置（Mac）.command`, click the driver preset, set a 6–16 character console PIN, and click **Save** (all modules default to off; if prompted as unsigned, allow via Windows "More info → Run anyway" or macOS Privacy & Security).
4. **Flash in the car**: Safely eject → **start the engine** → plug into a **front data USB port** (center console or armrest; rear ports are charge-only, no hubs/extensions). Wait ~10 s for automatic flashing and reboots, then remove the USB when prompted.

Once connected to CarPlay, switch the cluster to the Navigation tab to display the map and data widgets; to hide the translucent side dial boxes for a full-width map view, toggle them off in the 15" head-unit **Settings → Instrument Cluster** menu. If black sidebars remain after the first flash, forget the car in iPhone CarPlay settings and reconnect once.

---

<a id="faq--advanced"></a>

<details>
<summary><b>Daily Controls, Troubleshooting & One-Click Uninstall</b></summary>

- **Steering-wheel `OK` key**: Built-in smart switching—double-tap `OK` toggles stock map (or switches custom themes when installed, with triple-tap toggling stock map).
- **One-click uninstall**: Open the configurator, set target modules to Uninstall, save, and flash once (uninstalling HUD also removes dependent cluster map and short-press Siri modules).
- **Hardware & safety boundaries**: Pitch/roll requires air suspension; default fuel tank is `90 L` (set `76 L` for CN eHybrid or `75 L` for EU in the configurator); gear ratios are calibrated for 3.0T. Runtime daemons use an in-memory 3-crash auto-fallback fuse, and the `8080` console locks read-only above `3 km/h`. Always rely on factory gauges while driving.
- **Troubleshooting & logs**: For `P9832 → P2878` wired-only wireless failures, enable the 5GHz region fix ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)). Export a sanitized diagnostic bundle (`touareg_diag_sanitized.txt`) from `http://10.174.189.1:8080` → Logs when opening an Issue (**never upload your `backup/` folder**).

</details>

<details>
<summary><b>Wireless OTA Updates, Custom Themes & Wired Baidu CarLife</b></summary>

- **Offline Wireless OTA**: Existing `v22.1+` console users download **`touareg-ota-<ver>.tar`** from [Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) and upload it at `http://10.174.189.1:8080` (Ed25519 signature verified, one-click rollback). `v22.01` and earlier require one USB `.zip` update first.
- **Custom Cluster Themes (off by default)**: Includes `v23皮肤模板/` and an offline browser sandbox [`tools/preview/index.html`](tools/preview/index.html) (locked to flicker-free `30fps` on real hardware). Share themes in **[Discussions](https://github.com/a78c7/touareg-cn-carplay-mods/discussions)**.

<div align="center">
  <img src="docs/img/v23_skin_demo.jpg" alt="Custom v23 theme engine example (glassmorphic music cover and lyrics)" width="90%">
  <br>
  <sub>Bundled example <code>apple_music_demo.js</code> rendered in the browser sandbox (disabled by default; hardware runs at 30fps).</sub>
</div>

<br>

- **Wired Baidu CarLife+**: Optional `1664×736@20fps` full-screen CarLife+ with crash shield and HUD arrows (USB-only, cluster stays stock; see [`docs/08`](docs/08-全屏百度CarLife增强.md)).
- **EU Touareg & Sister MH2p Cars**: CN-specific patches safely auto-skip on EU Touareg (e.g. `P2869`, see [Touareg-Freunde thread](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/)), Audi, Porsche PCM 5, Bentley, and Lamborghini MH2p units; the wireless console and docs apply across the platform.

</details>

<details>
<summary><b>Architecture, On-Demand SSH, Developer Docs & Credits</b></summary>

<br>

<div align="center">
  <img src="docs/img/wireless_console.png" alt="MH2p 8080 mobile wireless console" width="92%">
</div>

<br>

<div align="center">
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/arch_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/img/arch_light.svg">
  <img src="docs/img/arch_light.svg" alt="MH2p CarPlay & Cockpit Mod Architecture" width="96%">
</picture>
</div>

- **On-Demand SSH (`:2012`)**: Optional per-car Ed25519 key (saved to your desktop, never kept on USB); enable for 30 minutes on demand inside `8080` → Network (see [`docs/07`](docs/07-无线控制台与SSH开发.md#11-ai-无线开发边界与车机硬件护栏开发者与-ai-必读)).
- **Documentation & Source**: Full build/RE notes in [`docs/`](docs/README.md) (`01`–`08` and `reference/R1`–`R5`, `CLUSTER_LAYOUT_SPEC.md`); source trees in [`src/`](src) and [`tools/`](tools).
- **Credits**: Community testers [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot) ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)), [massif-01](https://github.com/massif-01) ([#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)), [sy6904](https://github.com/sy6904) ([#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)), [Lovingwatchcat](https://github.com/Lovingwatchcat) ([#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)), and upstream work by [LawPaul/MH2p_SD_ModKit](https://github.com/LawPaul/MH2p_SD_ModKit), [fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster), [davecozens/touareg-carplay](https://github.com/davecozens/touareg-carplay), and [luka-dev](https://github.com/luka-dev).

</details>

---

## License & Disclaimer

Free and open source for personal, non-commercial use only (**no resale, paid flashing, or commercial bundling**). Contains zero proprietary OEM files and is unaffiliated with Volkswagen AG, Apple Inc., Google LLC, AMap, or Baidu; use at your own risk (`Volkswagen` and `Touareg` are registered trademarks of Volkswagen AG; `CarPlay` is a trademark of Apple Inc.).

Original components: **[PolyForm Noncommercial 1.0.0](LICENSE) + [Additional Non-Commercial Terms](LICENSE.ADDITIONAL-TERMS.md)**. `src/cl_render/` (`cl_render`) and upstream modules: **[CC BY-NC-SA 4.0](LICENSES/CC-BY-NC-SA-4.0.md)** (no additional terms). `docs/` prose: **CC BY-SA 4.0**. Full notices in **[THIRD_PARTY_NOTICES.md](LICENSES/THIRD_PARTY_NOTICES.md)**.

---

<a id="support-the-author"></a>

## Support the Author

If this toolkit saved you time or retrofit costs, you can optionally buy the author a coffee via WeChat (any amount):

<div align="center">
  <img src="docs/img/wechat_reward.jpg" alt="WeChat Tip QR Code" width="220">
  <br>
  <sub>All features are 100% free and open source with no paywalls. Tips are strictly voluntary and do not include 1-on-1 remote support or warranty.</sub>
</div>
