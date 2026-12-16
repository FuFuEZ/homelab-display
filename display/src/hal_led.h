#pragma once
#include "app_state.h"

// RGB-LED als Statusanzeige: aus = alles OK, gelb = Warnung, rot blinkend = Ausfall
namespace hal_led {
  void begin();
  void setStatus(Health h);
  void loop();
}
