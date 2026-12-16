#include "tls_lock.h"

static SemaphoreHandle_t s_lock = nullptr;

namespace tls_lock {
void init() { if (!s_lock) s_lock = xSemaphoreCreateMutex(); }
void take() { if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY); }
void give() { if (s_lock) xSemaphoreGive(s_lock); }
}
