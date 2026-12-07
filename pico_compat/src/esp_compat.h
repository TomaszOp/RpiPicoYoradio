// esp_compat.h – funkcje systemowe ESP32 (ESP.*, esp_*, heap_caps_*, ps_malloc, log_*) na RP2350 (arduino-pico).
// Szczegóły: analiza_freertos_esp.md, rozdz. 3–4.
#pragma once

#include <Arduino.h>
#include <stdint.h>
#include <stdlib.h>

// ---------------------------------------------------------------------------
// Kody błędów ESP-IDF
// ---------------------------------------------------------------------------
typedef int esp_err_t;
#ifndef ESP_OK
#define ESP_OK 0
#define ESP_FAIL -1
#endif

// ---------------------------------------------------------------------------
// Wersja "frameworka ESP". yoRadio sprawdza ESP_ARDUINO_VERSION >= 3.0.0 i wtedy dołącza
// <NetworkUdp.h> (dostarczany przez pico_compat jako przekierowanie na WiFiUdp.h).
// ---------------------------------------------------------------------------
#ifndef ESP_ARDUINO_VERSION
#define ESP_ARDUINO_VERSION_MAJOR 3
#define ESP_ARDUINO_VERSION_MINOR 3
#define ESP_ARDUINO_VERSION_PATCH 7
#define ESP_ARDUINO_VERSION_VAL(major, minor, patch) (((major) << 16) | ((minor) << 8) | (patch))
#define ESP_ARDUINO_VERSION ESP_ARDUINO_VERSION_VAL(ESP_ARDUINO_VERSION_MAJOR, ESP_ARDUINO_VERSION_MINOR, ESP_ARDUINO_VERSION_PATCH)
#endif

// ---------------------------------------------------------------------------
// PSRAM i heap_caps
// Na RP2350 PSRAM jest dostępna tylko, gdy płytka definiuje RP2350_PSRAM_CS.
// Bez PSRAM ps_malloc przechodzi na zwykły malloc (jak na ESP32 bez PSRAM).
// ---------------------------------------------------------------------------
#define MALLOC_CAP_EXEC (1 << 0)
#define MALLOC_CAP_32BIT (1 << 1)
#define MALLOC_CAP_8BIT (1 << 2)
#define MALLOC_CAP_DMA (1 << 3)
#define MALLOC_CAP_SPIRAM (1 << 10)
#define MALLOC_CAP_INTERNAL (1 << 11)
#define MALLOC_CAP_DEFAULT (1 << 12)

#ifdef __cplusplus
extern "C" {
#endif

bool psramFound(void);
void* ps_malloc(size_t size);
void* ps_calloc(size_t count, size_t size);
void* ps_realloc(void* ptr, size_t size);

void* heap_caps_malloc(size_t size, uint32_t caps);
void* heap_caps_calloc(size_t count, size_t size, uint32_t caps);
void heap_caps_free(void* ptr);
size_t heap_caps_get_free_size(uint32_t caps);
size_t heap_caps_get_largest_free_block(uint32_t caps);
size_t heap_caps_get_total_size(uint32_t caps);
bool heap_caps_check_integrity_all(bool print_errors);

uint32_t esp_random(void);
int64_t esp_timer_get_time(void);
void esp_restart(void);
size_t esp_get_free_heap_size(void);

#ifdef __cplusplus
}
#endif

// ---------------------------------------------------------------------------
// Klasa ESP
// ---------------------------------------------------------------------------
#ifdef __cplusplus
class EspClass {
  public:
    void restart();

    uint32_t getHeapSize();
    uint32_t getFreeHeap();
    uint32_t getMinFreeHeap();  // najmniejsza wartość getFreeHeap() zaobserwowana od startu
    uint32_t getMaxAllocHeap(); // przybliżenie: wolna pamięć sterty (newlib nie podaje największego bloku)

    uint32_t getPsramSize();
    uint32_t getFreePsram();
    uint32_t getMinFreePsram();
    uint32_t getMaxAllocPsram();

    const char* getChipModel();
    uint8_t getChipRevision();
    uint8_t getChipCores();
    uint32_t getCpuFreqMHz();
    const char* getSdkVersion();
    uint32_t getFlashChipSize();

    // Adres MAC Wi-Fi w kolejności bajtów jak na ESP32 (bajt 0 MAC = najmłodszy bajt wyniku).
    // Na płytce bez Wi-Fi: 48 bitów z unikalnego ID pamięci flash (stałe dla danej płytki).
    uint64_t getEfuseMac();

  private:
    uint32_t _minFreeHeap = UINT32_MAX;
    uint32_t _minFreePsram = UINT32_MAX;
};

extern EspClass ESP;
#endif

