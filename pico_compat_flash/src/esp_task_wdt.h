// esp_task_wdt.h – atrapa watchdoga zadań ESP-IDF. RP2350 ma tylko watchdog całego układu
// (rp2040.wdt_begin / wdt_reset), więc funkcje nic nie robią.
#pragma once
#include "esp_compat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static inline esp_err_t esp_task_wdt_add(TaskHandle_t task) {
    (void)task;
    return ESP_OK;
}
static inline esp_err_t esp_task_wdt_delete(TaskHandle_t task) {
    (void)task;
    return ESP_OK;
}
static inline esp_err_t esp_task_wdt_reset(void) {
    return ESP_OK;
}
