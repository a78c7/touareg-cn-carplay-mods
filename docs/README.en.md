<div align="center">

# VW Touareg MH2p Open-Source Enhancement Suite

<p><img align="right" src="img/wechat_reward_card.jpg" alt="WeChat Tip QR Code (Optional)" width="126">For 2019–2023 China-spec VW Touareg CR (15" Discover Premium + 12" Digital Cockpit)<br><b>Siri / HomeKit Full-Car Voice Control</b> · 15" Fullscreen Wireless CarPlay · 12" Off-Road &amp; Vinyl Cockpit · Unified Mobile Portal · Single USB flash, 100% free &amp; open source.</p>

<p>
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest"><b>Download Latest</b></a> ·
  <a href="#compatibility">Compatibility</a> ·
  <a href="#4-step-install">4-Step Install</a> ·
  <a href="#faq">FAQ &amp; Docs</a> ·
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/discussions">Discussions</a> ·
  <a href="../README.md">中文</a> / <a href="README.de.md">Deutsch</a>
</p>

<p><a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/downloads.svg" alt="Total Downloads"></a>&nbsp;&nbsp;<a href="https://github.com/a78c7/touareg-cn-carplay-mods/stargazers"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/stars.svg" alt="GitHub Stars"></a>&nbsp;&nbsp;<a href="https://touareg-likes.pages.dev/like"><img src="https://touareg-likes.pages.dev/badge.svg" alt="Likes"></a></p>

</div>

<br clear="right">

<div align="center">
  <img src="img/cluster.png" alt="VW Touareg 12-inch Digital Cockpit layout preview with CarPlay map, telemetry and turn card" width="94%">
  <br>
  <sub>12" Digital Cockpit layout preview: centered CarPlay map with symmetrical live telemetry and turn-by-turn navigation card.</sub>
</div>

---

## [Flagship] Siri / Apple HomeKit 35-Accessory Voice Control

- **Hands-free full-car voice control (Optional · Slot 99)**: Over CarPlay, ask *"Hey Siri, set driver climate to 22°C / turn off A/C cooling / turn on driver massage / set ambient light to ice blue / switch to Sport mode"* — auto-filters up to 35 native HomeKit accessories by OEM hardware (3-zone climate, independent A/C compressor switch, seat heat/vent/massage, steering-wheel heat, 30-color ambient lighting, 7 drive modes, air suspension lift/loading, Start/Stop, HUD & snow mode).
- **Open window/sunroof/door/trunk alerts (100% read-only)**: Strictly read-only status checks (zero unlock or window actuation); triggers a parked snapshot and audible alert automatically on CarPlay disconnect if anything is left open.
- **Unified Owner Portal & 2 signed Shortcuts**: With the `8080` console installed, open **`http://touareg.local:8080`** (→ **Car Control**; native `:6001` stays quietly available for Shortcuts & standalone setups) in Safari over CarPlay to control the car and download both signed Shortcuts (multi-intent AI voice control with 5 massage programs × 3 intensities + parked check snapshot; see [`docs/09`](09-Siri与家庭控车.md)).

<div align="center">
  <img src="img/voice_console.png" alt="Light-theme :6001 Vehicle Control Panel and 2 app-free Shortcut downloads" width="620">
  <br>
  <sub>Native <code>http://touareg.local:6001/</code> light remote (kept active in background for Shortcuts &amp; standalone installs); 8080 users can control everything directly inside the unified <code>http://touareg.local:8080</code> portal below.</sub>
</div>

---

## 15" Fullscreen Wireless CarPlay · Pure-Black Off-Road &amp; Vinyl Cockpit · HUD

