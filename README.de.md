<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/hero_banner_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/img/hero_banner_light.svg">
  <img src="docs/img/hero_banner.svg" alt="VW Touareg CR7 CarPlay & Digital Cockpit Mod-Kit" width="340">
</picture>

# VW Touareg CarPlay & Cockpit Mod-Kit

USB-Mod-Kit ohne Zerlegen für den chinesischen VW Touareg CR7 Vorfacelift (2019–2023, 15" Discover Premium + 12" Digital Cockpit). Direkt auf Serienfirmware installierbar.

<p>
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest"><b>Neueste Version</b></a> ·
  <a href="#kompatibilität--vor-dem-start">Kompatibilität</a> ·
  <a href="#installation-in-4-schritten">Installation</a> ·
  <a href="#faq--erweitert">FAQ</a> ·
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/discussions">Diskussionen</a> ·
  <a href="RELEASE_NOTES.md">Changelog</a> ·
  <a href="README.md">中文</a> ·
  <a href="README.en.md">English</a>
</p>

<p><a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/downloads.svg" alt="Downloads"></a>&nbsp;&nbsp;<a href="https://github.com/a78c7/touareg-cn-carplay-mods/stargazers"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/stars.svg" alt="Stars"></a>&nbsp;&nbsp;<a href="https://touareg-likes.pages.dev/like"><img src="https://touareg-likes.pages.dev/badge.svg" alt="Gefällt mir"></a></p>

<p><a href="#unterstuetzung"><img src="docs/img/badges/sponsor.svg" alt="WeChat-Spende: Freiwilliger Kaffee"></a></p>

</div>

<div align="center">
  <img src="docs/img/cluster.png" alt="Touareg 12-Zoll Digital Cockpit CarPlay-Karte, Fahrdaten und Abbiegekarte" width="94%">
  <br>
  <sub>12-Zoll Digital Cockpit: zentrierte CarPlay-Karte mit Echtzeit-Fahrdaten und Abbiegehinweisen.</sub>
</div>

---

## Funktionsumfang

- **15" Vollbild- & Wireless CarPlay**: Entfernt die schwarzen Seitenränder und aktiviert natives kabelloses CarPlay.
- **12" Digital Cockpit Karte & Telemetrie**: Projiziert Apple Karten, AMap oder Baidu Maps ins Kombiinstrument samt 51 Live-Fahrzeugwerten, Abbiegekarte und optionalen Custom-Themes.
- **Windschutzscheiben-HUD**: Überträgt Richtungspfeile, Distanzen und Straßennamen ins werkseitige HUD (erfordert Serien-HUD).
- **Störungsfreie Mobilkonsole & OTA**: Direkt über Wireless CarPlay unter `http://10.174.189.1:8080` öffnen (kein Hotspot nötig) für Anzeigen, Themes und Ed25519-signierte Offline-Updates.

Optional: kabelgebundenes **15" Vollbild-Baidu-CarLife+ mit HUD**, Blocker für Bluetooth-/SIM-Popups und kurzer Tastendruck auf die Sprachtaste für Siri.

---

<a id="notice"></a>

## Kompatibilität & vor dem Start

- **Unterstützt**: **CN VW Touareg CR7 Vorfacelift (2019–2023)** mit **15" Discover Premium (`MH2p_CN_VWG36_P*`) + 12" Digital Cockpit**. Läuft direkt auf jeder Serien-`P*`-Firmware; nicht passende Patches werden sicher übersprungen.
- **Nicht unterstützt**: 9,2" Discover Pro + Analoginstrumente, **CN Facelift 2025–2026 (Asterix)**, **EU Facelift MJ2024+ (MIB3)** sowie Touareg II (`7P`).

**Vier wichtige Hinweise:**

