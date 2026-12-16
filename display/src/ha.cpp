#include "ha.h"
#include "settings.h"
#include "app_state.h"
#include "eventlog.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

namespace {

SemaphoreHandle_t s_mux = nullptr;
String s_url, s_token;
std::vector<HaEntityCfg> s_ents;
struct Act { String id, service, extra; };
std::vector<Act> s_queue;
HaInfo s_pending;
bool s_has = false;
uint32_t s_lastPoll = 0;

class HaClient {
 public:
  HaClient(const String &url, const String &token) : base_(url), auth_("Bearer " + token) {}
  ~HaClient() { http_.end(); c_.stop(); }
  int get(const String &path, String &body) {
    body = "";
    if (!http_.begin(c_, base_ + path)) return -1;
    http_.setReuse(true);
    http_.setConnectTimeout(3000);
    http_.setTimeout(5000);
    http_.addHeader("Authorization", auth_);
    int code = http_.GET();
    if (code == 200) body = http_.getString();
    http_.end();
    return code;
  }
  int post(const String &path, const String &json) {
    if (!http_.begin(c_, base_ + path)) return -1;
    http_.setReuse(true);
    http_.setConnectTimeout(3000);
    http_.setTimeout(8000);
    http_.addHeader("Authorization", auth_);
    http_.addHeader("Content-Type", "application/json");
    int code = http_.POST(json);
    http_.end();
    return code;
  }
 private:
  WiFiClient c_;
  HTTPClient http_;
  String base_, auth_;
};

String errText(int code) {
  if (code == 401) return "Token ungültig (401)";
  if (code == 404) return "Gerät nicht gefunden (404)";
  if (code < 0) return "Home Assistant nicht erreichbar";
  return String("HTTP-Fehler ") + code;
}

} // namespace

