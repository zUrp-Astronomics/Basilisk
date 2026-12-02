/* The simulated ESP-IDF of test_store (sim/test/test_store.c): the FreeRTOS types and constants that
 * components/store/store.c reads. */
#ifndef SIM_IDF_FREERTOS_H
#define SIM_IDF_FREERTOS_H

#include <stdint.h>

typedef long BaseType_t;
typedef unsigned long UBaseType_t;
typedef uint32_t TickType_t;

#define pdFALSE           ((BaseType_t)0)
#define pdTRUE            ((BaseType_t)1)
#define pdPASS            pdTRUE
#define portMAX_DELAY     ((TickType_t)0xFFFFFFFFu)
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))

#endif
