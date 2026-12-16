# Homelab-Display – mit Display-Bridge

Firmware für den **ESP32-2432S028 (CYD, Variante Micro-USB + USB-C, ST7789)**.
Phase 1 enthält Display, Touch, SD-Karte, WLAN-Einrichtung, Weboberfläche, Updates per WLAN, Status-LED,
automatisches Dimmen und die Oberfläche nach **Design A** mit **Testdaten** (Demo-Modus).

Bildschirmfotos aus dem Simulator liegen in `../docs/bilder/`.

---

## 1. Flashen – Weg A: ohne Installation (Browser)

1. Chrome oder Edge öffnen: **https://espressif.github.io/esptool-js/**
2. Display per USB anschließen → **Connect** → den COM-Port wählen
   (Windows: Treiber **CH340** nötig, falls kein Port erscheint)
3. Unter *Flash Address* `0x0` eintragen, Datei **`firmware/homelab-display-0.10.1-komplett.bin`** wählen
4. **Program** – nach ca. 1 Minute fertig, dann einmal **Reset** am Board drücken

> Klappt die Verbindung nicht: **BOOT** gedrückt halten, kurz **RST** drücken, BOOT loslassen, dann erneut *Connect*.

## 1. Flashen – Weg B: PlatformIO (für die weitere Entwicklung)

1. VS Code + Erweiterung **PlatformIO IDE** installieren
2. Diesen Ordner öffnen (`File → Open Folder`)
3. Unten in der Statusleiste **→ (Upload)** klicken. Libraries werden automatisch geladen.
4. Serieller Monitor: Stecker-Symbol (115200 Baud)

## 2. Erster Start

1. **Touch kalibrieren:** Es erscheinen nacheinander 3 Kreuze → jeweils genau draufdrücken (am besten mit Fingernagel oder Stift).
2. **WLAN einrichten:** Das Display zeigt eine Anleitung.
   - Mit dem Handy ins WLAN **`Homelab-Display-Setup`** gehen
   - Die Einrichtungsseite öffnet sich (sonst **192.168.4.1** aufrufen)
   - Dein WLAN wählen, Passwort eingeben, speichern
3. Danach erscheint die Startseite mit **Testdaten**. Alle 45 Sekunden wechselt die Demo zwischen
   „Alles OK" und „2 Probleme". So kannst du Status-Anzeige, LED, Fehlerliste und Bestätigungsdialog ausprobieren.

