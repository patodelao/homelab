#pragma once
#include <stdint.h>
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define taskENTER_CRITICAL(x) (void)(x)
#define taskEXIT_CRITICAL(x) (void)(x)

/* Los ticks, como en el reloj: CONFIG_FREERTOS_HZ=100 (un tick son 10 ms) y
 * pdMS_TO_TICKS igual al de ESP-IDF, que redondea para abajo. */
typedef uint32_t TickType_t;
#define configTICK_RATE_HZ 100
#define pdMS_TO_TICKS(ms) ((TickType_t)(((TickType_t)(ms) * (TickType_t)configTICK_RATE_HZ) / (TickType_t)1000U))
