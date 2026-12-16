#include "demo.h"
#include "app_state.h"
#include "eventlog.h"
#include <time.h>

static bool s_trouble = false;
static uint32_t s_lastSwitch = 0;
static uint32_t s_lastTick = 0;

static float wiggle(float base, float amp) { return base + (random(-1000, 1000) / 1000.0f) * amp; }

static String hhmm(time_t t) {
  if (t < 1700000000) return "--:--";
  struct tm tmv; localtime_r(&t, &tmv);
  char b[8]; strftime(b, sizeof(b), "%H:%M", &tmv);
  return b;
}

static void build() {
  AppState &s = g_state;
  s.demo = true;

  if (s.nodes.empty()) {
    NodeInfo n;
    n.name = "pve"; n.online = true; n.version = "9.2.4";
    n.memTotal = 16.6e9; n.diskTotal = 512e9;
    s.nodes.push_back(n);
  }
  NodeInfo &n = s.nodes[0];
  n.cpu = constrain(wiggle(0.16f, 0.06f), 0.01f, 1.0f);
  n.memUsed = (uint64_t)(n.memTotal * constrain(wiggle(s_trouble ? 0.58f : 0.71f, 0.02f), 0.0f, 1.0f));
  n.diskUsed = (uint64_t)(n.diskTotal * 0.41f);
  n.uptimeS = 12 * 86400 + millis() / 1000;

  s.guests.clear();
  auto g = [&](uint16_t id, const char *name, bool lxc, const char *ip, uint64_t memMB) {
    GuestInfo x; x.vmid = id; x.name = name; x.isLxc = lxc; x.running = true; x.ip = ip;
    x.health = Health::Ok; x.memMax = memMB * 1024ULL * 1024ULL; x.memUsed = x.memMax * 0.55;
    s.guests.push_back(x);
  };
  g(100, "HAOS", false, "192.168.178.75", 4096);
  g(101, "NPM", true, "192.168.178.76", 1024);
  g(102, "Cloudflared", true, "192.168.178.79", 512);
  g(103, "AdGuard", true, "192.168.178.37", 512);
  g(200, "ATM10", true, "192.168.178.86", 6144);

  s.services.clear();
  auto sv = [&](const char *name, const char *target, uint16_t ms) {
    ServiceInfo x; x.name = name; x.target = target; x.health = Health::Ok; x.responseMs = ms;
    s.services.push_back(x);
  };
  sv("HAOS Web", "192.168.178.75:8123", 38);
  sv("NPM Admin", "192.168.178.76:81", 12);
  sv("NPM Proxy", "192.168.178.76:80", 9);
  sv("Cloudflare Tunnel", "ha.tamaragha.de", 140);
  sv("AdGuard DNS", "192.168.178.37:53", 4);
  sv("AdGuard Web", "192.168.178.37:80", 11);
  sv("Minecraft", "192.168.178.86:25565", 21);

  s.net.online = true;
  s.net.health = Health::Ok;
  s.net.latencyMs = wiggle(14, 2);
  s.net.jitterMs = wiggle(1.5f, 0.5f);
  s.net.lossPct = 0;
  s.net.downMbit = wiggle(s_trouble ? 248 : 250, 3);
  s.net.upMbit = wiggle(48, 2);
  s.net.extIp = "203.0.113.42";

  s.problems.clear();
  if (s_trouble) {
    time_t now = time(nullptr);
    GuestInfo &atm = s.guests[4];
    atm.running = false; atm.health = Health::Error; atm.problem = "Gestoppt"; atm.memUsed = 0;
    s.services[6].health = Health::Error; s.services[6].problem = "Gast gestoppt"; s.services[6].responseMs = 0;

    GuestInfo &ha = s.guests[0];
    ha.health = Health::Warn; ha.problem = ":8123 antwortet nicht";
    s.services[0].health = Health::Warn; s.services[0].problem = "Timeout 5 s"; s.services[0].responseMs = 0;

    Problem p1;
    p1.severity = Health::Error; p1.title = "ATM10"; p1.kind = "LXC 200";
    p1.message = "Gestoppt seit " + hhmm(now - 44 * 60); p1.detail = "192.168.178.86";
    p1.vmid = 200; p1.action = GuestAction::Start;
    Problem p2;
    p2.severity = Health::Warn; p2.title = "HAOS"; p2.kind = "VM 100 · läuft";
    p2.message = ":8123 antwortet nicht · seit " + hhmm(now - 11 * 60);
    p2.detail = "192.168.178.75 · Timeout 5 s";
    p2.vmid = 100; p2.action = GuestAction::Reboot;
    s.problems.push_back(p1);
    s.problems.push_back(p2);
  }
  s.lastCheckEpoch = time(nullptr);
  s.revision++;
}

namespace demo {

void begin() {
  randomSeed(esp_random());
  s_lastSwitch = millis();
  build();
}

void loop() {
  if (millis() - s_lastSwitch > 45000) {
    s_lastSwitch = millis();
    s_trouble = !s_trouble;
    if (s_trouble) {
      eventlog::add(Health::Error, "Demo: ATM10 (LXC 200) gestoppt");
      eventlog::add(Health::Warn, "Demo: HAOS :8123 antwortet nicht");
    } else {
      eventlog::add(Health::Ok, "Demo: alle Probleme behoben");
    }
    build();
  } else if (millis() - s_lastTick > 5000) {
    s_lastTick = millis();
    build();
  }
}

} // namespace demo
