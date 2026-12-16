#include "calendar.h"
#include "bridge_client.h"
#include "settings.h"
#include "app_state.h"
#include <ArduinoJson.h>
#include <time.h>
#include <algorithm>

static SemaphoreHandle_t s_mux = nullptr;
static std::vector<String> s_urls;
static uint8_t s_days = 7;
static uint32_t s_next = 0;
static CalendarInfo s_pending;
static bool s_has = false;
static bool s_force = false;

namespace calendar {

void begin() { s_mux = xSemaphoreCreateMutex(); configChanged(); }

void configChanged() {
  if (!s_mux) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_urls = g_settings.calendarUrls;
  s_days = g_settings.calendarDays;
  s_next = 0;
  xSemaphoreGive(s_mux);
}

void refresh() {
  if (!s_mux) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_force = true;
  s_next = 0;
  xSemaphoreGive(s_mux);
}

void runNow() {
  if (!s_mux || !bridge::enabled()) return;
  if (s_next && (int32_t)(millis() - s_next) < 0) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  std::vector<String> urls = s_urls;
  uint8_t days = s_days;
  bool force = s_force;
  s_force = false;
  xSemaphoreGive(s_mux);

  CalendarInfo c;
  if (urls.empty()) {
    c.error = "kein Kalender eingetragen";
    s_next = millis() + 600000UL;
  } else {
    JsonDocument req;
    JsonArray a = req["urls"].to<JsonArray>();
    for (auto &u : urls) a.add(u);
    req["days"] = days;
    if (force) req["force"] = true;
    String json, body;
    serializeJson(req, json);
    int code = bridge::post("/api/v1/calendar", json, body);
    JsonDocument d;
    if (code != 200 || deserializeJson(d, body)) {
      c.error = "Bridge nicht erreichbar";
    } else {
      for (JsonObjectConst e : d["events"].as<JsonArrayConst>()) {
        CalEvent ev;
        ev.start = (uint32_t)(e["start"] | 0.0);
        ev.end = (uint32_t)(e["end"] | 0.0);
        ev.allDay = e["allDay"] | false;
        ev.title = (const char *)(e["title"] | "");
        c.events.push_back(ev);
      }
      JsonArrayConst errs = d["errors"];
      if (errs.size()) c.error = (const char *)(errs[0] | "");
      c.ok = d["ok"] | false;
      c.fetchedEpoch = time(nullptr);
    }
    s_next = millis() + (c.ok ? 900000UL : 120000UL);   // ok: 15 min, Fehler: 2 min
  }
  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_pending = c;
  s_has = true;
  xSemaphoreGive(s_mux);
}

bool loop() {
  if (!s_mux) return false;
  bool got = false;
  if (xSemaphoreTake(s_mux, 0) == pdTRUE) {
    if (s_has) {
      if (s_pending.ok || !g_state.calendar.ok || time(nullptr) - g_state.calendar.fetchedEpoch > 3600 ||
          g_settings.calendarUrls.empty())
        g_state.calendar = s_pending;
      s_has = false;
      got = true;
    }
    xSemaphoreGive(s_mux);
  }
  // vergangene Termine entfernen (auch ohne neuen Abruf)
  static uint32_t lastPrune = 0;
  if (millis() - lastPrune > 30000) {
    lastPrune = millis();
    time_t now = time(nullptr);
    auto &ev = g_state.calendar.events;
    size_t before = ev.size();
    ev.erase(std::remove_if(ev.begin(), ev.end(), [&](const CalEvent &e) { return (time_t)e.end <= now; }), ev.end());
    if (ev.size() != before) got = true;
  }
  return got;
}

} // namespace calendar
