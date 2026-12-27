// eeprom_compat.cpp – EEPROM w pamięci I2C (opis w eeprom_compat.h)
#include "eeprom_compat.h"
#include "pin_config.h"

#include <FreeRTOS.h>
#include <semphr.h>

#include "serial_compat.h"
#include "spi_wire_compat.h"
#if PICO_EEPROM_I2C_LIB
#include <I2C_eeprom.h>
#endif

#undef Wire // tutaj jawnie WireCompat (ten sam obiekt, którego używa kod projektu)

EEPROMCompat picoEEPROM;
uint32_t EEPROMCompat::s_lastError = 0;

namespace {

const uint32_t HDR_MAGIC = 0x45454F59; // "YOEE"
const uint16_t HDR_VERSION = 1;
const size_t HDR_SIZE = 16;

struct Header {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    uint32_t reserved1; // bez sumy kontrolnej danych: nagłówek zapisywany raz (przy kopiowaniu z flash), nie przy
    uint32_t reserved2; // każdym commit() – inaczej każda zmiana głośności to dodatkowa strona (5 ms) i jej zużycie
};
static_assert(sizeof(Header) == HDR_SIZE, "nagłówek 16 B");

SemaphoreHandle_t g_busMux = nullptr; // zapis/odczyt pamięci z różnych zadań (loop, test)
bool g_busStarted = false;

struct BusLock {
    BusLock() {
        if (!g_busMux) { g_busMux = xSemaphoreCreateRecursiveMutex(); }
        xSemaphoreTakeRecursive(g_busMux, portMAX_DELAY);
    }
    ~BusLock() { xSemaphoreGiveRecursive(g_busMux); }
};

#if !PICO_EEPROM_I2C_LIB
// Po zapisie strony pamięć nie odpowiada (ACK), dopóki nie skończy (24LC128: do 5 ms).
// Sprawdzanie zapisem samego adresu (2 B): pusty zapis (endTransmission bez danych) arduino-pico robi programowo
// na pinach (_probe w Wire.cpp) – wolno (test 09: 12,6 ms na stronę zamiast ok. 5–6 ms).
bool waitReady(uint32_t timeoutMs = 20) {
    uint32_t t0 = millis();
    for (;;) {
        WireCompat.beginTransmission(PICO_EEPROM_I2C_ADDR);
        WireCompat.write((uint8_t)0);
        WireCompat.write((uint8_t)0);
        if (WireCompat.endTransmission() == 0) { return true; }
        if (millis() - t0 >= timeoutMs) { return false; }
        delayMicroseconds(200);
    }
}

#endif

} // namespace

// PICO (2026-12-27): piny domyślne; program może podać własną wersję eepromPins() (pin_config.h)
#ifndef PICO_EEPROM_I2C_SDA
#define PICO_EEPROM_I2C_SDA 4
#endif
#ifndef PICO_EEPROM_I2C_SCL
#define PICO_EEPROM_I2C_SCL 5
#endif
namespace pico_compat {
__attribute__((weak)) EepromPins eepromPins() {
    return {PICO_EEPROM_I2C_SDA, PICO_EEPROM_I2C_SCL};
}
} // namespace pico_compat

