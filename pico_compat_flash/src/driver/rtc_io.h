// driver/rtc_io.h – atrapa ESP-IDF (piny RTC do wybudzania z deep sleep).
// Na RP2350 nie ma pinów RTC: żaden pin nie jest "ważny", a funkcje nic nie robią.
// Właściwe zaślepki uśpienia (esp_sleep_*) powstaną w etapie 10.
#pragma once
#include "../esp_compat.h"

typedef int gpio_num_t;

static inline bool rtc_gpio_is_valid_gpio(gpio_num_t gpio) {
    (void)gpio;
    return false;
}
static inline esp_err_t rtc_gpio_pullup_en(gpio_num_t gpio) {
    (void)gpio;
    return ESP_OK;
}
static inline esp_err_t rtc_gpio_pulldown_dis(gpio_num_t gpio) {
    (void)gpio;
    return ESP_OK;
}
static inline esp_err_t rtc_gpio_deinit(gpio_num_t gpio) {
    (void)gpio;
    return ESP_OK;
}
