// pico_compat.h – nagłówek zbiorczy warstwy zgodności ESP32 -> RP2350 (arduino-pico).
//
// Dołączany wymuszenie do źródeł projektu (nie do frameworka ani bibliotek):
//   build_src_flags = -include pico_compat.h
// Dzięki temu kod yoRadio pisany pod ESP32 kompiluje się bez zmian.
#pragma once

#include <Arduino.h>

#include "freertos_compat.h"
#include "esp_compat.h"
#include "spi_wire_compat.h"
#include "wifi_compat.h" // tylko płytki z CYW43 (Pico 2 W); obiekt WiFi + configTime/getLocalTime jak na ESP32
#include "serial_compat.h"

// Konsola bez blokowania (serial_compat.h): Serial w kodzie projektu -> picoSerial
#define Serial picoSerial
