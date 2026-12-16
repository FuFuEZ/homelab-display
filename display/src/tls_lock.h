#pragma once
// Nur eine HTTPS-Verbindung gleichzeitig (jede braucht ca. 40 KB RAM, das Board hat kein PSRAM).
#include <Arduino.h>

namespace tls_lock {
  void init();      // einmal in setup() vor dem Start der Tasks
  void take();
  void give();
  struct Guard { Guard() { take(); } ~Guard() { give(); } };
}
