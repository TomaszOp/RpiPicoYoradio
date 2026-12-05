// fs_lock.cpp – blokada LittleFS i montowanie (patrz fs_lock.h).
#include "fs_lock.h"

#include <LittleFS.h>

#include "freertos_compat.h"

namespace pico_compat {

static SemaphoreHandle_t s_fsMutex = nullptr;
static portMUX_TYPE s_createMux = portMUX_INITIALIZER_UNLOCKED;

SemaphoreHandle_t fsMutex() {
    if (s_fsMutex == nullptr) {
        // Utworzenie poza sekcją krytyczną (alokacja), przypisanie pod sekcją, żeby dwa zadania nie utworzyły dwóch muteksów.
        SemaphoreHandle_t m = xSemaphoreCreateRecursiveMutex();
        portENTER_CRITICAL(&s_createMux);
        if (s_fsMutex == nullptr) {
            s_fsMutex = m;
            m = nullptr;
        }
        portEXIT_CRITICAL(&s_createMux);
        if (m) { vSemaphoreDelete(m); }
    }
    return s_fsMutex;
}

bool fsEnsureMounted() {
    FsLock lock;
    // LittleFS.begin() zwraca true od razu, gdy system plików jest już zamontowany.
    // Przy pierwszym starcie (pusty obszar) arduino-pico formatuje go automatycznie.
    return LittleFS.begin();
}

} // namespace pico_compat