namespace ha {

void begin() { s_mux = xSemaphoreCreateMutex(); configChanged(); }

void configChanged() {
  if (!s_mux) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_url = g_settings.haUrl;
  s_token = g_settings.haToken;
  s_ents = g_settings.haEntities;
  s_lastPoll = 0;
  xSemaphoreGive(s_mux);
  // Anzeige sofort an die neue Auswahl anpassen
  HaInfo &h = g_state.ha;
  h.configured = g_settings.haToken.length() && !g_settings.haEntities.empty();
  std::vector<HaEntity> old = h.entities;
  h.entities.clear();
  for (auto &c : g_settings.haEntities) {
    HaEntity e;
    e.id = c.id;
    e.name = c.name.length() ? c.name : c.id;
    e.domain = c.id.substring(0, c.id.indexOf('.'));
    e.state = "unknown";
    e.icon = c.icon;
    for (auto &o : old) if (o.id == c.id) { e.state = o.state; if (!c.name.length()) e.name = o.name; }
    h.entities.push_back(e);
  }
  g_state.revision++;
}

String defaultService(const String &domain, const String &state) {
  if (domain == "light" || domain == "switch" || domain == "input_boolean" || domain == "fan" ||
      domain == "automation" || domain == "siren" || domain == "humidifier")
    return domain + ".toggle";
  if (domain == "scene" || domain == "script") return domain + ".turn_on";
  if (domain == "button" || domain == "input_button") return domain + ".press";
  if (domain == "cover") return (state == "open" || state == "opening") ? "cover.close_cover" : "cover.open_cover";
  if (domain == "lock") return state == "locked" ? "lock.unlock" : "lock.lock";
  return "homeassistant.toggle";
}

bool needsConfirm(const String &domain) { return domain == "cover" || domain == "lock"; }

void action(const String &entityId, const String &service, const String &extraJson) {
  if (!s_mux) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  // gleiche Aktion für dasselbe Gerät ersetzen (z. B. mehrfaches Drücken von +)
  for (auto it = s_queue.begin(); it != s_queue.end();)
    if (it->id == entityId && it->service == service) it = s_queue.erase(it); else ++it;
  s_queue.push_back({entityId, service, extraJson});
  xSemaphoreGive(s_mux);
  for (auto &e : g_state.ha.entities)
    if (e.id == entityId) {
      e.pending = true;
      // sofort umschalten, damit es sich direkt anfühlt (Bestätigung kommt mit dem nächsten Abruf)
      if (service.endsWith(".toggle")) e.state = e.state == "on" ? "off" : "on";
    }
  g_state.revision++;
}

void runNow() {
  if (!s_mux) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  String url = s_url, token = s_token;
  std::vector<HaEntityCfg> ents = s_ents;
  std::vector<Act> queue = s_queue;
  s_queue.clear();
  bool due = !s_lastPoll || millis() - s_lastPoll > 9000 || !queue.empty();
  xSemaphoreGive(s_mux);
  if (!url.length() || !token.length() || ents.empty() || !due) return;

  HaClient cl(url, token);
  HaInfo h;
  h.configured = true;
  for (auto &a : queue) {
    int dot = a.service.indexOf('.');
    String path = "/api/services/" + a.service.substring(0, dot) + "/" + a.service.substring(dot + 1);
    String body = "{\"entity_id\":\"" + a.id + "\"" + (a.extra.length() ? "," + a.extra : String("")) + "}";
    int code = cl.post(path, body);
    if (code != 200) {
      h.error = "Aktion fehlgeschlagen: " + errText(code);
      eventlog::add(Health::Warn, "Home Assistant: " + a.id + " – " + errText(code));
    }
  }
  if (!queue.empty()) delay(600);   // HA kurz Zeit geben, den neuen Zustand zu melden

  JsonDocument filter;
  filter["state"] = true;
  filter["attributes"]["friendly_name"] = true;
  for (const char *k : {"current_temperature", "temperature", "hvac_action", "min_temp", "max_temp", "target_temp_step"})
    filter["attributes"][k] = true;
  filter["attributes"]["hvac_modes"] = true;
  bool anyOk = false;
  String lastErr;
  for (auto &c : ents) {
    HaEntity e;
    e.id = c.id;
    e.domain = c.id.substring(0, c.id.indexOf('.'));
    e.name = c.name.length() ? c.name : c.id;
    e.icon = c.icon;
    String body;
    int code = cl.get("/api/states/" + c.id, body);
    JsonDocument d;
    if (code == 200 && !deserializeJson(d, body, DeserializationOption::Filter(filter))) {
      anyOk = true;
      e.state = (const char *)(d["state"] | "unknown");
      if (!c.name.length()) e.name = (const char *)(d["attributes"]["friendly_name"] | c.id.c_str());
      e.name.trim();
      if (e.domain == "climate") {
        JsonObjectConst at = d["attributes"];
        if (!at["current_temperature"].isNull()) e.curTemp = at["current_temperature"].as<float>();
        if (!at["temperature"].isNull()) e.target = at["temperature"].as<float>();
        e.tmin = at["min_temp"] | 5.0f;
        e.tmax = at["max_temp"] | 30.0f;
        e.step = at["target_temp_step"] | 0.5f;
        e.hvacAction = (const char *)(at["hvac_action"] | "");
        for (JsonVariantConst m : at["hvac_modes"].as<JsonArrayConst>()) {
          if (e.modes.length()) e.modes += ",";
          e.modes += (const char *)(m | "");
        }
      }
    } else {
      e.state = "unavailable";
      lastErr = errText(code);
      if (code == 401 || code < 0) {   // alle weiteren würden genauso scheitern
        h.entities.push_back(e);
        for (size_t i = h.entities.size(); i < ents.size(); i++) {
          HaEntity x; x.id = ents[i].id; x.domain = x.id.substring(0, x.id.indexOf('.'));
          x.name = ents[i].name.length() ? ents[i].name : x.id; x.state = "unavailable"; x.icon = ents[i].icon;
          h.entities.push_back(x);
        }
        break;
      }
    }
    h.entities.push_back(e);
  }
  h.ok = anyOk;
  if (!anyOk && !h.error.length()) h.error = lastErr;

  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_lastPoll = millis();
  s_pending = h;
  s_has = true;
  xSemaphoreGive(s_mux);
}

bool loop() {
  if (!s_mux) return false;
  bool got = false;
  if (xSemaphoreTake(s_mux, 0) == pdTRUE) {
    if (s_has) {
      // Namen aus HA übernehmen, aber Reihenfolge/Auswahl aus der aktuellen Konfiguration
      if (s_pending.entities.size() == g_settings.haEntities.size()) {
        // Geräte mit noch nicht gesendeter Aktion behalten ihren vorläufigen Zustand
        for (auto &n : s_pending.entities)
          for (auto &q : s_queue)
            if (q.id == n.id)
              for (auto &o : g_state.ha.entities)
                if (o.id == n.id) { n.state = o.state; n.target = o.target; n.pending = true; }
        g_state.ha = s_pending;
      }
      s_has = false;
      got = true;
    }
    xSemaphoreGive(s_mux);
  }
  return got;
}

} // namespace ha
