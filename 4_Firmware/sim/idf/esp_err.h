/* The simulated ESP-IDF of test_store (sim/test/test_store.c): what components/store/store.c reads from esp_err.h,
 * nothing else. The values are those of ESP-IDF v5.3.2 (components/esp_common/include/esp_err.h); test_store compares
 * them with its own values, written by hand. */
#ifndef SIM_IDF_ESP_ERR_H
#define SIM_IDF_ESP_ERR_H

#include <stdlib.h>

typedef int esp_err_t;

#define ESP_OK   0
#define ESP_FAIL -1

/* As ESP-IDF's: a failure stops the board. */
#define ESP_ERROR_CHECK(x)            \
    do {                              \
        if ((x) != ESP_OK) abort();   \
    } while (0)

#endif
