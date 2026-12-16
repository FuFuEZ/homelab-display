#pragma once
// PC-Deck: der Deck-Agent (Windows) verbindet sich per TCP (JSON-Zeilen, Protokoll v1) mit dem Display.
// Das Display zeichnet nur, was der Agent schickt (Seiten mit Tasten, Schaltern, Reglern, Anzeigen)
// und meldet Berührungen zurück. Die ganze Logik (Sonar, Apps, Makros) steckt im Agent.
#include <Arduino.h>
#include <vector>

struct DeckWidget {
  String id, label, sub, icon, vt, s2;
  char kind = 'b';            // b = Taste, t = Schalter, v = Regler senkrecht, h = Regler waagerecht, a = Anzeige
  uint8_t x = 0, y = 0, w = 1, h = 1;
  uint32_t color = 0;
  bool hasColor = false, al = false, on = false, dis = false, lp = false, hasV = false;
  int16_t min = 0, max = 100, v = 0;
  uint32_t rev = 0;           // steigt bei jeder Wertänderung
};

struct DeckPage {
  String id, title, sub;
  uint8_t cols = 4, rows = 3;
  bool hidden = false;
  std::vector<DeckWidget> w;
};

namespace deck {
  struct Status {
    bool enabled = false, listening = false, connected = false;
    String pcName, pcIp, pcMac, agentVer, lastError;
    uint32_t sinceMs = 0;
  };
  void begin();
  void configChanged();
  bool loop();                                   // Haupt-Task; true = Status/Layout/Werte geändert

  Status status();
  std::vector<DeckPage> &pages();
  uint32_t layoutRev();                          // steigt bei neuem Layout
  uint32_t valueRev();                           // steigt bei neuen Werten
  int pageIndex(const String &id);

  // Vom Agent angefordert: Seite zeigen (open = auch aus Startseite/Bildschirmschoner holen)
  bool takeShow(String &page, bool &open);
  bool takeToast(String &msg);

  // Eingaben ans Agent
  void sendInput(const String &id, const char *ev, int v = 0);
  void sendPage(const String &id);
  void setCurrentPage(const String &id);         // ohne Meldung (z. B. Start)
  bool wakePc();
}
