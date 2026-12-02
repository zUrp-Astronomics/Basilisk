/* The simulated ESP-IDF of test_store (sim/test/test_store.c): what components/store/store.c reads from nvs_flash.h;
 * the functions are those of test_store's fake. */
#ifndef SIM_IDF_NVS_FLASH_H
#define SIM_IDF_NVS_FLASH_H

#include "esp_err.h"

esp_err_t nvs_flash_init(void);
esp_err_t nvs_flash_erase(void);

#endif
