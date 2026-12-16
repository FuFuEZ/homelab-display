#pragma once
// Proxmox-Abfrage über die REST-API (API-Token, nur lesen).
// Läuft als eigener Task auf Kern 0, damit die Oberfläche beim HTTPS-Verbindungsaufbau nicht hängt.
// Die Ergebnisse übernimmt loop() im Haupt-Task in g_state.
namespace proxmox {
  void begin();
  bool loop();              // im Haupt-Loop aufrufen; true = neue Daten übernommen
  void configChanged();     // nach Änderung der Einstellungen (Haupt-Task)
  bool configured();        // mindestens ein aktiver Host mit Token
  void pollBlocking();      // Worker-Task: eine Abfrage aller Hosts
}