- **Fullscreen CarPlay + native wireless + windshield HUD**: Removes factory 15" side bezels, unlocks native wireless CarPlay auto-connect, and projects turn-by-turn arrows & distances from Apple Maps, AMap, or Baidu Maps onto the factory HUD.
- **12" Digital Cockpit map, pure-black OEM-style Off-Road HUD &amp; dual-theme skins**: Streams 52 live vehicle telemetry metrics (including true-heading compass, pitch/roll, altitude, and TPMS) and ships a built-in **pure-black OEM-style fullscreen Off-Road HUD** (auto-pops in Off-Road/Snow drive modes or cycles anytime via **steering-wheel Up/Down for skins, double-click `OK` for instant stock map**); supports transparent telemetry sideboxes over the stock cluster map (`dash_overlay` / `dash_overlay_native`) plus optional **Ultra Dual-Theme Large-Font Skin** (large-font nav + spinning vinyl with 56px lyrics, ~0.5 s lyric pacing delay over iAP2).
- **Android projection options**: Optional wired 15" fullscreen **Baidu CarLife+ Enhancement** (with crash guard and HUD arrows; see [`docs/08`](08-全屏百度CarLife增强.md)) and optional **Android Auto** unlock coexist cleanly with CarPlay.

<div align="center">
  <img src="img/offroad_hud_demo.jpg" alt="Pure-black OEM-style fullscreen Off-Road HUD live capture on 12-inch Digital Cockpit" width="880">
  <br>
  <sub><b>Pure-Black OEM-Style Fullscreen Off-Road HUD (live car capture)</b>: gearbox/oil temps, altitude, pitch &amp; roll, TPMS &amp; front-wheel steering angle, and 5-level air-suspension indicator; auto-pops in Off-Road/Snow or anytime via steering-wheel Up/Down.</sub>
</div>

<br>

<div align="center">
  <img src="img/ultra_skin_demo.jpg" alt="Ultra Dual-Theme Large-Font Skin preview: large-font nav and large-cover vinyl music" width="880">
  <br>
  <sub>Optional <code>ultra_dual_theme.js</code> dual-theme preview: top — large-font full-screen nav; bottom — large-cover spinning vinyl + 56px lyrics.</sub>
</div>

---

## Unified `8080` Owner Portal · Per-Ignition Start/Stop Off · 360° Assists

- **One portal for Car Control, Cluster &amp; Settings (Add to Home Screen PWA)**: Open `http://touareg.local:8080` (or `http://10.174.189.1:8080`) in Safari over wireless CarPlay and tap **Share → Add to Home Screen** for a full-screen app-like experience. Three clean tabs (**Car Control / Cluster / Settings**) unify vehicle controls, 52 cluster metrics, skin hot-swap, live telemetry, and sanitized logs (cluster/system/OTA strictly read-only above 3 km/h; PIN-authenticated cabin comfort controls stay usable by passengers while driving).
- **OEM convenience &amp; annoyance removal (Off by default)**: Auto-disable Start/Stop on every KL15 ignition cycle (never triggers at red-light stops or fights manual re-enabling), fast low-speed turn-signal &amp; front-radar OEM 360° camera triggers that hand off cleanly to OEM auto-exit (auto-skips on non-360 cars), 3 factory popup suppressors, and short-press steering-wheel voice button for Siri.
- **Signed offline wireless OTA**: Once `8080` is installed, apply future updates directly under **Settings → Offline Wireless OTA** with Ed25519 signature verification and one-click rollback.

<div align="center">
  <img src="img/wireless_console.png" alt="Unified 8080 Owner Portal: Car Control & Forget-Close Snapshot on left, Skins & Cluster Config on right" width="620">
  <br>
  <sub><code>http://touareg.local:8080</code> Unified Owner Portal (Car Control / Cluster / Settings): supports Safari Add-to-Home-Screen full-screen launch over CarPlay LAN (<code>bcm0</code>), with zero hotspot scanning, firewall edits, or always-on SSH.</sub>
</div>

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
  <img src="img/configurator.png" alt="Desktop Configurator UI with two one-click presets, Siri/HomeKit option, and OEM Convenience Assists card" width="880">
  <br>
  <sub>Open the Configurator on the USB drive: choose either the Recommended Driving Preset or the Max Full-Feature Preset, optionally toggle OEM Convenience Assists (Start/Stop &amp; 360°), set a PIN, and save.</sub>
