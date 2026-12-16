#include "net.h"
#include "config.h"
#include "settings.h"
#include "eventlog.h"
#include <WiFi.h>
#include <WiFiManager.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <time.h>

static bool s_wasConnected = false;
static uint32_t s_lostSince = 0;

namespace net {

static bool staticCfg(IPAddress &ip, IPAddress &gw, IPAddress &sn, IPAddress &dns) {
  return g_settings.staticIp.length() && ip.fromString(g_settings.staticIp) && gw.fromString(g_settings.gateway) &&
         sn.fromString(g_settings.subnet) && dns.fromString(g_settings.dns);
}

void begin(std::function<void()> onPortal) {
  IPAddress sip, sgw, ssn, sdns;
  bool useStatic = staticCfg(sip, sgw, ssn, sdns);
  WiFi.persistent(true);
  WiFi.mode(WIFI_STA);
  if (useStatic) WiFi.config(sip, sgw, ssn, sdns);   // vor dem Verbinden setzen
  WiFi.setHostname(g_settings.hostname.c_str());
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);   // stabilere Antwortzeiten für Web-UI und Checks

  WiFiManager wm;
  wm.setTitle(FW_NAME);
  // Gespeichertes WLAN geduldig versuchen (Repeater/Router brauchen nach Stromausfall etwas),
  // erst danach den Einrichtungs-Hotspot öffnen. Ohne Eingabe dort: Neustart und neuer Versuch.
  wm.setConnectTimeout(30);
  wm.setConnectRetries(3);
  wm.setConfigPortalTimeout(180);
  if (useStatic) {
    wm.setSTAStaticIPConfig(sip, sgw, ssn, sdns);
    Serial.printf("[net] feste IP %s\n", g_settings.staticIp.c_str());
  }
  wm.setAPCallback([onPortal](WiFiManager *) { if (onPortal) onPortal(); });

  if (!wm.autoConnect(SETUP_AP_NAME)) {
    Serial.println("[net] keine WLAN-Verbindung, Neustart");
    delay(1000);
    ESP.restart();
  }
  // Falls das WLAN schon vor der Konfiguration per DHCP verbunden war: feste IP jetzt erzwingen
  if (useStatic && WiFi.localIP() != sip) {
    Serial.printf("[net] DHCP-IP %s -> setze feste IP\n", WiFi.localIP().toString().c_str());
    WiFi.config(sip, sgw, ssn, sdns);
    WiFi.disconnect(false);
    WiFi.begin();
    for (int i = 0; i < 100 && WiFi.status() != WL_CONNECTED; i++) delay(100);
  }
  Serial.printf("[net] verbunden: %s  RSSI %d\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
  s_wasConnected = true;
  eventlog::add(Health::Unknown, "WLAN verbunden, IP " + WiFi.localIP().toString());

  configTzTime(g_settings.timezone.c_str(), g_settings.ntpServer.c_str(), "pool.ntp.org");

  if (MDNS.begin(g_settings.hostname.c_str())) {
    MDNS.addService("http", "tcp", 80);
  }

  ArduinoOTA.setHostname(g_settings.hostname.c_str());
  ArduinoOTA.setPassword(g_settings.webPassword.c_str());
  ArduinoOTA.setMdnsEnabled(false);   // mDNS läuft schon
  ArduinoOTA.onStart([]() { Serial.println("[ota] Update startet"); });
  ArduinoOTA.onError([](ota_error_t e) { Serial.printf("[ota] Fehler %u\n", e); });
  ArduinoOTA.begin();
}

void loop() {
  ArduinoOTA.handle();

  bool c = WiFi.status() == WL_CONNECTED;
  if (s_wasConnected && !c) {
    s_lostSince = millis();
    eventlog::add(Health::Warn, "WLAN-Verbindung verloren");
  } else if (!s_wasConnected && c) {
    eventlog::add(Health::Ok, "WLAN wieder verbunden");
  }
  s_wasConnected = c;
  // Falls die automatische Wiederverbindung hängt: nach 10 min neu starten
  if (!c && s_lostSince && millis() - s_lostSince > 600000UL) ESP.restart();
}

bool connected() { return WiFi.status() == WL_CONNECTED; }
bool timeValid() { return time(nullptr) > 1700000000; }
String ip() { return WiFi.localIP().toString(); }
int rssi() { return WiFi.RSSI(); }

void resetWifi() {
  WiFiManager wm;
  wm.resetSettings();
}

} // namespace net
