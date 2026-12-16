#include "checks.h"
#include "settings.h"
#include "net.h"
#include "tls_lock.h"
#include "bridge_client.h"
#include <ArduinoJson.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <map>
#include <memory>
#include <time.h>

namespace {

SemaphoreHandle_t s_mux = nullptr;

// geteilt (s_mux)
std::vector<ServiceCfg> s_cfg;
uint16_t s_interval = 10;
uint32_t s_cfgRev = 0;
struct GuestRef { String ip; bool running; bool unknown; };
std::map<uint16_t, GuestRef> s_guests;
std::vector<CheckResult> s_results;
bool s_newResults = false;

// ---------------- einzelne Prüfungen ----------------

String connErr(int code) {
  switch (code) {
    case HTTPC_ERROR_CONNECTION_REFUSED: return "keine Verbindung";
    case HTTPC_ERROR_READ_TIMEOUT: return "Timeout";
    case HTTPC_ERROR_CONNECTION_LOST: return "Verbindung abgebrochen";
    default: return String("Fehler ") + code;
  }
}

bool checkTcp(const String &host, uint16_t port, uint16_t &ms, String &err) {
  WiFiClient c;
  uint32_t t = millis();
  if (!c.connect(host.c_str(), port, 3000)) { err = "Port geschlossen / Timeout"; return false; }
  ms = millis() - t;
  c.stop();
  return true;
}

bool checkHttp(bool https, const String &host, uint16_t port, const String &path, uint16_t &ms, String &err) {
  std::unique_ptr<tls_lock::Guard> guard;
  std::unique_ptr<WiFiClient> cli;
  if (https) {
    guard.reset(new tls_lock::Guard());
    WiFiClientSecure *s = new WiFiClientSecure();
    s->setInsecure();
    s->setHandshakeTimeout(8);
    cli.reset(s);
  } else {
    cli.reset(new WiFiClient());
  }
  HTTPClient http;
  String url = String(https ? "https://" : "http://") + host + ":" + port + path;
  if (!http.begin(*cli, url)) { err = "ungültige Adresse"; return false; }
  http.setConnectTimeout(3000);
  http.setTimeout(5000);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  http.setUserAgent("Homelab-Display");
  uint32_t t = millis();
  int code = http.GET();
  ms = millis() - t;
  http.end();
  cli->stop();
  if (code <= 0) { err = connErr(code); return false; }
  // Jede HTTP-Antwort unter 500 heißt: der Dienst antwortet (auch 401/403/404)
  if (code >= 500) { err = String("HTTP ") + code; return false; }
  return true;
}

} // namespace
bool checks::dnsQuery(const String &host, uint16_t port, const String &query, uint16_t &ms, String &err) {
  IPAddress server;
  if (!server.fromString(host) && !WiFi.hostByName(host.c_str(), server)) { err = "Server unbekannt"; return false; }

  uint8_t pkt[300];
  uint16_t id = esp_random() & 0xffff;
  size_t n = 0;
  pkt[n++] = id >> 8; pkt[n++] = id & 0xff;
  pkt[n++] = 0x01; pkt[n++] = 0x00;           // Standardabfrage, Rekursion gewünscht
  pkt[n++] = 0; pkt[n++] = 1;                 // 1 Frage
  for (int i = 0; i < 6; i++) pkt[n++] = 0;
  int start = 0;
  String q = query;
  while (start <= (int)q.length() && n < sizeof(pkt) - 8) {
    int dot = q.indexOf('.', start);
    if (dot < 0) dot = q.length();
    int len = dot - start;
    if (len > 63) len = 63;
    pkt[n++] = len;
    for (int i = 0; i < len; i++) pkt[n++] = q[start + i];
    start = dot + 1;
  }
  pkt[n++] = 0;
  pkt[n++] = 0; pkt[n++] = 1;                 // Typ A
  pkt[n++] = 0; pkt[n++] = 1;                 // Klasse IN

  WiFiUDP udp;
  if (!udp.begin(40000 + (esp_random() % 20000))) { err = "UDP nicht verfügbar"; return false; }
  bool ok = false;
  for (int attempt = 0; attempt < 2 && !ok; attempt++) {
    uint32_t t = millis();
    udp.beginPacket(server, port);
    udp.write(pkt, n);
    udp.endPacket();
    while (millis() - t < 2000) {
      int len = udp.parsePacket();
      if (len >= 12) {
        uint8_t r[64];
        int got = udp.read(r, sizeof(r));
        if (got < 12 || r[0] != (id >> 8) || r[1] != (id & 0xff)) continue;
        uint8_t rcode = r[3] & 0x0f;
        uint16_t answers = (r[6] << 8) | r[7];
        ms = millis() - t;
        if (rcode == 0 && answers > 0) ok = true;
        else err = rcode == 2 ? "SERVFAIL" : rcode == 3 ? "Name unbekannt" : rcode == 5 ? "abgelehnt" :
                   rcode == 0 ? "leere Antwort" : String("Fehlercode ") + rcode;
        break;
      }
      delay(10);
    }
    if (!ok && !err.length()) err = "keine Antwort";
  }
  udp.stop();
  return ok;
}
namespace {
bool checkDns(const String &host, uint16_t port, const String &query, uint16_t &ms, String &err) {
  return checks::dnsQuery(host, port, query, ms, err);
}

void writeVarInt(std::vector<uint8_t> &b, int32_t v) {
  uint32_t u = (uint32_t)v;
  do {
    uint8_t x = u & 0x7f;
    u >>= 7;
    if (u) x |= 0x80;
    b.push_back(x);
  } while (u);
}

bool readVarInt(WiFiClient &c, int32_t &out, uint32_t deadline) {
  out = 0;
  for (int i = 0; i < 5; i++) {
    while (!c.available()) { if ((int32_t)(millis() - deadline) > 0 || !c.connected()) return false; delay(2); }
    int b = c.read();
    out |= (b & 0x7f) << (7 * i);
    if (!(b & 0x80)) return true;
  }
  return false;
}

bool checkMinecraft(const String &host, uint16_t port, uint16_t &ms, String &err, String &extra) {
  WiFiClient c;
  uint32_t t = millis();
  if (!c.connect(host.c_str(), port, 3000)) { err = "Server nicht erreichbar"; return false; }
  // Handshake (next state = 1: Status) + Status-Anfrage
  std::vector<uint8_t> body, pkt;
  writeVarInt(body, 0x00);
  writeVarInt(body, 767);                       // Protokoll 1.21.1 (Server antwortet unabhängig davon)
  writeVarInt(body, host.length());
  for (size_t i = 0; i < host.length(); i++) body.push_back(host[i]);
  body.push_back(port >> 8); body.push_back(port & 0xff);
  writeVarInt(body, 1);
  writeVarInt(pkt, body.size());
  pkt.insert(pkt.end(), body.begin(), body.end());
  pkt.push_back(0x01); pkt.push_back(0x00);     // Status Request
  c.write(pkt.data(), pkt.size());

  uint32_t deadline = millis() + 5000;
  int32_t len, id, slen;
  if (!readVarInt(c, len, deadline) || !readVarInt(c, id, deadline) || !readVarInt(c, slen, deadline) || id != 0) {
    c.stop(); err = "keine Status-Antwort"; return false;
  }
  ms = millis() - t;
  // Antwort kann bei Modpacks sehr groß sein -> nur nach "players" suchen, Rest verwerfen
  static const char pat[] = "\"players\"";
  size_t match = 0;
  String cap;
  bool capturing = false;
  int32_t remaining = slen;
  while (remaining > 0 && (int32_t)(millis() - deadline) < 0) {
    if (!c.available()) { if (!c.connected()) break; delay(2); continue; }
    char ch = (char)c.read();
    remaining--;
    if (capturing) {
      cap += ch;
      if (cap.length() > 160 || ch == '}') break;
      continue;
    }
    if (ch == pat[match]) { match++; if (match == sizeof(pat) - 1) { capturing = true; cap = pat; } }
    else match = (ch == pat[0]) ? 1 : 0;
  }
  c.stop();
  extra = checks::parsePlayers(cap.c_str());
  return true;
}

// Prüfung über die Display-Bridge (für HTTPS und Minecraft: braucht dort keinen ESP-RAM)
bool checkViaBridge(const ServiceCfg &c, const String &host, uint16_t &ms, String &err, String &extra) {
  String path = "/api/v1/check?type=" + c.type + "&host=" + bridge::urlEncode(host) + "&port=" + String(c.port) +
                "&path=" + bridge::urlEncode(c.path) + "&query=" + bridge::urlEncode(c.query);
  String body;
  int code = bridge::get(path, body, 12000);
  if (code != 200) { err = code == 401 ? "falscher Bridge-Schlüssel" : "Bridge nicht erreichbar"; return false; }
  JsonDocument d;
  if (deserializeJson(d, body)) { err = "Bridge-Antwort unlesbar"; return false; }
  ms = d["ms"] | 0;
  err = (const char *)(d["error"] | "");
  extra = (const char *)(d["extra"] | "");
  return d["ok"] | false;
}

// ---------------- Task ----------------

void runOnce() {
  std::vector<ServiceCfg> cfg;
  std::map<uint16_t, GuestRef> guests;
  uint32_t rev;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  cfg = s_cfg; guests = s_guests; rev = s_cfgRev;
  std::vector<CheckResult> res = s_results;
  xSemaphoreGive(s_mux);
  if (res.size() != cfg.size()) res.assign(cfg.size(), CheckResult());

  for (size_t i = 0; i < cfg.size(); i++) {
    const ServiceCfg &c = cfg[i];
    CheckResult &r = res[i];
    if (!c.enabled) { r = CheckResult(); r.skipped = true; r.skipReason = "deaktiviert"; continue; }

    String host = c.host;
    if (c.vmid) {
      auto g = guests.find(c.vmid);
      if (g != guests.end()) {
        if (g->second.unknown) { r.skipped = true; r.skipReason = "Status unbekannt"; r.done = true; continue; }
        if (!g->second.running) { r.skipped = true; r.skipReason = "Gast aus"; r.done = true; r.fails = 0; continue; }
        if (!host.length()) host = g->second.ip;
      }
    }
    if (!host.length()) { r.skipped = true; r.skipReason = "keine IP bekannt"; r.done = true; continue; }
    r.skipped = false;
    r.target = host + ":" + c.port;

    uint16_t ms = 0;
    String err, extra;
    bool ok = false;
    bool viaBridge = bridge::enabled() && (c.type == "https" || c.type == "minecraft");
    if (viaBridge) ok = checkViaBridge(c, host, ms, err, extra);
    else if (c.type == "http") ok = checkHttp(false, host, c.port, c.path, ms, err);
    else if (c.type == "https") ok = checkHttp(true, host, c.port, c.path, ms, err);
    else if (c.type == "dns") ok = checkDns(host, c.port, c.query, ms, err);
    else if (c.type == "minecraft") ok = checkMinecraft(host, c.port, ms, err, extra);
    else ok = checkTcp(host, c.port, ms, err);

    r.done = true;
    r.ok = ok;
    r.ms = ok ? ms : 0;
    r.error = ok ? "" : err;
    r.extra = extra;
    if (ok) { r.fails = 0; r.failSince = 0; }
    else { if (r.fails < 250) r.fails++; if (!r.failSince) r.failSince = time(nullptr); }
    delay(20);
  }

  xSemaphoreTake(s_mux, portMAX_DELAY);
  if (rev == s_cfgRev) {        // Konfiguration während der Prüfung nicht geändert
    s_results = res;
    s_newResults = true;
  }
  xSemaphoreGive(s_mux);
}



} // namespace