1. **Keine inoffiziellen `2878`-Firmwarepakete kaufen**: Direkt auf Serienfirmware installieren; inoffizielle Komplett-Firmware birgt Brick- und Ruhestrom-Risiken (Firmware-Updates nur beim VW-Händler).
2. **AMap im Cockpit erfordert iPhone 12+ & iOS 17.4+**: Herstellervorgabe von AMap (Apple Karten funktioniert ab `iOS 15.4+`; Fahrspurhinweise liefern Apple/Baidu Maps).
3. **Externe Wireless-CarPlay-Dongles abziehen**: Nachrüst-Dongles leiten den zweiten Bildschirm meist nicht weiter; natives Wireless CarPlay dieses Kits oder USB-Kabel verwenden.
4. **Bereits gewerblich codierte / gebrauchte Fahrzeuge**: Kommerzielle Pakete hinterlassen teils Auto-Restore-Skripte, die den Start blockieren oder die Batterie entladen. Nach dem Flashen `Logs/` auf dem Stick prüfen ([#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10), [`docs/07`](docs/07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥)).

---

## Installation in 4 Schritten

<div align="center">
  <img src="docs/img/configurator.png" alt="Touareg Offline-Konfigurator" width="94%">
  <br>
  <sub>Konfigurator auf dem USB-Stick starten, empfohlenes Fahrpaket wählen und speichern.</sub>
</div>

<br>

1. **USB-Stick vorbereiten**: **≤ 32 GB, FAT32** (Format und Wurzelverzeichnis prüft der Konfigurator automatisch).
2. **Ins Stammverzeichnis entpacken**: Unter **[Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest)** **`touareg-cn-carplay-mods-<ver>.zip`** laden (nicht `Source code`) und `Data`, `Meta`, `Mods`, `未选模块` sowie den Konfigurator direkt ins Stammverzeichnis legen.
3. **Konfigurator ausführen & speichern (Pflicht)**: `改装设置（Windows）.exe` oder `改装设置（Mac）.command` starten, empfohlenes Paket wählen, 6–16-stellige PIN vergeben und speichern (alle Module sind standardmäßig aus; bei Unsigniert-Hinweis unter Windows/macOS manuell freigeben).
4. **Im Fahrzeug flashen**: Stick sicher auswerfen → **Motor starten** → in einen **vorderen Daten-USB-Port** stecken (Mittelkonsole/Armlehne; keine Hubs/Verlängerungen). Nach ~10 s startet das Update automatisch mit mehreren Neustarts; Stick nach Aufforderung abziehen.

Nach CarPlay-Verbindung im Cockpit zur Navigationsansicht wechseln, um Karte und Datenboxen anzuzeigen; zum Ausblenden der seitlichen halbtransparenten Rundinstrumente/Anzeigefelder für die Vollbildkarte diese im 15"-Infotainment unter **Einstellungen → Kombiinstrument** deaktivieren. Bei anhaltenden schwarzen Rändern das Fahrzeug einmal in den iPhone-CarPlay-Einstellungen ignorieren und neu koppeln.

---

<a id="faq--erweitert"></a>

<details>
<summary><b>Bedienung, Fehlersuche & Rückbau</b></summary>

- **Lenkradtaste `OK`**: Intelligenter Wechsel integriert — Doppelklick auf `OK` wechselt zur Werkskarte (bei aktiven Custom-Themes: Doppelklick = nächstes Theme, Dreifachklick = Werkskarte).
- **Ein-Klick-Rückbau**: Im Konfigurator Module auf Deinstallieren setzen, speichern und einmal im Auto einstecken.
- **Hardware & Sicherheit**: Neigungswinkel erfordert Luftfederung; Tankvolumen standardmäßig `90 L` (EU `75 L`, CN eHybrid `76 L` im Konfigurator anpassbar). Laufzeit-Daemons nutzen einen RAM-basierten 3-Absturz-Schutz; die `8080`-Konsole sperrt oberhalb von `3 km/h` schreibgeschützt.
- **Diagnose bei Issues**: Bereinigtes Diagnosepaket (`touareg_diag_sanitized.txt`) über `http://10.174.189.1:8080` → Logs exportieren (**niemals den Ordner `backup/` veröffentlichen**). Bei 5-GHz-Wireless-Problemen nach `P9832 → P2878` den 5-GHz-Fix aktivieren ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)).

</details>

<details>
<summary><b>WLAN-OTA-Updates, Custom-Themes & EU-/MH2p-Fahrzeuge</b></summary>

