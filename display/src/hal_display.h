#pragma once
#include <Arduino.h>

namespace hal_display {
  void begin();                    // TFT, LVGL, Touch, Hintergrundbeleuchtung
  void loop();                     // Auto-Dimmen (regelmäßig aufrufen)
  void boost(uint16_t seconds);    // kurz volle Helligkeit (z. B. bei neuem Alarm)
  void wake();                     // Berührung: Helligkeit sofort normal
  uint16_t ldrRaw();               // geglätteter Lichtsensor-Rohwert
  uint8_t brightness();            // aktuelle Helligkeit 0..255

  // Touch-Rohdaten für die Kalibrierung
  bool readRaw(uint16_t &x, uint16_t &y);
  void applyCalibration();         // nach Änderung der Kalibrierwerte
  void setRotation(uint8_t rot);
}
