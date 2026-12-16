#pragma once
// Einfacher HTTP-Zugriff auf die Display-Bridge (kein HTTPS auf dem ESP nötig).
#include <Arduino.h>

namespace bridge {
  void configChanged();                 // Haupt-Task: URL/Schlüssel übernehmen
  bool enabled();                       // Bridge eingetragen?
  String url();
  int get(const String &path, String &body, uint16_t timeoutMs = 8000);   // Worker-Task
  int post(const String &path, const String &json, String &body, uint16_t timeoutMs = 20000);
  String urlEncode(const String &s);
  void announce();                      // Worker-Task: nach dem Start bei der Bridge melden -> sie aktualisiert sich selbst
  String remoteVersion();               // zuletzt gemeldete Version der Bridge ("" = unbekannt)
}
