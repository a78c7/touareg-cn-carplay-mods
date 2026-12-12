<div align="center">

# VW Touareg MH2p Open-Source-Komplettpaket

<p><img align="right" src="img/wechat_reward_card.jpg" alt="WeChat Trinkgeld-QR-Code (freiwillig)" width="126">Für den VW Touareg CR (2019–2023, CN-Modell mit 15" Discover Premium + 12" Digital Cockpit)<br>Ein USB-Stick, kein Ausbau, kein Firmware-Update der Head-Unit nötig.</p>

<p>
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest"><b>Neueste Version</b></a> ·
  <a href="#funktions--und-schalter-schnellübersicht">Schnellübersicht</a> ·
  <a href="#kompatibilität">Kompatibilität</a> ·
  <a href="#installation-in-4-schritten">4 Schritte</a> ·
  <a href="#faq">FAQ &amp; Extras</a> ·
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/discussions">Diskussionen</a> ·
  <a href="RELEASE_NOTES.md">Changelog</a> ·
  <a href="../README.md">中文</a> ·
  <a href="README.en.md">English</a>
</p>

<p><a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/downloads.svg" alt="Downloads gesamt"></a>&nbsp;&nbsp;<a href="https://github.com/a78c7/touareg-cn-carplay-mods/stargazers"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/stars.svg" alt="GitHub Stars"></a>&nbsp;&nbsp;<a href="https://touareg-likes.pages.dev/like"><img src="https://touareg-likes.pages.dev/badge.svg" alt="Likes"></a></p>

</div>

<br clear="right">

<div align="center">
  <img src="img/cluster.png" alt="VW Touareg 12-Zoll Digital Cockpit Layout-Vorschau mit CarPlay-Karte, Telemetrie und Abbiegehinweisen" width="94%">
  <br>
  <sub>Layout-Vorschau im 12" Digital Cockpit: zentrierte CarPlay-Karte mit symmetrischer Live-Telemetrie und Abbiegekarte.</sub>
</div>

> [!TIP]
> **Fragen oder Probleme? (Lösung in 10 Sekunden)**  
> Bei Fragen zu Installation, Einstellungen, Siri-Kopplung oder Cockpit-Themes müssen Sie keine langen Anleitungen lesen — senden Sie einfach diesen Satz an ChatGPT, DeepSeek oder eine andere KI (bei Flash-Fehlern einfach die Datei aus dem USB-Ordner `Logs` mit anhängen):
>
> `Bitte lies zuerst dieses Projekt: https://github.com/a78c7/touareg-cn-carplay-mods und hilf mir direkt bei: [hier Ihr Problem beschreiben]`
>
> *(Mit einer Desktop-KI können Sie auch einfach den entpackten Ordner direkt hineinziehen; falls das Problem bleibt, erstellen Sie ein GitHub-Issue mit den `Logs` vom USB-Stick.)*

---

## Funktionsumfang (4 Kernbereiche)