- **Offline-WLAN-OTA**: Ab `v22.1+` einfach **`touareg-ota-<ver>.tar`** von [Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) unter `http://10.174.189.1:8080` hochladen (Ed25519-Signaturprüfung + Ein-Klick-Rollback). Ältere Stände (`≤ v22.01`) zuerst einmal per USB-`.zip` aktualisieren.
- **Custom-Cockpit-Themes (standardmäßig aus)**: Enthält `v23皮肤模板/` und Browser-Sandbox [`tools/preview/index.html`](tools/preview/index.html) (auf echter Hardware stabil auf `30fps` begrenzt). Austausch in **[Discussions](https://github.com/a78c7/touareg-cn-carplay-mods/discussions)**.

<div align="center">
  <img src="docs/img/v23_skin_demo.jpg" alt="Beispiel-Theme v23 (Musikcover & Songtext)" width="90%">
  <br>
  <sub>Mitgeliefertes Beispiel <code>apple_music_demo.js</code> aus der Browser-Sandbox (standardmäßig aus; Hardware läuft mit 30fps).</sub>
</div>

<br>

- **EU-Touareg & MH2p-Plattform**: CN-spezifische Patches überspringen auf EU-Touareg (z. B. `P2869`, siehe [Touareg-Freunde-Thread](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/)), Audi, Porsche PCM 5, Bentley und Lamborghini automatisch sicher; WLAN-Konsole und Technikdoku sind plattformweit nutzbar.

</details>

<details>
<summary><b>Architektur, On-Demand-SSH, Entwicklerdoku & Dank</b></summary>

<br>

<div align="center">
  <img src="docs/img/wireless_console.png" alt="MH2p 8080 Mobile WLAN-Konsole" width="92%">
</div>

<br>

<div align="center">
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/arch_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/img/arch_light.svg">
  <img src="docs/img/arch_light.svg" alt="MH2p Architekturdiagramm" width="96%">
</picture>
</div>

- **On-Demand-SSH (`:2012`)**: Optionaler Ed25519-Schlüssel pro Fahrzeug (Desktop-Ablage, nicht auf USB), bei Bedarf für 30 Min. unter `8080` → Netzwerk aktivierbar ([`docs/07`](docs/07-无线控制台与SSH开发.md#11-ai-无线开发边界与车机硬件护栏开发者与-ai-必读)).
- **Dokumentation & Quellcode**: Vollständige Techniknotizen unter [`docs/`](docs/README.md), Quellcode unter [`src/`](src) und [`tools/`](tools).
- **Dank**: An [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot) ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)), [massif-01](https://github.com/massif-01) ([#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)), [sy6904](https://github.com/sy6904) ([#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)), [Lovingwatchcat](https://github.com/Lovingwatchcat) ([#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)) sowie [LawPaul/MH2p_SD_ModKit](https://github.com/LawPaul/MH2p_SD_ModKit), [fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster), [davecozens/touareg-carplay](https://github.com/davecozens/touareg-carplay) und [luka-dev](https://github.com/luka-dev).

</details>

---

## Lizenz & Haftungsausschluss

Kostenlos und quelloffen ausschließlich für private, nicht-kommerzielle Nutzung (**kein Weiterverkauf, kein bezahltes Flashen**). Enthält keine urheberrechtlich geschützten OEM-Dateien; keine Verbindung zu Volkswagen AG, Apple Inc., Google LLC, AMap oder Baidu; Nutzung auf eigenes Risiko (`Volkswagen` und `Touareg` sind eingetragene Marken der Volkswagen AG; `CarPlay` ist eine Marke von Apple Inc.).

Eigenentwicklungen: **[PolyForm Noncommercial 1.0.0](LICENSE) + [Zusatzbedingungen](LICENSE.ADDITIONAL-TERMS.md)**. `src/cl_render/` (`cl_render`) und Upstream-Module: **[CC BY-NC-SA 4.0](LICENSES/CC-BY-NC-SA-4.0.md)** (ohne Zusatzbedingungen). `docs/`-Texte: **CC BY-SA 4.0**. Vollständige Hinweise in **[THIRD_PARTY_NOTICES.md](LICENSES/THIRD_PARTY_NOTICES.md)**.

---

<a id="unterstuetzung"></a>

## Projekt unterstützen

Wenn dir dieses Mod-Kit Zeit oder Umrüstkosten gespart hat, kannst du dem Autor freiwillig per WeChat einen Kaffee ausgeben (Betrag frei wählbar):

<div align="center">
  <img src="docs/img/wechat_reward.jpg" alt="WeChat-Spenden-QR-Code" width="220">
  <br>
  <sub>Alle Funktionen sind vollständig kostenlos und quelloffen ohne Bezahlschranken. Spenden sind rein freiwillig und beinhalten keinen 1:1-Support und keine Gewährleistung.</sub>
</div>
