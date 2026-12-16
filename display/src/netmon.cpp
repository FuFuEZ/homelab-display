#include "netmon.h"
#include "settings.h"
#include "eventlog.h"
#include "checks.h"
#include "net.h"
#include "config.h"
#include "app_state.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <SD.h>
#include <time.h>
#include <math.h>
#include "ping/ping_sock.h"
#include "lwip/ip_addr.h"

namespace {

// ---------------- Messung (Task) ----------------
struct Sample {
  uint32_t epoch = 0;
  std::vector<PingTarget> targets;   // [0] = Gateway
  bool gatewayOk = false;
  bool internetOk = false;
  float latency = 0, jitter = 0;
  uint16_t sent = 0, lost = 0;       // nur Internet-Ziele
  bool dnsOk = false;
  bool fritzOk = false;
  bool fritzSaysOnline = true;
  float down = 0, up = 0, syncDown = 0, syncUp = 0;
  uint32_t wanUptime = 0;
  String extIp;
};

SemaphoreHandle_t s_mux = nullptr;
Sample s_pending;
bool s_hasPending = false;
// Konfig-Kopie für den Task
std::vector<String> s_targets;
String s_fritz, s_dnsName;
uint16_t s_interval = 10;
bool s_enabled = true;

struct PingCtx {
  SemaphoreHandle_t done;
  uint16_t ok = 0, sent = 0;
  float sum = 0, jitterSum = 0, last = -1;
  uint16_t jitterN = 0;
};

void onPingOk(esp_ping_handle_t h, void *arg) {
  PingCtx *c = (PingCtx *)arg;
  uint32_t ms = 0;
  esp_ping_get_profile(h, ESP_PING_PROF_TIMEGAP, &ms, sizeof(ms));
  c->ok++;
  c->sum += ms;
  if (c->last >= 0) { c->jitterSum += fabsf(ms - c->last); c->jitterN++; }
  c->last = ms;
}
void onPingTimeout(esp_ping_handle_t, void *) {}
void onPingEnd(esp_ping_handle_t h, void *arg) {
  PingCtx *c = (PingCtx *)arg;
  uint32_t sent = 0;
  esp_ping_get_profile(h, ESP_PING_PROF_REQUEST, &sent, sizeof(sent));
  c->sent = sent;
  xSemaphoreGive(c->done);
}

// count Pings an ip; liefert Anzahl OK, Mittelwert, Jitter
bool ping(const IPAddress &ip, uint8_t count, PingCtx &ctx) {
  esp_ping_config_t cfg = ESP_PING_DEFAULT_CONFIG();
  ip_addr_t a;
  IP_ADDR4(&a, ip[0], ip[1], ip[2], ip[3]);
  cfg.target_addr = a;
  cfg.count = count;
  cfg.interval_ms = 250;
  cfg.timeout_ms = 1000;
  cfg.task_stack_size = 3072;
  esp_ping_callbacks_t cbs;
  cbs.cb_args = &ctx;
  cbs.on_ping_success = onPingOk;
  cbs.on_ping_timeout = onPingTimeout;
  cbs.on_ping_end = onPingEnd;
  ctx.done = xSemaphoreCreateBinary();
  esp_ping_handle_t h;
  if (esp_ping_new_session(&cfg, &cbs, &h) != ESP_OK) { vSemaphoreDelete(ctx.done); return false; }
  esp_ping_start(h);
  // Auf das Ende warten (kommt garantiert nach count × (Intervall + Timeout)).
  // Kein vorzeitiger Abbruch: sonst könnte der Ping-Task noch in ctx schreiben, wenn es schon weg ist.
  if (xSemaphoreTake(ctx.done, pdMS_TO_TICKS(count * 2000 + 10000)) != pdTRUE) {
    esp_ping_stop(h);
    xSemaphoreTake(ctx.done, portMAX_DELAY);
  }
  esp_ping_delete_session(h);
  vSemaphoreDelete(ctx.done);
  if (!ctx.sent) ctx.sent = count;
  return ctx.ok > 0;
}

bool soap(const String &host, const char *path, const char *service, const char *action, String &resp) {
  WiFiClient c;
  HTTPClient http;
  if (!http.begin(c, "http://" + host + ":49000" + path)) return false;
  http.setConnectTimeout(2000);
  http.setTimeout(3000);
  http.addHeader("Content-Type", "text/xml; charset=\"utf-8\"");
  http.addHeader("SoapAction", String(service) + "#" + action);
  String body = String("<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                       "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:") +
                action + " xmlns:u=\"" + service + "\"/></s:Body></s:Envelope>";
  int code = http.POST(body);
  if (code == 200) resp = http.getString();
  http.end();
  return code == 200;
}

const char *IGD_COMMON = "urn:schemas-upnp-org:service:WANCommonInterfaceConfig:1";
const char *IGD_IPCONN = "urn:schemas-upnp-org:service:WANIPConnection:1";

void measure(Sample &s) {
  std::vector<String> targets;
  String fritz, dnsName;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  targets = s_targets; fritz = s_fritz; dnsName = s_dnsName;
  xSemaphoreGive(s_mux);

  s.epoch = time(nullptr);

  // Gateway
  IPAddress gw = WiFi.gatewayIP();
  {
    PingCtx c;
    PingTarget t; t.host = gw.toString();
    t.ok = ping(gw, 2, c);
    t.ms = c.ok ? c.sum / c.ok : 0;
    s.gatewayOk = t.ok;
    s.targets.push_back(t);
  }

  // Internet-Ziele
  float sum = 0, jit = 0; uint16_t okCnt = 0, jitN = 0;
  for (auto &h : targets) {
    IPAddress ip;
    if (!ip.fromString(h)) continue;
    PingCtx c;
    PingTarget t; t.host = h;
    t.ok = ping(ip, 4, c);
    t.ms = c.ok ? c.sum / c.ok : 0;
    s.sent += c.sent;
    s.lost += c.sent - c.ok;
    sum += c.sum; okCnt += c.ok;
    jit += c.jitterSum; jitN += c.jitterN;
    if (t.ok) s.internetOk = true;
    s.targets.push_back(t);
  }
  s.latency = okCnt ? sum / okCnt : 0;
  s.jitter = jitN ? jit / jitN : 0;

  // DNS (direkt an den DNS-Server aus dem DHCP, ohne Cache)
  IPAddress dns = WiFi.dnsIP(0);
  if (dns == IPAddress(0, 0, 0, 0)) dns = gw;
  uint16_t ms; String err;
  s.dnsOk = checks::dnsQuery(dns.toString(), 53, dnsName, ms, err);

  // FritzBox per UPnP (Statusinformationen müssen in der FritzBox freigegeben sein)
  if (fritz.length()) {
    static uint32_t lastSlow = 0;
    static float syncDown = 0, syncUp = 0;
    static uint32_t uptime = 0, uptimeAt = 0;
    static String extIp;
    static bool online = true;
    String r;
    if (soap(fritz, "/igdupnp/control/WANCommonIFC1", IGD_COMMON, "GetAddonInfos", r)) {
      s.fritzOk = true;
      s.down = netmon::xmlValue(r, "NewByteReceiveRate").toFloat() * 8 / 1e6;
      s.up = netmon::xmlValue(r, "NewByteSendRate").toFloat() * 8 / 1e6;
      if (!lastSlow || millis() - lastSlow > 60000) {
        lastSlow = millis();
        if (soap(fritz, "/igdupnp/control/WANCommonIFC1", IGD_COMMON, "GetCommonLinkProperties", r)) {
          syncDown = netmon::xmlValue(r, "NewLayer1DownstreamMaxBitRate").toFloat() / 1e6;
          syncUp = netmon::xmlValue(r, "NewLayer1UpstreamMaxBitRate").toFloat() / 1e6;
        }
        if (soap(fritz, "/igdupnp/control/WANIPConn1", IGD_IPCONN, "GetExternalIPAddress", r))
          extIp = netmon::xmlValue(r, "NewExternalIPAddress");
        if (soap(fritz, "/igdupnp/control/WANIPConn1", IGD_IPCONN, "GetStatusInfo", r)) {
          online = netmon::xmlValue(r, "NewConnectionStatus") == "Connected";
          uptime = netmon::xmlValue(r, "NewUptime").toInt();
          uptimeAt = millis();
        }
      }
      s.syncDown = syncDown; s.syncUp = syncUp; s.extIp = extIp;
      s.fritzSaysOnline = online;
      s.wanUptime = uptime ? uptime + (millis() - uptimeAt) / 1000 : 0;
    } else {
      lastSlow = 0;
    }
  }
}



// ---------------- Auswertung (Haupt-Task) ----------------

// Verfügbarkeit: je Minute "bekannt" + "online", 7 Tage Ringpuffer, auf SD gesichert
const uint16_t AV_MIN = 7 * 24 * 60;
uint8_t s_known[AV_MIN / 8], s_online[AV_MIN / 8];
uint32_t s_avMinute = 0;        // Minute (Unixzeit/60) des Eintrags an s_avHead
uint16_t s_avHead = 0;
uint32_t s_avLastSave = 0;
const char *AV_FILE = "/homelab/netavail.bin";

inline bool avBitGet(const uint8_t *b, uint16_t i) { return b[i >> 3] & (1 << (i & 7)); }
inline void avBitSet(uint8_t *b, uint16_t i, bool v) { if (v) b[i >> 3] |= (1 << (i & 7)); else b[i >> 3] &= ~(1 << (i & 7)); }

void avRecord(uint32_t epoch, bool online) {
  uint32_t minute = epoch / 60;
  if (!s_avMinute) { s_avMinute = minute; s_avHead = 0; }
  if (minute < s_avMinute) return;   // Uhr zurückgesprungen
  uint32_t adv = minute - s_avMinute;
  if (adv >= AV_MIN) { memset(s_known, 0, sizeof(s_known)); memset(s_online, 0, sizeof(s_online)); adv = 0; s_avHead = 0; }
  while (adv--) {                     // Lücken (z. B. Display aus) als unbekannt markieren
    s_avHead = (s_avHead + 1) % AV_MIN;
    avBitSet(s_known, s_avHead, false);
    avBitSet(s_online, s_avHead, false);
  }
  s_avMinute = minute;
  bool wasKnown = avBitGet(s_known, s_avHead);
  bool prevOnline = avBitGet(s_online, s_avHead);
  avBitSet(s_known, s_avHead, true);
  avBitSet(s_online, s_avHead, wasKnown ? (prevOnline && online) : online);   // eine Störung zählt für die ganze Minute
}

float avPercent(uint16_t minutes) {
  uint16_t known = 0, on = 0;
  for (uint16_t k = 0; k < minutes && k < AV_MIN; k++) {
    uint16_t i = (s_avHead + AV_MIN - k) % AV_MIN;
    if (avBitGet(s_known, i)) { known++; if (avBitGet(s_online, i)) on++; }
  }
  return known >= 5 ? on * 100.0f / known : -1;
}

void avSave() {
  if (!settings::sdMounted() || !s_avMinute) return;
  File f = SD.open(AV_FILE, FILE_WRITE);
  if (!f) return;
  uint32_t magic = 0x41564E31;  // "AVN1"
  f.write((uint8_t *)&magic, 4);
  f.write((uint8_t *)&s_avMinute, 4);
  f.write((uint8_t *)&s_avHead, 2);
  f.write(s_known, sizeof(s_known));
  f.write(s_online, sizeof(s_online));
  f.close();
}

void avLoad() {
  if (!settings::sdMounted() || !SD.exists(AV_FILE)) return;
  File f = SD.open(AV_FILE, FILE_READ);
  if (!f) return;
  uint32_t magic = 0;
  f.read((uint8_t *)&magic, 4);
  if (magic == 0x41564E31 && f.size() == 10 + sizeof(s_known) * 2) {
    f.read((uint8_t *)&s_avMinute, 4);
    f.read((uint8_t *)&s_avHead, 2);
    f.read(s_known, sizeof(s_known));
    f.read(s_online, sizeof(s_online));
    if (s_avHead >= AV_MIN) { s_avMinute = 0; s_avHead = 0; }
  }
  f.close();
}

// Zustand für Ereignisse und Verlauf
uint8_t s_badCount = 0, s_goodCount = 0;
bool s_isDown = false;
uint32_t s_downSince = 0;
std::vector<int16_t> s_hist;            // 120 Werte à 30 s
float s_histSum = 0; uint16_t s_histN = 0; bool s_histLost = false;
uint32_t s_histSlot = 0;
uint16_t s_outagesToday = 0; int s_outageDay = -1;
uint16_t s_lossSent[6] = {0}, s_lossLost[6] = {0}; uint8_t s_lossIdx = 0;   // gleitend über 1 min

String fmtDur(uint32_t s) {
  if (s < 90) return String(s) + " s";
  if (s < 5400) return String((s + 30) / 60) + " min";
  return String(s / 3600) + " h " + String((s % 3600) / 60) + " min";
}

void applySample(const Sample &x) {
  InternetInfo &n = g_state.net;
  bool online = x.internetOk;
  if (!s_hist.size()) s_hist.assign(120, -2);

  // Ausfall erst nach 2 schlechten Messungen hintereinander (ca. 20 s)
  if (online) { s_goodCount++; s_badCount = 0; } else { s_badCount++; s_goodCount = 0; }
  time_t now = x.epoch;
  struct tm tmv; localtime_r(&now, &tmv);
  if (tmv.tm_yday != s_outageDay) { s_outageDay = tmv.tm_yday; s_outagesToday = 0; }

  String diag;
  if (!x.gatewayOk && !x.internetOk) diag = "FritzBox nicht erreichbar (WLAN / Repeater?)";
  else if (!x.internetOk) diag = x.fritzOk && !x.fritzSaysOnline ? "FritzBox meldet: keine Internetverbindung"
                                                                  : "FritzBox erreichbar, Internet nicht";
  else if (!x.dnsOk) diag = "Internet ok, DNS antwortet nicht";
  else diag = "Alles in Ordnung";

  if (!s_isDown && s_badCount >= 2) {
    s_isDown = true;
    s_downSince = x.epoch - 10;
    s_outagesToday++;
    eventlog::add(Health::Error, "Internet weg: " + diag);
  } else if (s_isDown && s_goodCount >= 1) {
    s_isDown = false;
    eventlog::add(Health::Ok, "Internet wieder da (Ausfall " + fmtDur(x.epoch - s_downSince) + ")");
    s_downSince = 0;
  }

  // Paketverlust gleitend über die letzte Minute
  s_lossSent[s_lossIdx] = x.sent; s_lossLost[s_lossIdx] = x.lost; s_lossIdx = (s_lossIdx + 1) % 6;
  uint16_t ts = 0, tl = 0;
  for (int i = 0; i < 6; i++) { ts += s_lossSent[i]; tl += s_lossLost[i]; }

  // Verlauf: ein Punkt je 30 s
  uint32_t slot = x.epoch / 30;
  if (s_histSlot && slot != s_histSlot) {
    int16_t v = s_histLost ? -1 : s_histN ? (int16_t)(s_histSum / s_histN + 0.5f) : -2;
    uint32_t steps = min<uint32_t>(slot - s_histSlot, 120);
    for (uint32_t i = 0; i < steps; i++) { s_hist.erase(s_hist.begin()); s_hist.push_back(i == 0 ? v : -2); }
    s_histSum = 0; s_histN = 0; s_histLost = false;
  }
  s_histSlot = slot;
  if (online) { s_histSum += x.latency; s_histN++; } else s_histLost = true;

  // Verfügbarkeit
  if (x.epoch > 1700000000) avRecord(x.epoch, online || s_badCount < 2);
  if (millis() - s_avLastSave > 600000UL) { s_avLastSave = millis(); avSave(); }

  n.online = !s_isDown;
  n.gatewayOk = x.gatewayOk;
  n.dnsOk = x.dnsOk;
  n.diag = diag;
  n.latencyMs = x.latency;
  n.jitterMs = x.jitter;
  n.lossPct = ts ? tl * 100.0f / ts : 0;
  n.targets = x.targets;
  n.fritzOk = x.fritzOk;
  n.downMbit = x.down; n.upMbit = x.up;
  n.syncDownMbit = x.syncDown; n.syncUpMbit = x.syncUp;
  n.wanUptimeS = x.wanUptime;
  if (x.extIp.length()) n.extIp = x.extIp;
  n.history = s_hist;
  n.avail24h = avPercent(1440);
  n.avail7d = avPercent(AV_MIN);
  n.offlineSince = s_downSince;
  n.outagesToday = s_outagesToday;

  if (s_isDown) n.health = Health::Error;
  else if (!x.dnsOk || n.lossPct >= g_settings.warnLossPct ||
           (x.latency > g_settings.warnLatencyMs && s_goodCount >= 3)) n.health = Health::Warn;
  else n.health = Health::Ok;
}

} // namespace

namespace netmon {

String xmlValue(const String &xml, const char *tag) {
  String open = String("<") + tag + ">";
  int a = xml.indexOf(open);
  if (a < 0) return "";
  a += open.length();
  int b = xml.indexOf(String("</") + tag + ">", a);
  if (b < 0) return "";
  String v = xml.substring(a, b);
  v.trim();
  return v;
}

void begin() {
  s_mux = xSemaphoreCreateMutex();
  avLoad();
  configChanged();
}

void configChanged() {
  if (!s_mux) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_targets = g_settings.pingTargets;
  s_fritz = g_settings.fritzbox;
  s_dnsName = g_settings.dnsTestName;
  s_interval = g_settings.pollIntervalS;
  s_enabled = g_settings.netEnabled;
  xSemaphoreGive(s_mux);
  if (!g_settings.netEnabled) g_state.net = InternetInfo();
}

void runNow() {
  if (!s_mux) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  bool enabled = s_enabled;
  xSemaphoreGive(s_mux);
  if (!enabled) return;
  Sample s;
  measure(s);
  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_pending = s;
  s_hasPending = true;
  xSemaphoreGive(s_mux);
}

bool loop() {
  if (!s_mux) return false;
  Sample s;
  bool have = false;
  if (xSemaphoreTake(s_mux, 0) == pdTRUE) {
    if (s_hasPending) { s = s_pending; s_hasPending = false; have = true; }
    xSemaphoreGive(s_mux);
  }
  if (!have || g_state.demo) return false;
  applySample(s);
  return true;
}

} // namespace netmon
