# Homelab-Display

Status-Display für das Homelab am Schreibtisch – plus Stream-Deck für den PC.

| Ordner | Inhalt |
| --- | --- |
| [`display/`](display/) | Firmware für das ESP32-Display (C++, Arduino, LVGL) und die Display-Bridge (Python, läuft im LXC) |
| [`deck-agent/`](deck-agent/) | PC-Agent für das PC-Deck (Go) – **Linux (CachyOS)** und Windows |
| [`docs/`](docs/) | Protokoll PC-Deck, Bildschirmfotos |

## Schnellstart

**Display aktualisieren:** Weboberfläche `http://192.168.178.52` → Firmware → `display/firmware/homelab-display-<version>-ota-update.bin` hochladen. Die Bridge aktualisiert sich danach selbst.

**PC-Deck unter CachyOS:**

```bash
git clone https://github.com/FuFuEZ/homelab-display.git
cd homelab-display/deck-agent && ./install.sh
```

Im Editor (http://127.0.0.1:8099) unter „Verbindung“ einen Schlüssel erzeugen und im Display-Webinterface unter „PC-Deck“ eintragen. Details: [deck-agent/README.md](deck-agent/README.md).

## Stand

- Display-Firmware 0.11.2 (ESP32-2432S028 „CYD“), Umzug auf ein größeres Board (CrowPanel Advance / Waveshare ESP32-S3) geplant
- Deck-Agent 1.3.0: Linux-Version mit PipeWire/novapro, Windows-Version mit SteelSeries Sonar