// ---------------------------------------------------------------------------
// Logi w stylu arduino-esp32: log_e / log_w / log_i / log_d / log_v
// Poziom jak w ESP32: CORE_DEBUG_LEVEL 0=brak, 1=error, 2=warn, 3=info, 4=debug, 5=verbose.
// ---------------------------------------------------------------------------
#ifndef CORE_DEBUG_LEVEL
#define CORE_DEBUG_LEVEL 1
#endif

#ifdef __cplusplus
#include "serial_compat.h" // log_x przez konsolę bez blokowania
#define PICO_COMPAT_LOG(level, letter, format, ...)                                                    \
    do {                                                                                              \
        if (CORE_DEBUG_LEVEL >= (level)) {                                                            \
            picoSerial.printf("[%6lu][" letter "][%s:%d] %s(): " format "\r\n", (unsigned long)millis(), \
                          pico_compat_basename(__FILE__), __LINE__, __func__, ##__VA_ARGS__);         \
        }                                                                                             \
    } while (0)

static inline const char* pico_compat_basename(const char* path) {
    const char* p = path;
    for (const char* c = path; *c; ++c) {
        if (*c == '/' || *c == '\\') { p = c + 1; }
    }
    return p;
}

#ifndef log_e
#define log_e(format, ...) PICO_COMPAT_LOG(1, "E", format, ##__VA_ARGS__)
#define log_w(format, ...) PICO_COMPAT_LOG(2, "W", format, ##__VA_ARGS__)
#define log_i(format, ...) PICO_COMPAT_LOG(3, "I", format, ##__VA_ARGS__)
#define log_d(format, ...) PICO_COMPAT_LOG(4, "D", format, ##__VA_ARGS__)
#define log_v(format, ...) PICO_COMPAT_LOG(5, "V", format, ##__VA_ARGS__)
#endif
#endif // __cplusplus

// Czas kompilacji pico_compat (esp_compat.cpp) – do linii „Kompilacja:” w programach testowych
const char* picoCompatBuildStamp();

// ---------------------------------------------------------------------------
// Uśpienie ESP32 (esp_sleep_*) – zaślepki (ustalenie: „Deep sleep: stuby”, analiza_pozostale.md).
// yoRadio: config.cpp (sleep/deepsleep), controls.cpp (przyczyna wybudzenia). Na Pico brak głębokiego uśpienia
// z wybudzaniem pinem: esp_deep_sleep_start() zatrzymuje program (dźwięk i Wi-Fi wyłączone po stronie yoRadio).
// ---------------------------------------------------------------------------
typedef enum {
    ESP_SLEEP_WAKEUP_UNDEFINED = 0,
    ESP_SLEEP_WAKEUP_ALL,
    ESP_SLEEP_WAKEUP_EXT0,
    ESP_SLEEP_WAKEUP_EXT1,
    ESP_SLEEP_WAKEUP_TIMER,
    ESP_SLEEP_WAKEUP_TOUCHPAD,
    ESP_SLEEP_WAKEUP_ULP,
    ESP_SLEEP_WAKEUP_GPIO,
} esp_sleep_wakeup_cause_t;
typedef enum { ESP_EXT1_WAKEUP_ALL_LOW = 0, ESP_EXT1_WAKEUP_ANY_HIGH = 1, ESP_EXT1_WAKEUP_ANY_LOW = 2 } esp_sleep_ext1_wakeup_mode_t;

static inline esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause() {
    return ESP_SLEEP_WAKEUP_UNDEFINED; // zawsze zwykły start
}
// maska pinów, które wybudziły z EXT1 (yoRadio controls.cpp irWakeup(), od 2026-12-07 z IR_PIN): brak wybudzenia
static inline uint64_t esp_sleep_get_ext1_wakeup_status() {
    return 0;
}
static inline esp_err_t esp_sleep_enable_ext1_wakeup(uint64_t mask, esp_sleep_ext1_wakeup_mode_t mode) {
    (void)mask;
    (void)mode;
    return 0;
}
static inline esp_err_t esp_sleep_enable_ext0_wakeup(int gpio, int level) {
    (void)gpio;
    (void)level;
    return 0;
}
static inline esp_err_t esp_sleep_enable_timer_wakeup(uint64_t us) {
    (void)us;
    return 0;
}
void esp_deep_sleep_start(); // esp_compat.cpp: komunikat i zatrzymanie (bez powrotu)

// psramInit() z arduino-esp32: true, gdy jest PSRAM (Pico 2 W: brak; Feather RP2350: RP2350_PSRAM_CS)
static inline bool psramInit() {
#if defined(RP2350_PSRAM_CS)
    return rp2040.getPSRAMSize() > 0;
#else
    return false;
#endif
}
