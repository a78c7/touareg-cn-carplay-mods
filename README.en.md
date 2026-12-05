<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/hero_banner_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/img/hero_banner_light.svg">
  <img src="docs/img/hero_banner.svg" alt="VW Touareg (CR7 / MH2p) CarPlay & Cockpit Mods" width="340">
</picture>

# VW Touareg (CR7 / MH2p) CarPlay & Cockpit Mods

Single-USB, no-disassembly, no-firmware-upgrade toolkit unlocking wireless & full-screen CarPlay, full-screen Baidu CarLife enhancement, Windshield HUD navigation, Digital Cockpit map & live driving telemetry, plus phone-based wireless setup and updates.

<p>
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest"><b>Download v24.3.3</b></a> ·
  <a href="#features">Features</a> ·
  <a href="#4-step-usb-installation">4-Step Install</a> ·
  <a href="#compatibility">Compatibility</a> ·
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/discussions">Discussions & Community Mods</a> ·
  <a href="RELEASE_NOTES.md">Release Notes</a> ·
  <a href="README.md">简体中文</a> ·
  <a href="README.de.md">Deutsch</a>
</p>

<p><a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/downloads.svg" alt="Total Downloads"></a>&nbsp;&nbsp;<a href="https://github.com/a78c7/touareg-cn-carplay-mods/stargazers"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/stars.svg" alt="GitHub Stars"></a>&nbsp;&nbsp;<a href="https://touareg-likes.pages.dev/like?lang=en"><img src="https://touareg-likes.pages.dev/badge.svg?lang=en" alt="Like (no login required)"></a></p>

</div>

---

<div align="center">
  <img src="docs/img/cluster.png" alt="Touareg Digital Cockpit CarPlay map, bold driving telemetry boxes, and turn-by-turn card" width="92%">
  <br>
  <sub><i>CarPlay cluster layout: auto-centered map flanked by symmetrical bold driving telemetry boxes and a turn-by-turn card, with clearance reserved for the OEM top lane-guidance bar (lane guidance is provided by Baidu / Apple Maps; AMap does not yet send CarPlay lane data).</i></sub>
</div>

<br>

<div align="center">
  <img src="docs/img/carplay_preview.png" alt="Touareg 15-inch full-screen wireless CarPlay, stock side black-bar comparison, and borderless Windshield W-HUD optical projection mockup" width="92%">
  <br>
  <sub><i>15" full-screen CarPlay & Windshield W-HUD preview (100% synthetic UI mockup, zero personal data): removes factory side black bars to fill the 15" display, syncing Apple / AMap / Baidu navigation across the W-HUD and 12" Digital Cockpit.</i></sub>
</div>

<br>

https://github.com/user-attachments/assets/618e8fe2-e579-4aed-b9de-ab50b8576374

<div align="center">
  <sub><i>In-car demo video (click for audio; bilingual CN/EN subtitles; opening clip shows a custom cluster theme).</i></sub>
</div>

<br>

<details>
<summary><b>Optional for Wired Android Owners: Expand "15" Full-Screen Baidu CarLife+ & W-HUD" Preview</b></summary>

<br>

<div align="center">
  <img src="docs/img/carlife_preview.png" alt="Touareg full-screen Baidu CarLife+ enhancement, stock vs full-screen comparison, and borderless Windshield W-HUD optical projection mockup" width="92%">
  <br>
  <sub><i>CarLife enhancement preview (100% synthetic UI mockup, zero personal data): edge-to-edge 15" full-screen Baidu CarLife+ (stock 1024×480 letterboxed → 1664×736@20fps) with borderless optical Windshield W-HUD turn-by-turn projection (wired USB only; 12" Digital Cockpit remains stock; see <a href="docs/08-全屏百度CarLife增强.md">docs/08</a>).</i></sub>
</div>

</details>

---

## Features

No command line required — double-click the offline configurator on your USB drive, check the features you want, drag-and-drop your telemetry layout, and save (all modules ship disabled by default and can be cleanly uninstalled anytime):

<div align="center">
  <img src="docs/img/configurator.png" alt="Touareg offline desktop configurator UI with live 12-inch simulated Digital Cockpit" width="92%">
  <br>
  <sub><i>Desktop offline configurator (synthetic UI preview, zero personal data): sticky auto-compacting 12" simulated Touareg Digital Cockpit with live editing for 51 gauges, ambient colors, and custom themes.</i></sub>
</div>

<br>

