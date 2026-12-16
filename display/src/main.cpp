// Homelab-Display – Phase 1
// Display + Touch, SD-Karte, Konfiguration, WLAN-Einrichtung, Web-Oberfläche, OTA,
// Status-LED, Auto-Dimmen und die Oberfläche nach Design A mit Testdaten.
#include <Arduino.h>
#include <lvgl.h>
#include "config.h"
#include "app_state.h"
#include "settings.h"
#include "eventlog.h"
#include "hal_display.h"
#include "hal_led.h"
#include "net.h"
#include "webui.h"
#include "demo.h"
#include "proxmox.h"
#include "checks.h"
#include "status.h"
#include "tls_lock.h"
#include "netmon.h"
#include "worker.h"
#include "weather.h"
#include "bambu.h"
#include "wol.h"
#include "guestact.h"
#include "calendar.h"
#include "ha.h"
#include "bridge_client.h"
#include "deck.h"
#include "ui/ui.h"

AppState g_state;

static Health s_lastOverall = Health::Ok;
static size_t s_lastProblemCount = 0;
static uint8_t s_lastRotation = 0;
static volatile bool s_calRequested = false;

static void runCalibrationBlocking() {
  bool done = false;
  ui::startCalibration([&done]() { done = true; });
  while (!done) {
    lv_timer_handler();
    delay(5);
  }
}

static void applyConfig() {
  bridge::configChanged();
  proxmox::configChanged();
  checks::configChanged();
  netmon::configChanged();
  weather::configChanged();
  bambu::configChanged();
  wol::configChanged();
  ui::rebuildHome();
  calendar::configChanged();
  ha::configChanged();
  deck::configChanged();
  worker::wake();
  status::merge();
  if (g_settings.rotation != s_lastRotation) {
    s_lastRotation = g_settings.rotation;
    hal_display::setRotation(g_settings.rotation);
  }
}

// LED + kurzes Aufhellen, wenn neue Probleme dazukommen
static void trackOverallStatus() {
  Health ov = g_state.overall();
  size_t n = g_state.problems.size();
  hal_led::setStatus(n ? ov : Health::Ok);
  if (n > s_lastProblemCount || (uint8_t)ov > (uint8_t)s_lastOverall) {
    hal_display::boost(g_settings.alarmBoostS);
  }
  s_lastOverall = ov;
  s_lastProblemCount = n;
}

void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.printf("\n%s %s\n", FW_NAME, FW_VERSION);
  pinMode(PIN_BOOT, INPUT_PULLUP);

  tls_lock::init();
  settings::begin();
  s_lastRotation = g_settings.rotation;
  hal_led::begin();
  hal_display::begin();
  ui::begin();
  ui::showBoot("Starte ...");
  {
    esp_reset_reason_t r = esp_reset_reason();
    const char *why = r == ESP_RST_POWERON ? "Strom an" : r == ESP_RST_SW ? "Neustart (Update/Web)" :
                      r == ESP_RST_PANIC ? "Absturz" : r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT ? "Watchdog (hing)" :
                      r == ESP_RST_BROWNOUT ? "Spannungseinbruch (USB-Kabel/Netzteil?)" : r == ESP_RST_EXT ? "Reset-Taste" : "unbekannt";
    bool bad = r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT || r == ESP_RST_BROWNOUT;
    eventlog::add(bad ? Health::Warn : Health::Unknown, String("Display gestartet (" FW_VERSION "), Grund: ") + why);
  }

  // Erster Start oder BOOT-Taste gedrückt -> Touch kalibrieren
  if (!g_settings.touchCalibrated || digitalRead(PIN_BOOT) == LOW) {
    runCalibrationBlocking();
  }

  ui::showBoot("Verbinde mit WLAN ...");
  net::begin([]() { ui::showWifiSetup(); });

  webui::begin(
    []() { s_calRequested = true; },
    []() { applyConfig(); });

  bridge::configChanged();
  proxmox::begin();
  checks::begin();
  netmon::begin();
  weather::begin();
  bambu::begin();
  wol::begin();
  guestact::begin();
  ui::onGuestAction([](uint16_t vmid, GuestAction a, const String &name) {
    if (guestact::request(vmid, a, name)) ui::toast(name + " wird " + (a == GuestAction::Start ? "gestartet" : a == GuestAction::Reboot ? "neu gestartet" : a == GuestAction::Shutdown ? "heruntergefahren" : "gestoppt") + " ...");
    else ui::toast("Aktionen gehen nur mit der Display-Bridge");
  });
  calendar::begin();
  ha::begin();
  deck::begin();
  worker::begin();
  if (!proxmox::configured() && g_settings.demoMode) demo::begin();

  ui::showStart();
}

void loop() {
  lv_timer_handler();
  net::loop();
  webui::loop();
  hal_display::loop();
  hal_led::loop();

  if (proxmox::configured()) {
    if (proxmox::loop()) status::merge();
    status::loop();
  } else if (g_settings.demoMode) demo::loop();
  if (netmon::loop()) status::merge();
  if (weather::loop()) g_state.revision++;
  if (bambu::loop()) g_state.revision++;
  if (wol::loop()) g_state.revision++;
  if (guestact::loop()) g_state.revision++;
  if (calendar::loop()) g_state.revision++;
  if (ha::loop()) g_state.revision++;
  if (deck::loop()) g_state.revision++;

  if (s_calRequested) {
    s_calRequested = false;
    ui::startCalibration();
  }

  trackOverallStatus();
  ui::update();
  delay(2);
}
