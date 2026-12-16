#include "hal_led.h"
#include "config.h"
#include "settings.h"
#include "hal_display.h"

static Health s_status = Health::Unknown;

// LED ist active low -> Tastgrad invertieren
static void rgb(uint8_t r, uint8_t g, uint8_t b) {
  ledcWrite(LEDC_CH_R, 255 - r);
  ledcWrite(LEDC_CH_G, 255 - g);
  ledcWrite(LEDC_CH_B, 255 - b);
}

namespace hal_led {

void begin() {
  ledcSetup(LEDC_CH_R, 5000, 8); ledcAttachPin(PIN_LED_R, LEDC_CH_R);
  ledcSetup(LEDC_CH_G, 5000, 8); ledcAttachPin(PIN_LED_G, LEDC_CH_G);
  ledcSetup(LEDC_CH_B, 5000, 8); ledcAttachPin(PIN_LED_B, LEDC_CH_B);
  rgb(0, 0, 0);
}

void setStatus(Health h) { s_status = h; }

void loop() {
  static uint32_t last = 0;
  if (millis() - last < 50) return;
  last = millis();

  if (!g_settings.ledEnabled) { rgb(0, 0, 0); return; }
  // LED nachts mit dem Display mitdimmen
  float scale = g_settings.ledBrightness / 255.0f * max(0.15f, hal_display::brightness() / 255.0f);
  auto lv = [&](uint8_t v) { return (uint8_t)(v * scale); };

  switch (s_status) {
    case Health::Error: {
      bool on = (millis() / 500) % 2 == 0;
      rgb(on ? lv(255) : 0, 0, 0);
      break;
    }
    case Health::Warn:
      rgb(lv(255), lv(110), 0);
      break;
    default:
      rgb(0, 0, 0);  // alles OK oder unbekannt: LED aus
  }
}

} // namespace hal_led
