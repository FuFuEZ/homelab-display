#pragma once
// Führt Proxmox-Status und Dienst-Checks zu einem Gesamtbild zusammen (g_state):
// Gast läuft + Check fehlgeschlagen -> gelb ("läuft, aber nicht erreichbar").
namespace status {
  void merge();          // nach neuen Proxmox-Daten oder neuen Check-Ergebnissen aufrufen
  bool loop();           // holt neue Check-Ergebnisse ab; true = es wurde neu zusammengeführt
}
