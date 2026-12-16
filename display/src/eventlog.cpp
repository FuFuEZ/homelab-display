#include "eventlog.h"
#include "config.h"
#include "settings.h"
#include <SD.h>
#include <time.h>

static std::vector<LogEvent> s_events;  // neueste zuerst
static uint32_t s_rev = 0;
static const size_t MAX_EVENTS = 40;

static const char *sevName(Health h) {
  switch (h) {
    case Health::Ok: return "ok";
    case Health::Warn: return "warnung";
    case Health::Error: return "fehler";
    default: return "info";
  }
}

namespace eventlog {

void add(Health severity, const String &text) {
  time_t now = time(nullptr);
  LogEvent e{ (uint32_t)(now > 1700000000 ? now : 0), (uint32_t)(millis() / 1000), severity, text };
  s_events.insert(s_events.begin(), e);
  if (s_events.size() > MAX_EVENTS) s_events.pop_back();
  s_rev++;
  Serial.printf("[log] %s: %s\n", sevName(severity), text.c_str());

  if (settings::sdMounted()) {
    File f = SD.open(SD_EVENTS, FILE_APPEND);
    if (f) {
      char ts[24] = "unbekannt";
      if (e.epoch) {
        struct tm t; localtime_r(&now, &t);
        strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &t);
      }
      String safe = text; safe.replace(";", ",");
      f.printf("%s;%s;%s\n", ts, sevName(severity), safe.c_str());
      f.close();
    }
  }
}

const std::vector<LogEvent> &recent() { return s_events; }

uint16_t countToday() {
  time_t now = time(nullptr);
  if (now < 1700000000) return s_events.size();
  struct tm t; localtime_r(&now, &t);
  t.tm_hour = 0; t.tm_min = 0; t.tm_sec = 0;
  time_t midnight = mktime(&t);
  uint16_t n = 0;
  for (auto &e : s_events)
    if (e.severity != Health::Unknown && e.severity != Health::Ok && (e.epoch == 0 || (time_t)e.epoch >= midnight)) n++;
  return n;
}

uint32_t revision() { return s_rev; }

} // namespace eventlog
