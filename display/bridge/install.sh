#!/usr/bin/env bash
# Installiert / aktualisiert die Homelab-Display-Bridge (Debian/Ubuntu-LXC).
# Aufruf im LXC:   bash <(curl -fsSL http://IP-DES-DISPLAYS/bridge/install.sh)
set -euo pipefail
SRC="__DISPLAY_URL__"
DIR=/opt/display-bridge
CFG=/etc/display-bridge/config.json

echo "== Homelab-Display-Bridge =="
if [ "$(id -u)" != "0" ]; then echo "Bitte als root ausführen."; exit 1; fi

echo "-> Pakete (python3, curl) ..."
apt-get update -qq >/dev/null
DEBIAN_FRONTEND=noninteractive apt-get install -y -qq python3 curl ca-certificates >/dev/null

echo "-> Programm laden ..."
mkdir -p "$DIR" /etc/display-bridge
curl -fsSL "$SRC/bridge/bridge.py" -o "$DIR/bridge.py"
chmod 755 "$DIR/bridge.py"

if [ ! -f "$CFG" ]; then
  echo
  echo "Proxmox-Zugang (der Token aus Datacenter > Permissions > API Tokens):"
  read -rp "  Proxmox-Adresse [https://192.168.178.69:8006]: " PVE </dev/tty
  PVE=${PVE:-https://192.168.178.69:8006}
  read -rp "  Token-ID [dashboard@pve!display]: " TID </dev/tty
  TID=${TID:-dashboard@pve!display}
  read -rsp "  Token-Secret (wird nicht angezeigt): " TSEC </dev/tty; echo
  KEY=$(python3 -c "import secrets; print(secrets.token_urlsafe(18))")
  PVE="$PVE" TID="$TID" TSEC="$TSEC" KEY="$KEY" python3 - "$CFG" <<'PY'
import json, os, sys
cfg = {"port": 8088, "key": os.environ["KEY"], "pollInterval": 10,
       "hosts": [{"name": "pve", "url": os.environ["PVE"].rstrip("/"), "tokenId": os.environ["TID"],
                  "tokenSecret": os.environ["TSEC"], "enabled": True, "ipOverrides": {}}]}
with open(sys.argv[1], "w") as f:
    json.dump(cfg, f, indent=2)
PY
  chmod 600 "$CFG"
else
  echo "-> Vorhandene Konfiguration bleibt erhalten ($CFG)"
fi

cat > /etc/systemd/system/display-bridge.service <<'UNIT'
[Unit]
Description=Homelab-Display-Bridge
After=network-online.target
Wants=network-online.target

[Service]
ExecStart=/usr/bin/python3 /opt/display-bridge/bridge.py
Restart=always
RestartSec=5
DynamicUser=no
User=root

[Install]
WantedBy=multi-user.target
UNIT
systemctl daemon-reload
systemctl enable --now display-bridge >/dev/null 2>&1
systemctl restart display-bridge
sleep 4

IP=$(hostname -I | awk '{print $1}')
KEY=$(python3 -c "import json;print(json.load(open('$CFG'))['key'])")
PORT=$(python3 -c "import json;print(json.load(open('$CFG')).get('port',8088))")
echo
if curl -fsS "http://127.0.0.1:$PORT/api/v1/health" >/dev/null; then
  STATUS=$(curl -fsS -H "X-Bridge-Key: $KEY" "http://127.0.0.1:$PORT/api/v1/proxmox" | python3 -c "import json,sys;d=json.load(sys.stdin);print(', '.join(h['name']+': '+('OK' if h['ok'] else h['error']) for h in d['hosts']) or 'noch keine Daten')" || echo "?")
  echo "Bridge läuft.  Proxmox: $STATUS"
else
  echo "ACHTUNG: Bridge antwortet nicht. Log ansehen: journalctl -u display-bridge -n 30"
fi
echo
echo "================================================================"
echo " Im Display (Weboberfläche > Bridge) eintragen:"
echo "   Adresse:   http://$IP:$PORT"
echo "   Schlüssel: $KEY"
echo "================================================================"