// Odblokowanie magistrali: kość przerwana w połowie odczytu trzyma SDA w stanie niskim, dopóki nie dostanie
// impulsów zegara. 9 impulsów SCL + STOP (jak w nocie 24LC128 / I2C „bus clear”), przed uruchomieniem I2C.
static void busClear() {
    const pico_compat::EepromPins pins = pico_compat::eepromPins();
    const int sda = pins.sda, scl = pins.scl;
    pinMode(sda, INPUT_PULLUP);
    pinMode(scl, INPUT_PULLUP);
    delayMicroseconds(10);
    int sda0 = digitalRead(sda), scl0 = digitalRead(scl);
    pinMode(scl, OUTPUT);
    digitalWrite(scl, HIGH);
    delayMicroseconds(5);
    int pulses = 0;
    for (int i = 0; i < 9 && digitalRead(sda) == LOW; i++, pulses++) {
        digitalWrite(scl, LOW);
        delayMicroseconds(5);
        digitalWrite(scl, HIGH);
        delayMicroseconds(5);
    }
    // STOP: przy niskim SCL ustawiamy niski SDA, potem SCL wysoki, potem SDA wysoki
    digitalWrite(scl, LOW);
    delayMicroseconds(5);
    pinMode(sda, OUTPUT);
    digitalWrite(sda, LOW);
    delayMicroseconds(5);
    digitalWrite(scl, HIGH);
    delayMicroseconds(5);
    pinMode(sda, INPUT_PULLUP);
    pinMode(scl, INPUT_PULLUP);
    delayMicroseconds(5);
    picoSerial.printf("[pico_compat] I2C: przed startem SDA=%d SCL=%d (1 = wolna linia), impulsów odblokowania %d, po: SDA=%d SCL=%d\n",
                      sda0, scl0, pulses, digitalRead(sda), digitalRead(scl));
}

void EEPROMCompat::busBegin() {
    if (g_busStarted) { return; }
    busClear();
    const pico_compat::EepromPins pins = pico_compat::eepromPins();
    WireCompat.begin(pins.sda, pins.scl, PICO_EEPROM_I2C_CLOCK);
    g_busStarted = true;
}

#if PICO_EEPROM_I2C_LIB
// ----- odczyt/zapis przez bibliotekę I2C_EEPROM (strony, czekanie na koniec zapisu, odczyt porcjami) -----
static I2C_eeprom* g_ee = nullptr;

static I2C_eeprom& ee() {
    if (!g_ee) {
        EEPROMCompat::busBegin();
        g_ee = new I2C_eeprom(PICO_EEPROM_I2C_ADDR, PICO_EEPROM_I2C_SIZE, &WireCompat);
        g_ee->begin();
        // 24C128 (nie 24LC128) i inne: czas zapisu strony do 10 ms; biblioteka domyślnie czeka 5 ms
        g_ee->setExtraWriteCycleTime(PICO_EEPROM_I2C_WRITE_MS > 5 ? PICO_EEPROM_I2C_WRITE_MS - 5 : 0);
    }
    return *g_ee;
}

bool EEPROMCompat::chipPresent() {
    BusLock l;
    return ee().isConnected();
}

bool EEPROMCompat::chipRead(uint32_t addr, uint8_t* buf, size_t len) {
    BusLock l;
    uint16_t got = ee().readBlock((uint16_t)addr, buf, (uint16_t)len);
    s_lastError = got == len ? 0 : 500; // 500: biblioteka odczytała mniej bajtów
    return got == len;
}

bool EEPROMCompat::chipWrite(uint32_t addr, const uint8_t* buf, size_t len) {
    BusLock l;
    int rv = ee().writeBlock((uint16_t)addr, buf, (uint16_t)len);
    s_lastError = rv == 0 ? 0 : 600 + (uint32_t)abs(rv); // 6xx: błąd zapisu z biblioteki
    return rv == 0;
}

#else
// ----- własny odczyt/zapis (PICO_EEPROM_I2C_LIB=0) -----
bool EEPROMCompat::chipPresent() {
    BusLock l;
    busBegin();
    WireCompat.beginTransmission(PICO_EEPROM_I2C_ADDR);
    return WireCompat.endTransmission() == 0;
}

