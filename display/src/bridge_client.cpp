#include "bridge_client.h"
#include "settings.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "bridge_files.h"
#include "eventlog.h"
#include "net.h"

static SemaphoreHandle_t s_mux = nullptr;
static String s_url, s_key;
static bool s_announced = false;
static uint32_t s_lastAnnounce = 0;
static String s_remoteVer;

namespace bridge {

void configChanged() {
  if (!s_mux) s_mux = xSemaphoreCreateMutex();
  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_url = g_settings.bridgeUrl;
  s_key = g_settings.bridgeKey;
  s_announced = false;          // neue Bridge/neuer Schlüssel -> erneut melden
  s_lastAnnounce = 0;
  xSemaphoreGive(s_mux);
}

bool enabled() { return g_settings.bridgeUrl.length() > 0; }

String url() {
  if (!s_mux) return "";
  xSemaphoreTake(s_mux, portMAX_DELAY);
  String u = s_url;
  xSemaphoreGive(s_mux);
  return u;
}

int get(const String &path, String &body, uint16_t timeoutMs) {
  body = "";
  if (!s_mux) return -1;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  String u = s_url, k = s_key;
  xSemaphoreGive(s_mux);
  if (!u.length()) return -1;
  WiFiClient c;
  HTTPClient http;
  if (!http.begin(c, u + path)) return -1;
  http.setReuse(false);
  http.setConnectTimeout(3000);
  http.setTimeout(timeoutMs);
  http.addHeader("X-Bridge-Key", k);
  int code = http.GET();
  if (code == 200) body = http.getString();
  http.end();
  return code;
}

int post(const String &path, const String &json, String &body, uint16_t timeoutMs) {
  body = "";
  if (!s_mux) return -1;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  String u = s_url, k = s_key;
  xSemaphoreGive(s_mux);
  if (!u.length()) return -1;
  WiFiClient c;
  HTTPClient http;
  if (!http.begin(c, u + path)) return -1;
  http.setReuse(false);
  http.setConnectTimeout(3000);
  http.setTimeout(timeoutMs);
  http.addHeader("X-Bridge-Key", k);
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(json);
  if (code == 200) body = http.getString();
  http.end();
  return code;
}

String urlEncode(const String &s) {
  String o;
  const char *hex = "0123456789ABCDEF";
  for (size_t i = 0; i < s.length(); i++) {
    char ch = s[i];
    if (isalnum((unsigned char)ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~' || ch == '/') o += ch;
    else { o += '%'; o += hex[(ch >> 4) & 15]; o += hex[ch & 15]; }
  }
  return o;
}

void announce() {
  if (!s_mux || !enabled() || s_announced) return;
  if (s_lastAnnounce && millis() - s_lastAnnounce < 60000) return;
  s_lastAnnounce = millis();
  JsonDocument rq;
  rq["display"] = "http://" + net::ip();
  rq["version"] = BRIDGE_VERSION;
  String req, body;
  serializeJson(rq, req);
  int code = post("/api/v1/selfupdate", req, body, 30000);
  if (code == 404) {            // alte Bridge ohne Selbst-Aktualisierung: einmal von Hand neu installieren
    s_announced = true;
    s_remoteVer = "alt";
    eventlog::add(Health::Warn, "Display-Bridge ist veraltet – Installationsbefehl einmal neu ausführen");
    return;
  }
  JsonDocument d;
  if (code != 200 || deserializeJson(d, body)) return;   // nächster Versuch in 1 min
  if (!(d["ok"] | false)) {
    eventlog::add(Health::Warn, String("Bridge-Aktualisierung: ") + (const char *)(d["error"] | "Fehler"));
    s_announced = true;
    return;
  }
  s_remoteVer = (const char *)(d["version"] | "");
  if (d["updated"] | false) eventlog::add(Health::Ok, "Display-Bridge aktualisiert auf " + s_remoteVer);
  s_announced = true;
}

String remoteVersion() { return s_remoteVer; }

} // namespace bridge
