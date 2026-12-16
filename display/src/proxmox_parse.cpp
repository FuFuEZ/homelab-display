#include "proxmox_parse.h"
#include <ArduinoJson.h>
#include <string.h>
#include <stdlib.h>

namespace {

bool usableIp(const char *ip) {
  if (!ip || !*ip) return false;
  if (!strncmp(ip, "127.", 4) || !strncmp(ip, "169.254.", 8)) return false;
  return strchr(ip, ':') == nullptr;   // nur IPv4
}

// Bevorzugt eine IP aus dem Heimnetz (gleiches /24 wie der Proxmox-Host),
// sonst irgendeine private IPv4 außer Docker-Brücken (172.17.x, 172.30.x, ...).
struct IpPick {
  String prefix, best, fallback, docker;
  void add(const char *ip) {
    if (!usableIp(ip)) return;
    if (prefix.length() && !strncmp(ip, prefix.c_str(), prefix.length())) { if (!best.length()) best = ip; return; }
    if (!strncmp(ip, "172.", 4)) { if (!docker.length()) docker = ip; return; }
    if (!fallback.length()) fallback = ip;
  }
  String result() const { return best.length() ? best : fallback.length() ? fallback : docker; }
};

String stripPrefixLen(const char *cidr) {
  String s(cidr ? cidr : "");
  int slash = s.indexOf('/');
  if (slash >= 0) s = s.substring(0, slash);
  return s;
}

} // namespace

