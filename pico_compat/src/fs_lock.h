// WORKAROUND(W8): patrz projekt.md, „WAŻNE: obejścia do usunięcia” (LittleFS z wielu zadań w arduino-pico 6.4.0).
// fs_lock.h – wspólna blokada dostępu do LittleFS (arduino-pico) z wielu zadań i obu rdzeni.
//
// LittleFS w arduino-pico nie jest zabezpieczony przed równoczesnym użyciem z kilku zadań FreeRTOS.
// Z blokady korzysta wrapper Preferences (etap 03); SpiffsCompat (etap 04) ma używać tej samej,
// żeby zapis presetów i operacje na plikach yoRadio nie nakładały się.
#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace pico_compat {

// Muteks rekurencyjny tworzony przy pierwszym użyciu.
SemaphoreHandle_t fsMutex();

// Zamyka LittleFS na czas obiektu (RAII).
class FsLock {
  public:
    FsLock() { xSemaphoreTakeRecursive(fsMutex(), portMAX_DELAY); }
    ~FsLock() { xSemaphoreGiveRecursive(fsMutex()); }
    FsLock(const FsLock&) = delete;
    FsLock& operator=(const FsLock&) = delete;
};

// Montuje LittleFS, jeśli jeszcze nie jest zamontowany (wywołanie wielokrotne jest bezpieczne).
bool fsEnsureMounted();

} // namespace pico_compat