bool EEPROMCompat::chipRead(uint32_t addr, uint8_t* buf, size_t len) {
    BusLock l;
    busBegin();
    while (len > 0) {
        size_t n = min(len, (size_t)32); // małe porcje (minimalny bufor Wire = 32 B)
        WireCompat.beginTransmission(PICO_EEPROM_I2C_ADDR);
        WireCompat.write((uint8_t)(addr >> 8));
        WireCompat.write((uint8_t)(addr & 0xFF));
        // Adres zapisem zakończonym STOP, potem odczyt od bieżącego adresu (24LC128 to obsługuje). Bez powtórzonego
        // startu: test 09 – odczyt z powtórzonym startem nie działał i zostawiał kość w stanie, w którym nie odpowiadała.
        uint8_t e = WireCompat.endTransmission(true);
        if (e != 0) {
            s_lastError = 100 + e; // 10x: błąd ustawienia adresu (kod endTransmission)
            return false;
        }
        size_t got = WireCompat.requestFrom((uint8_t)PICO_EEPROM_I2C_ADDR, n);
        if (got != n) {
            s_lastError = 200 + (uint32_t)got; // 2xx: odczytano tylko xx bajtów
            return false;
        }
        for (size_t i = 0; i < n; i++) { buf[i] = (uint8_t)WireCompat.read(); }
        addr += n;
        buf += n;
        len -= n;
    }
    s_lastError = 0;
    return true;
}

bool EEPROMCompat::chipWrite(uint32_t addr, const uint8_t* buf, size_t len) {
    BusLock l;
    busBegin();
    bool first = true;
    while (len > 0) {
        size_t room = PICO_EEPROM_I2C_PAGE - (addr % PICO_EEPROM_I2C_PAGE); // zapis nie może przekroczyć strony
        size_t n = min(len, room);
        if (!first && !waitReady()) { // pierwsza strona: pamięć gotowa po poprzednim chipWrite
            s_lastError = 400; // 400: pamięć nie skończyła zapisu w 20 ms
            return false;
        }
        first = false;
        WireCompat.beginTransmission(PICO_EEPROM_I2C_ADDR);
        WireCompat.write((uint8_t)(addr >> 8));
        WireCompat.write((uint8_t)(addr & 0xFF));
        WireCompat.write(buf, n);
        uint8_t e = WireCompat.endTransmission();
        if (e != 0) {
            s_lastError = 300 + e; // 30x: błąd zapisu strony (kod endTransmission)
            return false;
        }
        addr += n;
        buf += n;
        len -= n;
    }
    if (!waitReady()) {
        s_lastError = 400;
        return false;
    }
    s_lastError = 0;
    return true;
}

#endif // PICO_EEPROM_I2C_LIB

bool EEPROMCompat::writeHeader() {
    Header h{HDR_MAGIC, HDR_VERSION, (uint16_t)_size, 0, 0};
    return chipWrite(PICO_EEPROM_I2C_BASE, (const uint8_t*)&h, sizeof(h));
}

