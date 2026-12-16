# Homelab Deck – PC-Agent

Macht das Homelab-Display zum Stream-Deck für den PC: Lautstärke-Regler, Apps, Tastenkürzel, Makros, PC-Werte und automatische Seiten (z. B. „Spielen“, sobald CS2 läuft). Seiten und Tasten baust du im Browser-Editor unter http://127.0.0.1:8099.

Läuft unter **Linux** (CachyOS/Arch, KDE Plasma, Wayland oder X11) und **Windows 11**. Go, keine fremden Pakete.

## Linux (CachyOS)

```bash
git clone https://github.com/FuFuEZ/homelab-display.git
cd homelab-display/deck-agent
./install.sh
```

`install.sh` installiert fehlende Pakete (`go playerctl xdg-utils libpulse libnotify`, unter KDE zusätzlich `kdotool` aus dem AUR), baut das Programm, richtet `/dev/uinput` für Tastenkürzel ein, legt `~/.local/bin/homelab-deck` und einen Startmenü-Eintrag an und startet den Agent. Danach einmal ab- und wieder anmelden, damit Tastenkürzel funktionieren.

**Update:** `git pull && deck-agent/install.sh` – Einstellungen bleiben erhalten (`~/.config/HomelabDeck/deck.json`, Sicherungen in `sicherungen/`).
**Entfernen:** `deck-agent/install.sh --remove`

### Audio mit dem Arctis Nova Pro (novapro)

Unter Linux gibt es kein SteelSeries GG/Sonar. Die Regler steuern stattdessen die PipeWire-Kanäle von [novapro](https://github.com/FuFuEZ/nova-pro-linux):

| Regler im Deck | PipeWire |
| --- | --- |
| Master | Ausgang des Headsets (sonst Standardausgang) |
| Game / Chat / Media / Aux | NovaGame / NovaChat / NovaMedia / NovaAux |
| Mikro | Mikrofon des Headsets (sonst Standardeingang) |
| ChatMix | senkt NovaGame bzw. NovaChat ab |

Dafür muss novapro laufen und im Reiter „Mixer“ der Mixer eingeschaltet sein. Fehlende Kanäle werden am Display grau angezeigt. Die Seite „Headset“ schaltet ANC, Transparenz, EQ-Kurven und Sidetone über `novapro set …`.

### Unterschiede zu Windows

| Funktion | Linux |
| --- | --- |
| Tastenkürzel | eigene virtuelle Tastatur über `/dev/uinput` (auch Wayland), deutsches Layout wird erkannt |
| Medien | `playerctl` (Spotify, Browser, mpv …) |
| Sperren / Monitor aus / Schlafen / Aus | `loginctl`, `kscreen-doctor`, `systemctl` |
| Programme öffnen | Befehl (`discord`), Ordner (`~/Downloads`), Adresse (`steam://…`) oder `.desktop`-Datei |
| Automatische Seiten | mit `kdotool` nach aktivem Fenster, ohne kdotool sobald das Programm startet. `cs2.exe` passt auch auf das Linux-Programm `cs2`, Proton-Spiele werden am `.exe`-Namen erkannt |
| Autostart | `~/.config/autostart/homelab-deck.desktop` |
| Update | `git pull && install.sh` (unter Windows aktualisiert sich die exe selbst) |

## Windows

```powershell
cd deck-agent
$env:GOOS="windows"; go build -trimpath -ldflags "-H=windowsgui -s -w" -o HomelabDeck.exe .
```

HomelabDeck.exe einmal starten – sie installiert sich nach `%LOCALAPPDATA%\HomelabDeck` und holt Updates aus dem Ordner, aus dem sie gestartet wurde.

## Protokoll

Siehe [../docs/pc-deck-protokoll.md](../docs/pc-deck-protokoll.md).
