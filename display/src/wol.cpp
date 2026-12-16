#include "wol.h"
#include "settings.h"
#include "eventlog.h"
#include "app_state.h"
#include <WiFi.h>
#include <WiFiUdp.h>
#include <time.h>

static SemaphoreHandle_t s_mux = nullptr;
static wol::Status s_st;
static String s_cfgHost, s_cfgMac, s_learnedMac, s_learnedHost;
static uint16_t s_port = 8006;
static bool s_auto = false;
static uint32_t s_afterMs = 180000, s_repeatMs = 600000;
static uint32_t s_lastCheck = 0, s_downSinceMs = 0, s_lastSentMs = 0;
static bool s_changed = false;
static const uint8_t MAX_TRIES = 6;

static String hostFromUrl(const String &url) {
  int a = url.indexOf("://");
  String h = a >= 0 ? url.substring(a + 3) : url;
  int e = h.indexOf('/'); if (e >= 0) h = h.substring(0, e);
  e = h.indexOf(':'); if (e >= 0) h = h.substring(0, e);
  return h;
}

static bool parseMac(const String &s, uint8_t mac[6]) {
  if (s.length() != 17) return false;
  for (int i = 0; i < 6; i++) {
    char b[3] = {s[i * 3], s[i * 3 + 1], 0};
    if (!isxdigit((unsigned char)b[0]) || !isxdigit((unsigned char)b[1])) return false;
    mac[i] = strtoul(b, nullptr, 16);
  }
  return true;
}

// Magic Packet: 6x 0xFF + 16x MAC, an Broadcast (Port 9 und 7), dreimal
static bool sendMagic(const String &macStr) {
  uint8_t mac[6];
  if (!parseMac(macStr, mac) || !WiFi.isConnected()) return false;
  uint8_t pkt[102];
  memset(pkt, 0xFF, 6);
  for (int i = 0; i < 16; i++) memcpy(pkt + 6 + i * 6, mac, 6);
  IPAddress ip = WiFi.localIP(), m = WiFi.subnetMask();
  IPAddress bc(ip[0] | ~m[0], ip[1] | ~m[1], ip[2] | ~m[2], ip[3] | ~m[3]);
  WiFiUDP u;
  bool ok = false;
  for (int r = 0; r < 3; r++) {
    for (IPAddress dst : {bc, IPAddress(255, 255, 255, 255)})
      for (uint16_t port : {(uint16_t)9, (uint16_t)7}) {
        if (u.beginPacket(dst, port)) { u.write(pkt, sizeof(pkt)); ok |= u.endPacket() == 1; }
      }
    delay(30);
  }
  return ok;
}

