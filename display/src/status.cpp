#include "status.h"
#include "checks.h"
#include "settings.h"
#include "eventlog.h"
#include "app_state.h"
#include "ui/ui_icons.h"
#include <time.h>
#include <map>
#include "guestact.h"

namespace {

std::vector<CheckResult> s_results;
std::vector<bool> s_wasDown;       // je Dienst: war beim letzten Mal "gestört"

String hhmm(uint32_t epoch) {
  if (epoch < 1700000000) return "";
  time_t t = epoch; struct tm tmv; localtime_r(&t, &tmv);
  char b[8]; strftime(b, sizeof(b), "%H:%M", &tmv);
  return b;
}

const char *typeLabel(const String &t) {
  if (t == "dns") return "DNS";
  if (t == "minecraft") return "Minecraft";
  if (t == "https") return "HTTPS";
  if (t == "tcp") return "TCP";
  return "HTTP";
}

// Gast zu einem Dienst finden: über vmid, sonst über die IP
GuestInfo *findGuest(const ServiceCfg &c) {
  for (auto &g : g_state.guests) {
    if (c.vmid && g.vmid == c.vmid) return &g;
  }
  if (c.host.length())
    for (auto &g : g_state.guests) if (g.ip.length() && g.ip == c.host) return &g;
  return nullptr;
}

} // namespace

namespace status {

void merge() {
  AppState &s = g_state;
  if (s.demo) return;     // Demo baut sich selbst
  const auto &cfg = g_settings.services;
  if (s_results.size() != cfg.size()) s_results.assign(cfg.size(), CheckResult());
  if (s_wasDown.size() != cfg.size()) s_wasDown.assign(cfg.size(), false);

  for (auto &g : s.guests) { g.health = g.baseHealth; g.problem = g.baseProblem; g.ports = ""; }
  std::vector<Problem> problems = s.pveProblems;
  std::vector<ServiceInfo> services;
  std::map<uint16_t, bool> s_guestChecksBad;

  for (size_t i = 0; i < cfg.size(); i++) {
    const ServiceCfg &c = cfg[i];
    const CheckResult &r = s_results[i];
    if (!c.enabled) continue;
    GuestInfo *g = findGuest(c);

    ServiceInfo si;
    si.name = c.name;
    si.type = c.type;
    si.port = c.port;
    si.vmid = g ? g->vmid : c.vmid;
    si.target = r.target.length() ? r.target : (c.host.length() ? c.host : (g ? g->ip : String("?"))) + ":" + c.port;
    si.extra = r.extra;
    si.responseMs = r.ms;

    bool guestBusy = g && g->busy.length();
    bool guestDown = g && (!g->running || g->baseHealth == Health::Error);
    bool guestUnknown = g && g->baseHealth == Health::Unknown && g->baseProblem.length();
    bool down = r.done && !r.skipped && !r.ok && r.fails >= g_settings.failThreshold;

    if (g) {   // für das Ende eines Übergangs: läuft der Gast und antworten alle Ports?
      bool okNow = r.done && !r.skipped && r.ok;
      if (!okNow) s_guestChecksBad[g->vmid] = true;
    }
    if (guestBusy) { si.health = Health::Unknown; si.problem = g->busy; down = false; }
    else if (!g && down && guestact::anyBusy()) { si.health = Health::Unknown; si.problem = "wartet – Neustart läuft"; down = false; }
    else if (guestUnknown) { si.health = Health::Unknown; si.problem = "Status unbekannt"; }
    else if (guestDown) { si.health = Health::Unknown; si.problem = "Gast aus"; down = false; }
    else if (!r.done) { si.health = Health::Unknown; si.problem = "wird geprüft ..."; }
    else if (r.skipped) { si.health = Health::Unknown; si.problem = r.skipReason; }
    else if (down) {
      si.health = Health::Warn;
      si.problem = r.error;
      si.sinceEpoch = r.failSince;
    } else {
      si.health = Health::Ok;   // einzelne Aussetzer unter der Schwelle zählen noch als OK
    }

    // Ereignisse bei Zustandswechsel
    if (down && !s_wasDown[i]) eventlog::add(Health::Warn, c.name + " antwortet nicht (" + r.error + ")");
    if (!down && s_wasDown[i] && si.health == Health::Ok) eventlog::add(Health::Ok, c.name + " wieder erreichbar");
    s_wasDown[i] = down;

    // Kurzfassung der Ports am Gast
    if (g) {
      if (g->ports.length()) g->ports += "  ";
      g->ports += String(":") + c.port + " " + (si.health == Health::Ok ? ICON_CHECK : si.health == Health::Warn ? ICON_XMARK : "–");
    }

    if (down) {
      Problem p;
      p.severity = Health::Warn;
      String since = hhmm(r.failSince);
      if (g) {
        g->health = Health::Warn;
        g->problem = String(":") + c.port + " antwortet nicht";
        p.title = g->name;
        p.kind = String(g->isLxc ? "LXC " : "VM ") + g->vmid + " · läuft";
        p.vmid = g->vmid;
        p.action = GuestAction::Reboot;
        p.message = c.name + " (:" + c.port + ") antwortet nicht" + (since.length() ? " · seit " + since : String(""));
      } else {
        p.title = c.name;
        p.kind = typeLabel(c.type);
        p.message = String("antwortet nicht") + (since.length() ? " · seit " + since : String(""));
      }
      p.detail = si.target + " · " + r.error;
      problems.push_back(p);
    }
    services.push_back(si);
  }
  // Übergänge nach Display-Aktionen beenden, sobald der Gast wieder normal läuft
  for (auto &g : s.guests) guestact::observe(g.vmid, g.running, !s_guestChecksBad.count(g.vmid));

  // Internet
  const InternetInfo &n = s.net;
  if (g_settings.netEnabled && n.health == Health::Error) {
    Problem p;
    p.severity = Health::Error;
    p.title = "Internet";
    p.kind = "offline";
    String since = hhmm(n.offlineSince);
    p.message = since.length() ? "Keine Verbindung · seit " + since : String("Keine Verbindung");
    p.detail = n.diag;
    problems.insert(problems.begin(), p);
  } else if (g_settings.netEnabled && n.health == Health::Warn) {
    Problem p;
    p.severity = Health::Warn;
    p.title = "Internet";
    p.kind = "gestört";
    if (!n.dnsOk) p.message = "DNS antwortet nicht";
    else if (n.lossPct >= g_settings.warnLossPct) p.message = String("Paketverlust ") + (int)(n.lossPct + 0.5f) + " %";
    else p.message = String("Hohe Latenz: ") + (int)(n.latencyMs + 0.5f) + " ms";
    p.detail = n.diag;
    problems.push_back(p);
  }

  s.services = std::move(services);
  s.problems = std::move(problems);
  s.revision++;
  checks::publishGuests(s.guests);
}

bool loop() {
  if (checks::take(s_results)) { merge(); return true; }
  return false;
}

} // namespace status
