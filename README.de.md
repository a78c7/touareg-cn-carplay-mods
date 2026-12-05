<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/hero_banner_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/img/hero_banner_light.svg">
  <img src="docs/img/hero_banner.svg" alt="VW Touareg (CR7 / MH2p) CarPlay- & Cockpit-Mods" width="340">
</picture>

# VW Touareg (CR7 / MH2p) CarPlay- & Cockpit-Mods

Ein-USB-Stick-Paket ohne Demontage und ohne System-Upgrade für Wireless- & Vollbild-CarPlay, Vollbild-Baidu-CarLife-Erweiterung, HUD-Navigation, digitale Kombiinstrument-Karte, Echtzeit-Fahrdaten sowie drahtlose Einrichtung und Updates per Smartphone.

<p>
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest"><b>Download v24.3.3</b></a> ·
  <a href="#funktionen">Funktionen</a> ·
  <a href="#4-schritte-installation">4-Schritte-Installation</a> ·
  <a href="#kompatibilität">Kompatibilität</a> ·
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/discussions">Forum & Community-Mods</a> ·
  <a href="RELEASE_NOTES.md">Versionshinweise</a> ·
  <a href="README.md">简体中文</a> ·
  <a href="README.en.md">English</a>
</p>

<p><a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/downloads.svg" alt="Downloads gesamt"></a>&nbsp;&nbsp;<a href="https://github.com/a78c7/touareg-cn-carplay-mods/stargazers"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/stars.svg" alt="GitHub Stars"></a>&nbsp;&nbsp;<a href="https://touareg-likes.pages.dev/like?lang=de"><img src="https://touareg-likes.pages.dev/badge.svg?lang=de" alt="Gefällt mir (ohne Login)"></a></p>

</div>

---

<div align="center">
  <img src="docs/img/cluster.png" alt="Touareg Digital Cockpit CarPlay-Karte, Sport-Infoboxen und Navigationskarte" width="92%">
  <br>
  <sub><i>CarPlay-Ansicht im Digital Cockpit: zentrierte Karte mit symmetrischen Großschrift-Fahrdaten, Abbiegekarte und freigehaltenem Platz für die originale obere Spurassistent-Leiste (Spurhinweise liefern Baidu / Apple Karten; AMap übermittelt derzeit keine CarPlay-Spurdaten).</i></sub>
</div>

<br>

<div align="center">
  <img src="docs/img/carplay_preview.png" alt="Touareg 15-Zoll-Vollbild-CarPlay, Werk-vs-Vollbild-Vergleich und rahmenloses Windschutzscheiben-W-HUD (Vorschau)" width="92%">
  <br>
  <sub><i>15"-Vollbild-CarPlay & W-HUD-Vorschau (100 % synthetisches UI-Mockup ohne Privatdaten): entfernt die seitlichen Werksränder auf dem 15"-Display und synchronisiert Apple / AMap / Baidu mit W-HUD und 12"-Digital-Cockpit.</i></sub>
</div>

<br>

https://github.com/user-attachments/assets/618e8fe2-e579-4aed-b9de-ab50b8576374

<div align="center">
  <sub><i>Live-Demo im Fahrzeug (Klick für Ton, chinesisch/englische Untertitel; der Anfang zeigt ein Custom-Design).</i></sub>
</div>

<br>

<details>
<summary><b>Optional für Android-Nutzer (USB): „15"-Vollbild-Baidu-CarLife+ & W-HUD“-Vorschau aufklappen</b></summary>

<br>

<div align="center">
  <img src="docs/img/carlife_preview.png" alt="Touareg Vollbild-Baidu-CarLife-Erweiterung, Werk-vs-Vollbild-Vergleich und rahmenloses Windschutzscheiben-W-HUD (Vorschau)" width="92%">
  <br>
  <sub><i>CarLife-Vorschau (100 % synthetisches UI-Mockup ohne Privatdaten): randloses 15"-Vollbild-Baidu-CarLife+ (Serie 1024×480 mit schwarzem Rand → 1664×736@20fps) inkl. rahmenloser optischer W-HUD-Abbiegeprojektion (nur per USB-Kabel; 12"-Digital-Cockpit bleibt unverändert; Details: <a href="docs/08-全屏百度CarLife增强.md">docs/08</a>).</i></sub>
