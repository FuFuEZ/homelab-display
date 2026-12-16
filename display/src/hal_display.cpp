#include "hal_display.h"
#include "config.h"
#include "settings.h"
#include <TFT_eSPI.h>
#include <XPT2046_Bitbang.h>
#include <lvgl.h>

static TFT_eSPI tft;
static XPT2046_Bitbang touch(PIN_TOUCH_MOSI, PIN_TOUCH_MISO, PIN_TOUCH_CLK, PIN_TOUCH_CS, SCREEN_W, SCREEN_H);

static lv_disp_draw_buf_t s_drawBuf;
static lv_color_t s_buf[SCREEN_W * 10];   // ~6 KB, ein Puffer (RAM wird für HTTPS gebraucht)
static lv_disp_drv_t s_dispDrv;
static lv_indev_drv_t s_indevDrv;

static float s_ldr = 0;
static uint8_t s_bright = 255;
static uint32_t s_boostUntil = 0;

// ---------- LVGL-Anbindung ----------

static void flushCb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *px) {
  uint32_t w = area->x2 - area->x1 + 1;
  uint32_t h = area->y2 - area->y1 + 1;
  tft.startWrite();
  tft.setAddrWindow(area->x1, area->y1, w, h);
  tft.pushColors((uint16_t *)&px->full, w * h, true);
  tft.endWrite();
  lv_disp_flush_ready(drv);
}

static bool mapTouch(uint16_t rx, uint16_t ry, int16_t &sx, int16_t &sy) {
  const Settings &s = g_settings;
  int32_t a = s.touchSwapXY ? ry : rx;   // Rohachse für Bildschirm-X
  int32_t b = s.touchSwapXY ? rx : ry;   // Rohachse für Bildschirm-Y
  if (s.touchX1 == s.touchX0 || s.touchY1 == s.touchY0) return false;
  int32_t x = (a - s.touchX0) * SCREEN_W / (s.touchX1 - s.touchX0);
  int32_t y = (b - s.touchY0) * SCREEN_H / (s.touchY1 - s.touchY0);
  sx = constrain(x, 0, SCREEN_W - 1);
  sy = constrain(y, 0, SCREEN_H - 1);
  return true;
}

static void touchCb(lv_indev_drv_t *drv, lv_indev_data_t *data) {
  uint16_t rx, ry;
  static int16_t lastX = 0, lastY = 0;
  if (hal_display::readRaw(rx, ry) && mapTouch(rx, ry, lastX, lastY)) {
    data->state = LV_INDEV_STATE_PR;
    hal_display::wake();
  } else {
    data->state = LV_INDEV_STATE_REL;
  }
  data->point.x = lastX;
  data->point.y = lastY;
}

// ---------- Hintergrundbeleuchtung ----------

static void setBacklight(uint8_t v) {
  s_bright = v;
  ledcWrite(LEDC_CH_BACKLIGHT, v);
}

static uint8_t targetBrightness() {
  const Settings &s = g_settings;
  if (millis() < s_boostUntil) return 255;
  if (!s.autoDim) return s.brightnessMax;
  // Am CYD: hell -> kleiner Rohwert, dunkel -> größerer Rohwert
  if (s.ldrDark <= s.ldrBright) return s.brightnessMax;
  float t = (s_ldr - s.ldrBright) / float(s.ldrDark - s.ldrBright);
  t = constrain(t, 0.0f, 1.0f);
  return (uint8_t)(s.brightnessMax - t * (s.brightnessMax - s.brightnessMin));
}

namespace hal_display {

void begin() {
  ledcSetup(LEDC_CH_BACKLIGHT, 5000, 8);
  ledcAttachPin(PIN_BACKLIGHT, LEDC_CH_BACKLIGHT);
  setBacklight(0);

  tft.init();
  tft.setRotation(g_settings.rotation);
  tft.fillScreen(TFT_BLACK);

  touch.begin();
  pinMode(PIN_TOUCH_IRQ, INPUT);

  analogSetPinAttenuation(PIN_LDR, ADC_0db);  // empfindlicher Bereich für den LDR
  s_ldr = analogRead(PIN_LDR);

  lv_init();
  lv_disp_draw_buf_init(&s_drawBuf, s_buf, nullptr, SCREEN_W * 10);
  lv_disp_drv_init(&s_dispDrv);
  s_dispDrv.hor_res = SCREEN_W;
  s_dispDrv.ver_res = SCREEN_H;
  s_dispDrv.flush_cb = flushCb;
  s_dispDrv.draw_buf = &s_drawBuf;
  lv_disp_drv_register(&s_dispDrv);

  lv_indev_drv_init(&s_indevDrv);
  s_indevDrv.type = LV_INDEV_TYPE_POINTER;
  s_indevDrv.read_cb = touchCb;
  lv_indev_drv_register(&s_indevDrv);

  setBacklight(g_settings.brightnessMax);
}

void loop() {
  static uint32_t last = 0;
  if (millis() - last < 200) return;
  last = millis();

  uint32_t sum = 0;
  for (int i = 0; i < 4; i++) sum += analogRead(PIN_LDR);
  s_ldr = s_ldr * 0.9f + (sum / 4.0f) * 0.1f;    // glätten

  uint8_t target = targetBrightness();
  if (target != s_bright) {
    // weich nachführen
    int step = max(1, abs((int)target - (int)s_bright) / 8);
    setBacklight(target > s_bright ? min<int>(255, s_bright + step) : max<int>(0, s_bright - step));
  }
}

void boost(uint16_t seconds) { s_boostUntil = millis() + seconds * 1000UL; }

void wake() {
  // Bei sehr dunklem Display reagiert die erste Berührung nur mit Aufhellen
  if (s_bright < 60) boost(10);
}

uint16_t ldrRaw() { return (uint16_t)s_ldr; }
uint8_t brightness() { return s_bright; }

bool readRaw(uint16_t &x, uint16_t &y) {
  TouchPoint p = touch.getTouch();
  if (p.zRaw == 0) return false;
  x = p.xRaw;
  y = p.yRaw;
  return true;
}

void applyCalibration() { /* Werte werden bei jedem Lesen direkt aus g_settings genommen */ }

void setRotation(uint8_t rot) {
  tft.setRotation(rot);
  lv_obj_invalidate(lv_scr_act());
}

} // namespace hal_display