| Category | Feature | What It Does | Compatibility |
| :--- | :--- | :--- | :---: |
| **Display & Projection** | **Full-Screen CarPlay** | Removes side black bars so CarPlay fills the 15" center screen (exact CRC table verified on `P2878`; other CN 15" `P*` builds such as `P2838`/`P2853`/`P9832` auto-adapt via strict bytecode fingerprinting and safely skip if mismatched) | CN Touareg `P*` |
| | **Wireless CarPlay** | Unlocks factory-inactive Wireless CarPlay for cable-free auto-connect | MH2p Generic |
| | **Android Auto** | Unlocks factory-inactive Android Auto (CN 2019–2023 pre-facelift ships without factory Android Auto) | MH2p Generic |
| | **Full-Screen Baidu CarLife** | Native 1:1 15" full-screen (`1664×736@20fps`), crash shield for modern CarLife+, blocks cluster activation popup, optional Bluetooth audio focus lock; pairs with Navigation to HUD for Windshield HUD turn arrows with 1s auto-clear on unplug; 100% independent from CarPlay (off by default; wired USB only — stock wireless CarLife is a stub; single-stream protocol, no 2nd-screen cluster map) | CN Touareg `P*` |
| **HUD & Cluster** | **Navigation to HUD** | Projects Apple Maps, AMap, or Baidu turn arrows, distance, street names, and lanes onto the Windshield HUD (requires factory HUD; works wired & wireless) | CN Touareg `P*` |
| | **Cluster Map + Driving Telemetry** | Displays live CarPlay map in the 12" Digital Cockpit (auto-centers AMap, supports steering-wheel zoom) with symmetrical 51-channel driving gauges (ambient accent color & dead-zero auto-fallback), navigation card, custom themes & music cover art (locked 30 fps zero-flicker in-car), and built-in two-state steering-wheel `OK` shortcut | CN Touareg `P*` |
| | **Voice Button Short-Press Siri (Experimental)** | Short-press the steering-wheel voice button to invoke Siri during CarPlay (factory long-press unchanged; on some firmwares short-press may also trigger factory voice control) | CN Touareg `P*` |
| **Wireless & Setup** | **Mobile Wireless Console** | **CarPlay zero-interference direct access**: open `http://10.174.189.1:8080` over Wireless CarPlay to edit gauges, switch themes, install signed offline OTA, and export diagnostics (no hotspot needed for Wireless CarPlay; wired CarPlay / CarLife or SSH can connect via optional on-demand 30-min Hotspot/SSH) | MH2p Generic |
| **Fixes & Noise** | **P2878 5 GHz Wireless Region Fix** | Only needed if upgrading legacy firmware (e.g. `P9832`) to `P2878` broke wireless CarPlay while wired still works | CN Touareg `P*` |
| | **Suppress Bluetooth "Enter Username" Popup** | Blocks the recurring Bluetooth login prompt without affecting calls, audio, or CarPlay | VW MH2p |
| | **Suppress "SIM for Data Only" Popup** | Blocks the recurring SIM data-only prompt during CarPlay without affecting mobile data or SOS | VW MH2p |

<details>
<summary><b>Recommended Presets for Most Owners</b></summary>

| Owner Profile | Recommended Selection | Notes |
| :--- | :--- | :--- |
| **Most Touareg owners** | Click the one-click preset **Driving Essentials** (Full-Screen + Wireless CarPlay + HUD + Cluster Map + **`8080` Zero-Interference Wireless Console**, with built-in smart `OK` key switching); add Short-Press Siri if desired | Set a 6–16 char PIN and save with zero hotspot needed; edit gauges, switch themes, and flash signed OTA from your phone |
| **Android owners (wired Baidu CarLife)** | Enable **Full-Screen Baidu CarLife** (off by default); also enable **Navigation to HUD** for windshield turn arrows | 100% independent from CarPlay; wired USB only, single-stream protocol (no 2nd-screen cluster map) |
| **Custom module pick + phone setup** | Enable **Mobile Wireless Console** (already included in **Driving Essentials**; leave SSH unchecked for daily use) | Direct `http://10.174.189.1:8080` over Wireless CarPlay; wired / CarLife users can optionally prefill a hotspot |
| **Annoying popups** | Enable **Suppress Bluetooth "Enter Username"** or **Suppress "SIM for Data Only"** as needed | Independent toggles, zero conflict |
| **Upgraded to P2878 and lost wireless** | Enable **P2878 5 GHz Wireless Region Fix** | Not needed on factory `P2878` units where wireless CarPlay already works after activation |

