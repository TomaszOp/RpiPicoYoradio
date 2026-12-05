// serial_compat.h – konsola USB, która nie blokuje programu.
//
// Na ESP32 Serial to UART: zapis nigdy nie czeka na komputer. Na Pico Serial to USB CDC (SerialUSB), a jego
// write() czeka, aż komputer odbierze dane – przy pewnym stanie TinyUSB (wolne miejsce > 0, ale zapis 0 B)
// czeka bez końca, trzymając muteks USB. Test 11b: Pico „zawieszone” (cisza w terminalu i w głośniku) ożyło po
// zamknięciu i ponownym otwarciu terminala.
//
// SerialCompat przekazuje wszystko do ::Serial, ale zapis jest ograniczony w czasie: brak terminala (DTR) albo
// brak miejsca w buforze dłużej niż PICO_SERIAL_TX_WAIT_MS -> reszta komunikatu jest pomijana (licznik pominiętych
// bajtów wypisywany przy następnym udanym zapisie). Log sprzed podłączenia terminala (pierwsze 4 KB) jest
// zachowany i wysyłany po podłączeniu.
//
// pico_compat.h zamienia „Serial” na „picoSerial” w kodzie projektu (wymuszony nagłówek); pico_audio i pliki
// pico_compat używają picoSerial bezpośrednio, log arduino-audio-tools jest przekierowany w pico_audio.
#pragma once

#include <Arduino.h>

#ifndef PICO_SERIAL_TX_WAIT_MS
#define PICO_SERIAL_TX_WAIT_MS 20
#endif

class SerialCompat : public Stream {
  public:
    void begin(unsigned long baud = 115200);
    void end();
    explicit operator bool();

    int available() override;
    int read() override;
    int peek() override;
    void flush() override;
    int availableForWrite() override;
    size_t write(uint8_t c) override { return write(&c, 1); }
    size_t write(const uint8_t* buf, size_t len) override;
    using Print::write;

    uint32_t droppedBytes() const { return _dropped; }

  private:
    size_t rawWrite(const uint8_t* buf, size_t len);
    volatile uint32_t _dropped = 0;
    volatile uint32_t _droppedReported = 0;
};

extern SerialCompat picoSerial;