1. **Display & Digital Cockpit**: 15" Vollbild & natives Wireless CarPlay (ohne seitliche Balken), 12" Digital-Cockpit-Karte mit 52 Live-Fahrzeugwerten (inkl. Offroad-Kompasskurs, Nick-/Rollwinkel und Höhe) samt Abbiegekarte, Head-up-Display (HUD), optionales **Ultra-Dual-Theme mit großer Schrift** & flimmerfreies Vinyl-Musik-Theme sowie optionales kabelgebundenes 15" Vollbild-Baidu-CarLife+ (mit HUD) und Android Auto.
2. **Siri / Apple HomeKit (34 Zubehörteile & Offen-Warnung, optional · Slot 99)**: Über Wireless- oder Kabel-CarPlay bis zu 34 native HomeKit-Zubehörteile per Apple Home & Siri steuern (3-Zonen-Klima, Gebläse, Entfrosten, Umluft, Air Care, Sitzheizung/-belüftung/-massage, Lenkradheizung, 30-Farben-Ambientelicht, 7 Fahrmodi, Luftfederung Hoch/Laden, Start/Stopp, HUD & Schneemodus, Temperatur-/Tank-/Park-Sensoren — automatisch nach Werksausstattung gefiltert), plus rein **lesende** Offen-Warnung für Fenster/Schiebedach/Türen/Heckklappe, `:6001`-Webpanel und 2 signierte Kurzbefehle (siehe [`docs/09`](09-Siri与家庭控车.md)).
3. **Werks-Komfort & Weniger Störungen (standardmäßig aus)**: Start/Stopp beim Start einmalig still deaktivieren (kämpft nie gegen manuelles Wiedereinschalten), automatische Werks-360°-Kamera beim langsamen Abbiegen (1,2 s Entprellung & Ampel-Timeout; ohne 360°-Hardware automatisch übersprungen), Unterdrückung von 3 Werks-Popups (Bluetooth-Anmeldung / SIM-Datennutzung / Online-Hauptnutzer) sowie kurzer Druck auf die Sprachtaste für Siri.
4. **Smartphone-Webkonsole `8080` & Signiertes Offline-OTA**: Direkt über Wireless CarPlay `http://10.174.189.1:8080` öffnen (kein Hotspot nötig) — Werte anpassen, Live-Telemetrie ansehen, Themes wechseln, Start/Stopp & 360° umschalten, anonymisierte Logs exportieren oder Ed25519-signierte Updates installieren.

---

## Funktions- und Schalter-Schnellübersicht

| Funktion | Standard | Desktop-Konfigurator Pfad | Smartphone `8080` / `:6001` Pfad |
| :--- | :---: | :--- | :--- |
| **Start/Stopp beim Start aus** | Aus | `① Module` (oder `② Cockpit & Themes`) → **Werks-Komfortfunktionen** → `Start/Stopp deaktivieren` | `http://10.174.189.1:8080` → **Wartung** → **Werks-Komfortfunktionen** → `auto_ss_off` |
| **360°-Kamera beim Abbiegen** | Aus | `① Module` (oder `② Cockpit & Themes`) → **Werks-Komfortfunktionen** → `360°-Abbiegeassistent` | `http://10.174.189.1:8080` → **Wartung** → **Werks-Komfortfunktionen** → `turn_360_on` |
| **Siri / HomeKit (34 Zubehörteile)** | Aus | `① Module` → **Siri / HomeKit-Steuerung** (oder Kopfzeile **Voll-Preset**) | Installation/Rückbau per USB-Konfigurator; `TouaregAC` (`202-61-129`) in eigenem Zuhause **„Touareg“** koppeln; **`http://touareg.local:6001/`** für Webpanel & Kurzbefehle |
| **Ultra-Großschrift / Vinyl-Theme** | Aus | `② Cockpit & Themes` → **Theme-Vorlagen & Custom-Themes** (im Voll-Preset voreingestellt) | `http://10.174.189.1:8080` → **Wartung** → `v23_mode` aktivieren & `.js` unter **Vinyl-Musik-Theme & Custom-Theme-Test** hochladen |
| **Lenkradtaste `OK`** | Ein (Smart) | `② Cockpit & Themes` → **Lenkradtaste OK** (Smart / Nur Theme-Wechsel) | `http://10.174.189.1:8080` → **Wartung** → **Cockpit-Schalter** → `Nur Theme-Wechsel (switch_off)` |
| **BT / SIM / Online-Popups aus** | Aus | `① Module` → BT-Anmeldung / SIM-Popup-Filter aktivieren | Online-Hauptnutzer: `8080` → **Wartung** → **Cockpit-Schalter** → `no_online_main_user` |
| **Signiertes Offline-OTA** | Mit `8080` aktiv | `① Module` → **Webkonsole** aktivieren (in beiden Presets enthalten) | `http://10.174.189.1:8080` → **Wartung** → **Offline-OTA & Rollback** |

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
  <img src="img/configurator.png" alt="Desktop-Konfigurator mit zwei Presets, Siri/HomeKit-Modul und Komfort-Karte" width="94%">
  <br>
  <sub>Konfigurator auf dem USB-Stick öffnen: Empfohlenes Fahr-Preset oder Voll-Preset wählen, Werks-Komfortfunktionen (Start/Stopp &amp; 360°) bei Bedarf anhaken, PIN festlegen und speichern.</sub>
