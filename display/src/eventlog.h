#pragma once
#include <Arduino.h>
#include <vector>
#include "app_state.h"

// Ereignis-Log: letzte Einträge im RAM (für die Anzeige), alles zusätzlich als CSV auf der SD-Karte.
struct LogEvent {
  uint32_t epoch;     // 0 = Uhrzeit noch nicht bekannt
  uint32_t uptimeS;
  Health severity;    // Ok = "wieder da", Warn/Error = Problem
  String text;
};

namespace eventlog {
  void add(Health severity, const String &text);
  const std::vector<LogEvent> &recent();  // neueste zuerst
  uint16_t countToday();
  uint32_t revision();
}