void EEPROMCompat::begin(size_t size) {
    if (size == 0 || size > 4096) { size = 4096; } // jak EEPROMClass
#if PICO_EEPROM_I2C
    if (PICO_EEPROM_I2C_BASE + HDR_SIZE + size <= PICO_EEPROM_I2C_SIZE && chipPresent()) {
        free(_data);
        free(_shadow);
        _data = (uint8_t*)malloc(size);
        _shadow = (uint8_t*)malloc(size);
        if (_data && _shadow) {
            _size = size;
            Header h{};
            bool hdr = chipRead(PICO_EEPROM_I2C_BASE, (uint8_t*)&h, sizeof(h)) && h.magic == HDR_MAGIC && h.version == HDR_VERSION &&
                       h.size == size;
            uint32_t hdrErr = s_lastError;
            bool ok = hdr && chipRead(PICO_EEPROM_I2C_BASE + HDR_SIZE, _data, size);
            _migrated = false;
            if (hdr && !ok) {
                // Pamięć ma nasze ustawienia, ale odczyt się nie udał: NIE nadpisujemy jej danymi z flash
                picoSerial.printf("[pico_compat] EEPROM: błąd odczytu pamięci I2C (kod %lu) – w tej sesji ustawienia we flash\n",
                                  (unsigned long)s_lastError);
            } else if (!ok) {
                // Pusta albo obca pamięć (albo inny rozmiar): ustawienia z flash -> pamięć I2C
                ::EEPROM.begin(size);
                memcpy(_data, ::EEPROM.getConstDataPtr(), size);
                ::EEPROM.end();
                uint32_t t0 = millis();
                ok = chipWrite(PICO_EEPROM_I2C_BASE + HDR_SIZE, _data, size) && writeHeader(); // nagłówek na końcu
                _migrated = ok;
                picoSerial.printf("[pico_compat] EEPROM: nowa pamięć I2C – skopiowano %u B ustawień z flash (%lu ms)%s (odczyt nagłówka: kod %lu, zapis: kod %lu)\n",
                                  (unsigned)size, (unsigned long)(millis() - t0), ok ? "" : " – BŁĄD ZAPISU", (unsigned long)hdrErr,
                                  (unsigned long)s_lastError);
            }
            if (ok) {
                memcpy(_shadow, _data, size);
                _backend = I2C;
                picoSerial.printf("[pico_compat] EEPROM: ustawienia w pamięci I2C 0x%02X (%u B z %u B, SDA %d, SCL %d)\n", PICO_EEPROM_I2C_ADDR,
                                  (unsigned)size, (unsigned)PICO_EEPROM_I2C_SIZE, pico_compat::eepromPins().sda, pico_compat::eepromPins().scl);
                return;
            }
        }
        free(_data);
        free(_shadow);
        _data = _shadow = nullptr;
        picoSerial.println("[pico_compat] EEPROM: pamięć I2C nie działa poprawnie – ustawienia we flash");
    } else {
        picoSerial.printf("[pico_compat] EEPROM: brak pamięci I2C pod 0x%02X – ustawienia we flash\n", PICO_EEPROM_I2C_ADDR);
    }
#endif
    ::EEPROM.begin(size);
    _size = size;
    _backend = FLASH;
}

uint8_t EEPROMCompat::read(int const address) {
    if (_backend != I2C) { return ::EEPROM.read(address); }
    if (address < 0 || (size_t)address >= _size) { return 0; }
    return _data[address];
}

void EEPROMCompat::write(int const address, uint8_t const val) {
    if (_backend != I2C) {
        ::EEPROM.write(address, val);
        return;
    }
    if (address < 0 || (size_t)address >= _size) { return; }
    _data[address] = val;
}

bool EEPROMCompat::commit() {
    if (_backend != I2C) {
        uint32_t t0 = micros();
        bool r = ::EEPROM.commit();
        _lastCommitUs = micros() - t0;
        _lastCommitPages = 0;
        return r;
    }
    uint32_t t0 = micros();
    uint32_t pages = 0;
    bool ok = true;
    // Tylko strony pamięci, w których coś się zmieniło
    const size_t base = PICO_EEPROM_I2C_BASE + HDR_SIZE;
    for (size_t off = 0; off < _size;) {
        size_t chip = base + off;
        size_t n = min(_size - off, PICO_EEPROM_I2C_PAGE - (chip % PICO_EEPROM_I2C_PAGE));
        if (memcmp(_data + off, _shadow + off, n) != 0) {
            if (chipWrite(chip, _data + off, n)) {
                memcpy(_shadow + off, _data + off, n);
                pages++;
            } else {
                ok = false;
            }
        }
        off += n;
    }
    _lastCommitUs = micros() - t0;
    _lastCommitPages = pages;
    if (!ok) {
        _commitErrors++;
        picoSerial.println("[pico_compat] EEPROM: błąd zapisu do pamięci I2C");
    }
    return ok;
}

bool EEPROMCompat::end() {
    if (_backend != I2C) { return ::EEPROM.end(); }
    bool r = commit();
    free(_data);
    free(_shadow);
    _data = _shadow = nullptr;
    _size = 0;
    _backend = NONE;
    return r;
}

uint8_t* EEPROMCompat::getDataPtr() {
    return _backend == I2C ? _data : ::EEPROM.getDataPtr();
}

uint8_t const* EEPROMCompat::getConstDataPtr() const {
    return _backend == I2C ? _data : ::EEPROM.getConstDataPtr();
}
