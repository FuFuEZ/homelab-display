#pragma once
// Bambu-Lab-Drucker über die Display-Bridge (die hält die MQTT-Verbindung zum Drucker).
#include <Arduino.h>
namespace bambu {
  void begin();
  void runNow();        // Worker-Task: druckt -> jede Runde, sonst alle 30 s
  void configChanged();
  bool loop();          // Haupt-Task: true = g_state.bambu aktualisiert
}
