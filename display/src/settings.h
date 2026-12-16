#pragma once
#include <Arduino.h>
#include <vector>
#include <map>

struct HostCfg {
  String name = "pve";
  String url = "https://192.168.178.69:8006";
  String tokenId = "dashboard@pve!display";
  String tokenSecret = "";
  bool enabled = true;
};

struct HaEntityCfg {
  String id;
  String name;         // leer = Name aus Home Assistant
  String icon;         // leer = automatisch nach Gerätetyp, sonst z. B. "light", "plug", "tv"
};

// Ein Dienst-Check ("Port"). host leer + vmid gesetzt -> IP des Gasts aus Proxmox wird benutzt.
struct ServiceCfg {
  String name;
  uint16_t vmid = 0;
  String host;
  String type = "http";          // http | https | tcp | dns | minecraft
  uint16_t port = 80;
  String path = "/";             // http/https
  String query = "google.com";   // dns
  bool enabled = true;
};

// Alle Einstellungen. Gespeichert als /config.json im LittleFS (+ Backup auf SD).
// Unbekannte Felder (z. B. "hosts", "services" für spätere Phasen) bleiben beim Speichern erhalten.
struct Settings {
  String hostname = "homelab-display";
  String webPassword = "homelab";
  String timezone = "CET-1CEST,M3.5.0,M10.5.0/3";
  String ntpServer = "fritz.box";

  // Netzwerk: leer = automatisch (DHCP), sonst feste IP
  String staticIp = "";
  String gateway = "192.168.178.1";
  String subnet = "255.255.255.0";
  String dns = "192.168.178.1";

  // Display
  uint8_t rotation = 1;          // 1 = quer, 3 = quer um 180° gedreht
  bool autoDim = true;
  uint8_t brightnessMin = 25;    // 0..255
  uint8_t brightnessMax = 255;
  uint16_t ldrBright = 20;       // Rohwert <= hell  -> brightnessMax
  uint16_t ldrDark = 400;        // Rohwert >= dunkel -> brightnessMin
  uint16_t alarmBoostS = 15;     // bei neuem Alarm kurz volle Helligkeit

  // LED
  bool ledEnabled = true;
  uint8_t ledBrightness = 60;    // 0..255

  // Touch-Kalibrierung (Rohwerte bei Bildschirmrand 0 bzw. 320/240)
  bool touchCalibrated = false;
  bool touchSwapXY = false;
  int16_t touchX0 = 300, touchX1 = 3800;
  int16_t touchY0 = 300, touchY1 = 3800;

  // Datenquelle
  bool demoMode = true;          // Testdaten, solange kein Proxmox-Host mit Token eingetragen ist
  uint16_t pollIntervalS = 10;

  // Proxmox
  std::vector<HostCfg> hosts;               // mehrere Server möglich
  std::vector<uint16_t> ignoreVmids;        // Gäste, die absichtlich aus sein dürfen
  std::map<uint16_t, String> ipOverrides;   // feste IP-Anzeige, z. B. für VMs ohne Guest Agent

  // Dienst-Checks
  std::vector<ServiceCfg> services;
  bool servicesSeeded = false;              // Startliste schon einmal angelegt?
  uint8_t failThreshold = 2;                // so viele Fehlversuche nacheinander bis "gestört"

  // Display-Bridge (empfohlen): übernimmt HTTPS zu Proxmox, HTTPS- und Minecraft-Checks
  String bridgeUrl = "";                    // z. B. http://192.168.178.90:8088 (leer = direkt)
  String bridgeKey = "";

  // Bildschirmschoner + Wetter
  bool saverEnabled = true;
  uint16_t saverTimeoutS = 120;             // ohne Berührung zurück zum Bildschirmschoner
  String weatherName = "Lüdenscheid";
  float weatherLat = 51.2198f, weatherLon = 7.6273f;

  // Kalender (iCal-Links, werden über die Bridge abgeholt)
  std::vector<String> calendarUrls;
  uint8_t calendarDays = 7;

  // Home Assistant (Steuerseite)
  String haUrl = "http://192.168.178.75:8123";
  String haToken = "";
  std::vector<HaEntityCfg> haEntities;

  // Bambu Lab 3D-Drucker (über die Bridge, lokales MQTT)
  String bambuName = "3D-Drucker";
  String bambuHost, bambuSerial, bambuCode;   // IP, Seriennummer, LAN-Zugangscode

  // Startseite: Kacheln pro Seite (max. 4 Seiten à 6 Kacheln)
  // Kennungen: pve, guests, ha, net, events, system, bambu, calendar, weather
  std::vector<std::vector<String>> homePages = {{"pve", "guests", "ha", "net", "events", "bambu"}, {"system"}};

  // Wake-on-LAN für den Proxmox-Server
  bool wolEnabled = false;       // automatisch wecken, wenn der Server aus ist
  String wolMac;                 // leer = wird über die Bridge automatisch erkannt und gespeichert
  String wolHost;                // leer = Adresse des ersten Proxmox-Hosts
  uint16_t wolPort = 8006;       // dieser Port zeigt "Server an"
  uint8_t wolAfterMin = 3;       // so lange nicht erreichbar -> wecken
  uint8_t wolRepeatMin = 10;     // danach erneut versuchen (max. 6 Versuche)

  // PC-Deck (Stream-Deck-Ersatz): der Deck-Agent auf dem PC verbindet sich hierher
  bool deckEnabled = true;
  bool deckAutoShow = true;      // PC an (Agent verbunden) → Display zeigt das PC-Deck statt Startseite/Bildschirmschoner
  uint16_t deckPort = 7777;
  String deckKey;                // muss im Agent identisch sein
  String deckPcMac, deckPcName;  // vom Agent gemeldet (für Wake-on-LAN des PCs)

  // Internet
  bool netEnabled = true;
  std::vector<String> pingTargets = {"1.1.1.1", "8.8.8.8"};
  String fritzbox = "192.168.178.1";        // FritzBox für UPnP-Statusdaten (leer = aus)
  String dnsTestName = "cloudflare.com";
  uint16_t warnLatencyMs = 80;
  uint8_t warnLossPct = 10;
};

extern Settings g_settings;

namespace settings {
  void begin();                         // LittleFS + SD mounten, Konfig laden
  bool save();                          // in LittleFS (+ SD-Backup) speichern
  String toJson(bool pretty = true);    // komplette Konfig (inkl. unbekannter Felder)
  bool fromJson(const String &json, String &error);  // prüfen + übernehmen (speichert nicht)
  bool sdMounted();
  uint64_t sdTotalMB();
  uint64_t sdUsedMB();
}
