#pragma once
// Wetter über die Display-Bridge (Open-Meteo). Abruf alle 10 Minuten im Worker-Task.
#include <Arduino.h>
namespace weather {
  void begin();
  void runNow();      // Worker-Task (ruft nur ab, wenn fällig)
  void configChanged();
  bool loop();        // Haupt-Task: true = g_state.weather aktualisiert
}
