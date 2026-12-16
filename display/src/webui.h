#pragma once
#include <functional>

// Weboberfläche auf Port 80 (Benutzer "admin", Passwort = webPassword aus der Konfiguration):
// Status, Konfiguration (JSON), Firmware-Update, Neustart, Touch-Kalibrierung, WLAN zurücksetzen.
namespace webui {
  void begin(std::function<void()> onCalibrate, std::function<void()> onConfigChanged);
  void loop();
}
