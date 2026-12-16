#pragma once
// Zentrales Datenmodell. Die Datenquellen (Phase 1: Demo, ab Phase 2: Proxmox, Checks, FritzBox)
// schreiben hier hinein, die Oberfläche liest nur daraus.
#include <Arduino.h>
#include <vector>
#include <math.h>

enum class Health : uint8_t { Unknown = 0, Ok, Warn, Error };

enum class GuestAction : uint8_t { None = 0, Start, Reboot, Shutdown, Stop };

struct NodeInfo {
  String name;
  uint8_t hostIdx = 0;
  bool online = false;
  float cpu = 0;                 // 0..1
  uint64_t memUsed = 0, memTotal = 0;
  uint64_t diskUsed = 0, diskTotal = 0;
  uint32_t uptimeS = 0;
  String version;
};

struct GuestInfo {
  uint16_t vmid = 0;
  String name;
  bool isLxc = true;
  bool running = false;
  String ip;
  Health health = Health::Unknown;
  String problem;                // leer = OK
  uint64_t memUsed = 0, memMax = 0;
  float cpu = 0;                 // 0..1
  uint32_t uptimeS = 0;
  String node;                   // Proxmox-Node, auf dem der Gast läuft
  bool isTemplate = false;
  uint8_t hostIdx = 0;           // Index in g_settings.hosts
  Health baseHealth = Health::Unknown;   // Status nur aus Proxmox (ohne Dienst-Checks)
  String baseProblem;
  String ports;                  // Kurzfassung der Checks, z. B. ":8123 ✓  :81 ✓"
  String busy;                   // laufende Aktion vom Display, z. B. "wird neu gestartet ..." (leer = keine)
};

struct ServiceInfo {
  String name;                   // z. B. "HAOS Web"
  String target;                 // z. B. "192.168.178.75:8123"
  Health health = Health::Unknown;
  uint16_t responseMs = 0;
  String problem;
  String type;                   // http/https/tcp/dns/minecraft
  uint16_t port = 0;
  uint16_t vmid = 0;             // zugeordneter Gast (0 = keiner)
  String extra;                  // z. B. "3/20 Spieler"
  uint32_t sinceEpoch = 0;       // seit wann gestört
};

struct PingTarget {
  String host;
  bool ok = false;
  float ms = 0;
};

struct InternetInfo {
  Health health = Health::Unknown;
  bool online = false;
  bool gatewayOk = false;
  bool dnsOk = false;
  String diag;                     // Klartext-Diagnose, z. B. "FritzBox erreichbar, Internet nicht"
  float latencyMs = 0;
  float jitterMs = 0;
  float lossPct = 0;
  std::vector<PingTarget> targets; // Gateway + Ping-Ziele
  // FritzBox (UPnP)
  bool fritzOk = false;
  float downMbit = 0, upMbit = 0;  // aktueller Durchsatz
  float syncDownMbit = 0, syncUpMbit = 0;
  uint32_t wanUptimeS = 0;
  String extIp;
  // Verlauf / Statistik
  std::vector<int16_t> history;    // Latenz je 30 s, letzte 60 min (-1 = Ausfall, -2 = keine Daten)
  float avail24h = -1, avail7d = -1;   // Prozent, -1 = noch keine Daten
  uint32_t offlineSince = 0;
  uint16_t outagesToday = 0;
};

struct Problem {
  Health severity = Health::Warn;
  String title;                  // "ATM10"
  String kind;                   // "LXC 200" / "VM · läuft"
  String message;                // "Gestoppt seit 17:58"
  String detail;                 // "192.168.178.86"
  uint16_t vmid = 0;
  GuestAction action = GuestAction::None;
};

struct WeatherDay {
  String day;          // "Sa"
  int16_t code = 0;    // WMO-Wettercode
  int16_t tmax = 0, tmin = 0;
  uint8_t rain = 0;    // Regenwahrscheinlichkeit %
};

struct WeatherInfo {
  bool ok = false;
  String error;
  float temp = 0;
  int16_t code = 0;
  bool isDay = true;
  String text;
  std::vector<WeatherDay> days;   // [0] = heute
  uint32_t fetchedEpoch = 0;
};

struct CalEvent {
  uint32_t start = 0, end = 0;   // Unixzeit
  bool allDay = false;
  String title;
};

struct CalendarInfo {
  bool ok = false;
  String error;
  std::vector<CalEvent> events;  // sortiert, ab heute
  uint32_t fetchedEpoch = 0;
};

struct HaEntity {
  String id;           // z. B. light.kueche
  String name;
  String domain;       // light, switch, scene, cover, ...
  String state;        // on/off/open/closed/locked/... oder "unavailable"
  bool pending = false;   // Aktion gesendet, warte auf Bestätigung
  String icon;            // Symbol aus der Weboberfläche (leer = automatisch)
  // nur Thermostate (climate)
  float curTemp = NAN, target = NAN;
  float tmin = 5, tmax = 30, step = 0.5f;
  String hvacAction;      // heating / cooling / idle / off
  String modes;           // z. B. "off,auto,heat"
};

struct HaInfo {
  bool configured = false;
  bool ok = false;
  String error;
  std::vector<HaEntity> entities;
};

struct BambuInfo {
  bool configured = false;
  bool ok = false;
  String error;
  String state;          // IDLE, PREPARE, RUNNING, PAUSE, FINISH, FAILED
  String stateText;      // Bereit, Druckt, ...
  uint8_t progress = 0;  // %
  uint16_t remainingMin = 0;
  String file;
  uint16_t layer = 0, layers = 0;
  float nozzle = 0, nozzleTarget = 0, bed = 0, bedTarget = 0;
  uint8_t speed = 2;     // 1 leise, 2 normal, 3 sport, 4 turbo
  uint32_t printError = 0;
  uint8_t hms = 0;       // Anzahl Hinweise/Warnungen am Drucker
  uint32_t fetchedEpoch = 0;
};

struct AppState {
  std::vector<NodeInfo> nodes;
  std::vector<GuestInfo> guests;
  std::vector<ServiceInfo> services;
  InternetInfo net;
  WeatherInfo weather;
  CalendarInfo calendar;
  HaInfo ha;
  BambuInfo bambu;
  std::vector<Problem> problems;
  std::vector<Problem> pveProblems;   // Probleme nur aus Proxmox (Basis für die Zusammenführung)
  uint32_t lastCheckEpoch = 0;   // Unixzeit der letzten Prüfung
  uint32_t revision = 0;         // wird bei jeder Änderung erhöht
  bool demo = false;

  Health overall() const {
    Health h = Health::Ok;
    for (auto &p : problems) if ((uint8_t)p.severity > (uint8_t)h) h = p.severity;
    return h;
  }
};

extern AppState g_state;
