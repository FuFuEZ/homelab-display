#pragma once
// Internet-Überwachung: Ping (Gateway + Ziele), DNS-Test, FritzBox-Daten per UPnP,
// Verlauf der letzten 60 min und Verfügbarkeit (24 h / 7 Tage, auf SD gesichert).
#include <Arduino.h>

namespace netmon {
  void begin();             // nach settings::begin()
  void configChanged();
  bool loop();              // Haupt-Task: true = g_state.net wurde aktualisiert
  void runNow();            // Worker-Task: eine Messung

  // für Tests: Wert eines XML-Tags aus einer SOAP-Antwort
  String xmlValue(const String &xml, const char *tag);
}
