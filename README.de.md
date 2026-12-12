<div align="center">

# VW Touareg CarPlay & Cockpit Mod-Kit

<p><img align="right" src="docs/img/wechat_reward_card.jpg" alt="WeChat Trinkgeld-QR-Code (freiwillig)" width="126">Für den VW Touareg CR (2019–2023, CN-Modell mit 15" Discover Premium + 12" Digital Cockpit)<br>Ein USB-Stick, kein Ausbau, kein Firmware-Update der Head-Unit nötig.</p>

<p>
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest"><b>Neueste Version</b></a> ·
  <a href="#kompatibilität">Kompatibilität</a> ·
  <a href="#installation-in-4-schritten">4 Schritte</a> ·
  <a href="#faq">FAQ &amp; Extras</a> ·
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/discussions">Diskussionen</a> ·
  <a href="RELEASE_NOTES.md">Changelog</a> ·
  <a href="README.md">中文</a> ·
  <a href="README.en.md">English</a>
</p>

<p><a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/downloads.svg" alt="Downloads gesamt"></a>&nbsp;&nbsp;<a href="https://github.com/a78c7/touareg-cn-carplay-mods/stargazers"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/stars.svg" alt="GitHub Stars"></a>&nbsp;&nbsp;<a href="https://touareg-likes.pages.dev/like"><img src="https://touareg-likes.pages.dev/badge.svg" alt="Likes"></a></p>

</div>

<br clear="right">

<div align="center">
  <img src="docs/img/cluster.png" alt="VW Touareg 12-Zoll Digital Cockpit Layout-Vorschau mit CarPlay-Karte, Telemetrie und Abbiegehinweisen" width="94%">
  <br>
  <sub>Layout-Vorschau im 12" Digital Cockpit: zentrierte CarPlay-Karte mit symmetrischer Live-Telemetrie und Abbiegekarte.</sub>
</div>

---

## Funktionsumfang

- **15" Vollbild & Wireless CarPlay**: Entfernt die seitlichen Balken auf dem Hauptbildschirm und schaltet natives kabelloses CarPlay frei.
- **12" Digital Cockpit Karte & 52 Live-Werte**: Projiziert Apple Karten, AMap oder Baidu Maps ins Kombiinstrument (mit automatischer Zentrierung), kombiniert mit 52 Live-Fahrzeugwerten (inkl. Offroad-Kompasskurs, Nick-/Rollwinkel und Höhe) sowie Abbiegekarte.
- **Head-up-Display (HUD)**: Spiegelt Abbiegepfeile, Distanz, Straßennamen und Fahrspuren in die Frontscheibe (erfordert werkseitiges HUD).
- **Smartphone-Webkonsole & Offline-OTA**: Bei verbundenem Wireless CarPlay einfach `http://10.174.189.1:8080` im Browser öffnen — Werte anpassen, Live-Telemetrie ansehen, Themes wechseln oder signierte Updates installieren, ohne Hotspot und ohne ständiges USB-Umstecken.

**Optionale Module (standardmäßig aus)**: Start/Stopp beim Start automatisch deaktivieren, automatische 360°-Kamera beim langsamen Abbiegen, drehendes Vinyl-Musik-Theme, kabelgebundenes 15" Vollbild-Baidu-CarLife+ mit HUD, Android Auto Freischaltung, Unterdrückung von 3 Werks-Popups (Bluetooth-Anmeldung / SIM-Datennutzung / Online-Hauptnutzer) sowie kurzer Druck auf die Sprachtaste für Siri.

---

<a id="kompatibilität"></a>

## Kompatibilität

- ✅ **Kompatibel**: **VW Touareg CR Vor-Facelift (CN 2019–2023)** mit **15" Discover Premium (MH2p)** und **12" Digital Cockpit**. Läuft auf jeder P-Firmware ohne Vorab-Update; unpassende Patches überspringen sicher. (EU-Touareg siehe FAQ unten.)
- ❌ **Nicht kompatibel**: 9,2"-Basismodelle mit Analogtacho, CN-Facelift 2025–2026, EU-Facelift ab MJ 2024 (MIB3) sowie Touareg II (7P).

