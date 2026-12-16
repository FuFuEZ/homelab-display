#pragma once
#include <Arduino.h>
#include <functional>

namespace net {
  // Verbindet mit dem gespeicherten WLAN. Ist keins gespeichert (oder nicht erreichbar),
  // startet ein Einrichtungs-Hotspot; onPortal wird vorher aufgerufen (Hinweis aufs Display).
  void begin(std::function<void()> onPortal);
  void loop();
  bool connected();
  bool timeValid();
  String ip();
  int rssi();
  void resetWifi();   // gespeichertes WLAN löschen (danach Neustart -> Einrichtung)
}
