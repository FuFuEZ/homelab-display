#pragma once
// Proxmox-Aktionen (Starten, Neustart, Herunterfahren, Stoppen) über die Display-Bridge.
#include <Arduino.h>
#include "app_state.h"
namespace guestact {
  void begin();
  bool request(uint16_t vmid, GuestAction a, const String &name);   // Haupt-Task; false = keine Bridge
  void runNow();                                                    // Worker-Task
  bool loop();                                                      // Haupt-Task: Ergebnis melden
  const char *verb(GuestAction a);                                  // "starten", "neu starten", ...

  // Übergangszustand nach einer Aktion (Haupt-Task): solange keine Fehler melden
  bool busy(uint16_t vmid, String *label = nullptr);
  bool anyBusy();
  void observe(uint16_t vmid, bool running, bool checksOk);         // nach jeder Auswertung aufrufen
}
