#pragma once

#include "FreeRTOS.h"

inline TaskHandle_t xTaskGetCurrentTaskHandle() { return nullptr; }
inline BaseType_t xTaskCreatePinnedToCore(void (*)(void*), const char*, uint32_t,
                                          void*, unsigned, TaskHandle_t* h, int) {
  if (h) *h = nullptr;
  return 0;
}
inline uint32_t ulTaskNotifyTake(BaseType_t, TickType_t) { return 1; }
inline BaseType_t xTaskNotifyGive(TaskHandle_t) { return pdPASS; }
