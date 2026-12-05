// SPIFFS.h – obiekt SPIFFS z arduino-esp32 na RP2350: system plików LittleFS z arduino-pico.
//
// Ustalenia (analiza_fs.md, rozdz. 9):
//  - klasa SpiffsCompat (obiekt SPIFFS) dziedziczy po fs::FS, więc działa wszędzie, gdzie yoRadio podaje
//    &SPIFFS jako fs::FS* (np. _SDplaylistFS) albo SPIFFS jako fs::FS& (serveStatic),
//  - begin(bool formatOnFail), totalBytes(), usedBytes() jak na ESP32,
//  - wszystkie operacje (także odczyt/zapis otwartych plików) idą przez wspólną blokadę LittleFS z fs_lock.h,
//    tę samą, której używa Preferences – bezpieczne z wielu zadań i obu rdzeni,
//  - FILE_READ/FILE_WRITE/FILE_APPEND jako napisy "r"/"w"/"a" (jak arduino-esp32),
//  - U_SPIFFS -> U_FS (stała aktualizacji systemu plików; OTA w wersji Pico nie ma).
//
// Uwaga: SD.h z arduino-pico definiuje FILE_READ/FILE_WRITE jako flagi liczbowe SdFat. Jeśli SD.h zostanie
// dołączone przed tym plikiem, otwieranie plików przez SPIFFS z FILE_* się nie skompiluje – wrapper SD (etap 09)
// musi tego unikać (nie dołączać SD.h do kodu yoRadio).
#pragma once

#include <FS.h>
#include <LittleFS.h>

#ifndef FILE_READ
#define FILE_READ "r"
#define FILE_WRITE "w"
#define FILE_APPEND "a"
#endif

#ifndef U_SPIFFS
#define U_SPIFFS 100 // = U_FS w Updater arduino-pico
#endif

class SpiffsCompat : public fs::FS {
  public:
    SpiffsCompat();

    // formatOnFail: arduino-pico formatuje pusty/uszkodzony LittleFS automatycznie przy montowaniu,
    // więc oba warianty zachowują się tak jak begin(true) na ESP32.
    bool begin(bool formatOnFail = false, const char* basePath = "/spiffs", uint8_t maxOpenFiles = 10,
               const char* partitionLabel = nullptr);
    bool format();
    void end();

    size_t totalBytes();
    size_t usedBytes();
};

extern SpiffsCompat SPIFFS;
