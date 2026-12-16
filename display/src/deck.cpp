#include "deck.h"
#include "settings.h"
#include "eventlog.h"
#include "wol.h"
#include "config.h"
#include <WiFi.h>
#include <ArduinoJson.h>
#include <functional>

namespace {
WiFiServer *server = nullptr;
uint16_t serverPort = 0;
WiFiClient client;             // aktive, angemeldete Verbindung
WiFiClient pending;            // neue Verbindung, wartet auf "hello"
uint32_t pendingSince = 0;
String rxBuf, pendBuf;
uint32_t lastRx = 0;
deck::Status st;
std::vector<DeckPage> pgs;
uint32_t layRev = 0, valRev = 0;
String showPage, toastMsg, curPage;
bool showOpen = false, hasShow = false, hasToast = false, changed = false;
const size_t MAX_LINE = 24576;
int pageIndexOf(const String &id);

uint32_t parseColor(const char *s, bool &ok) {
  ok = false;
  if (!s || s[0] != '#' || strlen(s) != 7) return 0;
  for (int i = 1; i < 7; i++) if (!isxdigit((unsigned char)s[i])) return 0;
  ok = true;
  return strtoul(s + 1, nullptr, 16);
}

char kindOf(const char *k) {
  if (!k) return 'b';
  if (!strcmp(k, "vs")) return 'v';
  if (!strcmp(k, "hs")) return 'h';
  if (!strcmp(k, "tog")) return 't';
  if (!strcmp(k, "val")) return 'a';
  return 'b';
}

void applyState(DeckWidget &w, JsonObjectConst o) {
  if (o["v"].is<int>() || o["v"].is<float>()) { w.v = constrain((int)lroundf(o["v"].as<float>()), -1000, 1000); w.hasV = true; }
  if (o["on"].is<bool>()) w.on = o["on"];
  if (o["dis"].is<bool>()) w.dis = o["dis"];
  if (o["al"].is<bool>()) w.al = o["al"];
  if (o["vt"].is<const char *>()) w.vt = (const char *)o["vt"];
  if (o["s2"].is<const char *>()) w.s2 = (const char *)o["s2"];
  if (o["l"].is<const char *>()) w.label = (const char *)o["l"];
  if (o["s"].is<const char *>()) w.sub = (const char *)o["s"];
  if (o["i"].is<const char *>()) w.icon = (const char *)o["i"];
  w.rev = ++valRev;
}

void writeLine(WiFiClient &c, JsonDocument &d) {
  if (!c.connected()) return;
  String out;
  serializeJson(d, out);
  out += '\n';
  c.setTimeout(2);
  c.print(out);
}

void sendJson(JsonDocument &d) { writeLine(client, d); }

void dropClient(const char *why) {
  if (client.connected()) client.stop();
  if (st.connected) {
    eventlog::add(Health::Unknown, String("PC-Deck getrennt: ") + why);
    st.connected = false;
    changed = true;
  }
  rxBuf = "";
}

bool parseLayout(JsonObjectConst d) {
  std::vector<DeckPage> np;
  for (JsonObjectConst p : d["pages"].as<JsonArrayConst>()) {
    if (np.size() >= 12) break;
    DeckPage pg;
    pg.id = (const char *)(p["id"] | "");
    pg.title = (const char *)(p["title"] | "");
    pg.sub = (const char *)(p["sub"] | "");
    pg.cols = constrain((int)(p["cols"] | 4), 1, 6);
    pg.rows = constrain((int)(p["rows"] | 3), 1, 4);
    pg.hidden = p["hidden"] | false;
    for (JsonObjectConst o : p["w"].as<JsonArrayConst>()) {
      if (pg.w.size() >= 24) break;
      DeckWidget w;
      w.id = (const char *)(o["id"] | "");
      w.kind = kindOf(o["k"]);
      w.x = constrain((int)(o["x"] | 0), 0, pg.cols - 1);
      w.y = constrain((int)(o["y"] | 0), 0, pg.rows - 1);
      w.w = constrain((int)(o["w"] | 1), 1, pg.cols - w.x);
      w.h = constrain((int)(o["h"] | 1), 1, pg.rows - w.y);
      w.color = parseColor(o["c"], w.hasColor);
      w.min = o["min"] | 0;
      w.max = o["max"] | 100;
      if (w.max <= w.min) w.max = w.min + 1;
      w.lp = o["lp"] | false;
      applyState(w, o);
      pg.w.push_back(w);
    }
    if (pg.id.length()) np.push_back(pg);
  }
  if (np.empty()) return false;
  pgs.swap(np);
  layRev++;
  if (pageIndexOf(curPage) < 0) curPage = "";
  return true;
}

int pageIndexOf(const String &id);

void handleLine(const String &line) {
  JsonDocument d;
  if (deserializeJson(d, line)) return;
  const char *t = d["t"] | "";
  if (!strcmp(t, "ping")) {
    JsonDocument r; r["t"] = "pong"; sendJson(r);
  } else if (!strcmp(t, "layout")) {
    if (parseLayout(d.as<JsonObjectConst>())) changed = true;
  } else if (!strcmp(t, "set")) {
    String id = d["id"] | "";
    for (auto &p : pgs) for (auto &w : p.w) if (w.id == id) { applyState(w, d.as<JsonObjectConst>()); changed = true; }
  } else if (!strcmp(t, "show")) {
    showPage = (const char *)(d["page"] | "");
    showOpen = d["open"] | false;
    hasShow = true;
    changed = true;
  } else if (!strcmp(t, "toast")) {
    toastMsg = (const char *)(d["msg"] | "");
    hasToast = toastMsg.length() > 0;
  }
}

// Zeilen aus einem Client lesen; false = Zeile zu lang
bool readLines(WiFiClient &c, String &buf, std::function<void(const String &)> fn) {
  int n = c.available();
  if (n <= 0) return true;
  char tmp[512];
  while (n > 0) {
    int r = c.read((uint8_t *)tmp, min(n, (int)sizeof(tmp)));
    if (r <= 0) break;
    n -= r;
    for (int i = 0; i < r; i++) {
      if (tmp[i] == '\n') {
        if (buf.length()) fn(buf);
        buf = "";
      } else if (tmp[i] != '\r') {
        if (buf.length() >= MAX_LINE) return false;
        buf += tmp[i];
      }
    }
  }
  return true;
}

void handleHello(const String &line) {
  JsonDocument d;
  JsonDocument r;
  if (deserializeJson(d, line) || strcmp(d["t"] | "", "hello")) {
    pending.stop();
    return;
  }
  if (!g_settings.deckKey.length()) {
    r["t"] = "error"; r["msg"] = "Am Display ist noch kein Schlüssel eingetragen (Webinterface → PC-Deck)";
    writeLine(pending, r); pending.stop();
    st.lastError = "Agent wollte sich verbinden, aber am Display fehlt der Schlüssel";
    changed = true;
    return;
  }
  if (g_settings.deckKey != (const char *)(d["key"] | "")) {
    String ip = pending.remoteIP().toString();
    r["t"] = "error"; r["msg"] = "Schlüssel falsch";
    writeLine(pending, r); pending.stop();
    st.lastError = "Verbindung mit falschem Schlüssel abgelehnt (" + ip + ")";
    eventlog::add(Health::Warn, "PC-Deck: falscher Schlüssel");
    changed = true;
    return;
  }
  if (client.connected()) client.stop();   // neue Verbindung ersetzt die alte
  client = pending;
  pending = WiFiClient();
  client.setNoDelay(true);
  rxBuf = "";
  lastRx = millis();
  st.connected = true;
  st.sinceMs = millis();
  st.lastError = "";
  st.pcName = (const char *)(d["name"] | "PC");
  st.pcIp = (const char *)(d["ip"] | "");
  st.agentVer = (const char *)(d["ver"] | "");
  String mac = (const char *)(d["mac"] | "");
  mac.toUpperCase();
  st.pcMac = mac;
  // MAC + Name merken (für Wake-on-LAN, auch wenn der PC aus ist)
  if ((mac.length() == 17 && mac != g_settings.deckPcMac) || st.pcName != g_settings.deckPcName) {
    if (mac.length() == 17) g_settings.deckPcMac = mac;
    g_settings.deckPcName = st.pcName;
    settings::save();
  }
  r["t"] = "welcome";
  r["v"] = 1;
  r["name"] = g_settings.hostname;
  r["ver"] = FW_VERSION;
  r["page"] = curPage;
  writeLine(client, r);
  eventlog::add(Health::Ok, "PC-Deck verbunden: " + st.pcName);
  changed = true;
}

int pageIndexOf(const String &id) {
  for (size_t i = 0; i < pgs.size(); i++) if (pgs[i].id == id) return i;
  return -1;
}
} // namespace

