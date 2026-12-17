# Erweiterungen für den VW Touareg mit MH2p

[Kompatibilität](#kompatibilität) · [Download](#download) · [Installation](#installation-in-4-schritten) · [Hilfe](#faq) · [中文](../README.md) · [English](README.en.md)

Für den **Touareg CR vor dem Facelift, China-Ausführung 2019–2023**, mit MH2p, 15-Zoll-Infotainment und 12-Zoll-Digital-Cockpit. Kabelloses CarPlay im Vollbild, Karte im Kombiinstrument und Abbiegehinweise im Head-up-Display. Siri ist optional. Der Quellcode ist einsehbar, die private, nicht gewerbliche Nutzung kostenlos.

![Vorschau des Kombiinstruments mit Fahrdaten links und Abbiegehinweisen rechts](img/cluster.png)

## Kompatibilität

- Prüfen Sie Modelljahr, beide Displays und Softwarestand. Ausgenommen sind das 9,2-Zoll-System mit analogen Anzeigen, der 7P, die chinesischen Facelift-Modelle 2025–2026 und das europäische Facelift ab 2024.
- **Gebrauchtwagen oder bereits modifiziert?** Prüfen Sie zuerst [mögliche Konflikte](07-无线控制台与SSH开发.md) und [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10). Verzichten Sie auf inoffizielle P2878-Firmwarepakete.
- Je nach Firmware und App gibt es Unterschiede. Bei einem [P9832](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7) erschienen Apple und Google Maps im Kombiinstrument, AMap und Baidu dagegen nicht. Für [P2869 in Europa](https://www.touareg-freunde.de/forum/thread/30309-geschafft-apple-carplay-im-digitalen-kombiinstrument-des-touareg-cr-mh2p-p2869/) gibt es einen positiven Erfahrungsbericht. Das sind Einzelfälle. Hinweise für [weitere MH2p-Fahrzeuge](06-给其他车型的建议.md).

Konfigurator, Handyoberfläche, lokale Sprachbefehle und Kurzbefehle sind auf Chinesisch. Die Anleitung nennt die chinesischen Schaltflächen zusammen mit ihrer Bedeutung.

<a id="download"></a>

## Welches Paket brauche ich?

**Erstinstallation, Funktionen hinzufügen oder entfernen, CarLife oder Konfigurator aktualisieren** — wählen Sie **touareg-cn-carplay-mods-v25.4.2.zip** unter den Anhängen der Veröffentlichung. Überspringen Sie die Archive unter `Source code`.

**Handyoberfläche v22.1 bis v25.3** — laden Sie die offiziell signierte Datei `touareg-ota-v25.4.2.tar` unter 设置 → 无线升级 (OTA) oder 运维 hoch. Im Stand manuell neu starten und erneut prüfen. Das alte TAR-Paket für v25.3 enthält keine Programme für Siri oder Apple Home.

**Ab v25.4** unter 设置 → 软件更新 (Softwareupdate) nach Updates suchen. Stabile Versionen sind voreingestellt, Beta-Versionen optional. Nach Bestätigung lädt das Handy das Paket herunter und überträgt es. Im Stand manuell neu starten. Bei vollständig installiertem Siri und Apple Home ergänzt `touareg-ota-plus-v25.4.2.tar` das Update. Der bisherige Siri-Kurzbefehl bleibt für Abfragen nutzbar. [Updates und Wiederherstellung auf Chinesisch](07-无线控制台与SSH开发.md)

**Fehlerbehebung v25.4.2**: Im Fahrzeug verifizierte Korrekturen für vertauschte Steigung/Gefälle, gespiegelten Kompass und fehlende Höhenanzeige („--“) sowie für die eigenständige Geländeansicht ohne CarPlay, Karten-Layout, versehentliche Sprachbefehle und direkte Browser-Updates in Festlandchina. Ergänzt zudem den direkten Siri-Kurzbefehl „查车况“ (Sprachsteuerung verkürzt auf „途锐控车“, ältere Kurzbefehle bleiben kompatibel) sowie Statuskarten für Ölstand und Serviceintervall in der 8080-Steuerungsansicht. Alle 7 Fahrzeugmodule werden aktualisiert.

[**Zur Veröffentlichung und dort Assets öffnen**](https://github.com/a78c7/touareg-cn-carplay-mods/releases/latest) · [Versionshinweise](RELEASE_NOTES.md)

> **Auf die Version achten.** Bei [v25.3](https://github.com/a78c7/touareg-cn-carplay-mods/releases/tag/v25.3) sind `Data` und `Meta` sofort nach dem Entpacken vorhanden. Die Installation kann schon vor der Konfiguration starten. Ab v25.4 (einschließlich v25.4.2) heißen die Ordner zunächst `__PendingData` und `__PendingMeta`. Erst nach Auswahl und Speichern einer Installation oder Deinstallation entstehen `Data` und `Meta`. Nicht von Hand umbenennen.

## Installation in 4 Schritten

1. Verwenden Sie einen **neuen, leeren FAT32-Stick mit höchstens 32 GB**. Überschreiben Sie keinen früheren Installations- oder Aufzeichnungsstick.
2. Entpacken Sie **sämtliche Dateien** direkt ins Hauptverzeichnis. `Mods`, `未选模块` und der Konfigurator müssen ohne weiteren Unterordner sichtbar sein.
3. Starten Sie `改装设置（Windows）.exe` oder `改装设置（Mac）.command` auf dem Stick. Wählen Sie eines der Pakete unten oder einzelne Module. Vergeben Sie für die Handyoberfläche ein Passwort mit 6–16 Buchstaben oder Ziffern. Klicken Sie unten rechts auf **保存到 U 盘** (Auf USB speichern). Prüfen Sie Bestätigung, Modulauswahl und beide Ordner `Data` und `Meta`. Bei Fehlern oder gemischten alten und neuen Ordnern den Stick nicht anschließen.
4. Werfen Sie den Stick sicher aus. Stellen Sie das Fahrzeug an einem gut belüfteten Ort ab und halten Sie die Stromversorgung stabil. Verwenden Sie vorne einen **USB-Datenanschluss** in der Armlehne oder unter der Mittelkonsole, ohne Adapter. Das Gerät startet meist nach etwa 10 Sekunden neu. **Erst nach Aufforderung abziehen.** Anschließend jede ausgewählte Funktion prüfen.

> Bei der ersten Vollbildinstallation kann `DO NOT PAY FOR THIS SOFTWARE` während der Prüfung **1–3 Minuten** stehen bleiben. Stick nicht bewegen oder abziehen und Stromversorgung nicht unterbrechen. Nur ein Update-Hinweis ohne Neustart? Siehe [Hilfe](#faq).

### Voreinstellungen

- **一键选：驾驶推荐全套** (Empfohlen) umfasst CarPlay im Vollbild und kabellos, HUD, Karte im Kombiinstrument und Handyoberfläche. Siri ist separat erhältlich.
- **一键选：满血全功能** (Erweitert) ergänzt Siri / Apple Home und das Ultra-Doppeldesign.
- Im frischen Paket ist zunächst kein Modul ausgewählt. Die automatische Abschaltung der Start-Stopp-Funktion und die 360°-Kamera bei Blinker oder Parkwarnton sind standardmäßig deaktiviert. Die automatische Geländeansicht ist aktiviert. Prüfen Sie die Auswahl vor dem Speichern.

<details>
<summary>Konfigurator und Position der Schaltfläche zum Speichern</summary>

Oben die Voreinstellung wählen, ① 选装功能 (Funktionen) und ② 仪表盘与皮肤 (Instrumente und Designs) prüfen und unten speichern. [Originalgröße](img/configurator.png)

![Voreinstellungen oben und Speichern unten rechts](img/configurator.png)

</details>

## Erste Schritte im Fahrzeug

Verbinden Sie im Stand CarPlay, wählen Sie mit der rechten Lenkradtaste die Navigation im Kombiinstrument und starten Sie eine Route in Apple Karten. Karte, HUD-Pfeile und Spurhinweise hängen von App und Ausstattung ab.

- **▲ / ▼** wechseln bei aktivierter Designfunktion die Ansicht. Auf der Werkskarte regeln sie den Zoom.
- **Zweimal OK** wechselt zwischen den Karten oder schließt die automatische Geländeansicht bzw. Vorschau. Mit eingeblendeten Datenfeldern auf der Werkskarte kann der Wechsel zurück etwa 1,5–2 Sekunden dauern.
- **Handyoberfläche** · Öffnen Sie bei verbundenem CarPlay in Safari `http://touareg.local:8080`. Bei kabelloser Verbindung geht alternativ `http://10.174.189.1:8080`. Über Teilen → Zum Home-Bildschirm legen Sie einen Direktzugriff an. Nur im Stand bedienen. Maßgeblich sind die Geschwindigkeitsanzeige und Warnungen des Fahrzeugs.

<p align="center"><img src="img/wireless_console.png" width="580" alt="Handyoberfläche auf Port 8080 mit 控车 (Fahrzeug) und 仪表 (Instrumente), hier mit optionaler Fahrzeugsteuerung"></p>

<a id="faq"></a>

## Hilfe und Datenschutz

- **Kein Neustart, Logs leer** · Datenanschluss, FAT32, Hauptverzeichnis und Speicherbestätigung prüfen. Siehe [#33](https://github.com/a78c7/touareg-cn-carplay-mods/issues/33) und [#40](https://github.com/a78c7/touareg-cn-carplay-mods/issues/40).
- **Karte fehlt nach der Installation** · Entfernen Sie externe Adapter und verbinden Sie CarPlay direkt per Kabel oder kabellos. Starten Sie die Navigation danach, zuerst mit Apple Karten. Ältere AMap-Tests nennen mindestens iPhone 12 und iOS 17.4. Prüfen Sie die aktuellen App-Anforderungen. Siehe [#44](https://github.com/a78c7/touareg-cn-carplay-mods/issues/44) bei verschobener Karte oder fehlenden Pfeilen.
- **Schwarze Ränder oder Funkprobleme** · Kopplung auf beiden Seiten löschen und neu verbinden. Funktioniert nach P2878 nur die Kabelverbindung, prüfen Sie 升 P2878 无线 5GHz 修复. Die Rundinstrumente lassen sich je nach Fahrzeug unter 设置 → 组合仪表 (Kombiinstrument) ausblenden.
- **Abbruch oder fehlende Funktionen** · Bewahren Sie Stick und Fahrzeugsicherung auf. Vermeiden Sie wiederholte Installationen. Suchen Sie in den [vorhandenen Meldungen](https://github.com/a78c7/touareg-cn-carplay-mods/issues) und nennen Sie Modelljahr, Firmware, Paketversion, Verbindung, Zeitpunkt und Symptome. [Problem melden](https://github.com/a78c7/touareg-cn-carplay-mods/issues/new/choose) · [Diskussionen](https://github.com/a78c7/touareg-cn-carplay-mods/discussions)

**Vor dem Teilen prüfen.** Ab v25.4 finden Sie den Diagnosebericht oben unter 设置 (Einstellungen). Bei v25.3 finden Sie ihn unter 设置 → 高级与排障 (Erweitert und Fehlerbehebung), bei älteren Versionen unter 日志 (Protokolle). Ohne Handyoberfläche auf einem weiteren leeren FAT32-Stick nur den Ordner `cluster_logs` im Hauptverzeichnis anlegen und den Stick etwa zwei Minuten anschließen.

Entfernen Sie auch aus `sanitized`-Dateien Namen, Standorte, Straßennamen, FIN und Sprachprotokolle. Teilen Sie nur relevante Ausschnitte. **Keine privaten Schlüssel, Passwörter, Sicherungen, Rohprotokolle oder kompletten USB-Inhalte an Foren, Chats oder KI-Dienste schicken.** Bei v25.3 kann eine Sprachabfrage als Befehl verstanden werden. Kontrollieren Sie Türen und Fenster am Fahrzeug.

## Funktionen und Einstellungen

![Geländeansicht mit Radstellung, Neigung, Temperaturen, Höhe und Luftfederung](img/offroad_hud_demo.jpg)

Die Geländeansicht erscheint im Kombiinstrument. Aktivieren Sie 设置 → 越野模式自动展开越野仪表 für die automatische Anzeige bei Gelände, Schnee oder Sand. Manuell gewählte Designs wechseln Sie mit ▲ / ▼.

<details>
<summary>Fahrdaten, Ultra-Navigation und Musik im Schallplattendesign</summary>

- Unter 仪表 (Instrumente) stehen 52 Datenfelder sowie Designauswahl und Upload bereit. Verfügbare Werte hängen von der Ausstattung ab. Nick- und Wankwinkel benötigen passende Fahrwerkssignale. Die Gangschätzung basiert auf dem 3.0 T. Passen Sie den Tankinhalt von 90 l bei Bedarf auf 76 oder 75 l an.
- Unter 设置 lassen sich Datenfelder auf der Werkskarte einblenden und nach dem Kartenwechsel beibehalten. Ohne CarPlay hat ein aktiviertes Standby-Design Vorrang.
- Vorlagen in `v23皮肤模板`, [Vorschau](../tools/preview/index.html) und [Design-API](../tools/preview/THEME_API_SPEC.md). Bei älteren Vorschauen gilt die Tastenbelegung oben. Laden Sie nur vertrauenswürdige Skripte. [Designs teilen](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/categories/%E8%87%AA%E5%88%B6%E5%8C%85%E4%B8%8E%E7%9A%AE%E8%82%A4%E5%88%86%E4%BA%AB)

![Ultra-Karte und Musikansicht mit Schallplatte. Liedtexte sind appabhängig und können verzögert erscheinen.](img/ultra_skin_demo.jpg)

</details>

<details>
<summary>Optionales Modul für Siri und Apple Home koppeln</summary>

1. Verbinden Sie CarPlay. Erstellen Sie in Apple Home über + → Zuhause hinzufügen ein eigenes Zuhause für das Fahrzeug, damit offline gemeldete Geräte die normale Ansicht nicht stören.
2. Wählen Sie dort + → Gerät hinzufügen → Weitere Optionen. Prüfen Sie die Zuordnung zum Fahrzeug, wählen Sie `TouaregAC` und geben Sie `202-61-129` ein.
3. Testen Sie etwa 22 °C für die Fahrerseite. Sitzlüftung, Massage, Lenkradheizung und Ambientebeleuchtung hängen von der Ausstattung ab. Die Zahl 35 umfasst die Bridge und bis zu 34 Geräte, darunter reine Sensoren.

Der Umfang unterscheidet sich zwischen 控车 (Fahrzeug), Apple Home und den drei chinesischen Kurzbefehlen in `iPhone快捷指令` für direkte Statusabfrage, Sprachsteuerung und Parkstatus. Siehe [Funktionsübersicht](09-Siri与家庭控车.md). Hinweise zu Türen, Fenstern, Dach und Heckklappe können unvollständig sein. Entriegeln und Fensterbetätigung sind nicht vorgesehen.

Bei alleiniger Installation der Fahrzeugsteuerung verwenden Sie `http://touareg.local:6001/`. [Einzelansicht](img/voice_console.png)

</details>

<details>
<summary>Start-Stopp, 360°-Kamera, Sprachbedienung, Meldungen und Android</summary>

- Unter 设置 lässt sich Start-Stopp einmal pro Zündzyklus deaktivieren. Die werkseitige Kamera kann bei langsamer Vorwärtsfahrt auf den Blinker oder einen Warnton vorne bzw. seitlich vorne reagieren. Das Fahrzeug beendet die Anzeige selbst. Prüfen Sie die Umgebung eigenständig.
- Den kurzen Tastendruck für Siri und die Hauptnutzer-Meldung finden Sie unter 设置. Bluetooth- und SIM-Filter wählen Sie am Computer unter ① 选装功能. [Einstellungen in v25.3](img/wireless_console_ops.png) · [Vorschau der neuen Einstellungen (Beispieldaten)](img/console_settings_preview.png)
- [Baidu CarLife+ per Kabel](08-全屏百度CarLife增强.md) bietet Vollbild und optionale HUD-Hinweise. Im Kombiinstrument bleibt die Werkskarte. Android Auto ist separat wählbar.

</details>

<details>
<summary>Wiederherstellung, Deinstallation und Aufzeichnung</summary>

- Verwenden Sie nur das passende signierte TAR dieses Projekts. Prüfen Sie nach dem Update die einzelnen Funktionen. Eine Wiederherstellung setzt vorhandene Sicherungen voraus und betrifft nur die aktualisierten Komponenten.
- Wählen Sie im vollständigen ZIP 卸载 (Deinstallieren), prüfen Sie Abhängigkeiten, speichern Sie und wiederholen Sie die Installation. Eine HUD-Deinstallation kann Karte, Sprachbedienung und Filter betreffen. Beim Entfernen der Fahrzeugsteuerung löscht v25.3 die HomeKit-Kopplung. Ab v25.4 bleibt sie erhalten. [Vor dem Verkauf die Kopplung aufheben](09-Siri与家庭控车.md). Beim Entfernen der Handyoberfläche werden Update-Sicherungen gelöscht. Sichern Sie Ihre Einstellungen vorab.
- Für [Fahrtdaten](04-仪表信息框.md) wählen Sie ④ U 盘工具 (USB-Werkzeuge). Verwenden Sie einen separaten Stick ohne aktive `Data`- oder `Meta`-Ordner.

</details>

<details>
<summary>Technische Dokumentation, Systemaufbau und Dank</summary>

Die technischen Hinweise sind auf Chinesisch. SSH lässt sich bei Bedarf gesondert aktivieren. Temporärer Zugang über 设置 → 高级与排障. Der private Schlüssel bleibt auf Ihrem Rechner.

[01 · Diagnose](01-调试环境与工具.md) · [02 · HUD](02-CarPlay导航上HUD.md) · [03 · Karte](03-CarPlay地图上仪表.md) · [04 · Messwerte](04-仪表信息框.md) · [05 · USB](05-全屏CarPlay与U盘包.md) · [06 · Weitere Modelle](06-给其他车型的建议.md) · [07 · SSH](07-无线控制台与SSH开发.md) · [08 · CarLife](08-全屏百度CarLife增强.md) · [09 · Siri](09-Siri与家庭控车.md)

[Plattform](reference/README.md) · [R1](reference/R1-系统结构与文件位置.md) · [R2](reference/R2-HMI-J9-Java.md) · [R3](reference/R3-车辆数据接口.md) · [R4](reference/R4-显示系统.md) · [R5](reference/R5-CarPlay与iAP2.md) · [Layout](reference/CLUSTER_LAYOUT_SPEC.md)

[hud-java](../src/hud-java) · [popup-filter-java](../src/popup-filter-java) · [voice-climate](../src/voice-climate) · [cluster-probe](../src/cluster-probe) · [clusterd](../src/clusterd) · [cl_render](../src/cl_render) · [vhpatch](../src/vhpatch) · [carlife](../src/carlife) · [touareg_netd](../src/touareg_netd) · [configurator](../tools/configurator)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/arch_dark.svg">
  <img src="img/arch_light.svg" alt="Systemarchitektur" width="880">
</picture>

- **Dank**: An [luanqibazao0123-bot](https://github.com/luanqibazao0123-bot) ([#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)), [massif-01](https://github.com/massif-01) ([#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)), [sy6904](https://github.com/sy6904) ([#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)), [Lovingwatchcat](https://github.com/Lovingwatchcat) ([#16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)) sowie die Upstream-Autoren [LawPaul/MH2p_SD_ModKit](https://github.com/LawPaul/MH2p_SD_ModKit), [fifthBro/mh2p-cluster](https://github.com/fifthBro/mh2p-cluster) & [mh2p-ssh-access](https://github.com/fifthBro/mh2p-ssh-access), [davecozens/touareg-carplay](https://github.com/davecozens/touareg-carplay) und [luka-dev](https://github.com/luka-dev).
</details>

<a id="sister-project"></a>

## Verwandtes Projekt und Unterstützung

[OBD BLE Blackbox](https://github.com/a78c7/obd-ble-blackbox) erfasst Motor- und Getriebedaten mit einem Android-Gerät und einem Bluetooth-OBD-Adapter. Das eigenständige Projekt unterstützt lokale CSV-Dateien und Python-Diagramme.

<p align="center"><a href="https://github.com/a78c7/obd-ble-blackbox"><img src="img/obd_blackbox_overview.jpg" width="460" alt="OBD-Fahrtübersicht mit simulierten Daten"></a></p>

<p><a href="https://github.com/a78c7/touareg-cn-carplay-mods/releases"><img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/downloads.svg" alt="Downloads gesamt"></a> <img src="https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/refs/heads/badges/stars.svg" alt="GitHub Stars"> <a href="https://touareg-likes.pages.dev/like"><img src="https://touareg-likes.pages.dev/badge.svg" alt="Likes"></a></p>

<details>
<summary>Freiwillige Unterstützung per WeChat</summary>

<img src="img/wechat_reward_card.jpg" alt="Freiwillige Unterstützung per WeChat" width="160">

</details>

## Lizenz & Haftungsausschluss

Unabhängig vom Volkswagen-Konzern, Apple, Google, AMap und Baidu. Die HomeKit-Bridge ist nicht von Apple MFi zertifiziert. Änderungen können die Garantie beeinflussen. Nutzung auf eigene Gefahr. Gewerblicher Weiterverkauf, bezahlte Installationen und kommerzielle Bündelung sind untersagt.

Eigene Komponenten stehen unter **[PolyForm Noncommercial 1.0.0](../LICENSE) + [Zusatzbedingungen](licenses/LICENSE.ADDITIONAL-TERMS.md)**. `src/cl_render/` samt kompiliertem `cl_render` (inkl. dual lizenzierter `src/common/*.h`-Header) sowie Upstream-Module stehen unter **[CC BY-NC-SA 4.0](licenses/CC-BY-NC-SA-4.0.md)** ohne Zusatzbedingungen. Dokumentation unter `docs/` steht unter **CC BY-SA 4.0**. Vollständige Hinweise in **[THIRD_PARTY_NOTICES.md](licenses/THIRD_PARTY_NOTICES.md)**.
