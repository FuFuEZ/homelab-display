#pragma once
// Testdaten für Phase 1: wechselt alle 45 s zwischen "alles OK" und "2 Probleme",
// damit Startseite, Status-Anzeige, LED und Fehlerliste ohne echte Datenquellen testbar sind.
namespace demo {
  void begin();
  void loop();
}
