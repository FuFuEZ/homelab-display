#pragma once
// Feste Hardware-Belegung des ESP32-2432S028 (CYD2USB) und Konstanten.
// Alles, was der Nutzer ändern soll, liegt in der Konfiguration (config.json), nicht hier.

#define FW_NAME     "Homelab-Display"
#define FW_VERSION "0.11.2"

// Display
#define SCREEN_W 320
#define SCREEN_H 240
#define PIN_BACKLIGHT 21

// Touch (XPT2046, per Bitbang – eigener Bus, kollidiert nicht mit der SD-Karte)
#define PIN_TOUCH_MOSI 32
#define PIN_TOUCH_MISO 39
#define PIN_TOUCH_CLK  25
#define PIN_TOUCH_CS   33
#define PIN_TOUCH_IRQ  36

// SD-Karte (VSPI)
#define PIN_SD_CS   5
#define PIN_SD_SCK  18
#define PIN_SD_MISO 19
#define PIN_SD_MOSI 23

// RGB-LED (active low)
#define PIN_LED_R 4
#define PIN_LED_G 16
#define PIN_LED_B 17

// Lichtsensor
#define PIN_LDR 34

// BOOT-Taste: beim Einschalten gedrückt halten = Touch neu kalibrieren
#define PIN_BOOT 0

// LEDC-Kanäle
#define LEDC_CH_BACKLIGHT 0
#define LEDC_CH_R 1
#define LEDC_CH_G 2
#define LEDC_CH_B 3

// Netzwerk
#define DEFAULT_HOSTNAME   "homelab-display"
#define SETUP_AP_NAME      "Homelab-Display-Setup"
#define WEB_USER           "admin"

// Dateien
#define CONFIG_PATH    "/config.json"
#define SD_DIR         "/homelab"
#define SD_CONFIG_BAK  "/homelab/config-backup.json"
#define SD_EVENTS      "/homelab/events.csv"
