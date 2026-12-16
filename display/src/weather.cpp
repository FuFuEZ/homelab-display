#include "weather.h"
#include "bridge_client.h"
#include "settings.h"
#include "app_state.h"
#include <ArduinoJson.h>
#include <time.h>

static SemaphoreHandle_t s_mux = nullptr;
static WeatherInfo s_pending;
static bool s_has = false;
static uint32_t s_next = 0;
static float s_lat = 0, s_lon = 0;

namespace weather {

void begin() { s_mux = xSemaphoreCreateMutex(); configChanged(); }

void configChanged() {
  if (!s_mux) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_lat = g_settings.weatherLat;
  s_lon = g_settings.weatherLon;
  s_next = 0;                       // sofort neu abrufen
  xSemaphoreGive(s_mux);
}

void runNow() {
  if (!s_mux || !bridge::enabled()) return;
  if (s_next && (int32_t)(millis() - s_next) < 0) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  float lat = s_lat, lon = s_lon;
  xSemaphoreGive(s_mux);

  WeatherInfo w;
  String body;
  int code = bridge::get("/api/v1/weather?lat=" + String(lat, 4) + "&lon=" + String(lon, 4), body, 15000);
  JsonDocument d;
  if (code != 200 || deserializeJson(d, body)) {
    w.error = "Bridge nicht erreichbar";
  } else if (!(d["ok"] | false)) {
    w.error = (const char *)(d["error"] | "Wetter nicht abrufbar");
  } else {
    w.ok = true;
    w.temp = d["temp"] | 0.0f;
    w.code = d["code"] | 0;
    w.isDay = d["day"] | true;
    w.text = (const char *)(d["text"] | "");
    for (JsonObjectConst x : d["days"].as<JsonArrayConst>()) {
      WeatherDay wd;
      wd.day = (const char *)(x["d"] | "");
      wd.code = x["code"] | 0;
      wd.tmax = x["max"] | 0;
      wd.tmin = x["min"] | 0;
      wd.rain = x["rain"] | 0;
      w.days.push_back(wd);
    }
    w.fetchedEpoch = time(nullptr);
  }
  s_next = millis() + (w.ok ? 600000UL : 60000UL);   // ok: 10 min, Fehler: 1 min
  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_pending = w;
  s_has = true;
  xSemaphoreGive(s_mux);
}

bool loop() {
  if (!s_mux) return false;
  bool got = false;
  if (xSemaphoreTake(s_mux, 0) == pdTRUE) {
    if (s_has) {
      // bei einem einzelnen Fehler die letzten guten Daten behalten (bis 1 h alt)
      if (s_pending.ok || !g_state.weather.ok || time(nullptr) - g_state.weather.fetchedEpoch > 3600)
        g_state.weather = s_pending;
      s_has = false;
      got = true;
    }
    xSemaphoreGive(s_mux);
  }
  return got;
}

} // namespace weather
