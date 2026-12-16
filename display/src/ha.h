#pragma once
// Home Assistant: Zustände der ausgewählten Geräte (direkt per HTTP im Heimnetz) und Aktionen.
#include <Arduino.h>
namespace ha {
  void begin();
  void configChanged();
  void runNow();                                   // Worker-Task: Aktionen ausführen, Zustände holen
  bool loop();                                     // Haupt-Task: true = g_state.ha aktualisiert
  // Haupt-Task, z. B. ("light.kueche", "light.toggle") oder ("climate.x", "climate.set_temperature", "\"temperature\":21.5")
  void action(const String &entityId, const String &service, const String &extraJson = "");
  String defaultService(const String &domain, const String &state);  // passende Aktion beim Antippen
  bool needsConfirm(const String &domain);         // Garagentor, Rollladen, Schloss
}
