# PC-Deck – Protokoll v1

Display (Firmware ≥ 0.11.0) lauscht auf TCP-Port `deck.port` (Standard 7777). Der Deck-Agent auf dem PC verbindet sich.
Jede Nachricht ist **eine JSON-Zeile** (`\n`-getrennt, max. 24 KB).

## Anmeldung
- Agent → `{"t":"hello","v":1,"key":"…","name":"PC-NAME","ver":"1.0.0","mac":"AA:BB:…","ip":"…"}`
- Display → `{"t":"welcome","v":1,"name":"homelab-display","ver":"0.11.0","page":"<aktuelle Seite>"}`
  oder `{"t":"error","msg":"Schlüssel falsch"}` und trennt.
- Eine neue gültige Verbindung ersetzt die alte. MAC und Name merkt sich das Display (für „PC einschalten“).

## Agent → Display
| t | Felder | Bedeutung |
|---|---|---|
| `layout` | `rev`, `pages:[{id,title,sub,cols(1–6),rows(1–4),hidden,w:[…]}]` | komplettes Layout (max. 12 Seiten × 24 Elemente) |
| `set` | `id` + Zustandsfelder | neue Werte für ein Element (fehlende Felder bleiben) |
| `show` | `page`, `open` | Seite zeigen; `open` = auch von Startseite/Bildschirmschoner aus |
| `toast` | `msg` | kurze Meldung unten |
| `ping` / `pong` | | alle 10 s; Display trennt nach 30 s Stille |

Element: `id`, `k` (`btn` Taste, `tog` Schalter, `vs`/`hs` Regler senkrecht/waagerecht, `val` Anzeige), `x`,`y`,`w`,`h` (Rasterzellen),
`l` Beschriftung, `s` zweite Zeile, `i` Symbolname, `c` Farbe `#rrggbb`, `min`/`max` (Regler), `lp` (hat Aktion für langes Drücken).
Zustand: `v` Zahl, `vt` Anzeigetext, `on` (Taste aktiv / Regler stumm), `dis` (ausgegraut), `s2` (Zusatzzeile bei Anzeigen).

Symbole: volume mute mic micoff headphones gamepad chat music play pause prev next stop record lock moon power monitor microchip gpu
memory temp globe folder keyboard cube bolt plus home gear star terminal camera rotate light bell film code check xmark download upload
wifi print heart user cart fan plug tv fire desktop

## Display → Agent
- `{"t":"in","id":"…","e":"tap|long|chg|rel","v":42}` – `chg` beim Ziehen (max. ~10/s), `rel` beim Loslassen.
- `{"t":"page","id":"…"}` – Benutzer hat die Seite gewechselt.
- `{"t":"ping"}` → Antwort `pong`.

Die gesamte Logik (Sonar, Programme, Tasten, Makros, Kontext-Seiten) steckt im Agent; das Display zeichnet nur.
