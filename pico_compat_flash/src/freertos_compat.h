// freertos_compat.h – API FreeRTOS w wersji ESP-IDF na FreeRTOS SMP z arduino-pico (RP2350).
//
// Różnice, które ten plik wyrównuje (szczegóły: analiza_freertos_esp.md):
//  - xTaskCreatePinnedToCore / xTaskCreateUniversal / xTaskCreateStaticPinnedToCore nie istnieją
//    -> xTaskCreateAffinitySet / xTaskCreateStaticAffinitySet,
//  - numer rdzenia ESP mapowany przez YO_CORE_MAP (ESP0 -> Pico1, ESP1 -> Pico0),
//  - stos podawany w ESP-IDF w bajtach, w FreeRTOS na RP2350 w słowach (4 B) -> dzielenie przez 4,
//  - priorytety ESP (0..24) obcinane do zakresu arduino-pico (configMAX_PRIORITIES = 8 do 6.2, 32 od 6.3),
//  - xPortGetCoreID -> get_core_num(),
//  - portMUX_TYPE i portENTER_CRITICAL(&mux) / portENTER_CRITICAL_ISR(&mux) (sygnatura ESP z argumentem),
//  - IRAM_ATTR / DRAM_ATTR puste.
#pragma once

#ifndef __FREERTOS
#error "pico_compat: wymagany FreeRTOS (build_flags = -DPIO_FRAMEWORK_ARDUINO_ENABLE_FREERTOS)"
#endif

#include <Arduino.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/timers.h"
#include "pico/platform.h"

// ---------------------------------------------------------------------------
// Mapowanie rdzeni ESP32 -> RP2350.
// Na ESP32 loop() działa na rdzeniu 1, a zadania pomocnicze yoRadio na rdzeniu 0.
// Na Pico loop() i lwIP działają na rdzeniu 0, więc zadania z "ESP core 0" idą na rdzeń 1.
// Można nadpisać w build_flags, np. -DYO_CORE_MAP(c)=(c).
// ---------------------------------------------------------------------------
#ifndef YO_CORE_MAP
#define YO_CORE_MAP(c) ((c) == 0 ? 1 : 0)
#endif

// WORKAROUND(W7) (gałąź dla 8 priorytetów): patrz projekt.md, „WAŻNE: obejścia do usunięcia”.
// Najwyższy priorytet przydzielany zadaniom z kodu ESP. Priorytet configMAX_PRIORITIES-1 mają zadania
// IdleCore arduino-pico (zapis do flash), configMAX_PRIORITIES-2 zadanie lwIP.
//  - arduino-pico do 6.2 (8 priorytetów): limit 6 (jak ustalono w etapie 01; poziom lwIP),
//  - arduino-pico od 6.3 (32 priorytety): limit 29, poniżej lwIP (30). Priorytety ESP (0..24) przechodzą bez zmian;
//    loop() ma 16 (configMAX_PRIORITIES/2), na 6.1.0 miało 4.
#ifndef YO_MAX_TASK_PRIORITY
#if configMAX_PRIORITIES >= 16
#define YO_MAX_TASK_PRIORITY (configMAX_PRIORITIES - 3)
#else
#define YO_MAX_TASK_PRIORITY (configMAX_PRIORITIES - 2)
#endif
#endif

namespace pico_compat {

// Maska rdzeni dla numeru rdzenia ESP (0, 1 albo tskNO_AFFINITY / dowolna inna wartość).
static inline UBaseType_t coreMask(BaseType_t espCore) {
    if (espCore == 0 || espCore == 1) {
        return (UBaseType_t)(1u << YO_CORE_MAP(espCore));
    }
    return (UBaseType_t)((1u << configNUMBER_OF_CORES) - 1u);
}

// Stos ESP-IDF (bajty) -> głębokość FreeRTOS (słowa StackType_t).
static inline configSTACK_DEPTH_TYPE stackBytesToDepth(uint32_t bytes) {
    configSTACK_DEPTH_TYPE words = (configSTACK_DEPTH_TYPE)((bytes + sizeof(StackType_t) - 1) / sizeof(StackType_t));
    return words < configMINIMAL_STACK_SIZE ? (configSTACK_DEPTH_TYPE)configMINIMAL_STACK_SIZE : words;
}

static inline UBaseType_t clampPriority(UBaseType_t prio) {
    return prio > (UBaseType_t)YO_MAX_TASK_PRIORITY ? (UBaseType_t)YO_MAX_TASK_PRIORITY : prio;
}

} // namespace pico_compat

// ---------------------------------------------------------------------------
// Tworzenie zadań
// ---------------------------------------------------------------------------
static inline BaseType_t xTaskCreatePinnedToCore(TaskFunction_t pvTaskCode, const char* const pcName, const uint32_t usStackDepthBytes,
                                                 void* const pvParameters, UBaseType_t uxPriority, TaskHandle_t* const pvCreatedTask,
                                                 const BaseType_t xCoreID) {
    return xTaskCreateAffinitySet(pvTaskCode, pcName, pico_compat::stackBytesToDepth(usStackDepthBytes), pvParameters,
                                  pico_compat::clampPriority(uxPriority), pico_compat::coreMask(xCoreID), pvCreatedTask);
}

// Wariant z arduino-esp32 (AsyncTCP): core = -1 oznacza dowolny rdzeń.
static inline BaseType_t xTaskCreateUniversal(TaskFunction_t pxTaskCode, const char* const pcName, const uint32_t usStackDepthBytes,
                                              void* const pvParameters, UBaseType_t uxPriority, TaskHandle_t* const pxCreatedTask,
                                              const BaseType_t xCoreID) {
    return xTaskCreatePinnedToCore(pxTaskCode, pcName, usStackDepthBytes, pvParameters, uxPriority, pxCreatedTask, xCoreID);
}

