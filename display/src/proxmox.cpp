#include "wol.h"
#include "guestact.h"
#include "proxmox.h"
#include "proxmox_parse.h"
#include "settings.h"
#include "eventlog.h"
#include "net.h"
#include "app_state.h"
#include "tls_lock.h"
#include "bridge_client.h"
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <map>
#include <algorithm>
#include <time.h>

namespace {

struct HostResult {
  uint8_t idx = 0;
  String name, url;
  bool ok = false;
  String error;
  String heap;     // RAM-Stand beim Fehler (Diagnose)
};

struct Snapshot {
  std::vector<NodeInfo> nodes;
  std::vector<GuestInfo> guests;
  std::vector<HostResult> hosts;
  uint32_t epoch = 0;
};

// --- zwischen den Tasks geteilt (geschützt durch s_mux) ---
SemaphoreHandle_t s_mux = nullptr;
std::vector<HostCfg> s_cfgHosts;      // Kopie der Host-Konfiguration für den Task
uint16_t s_cfgInterval = 10;
std::map<uint16_t, String> s_cfgIpOverrides;
Snapshot s_pending;
bool s_hasPending = false;

// --- nur im Haupt-Task ---
std::map<uint32_t, bool> s_wasRunning;      // key = hostIdx<<16 | vmid
std::map<uint32_t, uint32_t> s_stoppedSince;
std::map<uint8_t, bool> s_hostWasOk;
std::map<uint8_t, uint8_t> s_hostFails;      // Fehlversuche nacheinander je Host
std::vector<NodeInfo> s_lastNodes;           // letzter bekannter Stand je Host (für Ausfälle)
std::vector<GuestInfo> s_lastGuests;

// --- nur im Proxmox-Task ---
std::map<uint32_t, String> s_ipCache;
std::map<uint32_t, uint32_t> s_ipNextTry;
std::map<uint8_t, String> s_versionCache;

uint32_t gkey(uint8_t host, uint16_t vmid) { return ((uint32_t)host << 16) | vmid; }

String hhmm(uint32_t epoch) {
  if (epoch < 1700000000) return "";
  time_t t = epoch; struct tm tmv; localtime_r(&t, &tmv);
  char b[8]; strftime(b, sizeof(b), "%H:%M", &tmv);
  return b;
}

String hostOnly(const String &url) {
  int s = url.indexOf("://");
  String h = s >= 0 ? url.substring(s + 3) : url;
  int slash = h.indexOf('/');
  return slash >= 0 ? h.substring(0, slash) : h;
}

String httpError(int code) {
  if (code == 401) return "Token ungültig (401)";
  if (code == 403) return "Keine Berechtigung (403)";
  if (code == HTTPC_ERROR_CONNECTION_REFUSED || code == HTTPC_ERROR_CONNECTION_LOST ||
      code == HTTPC_ERROR_READ_TIMEOUT || code == -1)
    return "Nicht erreichbar";
  if (code < 0) return String("Verbindungsfehler (") + code + ")";
  return String("HTTP-Fehler ") + code;
}

// ---------------- HTTP ----------------
class Api {
 public:
  Api(const HostCfg &h) : base_(h.url + "/api2/json"), auth_("PVEAPIToken=" + h.tokenId + "=" + h.tokenSecret) {
    cli_.setInsecure();              // selbstsigniertes Proxmox-Zertifikat, nur im Heimnetz
    cli_.setHandshakeTimeout(8);
  }
  ~Api() { http_.end(); cli_.stop(); }

  int get(const String &path, String &body) {
    body = "";
    if (!http_.begin(cli_, base_ + path)) return -1;
    http_.setReuse(true);
    http_.setConnectTimeout(5000);
    http_.setTimeout(8000);
    http_.addHeader("Authorization", auth_);
    int code = http_.GET();
    if (code == 200) body = http_.getString();
    http_.end();
    return code;
  }

  // genauer Grund eines HTTPS-Fehlers (mbedTLS), leer wenn keiner
  String tlsError() {
    char buf[96] = {0};
    int e = cli_.lastError(buf, sizeof(buf));
    if (!e) return "";
    String s(buf);
    if (s.indexOf("alloc") >= 0 || e == -0x7F00) return "Speicher reicht nicht für HTTPS";
    return s;
  }
  void close() { http_.end(); cli_.stop(); }

