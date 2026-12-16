#include "bambu.h"
#include "bridge_client.h"
#include "settings.h"
#include "app_state.h"
#include "eventlog.h"
#include <ArduinoJson.h>
#include <time.h>

static SemaphoreHandle_t s_mux = nullptr;
static BambuInfo s_pending;
static bool s_has = false;
static uint32_t s_next = 0;
static String s_host, s_serial, s_code;
static bool s_active = false;   // läuft gerade ein Druck? -> öfter abfragen

namespace bambu {

void begin() { s_mux = xSemaphoreCreateMutex(); configChanged(); }

void configChanged() {
  if (!s_mux) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_host = g_settings.bambuHost;
  s_serial = g_settings.bambuSerial;
  s_code = g_settings.bambuCode;
  s_next = 0;
  xSemaphoreGive(s_mux);
  bool cfg = g_settings.bambuHost.length() && g_settings.bambuSerial.length() && g_settings.bambuCode.length();
  if (cfg != g_state.bambu.configured) {
    g_state.bambu = BambuInfo();
    g_state.bambu.configured = cfg;
    g_state.revision++;
  }
}

void runNow() {
  if (!s_mux) return;
  if (s_next && (int32_t)(millis() - s_next) < 0) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  String host = s_host, serial = s_serial, code = s_code;
  xSemaphoreGive(s_mux);
  if (!host.length() || !serial.length() || !code.length()) return;

  BambuInfo b;
  b.configured = true;
  if (!bridge::enabled()) {
    b.error = "Display-Bridge nötig";
  } else {
    JsonDocument rq;
    rq["host"] = host; rq["serial"] = serial; rq["code"] = code;
    String req, body;
    serializeJson(rq, req);
    int rc = bridge::post("/api/v1/bambu", req, body, 8000);
    JsonDocument d;
    if (rc != 200 || deserializeJson(d, body)) {
      b.error = "Bridge nicht erreichbar";
    } else {
      b.ok = d["ok"] | false;
      b.error = (const char *)(d["error"] | "");
      b.state = (const char *)(d["state"] | "");
      b.stateText = (const char *)(d["stateText"] | "");
      b.progress = d["progress"] | 0;
      b.remainingMin = d["remainingMin"] | 0;
      b.file = (const char *)(d["file"] | "");
      b.layer = d["layer"] | 0;
      b.layers = d["layers"] | 0;
      b.nozzle = d["nozzle"] | 0.0f;
      b.nozzleTarget = d["nozzleTarget"] | 0.0f;
      b.bed = d["bed"] | 0.0f;
      b.bedTarget = d["bedTarget"] | 0.0f;
      b.speed = d["speed"] | 2;
      b.printError = d["printError"] | 0;
      b.hms = d["hms"] | 0;
      if (b.ok) b.fetchedEpoch = time(nullptr);
    }
  }
  s_active = b.state == "RUNNING" || b.state == "PREPARE" || b.state == "PAUSE";
  // beim ersten Mal kurz danach nochmal (Bridge verbindet sich gerade), sonst: druckt 10 s, ruhig 30 s
  s_next = millis() + (!b.ok && b.error == "verbinde ..." ? 3000UL : s_active ? 10000UL : 30000UL);
  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_pending = b;
  s_has = true;
  xSemaphoreGive(s_mux);
}

bool loop() {
  if (!s_mux) return false;
  bool got = false;
  if (xSemaphoreTake(s_mux, 0) == pdTRUE) {
    if (s_has) {
      BambuInfo &o = g_state.bambu;
      BambuInfo &n = s_pending;
      // Ereignisse beim Wechsel des Druckzustands
      if (o.ok && n.ok && o.state != n.state) {
        String name = g_settings.bambuName + ": ";
        String f = n.file.length() ? " (" + n.file + ")" : String("");
        if (n.state == "RUNNING" && o.state != "PAUSE") eventlog::add(Health::Ok, name + "Druck gestartet" + f);
        else if (n.state == "FINISH") eventlog::add(Health::Ok, name + "Druck fertig" + f);
        else if (n.state == "FAILED") eventlog::add(Health::Error, name + "Druck abgebrochen" + f);
        else if (n.state == "PAUSE") eventlog::add(Health::Warn, name + "Druck pausiert" + f);
      }
      // kurze Aussetzer überbrücken: letzte gute Daten bis 2 min behalten
      if (n.ok || !o.ok || time(nullptr) - o.fetchedEpoch > 120) o = n;
      s_has = false;
      got = true;
    }
    xSemaphoreGive(s_mux);
  }
  return got;
}

} // namespace bambu