</div>

</details>

---

## Funktionen

Ganz ohne Kommandozeile — einfach den Offline-Konfigurator auf dem USB-Stick doppelklicken, gewünschte Funktionen anhaken, Infoboxen per Drag & Drop anordnen und speichern (alle Module sind standardmäßig deaktiviert und jederzeit per Klick deinstallierbar):

<div align="center">
  <img src="docs/img/configurator.png" alt="Touareg Offline-Konfigurator mit simuliertem 12-Zoll Digital Cockpit" width="92%">
  <br>
  <sub><i>Offline-Konfigurator für PC/Mac (synthetische Vorschau ohne Privatdaten): fixiertes, beim Scrollen automatisch kompaktes 12"-Digital-Cockpit mit Live-Vorschau für 51 Fahrdaten, Ambientelicht-Farben und Custom-Designs.</i></sub>
</div>

<br>

| Kategorie | Funktion | Wirkung im Fahrzeug | Kompatibilität |
| :--- | :--- | :--- | :---: |
| **Display & Projektion** | **Vollbild-CarPlay** | Entfernt seitliche schwarze Ränder für echte Vollbild-Darstellung auf dem 15"-Display (exakte CRC-Tabelle auf CN `P2878` geprüft; weitere CN-15"-`P*`-Stände wie `P2838`/`P2853`/`P9832` passen sich automatisch per striktem Bytecode-Fingerabdruck an und überspringen bei Abweichung sicher) | CN Touareg `P*` |
| | **Wireless CarPlay** | Aktiviert werksseitig inaktives Wireless CarPlay für kabelloses Verbinden | MH2p allgemein |
| | **Android Auto** | Aktiviert werksseitig inaktives Android Auto (CN-Vorfacelift 2019–2023 ab Werk ohne Android Auto) | MH2p allgemein |
| | **Vollbild-Baidu-CarLife** | Punktscharfes 15"-Vollbild (`1664×736@20fps`), Absturzschutz für modernes CarLife+, blendet Kombi-Aktivierungspopup aus, optionaler Bluetooth-Audio-Fokusschutz; schaltet zusammen mit „Navigation im HUD“ HUD-Abbiegepfeile inkl. 1-s-Auto-Clear beim Abziehen frei; 100 % unabhängig von CarPlay (standardmäßig aus; nur per USB-Kabel — Werks-Wireless-CarLife ist ein Leerplatzhalter; Einzelstream-Protokoll ohne 2.-Bildschirm-Cockpit-Karte) | CN Touareg `P*` |
| **HUD & Kombiinstrument** | **Navigation im HUD** | Projiziert Abbiegepfeile, Distanz, Straßennamen & Spurhinweise (Apple/AMap/Baidu) ins Windschutzscheiben-HUD (erfordert Werks-HUD; Kabel & Wireless) | CN Touareg `P*` |
| | **Kombiinstrument-Karte + Fahrdaten** | Zeigt die CarPlay-Karte direkt im 12"-Digital Cockpit (AMap-Zentrierung, Lenkrad-Zoom) mit symmetrischen 51-Kanal-Fahrdaten (Ambientelicht-Akzentfarbe & automatischer Ersatz fehlender Leistungs-/Drehmomentwerte), Navigationskarte, Custom-Designs & Musik-Cover (im Fahrzeug flackerfrei bei 30 fps) sowie integrierter Lenkrad-`OK`-Zweizustandslogik | CN Touareg `P*` |
| | **Sprachtaste Kurzdruck für Siri (Experimentell)** | Kurzdruck auf die Lenkrad-Sprachtaste startet Siri bei aktivem CarPlay (Werks-Langdruck unverändert; je nach Firmwarestand kann zusätzlich die Werkssprachbedienung auslösen) | CN Touareg `P*` |
| **WLAN & Verwaltung** | **Mobile WLAN-Konsole** | **Direktzugang ohne CarPlay-Störung**: über Wireless CarPlay direkt `http://10.174.189.1:8080` öffnen (Infoboxen, Designs, signiertes Offline-OTA, Diagnose; kein Hotspot für Wireless CarPlay nötig; für Kabel-CarPlay / CarLife oder SSH optionaler 30-Min-Hotspot/SSH bei Bedarf) | MH2p allgemein |
| **Fixes & Filter** | **P2878 5-GHz-WLAN-Region-Fix** | Nur nötig, falls nach Update von älterer Firmware (z. B. `P9832`) auf `P2878` Kabel-CarPlay läuft, Wireless aber nicht verbindet | CN Touareg `P*` |
| | **Bluetooth-Popup „Benutzername eingeben“ ausblenden** | Unterdrückt das wiederkehrende Bluetooth-Anmeldefenster ohne Einfluss auf Telefonie, Musik oder CarPlay | VW MH2p |
| | **Popup „SIM nur für Daten“ ausblenden** | Unterdrückt den SIM-Datenhinweis bei CarPlay ohne Einfluss auf mobile Daten oder SOS | VW MH2p |