// Wariant statyczny: tu NIE przeliczamy stosu. Bufor jest tablicą StackType_t o długości ulStackDepth,
// a na RP2350 StackType_t ma 4 B, więc głębokość już jest w jednostkach bufora.
static inline TaskHandle_t xTaskCreateStaticPinnedToCore(TaskFunction_t pxTaskCode, const char* const pcName, const uint32_t ulStackDepth,
                                                         void* const pvParameters, UBaseType_t uxPriority, StackType_t* const pxStackBuffer,
                                                         StaticTask_t* const pxTaskBuffer, const BaseType_t xCoreID) {
    return xTaskCreateStaticAffinitySet(pxTaskCode, pcName, (configSTACK_DEPTH_TYPE)ulStackDepth, pvParameters, pico_compat::clampPriority(uxPriority),
                                        pxStackBuffer, pxTaskBuffer, pico_compat::coreMask(xCoreID));
}

// ---------------------------------------------------------------------------
// Rdzeń bieżący
// ---------------------------------------------------------------------------
#ifndef xPortGetCoreID
#define xPortGetCoreID() ((BaseType_t)get_core_num())
#endif

// ---------------------------------------------------------------------------
// Sekcje krytyczne w stylu ESP-IDF: portENTER_CRITICAL(&mux) / portENTER_CRITICAL_ISR(&mux).
//
// Nie używamy tu FreeRTOS (vTaskEnterCriticalFromISR): przerwania GPIO w arduino-pico mają priorytet 0x80,
// wyższy niż configMAX_SYSCALL_INTERRUPT_PRIORITY (0xA0), a wołanie API FreeRTOS z takiego przerwania
// psuje planistę rdzenia (test etapu 01 na sprzęcie: rdzeń 1 przestał działać przy pierwszym przerwaniu).
// Zamiast tego, jak portMUX na ESP32: wyłączenie przerwań na bieżącym rdzeniu + sprzętowy spinlock RP2350.
// Jeden wspólny spinlock dla wszystkich muteksów, z licznikiem zagnieżdżeń per rdzeń (zagnieżdżanie różnych
// muteksów na tym samym rdzeniu jest bezpieczne). Działa z zadań i z przerwań o dowolnym priorytecie.
//
// portENTER_CRITICAL() BEZ argumentu (taskENTER_CRITICAL w FreeRTOS) zostaje przy vTaskEnterCritical().
// ---------------------------------------------------------------------------
#include "hardware/sync.h"

typedef struct {
    volatile uint32_t savedIrq;
} portMUX_TYPE;

#define portMUX_INITIALIZER_UNLOCKED {0}

namespace pico_compat {
extern spin_lock_t* muxSpinLock;   // przydzielany przy starcie (freertos_compat.cpp)
extern volatile int8_t muxOwnerCore;
extern volatile uint16_t muxDepth;

static inline void muxEnter(portMUX_TYPE* m) {
    uint32_t saved = save_and_disable_interrupts();
    int8_t core = (int8_t)get_core_num();
    if (muxOwnerCore != core) {
        spin_lock_unsafe_blocking(muxSpinLock);
        muxOwnerCore = core;
    }
    muxDepth++;
    m->savedIrq = saved;
}

static inline void muxExit(portMUX_TYPE* m) {
    uint32_t saved = m->savedIrq;
    if (--muxDepth == 0) {
        muxOwnerCore = -1;
        spin_unlock_unsafe(muxSpinLock);
    }
    restore_interrupts(saved);
}

static inline void criticalEnter() {
    vTaskEnterCritical();
}
static inline void criticalEnter(portMUX_TYPE* m) {
    muxEnter(m);
}
static inline void criticalExit() {
    vTaskExitCritical();
}
static inline void criticalExit(portMUX_TYPE* m) {
    muxExit(m);
}
} // namespace pico_compat

#undef portENTER_CRITICAL
#undef portEXIT_CRITICAL
#define portENTER_CRITICAL(...) pico_compat::criticalEnter(__VA_ARGS__)
#define portEXIT_CRITICAL(...) pico_compat::criticalExit(__VA_ARGS__)
#define portENTER_CRITICAL_ISR(mux) pico_compat::muxEnter(mux)
#define portEXIT_CRITICAL_ISR(mux) pico_compat::muxExit(mux)
#ifndef portENTER_CRITICAL_SAFE
#define portENTER_CRITICAL_SAFE(mux) pico_compat::muxEnter(mux)
#define portEXIT_CRITICAL_SAFE(mux) pico_compat::muxExit(mux)
#endif

// ---------------------------------------------------------------------------
// Atrybuty umieszczenia w pamięci (na RP2350 bez znaczenia dla zgodności)
// ---------------------------------------------------------------------------
#ifndef IRAM_ATTR
#define IRAM_ATTR
#endif
#ifndef DRAM_ATTR
#define DRAM_ATTR
#endif

// Stare nazwy typów (FreeRTOS definiuje je przy configENABLE_BACKWARD_COMPATIBILITY == 1)
#ifndef xTaskHandle
#define xTaskHandle TaskHandle_t
#endif
#ifndef xQueueHandle
#define xQueueHandle QueueHandle_t
#endif
#ifndef xSemaphoreHandle
#define xSemaphoreHandle SemaphoreHandle_t
#endif