namespace checks {

String parsePlayers(const char *json) {
  if (!json) return "";
  const char *p = strstr(json, "\"players\"");
  if (!p) return "";
  const char *on = strstr(p, "\"online\"");
  const char *mx = strstr(p, "\"max\"");
  if (!on || !mx) return "";
  on = strchr(on, ':'); mx = strchr(mx, ':');
  if (!on || !mx) return "";
  return String(atoi(on + 1)) + "/" + String(atoi(mx + 1)) + " Spieler";
}

void begin() {
  s_mux = xSemaphoreCreateMutex();
  configChanged();
}

void configChanged() {
  if (!s_mux) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_cfg = g_settings.services;
  s_interval = g_settings.pollIntervalS;
  s_cfgRev++;
  s_results.assign(s_cfg.size(), CheckResult());
  s_newResults = true;
  xSemaphoreGive(s_mux);
}

void publishGuests(const std::vector<GuestInfo> &g) {
  if (!s_mux) return;
  std::map<uint16_t, GuestRef> m;
  for (auto &x : g) m[x.vmid] = GuestRef{x.ip, x.running, x.baseHealth == Health::Unknown && x.baseProblem.length() > 0};
  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_guests = std::move(m);
  xSemaphoreGive(s_mux);
}

void runNow() { if (s_mux) runOnce(); }

bool take(std::vector<CheckResult> &out) {
  if (!s_mux) return false;
  bool got = false;
  if (xSemaphoreTake(s_mux, 0) == pdTRUE) {
    if (s_newResults) { out = s_results; s_newResults = false; got = true; }
    xSemaphoreGive(s_mux);
  }
  return got;
}

} // namespace checks
