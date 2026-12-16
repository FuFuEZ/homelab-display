#pragma once
// Kalender: iCal-Links aus der Konfiguration, abgeholt und ausgewertet von der Display-Bridge.
#include <Arduino.h>
namespace calendar {
  void begin();
  void configChanged();
  void refresh();     // sofort neu laden (Knopf), Zwischenspeicher der Bridge wird verworfen
  void runNow();      // Worker-Task (ruft nur ab, wenn fällig: alle 15 min)
  bool loop();        // Haupt-Task: true = g_state.calendar aktualisiert
}