**Tipp:** Leg in der FritzBox gleich eine feste IP für das Display an (Heimnetz → Netzwerk → Gerät → „Immer die gleiche IPv4-Adresse").

## 3. Weboberfläche

**http://homelab-display.local** (oder die IP aus *System* auf dem Display)
Benutzer **`admin`**, Passwort **`homelab`** → bitte in der Konfiguration ändern (`webPassword`).

- **Status:** WLAN, RAM, SD-Karte, Lichtsensor-Rohwert, Helligkeit
- **Konfiguration:** JSON-Editor (wird im Flash und als Backup auf der SD-Karte gespeichert)
- **Firmware-Update:** `.bin` hochladen (siehe unten)
- **Aktionen:** Touch kalibrieren, Neustart, WLAN zurücksetzen

### Wichtige Einstellungen

| Feld | Bedeutung |
|---|---|
| `display.rotation` | `1` = quer, `3` = quer um 180° gedreht (wenn das Display „auf dem Kopf" steht) |
| `display.autoDim` | automatisch dimmen über den Lichtsensor |
| `display.ldrBright` / `ldrDark` | Lichtsensor-Rohwert für „hell" bzw. „dunkel". Werte im Status ablesen: einmal bei Licht, einmal abends, dann eintragen |
| `display.brightnessMin` / `Max` | Helligkeit nachts / tagsüber (0–255) |
| `display.alarmBoostS` | bei neuem Problem für X Sekunden volle Helligkeit |
| `led.enabled` / `led.brightness` | Status-LED (aus = alles OK, gelb = Warnung, rot blinkend = Ausfall) |
| `hosts[]` | Proxmox-Server: `url` (https://IP:8006), `tokenId` (`dashboard@pve!display`), `tokenSecret`, `enabled`. Mehrere Server möglich |
| `ignoreVmids` | Gäste, die absichtlich aus sein dürfen, z. B. `[200]` → kein Alarm, Anzeige „pausiert" |
| `ipOverrides` | IP-Anzeige für VMs ohne Guest Agent, z. B. `{"100": "192.168.178.75"}` |
| `pollIntervalS` | Abfrage-Intervall in Sekunden (Standard 10) |
| `demoMode` | Testdaten, solange kein Proxmox-Host mit Token eingetragen ist |
| `network.staticIp` | feste IP (leer = automatisch per DHCP) |
| `services[]` | Dienst-Checks („Ports“) – am einfachsten über **Dienste & Ports** in der Weboberfläche pflegen |
| `failThreshold` | so viele Fehlversuche nacheinander, bis ein Dienst als gestört gilt (Standard 2) |

## 4. Updates per WLAN

- **Browser:** Weboberfläche → Firmware-Update → `firmware/homelab-display-…-ota-update.bin`
  (bzw. bei PlatformIO `.pio/build/cyd2usb/firmware.bin`)
- **PlatformIO:** `pio run -e cyd2usb_ota -t upload`
  (in `platformio.ini` unter `--auth=` dein Web-Passwort eintragen)

Die Konfiguration bleibt bei Updates erhalten.

## 5. SD-Karte

FAT32, max. 32 GB. Ordner `/homelab/` wird automatisch angelegt:
- `config-backup.json` – Backup der Konfiguration (wird automatisch zurückgespielt, falls der Flash leer ist)
- `events.csv` – Ereignis-Log (Zeit; Art; Text)

## 6. Fehlerbehebung

| Problem | Lösung |
|---|---|
| Farben invertiert (Hintergrund weiß) | in `platformio.ini` `-DTFT_INVERSION_OFF=1` → `-DTFT_INVERSION_ON=1`, neu flashen |
| Rot und Blau vertauscht | `-DTFT_RGB_ORDER=TFT_BGR` → `TFT_RGB` |
| Bild steht auf dem Kopf | `display.rotation` auf `3`, danach neu kalibrieren |
| Touch trifft daneben | Beim Einschalten **BOOT** gedrückt halten → Kalibrierung, oder *System → Touch kalibrieren* |
| Display bleibt dunkel | `display.autoDim` auf `false` testen; Lichtsensor-Werte in der Weboberfläche prüfen |
| SD-Karte „nicht gefunden" | FAT32 formatieren, Karte ganz einstecken, Neustart |
| WLAN gewechselt | Weboberfläche → *WLAN zurücksetzen* (oder Display neu flashen mit „Erase") |

## Projektaufbau

```
platformio.ini          Board, Libraries, Display-Pins
include/config.h        Pinbelegung, Konstanten
include/app_state.h     Datenmodell (Nodes, Gäste, Dienste, Internet, Probleme)
include/lv_conf.h       LVGL-Einstellungen
src/main.cpp            Start und Hauptschleife
src/settings.*          Konfiguration (LittleFS + SD-Backup)
src/hal_display.*       Display, Touch, Hintergrundbeleuchtung, Lichtsensor
src/hal_led.*           Status-LED
src/net.*               WLAN-Einrichtung, mDNS, Uhrzeit (NTP), OTA
src/webui.*             Weboberfläche
src/eventlog.*          Ereignis-Log (RAM + SD)
src/demo.*              Testdaten (Phase 1)
src/ui/                 Oberfläche (Design A), Schriften mit Umlauten + Icons
tools/make_fonts.sh     Schriften neu erzeugen
```

## Proxmox (Phase 2)

Das Display fragt alle `pollIntervalS` Sekunden `/cluster/resources` ab (Nodes + alle VMs/LXCs).
IPs: LXC über `/lxc/<id>/interfaces`, VMs über den QEMU Guest Agent (sonst `ipOverrides`).
Ein gestoppter Gast (außer Templates und `ignoreVmids`) ist ein Problem → rote Status-Anzeige + LED.
Ist Proxmox nicht erreichbar oder der Token falsch, erscheint das ebenfalls als Problem.

## Dienst-Checks (Phase 3)

Weboberfläche → **Dienste & Ports** → „+ Port hinzufügen“: Gast wählen (dann wird automatisch dessen IP benutzt) oder eine Adresse eintragen, Art und Port wählen.

| Art | Prüft |
|---|---|
| HTTP / HTTPS | Webserver antwortet (jede Antwort unter 500 zählt als OK, auch Login-Seiten) |
| TCP | Port ist offen |
| DNS | DNS-Server beantwortet eine Testabfrage |
| Minecraft | Server antwortet auf den Status-Ping, zeigt Spielerzahl |

Läuft ein Gast, aber ein Port antwortet nicht → **gelb** („läuft, aber nicht erreichbar“), mit Neustart-Knopf in der Fehlerliste.
Ist der Gast selbst aus, werden seine Ports nicht als Extra-Fehler gemeldet.
Auf dem Display: Gäste-Liste zeigt die Ports (`:8123 ✓`), Antippen eines Gasts öffnet seine Detailseite.

## Display-Bridge (empfohlen)

Der ESP32 hat ohne PSRAM zu wenig RAM für dauerhaft stabile HTTPS-Verbindungen. Die **Bridge** (Ordner `bridge/`,
nur Python-Standardbibliothek) läuft in einem kleinen LXC und übernimmt: Proxmox-API (HTTPS, inkl. IPs),
HTTPS- und Minecraft-Checks, später die Aktionen. Das Display spricht mit ihr nur einfaches HTTP.

1. Neuen **Debian-12-LXC** anlegen (z. B. Community-Script `debian`, 1 Kern, 512 MB RAM, 2 GB Disk, DHCP).
2. In der Konsole des LXC als root (der genaue Befehl steht auch in der Weboberfläche unter **Display-Bridge**):
   `bash <(curl -fsSL http://192.168.178.52/bridge/install.sh)` – fragt nach Proxmox-Adresse und Token-Secret.
3. Am Ende zeigt das Skript **Adresse** und **Schlüssel** → in der Weboberfläche unter **Display-Bridge** eintragen.
4. In der FritzBox für den LXC „Immer die gleiche IPv4-Adresse“ setzen.

Update der Bridge: denselben Befehl erneut ausführen (Konfiguration bleibt). Log: `journalctl -u display-bridge -f`.
Konfiguration der Bridge: `/etc/display-bridge/config.json`. Ohne eingetragene Bridge fragt das Display Proxmox wie bisher direkt.

## Home Assistant („Zuhause“)

Die Kachel **Zuhause** öffnet eine Steuerseite mit bis zu 12 Geräten. Lampen/Schalter/Ventilatoren: antippen = umschalten.
Szenen/Skripte/Knöpfe: antippen = starten. Garagentor/Rollläden/Schlösser: mit Sicherheitsabfrage.
Einrichtung: Weboberfläche → **Home Assistant** → Adresse + langlebiger Token → Speichern → **Geräte laden** → Haken setzen → Speichern.
Das Display spricht HA direkt per HTTP an (Zustände alle 10 s, Schaltbefehle sofort). Die Geräteliste zum Auswählen holt die Bridge.

Die Dienst-Checks (Ports) stehen jetzt bei den **Gästen** (Liste + Detailseite); Checks ohne eigenen Gast unten unter „Weitere Dienste“.

## Bildschirmschoner + Wetter

Nach `screensaver.timeoutS` Sekunden ohne Berührung (Standard 120) zeigt das Display Uhr, Datum, Wetter mit 3-Tage-Vorschau
und unten einen Statusbalken (grün „Alles läuft“, rot/gelb mit den Namen der Probleme). Antippen → Dashboard,
Antippen des roten Balkens → Fehlerliste. Wetter kommt über die Bridge von Open-Meteo (kostenlos, ohne Anmeldung).

| Feld | Bedeutung |
|---|---|
| `screensaver.enabled` / `timeoutS` | Bildschirmschoner an/aus, Zeit bis zum Zurückspringen |
| `weather.name` / `lat` / `lon` | Ort für das Wetter (Standard Lüdenscheid) |

**Kalender:** Weboberfläche → **Kalender** → iCal-Links eintragen (Google: „Privatadresse im iCal-Format“,
iCloud: „Öffentlicher Kalender“, `webcal://…`). Die Bridge lädt sie alle 15 min, versteht Serientermine, Ausnahmen,
ganztägige Termine und Zeitzonen. Der Bildschirmschoner zeigt die nächsten 2 Termine, Antippen → Terminliste.

**Nach einem Firmware-Update mit neuer Bridge-Version** den Installationsbefehl im Bridge-LXC einfach erneut ausführen.

## Internet (Phase 4)

Alle 10 s: Ping an die FritzBox und an `internet.pingTargets` (Standard 1.1.1.1, 8.8.8.8), DNS-Testabfrage,
FritzBox-Daten per UPnP (aktueller Durchsatz, Leitungsgeschwindigkeit, externe IP, Verbindungsdauer).

**FritzBox vorbereiten:** Heimnetz → Netzwerk → Netzwerkeinstellungen → **„Statusinformationen über UPnP übertragen“** aktivieren.

Internet-Seite: Diagramm der Latenz (60 min), Ping je Ziel, Jitter, Paketverlust, DNS, Durchsatz, Verfügbarkeit 24 h / 7 Tage
(auf der SD-Karte gesichert, `/homelab/netavail.bin`). Ausfälle landen mit Dauer im Ereignis-Log.
Diagnose: „FritzBox nicht erreichbar“ (WLAN/Repeater) · „FritzBox erreichbar, Internet nicht“ · „DNS antwortet nicht“.

| Feld | Bedeutung |
|---|---|
| `internet.enabled` | Internet-Überwachung an/aus |
| `internet.pingTargets` | Ping-Ziele (IP-Adressen, max. 4) |
| `internet.fritzbox` | IP der FritzBox für UPnP (leer = aus) |
| `internet.warnLatencyMs` / `warnLossPct` | ab wann „gestört“ (gelb) |

## Nächste Phasen

5. Aktionen (Starten/Neustart) über die Proxmox-API
6. ntfy-Benachrichtigungen
7. Home-Assistant-Modul (optional)
