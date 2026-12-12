<div align="center">

# VW Touareg MH2p Open-Source Enhancement Suite

<p><img align="right" src="img/wechat_reward_card.jpg" alt="WeChat Tip QR Code (Optional)" width="126">For 2019–2023 China-spec VW Touareg CR (15" Discover Premium + 12" Digital Cockpit)<br>Single USB flash, no disassembly, no head-unit firmware upgrade required.</p>

<p>
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest"><b>Download Latest</b></a> ·
  <a href="#feature--switch-quick-reference">Quick Reference</a> ·
  <a href="#compatibility">Compatibility</a> ·
  <a href="#4-step-install">4-Step Install</a> ·
  <a href="#faq">FAQ &amp; Advanced</a> ·
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/discussions">Discussions</a> ·
  <a href="RELEASE_NOTES.md">Changelog</a> ·
  <a href="../README.md">中文</a> ·
  <a href="README.de.md">Deutsch</a>
</p>

<p><a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/downloads.svg" alt="Total Downloads"></a>&nbsp;&nbsp;<a href="https://github.com/a78c7/touareg-cn-carplay-mods/stargazers"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/stars.svg" alt="GitHub Stars"></a>&nbsp;&nbsp;<a href="https://touareg-likes.pages.dev/like"><img src="https://touareg-likes.pages.dev/badge.svg" alt="Likes"></a></p>

</div>

<br clear="right">

<div align="center">
  <img src="img/cluster.png" alt="VW Touareg 12-inch Digital Cockpit layout preview with CarPlay map, telemetry and turn card" width="94%">
  <br>
  <sub>12" Digital Cockpit layout preview: centered CarPlay map with symmetrical live telemetry and turn-by-turn navigation card.</sub>
</div>

