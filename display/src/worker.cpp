#include "worker.h"
#include "proxmox.h"
#include "checks.h"
#include "netmon.h"
#include "weather.h"
#include "bambu.h"
#include "wol.h"
#include "guestact.h"
#include "bridge_client.h"
#include "calendar.h"
#include "ha.h"
#include "net.h"
#include "settings.h"
#include <Arduino.h>

static TaskHandle_t s_task = nullptr;

static void task(void *) {
  vTaskDelay(pdMS_TO_TICKS(1500));
  for (;;) {
    uint32_t start = millis();
    if (net::connected()) {
      guestact::runNow();        // Start/Neustart-Befehle sofort
      ha::runNow();              // zuerst: Schaltbefehle sollen schnell ankommen
      bridge::announce();        // nach dem Start: Bridge ggf. auf die passende Version bringen
      wol::runNow();             // Server direkt prüfen (für Meldung + Wake-on-LAN)
      bambu::runNow();           // schnell, die Bridge hat die Daten schon
      proxmox::pollBlocking();
      checks::runNow();
      netmon::runNow();
      weather::runNow();
      calendar::runNow();
    }
    uint32_t interval = g_settings.pollIntervalS * 1000UL;
    uint32_t took = millis() - start;
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(interval > took + 1000 ? interval - took : 1000));
  }
}

namespace worker {
void begin() { xTaskCreatePinnedToCore(task, "worker", 12288, nullptr, 1, &s_task, 0); }
void wake() { if (s_task) xTaskNotifyGive(s_task); }
}
