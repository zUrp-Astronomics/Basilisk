/* The simulated ESP-IDF of test_store (sim/test/test_store.c): the FreeRTOS queues, those of test_store's fake. */
#ifndef SIM_IDF_QUEUE_H
#define SIM_IDF_QUEUE_H

#include "freertos/FreeRTOS.h"

typedef struct sim_queue *QueueHandle_t;

QueueHandle_t xQueueCreate(UBaseType_t len, UBaseType_t size);
BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait);
BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait);

#endif
