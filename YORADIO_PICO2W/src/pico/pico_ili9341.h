// PICO (2026-12-01): Adafruit_ILI9341 z blokadą dla wielu zadań.
//
// yoRadio rysuje na ekranie z zadania ekranu (DspTask), ale polecenia do ekranu wysyła też z innych zadań: wybudzanie
// i usypianie (podświetlenie), obrót i odwrócenie kolorów z WWW, ekran ulubionych. Na ESP32 SPI.beginTransaction()
// ma blokadę magistrali, w arduino-pico nie – transmisje się przeplatały (miganie przy starcie, zawieszony ekran,
// ekran nie startuje; test 05 z jednym zadaniem działał). Ta klasa trzyma rekurencyjny muteks FreeRTOS przez cały
// czas transmisji: startWrite()..endWrite() (całe rysowanie) oraz sendCommand/setRotation/invertDisplay.
//
// Uwaga: SPI musi zostać &SPI (domyślne). Adafruit_SPITFT na RP2040 wybiera sprzęt porównaniem wskaźnika z &SPI –
// inny obiekt SPI (np. podklasa z blokadą) = transmisja do niezainicjowanego SPI1 i zawieszenie przy starcie
// (próba 2026-12-01).
#pragma once

#include <Adafruit_ILI9341.h>
#include <FreeRTOS.h>
#include <semphr.h>
#include <task.h>

class PicoILI9341 : public Adafruit_ILI9341 {
  public:
    using Adafruit_ILI9341::Adafruit_ILI9341;

    void startWrite(void) override {
        lock();
        Adafruit_ILI9341::startWrite();
    }
    void endWrite(void) override {
        Adafruit_ILI9341::endWrite();
        unlock();
    }
    void setRotation(uint8_t r) override {
        Serial.printf("[ekran] obrót %u (zadanie %s, %lu ms)\n", r, pcTaskGetName(nullptr), (unsigned long)millis());
        lock();
        Adafruit_ILI9341::setRotation(r);
        unlock();
    }
    void invertDisplay(bool i) override {
        Serial.printf("[ekran] odwrócenie kolorów %d (zadanie %s, %lu ms)\n", (int)i, pcTaskGetName(nullptr), (unsigned long)millis());
        lock();
        Adafruit_ILI9341::invertDisplay(i);
        unlock();
    }
    void sendCommand(uint8_t commandByte, const uint8_t* dataBytes = NULL, uint8_t numDataBytes = 0) {
        // Diagnostyka (2026-12-01: białe tło i miganie w yoRadio, test 05 OK): każde osobne polecenie do ekranu,
        // np. 0x10 SLPIN, 0x11 SLPOUT, 0x28 DISPOFF, 0x29 DISPON, 0x20/0x21 odwrócenie kolorów, 0x36 obrót
        Serial.printf("[ekran] polecenie 0x%02X (zadanie %s, %lu ms)\n", commandByte, pcTaskGetName(nullptr), (unsigned long)millis());
        lock();
        Adafruit_ILI9341::sendCommand(commandByte, dataBytes, numDataBytes);
        unlock();
    }

    // Publiczne dla dotyku na tym samym SPI (pico_touch.h)
    void lock() {
        if (!_mux) { _mux = xSemaphoreCreateRecursiveMutex(); } // pierwsze użycie w setup() (display.init)
        xSemaphoreTakeRecursive(_mux, portMAX_DELAY);
    }
    bool tryLock() { return _mux && xSemaphoreTakeRecursive(_mux, 0) == pdTRUE; } // bez czekania
    void unlock() { xSemaphoreGiveRecursive(_mux); }

  private:
    SemaphoreHandle_t _mux = nullptr;
};
