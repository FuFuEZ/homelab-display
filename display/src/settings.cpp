#include "settings.h"
#include "config.h"
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <SD.h>
#include <SPI.h>
#include <IPAddress.h>

Settings g_settings;

static JsonDocument s_raw;      // komplette Konfig inkl. Felder späterer Phasen
static bool s_sdOk = false;
static SPIClass s_sdSpi(VSPI);

namespace {

void readKnown(const JsonDocument &d, Settings &s) {
  s.hostname       = d["hostname"]       | s.hostname;
  s.webPassword    = d["webPassword"]    | s.webPassword;
  s.timezone       = d["timezone"]       | s.timezone;
  s.ntpServer      = d["ntpServer"]      | s.ntpServer;
  s.demoMode       = d["demoMode"]       | s.demoMode;
  s.pollIntervalS  = d["pollIntervalS"]  | s.pollIntervalS;

  s.hosts.clear();
  if (d["hosts"].is<JsonArrayConst>()) {
    for (JsonObjectConst h : d["hosts"].as<JsonArrayConst>()) {
      HostCfg c;
      c.name        = h["name"]        | c.name;
      c.url         = h["url"]         | c.url;
      c.tokenId     = h["tokenId"]     | c.tokenId;
      c.tokenSecret = h["tokenSecret"] | c.tokenSecret;
      c.enabled     = h["enabled"]     | c.enabled;
      if (c.url.indexOf(".X:") >= 0) c.url = HostCfg().url;   // Platzhalter aus Phase 1 ersetzen
      while (c.url.endsWith("/")) c.url.remove(c.url.length() - 1);
      s.hosts.push_back(c);
    }
  }
  if (s.hosts.empty()) s.hosts.push_back(HostCfg());
  s.ignoreVmids.clear();
  for (JsonVariantConst v : d["ignoreVmids"].as<JsonArrayConst>()) s.ignoreVmids.push_back(v.as<uint16_t>());
  s.ipOverrides.clear();
  for (JsonPairConst kv : d["ipOverrides"].as<JsonObjectConst>())
    s.ipOverrides[(uint16_t)atoi(kv.key().c_str())] = kv.value().as<String>();

  s.services.clear();
  for (JsonObjectConst o : d["services"].as<JsonArrayConst>()) {
    ServiceCfg c;
    c.name    = o["name"]    | c.name;
    c.vmid    = o["vmid"]    | c.vmid;
    c.host    = o["host"]    | c.host;
    c.type    = o["type"]    | c.type;
    c.port    = o["port"]    | c.port;
    c.path    = o["path"]    | c.path;
    c.query   = o["query"]   | c.query;
    c.enabled = o["enabled"] | c.enabled;
    c.type.toLowerCase();
    s.services.push_back(c);
  }
  s.servicesSeeded = d["servicesSeeded"] | s.servicesSeeded;
  s.failThreshold  = d["failThreshold"]  | s.failThreshold;

  JsonObjectConst ssc = d["screensaver"];
  s.saverEnabled  = ssc["enabled"]  | s.saverEnabled;
  s.saverTimeoutS = ssc["timeoutS"] | s.saverTimeoutS;
  JsonObjectConst wx = d["weather"];
  s.weatherName = wx["name"] | s.weatherName;
  s.weatherLat  = wx["lat"]  | s.weatherLat;
  s.weatherLon  = wx["lon"]  | s.weatherLon;

  JsonObjectConst cal = d["calendar"];
  s.calendarUrls.clear();
  for (JsonVariantConst v : cal["urls"].as<JsonArrayConst>()) {
    String u = (const char *)(v | "");
    u.trim();
    if (u.length()) s.calendarUrls.push_back(u);
  }
  s.calendarDays = cal["days"] | s.calendarDays;

  JsonObjectConst ha = d["homeassistant"];
  s.haUrl = ha["url"] | s.haUrl;
  s.haToken = ha["token"] | s.haToken;
  s.haUrl.trim();
  while (s.haUrl.endsWith("/")) s.haUrl.remove(s.haUrl.length() - 1);
  s.haToken.trim();
  s.haEntities.clear();
  for (JsonVariantConst v : ha["entities"].as<JsonArrayConst>()) {
    HaEntityCfg e;
    if (v.is<const char *>()) e.id = v.as<const char *>();
    else { e.id = (const char *)(v["id"] | ""); e.name = (const char *)(v["name"] | ""); e.icon = (const char *)(v["icon"] | ""); }
    e.id.trim();
    if (e.id.length()) s.haEntities.push_back(e);
  }

  JsonObjectConst wl = d["wol"];
  s.wolEnabled   = wl["enabled"]   | s.wolEnabled;
  s.wolMac       = wl["mac"]       | s.wolMac;
  s.wolHost      = wl["host"]      | s.wolHost;
  s.wolPort      = wl["port"]      | s.wolPort;
  s.wolAfterMin  = wl["afterMin"]  | s.wolAfterMin;
  s.wolRepeatMin = wl["repeatMin"] | s.wolRepeatMin;
  s.wolMac.trim(); s.wolMac.toUpperCase(); s.wolMac.replace('-', ':'); s.wolHost.trim();

  JsonObjectConst dk = d["deck"];
  s.deckEnabled = dk["enabled"] | s.deckEnabled;
  s.deckPort    = dk["port"]    | s.deckPort;
  s.deckAutoShow = dk["autoShow"] | s.deckAutoShow;
  s.deckKey     = dk["key"]     | s.deckKey;
  { String m = dk["pcMac"] | ""; if (m.length()) s.deckPcMac = m; }     // gelernte Werte nicht mit leeren überschreiben
  { String n = dk["pcName"] | ""; if (n.length()) s.deckPcName = n; }
  s.deckKey.trim(); s.deckPcMac.trim(); s.deckPcMac.toUpperCase(); s.deckPcMac.replace('-', ':');

  JsonObjectConst bb = d["bambu"];
  s.bambuName   = bb["name"]   | s.bambuName;
  s.bambuHost   = bb["host"]   | s.bambuHost;
  s.bambuSerial = bb["serial"] | s.bambuSerial;
  s.bambuCode   = bb["code"]   | s.bambuCode;
  s.bambuHost.trim(); s.bambuSerial.trim(); s.bambuCode.trim();

  if (d["home"]["pages"].is<JsonArrayConst>()) {
    s.homePages.clear();
    for (JsonArrayConst pg : d["home"]["pages"].as<JsonArrayConst>()) {
      std::vector<String> p;
      for (JsonVariantConst v : pg) { String k = (const char *)(v | ""); k.trim(); if (k.length()) p.push_back(k); }
      if (!p.empty()) s.homePages.push_back(p);
    }
  }

  JsonObjectConst br = d["bridge"];
  s.bridgeUrl = br["url"] | s.bridgeUrl;
  s.bridgeKey = br["key"] | s.bridgeKey;
  s.bridgeUrl.trim();
  while (s.bridgeUrl.endsWith("/")) s.bridgeUrl.remove(s.bridgeUrl.length() - 1);

  JsonObjectConst inet = d["internet"];
  s.netEnabled    = inet["enabled"]       | s.netEnabled;
  s.fritzbox      = inet["fritzbox"]      | s.fritzbox;
  s.dnsTestName   = inet["dnsTestName"]   | s.dnsTestName;
  s.warnLatencyMs = inet["warnLatencyMs"] | s.warnLatencyMs;
  s.warnLossPct   = inet["warnLossPct"]   | s.warnLossPct;
  if (inet["pingTargets"].is<JsonArrayConst>()) {
    s.pingTargets.clear();
    for (JsonVariantConst v : inet["pingTargets"].as<JsonArrayConst>()) s.pingTargets.push_back(String((const char *)(v | "")));
  }

  JsonObjectConst nw = d["network"];
  s.staticIp       = nw["staticIp"]      | s.staticIp;
  s.gateway        = nw["gateway"]       | s.gateway;
  s.subnet         = nw["subnet"]        | s.subnet;
  s.dns            = nw["dns"]           | s.dns;

  JsonObjectConst disp = d["display"];
  s.rotation       = disp["rotation"]      | s.rotation;
  s.autoDim        = disp["autoDim"]       | s.autoDim;
  s.brightnessMin  = disp["brightnessMin"] | s.brightnessMin;
  s.brightnessMax  = disp["brightnessMax"] | s.brightnessMax;
  s.ldrBright      = disp["ldrBright"]     | s.ldrBright;
  s.ldrDark        = disp["ldrDark"]       | s.ldrDark;
  s.alarmBoostS    = disp["alarmBoostS"]   | s.alarmBoostS;

  JsonObjectConst led = d["led"];
  s.ledEnabled     = led["enabled"]    | s.ledEnabled;
  s.ledBrightness  = led["brightness"] | s.ledBrightness;

  JsonObjectConst t = d["touch"];
  s.touchCalibrated = t["calibrated"] | s.touchCalibrated;
  s.touchSwapXY     = t["swapXY"]     | s.touchSwapXY;
  s.touchX0         = t["x0"]         | s.touchX0;
  s.touchX1         = t["x1"]         | s.touchX1;
  s.touchY0         = t["y0"]         | s.touchY0;
  s.touchY1         = t["y1"]         | s.touchY1;
}

void writeKnown(JsonDocument &d, const Settings &s) {
  d["hostname"]      = s.hostname;
  d["webPassword"]   = s.webPassword;
  d["timezone"]      = s.timezone;
  d["ntpServer"]     = s.ntpServer;
  d["demoMode"]      = s.demoMode;
  d["pollIntervalS"] = s.pollIntervalS;

  JsonObject ss = d["screensaver"].to<JsonObject>();
  ss["enabled"] = s.saverEnabled;
  ss["timeoutS"] = s.saverTimeoutS;
  JsonObject wx = d["weather"].to<JsonObject>();
  wx["name"] = s.weatherName;
  wx["lat"] = s.weatherLat;
  wx["lon"] = s.weatherLon;

  JsonObject cal = d["calendar"].to<JsonObject>();
  JsonArray cu = cal["urls"].to<JsonArray>();
  for (auto &u : s.calendarUrls) cu.add(u);
  cal["days"] = s.calendarDays;

  JsonObject ha = d["homeassistant"].to<JsonObject>();
  ha["url"] = s.haUrl;
  ha["token"] = s.haToken;
  JsonArray he = ha["entities"].to<JsonArray>();
  for (auto &e : s.haEntities) {
    JsonObject o = he.add<JsonObject>();
    o["id"] = e.id;
    o["name"] = e.name;
    if (e.icon.length()) o["icon"] = e.icon;
  }

  JsonObject wl = d["wol"].to<JsonObject>();
  wl["enabled"] = s.wolEnabled;
  wl["mac"] = s.wolMac;
  wl["host"] = s.wolHost;
  wl["port"] = s.wolPort;
  wl["afterMin"] = s.wolAfterMin;
  wl["repeatMin"] = s.wolRepeatMin;

  JsonObject dk = d["deck"].to<JsonObject>();
  dk["enabled"] = s.deckEnabled;
  dk["port"] = s.deckPort;
  dk["autoShow"] = s.deckAutoShow;
  dk["key"] = s.deckKey;
  dk["pcMac"] = s.deckPcMac;
  dk["pcName"] = s.deckPcName;

  JsonObject bb = d["bambu"].to<JsonObject>();
  bb["name"] = s.bambuName;
  bb["host"] = s.bambuHost;
  bb["serial"] = s.bambuSerial;
  bb["code"] = s.bambuCode;

  JsonArray hp = d["home"]["pages"].to<JsonArray>();
  for (auto &p : s.homePages) {
    JsonArray a = hp.add<JsonArray>();
    for (auto &k : p) a.add(k);
  }

  JsonObject br = d["bridge"].to<JsonObject>();
  br["url"] = s.bridgeUrl;
  br["key"] = s.bridgeKey;

  JsonObject inet = d["internet"].to<JsonObject>();
  inet["enabled"] = s.netEnabled;
  JsonArray pt = inet["pingTargets"].to<JsonArray>();
  for (auto &t : s.pingTargets) pt.add(t);
  inet["fritzbox"] = s.fritzbox;
  inet["dnsTestName"] = s.dnsTestName;
  inet["warnLatencyMs"] = s.warnLatencyMs;
  inet["warnLossPct"] = s.warnLossPct;

  JsonObject nw = d["network"].to<JsonObject>();
  nw["staticIp"] = s.staticIp;
  nw["gateway"]  = s.gateway;
  nw["subnet"]   = s.subnet;
  nw["dns"]      = s.dns;

  JsonObject disp = d["display"].to<JsonObject>();
  disp["rotation"]      = s.rotation;
  disp["autoDim"]       = s.autoDim;
  disp["brightnessMin"] = s.brightnessMin;
  disp["brightnessMax"] = s.brightnessMax;
  disp["ldrBright"]     = s.ldrBright;
  disp["ldrDark"]       = s.ldrDark;
  disp["alarmBoostS"]   = s.alarmBoostS;

  JsonObject led = d["led"].to<JsonObject>();
  led["enabled"]    = s.ledEnabled;
  led["brightness"] = s.ledBrightness;

  JsonObject t = d["touch"].to<JsonObject>();
  t["calibrated"] = s.touchCalibrated;
  t["swapXY"]     = s.touchSwapXY;
  t["x0"] = s.touchX0; t["x1"] = s.touchX1;
  t["y0"] = s.touchY0; t["y1"] = s.touchY1;

  JsonArray hosts = d["hosts"].to<JsonArray>();
  for (auto &c : s.hosts) {
    JsonObject h = hosts.add<JsonObject>();
    h["name"] = c.name;
    h["url"] = c.url;
    h["tokenId"] = c.tokenId;
    h["tokenSecret"] = c.tokenSecret;
    h["enabled"] = c.enabled;
  }
  JsonArray ign = d["ignoreVmids"].to<JsonArray>();
  for (auto v : s.ignoreVmids) ign.add(v);
  JsonObject ipo = d["ipOverrides"].to<JsonObject>();
  for (auto &kv : s.ipOverrides) ipo[String(kv.first)] = kv.second;
  JsonArray sv = d["services"].to<JsonArray>();
  for (auto &c : s.services) {
    JsonObject o = sv.add<JsonObject>();
    o["name"] = c.name;
    o["vmid"] = c.vmid;
    o["host"] = c.host;
    o["type"] = c.type;
    o["port"] = c.port;
    if (c.type == "http" || c.type == "https") o["path"] = c.path;
    if (c.type == "dns") o["query"] = c.query;
    o["enabled"] = c.enabled;
  }
  d["servicesSeeded"] = s.servicesSeeded;
  d["failThreshold"] = s.failThreshold;
}

bool mountSd() {
  s_sdSpi.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
  if (!SD.begin(PIN_SD_CS, s_sdSpi, 20000000)) return false;
  if (SD.cardType() == CARD_NONE) return false;
  if (!SD.exists(SD_DIR)) SD.mkdir(SD_DIR);
  return true;
}

} // namespace