namespace deck {

void begin() { configChanged(); }

void configChanged() {
  st.enabled = g_settings.deckEnabled;
  if (server && (!g_settings.deckEnabled || serverPort != g_settings.deckPort)) {
    dropClient("Einstellungen geändert");
    if (pending) pending.stop();
    server->end();
    delete server;
    server = nullptr;
    st.listening = false;
  }
  if (g_settings.deckEnabled && !server) {
    serverPort = g_settings.deckPort;
    server = new WiFiServer(serverPort, 2);
    server->begin();
    server->setNoDelay(true);
    st.listening = true;
  }
  // Schlüssel geändert → bestehende Verbindung muss sich neu anmelden
  static String lastKey = g_settings.deckKey;
  if (lastKey != g_settings.deckKey) { lastKey = g_settings.deckKey; dropClient("Schlüssel geändert"); }
  changed = true;
}

bool loop() {
  if (!server) { bool c = changed; changed = false; return c; }
  // neue Verbindung annehmen (eine wartende auf einmal)
  if (!pending) {
    WiFiClient c = server->available();
    if (c) { pending = c; pendingSince = millis(); pendBuf = ""; }
  }
  if (pending) {
    bool done = false;
    if (!readLines(pending, pendBuf, [&](const String &l) { if (!done) { done = true; handleHello(l); } })) pending.stop();
    if (pending && !done && (millis() - pendingSince > 5000 || !pending.connected())) pending.stop();
  }
  if (st.connected) {
    if (!client.connected()) dropClient("Verbindung beendet");
    else {
      int before = client.available();
      if (!readLines(client, rxBuf, handleLine)) dropClient("Daten zu groß");
      if (before > 0) lastRx = millis();
      if (millis() - lastRx > 30000) dropClient("keine Antwort (Agent beendet?)");
    }
  }
  bool c = changed;
  changed = false;
  return c;
}

Status status() { return st; }
std::vector<DeckPage> &pages() { return pgs; }
uint32_t layoutRev() { return layRev; }
uint32_t valueRev() { return valRev; }
int pageIndex(const String &id) { return pageIndexOf(id); }

bool takeShow(String &page, bool &open) {
  if (!hasShow) return false;
  hasShow = false;
  page = showPage;
  open = showOpen;
  return true;
}

bool takeToast(String &msg) {
  if (!hasToast) return false;
  hasToast = false;
  msg = toastMsg;
  return true;
}

void sendInput(const String &id, const char *ev, int v) {
  if (!st.connected) return;
  JsonDocument d;
  d["t"] = "in"; d["id"] = id; d["e"] = ev;
  if (!strcmp(ev, "chg") || !strcmp(ev, "rel")) d["v"] = v;
  sendJson(d);
}

void sendPage(const String &id) {
  curPage = id;
  if (!st.connected) return;
  JsonDocument d;
  d["t"] = "page"; d["id"] = id;
  sendJson(d);
}

void setCurrentPage(const String &id) { curPage = id; }

bool wakePc() {
  String mac = st.pcMac.length() == 17 ? st.pcMac : g_settings.deckPcMac;
  if (mac.length() != 17) return false;
  bool ok = wol::sendMagicTo(mac);
  if (ok) eventlog::add(Health::Unknown, "PC wird per Wake-on-LAN geweckt");
  return ok;
}

} // namespace deck