<details>
<summary><b>Empfohlene Kombinationen für Einsteiger</b></summary>

| Profil | Empfohlene Auswahl | Hinweis |
| :--- | :--- | :--- |
| **Die meisten Touareg-Fahrer** | Ein-Klick-Preset **Empfohlenes Fahrpaket** (Vollbild + Wireless CarPlay + HUD + Cockpit-Karte + **`8080`-WLAN-Konsole ohne CarPlay-Störung**, inkl. integrierter `OK`-Tasten-Steuerung); bei Bedarf Kurzdruck-Siri ergänzen | 6–16-stellige PIN setzen und ohne Hotspot speichern — Infoboxen, Designs & signiertes OTA bequem per Handy |
| **Android-Nutzer (Kabel-Baidu-CarLife)** | **Vollbild-Baidu-CarLife** aktivieren (standardmäßig aus); für Windschutzscheiben-Pfeile zusätzlich **Navigation im HUD** anhaken | 100 % unabhängig von CarPlay; nur per Kabel, Einzelstream ohne 2.-Bildschirm-Cockpit-Karte |
| **Einzelauswahl + Handy-Verwaltung** | Zusätzlich **Mobile WLAN-Konsole** aktivieren (im **Empfohlenen Fahrpaket** bereits enthalten; SSH im Alltag deaktiviert lassen) | Direktzugang `http://10.174.189.1:8080` über Wireless CarPlay; für Kabel / CarLife optional Hotspot eintragen |
| **Störende Popups** | Je nach Meldung „Benutzername eingeben“ oder „SIM nur für Daten“ anhaken | Unabhängig voneinander nutzbar |
| **Kein Wireless nach P2878-Update** | **P2878 5-GHz-WLAN-Region-Fix** aktivieren | Bei ab Werk mit `P2878` ausgelieferten Fahrzeugen mit funktionierendem Wireless CarPlay nicht erforderlich |

</details>

---

<a id="notice"></a>

## Kompatibilität

