// Host stand-in for FreeRTOS. Task creation always fails, so every caller takes
// its single-threaded fallback and the host runs the frame on one thread.
#pragma once

#include <stdint.h>

typedef void* TaskHandle_t;
typedef int   BaseType_t;
typedef uint32_t TickType_t;

#define pdTRUE  1
#define pdFALSE 0
#define pdPASS  1
#define portMAX_DELAY 0xFFFFFFFFu