</details>

---

<a id="notice"></a>

## Compatibility

> [!IMPORTANT]
> **No Firmware Upgrade Needed — Flash Directly on Your Stock System!** 2019–2023 CN 15" Touareg models can install the full toolkit directly on stock `P*` firmware (including cross-version Full-Screen CarPlay auto-adaptation; if a skin build doesn't match cleanly it still safely skips without affecting anything else). **Never flash unofficial `2878` firmware files found online** — full system flashes risk bricking the head unit or introducing shop scripts that cause battery drain (use an official VW dealership if you ever want a firmware update).

| Category | Details |
| :--- | :--- |
| **Supported** | **Pre-facelift 3rd-gen Touareg (CN 2019–2023)** with **15" center screen + 12" Digital Cockpit** (works directly on stock `P*` builds; `P2878` is fully end-to-end verified, other CN 15" `P*` builds auto-adapt full-screen via bytecode fingerprinting and safely skip on mismatch; Wireless Console & docs apply across MH2p). |
| **Not Supported** | Base **9.2" Discover Pro trims** with analog gauges & no HUD (safely exits on plug-in without touching files); **CN 2025–2026 facelift (15.05" Asterix)** and **EU MY2024+ facelift (MIB3)**; **2nd-gen Touareg (7P)**. |
| **EU / Other MH2p Cars** | Touareg UI patches intentionally abort cleanly without modifying files on EU builds (e.g. `P2869`) or other MH2p brands; the architecture, source code, previewer, docs, and Wireless Console serve directly as a foundation (see the [Touareg-Freunde EU P2869 thread](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/)). |
| **iPhone & Cluster Map** | **AMap on Digital Cockpit (2nd screen)**: AMap officially requires **iPhone 12 or newer + iOS 17.4+** (with an updated AMap app); older iPhones or iOS versions only render on the center screen and send no 2nd-screen stream (Apple Maps supports cluster projection on `iOS 15.4+`).<br>**Wireless connection**: Use **factory Wireless CarPlay** unlocked by this toolkit (or wired USB) — most **aftermarket wireless CarPlay dongles (U2W adapters) do not forward the 2nd screen**, projecting only to the center screen while leaving the cluster blank. |