namespace settings {

void begin() {
  if (!LittleFS.begin(true)) {
    Serial.println("[cfg] LittleFS konnte nicht gemountet werden");
  }
  s_sdOk = mountSd();
  Serial.printf("[cfg] SD-Karte: %s\n", s_sdOk ? "ok" : "nicht gefunden");

  bool loaded = false;
  File f = LittleFS.open(CONFIG_PATH, "r");
  if (f) {
    DeserializationError err = deserializeJson(s_raw, f);
    f.close();
    loaded = !err;
    if (err) Serial.printf("[cfg] config.json fehlerhaft: %s\n", err.c_str());
  }
  // Fallback: Backup von der SD-Karte (z. B. nach Neu-Flashen mit gelöschtem Flash)
  if (!loaded && s_sdOk && SD.exists(SD_CONFIG_BAK)) {
    File b = SD.open(SD_CONFIG_BAK, "r");
    if (b) {
      loaded = !deserializeJson(s_raw, b);
      b.close();
      if (loaded) Serial.println("[cfg] Konfiguration aus SD-Backup wiederhergestellt");
    }
  }
  if (!loaded) s_raw.clear();
  readKnown(s_raw, g_settings);
  bool seeded = false;
  if (!g_settings.servicesSeeded && g_settings.services.empty()) {
    // abgestimmte Start-Checks (lassen sich in der Weboberfläche ändern)
    auto add = [&](const char *n, const char *h, const char *t, uint16_t p, const char *path = "/") {
      ServiceCfg c; c.name = n; c.host = h; c.type = t; c.port = p; c.path = path;
      g_settings.services.push_back(c);
    };
    add("Home Assistant", "192.168.178.75", "http", 8123);
    add("NPM Admin", "192.168.178.76", "http", 81);
    add("NPM Proxy", "192.168.178.76", "http", 80);
    add("AdGuard DNS", "192.168.178.37", "dns", 53);
    add("AdGuard Web", "192.168.178.37", "http", 80);
    add("Minecraft ATM10", "192.168.178.86", "minecraft", 25565);
    add("Extern: ha.tamaragha.de", "ha.tamaragha.de", "https", 443);
    seeded = true;
  }
  g_settings.servicesSeeded = true;
  if (!loaded || seeded) save();
}

bool save() {
  writeKnown(s_raw, g_settings);
  File f = LittleFS.open(CONFIG_PATH, "w");
  if (!f) return false;
  serializeJsonPretty(s_raw, f);
  f.close();
  if (s_sdOk) {
    File b = SD.open(SD_CONFIG_BAK, FILE_WRITE);
    if (b) { serializeJsonPretty(s_raw, b); b.close(); }
  }
  return true;
}

String toJson(bool pretty) {
  writeKnown(s_raw, g_settings);
  String out;
  if (pretty) serializeJsonPretty(s_raw, out); else serializeJson(s_raw, out);
  return out;
}

bool fromJson(const String &json, String &error) {
  JsonDocument d;
  DeserializationError err = deserializeJson(d, json);
  if (err) { error = String("JSON-Fehler: ") + err.c_str(); return false; }
  if (!d.is<JsonObject>()) { error = "Erwartet wird ein JSON-Objekt { ... }"; return false; }
  Settings s;                       // Standardwerte als Basis
  readKnown(d, s);
  if (s.rotation != 1 && s.rotation != 3) { error = "display.rotation muss 1 oder 3 sein"; return false; }
  if (s.webPassword.length() < 4) { error = "webPassword muss mindestens 4 Zeichen haben"; return false; }
  if (s.staticIp.length()) {
    IPAddress a;
    if (!a.fromString(s.staticIp))  { error = "network.staticIp ist keine gültige IP"; return false; }
    if (!a.fromString(s.gateway))   { error = "network.gateway ist keine gültige IP"; return false; }
    if (!a.fromString(s.subnet))    { error = "network.subnet ist keine gültige Maske"; return false; }
    if (!a.fromString(s.dns))       { error = "network.dns ist keine gültige IP"; return false; }
  }
  if (s.bridgeUrl.length() && !s.bridgeUrl.startsWith("http://")) {
    error = "bridge.url muss mit http:// beginnen (z. B. http://192.168.178.90:8088)"; return false;
  }
  for (auto &h : s.hosts) {
    if (!h.url.startsWith("https://")) { error = "hosts[].url muss mit https:// beginnen (z. B. https://192.168.178.69:8006)"; return false; }
    if (h.tokenId.indexOf('!') < 0) { error = "hosts[].tokenId hat das Format benutzer@pve!tokenname"; return false; }
  }
  for (auto &c : s.services) {
    if (!c.name.length()) { error = "services[].name darf nicht leer sein"; return false; }
    if (c.type != "http" && c.type != "https" && c.type != "tcp" && c.type != "dns" && c.type != "minecraft") {
      error = "services[].type muss http, https, tcp, dns oder minecraft sein (" + c.name + ")"; return false;
    }
    if (c.port == 0) { error = "services[].port fehlt (" + c.name + ")"; return false; }
    if (!c.host.length() && !c.vmid) { error = "services[]: host oder vmid angeben (" + c.name + ")"; return false; }
    if ((c.type == "http" || c.type == "https") && !c.path.startsWith("/")) c.path = "/" + c.path;
  }
  if (s.failThreshold < 1) s.failThreshold = 1;
  if (s.saverTimeoutS < 15) s.saverTimeoutS = 15;
  if (s.haEntities.size() > 12) { error = "homeassistant.entities: maximal 12 Geräte"; return false; }
  for (auto &e : s.haEntities)
    if (e.id.indexOf('.') < 1) { error = "homeassistant.entities: ungültige Entity-ID " + e.id; return false; }
  if (s.haUrl.length() && !s.haUrl.startsWith("http://")) {
    error = "homeassistant.url muss mit http:// beginnen (z. B. http://192.168.178.75:8123)"; return false;
  }
  {
    static const char *known[] = {"pve", "guests", "ha", "net", "events", "system", "bambu", "calendar", "weather", "pc"};
    if (s.homePages.empty()) { error = "home.pages: mindestens eine Seite nötig"; return false; }
    if (s.homePages.size() > 4) { error = "home.pages: maximal 4 Seiten"; return false; }
    String seen = ",";
    bool hasSystem = false;
    for (auto &p : s.homePages) {
      if (p.size() > 6) { error = "home.pages: maximal 6 Kacheln pro Seite"; return false; }
      for (auto &k : p) {
        bool ok = false;
        for (const char *x : known) if (k == x) ok = true;
        if (!ok) { error = "home.pages: unbekannte Kachel \"" + k + "\""; return false; }
        if (seen.indexOf("," + k + ",") >= 0) { error = "home.pages: Kachel \"" + k + "\" ist doppelt"; return false; }
        seen += k + ",";
        if (k == "system") hasSystem = true;
      }
    }
    // ohne System-Kachel käme man nicht mehr an Kalibrierung & Co.
    if (!hasSystem) { error = "home.pages: die Kachel \"system\" muss auf einer Seite bleiben"; return false; }
  }
  if (s.wolMac.length()) {
    bool ok = s.wolMac.length() == 17;
    for (int i = 0; ok && i < 17; i++) ok = (i % 3 == 2) ? s.wolMac[i] == ':' : isxdigit((unsigned char)s.wolMac[i]);
    if (!ok) { error = "wol.mac: ungültige MAC-Adresse (Format AA:BB:CC:DD:EE:FF)"; return false; }
  }
  if (s.deckPort < 1 || s.deckPort == 80) { error = "deck.port: ungültig (z. B. 7777)"; return false; }
  if (s.deckEnabled && s.deckKey.length() && s.deckKey.length() < 8) { error = "deck.key: mindestens 8 Zeichen"; return false; }
  if (s.wolAfterMin < 1) s.wolAfterMin = 1;
  if (s.wolRepeatMin < 2) s.wolRepeatMin = 2;
  if (s.calendarUrls.size() > 5) { error = "calendar.urls: maximal 5 Kalender"; return false; }
  for (auto &u : s.calendarUrls)
    if (!u.startsWith("https://") && !u.startsWith("webcal://") && !u.startsWith("http://")) {
      error = "calendar.urls: Links müssen mit https:// oder webcal:// beginnen"; return false;
    }
  if (s.calendarDays < 1) s.calendarDays = 1;
  if (s.calendarDays > 31) s.calendarDays = 31;
  if (s.pingTargets.size() > 4) { error = "internet.pingTargets: maximal 4 Ziele"; return false; }
  for (auto &t : s.pingTargets) { IPAddress a; if (!a.fromString(t)) { error = "internet.pingTargets: nur IP-Adressen, z. B. 1.1.1.1"; return false; } }
  if (s.pollIntervalS < 5) { error = "pollIntervalS muss mindestens 5 sein"; return false; }
  s_raw = d;
  g_settings = s;
  return true;
}

bool sdMounted() { return s_sdOk; }
uint64_t sdTotalMB() { return s_sdOk ? SD.totalBytes() / (1024ULL * 1024ULL) : 0; }
uint64_t sdUsedMB()  { return s_sdOk ? SD.usedBytes()  / (1024ULL * 1024ULL) : 0; }

} // namespace settings
