// Update.h – zaślepka OTA (ESP32 Update) dla yoRadio na Pico: OTA wyłączone (ustalenie 2026-11-27, projekt.md).
// netserver.cpp kompiluje się bez zmian; wysłanie firmware/obrazu przez stronę /update zwraca błąd „OTA wyłączone”.
// Firmware i obraz plików wgrywa się przez USB (pio run -t upload / -t uploadfs).
#pragma once

#include <Arduino.h>
// arduino-pico ma własny Updater (Updater.h, obiekt Update typu UpdaterClass), który dołączają też inne biblioteki
// (np. ESPAsyncWebServer). Najpierw go dołączamy, a nazwę „Update” w kodzie yoRadio kierujemy na zaślepkę (makro
// niżej), żeby uniknąć konfliktu deklaracji i braku errorString() w UpdaterClass.
#if __has_include(<Updater.h>)
#include <Updater.h>
#endif

#ifndef UPDATE_SIZE_UNKNOWN
#define UPDATE_SIZE_UNKNOWN 0xFFFFFFFF
#endif
#ifndef U_FLASH
#define U_FLASH 0
#endif
#ifndef U_FS
#define U_FS 100
#endif
#ifndef U_SPIFFS
#define U_SPIFFS U_FS
#endif

class UpdateClassStub {
  public:
    bool begin(size_t size = UPDATE_SIZE_UNKNOWN, int command = U_FLASH, int ledPin = -1, uint8_t ledOn = LOW,
               const char* label = nullptr) {
        (void)size;
        (void)command;
        (void)ledPin;
        (void)ledOn;
        (void)label;
        return false;
    }
    size_t write(uint8_t* data, size_t len) {
        (void)data;
        (void)len;
        return 0;
    }
    bool end(bool evenIfRemaining = false) {
        (void)evenIfRemaining;
        return false;
    }
    void abort() {}
    bool hasError() { return true; }
    uint8_t getError() { return 1; }
    const char* errorString() { return "OTA wyłączone (Pico: wgrywanie przez USB)"; }
    void printError(Print& out) { out.println(errorString()); }
    bool isRunning() { return false; }
    bool isFinished() { return false; }
};

extern UpdateClassStub UpdateStub;
#define Update UpdateStub