- **Trim & Powertrain Notes**: HUD navigation requires factory Windshield HUD; `pitch`/`roll` require air suspension (unavailable on non-air-suspension trims such as CN 2021–2022 eHybrid); fuel tank defaults to CN ICE `90 L` (set to `76 L` for CN eHybrid or `75 L` for EU stock); 8AT fallback gear ratios & gauge bar scales are calibrated on a 3.0TSI vehicle.
- **Safety & Free Use**: Built-in 3-crash zero-wear safe mode restores stock behavior automatically (zero eMMC writes on normal boots). Never operate settings while driving; always rely on factory instruments for speed and warnings. Strictly free, open-source, and **non-commercial** — demand a refund if you paid for it.
- **Previously Shop-Modified / Used Cars**: Some paid retrofit-shop packages leave behind a background auto-restore script that blocks open-source modules from starting on boot and has been confirmed to cause **underground-garage battery drain** ([#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)). Check USB `Logs/` after flashing for automatic detection (details in [`docs/07` Sec. 12](docs/07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥)).
- **Community Themes & Mods**: Custom `v23` cluster themes, gauge layouts, or EU/MH2p adaptations can be shared as `.zip` archives in **[GitHub Discussions](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/categories/%E8%87%AA%E5%88%B6%E5%8C%85%E4%B8%8E%E7%9A%AE%E8%82%A4%E5%88%86%E4%BA%AB)** (community uploads are not audited by the maintainer; verify firmware compatibility and use at your own risk).

---

## 4-Step USB Installation

1. **Prepare a USB Drive**: Use a **≤ 32 GB FAT32** USB drive (most new drives ship as FAT32 out of the box, and the configurator checks this automatically at the top — **only format to FAT32 if it isn't already**, no need to reformat every time).
2. **Extract to the USB Root**: Download the latest `zip` from **[Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest)** and extract all files directly to the top level of the USB drive (do **not** wrap inside an extra folder):
   ```text
   USB_ROOT/
   ├── Data/                          ← Must sit directly at USB root
   ├── Meta/                          ← Must sit directly at USB root
   ├── Mods/                          ← Empty by default; populated by the configurator
   ├── 未选模块/                       ← Holds all 12 module folders (HUD = VW_HUD_1 + VW_HUD_2)
   └── 改装设置（Windows）.exe / （Mac）.command
   ```
3. **Run the Configurator & Save (Required)**: Launch **`改装设置（Windows）.exe`** or **`改装设置（Mac）.command`** from the USB root (flashing without running it installs nothing):
   - Pick a preset or toggle modules (**Install / Uninstall / Ignore**), arrange telemetry boxes, or import custom `v23` themes;
   - If enabling **Mobile Wireless Console**, set a 6–16 character PIN and click **Save to USB** (no hotspot needed for daily Wireless CarPlay direct access at `http://10.174.189.1:8080`; hotspots are optional for on-demand SSH; macOS build strips `._*` AppleDouble files automatically).
4. **Flash In-Car**: Safely eject the USB drive → **start the engine** → plug into **either front data USB port** (center-armrest storage or under-console cubby; rear ports are charge-only; do not use USB hubs or extension cables). After ~10 seconds the unit reboots and flashes over a few minutes (**do not touch the screen**) → unplug when prompted.

> [!NOTE]
> - **Unsigned Binary Warning**: The desktop configurator has no commercial signing certificate (Windows: *More info → Run anyway*; macOS: *System Settings → Privacy & Security → Open Anyway*). Built by GitHub Actions from [`tools/configurator`](tools/configurator) with `SHA256SUMS.txt`; binds only to `127.0.0.1` and never connects to the internet.
> - **Upgrading from `v22.01` or Earlier**: Flash `v24.3.3` **once via USB** (preserves existing `cl.conf` and `web.pin`; if `web.pin` was never set, a 6-digit PIN displays on the cluster on first boot and clears after first login); wireless OTA resumes afterward.
> - **Black Borders After First Flash**: Tap *Forget This Car* in iPhone Bluetooth/CarPlay settings and reconnect once.

---

<details>
<summary><b>Daily Usage, AMap Notes, Troubleshooting & Uninstall</b></summary>

### Daily Controls
- **Cluster & HUD**: Use the right steering-wheel **left/right page buttons** to switch to the Navigation menu, and short-press **`VIEW`** (or use infotainment *Vehicle Settings → Digital Cockpit*) to hide the side dials; CarPlay projects automatically, syncs with night mode, and shifts up when ACC is active.
- **Steering-Wheel Shortcuts (Two-State `OK` Key)**: No standalone map-switch module is needed. By default (**Smart mode**): with custom themes installed, **double-tap `OK` (`480 ms` window)** switches themes and **triple-tap `OK`** toggles CarPlay/stock map; without custom themes, **double-tap `OK` (0-delay)** toggles CarPlay/stock map immediately. Enable **Focus Theme mode (`switch_off`)** in the configurator or `8080` console to disable stock-map toggling and switch themes on **0-delay double-tap `OK`**. Short-press voice invokes Siri when enabled (same functions on 2019–2020 physical and 2021–2023 capacitive steering wheels).
- **Browser Theme Reference Sandbox & Drive Logs**: Open [`tools/preview/index.html`](tools/preview/index.html) locally to check `1920×639` safe zones, verify `v23` theme data structures, or replay 10 Hz CSV logs (Canvas2D differs physically from Tegra K1 GLES2 — verify final visuals in-car; optional drive-log USB mode can be toggled in the configurator using a reliable brand-name drive in a front data USB port).

### Known AMap Quirks & Troubleshooting
- **AMap icon centering & zoom**: AMap offsets its car icon toward the destination (~3 cm); vision-based centering restores it below the clock within ~3s. AMap resets zoom level automatically on speed/junctions, and does not send CarPlay lane guidance (use Baidu Maps if lane arrows are needed).
- **Center Screen Works, But No Cluster Map (2nd Screen)**: (1) If Apple Maps projects to the cluster while AMap does not, verify **iPhone 12+ & iOS 17.4+** (AMap requirement); (2) if using an aftermarket wireless CarPlay dongle, unplug it and use factory Wireless CarPlay or wired USB (most dongles drop `altScreen`).
- **One-Click Uninstall**: Set unwanted modules to **Uninstall** in the configurator, save, and flash once (uninstalling HUD must also uninstall Cluster Map and Short-Press Siri; Full-Screen CarPlay uninstall now reverts in-place without disturbing coexisting Full-Screen CarLife).
- **Diagnostics for Issues**: Export a sanitized diagnostic bundle from `http://10.174.189.1:8080` over Wireless CarPlay (wired CarPlay / CarLife users can connect via optional phone hotspot; passwords/PINs/VINs/phones auto-redacted), or create a `cluster_logs` folder on a USB drive for 2 minutes; **never share your vehicle `backup` folder**.
- **Previously Shop-Modified Car (No Errors, But No Cluster Map / Battery Drain)**: Check `Logs/` on the USB drive after flashing — `WARN: suspected shop` indicates a leftover shop auto-restore script blocking startup. Cleanest fix is an official dealership stock firmware reflash; never use untrusted online firmware packs (technical details & targeted cleanup in [`docs/07` Sec. 12](docs/07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥)).

</details>

<details>
<summary><b>Mobile Wireless Console, System Architecture, Wireless SSH & Developer Docs</b></summary>

<br>

### Mobile Wireless Console (CarPlay Direct `http://10.174.189.1:8080`)

`VW_WiFi_Dev v24.2+` leaves `bcm2` hotspot scanning, `pf` firewall edits, and `sshd` **disabled by default on boot** for zero interference with Wireless CarPlay (`bcm0`). See **[`docs/07-无线控制台与SSH开发.md`](docs/07-无线控制台与SSH开发.md)**.

<div align="center">
  <img src="docs/img/wireless_console.png" alt="MH2p 8080 Mobile Wireless Console (synthetic preview)" width="92%">
  <br>
  <sub><i>Mobile Wireless Console (synthetic demo data): clean light UI with dark-mode toggle, parked-only lock (≤ 3 km/h), 51-channel gauges, CarPlay zero-interference mode with 30-min on-demand Hotspot/SSH, live Bento display, and Ed25519-signed offline OTA.</i></sub>
</div>

1. Install **Mobile Wireless Console** in the configurator and set a 6–16 char PIN (no hotspot needed; leave SSH unchecked unless developing).
2. While connected to Wireless CarPlay in-car, open **`http://10.174.189.1:8080`** (`X-Pin` header auth + parked-only lock `≤ 3 km/h`) to adjust layouts/themes, view live CAN telemetry, flash **Ed25519-signed & SHA-256 verified** offline `.tar` OTA with one-click rollback, or export sanitized diagnostics.

### System Architecture (MH2p Pipeline)

<div align="center">
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/arch_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/img/arch_light.svg">
  <img src="docs/img/arch_light.svg" alt="VW Touareg MH2p Mod Suite Architecture" width="96%">
</picture>
</div>

### Wireless SSH (`:2012`) & AI Development Guardrails

Enable key-only SSH (`:2012`) in the configurator (per-car Ed25519 key saved to Desktop `途锐无线SSH密钥/touareg_ed25519`, never stored on the USB drive). When debugging is needed, tap **Enable Temporary Hotspot / SSH (30 min)** in `http://10.174.189.1:8080` → **网络** (Hotspot / SSH) and connect via `root@touareg.local:2012` (auto-cleans after 30 min or reboot). Respect these QNX 6.6 / Tegra K1 hardware guardrails:
- **RAM (~2 GB) & `/tmp` (tmpfs)**: Never store large files or unbounded logs in `/tmp`; keep resident helper processes lean.
- **eMMC flash wear**: Keep `/mnt/app` read-only normally; never write high-frequency telemetry to `/mnt/app` or `/mnt/ota` (use `/tmp/dash.state` & `/tmp/cluster_cp.state`); write atomically via `.new` + `sync && mount -ur /mnt/app`. Never alter `/ifs`, `/mnt/system`, or CAN sleep power management.
- **Zero-flicker GLES2 rendering**: For custom cluster themes with live CarPlay map & music metadata, use `src/cl_render/v23_gles.c` (`v23_mode`, frozen QuickJS API + GLES2 + 3-slot cached copy & 3-slot private texture pool, locked 30 fps zero-flicker engine) or standalone `src/cl_render/gles60.c` (`capture=gles60`, dynamic `eglGetProcAddress`, never link `-lGLESv2`). Never run full-screen CPU loops in `dash.c`.

### Engineering Docs & Source Index

Full Chinese engineering guides (`docs/01–08`, including Baidu CarLife enhancement in `docs/08`) and MH2p platform reference (`docs/reference/R1–R5`, `CLUSTER_LAYOUT_SPEC.md`, each note tagged **Touareg-specific** vs **MH2p-generic** for VW Touareg, Audi, Porsche PCM 5, Bentley, Lamborghini LIS III) live in **[`docs/README.md`](docs/README.md)** alongside full source under [`src/`](src) and [`tools/`](tools).

</details>

<details>
<summary><b>Safety, License Details, Trademarks & Credits</b></summary>

### Safety, Unofficial Disclaimer & Trademarks
- **Zero-Wear Safety Fuse**: Covers J9 HMI, `cl_probe.so`, `clusterd`/`cl_render`, and `io-pkt` (3-crash automatic fallback with zero eMMC writes during normal boots). Always rely on factory gauges for speed and warning indicators.
- **Unofficial & Use at Your Own Risk**: Independent hobbyist research project unaffiliated with Volkswagen, Audi, Porsche, Bentley, Lamborghini, Apple, Google, AMap, or Baidu. Provided "AS IS" with no warranty; you assume all flashing and warranty risks. Rights holders may contact via [GitHub Issues](https://github.com/a78c7/touareg-cn-carplay-mods/issues).
- **Trademarks**: Volkswagen and Touareg are registered trademarks of Volkswagen AG. CarPlay is a trademark of Apple Inc., registered in the U.S. and other countries and regions.

### License Boundaries
- **Independent Original Components**: `src/hud-java`, `src/popup-filter-java`, `src/cluster-probe` (including independently rewritten `wired/cl_wired*.c`), `src/clusterd`, `src/touareg_netd`, `src/vhpatch`, `src/carlife`, `src/common`, `tools/`, and all `VW_*` scripts are licensed under **[PolyForm Noncommercial 1.0.0](LICENSE) + [Additional Non-Commercial Terms](LICENSE.ADDITIONAL-TERMS.md)** (no OEM VW/Apple binaries; reselling, paid flashing, or commercial bundling strictly prohibited); `docs/` text is licensed under **CC BY-SA 4.0**.
- **Adapted & Third-Party Components**: The adapted `src/cl_render/` codebase and compiled binary `cl_render` (without imposing Additional Terms; embedded `quickjs/` retains MIT, `dash_font.h` retains SIL OFL 1.1, and `stb_truetype.h` retains Public Domain / MIT), together with `dio_cluster.so`, ModKit, and optional LawPaul modules follow **[CC BY-NC-SA 4.0](LICENSES/CC-BY-NC-SA-4.0.md)**. Full attributions are listed in **[THIRD_PARTY_NOTICES.md](LICENSES/THIRD_PARTY_NOTICES.md)**.

### Credits
- **[luanqibazao0123-bot](https://github.com/luanqibazao0123-bot)** ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)): Inspired the `v21` bold sport gauge redesign and `60fps` cluster engine, and provided real-world `P2878` upgrade testing clues.
- **International Community**: Referenced by the German Touareg-Freunde community in the [EU MH2p P2869 cluster CarPlay thread](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/).
- **[LawPaul / MH2p SD ModKit](https://github.com/LawPaul/MH2p_SD_ModKit)** ([Site](https://lawpaul.github.io/MH2p_SD_ModKit_Site/)): USB ModKit framework and optional `AppleCarPlay` / `AndroidAuto` modules ([CC BY-NC-SA 4.0](LICENSES/CC-BY-NC-SA-4.0.md), incorporating [fifthBro/pcm5-androidauto-connect-fix](https://github.com/fifthBro/pcm5-androidauto-connect-fix)).
- **[fifthBro / mh2p-cluster](https://github.com/fifthBro/mh2p-cluster)** & **[mh2p-ssh-access](https://github.com/fifthBro/mh2p-ssh-access)**: Upstream `dio_cluster.so` (v0034) and `cl_render` base ([CC BY-NC-SA 4.0](LICENSES/CC-BY-NC-SA-4.0.md)).
- **[davecozens / touareg-carplay](https://github.com/davecozens/touareg-carplay)**: Full-screen geometry reference; **[luka-dev](https://github.com/luka-dev)**: `jxe2jar` and `qnx65-armv7-toolchain`.

</details>

---

## License

Independent original components are licensed under **[PolyForm Noncommercial 1.0.0](LICENSE) + [Additional Non-Commercial Terms](LICENSE.ADDITIONAL-TERMS.md)** (free, open-source, strictly non-commercial); `src/cl_render/` & `cl_render` and upstream modules follow **[CC BY-NC-SA 4.0](LICENSES/CC-BY-NC-SA-4.0.md)** (without Additional Terms); `docs/` text follows **CC BY-SA 4.0**; full third-party notices in **[THIRD_PARTY_NOTICES.md](LICENSES/THIRD_PARTY_NOTICES.md)**.