**4 wichtige Hinweise vorab:**

1. **Keine inoffiziellen „2878“-Firmwarepakete kaufen**: Ein System-Update ist unnötig; inoffizielle Pakete bergen Brick- und Batterieentladungsrisiken (Firmware-Updates nur über die Vertragswerkstatt).
2. **AMap im Cockpit erfordert iPhone 12+ & iOS 17.4+**: Hardware-Grenze von AMap (Apple Karten läuft ab iOS 15.4+; für Spurführung Apple Karten oder Baidu Maps nutzen).
3. **Externe Wireless-CarPlay-Adapter abziehen**: Drittanbieter-Dongles leiten den zweiten Cockpit-Videostream meist nicht weiter; natives Wireless CarPlay oder USB-Kabel verwenden.
4. **Vorher gewerblich codierte Fahrzeuge / Gebrauchtwagen**: Manche Händler-Mods installieren Skripte, die den Boot-Eintrag zurücksetzen oder Ruhestrom verursachen (nach dem Flash `Logs/` auf dem Stick prüfen; Details in den FAQ).

---

## Installation in 4 Schritten

<div align="center">
  <img src="docs/img/configurator.png" alt="Desktop-Konfigurator" width="94%">
  <br>
  <sub>Konfigurator auf dem USB-Stick öffnen, empfohlenes Preset wählen, PIN festlegen und speichern — kein manuelles Bearbeiten von Dateien.</sub>
</div>

<br>

1. **USB-Stick vorbereiten**: **≤ 32 GB, FAT32** (wird oben im Konfigurator automatisch geprüft).
2. **Herunterladen & ins Root entpacken**: `touareg-cn-carplay-mods-<ver>.zip` aus **[Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest)** laden (nicht `Source code`) und `Data`, `Meta`, `Mods`, `未选模块` sowie den Konfigurator **direkt in die oberste Ebene des USB-Sticks** entpacken.
3. **Konfigurator ausführen & speichern (Pflicht)**: `改装设置（Windows）.exe` oder `改装设置（Mac）.command` starten, empfohlenes Preset wählen, eine 6–16-stellige PIN vergeben und **Auf USB speichern** klicken. Alle Module sind standardmäßig aus — ohne Speichern wird nichts installiert. (Beim Erststart ggf. unter Windows „Weitere Informationen → Trotzdem ausführen“ bzw. unter macOS „Datenschutz & Sicherheit → Dennoch öffnen“.)
4. **Im Fahrzeug flashen**: Stick sicher auswerfen, Motor starten und in einen **vorderen Daten-USB-Port** stecken (Mittelarmlehne oder unter dem Display; keine Ladeports/Hubs). Die Head-Unit startet nach ~10 Sekunden neu; Stick erst nach Aufforderung abziehen.

> [!IMPORTANT]
> Bei der Erstinstallation von **Fullscreen CarPlay** bleibt der schwarze `DO NOT PAY FOR THIS SOFTWARE`-Bildschirm **1–3 Minuten** scheinbar stehen, während das 14-MB-Werksskin-Paket geprüft wird. Das ist normal — **Stick nicht bewegen, nicht abziehen und Zündung nicht ausschalten**.

Nach CarPlay-Verbindung mit der rechten Lenkradtaste auf die Cockpit-Ansicht **Navigation** wechseln. Die halbtransparenten seitlichen Rundinstrumente lassen sich im Hauptdisplay unter **Einstellungen → Kombiinstrument** ausblenden. Falls nach dem ersten Flash noch Seitenränder bleiben, das Fahrzeug in den iPhone-CarPlay-Einstellungen ignorieren und einmal neu koppeln.

---

<a id="faq"></a>

<details>
<summary><b>Bedienung, Fehlersuche &amp; Rückbau</b></summary>

