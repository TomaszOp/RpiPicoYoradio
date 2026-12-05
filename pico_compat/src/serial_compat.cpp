// serial_compat.cpp – konsola USB bez blokowania (opis w serial_compat.h)
#include "serial_compat.h"

#include <tusb.h>

#include "CoreMutex.h"
#include "USB.h"

#include <FreeRTOS.h>
#include <task.h>

SerialCompat picoSerial;

// Bufor logu startowego: na ESP32 (UART) widać komunikaty od pierwszej chwili, na Pico terminal podłącza się do USB
// dopiero po starcie programu. Wszystko, co program wypisze, zanim terminal się podłączy (pierwsze 4 KB), jest
// zachowane i wysłane po podłączeniu – np. komunikaty EEPROM i Wi-Fi z setup() yoRadio.
static char g_boot[4096];
static size_t g_bootLen = 0;
static volatile bool g_bootDone = false, g_bootFlushing = false;
static volatile uint32_t g_bootLost = 0;
static volatile uint32_t g_connectedAt = 0; // pierwsze zauważone podłączenie terminala (millis, 0 = jeszcze nie)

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

// Zadanie „conlog”: wysyła log startowy po podłączeniu terminala także wtedy, gdy program nic już nie wypisuje
// (np. zawiesił się w setup() – 2026-12-01: „nie startuje, brak logów”). Rdzeń 1, kończy się po wysłaniu.
static TaskHandle_t g_bootTask = nullptr;
static void bootFlushTask(void*) {
    while (!g_bootDone) {
        vTaskDelay(pdMS_TO_TICKS(200));
        if ((bool)Serial) { picoSerial.write((const uint8_t*)"", 0); }
    }
    g_bootTask = nullptr;
    vTaskDelete(nullptr);
}

size_t SerialCompat::write(const uint8_t* buf, size_t len) {
    if (!g_bootDone && !g_bootTask && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
        xTaskCreateAffinitySet(bootFlushTask, "conlog", 512, nullptr, 3, 1u << 1, &g_bootTask);
    }
    if (!len && (g_bootDone || !(bool)Serial)) { return 0; } // pusty zapis: tylko wysłanie logu startowego (conlog)
    bool connected = (bool)Serial;
    if (connected && !g_bootDone) {
        // Po podłączeniu terminala (DTR) komputer zaczyna odbierać dopiero po chwili – przez 500 ms dalej do bufora
        // (test 11d: bez tego część logu startowego ginęła zaraz po podłączeniu).
        if (!g_connectedAt) { g_connectedAt = millis() | 1; }
        if (millis() - g_connectedAt < 500) { connected = false; }
    }
    if (!connected) { // terminal nie podłączony (DTR) albo dopiero się podłącza: nic nie czeka na komputer
        if (!g_bootDone) {
            taskENTER_CRITICAL();
            size_t n = min(len, sizeof(g_boot) - g_bootLen);
            memcpy(g_boot + g_bootLen, buf, n);
            g_bootLen += n;
            g_bootLost += len - n;
            taskEXIT_CRITICAL();
        } else {
            _dropped += len;
        }
        return len;
    }
    if (!g_bootDone) {
        bool mine = false;
        taskENTER_CRITICAL();
        if (!g_bootFlushing) {
            g_bootFlushing = true;
            mine = true;
        }
        taskEXIT_CRITICAL();
        if (mine) {
            static const char hdr[] = "\n[pico_compat] konsola: log od startu programu (zanim terminal się podłączył):\n";
            rawWrite((const uint8_t*)hdr, sizeof(hdr) - 1);
            rawWrite((const uint8_t*)g_boot, g_bootLen);
            char m[96];
            bool nl = g_bootLen == 0 || g_boot[g_bootLen - 1] == '\n'; // bufor mógł skończyć się w połowie linii
            int k = snprintf(m, sizeof(m), "%s[pico_compat] konsola: koniec logu startowego%s\n", nl ? "" : "\n",
                             g_bootLost ? " (bufor 4 KB pełny – część pominięta)" : "");
            rawWrite((const uint8_t*)m, (size_t)k);
            g_bootDone = true;
        }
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
    size_t done = rawWrite(buf, len);
    if (done < len) { _dropped += len - done; }
    return len;
}

// Zapis bezpośrednio przez TinyUSB (jak SerialUSB::write), ale z limitem czasu: SerialUSB::write kręci się
// bez końca, gdy tud_cdc_write() zapisuje 0 B mimo wolnego miejsca. Zwraca liczbę wysłanych bajtów.
size_t SerialCompat::rawWrite(const uint8_t* buf, size_t len) {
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
    return done;
}