</div>

<br>

1. **Prepare a USB drive**: Use a **≤ 32 GB FAT32** flash drive (verified automatically at the top of the Configurator).
2. **Download & extract to root**: Grab `touareg-cn-carplay-mods-<ver>.zip` from **[Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest)** (not `Source code`) and extract `Data`, `Meta`, `Mods`, `未选模块`, and the Configurator **directly to the top level of the USB drive**.
3. **Run the Configurator & save (required)**: Open `改装设置（Windows）.exe` or `改装设置（Mac）.command` (all modules start disabled) and pick one of the two top-bar presets:
   - **Recommended Driving Preset** (`一键选：驾驶推荐全套`): Fullscreen/Wireless CarPlay + HUD + Cluster Map + `8080` Wireless Console (classic & conservative; does not enable HomeKit or Start/Stop/360°).
   - **Max Full-Feature Preset** (`一键选：满血全功能`): Adds **Siri / HomeKit Control (slot 99)** and preloads the **Ultra Dual-Theme Large-Font Skin** (Start/Stop & 360° still remain off by default — toggle them in the highlighted **OEM Convenience Assists** box or anytime at `http://touareg.local:8080` → **Settings**).
   - Set a 6–16 character console PIN and click **Save to USB**. (Allow unsigned apps on first launch via Windows "More info → Run anyway" or macOS "Privacy & Security → Open Anyway".)
4. **Flash in the car**: Safely eject the USB drive, start the engine, and plug it into a **front data USB port** (armrest or below center console; rear charging ports and hubs will not work). The head unit reboots automatically after ~10 seconds; remove the USB drive when prompted.

> [!IMPORTANT]
> On the first install of **Fullscreen CarPlay**, the black `DO NOT PAY FOR THIS SOFTWARE` screen stays static for **1–3 minutes** while verifying the 14 MB factory skin package. This is normal — **do not touch, unplug the USB drive, or turn off the ignition**.

After CarPlay connects, press the right arrow on the steering wheel to switch the cluster to the **Navigation** view. To hide the stock translucent side dials for a full-width view, turn them off under center display **Settings → Digital Cockpit**. If side bezels remain after the first flash, forget the car in iPhone CarPlay settings and reconnect once.