- **Lenkradtaste `OK`**: Ohne Custom-Theme schaltet **Doppelklick `OK`** auf die Werkskarte um; mit Custom-/Vinyl-Theme wechselt **Doppelklick `OK`** das Theme und **Dreifachklick `OK`** die Werkskarte (im Konfigurator oder auf `8080` auf reinen Theme-Wechsel umstellbar).
- **Verlustfreier Rückbau**: Gewünschte Module im Konfigurator auf **Deinstallieren** setzen, speichern und einmal flashen (**Wichtig**: Beim Entfernen von **HUD** werden die davon abhängigen Module **Cockpit-Karte** und **Siri-Kurzdruck** mit entfernt).
- **Hardware-Grenzen & Schutzmechanismen**: Nick-/Rollwinkel erfordern Luftfederung (ohne Luftfederung automatisch ausgeblendet); Start/Stopp-Deaktivierung und 360°-Abbiegeassistent erkennen die Fahrzeugausstattung automatisch; Tankinhalt standardmäßig 90 L (75 L EU / 76 L eHybrid einstellbar); Gangübersetzung auf 3.0T kalibriert. Bei wiederholten Fehlern fällt das System automatisch auf den Werkszustand zurück, und `8080` schaltet über 3 km/h auf schreibgeschützt. **Während der Fahrt niemals die Konsole bedienen; maßgeblich sind stets Werkstacho und Warnleuchten.**
- **Häufige Fehler**:
  - Stick wird nicht erkannt: ≤ 32 GB, FAT32 und `Data`/`Meta` direkt im Root prüfen (`Filename too long` in `_ModKit_Update.log` ist harmlos);
  - Kabel-CarPlay geht, Wireless nach P2878-Update nicht: **5GHz-Fix** aktivieren und neu koppeln ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7));
  - Cockpit startet gelegentlich auf Werkskarte: CarPlay einmal trennen und neu verbinden;
  - Konflikte mit früheren Händler-Mods: siehe [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10), [#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16) und [`docs/07`](docs/07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥).
- **Logs für Fehlermeldungen**: Unter `http://10.174.189.1:8080` → **Logs** das automatisch anonymisierte `touareg_diag_sanitized.txt` herunterladen (ohne Konsole einen leeren Ordner `cluster_logs` im USB-Root anlegen und 2 Minuten anstecken). **Niemals den Ordner `backup/` oder unbereinigte Roh-Logs öffentlich hochladen.**

</details>

<details>
<summary><b>WLAN-OTA-Updates, Vinyl-Theme, CarLife / Android Auto &amp; EU-/MH2p-Fahrzeuge</b></summary>

- **Offline-WLAN-OTA**: Ab v22.1+ einfach `touareg-ota-<ver>.tar` aus [Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) unter `http://10.174.189.1:8080` → **Wartung** hochladen (digital signiert mit Ein-Klick-Rollback). Ältere Versionen einmalig per `.zip` über USB aktualisieren (Einstellungen bleiben erhalten).
- **Vinyl-Musik-Theme & Custom-Themes (standardmäßig aus)**: Das integrierte drehende **Vinyl-Musik-Theme** (`vinyl_music_theme.js`, ca. 0,5 s Liedtext-Verzögerung durch den Medienbus der Head-Unit) lässt sich per Klick im Konfigurator aktivieren; eigene Themes können mit KI über `v23皮肤模板/` und die Browser-Sandbox [`tools/preview/index.html`](tools/preview/index.html) getestet werden (auf echter Hardware stabil auf 30fps begrenzt). Austausch in **[Discussions](https://github.com/a78c7/touareg-cn-carplay-mods/discussions)** (Drittanbieter-Pakete auf eigene Gefahr). Optionales 10Hz-CSV-Logging lässt sich im Konfigurator unter USB-Tools aktivieren.

<div align="center">
  <img src="docs/img/v23_skin_demo.jpg" alt="Vorschau des optionalen Vinyl-Musik-Themes mit Liedtext und Abbiegekarte" width="90%">
  <br>
  <sub>Optionales Doppel-Theme <code>vinyl_music_theme.js</code> in der Browser-Sandbox (standardmäßig aus; Hardware läuft mit 30fps, ca. 0,5 s Textverzögerung).</sub>
</div>

<br>

- **Android-Projektion (Baidu CarLife+ & Android Auto)**: Optionales **Vollbild-Baidu-CarLife+ mit HUD** (`1664×736@20fps` über USB-Kabel, Absturzschutz, parallel zu CarPlay; Kombiinstrument bleibt Serie — Details in [`docs/08`](docs/08-全屏百度CarLife增强.md)) sowie optionales **Android Auto**-Freischaltmodul.
- **EU-Touareg & MH2p-Plattform**: CN-spezifische Patches überspringen auf EU-Touareg (z. B. P2869, siehe [Touareg-Freunde-Thread](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/)) sowie MH2p-Modellen von Audi, Porsche PCM 5, Bentley und Lamborghini sicher; Webkonsole und Entwicklerdoku bleiben direkt nutzbar.

</details>

<details>
<summary><b>Webkonsole, Architektur, On-Demand-SSH, Entwicklerdoku &amp; Dank</b></summary>

<br>

<div align="center">
  <img src="docs/img/wireless_console.png" alt="Smartphone-Webkonsole (52 Telemetriewerte, Komfortfunktionen und Live-Dashboard)" width="92%">
  <br>
  <sub>Smartphone-Webkonsole (<code>http://10.174.189.1:8080</code>): läuft direkt über das Wireless-CarPlay-LAN (<code>bcm0</code>), ohne Hotspot-Scan, Firewall-Änderungen oder dauerhaftes SSH; im Stand (≤ 3 km/h) beschreibbar, während der Fahrt schreibgeschützt.</sub>
</div>

<br>

<div align="center">
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/arch_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/img/arch_light.svg">
  <img src="docs/img/arch_light.svg" alt="VW Touareg MH2p Mod-Architektur" width="96%">
</picture>
</div>

- **On-Demand-SSH (`:2012`)**: SSH im Konfigurator aktivieren (fahrzeugspezifischer Ed25519-Schlüssel landet auf dem Desktop, niemals auf dem Stick) und bei Bedarf unter `8080` → **Netzwerk** für 30 Minuten einschalten (schaltet nach Ablauf oder Neustart automatisch ab; Details in [`docs/07`](docs/07-无线控制台与SSH开发.md)).
- **Doku & Quellcode**: Praxisberichte in [`docs/01~08`](docs/README.md) (Chinesisch), Plattformreferenz in [`docs/reference/`](docs/reference/README.md), Quellcode unter [`src/`](src), Konfigurator & Theme-Sandbox unter [`tools/`](tools).
- **Dank**: An [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot) ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)), [massif-01](https://github.com/massif-01) ([#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)), [sy6904](https://github.com/sy6904) ([#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)), [Lovingwatchcat](https://github.com/Lovingwatchcat) ([#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)) sowie die Upstream-Autoren [LawPaul/MH2p_SD_ModKit](https://github.com/LawPaul/MH2p_SD_ModKit), [fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster) & [mh2p-ssh-access](https://github.com/fifthBro/mh2p-ssh-access), [davecozens/touareg-carplay](https://github.com/davecozens/touareg-carplay) und [luka-dev](https://github.com/luka-dev).

</details>

---

## Lizenz & Haftungsausschluss

100 % kostenlos und Open Source — **kommerzielle Nutzung, Weiterverkauf, bezahlte Installation oder Bündelung sind strikt untersagt**. Falls Sie dafür bezahlt haben, fordern Sie umgehend Ihr Geld zurück. Das Repository enthält keine urheberrechtlich geschützten OEM-Dateien und steht in keiner Verbindung zu Volkswagen AG, Audi, Porsche, Bentley, Lamborghini, Apple, Google, AMap oder Baidu. Nutzung auf eigene Gefahr.

Eigene Komponenten stehen unter **[PolyForm Noncommercial 1.0.0](LICENSE) + [Zusatzbedingungen](LICENSE.ADDITIONAL-TERMS.md)**; `src/cl_render/` samt kompiliertem `cl_render` (inkl. dual lizenzierter `src/common/*.h`-Header) sowie Upstream-Module stehen unter **[CC BY-NC-SA 4.0](LICENSES/CC-BY-NC-SA-4.0.md)** ohne Zusatzbedingungen; Dokumentation unter `docs/` steht unter **CC BY-SA 4.0**; vollständige Hinweise in **[THIRD_PARTY_NOTICES.md](LICENSES/THIRD_PARTY_NOTICES.md)**.
