#pragma once
#include <Arduino.h>
#include <functional>
#include "app_state.h"

namespace ui {
  void begin();
  void showBoot(const char *status);
  void showWifiSetup();
  void showHome();
  void showSaver();
  void showStart();           // Bildschirmschoner, falls aktiviert, sonst Dashboard
  void update();                    // regelmäßig aufrufen (aktualisiert Uhr und Daten)
  void startCalibration(std::function<void()> done = nullptr);
  void toast(const String &text);
  void rebuildHome();               // nach Änderung der Kachel-Aufteilung (home.pages)

  // Wird bei bestätigter Aktion (Starten/Neustart) aufgerufen. Ab Phase 5 -> Proxmox-API.
  void onGuestAction(std::function<void(uint16_t vmid, GuestAction action, const String &name)> cb);
}