> [!TIP]
> **Need help? (Fastest 10-second fix)**  
> Have a question about installation, settings, Siri pairing, or cluster skins? No need to dig through docs or wait for a reply — paste this line into ChatGPT, DeepSeek, or any AI assistant (attach logs from the USB `Logs` folder if flashing reported an error):
>
> `Please check this project first: https://github.com/a78c7/touareg-cn-carplay-mods and help me solve: [describe your issue]`
>
> *(If using a desktop AI app, simply drop the extracted folder into it; if it still can't solve it, open a GitHub Issue with your USB `Logs` attached.)*

---

<a id="faq"></a>

<details>
<summary><b>Feature &amp; Switch Quick Reference</b></summary>

<br>

| Feature | Default | Desktop Configurator Path | Phone `8080` / `:6001` Path |
| :--- | :---: | :--- | :--- |
| **Siri / HomeKit 35-accessory control** | Off | `① Modules` → **Siri / HomeKit Control** (or top bar **Max Full-Feature Preset**) | Install/uninstall via USB Configurator; pair `TouaregAC` (`202-61-129`) in a dedicated **"Touareg" Home**; open **`http://touareg.local:8080`** → **Car Control** (`:6001` if 8080 not installed) |
| **Off-Road HUD / Ultra / Vinyl Skins** | Off-Road built-in<br>Engine opt-in | `② Cluster & Skins` → **Cluster Skin Presets & Custom Skins**, auto Off-Road HUD & idle skin (`v23_idle`) | `http://touareg.local:8080` → **Cluster** for skin switch & `.js` hot-test/save; **Settings** for `offroad_auto` / `v23_idle` |
| **Stock-Map Telemetry Overlay** | Off | `② Cluster & Skins` → enable `dash_overlay` (optional `dash_overlay_native` when toggling to stock map) | `http://touareg.local:8080` → **Settings** → `dash_overlay` / `dash_overlay_native` |
| **Per-Ignition Auto Start/Stop Off** | Off | `① Modules` (or `② Cluster & Skins`) → **OEM Convenience Assists** → `Auto-disable Start/Stop` | `http://touareg.local:8080` → **Settings** → `auto_ss_off` |
| **Turn-Signal & Radar 360° Camera** | Off | `① Modules` (or `② Cluster & Skins`) → **OEM Convenience Assists** → `Turn-signal 360°` / `Radar 360°` | `http://touareg.local:8080` → **Settings** → `turn_360_on` / `radar_360_on` |
| **Unified Steering-Wheel Keys** | On (Zero-switch) | **Up/Down (▲/▼)** switches skins (incl. Off-Road HUD), **Double-click `OK`** toggles stock map immediately | Automatically restores native stock map zoom when viewing stock map |
| **BT / SIM / Online Popup Suppressors** | Off | `① Modules` → enable BT Auth / SIM popup suppressor modules | Online main-user prompt: `8080` → **Settings** → `no_online_main_user` |
| **Signed Offline OTA** | Ready w/ `8080` | `① Modules` → enable **Wireless Console** (included in both one-click presets) | `http://touareg.local:8080` → **Settings** → **Offline Wireless OTA** (legacy: Maintenance; rollback & diag under **Advanced**) |

</details>

<details>
<summary><b>Daily Controls, Siri Dedicated-Home Pairing Tip, Troubleshooting &amp; Uninstall</b></summary>

- **Essential Siri / HomeKit pairing tip (see [`docs/09`](09-Siri与家庭控车.md))**:
  - Do **not** add the car to your daily "My Home". In Apple Home, tap **`+` → Add Home** to create a dedicated **"Touareg"** home first, then tap **`+` → Add Accessory → More Options...**, select `TouaregAC`, tap **Add Anyway**, and enter **`202-61-129`**. This keeps 35 grey "No Response" tiles out of your home when parked away, while Siri natively supports cross-home voice commands over CarPlay.
  - **Unified remote & safety boundaries**: Open **`http://touareg.local:8080`** (→ **Car Control**, or **`http://touareg.local:6001/`** if `8080` is not installed) in Safari over CarPlay to control the car and download both signed Shortcuts (also bundled in `iPhone快捷指令/`). Windows/sunroof/doors/trunk are strictly **read-only**; reachable only on the private CarPlay link; independent non-commercial HAP-IP implementation (**not Apple MFi certified**); speed interlocks rely on code guardrails + OEM ECUs — never operate distracted while driving.
- **Unified steering-wheel keys & custom themes**: While CarPlay cluster is active, **Up/Down (▲/▼)** switches skins (including built-in Off-Road HUD, Ultra & Vinyl themes) and **double-click `OK`** switches instantly to the stock map (or exits auto Off-Road HUD); stock map zoom resumes automatically on the stock map. Author custom 30fps themes via `v23皮肤模板/` and [`tools/preview/index.html`](../tools/preview/index.html), or share them in **[Discussions](https://github.com/a78c7/touareg-cn-carplay-mods/discussions)** (third-party packs at your own risk). Toggle 10Hz CSV telemetry under Configurator → USB Tools.
- **Offline wireless OTA & one-click lossless uninstall**:
  - On v22.1+, download `touareg-ota-<ver>.tar` from [Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) and upload it at `8080 → Settings` (legacy: `Maintenance`; Ed25519 verified + one-click rollback). Earlier versions or updates to **Siri / HomeKit Control** should flash once via `.zip` on USB (existing settings and HomeKit pairings are preserved).
  - Mark any module as **Uninstall** in the Configurator, save, and flash once (uninstalling **HUD** also uninstalls **Cluster Map** and **Short-Press Siri**; uninstalling slot-99 **Siri / HomeKit Control** leaves slots 97/98 untouched).
- **Hardware limits, Android projection & EU MH2p siblings**:
  - Pitch/roll require factory air suspension (auto-hidden otherwise); Start/Stop auto-off and turn-signal 360° auto-detect OEM hardware; tank defaults to 90 L (76 L eHybrid / 75 L EU configurable); gear ratios are calibrated for 3.0T. Repeated faults fall back safely to stock, and `8080` locks to read-only above 3 km/h. **Never operate the console while driving; always rely on factory gauges and warning lights.**
  - Wired fullscreen Baidu CarLife+ (`1664×736@20fps`, crash guard, optional HUD; cluster stays stock — see [`docs/08`](08-全屏百度CarLife增强.md)) and Android Auto coexist independently with CarPlay. On EU Touareg (e.g. P2869, see [Touareg-Freunde thread](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/)) and MH2p Audi, Porsche PCM 5, Bentley, and Lamborghini units, CN-specific patches skip safely.
- **Common troubleshooting & logs**:
  - USB drive not recognized: verify ≤ 32 GB FAT32 and top-level `Data`/`Meta` (`Filename too long` in `_ModKit_Update.log` is harmless);
  - Wired works but wireless fails after a P2878 upgrade: enable **5GHz Fix** and re-pair both sides ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7));
  - Cluster occasionally opens on stock map: reconnect CarPlay once; shop-mod conflicts: see [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10), [#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16), and [`docs/07`](07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥);
  - Export sanitized `touareg_diag_sanitized.txt` from `8080 → Settings → Advanced & Diagnostics` (legacy: `8080 → Logs`, or create an empty `cluster_logs` folder at USB root and plug in for 2 minutes). **Never upload `backup/` or unsanitized raw logs publicly.**

</details>

<details>
<summary><b>8080 Settings &amp; OTA Tab, Architecture, On-Demand SSH, Developer Docs &amp; Credits</b></summary>

<br>

<div align="center">
  <img src="img/wireless_console_ops.png" alt="Mobile 8080 Settings tab with OEM Convenience Assists, Off-Road HUD, Stock-Map Overlay, and Signed OTA" width="620">
  <br>
  <sub><code>8080 → Settings</code>: live toggles for Start/Stop, 360° assists, Off-Road HUD, and stock-map overlay, plus signed offline OTA updates with engineering options tucked under Advanced &amp; Diagnostics.</sub>
</div>

<br>

<div align="center">
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/arch_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="img/arch_light.svg">
  <img src="img/arch_light.svg" alt="VW Touareg MH2p Open-Source Enhancement Suite Architecture (Slots 97/98/99 & HomeKit Bridge)" width="92%">
</picture>
</div>

- **Full changelog**: [`docs/RELEASE_NOTES.md`](RELEASE_NOTES.md).
- **On-demand wireless SSH (`:2012`)**: Enable SSH in the Configurator (exports a per-car Ed25519 private key to your Desktop, never stored on USB), then click **Temporary Hotspot / SSH (30 min)** under `8080 → Settings → Advanced & Diagnostics` when needed (auto-closes on timeout or reboot; hardware guardrails in [`docs/07`](07-无线控制台与SSH开发.md)).
- **Docs & source**: Build logs in [`docs/01~09`](README.md) (Chinese), platform reference in [`docs/reference/`](reference/README.md), native & Java source under [`src/`](../src), desktop Configurator & theme sandbox under [`tools/`](../tools).
- **Credits**: Thanks to [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot) ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)), [massif-01](https://github.com/massif-01) ([#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)), [sy6904](https://github.com/sy6904) ([#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)), [Lovingwatchcat](https://github.com/Lovingwatchcat) ([#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)), and upstream authors [LawPaul/MH2p_SD_ModKit](https://github.com/LawPaul/MH2p_SD_ModKit), [fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster) & [mh2p-ssh-access](https://github.com/fifthBro/mh2p-ssh-access), [davecozens/touareg-carplay](https://github.com/davecozens/touareg-carplay), and [luka-dev](https://github.com/luka-dev).

</details>

---

<a id="sister-project"></a>

## Sister Project: OBD BLE Blackbox (Zero-Drain Diagnostic Logger)

If you have a spare Android phone and a BLE OBD-II dongle (e.g., Vgate vLinker MC+) and want to log deeper powertrain ECU/TCU telemetry that the head unit does not expose (boost pressure, knock/ignition timing pull, intercooler IAT / EGT, rail pressure, DTCs, and 12V battery trends) — **without flashing the head unit and with a strict 100% read-only ECU guardrail** — check out my independent open-source project **[a78c7/obd-ble-blackbox](https://github.com/a78c7/obd-ble-blackbox/blob/main/README.en.md)** (works on any OBD-II vehicle, wakes in 3–5 s via hardware BLE filters and exits to zero idle drain when parked, with local CSV export, Python telemetry plots, and optional self-hosted cloud upload).

<details>
<summary><b>Expand Web Dashboard &amp; Diagnostic Previews (3 Sanitized Synthetic-Data Demos)</b></summary>

<br>

<div align="center">
  <img src="img/obd_blackbox_overview.jpg" alt="OBD diagnostic overview dashboard with health score, peak metrics and multi-trip trends (sanitized demo)" width="780">
  <br>
  <sub><b>Health Overview &amp; Multi-Trip Trends</b>: health score, peak boost/power/torque/rail cards, LTFT stability trends, and read-only ECU/TCU summary.</sub>
</div>

<br>

<div align="center">
  <img src="img/obd_blackbox_dyno.jpg" alt="OBD trip archive, Virtual Dyno curve and auto-detected acceleration pulls (sanitized demo)" width="780">
  <br>
  <sub><b>Trip Archive &amp; Virtual Dyno</b>: RPM-aligned estimated power/torque/boost curves with automatically extracted full-throttle pulls.</sub>
</div>

<br>

<div align="center">
  <img src="img/obd_blackbox_deep.jpg" alt="OBD 4-chart synchronized telemetry deep dive (sanitized demo)" width="780">
  <br>
  <sub><b>4-Chart Synchronized Deep Dive</b>: linked zoom across boost/RPM/torque, timing/lambda, IAT/coolant/EGT, and rail pressure/fuel trims.</sub>
</div>

<br>

> *Note: Previews above show a light-theme web dashboard rendered purely with sanitized synthetic demo data (no real vehicle data or timestamps). The open-source repo includes the zero-drain Android logger APK (local-only or private-cloud mode), zero-dependency Python analysis/plotting scripts (`analyze_obd.py` / `trend_obd.py`), and a self-hosted receiver — see [a78c7/obd-ble-blackbox](https://github.com/a78c7/obd-ble-blackbox/blob/main/README.en.md).*

</details>

---

## License & Disclaimer

100% free and open source — **commercial use, reselling, paid installation, or bundling is strictly prohibited**. If you paid for this software, demand a refund immediately. This repository contains no copyrighted OEM files and is not affiliated with Volkswagen AG, Audi, Porsche, Bentley, Lamborghini, Apple, Google, AMap, or Baidu. `vw_homekit` is an independent non-commercial HAP-IP implementation and is **not Apple MFi certified** (CarPlay, HomeKit, and Siri are trademarks of Apple Inc.). Use at your own risk.

Original components are licensed under **[PolyForm Noncommercial 1.0.0](../LICENSE) + [Additional Terms](licenses/LICENSE.ADDITIONAL-TERMS.md)**; `src/cl_render/` and its compiled `cl_render` binary (including dual-licensed `src/common/*.h` headers compiled into it) and upstream modules are licensed under **[CC BY-NC-SA 4.0](licenses/CC-BY-NC-SA-4.0.md)** without additional terms; `docs/` text is under **CC BY-SA 4.0**; full notices in **[THIRD_PARTY_NOTICES.md](licenses/THIRD_PARTY_NOTICES.md)**.