> [!IMPORTANT]
> **Kein System-Upgrade nötig — direkt auf Werks-Firmware nutzbar!** CN-Modelle (2019–2023, 15"-Display) können das komplette Paket direkt auf Werks-`P*`-Firmware installieren (inkl. versionsübergreifender Vollbild-CarPlay-Auto-Anpassung; weicht der Skin-Stand ab, wird Vollbild weiterhin sicher übersprungen). **Niemals inoffizielle `2878`-Systempakete aus dem Netz flashen** — es drohen Totalausfall (Brick) oder manipulierte Händlerskripte mit Batterieentladung (System-Updates nur offiziell beim VW-Partner).

| Bereich | Details |
| :--- | :--- |
| **Unterstützt** | **Touareg III Vorfacelift (CN 2019–2023)** mit **15"-Display & 12"-Digital Cockpit** (direkt auf Werks-`P*`-Firmware nutzbar; `P2878` end-to-end geprüft, weitere CN-15"-`P*`-Stände nutzen automatische Vollbild-Fingerabdruck-Anpassung mit sicherem Überspringen bei Abweichung; WLAN-Konsole & Doku gelten MH2p-übergreifend). |
| **Nicht unterstützt** | Basismodelle mit **9,2"-Discover Pro** / Analoginstrument / ohne HUD (beendet sich beim Einstecken sofort sicher ohne Änderungen); **EU-Facelift ab MJ 2024 (MIB3)** und **CN-Facelift 2025–2026 (15,05"-Asterix)**; **Touareg II (7P)**. |
| **EU- / MH2p-Fahrzeuge** | Die fertigen Touareg-UI-Skripte brechen auf EU-Ständen (z. B. `P2869`) und anderen MH2p-Marken sicher ohne Änderungen ab; Architektur, Quellcode, Previewer, Doku und WLAN-Konsole dienen direkt als Basis (siehe [Touareg-Freunde EU-P2869-Thread](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/)). |
| **iPhone & Cockpit-Karte** | **AMap im Digital Cockpit (2. Bildschirm)**: AMap erfordert offiziell **iPhone 12 oder neuer + iOS 17.4+** (Apple Karten unterstützt das Kombiinstrument ab `iOS 15.4+`); ältere Geräte/iOS-Versionen zeigen AMap nur auf dem Hauptdisplay.<br>**Kabellose Verbindung**: Direkt das freigeschaltete **Werks-Wireless-CarPlay** (oder USB-Kabel) nutzen — die meisten **externen Wireless-CarPlay-Adapter (U2W-Boxen) leiten den 2. Bildschirm nicht weiter**, sodass die Karte nur am Hauptdisplay erscheint. |

- **Ausstattungs- & Antriebshinweise**: HUD-Navigation erfordert Werks-HUD; `pitch`/`roll`-Neigungswinkel erfordern Luftfederung (nicht verfügbar bei Modellen ohne Luftfederung wie CN eHybrid 2021–2022); Tankvolumen standardmäßig `90 L` (CN Verbrenner; für CN eHybrid `76 L`, für EU-Serie `75 L` eintragen); 8-Gang-Ersatzübersetzung & Balkenskalen sind auf 3.0 TSI kalibriert.
- **Schutzschaltung & Kostenlos-Hinweis**: Integrierte 3-Absturz-Schutzschaltung (Zero-Wear Safe Mode, keine eMMC-Schreibzugriffe bei normalem Start). Einstellungen niemals während der Fahrt bedienen; für Geschwindigkeit und Warnleuchten gilt stets die Werksanzeige. Kostenlos, Open Source & **strikt nicht-kommerziell**.
- **Vorab gewerblich codierte / gebrauchte Fahrzeuge**: Manche kommerziellen Nachrüstpakete hinterlassen ein Hintergrund-Wiederherstellungsskript, das den Autostart blockiert und nachweislich zu **Ruhestrom-/Batterieentladung in Tiefgaragen** führen kann ([#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)). Nach dem Flashen `Logs/` auf dem USB-Stick prüfen (Details in [`docs/07` Abschn. 12](docs/07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥)).
- **Community-Designs & eigene Pakete**: Eigene `v23`-Designs, Infobox-Layouts oder EU-/MH2p-Anpassungen können als `.zip` in **[GitHub Discussions](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/categories/%E8%87%AA%E5%88%B6%E5%8C%85%E4%B8%8E%E7%9A%AE%E8%82%A4%E5%88%86%E4%BA%AB)** geteilt werden (Drittanbieter-Uploads sind ungeprüft; Nutzung auf eigene Gefahr).

---

## 4-Schritte-Installation

1. **USB-Stick vorbereiten**: Einen USB-Stick mit **≤ 32 GB im FAT32-Format** verwenden (neue Sticks sind ab Werk meist bereits FAT32, und der Konfigurator prüft dies oben automatisch — **nur formatieren, falls er noch kein FAT32 ist**, nicht jedes Mal neu formatieren).
2. **Direkt ins Hauptverzeichnis entpacken**: Neuestes Release-`zip` unter **[Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest)** laden und den gesamten Inhalt direkt auf die oberste Ebene des USB-Sticks legen (keinen zusätzlichen Unterordner anlegen):
   ```text
   USB-Stammverzeichnis/
   ├── Data/                          ← Muss direkt im Hauptverzeichnis liegen
   ├── Meta/                          ← Muss direkt im Hauptverzeichnis liegen
   ├── Mods/                          ← Standardmäßig leer; wird vom Konfigurator befüllt
   ├── 未选模块/                       ← Enthält alle 12 Modulordner (HUD = VW_HUD_1 + VW_HUD_2)
   └── 改装设置（Windows）.exe / （Mac）.command
   ```
3. **Konfigurator ausführen & speichern (Pflicht)**: **`改装设置（Windows）.exe`** oder **`改装设置（Mac）.command`** direkt vom USB-Stick starten (ohne diesen Schritt wird nichts installiert):
   - Preset wählen oder Module einzeln auf **Installieren / Deinstallieren / Ignorieren** setzen, Infoboxen anordnen oder `v23`-Designs importieren;
   - Bei aktivierter **WLAN-Konsole** eine 6–16-stellige PIN eintragen und auf **Auf USB speichern** klicken (für den Alltag über Wireless CarPlay `http://10.174.189.1:8080` ist kein Hotspot erforderlich; Hotspots sind optional für SSH; die Mac-Version entfernt `._*`-Dateien automatisch).
4. **Im Fahrzeug installieren**: USB-Stick sicher auswerfen → **Motor starten** → Stick in einen der beiden **vorderen Daten-USB-Anschlüsse** stecken (Mittelarmlehne oder Ablagefach unter der Mittelkonsole; hintere USB-Buchsen sind reine Ladebuchsen; keine USB-Hubs oder Verlängerungskabel verwenden). Nach ca. 10 Sekunden startet das System automatisch neu und flasht über einige Minuten (**Infotainment dabei nicht bedienen**) → Stick nach Aufforderung abziehen.

> [!NOTE]
> - **Unsignierte Binärdatei**: Der Desktop-Konfigurator besitzt kein kommerzielles Zertifikat (Windows: *Weitere Informationen → Trotzdem ausführen*; macOS: *Systemeinstellungen → Datenschutz & Sicherheit → Dennoch öffnen*). Per GitHub Actions aus [`tools/configurator`](tools/configurator) mit `SHA256SUMS.txt` gebaut; lauscht nur auf `127.0.0.1`, völlig offline.
> - **Upgrade von `v22.01` oder älter**: Einmaliges USB-Upgrade auf `v24.3.3` erforderlich (bestehende `cl.conf` und `web.pin` bleiben erhalten; ist keine PIN gesetzt, zeigt das Cockpit beim ersten Start eine 6-stellige Einmal-PIN an). Danach funktioniert drahtloses OTA weiter.
> - **Schwarze Ränder nach dem ersten Flash**: In den iPhone Bluetooth-/CarPlay-Einstellungen *Dieses Fahrzeug ignorieren* wählen und neu verbinden.

---

<details>
<summary><b>Alltag, AMap-Hinweise, Fehlerbehebung & Deinstallation</b></summary>

### Bedienung im Alltag
- **Kombiinstrument & HUD**: Mit den rechten Lenkrad-**Blättertasten (links/rechts)** das Navigationsmenü im Digital Cockpit wählen und per Taste **`VIEW`** (oder in den Infotainment-Fahrzeugeinstellungen → *Digital Cockpit*) die Rundinstrumente ausblenden; CarPlay erscheint automatisch und passt sich Nachtmodus sowie ACC-Versatz an.
- **Lenkrad-Kurzbefehle (Zweizustands-`OK`-Taste)**: Ein separates Kartenwechsel-Modul entfällt. Im Standardmodus (**Smart**) gilt: mit Custom-Design wechselt **Doppelklick `OK` (`480-ms`-Fenster)** das Design und **Dreifachklick `OK`** schaltet zwischen CarPlay- und Werkskarte um; ohne Custom-Design schaltet **Doppelklick `OK` (ohne Verzögerung)** direkt zur Werkskarte. Im **Design-Fokusmodus (`switch_off`)** (im Konfigurator oder über `8080` aktivierbar) ist der Kartenwechsel deaktiviert und **Doppelklick `OK`** wechselt verzögerungsfrei das Design. Kurzdruck-Sprachtaste startet Siri bei aktivem Modul (identisch bei physischen 2019–2020 und kapazitiven 2021–2023 Lenkrädern).
- **Lokale Browser-Design-Sandbox & Fahrdaten-Log**: [`tools/preview/index.html`](tools/preview/index.html) lokal im Browser öffnen, um `1920×639`-Schutzzonen, `v23`-Datenstrukturen oder 10-Hz-CSV-Fahrdaten zu prüfen (Canvas2D unterscheidet sich physisch von Tegra-K1-GLES2 — finales Bild im Fahrzeug prüfen; optionaler Log-USB-Modus im Konfigurator aktivierbar; Marken-USB-Stick am vorderen Daten-Port empfohlen).

### Bekannte AMap-Eigenheiten & Deinstallation
- **AMap-Zentrierung & Zoom**: Die automatische Bilderkennung zentriert den versetzten AMap-Positionspfeil innerhalb von ca. 3 s; Zoomstufen setzt AMap geschwindigkeitsabhängig selbst zurück und übermittelt keine Spurdaten über CarPlay (Baidu Maps unterstützt Spurpfeile).
- **Hauptdisplay läuft, aber keine Cockpit-Karte (2. Bildschirm)**: (1) Geht Apple Karten im Cockpit, AMap aber nicht → **iPhone 12+ & iOS 17.4+** prüfen (AMap-Vorgabe); (2) externen Wireless-CarPlay-Adapter abziehen und Werks-Wireless-CarPlay oder USB-Kabel nutzen (die meisten Adapter übertragen kein `altScreen`).
- **Deinstallation**: Gewünschte Module im Konfigurator auf **Deinstallieren** setzen, speichern und einmal im Fahrzeug flashen (beim Entfernen von HUD müssen Cockpit-Karte und Kurzdruck-Siri mit deinstalliert werden; die Deinstallation von Vollbild-CarPlay erfolgt nun verlustfrei vor Ort ohne Beeinträchtigung von Vollbild-CarLife).
- **Diagnose für Issues**: Anonymisiertes Diagnosepaket über `http://10.174.189.1:8080` per Wireless CarPlay exportieren (bei Kabel-CarPlay / CarLife optional per Smartphone-Hotspot erreichbar; Passwörter/PINs/FIN/Telefonnummern automatisch entfernt) oder Ordner `cluster_logs` auf einem USB-Stick anlegen; **niemals den eigenen `backup`-Ordner veröffentlichen**.
- **Vorher gewerblich geflashtes Fahrzeug (keine Fehlermeldung, aber keine Cockpit-Karte / Batterieentladung)**: `Logs/` auf dem USB-Stick prüfen — `WARN: suspected shop` weist auf ein altes Händler-Wiederherstellungsskript hin. Sicherste Lösung ist ein offizielles Werks-Update beim VW-Partner; keine inoffiziellen Firmware-Pakete aus dem Netz nutzen (Details & gezielte Bereinigung in [`docs/07` Abschn. 12](docs/07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥)).

</details>

<details>
<summary><b>Mobile WLAN-Konsole, Systemarchitektur, WLAN-SSH & Entwicklerdoku</b></summary>

<br>

### Mobile WLAN-Konsole (CarPlay-Direktzugang `http://10.174.189.1:8080`)

Ab `VW_WiFi_Dev v24.2+` bleiben `bcm2`-Hotspot-Scan, `pf`-Firewall-Eingriffe und `sshd` **beim Start standardmäßig aus**, um Wireless CarPlay (`bcm0`) völlig störungsfrei zu halten (Details: **[`docs/07-无线控制台与SSH开发.md`](docs/07-无线控制台与SSH开发.md)**).

<div align="center">
  <img src="docs/img/wireless_console.png" alt="MH2p 8080 Mobile WLAN-Konsole (synthetische Vorschau)" width="92%">
  <br>
  <sub><i>Mobile WLAN-Konsole (synthetische Demodaten): helle Oberfläche mit Nachtmodus-Umschalter, Park-Sperre (≤ 3 km/h), 51-Kanal-Anzeigen, störungsfreier CarPlay-Direktmodus inkl. 30-Min-Hotspot/SSH bei Bedarf, Live-Bento-Anzeige & Ed25519-signiertes Offline-OTA.</i></sub>
</div>

1. Im Konfigurator **Mobile WLAN-Konsole** aktivieren und 6–16-stellige PIN festlegen (kein Hotspot erforderlich; SSH für normale Nutzung aus lassen).
2. Bei verbundenem Wireless CarPlay direkt **`http://10.174.189.1:8080`** öffnen (`X-Pin`-Header-Auth + Park-Sperre `≤ 3 km/h`): Infoboxen/Designs live anpassen, Live-CAN-Daten anzeigen, **Ed25519-signierte & SHA-256-geprüfte** `.tar`-OTA-Pakete mit Rollback einspielen oder Diagnose exportieren.

### Systemarchitektur (MH2p-Datenpfad)

<div align="center">
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/arch_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/img/arch_light.svg">
  <img src="docs/img/arch_light.svg" alt="VW Touareg MH2p Systemarchitektur" width="96%">
</picture>
</div>

### WLAN-SSH (`:2012`) & Hardware-Leitplanken für KI-Entwicklung

Optionales Key-only-SSH (`:2012`) im Konfigurator aktivieren (fahrzeugspezifischer Ed25519-Schlüssel unter Desktop `途锐无线SSH密钥/touareg_ed25519`, nicht auf dem Stick). Bei Bedarf unter `http://10.174.189.1:8080` → **网络** (Hotspot / SSH) auf **Temporären Hotspot / SSH (30 Min.)** tippen und per `root@touareg.local:2012` verbinden (schaltet sich nach 30 Min. oder Neustart selbst ab). QNX 6.6 / Tegra-K1-Grenzen beachten:
- **RAM (~2 GB) & `/tmp` (tmpfs)**: Keine großen Dateien oder unbegrenzten Logs in `/tmp`; Hintergrunddienste schlank halten.
- **eMMC-Schutz**: `/mnt/app` regulär read-only belassen; keine hochfrequenten Telemetrie-Schreibvorgänge auf `/mnt/app` oder `/mnt/ota` (`/tmp/dash.state` & `/tmp/cluster_cp.state` nutzen); atomar über `.new` + `sync && mount -ur /mnt/app` schreiben. `/ifs`, `/mnt/system` und CAN-Ruhestrom-Management unangetastet lassen.
- **Flackerfreies GLES2-Rendering**: Für Custom-Designs mit Live-CarPlay-Karte und Musik-Metadaten `src/cl_render/v23_gles.c` (`v23_mode`, eingefrorene QuickJS-API + GLES2 + 3-Slot-Cached-Copy & 3-Slot-Private-Texture-Pool, flackerfrei bei 30 fps) oder `src/cl_render/gles60.c` (`capture=gles60`, dynamisches `eglGetProcAddress`, niemals direkt gegen `-lGLESv2` linken) verwenden; keine Vollbild-CPU-Schleifen in `dash.c`.

### Entwicklungsdoku & Quellcode-Index

Ausführliche Entwicklungsnotizen (`docs/01–08`, Chinesisch, inkl. Baidu-CarLife-Erweiterung in `docs/08`) und MH2p-Plattformreferenz (`docs/reference/R1–R5`, `CLUSTER_LAYOUT_SPEC.md`, jeweils markiert als **Touareg-spezifisch** vs. **MH2p-allgemein** für VW Touareg, Audi, Porsche PCM 5, Bentley, Lamborghini LIS III) liegen in **[`docs/README.md`](docs/README.md)**, der vollständige Quellcode unter [`src/`](src) und [`tools/`](tools).

</details>

<details>
<summary><b>Sicherheit, Lizenzdetails, Markenhinweise & Danksagung</b></summary>

### Sicherheit, Haftungsausschluss & Markenhinweise
- **3-Absturz-Schutzschaltung (Zero-Wear Safe Mode)**: Schützt J9 HMI, `cl_probe.so`, `clusterd`/`cl_render` und `io-pkt` (keine eMMC-Schreibzugriffe bei normalem Start). Für Geschwindigkeit und Warnleuchten gilt stets die Werksanzeige.
- **Inoffiziell & Nutzung auf eigene Gefahr**: Privates Forschungsprojekt ohne Verbindung zu Volkswagen, Audi, Porsche, Bentley, Lamborghini, Apple, Google, AMap oder Baidu. Bereitstellung ohne Gewährleistung; jedes Flash- und Garantierisiko trägt der Nutzer selbst. Rechteinhaber können über [GitHub Issues](https://github.com/a78c7/touareg-cn-carplay-mods/issues) Kontakt aufnehmen.
- **Markenhinweise**: Volkswagen und Touareg sind eingetragene Marken der Volkswagen AG. CarPlay is a trademark of Apple Inc., registered in the U.S. and other countries and regions.

### Lizenzgrenzen
- **Eigenständige Originalkomponenten**: `src/hud-java`, `src/popup-filter-java`, `src/cluster-probe` (inkl. eigenständig neu implementiertem `wired/cl_wired*.c`), `src/clusterd`, `src/touareg_netd`, `src/vhpatch`, `src/carlife`, `src/common`, `tools/` sowie alle `VW_*`-Skripte stehen unter **[PolyForm Noncommercial 1.0.0](LICENSE) + [Nicht-kommerzielle Zusatzbedingungen](LICENSE.ADDITIONAL-TERMS.md)** (keine proprietären VW-/Apple-Binärdateien; Weiterverkauf, bezahltes Flashen und kommerzielle Bündelung streng untersagt); `docs/`-Texte stehen unter **CC BY-SA 4.0**.
- **Abgeleitete & Drittkomponenten**: Der angepasste `src/cl_render/`-Code samt kompiliertem Binary `cl_render` (ohne Zusatzbedingungen; eingebettetes `quickjs/` bleibt MIT, `dash_font.h` SIL OFL 1.1, `stb_truetype.h` Public Domain / MIT) sowie `dio_cluster.so`, ModKit und optionale LawPaul-Module unterliegen **[CC BY-NC-SA 4.0](LICENSES/CC-BY-NC-SA-4.0.md)**. Vollständige Nachweise in **[THIRD_PARTY_NOTICES.md](LICENSES/THIRD_PARTY_NOTICES.md)**.

### Danksagung & Community
- **[luanqibazao0123-bot](https://github.com/luanqibazao0123-bot)** ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)): Impulsgeber für das `v21`-Großschrift-Sport-Design sowie die `60fps`-Kombiinstrument-Engine und Praxishinweise zum `P2878`-Upgrade.
- **Touareg-Freunde Community**: Verlinkt und diskutiert im [deutschen EU-MH2p-P2869-Projektthread](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/).
- **[LawPaul / MH2p SD ModKit](https://github.com/LawPaul/MH2p_SD_ModKit)** ([Website](https://lawpaul.github.io/MH2p_SD_ModKit_Site/)): USB-ModKit-Basis sowie optionale `AppleCarPlay`- / `AndroidAuto`-Module ([CC BY-NC-SA 4.0](LICENSES/CC-BY-NC-SA-4.0.md), inkl. [fifthBro/pcm5-androidauto-connect-fix](https://github.com/fifthBro/pcm5-androidauto-connect-fix)).
- **[fifthBro / mh2p-cluster](https://github.com/fifthBro/mh2p-cluster)** & **[mh2p-ssh-access](https://github.com/fifthBro/mh2p-ssh-access)**: Upstream-Basis für `dio_cluster.so` (v0034) und `cl_render` ([CC BY-NC-SA 4.0](LICENSES/CC-BY-NC-SA-4.0.md)).
- **[davecozens / touareg-carplay](https://github.com/davecozens/touareg-carplay)**: Vollbild-Geometriereferenz; **[luka-dev](https://github.com/luka-dev)**: `jxe2jar` und `qnx65-armv7-toolchain`.

</details>

---

## Lizenz

Eigenständige Originalkomponenten stehen unter **[PolyForm Noncommercial 1.0.0](LICENSE) + [Nicht-kommerzielle Zusatzbedingungen](LICENSE.ADDITIONAL-TERMS.md)** (kostenlos, Open Source, strikt nicht-kommerziell); `src/cl_render/` & `cl_render` sowie Upstream-Module stehen unter **[CC BY-NC-SA 4.0](LICENSES/CC-BY-NC-SA-4.0.md)** (ohne Zusatzbedingungen); `docs/`-Texte unter **CC BY-SA 4.0**; vollständige Drittlizenzen in **[THIRD_PARTY_NOTICES.md](LICENSES/THIRD_PARTY_NOTICES.md)**.
