// serial_compat.cpp – konsola USB bez blokowania (opis w serial_compat.h)
#include "serial_compat.h"

#include <tusb.h>

#include "CoreMutex.h"
#include "USB.h"

SerialCompat picoSerial;

void SerialCompat::begin(unsigned long baud) {
    Serial.begin(baud);
}

void SerialCompat::end() {
    Serial.end();
}

SerialCompat::operator bool() {
    return (bool)Serial;
}

int SerialCompat::available() {
    return Serial.available();
}

int SerialCompat::read() {
    return Serial.read();
}

int SerialCompat::peek() {
    return Serial.peek();
}

void SerialCompat::flush() {
    Serial.flush();
}

int SerialCompat::availableForWrite() {
    return Serial.availableForWrite();
}

size_t SerialCompat::write(const uint8_t* buf, size_t len) {
    if (!len) { return 0; }
    if (!Serial) { // terminal nie podłączony (DTR): nic nie czeka na komputer
        _dropped += len;
        return len;
    }
    if (_dropped != _droppedReported && Serial.availableForWrite() >= 64) {
        uint32_t d = _dropped;
        _droppedReported = d;
        char m[80];
        int n = snprintf(m, sizeof(m), "\n[pico_compat] konsola: pominięto %lu B (terminal nie odbierał)\n", (unsigned long)d);
        CoreMutex mx(&USB.mutex, false);
        if (mx) {
            tud_cdc_write(m, (uint32_t)n);
            tud_cdc_write_flush();
        }
    }
    // Zapis bezpośrednio przez TinyUSB (jak SerialUSB::write), ale z limitem czasu: SerialUSB::write kręci się
    // bez końca, gdy tud_cdc_write() zapisuje 0 B mimo wolnego miejsca.
    size_t done = 0;
    uint32_t t0 = millis();
    while (done < len) {
        size_t w = 0;
        {
            CoreMutex m(&USB.mutex, false);
            if (!m) { break; }
            uint32_t av = tud_cdc_write_available();
            if (av > 0) { w = tud_cdc_write(buf + done, min((uint32_t)(len - done), av)); }
            tud_cdc_write_flush();
            tud_task();
        }
        done += w;
        if (w > 0) { continue; }
        if (millis() - t0 >= PICO_SERIAL_TX_WAIT_MS) { break; }
        delay(1);
    }
    if (done < len) { _dropped += len - done; }
    return len;
}
