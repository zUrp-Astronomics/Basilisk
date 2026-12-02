/* The simulated ESP-IDF of test_store (sim/test/test_store.c): task creation, that of test_store's fake. */
#ifndef SIM_IDF_TASK_H
#define SIM_IDF_TASK_H

#include "freertos/FreeRTOS.h"

typedef void *TaskHandle_t;
typedef void (*TaskFunction_t)(void *);

BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char *name, uint32_t stack, void *arg, UBaseType_t prio,
                                   TaskHandle_t *handle, BaseType_t core);

#endif