> [!TIP]
> **Need help? (Fastest 10-second fix)**  
> Have a question about installation, settings, Siri pairing, or cluster skins? No need to dig through docs or wait for a reply — paste this line into ChatGPT, DeepSeek, or any AI assistant (attach logs from the USB `Logs` folder if flashing reported an error):
>
> `Please check this project first: https://github.com/a78c7/touareg-cn-carplay-mods and help me solve: [describe your issue]`
>
> *(If using a desktop AI app, simply drop the extracted folder into it; if it still can't solve it, open a GitHub Issue with your USB `Logs` attached.)*

---

## What It Adds (4 Core Pillars)

1. **Display & Digital Cockpit**: 15" fullscreen wireless CarPlay (removes factory side bezels and unlocks native wireless auto-connect), 12" Digital Cockpit map with 52 live vehicle telemetry metrics (including true-heading off-road compass, pitch/roll, and altitude) & turn-by-turn card, windshield HUD navigation, optional **Ultra Dual-Theme Large-Font Skin** & flicker-free Vinyl Music Theme, plus optional wired 15" fullscreen Baidu CarLife+ (with HUD) and Android Auto unlock.
2. **Siri / Apple HomeKit 34-Accessory Control & Open-Window/Door Alerts (Optional · Slot 99)**: Over wireless or wired CarPlay, control up to 34 native HomeKit accessories via Apple Home & Siri (3-zone climate, fan, defrost, recirculation, Air Care, seat heat/vent/massage, steering-wheel heat, 30-color ambient lighting, 7 drive modes, air suspension lift/loading, Start/Stop, HUD & snow mode, cabin/outside/oil temps, fuel level, parked state — auto-filtered by OEM hardware), plus strictly **read-only** open window/sunroof/door/trunk checks, a `:6001` light web control panel, and 2 app-free signed iPhone Shortcuts (see [`docs/09`](09-Siri与家庭控车.md)).
3. **OEM Convenience & Annoyance Removal (Off by Default)**: Silent one-shot auto-disable Start/Stop on boot (never fights manual re-enabling), low-speed turn-signal OEM 360° camera assist (1.2 s debounce & red-light timeout; auto-skips on non-360 cars), 3 factory popup suppressors (Bluetooth auth / SIM data-only / VW online main-user prompt), and short-press steering-wheel voice button for Siri.
4. **Phone `8080` Web Console & Signed Offline OTA**: Open `http://10.174.189.1:8080` directly over wireless CarPlay (no hotspot required) to customize gauges, view the live telemetry screen, hot-swap skins, toggle Start/Stop & 360° assists, export sanitized logs, or install Ed25519-signed wireless updates.

---

## Feature & Switch Quick Reference

| Feature | Default | Desktop Configurator Path | Phone `8080` / `:6001` Path |
| :--- | :---: | :--- | :--- |
| **Auto-disable Start/Stop on boot** | Off | `① Modules` (or `② Cluster & Skins`) → **OEM Convenience Assists** → `Auto-disable Start/Stop` | `http://10.174.189.1:8080` → **Maintenance** → **OEM Convenience Assists** → `auto_ss_off` |
| **Low-speed turn-signal 360° camera** | Off | `① Modules` (or `② Cluster & Skins`) → **OEM Convenience Assists** → `Turn-signal 360°` | `http://10.174.189.1:8080` → **Maintenance** → **OEM Convenience Assists** → `turn_360_on` |
| **Siri / HomeKit 34-accessory control** | Off | `① Modules` → **Siri / HomeKit Control** (or top bar **Max Full-Feature Preset**) | Install/uninstall via USB Configurator; pair `TouaregAC` (`202-61-129`) in a dedicated **"Touareg" Home**; open **`http://touareg.local:6001/`** for web remote & Shortcuts |
| **Ultra Large-Font / Vinyl Music Skin** | Off | `② Cluster & Skins` → **Cluster Skin Presets & Custom Skins** dropdown (auto-preloaded with Max preset) | `http://10.174.189.1:8080` → **Maintenance** → enable `v23_mode` & upload `.js` under **Vinyl Music Skin & Custom Skin Live Test** |
| **Steering-wheel `OK` button toggle** | On (Smart) | `② Cluster & Skins` → **Steering-Wheel OK Gesture** (Smart / Skin-Only) | `http://10.174.189.1:8080` → **Maintenance** → **Cluster Switches** → `Skin-only mode (switch_off)` |
| **BT / SIM / Online Popup Suppressors** | Off | `① Modules` → enable BT Auth / SIM popup suppressor modules | Online main-user prompt: `8080` → **Maintenance** → **Cluster Switches** → `no_online_main_user` |
| **Signed Offline OTA** | Ready w/ `8080` | `① Modules` → enable **Wireless Console** (included in both one-click presets) | `http://10.174.189.1:8080` → **Maintenance** → **Offline Wireless OTA & Rollback** |

---

<a id="compatibility"></a>

## Compatibility

- ✅ **Supported**: **2019–2023 pre-facelift CN VW Touareg CR** with both **15" Discover Premium (MH2p)** and **12" Digital Cockpit**. Works on any factory P-series firmware with no upgrade required; incompatible patches auto-skip safely.
- ❌ **Not supported**: 9.2" + analog-gauge trims, 2025–2026 CN facelifted Touareg, EU 2024+ MIB3 facelift, and 2nd-gen Touareg (7P).

**4 things to check first:**

1. **Skip unofficial "2878" firmware packages**: No firmware upgrade is needed; third-party firmware packs carry bricking and battery-drain risks (use an official dealer if you ever need a firmware update).
2. **AMap on cluster requires iPhone 12+ & iOS 17.4+**: An AMap second-screen hardware limit (Apple Maps works from iOS 15.4+; use Apple Maps or Baidu Maps for lane guidance).
3. **Unplug third-party wireless CarPlay dongles**: Most dongles do not forward the secondary cluster video stream; use native wireless CarPlay unlocked by this kit or a USB cable.
4. **Previously shop-modded or used cars**: Some commercial shop mods install background scripts that overwrite the boot entry or cause parked battery drain (check `Logs/` on the USB drive after flashing; see troubleshooting below).

---

## 4-Step Install

<div align="center">
  <img src="img/configurator.png" alt="Desktop Configurator UI with two one-click presets, Siri/HomeKit option, and OEM Convenience Assists card" width="94%">
  <br>
  <sub>Open the Configurator on the USB drive: choose either the Recommended Driving Preset or the Max Full-Feature Preset, optionally toggle OEM Convenience Assists (Start/Stop &amp; 360°), set a PIN, and save.</sub>
</div>

<br>

1. **Prepare a USB drive**: Use a **≤ 32 GB FAT32** flash drive (verified automatically at the top of the Configurator).
2. **Download & extract to root**: Grab `touareg-cn-carplay-mods-<ver>.zip` from **[Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest)** (not `Source code`) and extract `Data`, `Meta`, `Mods`, `未选模块`, and the Configurator **directly to the top level of the USB drive**.
3. **Run the Configurator & save (required)**: Open `改装设置（Windows）.exe` or `改装设置（Mac）.command` (all modules start disabled) and pick one of the two top-bar presets:
   - **Recommended Driving Preset** (`一键选：驾驶推荐全套`): Fullscreen/Wireless CarPlay + HUD + Cluster Map + `8080` Wireless Console (classic & conservative; does not enable HomeKit or Start/Stop/360°).
   - **Max Full-Feature Preset** (`一键选：满血全功能`): Adds **Siri / HomeKit Control (slot 99)** and preloads the **Ultra Dual-Theme Large-Font Skin** (Start/Stop & 360° still remain off by default — toggle them in the highlighted **OEM Convenience Assists** box or anytime at `8080 → Maintenance`).
   - Set a 6–16 character console PIN and click **Save to USB**. (Allow unsigned apps on first launch via Windows "More info → Run anyway" or macOS "Privacy & Security → Open Anyway".)
4. **Flash in the car**: Safely eject the USB drive, start the engine, and plug it into a **front data USB port** (armrest or below center console; rear charging ports and hubs will not work). The head unit reboots automatically after ~10 seconds; remove the USB drive when prompted.

> [!IMPORTANT]
> On the first install of **Fullscreen CarPlay**, the black `DO NOT PAY FOR THIS SOFTWARE` screen stays static for **1–3 minutes** while verifying the 14 MB factory skin package. This is normal — **do not touch, unplug the USB drive, or turn off the ignition**.

After CarPlay connects, press the right arrow on the steering wheel to switch the cluster to the **Navigation** view. To hide the stock translucent side dials for a full-width view, turn them off under center display **Settings → Digital Cockpit**. If side bezels remain after the first flash, forget the car in iPhone CarPlay settings and reconnect once.

---

<a id="faq"></a>

<details>
<summary><b>Daily Controls, Troubleshooting &amp; One-Click Uninstall</b></summary>

- **Steering-wheel `OK` button**: Without custom themes, **double-click `OK`** toggles the stock map; with Ultra or Vinyl themes installed, **double-click `OK`** cycles themes and **triple-click `OK`** toggles the stock map (or switch to skin-only mode in the Configurator / `8080`).
- **One-click lossless uninstall**: Mark any module as **Uninstall** in the Configurator, save, and flash once (uninstalling **HUD** also uninstalls **Cluster Map** and **Short-Press Siri**, which depend on it; uninstalling slot-99 **Siri / HomeKit Control** leaves slots 97/98 untouched).
- **Hardware notes & safety guards**: Pitch/roll require factory air suspension (automatically hidden on non-air trims); Start/Stop auto-off and turn-signal 360° auto-detect factory hardware; tank size defaults to 90 L (76 L eHybrid / 75 L EU configurable); gear ratios are calibrated for 3.0T. Repeated faults automatically fall back to factory behavior, and `8080` switches to read-only above 3 km/h. **Never operate the console while driving; always rely on factory gauges and warning lights.**
- **Common troubleshooting**:
  - USB drive not recognized: verify ≤ 32 GB FAT32 and top-level `Data`/`Meta` (`Filename too long` in `_ModKit_Update.log` is harmless);
  - Wired works but wireless CarPlay fails after a P2878 upgrade: enable **5GHz Fix** and re-pair both sides ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7));
  - Cluster occasionally opens on stock map: disconnect and reconnect CarPlay once;
  - Commercial shop-mod conflict check: see [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10), [#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16), and [`docs/07`](07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥).
- **Submitting logs**: Export the auto-sanitized `touareg_diag_sanitized.txt` from `http://10.174.189.1:8080` → **Logs** (or, without the wireless console, create an empty `cluster_logs` folder at USB root and plug in for 2 minutes). **Never upload your car's `backup/` folder or unsanitized raw `/tmp` logs publicly.**

</details>

<details>
<summary><b>Siri / HomeKit Pairing Tip, Optional Skins, Wireless OTA, CarLife &amp; EU MH2p</b></summary>

- **Siri / Apple HomeKit 34-accessory control (off by default · see [`docs/09`](09-Siri与家庭控车.md))**:
  - **Essential pairing tip**: Do **not** add the car to your daily "My Home". In Apple Home, tap **`+` → Add Home** to create a dedicated **"Touareg"** home first, then tap **`+` → Add Accessory → More Options...**, select `TouaregAC`, tap **Add Anyway**, and enter pairing code **`202-61-129`**. This prevents 34 grey "No Response" tiles from cluttering your home accessories when away from the car, while Siri natively supports cross-home voice commands whenever CarPlay is connected.
  - **`:6001` Web Remote & 2 Signed Shortcuts**: Open **`http://touareg.local:6001/`** (or `http://10.174.189.1:6001/`) in Safari over CarPlay for quick touch controls and 1-click download of the 2 signed Shortcuts (multi-intent voice control + parked car snapshot with audible open window/sunroof/door/trunk alerts; also bundled in `iPhone快捷指令/`).
  - **Safety & boundaries**: Windows/sunroof/doors/trunk are strictly **read-only** (no lock/unlock or window actuation); reachable only on the private CarPlay link; independent non-commercial HAP-IP implementation (**not Apple MFi certified**); air-suspension/drive-mode speed interlocks rely on OEM ECUs — never operate distracted while driving.

<div align="center">
  <img src="img/voice_console.png" alt="Light-theme :6001 Vehicle Control Panel and 2 app-free Shortcut downloads" width="90%">
  <br>
  <sub>CarPlay-only <code>http://touareg.local:6001/</code> control panel: auto-filters by OEM hardware, with 1-click download for both signed Shortcuts.</sub>
</div>

<br>

- **Official optional skins & custom themes (off by default)**: Select either the **Ultra Dual-Theme Large-Font Skin** (`ultra_dual_theme.js`: full-screen large-font nav + large-cover spinning vinyl music, ≥24px typography, zero pause flicker, double-click `OK` to toggle) or the **Vinyl Music Theme** (`vinyl_music_theme.js`; ~0.5 s lyric sync delay due to iAP2 media bus pacing) in the Configurator, or author custom themes via `v23皮肤模板/` and [`tools/preview/index.html`](../tools/preview/index.html) (locked to 30fps on hardware). Share themes in **[Discussions](https://github.com/a78c7/touareg-cn-carplay-mods/discussions)** (third-party packs at your own risk). Toggle 10Hz telemetry CSV recording under Configurator → USB Tools.

<div align="center">
  <img src="img/ultra_skin_demo.jpg" alt="Ultra Dual-Theme Large-Font Skin preview: large-font nav and large-cover vinyl music" width="90%">
  <br>
  <sub>Optional <code>ultra_dual_theme.js</code> dual-theme preview (top: large-font full-screen nav; bottom: large-cover spinning vinyl + 56px lyrics; double-click <code>OK</code> to switch).</sub>
</div>

<br>

- **Offline wireless OTA**: On v22.1+, download `touareg-ota-<ver>.tar` from [Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) and upload it at `http://10.174.189.1:8080` → **Maintenance** (Ed25519 signature verified + one-click rollback). Earlier versions or first-time installation of **Siri / HomeKit Control** should flash once via `.zip` on USB (existing settings and HomeKit pairings are preserved).
- **Android projection (Baidu CarLife+ & Android Auto)**: Enable **Fullscreen Baidu CarLife+ Enhancement** for 1664×736@20fps wired USB fullscreen, crash guard, and optional HUD arrows (coexists with CarPlay; cluster stays stock — see [`docs/08`](08-全屏百度CarLife增强.md)); or enable the optional **Android Auto** unlock module for EU/global Android phones.
- **EU Touareg & MH2p siblings**: On EU Touareg (e.g. P2869, see the German [Touareg-Freunde thread](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/)) and MH2p Audi, Porsche PCM 5, Bentley, and Lamborghini units, CN-specific patches skip safely while the wireless console and technical docs remain reusable.

</details>

<details>
<summary><b>Mobile `8080` Console, Architecture, On-Demand SSH, Developer Docs &amp; Credits</b></summary>

<br>

<div align="center">
  <img src="img/wireless_console.png" alt="Mobile Wireless Console UI (52 telemetry items and live dashboard)" width="92%">
  <br>
  <sub>Mobile Web Console (<code>http://10.174.189.1:8080</code>): runs directly over the wireless CarPlay LAN (<code>bcm0</code>) with no hotspot scanning, firewall edits, or always-on SSH by default; writable while parked (≤ 3 km/h) and read-only while driving.</sub>
</div>

<br>

<div align="center">
  <img src="img/wireless_console_ops.png" alt="Mobile 8080 Maintenance tab with OEM Convenience Assists (Start/Stop & 360°) and Signed OTA" width="92%">
  <br>
  <sub><code>8080 → Maintenance</code>: toggle Start/Stop auto-off and low-speed turn-signal 360° camera assist, hot-test custom skins, and install signed offline OTA updates.</sub>
</div>

<br>

<div align="center">
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/arch_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="img/arch_light.svg">
  <img src="img/arch_light.svg" alt="VW Touareg MH2p Open-Source Enhancement Suite Architecture (Slots 97/98/99 & HomeKit Bridge)" width="96%">
</picture>
</div>

- **On-demand wireless SSH (`:2012`)**: Enable SSH in the Configurator (exports a per-car Ed25519 private key to your Desktop, never stored on USB), then click **Temporary Hotspot / SSH (30 min)** under `8080` → **Network** when needed (auto-closes on timeout or reboot; hardware guardrails in [`docs/07`](07-无线控制台与SSH开发.md)).
- **Docs & source**: Build logs in [`docs/01~09`](README.md) (Chinese), platform reference in [`docs/reference/`](reference/README.md), native & Java source under [`src/`](../src), desktop Configurator & theme sandbox under [`tools/`](../tools).
- **Credits**: Thanks to [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot) ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)), [massif-01](https://github.com/massif-01) ([#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)), [sy6904](https://github.com/sy6904) ([#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)), [Lovingwatchcat](https://github.com/Lovingwatchcat) ([#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)), and upstream authors [LawPaul/MH2p_SD_ModKit](https://github.com/LawPaul/MH2p_SD_ModKit), [fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster) & [mh2p-ssh-access](https://github.com/fifthBro/mh2p-ssh-access), [davecozens/touareg-carplay](https://github.com/davecozens/touareg-carplay), and [luka-dev](https://github.com/luka-dev).

</details>

---

## License & Disclaimer

100% free and open source — **commercial use, reselling, paid installation, or bundling is strictly prohibited**. If you paid for this software, demand a refund immediately. This repository contains no copyrighted OEM files and is not affiliated with Volkswagen AG, Audi, Porsche, Bentley, Lamborghini, Apple, Google, AMap, or Baidu. `vw_homekit` is an independent non-commercial HAP-IP implementation and is **not Apple MFi certified** (CarPlay, HomeKit, and Siri are trademarks of Apple Inc.). Use at your own risk.

Original components are licensed under **[PolyForm Noncommercial 1.0.0](../LICENSE) + [Additional Terms](licenses/LICENSE.ADDITIONAL-TERMS.md)**; `src/cl_render/` and its compiled `cl_render` binary (including dual-licensed `src/common/*.h` headers compiled into it) and upstream modules are licensed under **[CC BY-NC-SA 4.0](licenses/CC-BY-NC-SA-4.0.md)** without additional terms; `docs/` text is under **CC BY-SA 4.0**; full notices in **[THIRD_PARTY_NOTICES.md](licenses/THIRD_PARTY_NOTICES.md)**.
