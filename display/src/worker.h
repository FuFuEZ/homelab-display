#pragma once
// Ein einziger Hintergrund-Task (Kern 0) für alle Netzwerk-Abfragen, nacheinander:
// Proxmox -> Dienst-Checks -> Internet. Spart RAM (nur ein Stack, nie zwei HTTPS-Verbindungen
// gleichzeitig) – wichtig, weil der ESP32 ohne PSRAM für HTTPS ca. 45 KB am Stück braucht.
namespace worker {
  void begin();
  void wake();     // sofort eine neue Runde starten (z. B. nach Konfig-Änderung)
}