</div>

<br>

1. **USB-Stick vorbereiten**: **≤ 32 GB, FAT32** (wird oben im Konfigurator automatisch geprüft).
2. **Herunterladen & ins Root entpacken**: `touareg-cn-carplay-mods-<ver>.zip` aus **[Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest)** laden (nicht `Source code`) und `Data`, `Meta`, `Mods`, `未选模块` sowie den Konfigurator **direkt in die oberste Ebene des USB-Sticks** entpacken.
3. **Konfigurator ausführen & speichern (Pflicht)**: `改装设置（Windows）.exe` oder `改装设置（Mac）.command` starten (alle Module sind standardmäßig aus) und eines der beiden Presets wählen:
   - **Empfohlenes Fahr-Preset** (`一键选：驾驶推荐全套`): Vollbild-/Wireless-CarPlay + HUD + Cockpit-Karte + `8080`-Webkonsole (klassisch, ohne HomeKit und ohne Start/Stopp-/360°-Änderung).
   - **Voll-Preset** (`一键选：满血全功能`): Ergänzt **Siri / HomeKit-Steuerung (Slot 99)** sowie das voreingestellte **Ultra-Dual-Theme** (Start/Stopp & 360° bleiben standardmäßig aus — bei Bedarf im hervorgehobenen Komfort-Bereich oder später unter `8080 → Wartung` zuschalten).
   - 6–16-stellige PIN vergeben und **Auf USB speichern** klicken. (Beim Erststart ggf. unter Windows „Weitere Informationen → Trotzdem ausführen“ bzw. unter macOS „Datenschutz & Sicherheit → Dennoch öffnen“.)
4. **Im Fahrzeug flashen**: Stick sicher auswerfen, Motor starten und in einen **vorderen Daten-USB-Port** stecken (Mittelarmlehne oder unter dem Display; keine Ladeports/Hubs). Die Head-Unit startet nach ~10 Sekunden neu; Stick erst nach Aufforderung abziehen.

> [!IMPORTANT]
> Bei der Erstinstallation von **Fullscreen CarPlay** bleibt der schwarze `DO NOT PAY FOR THIS SOFTWARE`-Bildschirm **1–3 Minuten** scheinbar stehen, während das 14-MB-Werksskin-Paket geprüft wird. Das ist normal — **Stick nicht bewegen, nicht abziehen und Zündung nicht ausschalten**.

Nach CarPlay-Verbindung mit der rechten Lenkradtaste auf die Cockpit-Ansicht **Navigation** wechseln. Die halbtransparenten seitlichen Rundinstrumente lassen sich im Hauptdisplay unter **Einstellungen → Kombiinstrument** ausblenden. Falls nach dem ersten Flash noch Seitenränder bleiben, das Fahrzeug in den iPhone-CarPlay-Einstellungen ignorieren und einmal neu koppeln.

---

<a id="faq"></a>

<details>
<summary><b>Bedienung, Fehlersuche &amp; Rückbau</b></summary>

