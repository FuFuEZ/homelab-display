#!/usr/bin/env bash
# Homelab Deck – Installation und Update unter Linux (CachyOS / Arch, auch andere Distributionen)
#   ./install.sh            bauen, installieren, (neu) starten
#   ./install.sh --remove   alles wieder entfernen
set -euo pipefail
cd "$(dirname "$0")"

BIN="$HOME/.local/bin/homelab-deck"
APPS="$HOME/.local/share/applications"
say() { printf '\033[1;36m==>\033[0m %s\n' "$*"; }

stop_running() {
  curl -s -m 2 -X POST -H 'X-Deck: 1' http://127.0.0.1:8099/api/quit >/dev/null 2>&1 || true
  pkill -x homelab-deck 2>/dev/null || true
  sleep 1
}

if [[ "${1:-}" == "--remove" ]]; then
  stop_running
  rm -f "$BIN" "$APPS/homelab-deck.desktop" "$HOME/.config/autostart/homelab-deck.desktop"
  sudo rm -f /etc/udev/rules.d/60-homelab-deck-uinput.rules /etc/modules-load.d/homelab-deck.conf
  say "Entfernt. Einstellungen liegen weiter in ~/.config/HomelabDeck"
  exit 0
fi

# 1) Pakete
if command -v pacman >/dev/null; then
  need=()
  for p in go playerctl xdg-utils libpulse libnotify; do pacman -Qq "$p" >/dev/null 2>&1 || need+=("$p"); done
  if ((${#need[@]})); then say "Installiere: ${need[*]}"; sudo pacman -S --needed --noconfirm "${need[@]}"; fi
  if ! command -v kdotool >/dev/null && [[ "${XDG_CURRENT_DESKTOP:-}" == *KDE* ]]; then
    for h in paru yay; do
      if command -v $h >/dev/null; then say "Installiere kdotool (für „aktives Fenster“) über $h"; $h -S --needed --noconfirm kdotool || true; break; fi
    done
  fi
elif ! command -v go >/dev/null; then
  echo "Go fehlt – bitte Paket 'go' (bzw. golang) installieren." >&2; exit 1
fi

# 2) bauen
say "Baue homelab-deck"
mkdir -p build
CGO_ENABLED=0 go build -trimpath -ldflags "-s -w" -o build/homelab-deck .

# 3) Zugriff auf /dev/uinput (Tastenkürzel)
if [[ ! -f /etc/udev/rules.d/60-homelab-deck-uinput.rules ]] || ! cmp -s packaging/60-homelab-deck-uinput.rules /etc/udev/rules.d/60-homelab-deck-uinput.rules; then
  say "Richte /dev/uinput ein (sudo)"
  sudo install -Dm644 packaging/60-homelab-deck-uinput.rules /etc/udev/rules.d/60-homelab-deck-uinput.rules
  echo uinput | sudo tee /etc/modules-load.d/homelab-deck.conf >/dev/null
  sudo modprobe uinput || true
  sudo udevadm control --reload-rules
  sudo udevadm trigger --sysname-match=uinput || true
fi

# 4) installieren und starten
stop_running
install -Dm755 build/homelab-deck "$BIN"
install -Dm644 packaging/homelab-deck.desktop "$APPS/homelab-deck.desktop"
sed -i "s|^Exec=.*|Exec=$BIN --editor|" "$APPS/homelab-deck.desktop"
say "Starte Homelab Deck"
setsid -f "$BIN" --editor >/dev/null 2>&1 < /dev/null
say "Fertig. Editor: http://127.0.0.1:8099  (Startmenü: „Homelab Deck“)"
[[ -w /dev/uinput ]] || echo "   Hinweis: Für Tastenkürzel einmal ab- und wieder anmelden."
