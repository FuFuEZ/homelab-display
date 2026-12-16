#pragma once
// Wake-on-LAN für den Proxmox-Server + direkte Erreichbarkeitsprüfung (TCP, ohne Bridge).
#include <Arduino.h>
namespace wol {
  struct Status {
    int8_t reachable = -1;      // -1 unbekannt, 0 aus/nicht erreichbar, 1 an
    uint32_t downSinceEpoch = 0;
    uint32_t lastSentEpoch = 0;
    uint8_t tries = 0;          // automatische Versuche in diesem Ausfall
    String host, mac;           // aktuell benutzte Adresse / MAC
  };
  void begin();
  void configChanged();                             // Haupt-Task
  void runNow();                                    // Worker-Task: prüft alle 20 s, weckt bei Bedarf
  void learn(const String &mac, const String &url); // Worker-Task: MAC/Adresse aus den Bridge-Daten
  bool loop();                                      // Haupt-Task: erkannte MAC speichern; true = Status geändert
  bool wakeNow();                                   // Haupt-Task: Knopf "Server aufwecken"
  bool sendMagicTo(const String &mac);              // Haupt-Task: beliebiges Gerät wecken (z. B. PC)
  int8_t reachable();
  Status status();
}
