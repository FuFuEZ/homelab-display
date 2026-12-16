#pragma once
// Dienst-Checks ("Ports"): HTTP, HTTPS, TCP, DNS, Minecraft.
// Laufen als eigener Task auf Kern 0, Ergebnisse holt der Haupt-Task mit take() ab.
#include <Arduino.h>
#include <vector>
#include "app_state.h"

struct CheckResult {
  bool done = false;        // mindestens einmal geprüft
  bool ok = false;          // letzter Versuch erfolgreich
  bool skipped = false;     // nicht geprüft (Gast aus / keine IP)
  String skipReason;
  uint8_t fails = 0;        // Fehlversuche nacheinander
  uint16_t ms = 0;
  String error;
  String extra;             // z. B. "3/20 Spieler"
  String target;            // tatsächlich geprüfte Adresse
  uint32_t failSince = 0;   // Unixzeit des ersten Fehlversuchs
};

namespace checks {
  void begin();
  void configChanged();                                   // Haupt-Task
  void publishGuests(const std::vector<GuestInfo> &g);    // Haupt-Task: IPs/Status für den Check-Task
  bool take(std::vector<CheckResult> &out);               // Haupt-Task: true = neue Ergebnisse
  void runNow();                                          // Worker-Task: alle Checks einmal ausführen

  // DNS-Abfrage (Typ A) direkt an einen Server, ohne Cache
  bool dnsQuery(const String &server, uint16_t port, const String &name, uint16_t &ms, String &err);
  // für Tests: Spieler aus einer Minecraft-Status-Antwort lesen ("online/max"), sonst ""
  String parsePlayers(const char *json);
}
