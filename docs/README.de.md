<div align="center">

# VW Touareg MH2p Open-Source-Komplettpaket

<p><img align="right" src="img/wechat_reward_card.jpg" alt="WeChat Trinkgeld-QR-Code (freiwillig)" width="126">Für den VW Touareg CR (2019–2023, CN-Modell mit 15" Discover Premium + 12" Digital Cockpit)<br><b>Siri / HomeKit Sprachsteuerung fürs ganze Auto</b> · 15" Vollbild Wireless CarPlay · 12" Offroad- &amp; Vinyl-Cockpit · Einheitliches Webportal · Ein USB-Stick, komplett kostenlos &amp; Open Source.</p>

<p>
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest"><b>Neueste Version (v25.4.3)</b></a> ·
  <a href="#kompatibilität">Kompatibilität</a> ·
  <a href="#installation-in-4-schritten">4 Schritte</a> ·
  <a href="#faq">FAQ &amp; Doku</a> ·
  <a href="https://github.com/a78c7/touareg-cn-carplay-mods/discussions">Diskussionen</a> ·
  <a href="../README.md">中文</a> / <a href="README.en.md">English</a>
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
> **Android- & Huawei-Projektion ohne Zusatzbox (Community Open-Source · Koexistiert mit diesem Paket)**  
> Dieses Paket konzentriert sich auf Apple CarPlay, Cockpit & Fahrzeugsteuerung. Für **Xiaomi, OPPO, vivo, Samsung, Honor** und weitere Android-Smartphones empfiehlt sich **[touareg-iccoa (Natives ICCOA CarLink)](https://github.com/luanqibazao0123-bot/touareg-iccoa)** von Community-Entwickler [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot) (per USB sofort nutzbar, mit RTL8761B-Bluetooth-Dongle auch kabellos); für **Huawei-/Honor-HarmonyOS-Geräte** gibt es **[touareg-hicar-wired (Natives USB-HiCar)](https://github.com/luanqibazao0123-bot/touareg-hicar-wired)** (native 60fps-Hardwaredekodierung direkt am vorderen USB-Port). Beide funktionieren ohne externe Box per USB-Stick-Installation/Deinstallation und laufen konfliktfrei neben diesem Paket und Serien-CarPlay (eigenständige Drittprojekte – Fragen bitte direkt dort melden).

---

## [Highlight] Siri / Apple HomeKit Sprachsteuerung (35 Zubehörteile)

- **Freihändige Steuerung fürs ganze Auto (optional · Slot 99)**: Über CarPlay einfach sagen *„Hey Siri, Fahrerklima auf 22 Grad / Klimakühlung aus / Fahrermassage ein / Ambientelicht Eisblau / Sportmodus aktivieren“* — bis zu 35 native HomeKit-Einträge (1 Bridge + bis zu 34 Zubehörteile) automatisch nach Werksausstattung gefiltert (3-Zonen-Klima, separater A/C-Kompressorschalter, Sitzheizung/-belüftung/-massage, Lenkradheizung, 30-Farben-Ambientelicht, 7 Fahrmodi, Luftfederung, Start/Stopp, HUD & Schneemodus).
- **Direkt-Statusabfrage & Offen-Warnung (100 % nur lesend)**: Fenster, Schiebedach, Türen und Heckklappe werden strikt nur gelesen (kein Entriegeln/Fensterfahren) — beim Trennen von CarPlay wird ein Park-Snapshot gesichert und bei vergessenen Fenstern/Türen akustisch gewarnt. **v25.4.2 ergänzt den 1-Schritt-Kurzbefehl `查车况`**, der Reifendruck, Serviceintervalle, Ölstand sowie Tür-/Fensterstatus direkt ohne Rückfrage ansagt.
- **Einheitliches Webportal & 3 signierte Kurzbefehle**: Mit installierter `8080`-Konsole einfach **`http://touareg.local:8080`** (→ **Steuerung**; natives `:6001` läuft im Hintergrund kompatibel weiter) in Safari öffnen, **Ölstand- und Serviceintervall-Statuskarten auf einen Blick prüfen** und alle 3 signierten chinesischen Kurzbefehle laden (**`查车况`** + verkürzt **`途锐控车`** [altes `途锐全车AI控车` bleibt kompatibel] + **`途锐下车查车快照`**; Details in [`docs/09`](09-Siri与家庭控车.md)).

<div align="center">
  <img src="img/voice_console.png" alt="Helles :6001-Fahrzeug-Steuerpanel und Downloadbereich für Kurzbefehle" width="620">
  <br>
  <sub>Natives <code>http://touareg.local:6001/</code> Steuerpanel (im Hintergrund aktiv für Kurzbefehle &amp; Standalone); 8080-Nutzer steuern alles direkt im einheitlichen <code>http://touareg.local:8080</code>-Portal unten (ab v25.4.2 inkl. Ölstand- &amp; Service-Karten).</sub>
</div>

---

## 15" Vollbild Wireless CarPlay · Reinschwarzes Offroad- &amp; Vinyl-Cockpit · HUD

- **Vollbild + natives Wireless + Windschutzscheiben-HUD**: Entfernt die seitlichen Balken am 15"-Display, schaltet natives Wireless CarPlay frei und projiziert Abbiegepfeile von Apple Karten, AMap oder Baidu Maps ins Serien-HUD.
- **12" Cockpit-Karte, reinschwarzes OEM-Offroad-HUD &amp; Dual-Theme-Skins**: Zeigt 52 Live-Fahrzeugwerte und enthält ein fest integriertes **reinschwarzes Vollbild-Offroad-HUD im Werksstil** (**in v25.4.2 im Fahrzeug verifiziert**: korrigierte Steigung/Gefälle-Richtung, Kompass-Ausrichtung, Live-OEM-GPS-Höhe sowie eigenständige Geländeansicht ohne CarPlay; öffnet automatisch im Offroad-/Schneemodus oder jederzeit per **Lenkradtasten ▲/▼ für Skins, Doppelklick `OK` sofort zur Werkskarte**); unterstützt transparente Telemetrie-Boxen über der Werkskarte (`dash_overlay` / `dash_overlay_native`) sowie das optionale **Ultra-Dual-Theme mit großer Schrift** (Großschrift-Navi + drehendes Vinyl mit 56px Liedtext, ca. 0,5 s Verzögerung über iAP2).
- **Android-Projektion parallel nutzbar**: Optionales kabelgebundenes 15" Vollbild-**Baidu CarLife+** (mit Absturzschutz & HUD-Pfeilen, siehe [`docs/08`](08-全屏百度CarLife增强.md)) und optionales **Android Auto** laufen unabhängig neben CarPlay.

<div align="center">
  <img src="img/offroad_hud_demo.jpg" alt="Reinschwarzes Vollbild-Offroad-HUD im Werksstil (Live-Aufnahme im 12-Zoll Digital Cockpit)" width="880">
  <br>
  <sub><b>Reinschwarzes Vollbild-Offroad-HUD im Werksstil (Live-Aufnahme)</b>: Getriebe-/Öltemperatur, kalibrierte Live-Höhe, Nick-/Rollwinkel, Reifendruck &amp; Lenkwinkel sowie 5-stufige Luftfederungsanzeige; öffnet im Offroad-/Schneemodus automatisch oder jederzeit über Lenkrad ▲/▼.</sub>
</div>

<br>

<div align="center">
  <img src="img/ultra_skin_demo.jpg" alt="Vorschau des Ultra-Dual-Themes: Großschrift-Navigation und Großcover-Vinyl-Musik" width="880">
  <br>
  <sub>Optionales <code>ultra_dual_theme.js</code> Dual-Theme: oben Großschrift-Vollbild-Navi, unten Großcover-Vinyl + 56px Liedtext.</sub>
</div>

---

## Einheitliches `8080`-Portal · Start/Stopp je Zündung Aus · 360°-Assistenten

- **Ein Portal für Fahrzeugsteuerung, Cockpit &amp; Einstellungen (Home-Bildschirm-PWA)**: Über Wireless CarPlay `http://touareg.local:8080` (oder `http://10.174.189.1:8080`) in Safari öffnen und über **Teilen → Zum Home-Bildschirm** wie eine App im Vollbild starten. Drei klare Reiter (**Steuerung / Cockpit / Einstellungen**) bündeln Fahrzeugsteuerung, Öl-/Servicekarten, 52 Cockpit-Werte, Theme-Wechsel, Live-Telemetrie und anonymisierte Diagnose direkt oben unter Einstellungen (System/Cockpit/OTA über 3 km/h strikt schreibgeschützt; PIN-geschützte Komfortsteuerung bleibt während der Fahrt für Beifahrer nutzbar).
- **Werks-Komfort &amp; Weniger Störungen (standardmäßig aus)**: Start/Stopp bei jedem KL15-Zündungszyklus automatisch einmalig deaktivieren (keine Fehlauslösung an Ampeln), schnell reagierende Abbiege- &amp; Radar-360°-Kamera mit Übergabe an die Werks-Abschaltung (ohne 360°-Hardware übersprungen), 3 Popup-Filter und Siri per Kurzdruck auf die Sprachtaste.
- **Direkte Online-Updates &amp; Signiertes Offline-OTA**: Ab **v25.4+** prüft und lädt **Einstellungen → Softwareupdate (`软件更新`)** Ed25519-signierte Pakete direkt vom Smartphone ins Fahrzeug (direkte CDN-Mirrors, direkter Zugriff in Festlandchina), weiterhin ergänzt um manuellen `.tar`-Upload und Ein-Klick-Rollback.

<div align="center">
  <img src="img/wireless_console.png" alt="Einheitliches 8080-Portal: links Fahrzeugsteuerung & Park-Snapshot, rechts Skins & Cockpit-Konfiguration" width="620">
  <br>
  <sub><code>http://touareg.local:8080</code> Einheitliches Portal (Steuerung / Cockpit / Einstellungen): Safari Home-Bildschirm-Vollbild direkt im CarPlay-LAN (<code>bcm0</code>), ohne Hotspot-Scan, Firewall-Änderungen oder Dauer-SSH.</sub>
</div>

---

<a id="kompatibilität"></a>

## Kompatibilität

- ✅ **Kompatibel**: **VW Touareg CR Vor-Facelift (CN 2019–2023)** mit **15" Discover Premium (MH2p)** und **12" Digital Cockpit**. Läuft auf jeder P-Firmware ohne Vorab-Update; unpassende Patches überspringen sicher. *(Hinweis: Konfigurator, Handyoberfläche, Sprachbefehle und Kurzbefehle sind auf Chinesisch. EU-Touareg siehe FAQ unten.)*
- ❌ **Nicht kompatibel**: 9,2"-Basismodelle mit Analogtacho, CN-Facelift 2025–2026, EU-Facelift ab MJ 2024 (MIB3) sowie Touareg II (7P).

**4 wichtige Hinweise vorab:**

1. **Keine inoffiziellen „2878“-Firmwarepakete kaufen**: Ein System-Update ist unnötig; inoffizielle Pakete bergen Brick- und Batterieentladungsrisiken (Firmware-Updates nur über die Vertragswerkstatt). Je nach Firmware/App gibt es Unterschiede (z. B. [P9832](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7): Apple & Google Maps im Cockpit, AMap/Baidu nicht).
2. **AMap im Cockpit erfordert iPhone 12+ & iOS 17.4+**: Hardware-Grenze von AMap (Apple Karten läuft ab iOS 15.4+; für Spurführung Apple Karten oder Baidu Maps nutzen).
3. **Externe Wireless-CarPlay-Adapter abziehen**: Drittanbieter-Dongles leiten den zweiten Cockpit-Videostream meist nicht weiter; natives Wireless CarPlay oder USB-Kabel verwenden.
4. **Vorher gewerblich codierte Fahrzeuge / Gebrauchtwagen**: Manche Händler-Mods installieren Skripte, die den Boot-Eintrag zurücksetzen oder Ruhestrom verursachen (nach dem Flash `Logs/` auf dem Stick prüfen; Details in den FAQ und [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)).

---

<a id="download"></a>

## Installation in 4 Schritten

<div align="center">
  <img src="img/configurator.png" alt="Desktop-Konfigurator mit zwei Presets, Siri/HomeKit-Modul und Komfort-Karte" width="880">
  <br>
  <sub>Konfigurator auf dem USB-Stick öffnen: Empfohlenes Fahr-Preset oder Voll-Preset wählen, Werks-Komfortfunktionen (Start/Stopp &amp; 360°) bei Bedarf anhaken, PIN festlegen und speichern.</sub>
</div>

<br>

1. **Leeren USB-Stick vorbereiten**: **Neuer, leerer Stick ≤ 32 GB, FAT32** (wird oben im Konfigurator automatisch geprüft; keinen alten Installations- oder Aufzeichnungsstick überschreiben).
2. **Herunterladen & ins Root entpacken**: **`touareg-cn-carplay-mods-v25.4.3.zip`** aus **[Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest)** laden (Assets öffnen, nicht `Source code`) und **alle Dateien direkt in die oberste Ebene des USB-Sticks** entpacken.
   - **Schutzhinweis**: Ab `v25.4+` heißen die Ordner nach dem Entpacken zunächst `__PendingData` und `__PendingMeta`, sodass ein unkonfigurierter Stick nicht versehentlich flasht. Erst nach dem Speichern im Konfigurator entstehen `Data` und `Meta` — **niemals manuell umbenennen**.
3. **Konfigurator ausführen & speichern (Pflicht)**: `改装设置（Windows）.exe` oder `改装设置（Mac）.command` starten (alle Module sind standardmäßig aus) und eines der beiden Presets wählen:
   - **Empfohlenes Fahr-Preset** (`一键选：驾驶推荐全套`): Vollbild-/Wireless-CarPlay + HUD + Cockpit-Karte + `8080`-Webkonsole (klassisch, ohne HomeKit und ohne Start/Stopp-/360°-Änderung).
   - **Voll-Preset** (`一键选：满血全功能`): Ergänzt **Siri / HomeKit-Steuerung (Slot 99)** sowie das voreingestellte **Ultra-Dual-Theme** (automatische Geländeansicht ist aktiviert; Start/Stopp & 360° bleiben standardmäßig aus — bei Bedarf im Komfort-Bereich oder später unter `http://touareg.local:8080` → **Einstellungen** zuschalten).
   - 6–16-stellige PIN vergeben und **Auf USB speichern** (`保存到 U 盘`) klicken. Bestätigung sowie `Data`/`Meta` prüfen. (Beim Erststart ggf. unter Windows „Weitere Informationen → Trotzdem ausführen“ bzw. unter macOS „Datenschutz & Sicherheit → Dennoch öffnen“.)
4. **Im Fahrzeug flashen**: Stick sicher auswerfen, an einem gut belüfteten Ort mit stabiler Stromversorgung parken und in einen **vorderen Daten-USB-Port** stecken (Mittelarmlehne oder unter dem Display; keine Ladeports/Hubs). Die Head-Unit startet nach ~10 Sekunden neu; **Stick erst nach Aufforderung abziehen** und alle Funktionen prüfen.

> [!NOTE]
> **Für bestehende `8080`-Nutzer (Kabelloses OTA-Update)**:
> - **Ab `v25.4+`**: Unter `http://touareg.local:8080` → **Einstellungen → Softwareupdate (`软件更新`)** das signierte Update direkt per Smartphone laden und übertragen (Stabil voreingestellt, Beta optional), anschließend im Stand manuell neu starten. Bei vollständig installiertem Siri / Apple Home ergänzt `touareg-ota-plus-v25.4.3.tar` alle 8 Module.
> - **Bei `v22.1–v25.3`**: Das offiziell signierte `touareg-ota-v25.4.3.tar` aus [Releases](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) unter **Einstellungen → Offline-OTA** (Altversion: **Wartung**) hochladen und im Stand neu starten. Für Erstinstallationen, Modulwechsel oder CarLife-/Konfigurator-Updates das vollständige `.zip` oben verwenden.

> [!IMPORTANT]
> Bei der Erstinstallation von **Fullscreen CarPlay** bleibt der schwarze `DO NOT PAY FOR THIS SOFTWARE`-Bildschirm **1–3 Minuten** scheinbar stehen, während das 14-MB-Werksskin-Paket geprüft wird. Das ist normal — **Stick nicht bewegen, nicht abziehen und Zündung nicht ausschalten**.

Nach CarPlay-Verbindung mit der rechten Lenkradtaste auf die Cockpit-Ansicht **Navigation** wechseln. Die halbtransparenten seitlichen Rundinstrumente lassen sich im Hauptdisplay unter **Einstellungen → Kombiinstrument** ausblenden. Falls nach dem ersten Flash noch Seitenränder bleiben, das Fahrzeug in den iPhone-CarPlay-Einstellungen ignorieren und einmal neu koppeln.

> [!TIP]
> **Fragen oder Probleme? (Lösung in 10 Sekunden)**  
> Bei Fragen zu Installation, Einstellungen, Siri-Kopplung oder Cockpit-Themes müssen Sie keine langen Anleitungen lesen — senden Sie einfach diesen Satz an ChatGPT, DeepSeek oder eine andere KI (bei Fehlern nur bereinigte Log-Auszüge anhängen; **niemals private Schlüssel, Passwörter, `backup/` oder Rohprotokolle teilen**):
>
> `Bitte lies zuerst dieses Projekt: https://github.com/a78c7/touareg-cn-carplay-mods und hilf mir direkt bei: [hier Ihr Problem beschreiben]`
>
> *(Mit einer Desktop-KI können Sie auch den entpackten Ordner direkt hineinziehen; falls das Problem bleibt, erstellen Sie ein GitHub-Issue mit anonymisierter Diagnose.)*

---

<a id="faq"></a>

<details>
<summary><b>Funktions- und Schalter-Schnellübersicht</b></summary>

<br>

| Funktion | Standard | Desktop-Konfigurator Pfad | Smartphone `8080` / `:6001` Pfad |
| :--- | :---: | :--- | :--- |
| **Siri / HomeKit (35 Einträge)** | Aus | `① Module` → **Siri / HomeKit-Steuerung** (oder Kopfzeile **Voll-Preset**) | Installation/Rückbau per USB-Konfigurator; `TouaregAC` (`202-61-129`) in eigenem Zuhause **„Touareg“** koppeln; **`http://touareg.local:8080`** → **Steuerung** (`:6001` ohne 8080) inkl. Öl-/Servicekarten & 3 Kurzbefehle |
| **Offroad-HUD / Ultra / Vinyl-Themes** | Auto-Offroad Ein<br>Engine optional | `② Cockpit & Themes` → **Theme-Vorlagen**, Auto-Offroad-HUD & Idle-Theme (`v23_idle`) | `http://touareg.local:8080` → **Cockpit** für Theme-Wechsel & `.js`-Upload; **Einstellungen** für `offroad_auto` / `v23_idle` |
| **Werkskarten-Telemetrie-Overlay** | Aus | `② Cockpit & Themes` → `dash_overlay` aktivieren (optional `dash_overlay_native` beim Wechsel zur Werkskarte) | `http://touareg.local:8080` → **Einstellungen** → `dash_overlay` / `dash_overlay_native` |
| **Start/Stopp je Zündung aus** | Aus | `① Module` (oder `② Cockpit & Themes`) → **Werks-Komfortfunktionen** → `Start/Stopp deaktivieren` | `http://touareg.local:8080` → **Einstellungen** → `auto_ss_off` |
| **Abbiege- & Radar-360°-Kamera** | Aus | `① Module` (oder `② Cockpit & Themes`) → **Werks-Komfortfunktionen** → `360°-Abbiege- / Radar-Assistent` | `http://touareg.local:8080` → **Einstellungen** → `turn_360_on` / `radar_360_on` |
| **Einheitliche Lenkradtasten** | Ein (ohne Schalter) | **▲/▼** wechselt Skins (inkl. Offroad-HUD), **Doppelklick `OK`** schaltet sofort auf Werkskarte | Stellt auf der Werkskarte automatisch den Werks-Kartenzoom wieder her (mit Overlay ca. 1,5–2 s Rückwechsel) |
| **BT / SIM / Online-Popups aus** | Aus | `① Module` → BT-Anmeldung / SIM-Popup-Filter aktivieren | Online-Hauptnutzer: `8080` → **Einstellungen** → `no_online_main_user` |
| **Online-/Offline-OTA & Diagnose** | Mit `8080` aktiv | `① Module` → **Webkonsole** aktivieren (in beiden Presets enthalten) | `http://touareg.local:8080` → **Einstellungen** → oberste Zeile für **Diagnose**; **Softwareupdate** für Online-OTA oder `.tar`-Upload (Rollback & SSH unter **Erweitert**) |

</details>

<details>
<summary><b>Bedienung, Siri-Koppeltipp (eigenes Zuhause), Fehlersuche &amp; Rückbau</b></summary>

- **Wichtiger Siri / HomeKit-Koppeltipp (Details in [`docs/09`](09-Siri与家庭控车.md))**:
  - Fügen Sie das Fahrzeug **nicht** zu Ihrem normalen „Mein Zuhause“ hinzu. Legen Sie in Apple Home über **`+` → Zuhause hinzufügen** zuerst ein eigenes Zuhause **„Touareg“** an, tippen Sie dort auf **`+` → Gerät hinzufügen → Weitere Optionen …**, wählen Sie `TouaregAC`, bestätigen **Trotzdem hinzufügen** und geben **`202-61-129`** ein. So bleiben die 35 Kacheln beim Verlassen des Autos aus Ihrem privaten Zuhause heraus, während Siri bei verbundenem CarPlay nativ zuhause-übergreifend reagiert.
  - **Einheitliches Webportal, 3 Kurzbefehle & Sicherheit**: Im CarPlay-Betrieb **`http://touareg.local:8080`** (→ **Steuerung**, bzw. **`http://touareg.local:6001/`** ohne `8080`) in Safari öffnen, Öl-/Servicestatus prüfen und alle 3 signierten Kurzbefehle (**`查车况`**, **`途锐控车`**, **`途锐下车查车快照`**; auch unter `iPhone快捷指令/`) laden. Fenster/Schiebedach/Türen/Heckklappe sind rein **lesend** (Status direkt am Fahrzeug prüfen); nur über den privaten CarPlay-Link erreichbar; unabhängige, nicht-kommerzielle HAP-IP-Implementierung (**nicht Apple-MFi-zertifiziert**); während der Fahrt nicht ablenken lassen.
- **Einheitliche Lenkradtasten & Custom-Themes**: Im CarPlay-Cockpit wechseln **▲/▼** die Skins (inkl. integriertem Offroad-HUD, Ultra & Vinyl) und **Doppelklick `OK`** schaltet verzögerungsfrei auf die Werkskarte (oder beendet das Auto-Offroad-HUD); auf der Werkskarte funktioniert der Werkszoom wieder normal. Eigene 30fps-Themes über `v23皮肤模板/` und [`tools/preview/index.html`](../tools/preview/index.html) testen und in **[Discussions](https://github.com/a78c7/touareg-cn-carplay-mods/discussions)** teilen (nur vertrauenswürdige Skripte laden; Drittanbieter-Pakete auf eigene Gefahr). Optionales 10Hz-CSV-Logging unter Konfigurator → USB-Tools auf einem separaten Stick ohne `Data`/`Meta`.
- **WLAN-OTA & Deinstallation**:
  - Ab `v25.4+` direkt unter `8080 → Einstellungen → Softwareupdate` aktualisieren (Ed25519-signiert + Ein-Klick-Rollback). Bei `v22.1–v25.3` zuerst `touareg-ota-v25.4.3.tar` manuell hochladen, neu starten und bei installiertem Siri / Apple Home `touareg-ota-plus-v25.4.3.tar` nachziehen. Ältere Versionen oder Moduländerungen per `.zip` über USB flashen.
  - Gewünschte Module im Konfigurator auf **Deinstallieren** setzen, Abhängigkeiten prüfen, speichern und einmal flashen (beim Entfernen von **HUD** werden **Cockpit-Karte**, **Siri-Kurzdruck** und Teile der Popup-Filter betroffen; **ab `v25.4+` bleibt die HomeKit-Kopplung beim Entfernen von Slot-99 erhalten** — [vor dem Verkauf die Kopplung aufheben](09-Siri与家庭控车.md); das Entfernen der Konsole löscht Update-Sicherungen). Die Deinstallation entfernt die Funktion samt ihrer Konfigurationsänderungen, ist aber kein Werksreset: Die ModKit-Basis bleibt im Gerät (ein kleines Startskript, das das originale Startprogramm aufruft, sowie `/mnt/ota/modkit`).
- **Hardware-Grenzen, Android-Projektion & EU-/MH2p-Fahrzeuge**:
  - Nick-/Rollwinkel erfordern Luftfederung (ohne automatisch ausgeblendet); Start/Stopp und 360°-Abbiege-/Radarassistent erkennen die Ausstattung automatisch; Tankinhalt standardmäßig 90 L (75 L EU / 76 L eHybrid einstellbar); Gangübersetzung auf 3.0T kalibriert. Bei wiederholten Fehlern erfolgt automatischer Werks-Fallback, und `8080` schaltet über 3 km/h auf schreibgeschützt. **Während der Fahrt niemals die Konsole bedienen; maßgeblich sind stets Werkstacho und Warnleuchten.**
  - Kabelgebundenes Vollbild-Baidu-CarLife+ (`1664×736@20fps`, Absturzschutz, optionales HUD; die CarLife-Spiegelung ins Kombiinstrument ist standardmäßig aus und lässt sich nach Installation der Cockpit-Karte unter `8080 → Einstellungen` einschalten — siehe [`docs/08`](08-全屏百度CarLife增强.md)) sowie Android Auto laufen unabhängig neben CarPlay. Auf EU-Touareg (z. B. P2869, siehe [Touareg-Freunde-Thread](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/)) sowie MH2p-Modellen von Audi, Porsche PCM 5, Bentley und Lamborghini überspringen CN-spezifische Patches sicher (siehe [`docs/06`](06-给其他车型的建议.md)).
- **Häufige Fehler & Logs**:
  - Stick nicht erkannt / kein Neustart: vorderen Datenport, ≤ 32 GB FAT32, Root-Ebene und gespeicherte `Data`/`Meta`-Ordner prüfen (`Filename too long` in `_ModKit_Update.log` ist harmlos; siehe [#33](https://github.com/a78c7/touareg-cn-carplay-mods/issues/33), [#40](https://github.com/a78c7/touareg-cn-carplay-mods/issues/40));
  - Kabel-CarPlay geht, Wireless nach P2878-Update nicht: **5GHz-Fix** aktivieren und neu koppeln ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)); HUD-/Cockpit-Ausrichtung siehe [#44](https://github.com/a78c7/touareg-cn-carplay-mods/issues/44);
  - Cockpit startet gelegentlich auf Werkskarte: CarPlay einmal neu verbinden; Händler-Mod-Konflikte siehe [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10), [#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16) und [`docs/07`](07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥);
  - Anonymisiertes `touareg_diag_sanitized.txt` ab `v25.4+` direkt oben unter **`8080 → Einstellungen`** laden (v25.3: `Erweitert & Diagnose`, älter: `Logs`, oder auf einem weiteren leeren FAT32-Stick nur `cluster_logs` anlegen und 2 Minuten anstecken). **Auch in `sanitized`-Dateien persönliche Daten vor dem Teilen prüfen; niemals private Schlüssel, Passwörter, `backup/`, Roh-Logs oder komplette USB-Inhalte öffentlich hochladen.**

</details>

<details>
<summary><b>8080-Einstellungen &amp; OTA, Architektur, On-Demand-SSH, Entwicklerdoku &amp; Dank</b></summary>

<br>

<div align="center">
  <img src="img/wireless_console_ops.png" alt="Webkonsole Einstellungen mit Werks-Komfortfunktionen, Offroad-HUD, Werkskarten-Overlay und Offline-OTA" width="620">
  <br>
  <sub><code>8080 → Einstellungen</code>: Start/Stopp, 360°-Assistenten, Offroad-HUD und Werkskarten-Overlay live umschalten, signierte Online-/Offline-OTA-Updates einspielen; Technik-Optionen liegen sauber eingeklappt unter Erweitert &amp; Diagnose (<a href="img/console_settings_preview.png">Vorschau neuer Einstellungen</a>).</sub>
</div>

<br>

<div align="center">
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/arch_dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="img/arch_light.svg">
  <img src="img/arch_light.svg" alt="VW Touareg MH2p Open-Source-Komplettpaket Architektur (Slots 97/98/99 & HomeKit)" width="92%">
</picture>
</div>

- **Vollständiges Changelog**: [`docs/RELEASE_NOTES.md`](RELEASE_NOTES.md).
- **On-Demand-SSH (`:2012`)**: SSH im Konfigurator aktivieren (fahrzeugspezifischer Ed25519-Schlüssel landet auf dem Desktop, niemals auf dem Stick) und bei Bedarf unter `8080 → Einstellungen → Erweitert & Diagnose` für 30 Minuten einschalten (schaltet nach Ablauf oder Neustart automatisch ab; Details in [`docs/07`](07-无线控制台与SSH开发.md)).
- **Doku & Quellcode**: Praxisberichte in [`docs/01~09`](README.md) (Chinesisch), Plattformreferenz in [`docs/reference/`](reference/README.md), Quellcode unter [`src/`](../src), Konfigurator & Theme-Sandbox unter [`tools/`](../tools).
- **Dank**: An [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot) ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)), [massif-01](https://github.com/massif-01) ([#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)), [sy6904](https://github.com/sy6904) ([#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)), [Lovingwatchcat](https://github.com/Lovingwatchcat) ([#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)) sowie die Upstream-Autoren [LawPaul/MH2p_SD_ModKit](https://github.com/LawPaul/MH2p_SD_ModKit), [fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster) & [mh2p-ssh-access](https://github.com/fifthBro/mh2p-ssh-access), [davecozens/touareg-carplay](https://github.com/davecozens/touareg-carplay) und [luka-dev](https://github.com/luka-dev).

</details>

---

<a id="sister-project"></a>

## Schwesterprojekt: OBD BLE Blackbox (Zero-Drain Diagnose-Logger)

Wer ein übriges Android-Smartphone und einen BLE-OBD-II-Adapter (z. B. Vgate vLinker MC+) besitzt und tiefere Motor-/Getriebe-Telemetrie auslesen möchte, die die Head-Unit nicht liefert (Ladedruck, Zündwinkelrücknahme, Ladeluft-/Abgastemperatur, Raildruck, Fehlercodes und 12V-Batterietrends) — **ganz ohne Head-Unit-Flash und mit strenger 100 %-Nur-Lese-Sperre fürs Steuergerät** — findet das unabhängige Open-Source-Projekt unter **[a78c7/obd-ble-blackbox](https://github.com/a78c7/obd-ble-blackbox/blob/main/README.en.md)** (markenunabhängig, wacht per Hardware-BLE-Filter in 3–5 s auf und beendet sich beim Parken ohne Ruhestrom; inkl. lokalem CSV-Export, Python-Auswertung und optionaler Private-Cloud-Synchronisation).

<details>
<summary><b>Web-Dashboard &amp; Diagnose-Vorschauen einblenden (3 anonymisierte Demo-Grafiken)</b></summary>

<br>

<div align="center">
  <img src="img/obd_blackbox_overview.jpg" alt="OBD-Diagnoseübersicht mit Gesundheitswert, Spitzenwerten und Mehr-Fahrten-Trend (Demo)" width="780">
  <br>
  <sub><b>Gesamtübersicht &amp; Langzeittrend</b>: Gesundheitsscore, Spitzenwerte für Ladedruck/Leistung/Drehmoment/Raildruck, LTFT-Trend und Nur-Lese-Steuergeräteinfo.</sub>
</div>

<br>

<div align="center">
  <img src="img/obd_blackbox_dyno.jpg" alt="OBD-Fahrtenarchiv, Virtual-Dyno-Kurve und Beschleunigungssegmente (Demo)" width="780">
  <br>
  <sub><b>Fahrtenarchiv &amp; Virtual Dyno</b>: Drehzahlsynchrone Leistungs-/Drehmoment-/Ladedruckkurven samt automatisch erkannten Volllast-Pulls.</sub>
</div>

<br>

<div align="center">
  <img src="img/obd_blackbox_deep.jpg" alt="OBD 4-fach synchronisierte Tiefendiagnose-Kurven (Demo)" width="780">
  <br>
  <sub><b>4-fach synchronisierte Tiefendiagnose</b>: gekoppelter Zoom über Ladedruck/Drehzahl, Zündung/Lambda, Ladeluft-/Kühlwasser-/Abgastemperatur sowie Raildruck/Fuel-Trims.</sub>
</div>

<br>

> *Hinweis: Die obigen Vorschauen zeigen ein helles Web-Dashboard mit rein synthetischen, anonymisierten Beispieldaten (ohne reale Fahrzeugdaten oder Zeitstempel). Das Open-Source-Repository enthält die Zero-Drain-Android-App (Lokal- oder Private-Cloud-Modus), abhängigkeitsfreie Python-Analyseskripte (`analyze_obd.py` / `trend_obd.py`) sowie den Self-Hosted-Empfänger — siehe [a78c7/obd-ble-blackbox](https://github.com/a78c7/obd-ble-blackbox/blob/main/README.en.md).*

</details>

---

## Lizenz & Haftungsausschluss

100 % kostenlos und Open Source — **kommerzielle Nutzung, Weiterverkauf, bezahlte Installation oder Bündelung sind strikt untersagt**. Falls Sie dafür bezahlt haben, fordern Sie umgehend Ihr Geld zurück. Das Repository enthält keine urheberrechtlich geschützten OEM-Dateien und steht in keiner Verbindung zu Volkswagen AG, Audi, Porsche, Bentley, Lamborghini, Apple, Google, AMap oder Baidu. `vw_homekit` ist eine unabhängige, nicht-kommerzielle HAP-IP-Implementierung und **nicht Apple-MFi-zertifiziert** (CarPlay, HomeKit und Siri sind Marken von Apple Inc.). Nutzung auf eigene Gefahr.

Eigene Komponenten stehen unter **[PolyForm Noncommercial 1.0.0](../LICENSE) + [Zusatzbedingungen](licenses/LICENSE.ADDITIONAL-TERMS.md)**; `src/cl_render/` samt kompiliertem `cl_render` (inkl. dual lizenzierter `src/common/*.h`-Header) sowie Upstream-Module stehen unter **[CC BY-NC-SA 4.0](licenses/CC-BY-NC-SA-4.0.md)** ohne Zusatzbedingungen; Dokumentation unter `docs/` steht unter **CC BY-SA 4.0**; vollständige Hinweise in **[THIRD_PARTY_NOTICES.md](licenses/THIRD_PARTY_NOTICES.md)**.