- **Lenkradtaste `OK`**: Ohne Custom-Theme schaltet **Doppelklick `OK`** auf die Werkskarte um; mit Ultra- oder Vinyl-Theme wechselt **Doppelklick `OK`** das Theme und **Dreifachklick `OK`** die Werkskarte (im Konfigurator oder auf `8080` auf reinen Theme-Wechsel umstellbar).
- **Verlustfreier Rückbau**: Gewünschte Module im Konfigurator auf **Deinstallieren** setzen, speichern und einmal flashen (**Wichtig**: Beim Entfernen von **HUD** werden die davon abhängigen Module **Cockpit-Karte** und **Siri-Kurzdruck** mit entfernt; das Entfernen von Slot-99 **Siri / HomeKit** lässt Slots 97/98 unberührt).
- **Hardware-Grenzen & Schutzmechanismen**: Nick-/Rollwinkel erfordern Luftfederung (ohne Luftfederung automatisch ausgeblendet); Start/Stopp-Deaktivierung und 360°-Abbiegeassistent erkennen die Fahrzeugausstattung automatisch; Tankinhalt standardmäßig 90 L (75 L EU / 76 L eHybrid einstellbar); Gangübersetzung auf 3.0T kalibriert. Bei wiederholten Fehlern fällt das System automatisch auf den Werkszustand zurück, und `8080` schaltet über 3 km/h auf schreibgeschützt. **Während der Fahrt niemals die Konsole bedienen; maßgeblich sind stets Werkstacho und Warnleuchten.**
- **Häufige Fehler**:
  - Stick wird nicht erkannt: ≤ 32 GB, FAT32 und `Data`/`Meta` direkt im Root prüfen (`Filename too long` in `_ModKit_Update.log` ist harmlos);
  - Kabel-CarPlay geht, Wireless nach P2878-Update nicht: **5GHz-Fix** aktivieren und neu koppeln ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7));
  - Cockpit startet gelegentlich auf Werkskarte: CarPlay einmal trennen und neu verbinden;
  - Konflikte mit früheren Händler-Mods: siehe [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10), [#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16) und [`docs/07`](07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥).
- **Logs für Fehlermeldungen**: Unter `http://10.174.189.1:8080` → **Logs** das automatisch anonymisierte `touareg_diag_sanitized.txt` herunterladen (ohne Konsole einen leeren Ordner `cluster_logs` im USB-Root anlegen und 2 Minuten anstecken). **Niemals den Ordner `backup/` oder unbereinigte Roh-Logs öffentlich hochladen.**

</details>

<details>
<summary><b>Siri / HomeKit-Koppeltipp, Optionale Themes, WLAN-OTA, CarLife &amp; EU-/MH2p-Fahrzeuge</b></summary>

- **Siri / Apple HomeKit-Steuerung (standardmäßig aus · Details in [`docs/09`](09-Siri与家庭控车.md))**:
  - **Wichtiger Koppeltipp**: Fügen Sie das Fahrzeug **nicht** zu Ihrem normalen „Mein Zuhause“ hinzu. Legen Sie in Apple Home über **`+` → Zuhause hinzufügen** zuerst ein eigenes Zuhause **„Touareg“** an, tippen Sie dort auf **`+` → Gerät hinzufügen → Weitere Optionen …**, wählen Sie `TouaregAC`, bestätigen **Trotzdem hinzufügen** und geben **`202-61-129`** ein. So bleiben die 34 Kacheln beim Verlassen des Autos aus Ihrem privaten Zuhause heraus, während Siri bei verbundenem CarPlay nativ zuhause-übergreifend reagiert.
  - **`:6001`-Steuerpanel & 2 Kurzbefehle**: Im CarPlay-Betrieb **`http://touareg.local:6001/`** (oder `http://10.174.189.1:6001/`) in Safari öffnen — dort lassen sich Funktionen direkt steuern und beide signierten Kurzbefehle (Sprachsteuerung + Park-Snapshot mit akustischer Offen-Warnung für Fenster/Schiebedach/Türen/Heckklappe; auch unter `iPhone快捷指令/`) per Klick laden.
  - **Sicherheit & Grenzen**: Fenster/Schiebedach/Türen/Heckklappe sind rein **lesend** (kein Entriegeln oder Fensterfahren); nur über den privaten CarPlay-Link erreichbar; unabhängige, nicht-kommerzielle HAP-IP-Implementierung (**nicht Apple-MFi-zertifiziert**); Geschwindigkeitssperren für Luftfederung/Fahrmodi liegen bei den Werks-Steuergeräten — während der Fahrt nicht ablenken lassen.

<div align="center">
  <img src="img/voice_console.png" alt="Helles :6001-Fahrzeug-Steuerpanel und Downloadbereich für 2 Kurzbefehle" width="90%">
  <br>
  <sub>CarPlay-internes Steuerpanel <code>http://touareg.local:6001/</code>: automatische Hardware-Filterung und Direktdownload der 2 signierten Kurzbefehle.</sub>
</div>

<br>

- **Offizielle optionale Themes & Custom-Themes (standardmäßig aus)**: Im Konfigurator das **Ultra-Dual-Theme mit großer Schrift** (`ultra_dual_theme.js`: Vollbild-Navi mit großer Schrift + drehendes Vinyl-Musik-Theme, Schriftgröße ≥24px, ohne Pausen-Flackern, Wechsel per Doppelklick `OK`) oder das **Vinyl-Musik-Theme** (`vinyl_music_theme.js`; ca. 0,5 s Liedtext-Verzögerung durch den iAP2-Medienbus) aktivieren; eigene Themes über `v23皮肤模板/` und [`tools/preview/index.html`](../tools/preview/index.html) testen (Hardware stabil auf 30fps begrenzt). Austausch in **[Discussions](https://github.com/a78c7/touareg-cn-carplay-mods/discussions)** (Drittanbieter-Pakete auf eigene Gefahr). Optionales 10Hz-CSV-Logging unter Konfigurator → USB-Tools.

<div align="center">
  <img src="img/ultra_skin_demo.jpg" alt="Vorschau des Ultra-Dual-Themes: Großschrift-Navigation und Großcover-Vinyl-Musik" width="90%">
  <br>
  <sub>Optionales <code>ultra_dual_theme.js</code> Dual-Theme (oben: Großschrift-Vollbild-Navi; unten: Großcover-Vinyl + 56px Liedtext; Wechsel per Doppelklick <code>OK</code>).</sub>
</div>

<br>

- **Offline-WLAN-OTA**: Ab v22.1+ einfach `touareg-ota-<ver>.tar` aus [Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) unter `http://10.174.189.1:8080` → **Wartung** hochladen (Ed25519-signiert mit Ein-Klick-Rollback). Ältere Versionen sowie die Erstinstallation von **Siri / HomeKit-Steuerung** einmalig per `.zip` über USB flashen (Einstellungen und HomeKit-Kopplungen bleiben erhalten).
- **Android-Projektion (Baidu CarLife+ & Android Auto)**: Optionales **Vollbild-Baidu-CarLife+ mit HUD** (`1664×736@20fps` über USB-Kabel, Absturzschutz, parallel zu CarPlay; Kombiinstrument bleibt Serie — Details in [`docs/08`](08-全屏百度CarLife增强.md)) sowie optionales **Android Auto**-Freischaltmodul.
- **EU-Touareg & MH2p-Plattform**: CN-spezifische Patches überspringen auf EU-Touareg (z. B. P2869, siehe [Touareg-Freunde-Thread](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/)) sowie MH2p-Modellen von Audi, Porsche PCM 5, Bentley und Lamborghini sicher; Webkonsole und Entwicklerdoku bleiben direkt nutzbar.

</details>

<details>
<summary><b>Webkonsole `8080`, Architektur, On-Demand-SSH, Entwicklerdoku &amp; Dank</b></summary>

<br>

<div align="center">
  <img src="img/wireless_console.png" alt="Smartphone-Webkonsole (52 Telemetriewerte und Live-Dashboard)" width="92%">
  <br>
  <sub>Smartphone-Webkonsole (<code>http://10.174.189.1:8080</code>): läuft direkt über das Wireless-CarPlay-LAN (<code>bcm0</code>), ohne Hotspot-Scan, Firewall-Änderungen oder dauerhaftes SSH; im Stand (≤ 3 km/h) beschreibbar, während der Fahrt schreibgeschützt.</sub>
</div>

<br>

<div align="center">
  <img src="img/wireless_console_ops.png" alt="Webkonsole Wartungsseite mit Werks-Komfortfunktionen (Start/Stopp & 360°) und Offline-OTA" width="92%">
  <br>
  <sub><code>8080 → Wartung</code>: Start/Stopp-Deaktivierung und 360°-Abbiegeassistent live umschalten, Themes testen und signierte Offline-OTA-Updates einspielen.</sub>
</div>

<br>

<div align="center">
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/arch_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="img/arch_light.svg">
  <img src="img/arch_light.svg" alt="VW Touareg MH2p Open-Source-Komplettpaket Architektur (Slots 97/98/99 & HomeKit)" width="96%">
</picture>
</div>

- **On-Demand-SSH (`:2012`)**: SSH im Konfigurator aktivieren (fahrzeugspezifischer Ed25519-Schlüssel landet auf dem Desktop, niemals auf dem Stick) und bei Bedarf unter `8080` → **Netzwerk** für 30 Minuten einschalten (schaltet nach Ablauf oder Neustart automatisch ab; Details in [`docs/07`](07-无线控制台与SSH开发.md)).
- **Doku & Quellcode**: Praxisberichte in [`docs/01~09`](README.md) (Chinesisch), Plattformreferenz in [`docs/reference/`](reference/README.md), Quellcode unter [`src/`](../src), Konfigurator & Theme-Sandbox unter [`tools/`](../tools).
- **Dank**: An [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot) ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)), [massif-01](https://github.com/massif-01) ([#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)), [sy6904](https://github.com/sy6904) ([#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)), [Lovingwatchcat](https://github.com/Lovingwatchcat) ([#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)) sowie die Upstream-Autoren [LawPaul/MH2p_SD_ModKit](https://github.com/LawPaul/MH2p_SD_ModKit), [fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster) & [mh2p-ssh-access](https://github.com/fifthBro/mh2p-ssh-access), [davecozens/touareg-carplay](https://github.com/davecozens/touareg-carplay) und [luka-dev](https://github.com/luka-dev).

</details>

---

## Lizenz & Haftungsausschluss

100 % kostenlos und Open Source — **kommerzielle Nutzung, Weiterverkauf, bezahlte Installation oder Bündelung sind strikt untersagt**. Falls Sie dafür bezahlt haben, fordern Sie umgehend Ihr Geld zurück. Das Repository enthält keine urheberrechtlich geschützten OEM-Dateien und steht in keiner Verbindung zu Volkswagen AG, Audi, Porsche, Bentley, Lamborghini, Apple, Google, AMap oder Baidu. `vw_homekit` ist eine unabhängige, nicht-kommerzielle HAP-IP-Implementierung und **nicht Apple-MFi-zertifiziert** (CarPlay, HomeKit und Siri sind Marken von Apple Inc.). Nutzung auf eigene Gefahr.

Eigene Komponenten stehen unter **[PolyForm Noncommercial 1.0.0](../LICENSE) + [Zusatzbedingungen](licenses/LICENSE.ADDITIONAL-TERMS.md)**; `src/cl_render/` samt kompiliertem `cl_render` (inkl. dual lizenzierter `src/common/*.h`-Header) sowie Upstream-Module stehen unter **[CC BY-NC-SA 4.0](licenses/CC-BY-NC-SA-4.0.md)** ohne Zusatzbedingungen; Dokumentation unter `docs/` steht unter **CC BY-SA 4.0**; vollständige Hinweise in **[THIRD_PARTY_NOTICES.md](licenses/THIRD_PARTY_NOTICES.md)**.