 private:
  WiFiClientSecure cli_;
  HTTPClient http_;
  String base_, auth_;
};

void fetchIps(Api &api, uint8_t hostIdx, const String &prefix, std::vector<GuestInfo> &guests) {
  uint32_t now = millis();
  for (auto &g : guests) {
    if (g.hostIdx != hostIdx || !g.running || g.isTemplate) continue;
    uint32_t k = gkey(hostIdx, g.vmid);
    auto next = s_ipNextTry.find(k);
    if (next != s_ipNextTry.end() && (int32_t)(now - next->second) < 0) continue;

    String body, ip;
    String path = "/nodes/" + g.node + (g.isLxc ? "/lxc/" : "/qemu/") + String(g.vmid) +
                  (g.isLxc ? "/interfaces" : "/agent/network-get-interfaces");
    int code = api.get(path, body);
    if (code == 200) ip = g.isLxc ? pveparse::lxcIp(body.c_str(), prefix) : pveparse::agentIp(body.c_str(), prefix);
    if (ip.length()) {
      s_ipCache[k] = ip;
      s_ipNextTry[k] = now + 60000;          // IPs ändern sich selten: einmal pro Minute
    } else {
      s_ipNextTry[k] = now + 300000;         // kein Agent / keine IP: in 5 min nochmal
    }
  }
}

void pollOnce() {
  std::vector<HostCfg> hosts;
  std::map<uint16_t, String> overrides;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  hosts = s_cfgHosts;
  overrides = s_cfgIpOverrides;
  xSemaphoreGive(s_mux);

  Snapshot snap;
  if (bridge::enabled()) {
    // ---- über die Display-Bridge (nur HTTP, kein HTTPS auf dem ESP) ----
    String body;
    int code = bridge::get("/api/v1/proxmox", body);
    std::vector<BridgeHost> bh;
    String err;
    if (code == 200 && pveparse::bridgeState(body.c_str(), bh, snap.nodes, snap.guests, err)) {
      for (auto &b : bh) {
        if (b.ok) wol::learn(b.mac, b.url);
        HostResult hr;
        hr.idx = b.idx; hr.name = b.name; hr.url = b.url; hr.ok = b.ok; hr.error = b.error;
        snap.hosts.push_back(hr);
      }
    } else {
      HostResult hr;
      hr.idx = 0;
      hr.name = "Display-Bridge";
      hr.url = bridge::url();
      hr.error = code == 401 ? String("Falscher Bridge-Schlüssel") : code == 200 ? "Antwort unlesbar: " + err
               : String("Bridge nicht erreichbar");
      if (code != 401 && code != 200) {
        // Bridge weg: Liegt es am Server selbst? (die Bridge läuft meist als LXC auf demselben Proxmox)
        int8_t r = wol::reachable();
        wol::Status ws = wol::status();
        if (r == 0) {
          hr.name = hosts.empty() ? String("Proxmox") : hosts[0].name;
          hr.url = "https://" + ws.host + ":8006";
          hr.error = "Server aus oder nicht erreichbar";
        } else if (r == 1) {
          hr.error = "Bridge-LXC antwortet nicht – Proxmox läuft";
        }
      }
      snap.hosts.push_back(hr);
    }
    for (auto &g : snap.guests) {
      auto o = overrides.find(g.vmid);
      if (o != overrides.end()) g.ip = o->second;
    }
    snap.epoch = time(nullptr);
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_pending = std::move(snap);
    s_hasPending = true;
    xSemaphoreGive(s_mux);
    return;
  }
  for (uint8_t i = 0; i < hosts.size(); i++) {
    const HostCfg &h = hosts[i];
    HostResult hr;
    hr.idx = i;
    hr.name = h.name;
    hr.url = h.url;
    if (!h.enabled || !h.tokenSecret.length()) continue;

    tls_lock::Guard tlsGuard;   // eine HTTPS-Verbindung zur Zeit
    Api api(h);
    String body;
    int code = api.get("/cluster/resources", body);
    if (code < 0) {                 // Verbindungsfehler: einmal sofort neu versuchen
      api.close();
      delay(400);
      code = api.get("/cluster/resources", body);
    }
    if (code != 200) {
      hr.error = httpError(code);
      String tls = code < 0 ? api.tlsError() : String("");
      if (tls.length()) hr.error += " – " + tls;
      hr.heap = String("RAM ") + ESP.getFreeHeap() / 1024 + " KB, Block " + ESP.getMaxAllocHeap() / 1024 + " KB";
      Serial.printf("[pve] %s: %s (%s)\n", h.name.c_str(), hr.error.c_str(), hr.heap.c_str());
      snap.hosts.push_back(hr);
      continue;
    }
    std::vector<NodeInfo> nodes;
    std::vector<GuestInfo> guests;
    String err;
    if (!pveparse::resources(body.c_str(), i, nodes, guests, err)) {
      hr.error = "Antwort unlesbar: " + err;
      snap.hosts.push_back(hr);
      continue;
    }
    body = "";   // Speicher freigeben

    if (!s_versionCache.count(i) && api.get("/version", body) == 200) s_versionCache[i] = pveparse::version(body.c_str());
    for (auto &n : nodes) n.version = s_versionCache[i];

    fetchIps(api, i, pveparse::subnetPrefix(h.url), guests);
    for (auto &g : guests) {
      auto o = overrides.find(g.vmid);
      if (o != overrides.end()) g.ip = o->second;
      else {
        auto c = s_ipCache.find(gkey(i, g.vmid));
        if (c != s_ipCache.end()) g.ip = c->second;
      }
    }
    hr.ok = true;
    snap.nodes.insert(snap.nodes.end(), nodes.begin(), nodes.end());
    snap.guests.insert(snap.guests.end(), guests.begin(), guests.end());
    snap.hosts.push_back(hr);
  }
  snap.epoch = time(nullptr);

  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_pending = std::move(snap);
  s_hasPending = true;
  xSemaphoreGive(s_mux);
}



bool ignored(uint16_t vmid) {
  for (auto v : g_settings.ignoreVmids) if (v == vmid) return true;
  return false;
}

// Übernimmt einen Snapshot in g_state (Haupt-Task): Status, Probleme, Ereignisse
void apply(Snapshot &snap) {
  AppState &s = g_state;
  if (s.demo) {               // Demo-Daten komplett verwerfen
    s = AppState();
    s.revision = 1;
  }
  uint32_t now = snap.epoch;

  // Hosts, die gerade nicht antworten: letzten bekannten Stand behalten, als offline/unbekannt markieren
  std::vector<NodeInfo> nodes = snap.nodes;
  std::vector<GuestInfo> guests = snap.guests;
  std::vector<Problem> problems;
  // Ein einzelner fehlgeschlagener Abruf ist noch kein Ausfall: letzte Daten weiter anzeigen
  for (auto &hr : snap.hosts) {
    if (hr.ok) { s_hostFails[hr.idx] = 0; continue; }
    uint8_t f = ++s_hostFails[hr.idx];
    bool haveLast = false;
    for (auto &n : s_lastNodes) if (n.hostIdx == hr.idx) haveLast = true;
    if (f < 2 && haveLast) {
      for (auto &n : s_lastNodes) if (n.hostIdx == hr.idx) snap.nodes.push_back(n);
      for (auto &g : s_lastGuests) if (g.hostIdx == hr.idx) snap.guests.push_back(g);
      hr.ok = true;
    }
  }
  nodes = snap.nodes;
  guests = snap.guests;

  std::vector<uint8_t> downHosts;
  for (auto &hr : snap.hosts) {
    uint8_t idx = hr.idx;
    bool wasOk = s_hostWasOk.count(idx) ? s_hostWasOk[idx] : true;
    if (!hr.ok) {
      for (auto &n : s_lastNodes) if (n.hostIdx == idx) { NodeInfo c = n; c.online = false; nodes.push_back(c); }
      for (auto &g : s_lastGuests) if (g.hostIdx == idx) {
        GuestInfo c = g; c.health = Health::Unknown; c.problem = "Status unbekannt"; c.running = false; guests.push_back(c);
      }
      Problem p;
      p.severity = Health::Error;
      p.title = hr.name;
      p.kind = "Proxmox";
      p.message = hr.error;
      p.detail = hostOnly(hr.url) + (hr.heap.length() ? " · " + hr.heap : String(""));
      problems.push_back(p);
      downHosts.push_back(idx);
      if (wasOk) eventlog::add(Health::Error, hr.name + ": " + hr.error + (hr.heap.length() ? " (" + hr.heap + ")" : String("")));
    } else if (!wasOk) {
      eventlog::add(Health::Ok, hr.name + " wieder erreichbar");
    }
    s_hostWasOk[idx] = hr.ok;
  }

  // Nodes
  for (auto &n : nodes) {
    if (n.online) continue;
    if (std::find(downHosts.begin(), downHosts.end(), n.hostIdx) != downHosts.end()) continue;  // schon gemeldet
    Problem p;
    p.severity = Health::Error; p.title = n.name; p.kind = "Node"; p.message = "Node offline";
    problems.push_back(p);
  }

  // Gäste
  std::sort(guests.begin(), guests.end(), [](const GuestInfo &a, const GuestInfo &b) {
    return a.hostIdx != b.hostIdx ? a.hostIdx < b.hostIdx : a.vmid < b.vmid;
  });
  std::vector<GuestInfo> visible;
  for (auto &g : guests) {
    if (g.isTemplate) continue;
    if (g.health == Health::Unknown && g.problem.length()) { visible.push_back(g); continue; }  // Host weg
    uint32_t k = gkey(g.hostIdx, g.vmid);
    bool known = s_wasRunning.count(k);
    bool was = known ? s_wasRunning[k] : g.running;
    String label = g.name + " (" + (g.isLxc ? "LXC " : "VM ") + g.vmid + ")";
    String busyLabel;
    bool busy = guestact::busy(g.vmid, &busyLabel);
    g.busy = busy ? busyLabel : String("");
    if (known && was && !g.running) {
      s_stoppedSince[k] = now;
      eventlog::add(ignored(g.vmid) || busy ? Health::Unknown : Health::Error, label + " gestoppt");
    } else if (known && !was && g.running) {
      s_stoppedSince.erase(k);
      eventlog::add(Health::Ok, label + " läuft wieder");
    }
    s_wasRunning[k] = g.running;

    if (g.running) {
      g.health = Health::Ok;
      g.problem = busy ? busyLabel : String("");
    } else if (busy) {                 // vom Display gestartet/neu gestartet/heruntergefahren
      g.health = Health::Unknown;
      g.problem = busyLabel;
    } else if (ignored(g.vmid)) {
      g.health = Health::Unknown;
      g.problem = "";
    } else {
      g.health = Health::Error;
      String since = s_stoppedSince.count(k) ? hhmm(s_stoppedSince[k]) : "";
      g.problem = since.length() ? "Gestoppt seit " + since : String("Gestoppt");
      Problem p;
      p.severity = Health::Error;
      p.title = g.name;
      p.kind = String(g.isLxc ? "LXC " : "VM ") + g.vmid;
      p.message = g.problem;
      p.detail = g.ip.length() ? g.ip : String("Node ") + g.node;
      p.vmid = g.vmid;
      p.action = GuestAction::Start;
      problems.push_back(p);
    }
    visible.push_back(g);
  }
  for (auto &g : visible) { g.baseHealth = g.health; g.baseProblem = g.problem; }

  // letzten guten Stand je Host merken
  for (auto &hr : snap.hosts) if (hr.ok) {
    uint8_t idx = hr.idx;
    s_lastNodes.erase(std::remove_if(s_lastNodes.begin(), s_lastNodes.end(), [&](const NodeInfo &n) { return n.hostIdx == idx; }), s_lastNodes.end());
    s_lastGuests.erase(std::remove_if(s_lastGuests.begin(), s_lastGuests.end(), [&](const GuestInfo &g) { return g.hostIdx == idx; }), s_lastGuests.end());
    for (auto &n : snap.nodes) if (n.hostIdx == idx) s_lastNodes.push_back(n);
    for (auto &g : snap.guests) if (g.hostIdx == idx) s_lastGuests.push_back(g);
  }

  s.nodes = std::move(nodes);
  s.guests = std::move(visible);
  s.pveProblems = problems;
  s.problems = std::move(problems);
  s.lastCheckEpoch = now;
  s.demo = false;
  s.revision++;
}

} // namespace

namespace proxmox {

bool configured() {
  if (g_settings.bridgeUrl.length()) return true;
  for (auto &h : g_settings.hosts) if (h.enabled && h.tokenSecret.length()) return true;
  return false;
}

void configChanged() {
  if (!s_mux) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  s_cfgHosts = g_settings.hosts;
  s_cfgInterval = g_settings.pollIntervalS;
  s_cfgIpOverrides = g_settings.ipOverrides;
  xSemaphoreGive(s_mux);
}

void pollBlocking() { if (s_mux) pollOnce(); }

void begin() {
  s_mux = xSemaphoreCreateMutex();
  configChanged();
}

bool loop() {
  if (!s_mux) return false;
  Snapshot snap;
  bool have = false;
  if (xSemaphoreTake(s_mux, 0) == pdTRUE) {
    if (s_hasPending) { snap = std::move(s_pending); s_pending = Snapshot(); s_hasPending = false; have = true; }
    xSemaphoreGive(s_mux);
  }
  if (have && configured()) { apply(snap); return true; }
  return false;
}

} // namespace proxmox