namespace wol {

bool sendMagicTo(const String &mac) { return sendMagic(mac); }

void begin() { s_mux = xSemaphoreCreateMutex(); configChanged(); }

void configChanged() {
  if (!s_mux) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_cfgHost = g_settings.wolHost.length() ? g_settings.wolHost
            : (!g_settings.hosts.empty() ? hostFromUrl(g_settings.hosts[0].url) : String(""));
  s_cfgMac = g_settings.wolMac;
  s_port = g_settings.wolPort ? g_settings.wolPort : 8006;
  s_auto = g_settings.wolEnabled;
  s_afterMs = g_settings.wolAfterMin * 60000UL;
  s_repeatMs = g_settings.wolRepeatMin * 60000UL;
  s_lastCheck = 0;
  xSemaphoreGive(s_mux);
}

void learn(const String &mac, const String &url) {
  if (!s_mux) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  if (mac.length() == 17) s_learnedMac = mac;
  if (url.length()) s_learnedHost = hostFromUrl(url);
  xSemaphoreGive(s_mux);
}

void runNow() {
  if (!s_mux) return;
  uint32_t now = millis();
  if (s_lastCheck && now - s_lastCheck < 20000) return;
  s_lastCheck = now;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  String host = s_cfgHost.length() ? s_cfgHost : s_learnedHost;
  String mac = s_cfgMac.length() ? s_cfgMac : s_learnedMac;
  uint16_t port = s_port;
  bool autoOn = s_auto;
  xSemaphoreGive(s_mux);
  if (!host.length()) return;

  // Server an? Reiner Verbindungsaufbau, kein HTTPS (spart RAM). Bei Fehler einmal wiederholen.
  bool up = false;
  for (int i = 0; i < 2 && !up; i++) {
    WiFiClient c;
    up = c.connect(host.c_str(), port, 2500);
    c.stop();
    if (!up) delay(300);
  }

  bool send = false;
  uint8_t tries;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  int8_t before = s_st.reachable;
  s_st.host = host;
  s_st.mac = mac;
  if (up) {
    if (before == 0 && s_st.tries) eventlog::add(Health::Ok, "Server " + host + " ist wieder an (nach Wake-on-LAN)");
    s_st.reachable = 1;
    s_st.tries = 0;
    s_st.downSinceEpoch = 0;
  } else {
    if (before != 0) { s_downSinceMs = now; s_st.downSinceEpoch = time(nullptr); }
    s_st.reachable = 0;
    if (autoOn && mac.length() && s_st.tries < MAX_TRIES && now - s_downSinceMs >= s_afterMs &&
        (!s_st.tries || now - s_lastSentMs >= s_repeatMs)) {
      send = true;
      s_st.tries++;
      s_lastSentMs = now;
      s_st.lastSentEpoch = time(nullptr);
    }
  }
  tries = s_st.tries;
  if (before != s_st.reachable) s_changed = true;
  xSemaphoreGive(s_mux);

  if (send) {
    bool ok = sendMagic(mac);
    eventlog::add(Health::Warn, "Server " + host + " aus – Wake-on-LAN gesendet (Versuch " + tries + "/" + MAX_TRIES + ")" +
                  (ok ? String("") : String(" – Senden fehlgeschlagen")));
    xSemaphoreTake(s_mux, portMAX_DELAY); s_changed = true; xSemaphoreGive(s_mux);
  }
}

bool loop() {
  if (!s_mux) return false;
  bool changed = false;
  String learned, learnedHost, cfgHost;
  if (xSemaphoreTake(s_mux, 0) == pdTRUE) {
    changed = s_changed;
    s_changed = false;
    learned = s_learnedMac;
    learnedHost = s_learnedHost;
    cfgHost = s_cfgHost;
    xSemaphoreGive(s_mux);
  }
  if (!cfgHost.length() && learnedHost.length()) {   // Adresse ebenfalls merken
    g_settings.wolHost = learnedHost;
    settings::save();
    configChanged();
  }
  // erkannte MAC dauerhaft speichern – nach einem Stromausfall läuft die Bridge ja auch nicht
  if (learned.length() == 17 && !g_settings.wolMac.length()) {
    g_settings.wolMac = learned;
    settings::save();
    configChanged();
    eventlog::add(Health::Unknown, "MAC-Adresse des Servers erkannt: " + learned);
    changed = true;
  }
  return changed;
}

bool wakeNow() {
  Status st = status();
  String mac = st.mac.length() ? st.mac : g_settings.wolMac;
  if (!mac.length()) return false;
  bool ok = sendMagic(mac);
  eventlog::add(Health::Unknown, "Wake-on-LAN von Hand gesendet an " + mac + (ok ? String("") : String(" – fehlgeschlagen")));
  if (s_mux) {
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_st.lastSentEpoch = time(nullptr);
    s_lastCheck = millis() - 10000;   // in ~10 s erneut prüfen
    xSemaphoreGive(s_mux);
  }
  return ok;
}

int8_t reachable() {
  if (!s_mux) return -1;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  int8_t r = s_st.reachable;
  xSemaphoreGive(s_mux);
  return r;
}

Status status() {
  Status s;
  if (!s_mux) return s;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  s = s_st;
  if (!s.mac.length()) s.mac = s_cfgMac.length() ? s_cfgMac : s_learnedMac;
  if (!s.host.length()) s.host = s_cfgHost.length() ? s_cfgHost : s_learnedHost;
  xSemaphoreGive(s_mux);
  return s;
}

} // namespace wol