namespace pveparse {

bool resources(const char *json, uint8_t hostIdx, std::vector<NodeInfo> &nodes,
               std::vector<GuestInfo> &guests, String &err) {
  JsonDocument filter;
  JsonObject f = filter["data"][0].to<JsonObject>();
  for (const char *k : {"type", "node", "status", "cpu", "mem", "maxmem", "disk", "maxdisk",
                        "uptime", "vmid", "name", "template"})
    f[k] = true;

  JsonDocument doc;
  DeserializationError e = deserializeJson(doc, json, DeserializationOption::Filter(filter));
  if (e) { err = String("JSON: ") + e.c_str(); return false; }
  JsonArrayConst data = doc["data"];
  if (data.isNull()) { err = "Antwort ohne data"; return false; }

  for (JsonObjectConst r : data) {
    const char *type = r["type"] | "";
    if (!strcmp(type, "node")) {
      NodeInfo n;
      n.hostIdx = hostIdx;
      n.name = (const char *)(r["node"] | "?");
      n.online = !strcmp(r["status"] | "", "online");
      n.cpu = r["cpu"] | 0.0f;
      n.memUsed = (uint64_t)(r["mem"] | 0.0);
      n.memTotal = (uint64_t)(r["maxmem"] | 0.0);
      n.diskUsed = (uint64_t)(r["disk"] | 0.0);
      n.diskTotal = (uint64_t)(r["maxdisk"] | 0.0);
      n.uptimeS = (uint32_t)(r["uptime"] | 0.0);
      nodes.push_back(n);
    } else if (!strcmp(type, "qemu") || !strcmp(type, "lxc")) {
      GuestInfo g;
      g.hostIdx = hostIdx;
      g.isLxc = !strcmp(type, "lxc");
      g.vmid = r["vmid"] | 0;
      const char *nm = r["name"] | "";
      g.name = *nm ? nm : (g.isLxc ? "CT " : "VM ");
      if (!*nm) g.name += String(g.vmid);
      g.node = (const char *)(r["node"] | "");
      g.running = !strcmp(r["status"] | "", "running");
      g.memUsed = (uint64_t)(r["mem"] | 0.0);
      g.memMax = (uint64_t)(r["maxmem"] | 0.0);
      g.cpu = r["cpu"] | 0.0f;
      g.uptimeS = (uint32_t)(r["uptime"] | 0.0);
      g.isTemplate = (r["template"] | 0) == 1;
      guests.push_back(g);
    }
  }
  return true;
}

bool bridgeState(const char *json, std::vector<BridgeHost> &hosts, std::vector<NodeInfo> &nodes,
                 std::vector<GuestInfo> &guests, String &err) {
  JsonDocument doc;
  DeserializationError e = deserializeJson(doc, json);
  if (e) { err = String("JSON: ") + e.c_str(); return false; }
  if (!doc["hosts"].is<JsonArrayConst>()) { err = "Antwort ohne hosts"; return false; }
  for (JsonObjectConst h : doc["hosts"].as<JsonArrayConst>()) {
    BridgeHost b;
    b.idx = h["h"] | 0;
    b.name = (const char *)(h["name"] | "pve");
    b.url = (const char *)(h["url"] | "");
    b.ok = h["ok"] | false;
    b.error = (const char *)(h["error"] | "");
    b.mac = (const char *)(h["mac"] | "");
    hosts.push_back(b);
  }
  for (JsonObjectConst r : doc["nodes"].as<JsonArrayConst>()) {
    NodeInfo n;
    n.hostIdx = r["h"] | 0;
    n.name = (const char *)(r["name"] | "?");
    n.online = r["online"] | false;
    n.cpu = r["cpu"] | 0.0f;
    n.memUsed = (uint64_t)(r["mem"] | 0.0);
    n.memTotal = (uint64_t)(r["maxmem"] | 0.0);
    n.diskUsed = (uint64_t)(r["disk"] | 0.0);
    n.diskTotal = (uint64_t)(r["maxdisk"] | 0.0);
    n.uptimeS = (uint32_t)(r["uptime"] | 0.0);
    n.version = (const char *)(r["version"] | "");
    nodes.push_back(n);
  }
  for (JsonObjectConst r : doc["guests"].as<JsonArrayConst>()) {
    GuestInfo g;
    g.hostIdx = r["h"] | 0;
    g.vmid = r["vmid"] | 0;
    g.name = (const char *)(r["name"] | "?");
    g.isLxc = r["lxc"] | false;
    g.running = r["running"] | false;
    g.node = (const char *)(r["node"] | "");
    g.cpu = r["cpu"] | 0.0f;
    g.memUsed = (uint64_t)(r["mem"] | 0.0);
    g.memMax = (uint64_t)(r["maxmem"] | 0.0);
    g.uptimeS = (uint32_t)(r["uptime"] | 0.0);
    g.isTemplate = r["template"] | false;
    g.ip = (const char *)(r["ip"] | "");
    guests.push_back(g);
  }
  return true;
}

String version(const char *json) {
  JsonDocument doc;
  if (deserializeJson(doc, json)) return "";
  return String((const char *)(doc["data"]["version"] | ""));
}

String lxcIp(const char *json, const String &preferPrefix) {
  JsonDocument doc;
  if (deserializeJson(doc, json)) return "";
  IpPick p; p.prefix = preferPrefix;
  for (JsonObjectConst i : doc["data"].as<JsonArrayConst>()) {
    if (!strcmp(i["name"] | "", "lo")) continue;
    String ip = stripPrefixLen(i["inet"] | "");
    p.add(ip.c_str());
  }
  return p.result();
}

String agentIp(const char *json, const String &preferPrefix) {
  JsonDocument filter;
  filter["data"]["result"][0]["name"] = true;
  filter["data"]["result"][0]["ip-addresses"][0]["ip-address"] = true;
  filter["data"]["result"][0]["ip-addresses"][0]["ip-address-type"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, json, DeserializationOption::Filter(filter))) return "";
  IpPick p; p.prefix = preferPrefix;
  for (JsonObjectConst i : doc["data"]["result"].as<JsonArrayConst>()) {
    if (!strcmp(i["name"] | "", "lo")) continue;
    for (JsonObjectConst a : i["ip-addresses"].as<JsonArrayConst>()) {
      if (strcmp(a["ip-address-type"] | "", "ipv4")) continue;
      p.add(a["ip-address"] | "");
    }
  }
  return p.result();
}

String subnetPrefix(const String &url) {
  int s = url.indexOf("://");
  String h = s >= 0 ? url.substring(s + 3) : url;
  int colon = h.indexOf(':'); if (colon >= 0) h = h.substring(0, colon);
  int slash = h.indexOf('/'); if (slash >= 0) h = h.substring(0, slash);
  int dot = h.lastIndexOf('.');
  if (dot < 0) return "";
  // nur bei IPv4-Adressen (Ziffern und Punkte)
  for (unsigned i = 0; i < h.length(); i++) if (!isdigit((unsigned char)h[i]) && h[i] != '.') return "";
  return h.substring(0, dot + 1);
}

} // namespace pveparse
