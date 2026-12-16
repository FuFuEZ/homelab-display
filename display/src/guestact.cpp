#include "guestact.h"
#include "bridge_client.h"
#include "eventlog.h"
#include "worker.h"
#include "ui/ui.h"
#include <ArduinoJson.h>
#include <vector>
#include <map>

namespace {
struct Job { uint16_t vmid; GuestAction a; String name; bool done = false; bool ok = false; String error; };
SemaphoreHandle_t s_mux = nullptr;
std::vector<Job> s_todo, s_done;

// Übergänge (nur Haupt-Task)
struct Busy { GuestAction a; uint32_t start, until; bool sawStopped; };
std::map<uint16_t, Busy> s_busy;

const char *apiName(GuestAction a) {
  switch (a) {
    case GuestAction::Start: return "start";
    case GuestAction::Reboot: return "reboot";
    case GuestAction::Shutdown: return "shutdown";
    case GuestAction::Stop: return "stop";
    default: return "";
  }
}
}

namespace guestact {

const char *verb(GuestAction a) {
  switch (a) {
    case GuestAction::Start: return "starten";
    case GuestAction::Reboot: return "neu starten";
    case GuestAction::Shutdown: return "herunterfahren";
    case GuestAction::Stop: return "hart stoppen";
    default: return "";
  }
}

void begin() { s_mux = xSemaphoreCreateMutex(); }

bool request(uint16_t vmid, GuestAction a, const String &name) {
  if (!s_mux || !bridge::enabled() || a == GuestAction::None) return false;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  Job j; j.vmid = vmid; j.a = a; j.name = name;
  s_todo.push_back(j);
  xSemaphoreGive(s_mux);
  worker::wake();
  return true;
}

void runNow() {
  if (!s_mux) return;
  xSemaphoreTake(s_mux, portMAX_DELAY);
  std::vector<Job> jobs;
  jobs.swap(s_todo);
  xSemaphoreGive(s_mux);
  for (auto &j : jobs) {
    String body;
    int code = bridge::post("/api/v1/guest/" + String(j.vmid) + "/" + apiName(j.a), "{}", body, 15000);
    JsonDocument d;
    if (code == 200 && !deserializeJson(d, body)) {
      j.ok = d["ok"] | false;
      j.error = (const char *)(d["error"] | "");
    } else {
      j.ok = false;
      j.error = code == 404 ? String("Gast nicht gefunden") : code == 401 ? String("Falscher Bridge-Schlüssel") : String("Bridge nicht erreichbar");
    }
    j.done = true;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_done.push_back(j);
    xSemaphoreGive(s_mux);
  }
}

bool loop() {
  if (!s_mux) return false;
  std::vector<Job> done;
  if (xSemaphoreTake(s_mux, 0) == pdTRUE) {
    done.swap(s_done);
    xSemaphoreGive(s_mux);
  }
  for (auto &j : done) {
    String who = j.name + " (" + j.vmid + ")";
    if (j.ok) {
      uint32_t now = millis();
      uint32_t span = j.a == GuestAction::Reboot ? 240000UL : j.a == GuestAction::Start ? 180000UL : 300000UL;
      s_busy[j.vmid] = {j.a, now, now + span, false};
      eventlog::add(Health::Unknown, who + ": " + verb(j.a) + " – Befehl an Proxmox gesendet");
      ui::toast(who + ": Befehl gesendet");
    } else {
      eventlog::add(Health::Warn, who + " " + verb(j.a) + " fehlgeschlagen: " + j.error);
      ui::toast(who + ": " + j.error);
    }
  }
  return !done.empty();
}

bool busy(uint16_t vmid, String *label) {
  auto it = s_busy.find(vmid);
  if (it == s_busy.end()) return false;
  Busy &b = it->second;
  bool off = b.a == GuestAction::Shutdown || b.a == GuestAction::Stop;
  // Herunterfahren/Stoppen: danach gilt der Gast als "absichtlich aus", bis er wieder läuft
  if ((int32_t)(millis() - b.until) > 0 && !(off && b.sawStopped)) { s_busy.erase(it); return false; }
  if (label) {
    if (b.a == GuestAction::Reboot) *label = "wird neu gestartet ...";
    else if (b.a == GuestAction::Start) *label = "startet ...";
    else *label = b.sawStopped ? "absichtlich aus" : (b.a == GuestAction::Stop ? "wird gestoppt ..." : "fährt herunter ...");
  }
  return true;
}

bool anyBusy() {
  for (auto &kv : s_busy) {
    bool off = kv.second.a == GuestAction::Shutdown || kv.second.a == GuestAction::Stop;
    if (!off && (int32_t)(millis() - kv.second.until) <= 0) return true;
  }
  return false;
}

void observe(uint16_t vmid, bool running, bool checksOk) {
  auto it = s_busy.find(vmid);
  if (it == s_busy.end()) return;
  Busy &b = it->second;
  uint32_t el = millis() - b.start;
  if (b.a == GuestAction::Shutdown || b.a == GuestAction::Stop) {
    if (!running) b.sawStopped = true;
    else if (b.sawStopped) s_busy.erase(it);        // wurde wieder gestartet
    return;
  }
  if (!running) b.sawStopped = true;
  // fertig, sobald er läuft und alle Ports antworten (Neustart: frühestens nach 45 s)
  if (running && checksOk && el > (b.a == GuestAction::Reboot ? 45000UL : 20000UL)) s_busy.erase(it);
}

} // namespace guestact
