// eeprom_compat.h – EEPROM yoRadio (ustawienia) w zewnętrznej pamięci I2C zamiast we flash.
//
// Problem: EEPROM z arduino-pico to jeden sektor 4 KB we flash; każde commit() kasuje i programuje sektor, a na
// ten czas oba rdzenie stoją (ok. 60 ms, projekt.md W10). yoRadio zapisuje ustawienia często (głośność, ostatnia
// stacja).
//
// EEPROMCompat ma to samo API co EEPROMClass (begin/read/write/get/put/commit/end/length/getDataPtr):
//   - przy begin() sprawdza, czy pod adresem PICO_EEPROM_I2C_ADDR odpowiada pamięć I2C (np. 24LC128),
//       * odpowiada  -> dane w RAM, commit() zapisuje do pamięci I2C tylko zmienione strony (bez zatrzymania rdzeni),
//       * nie        -> zwykła EEPROM z arduino-pico (flash), jak dotąd;
//   - pierwsze uruchomienie z nową (pustą) pamięcią I2C: kopiuje do niej obecne ustawienia z flash.
// Układ w pamięci I2C: nagłówek 16 B pod adresem PICO_EEPROM_I2C_BASE (znacznik, wersja, rozmiar), dane zaraz za
// nim. Nagłówek zapisywany raz, po skopiowaniu danych z flash (poprawność samych ustawień sprawdza yoRadio: config_set).
//
// pico_compat.h zamienia „EEPROM” na „picoEEPROM” w kodzie projektu (wymuszony nagłówek).
// Odczyt i zapis kości: biblioteka robtillaart/I2C_EEPROM (decyzja użytkownika 2026-11-30, test 09: własny kod
// nie działał stabilnie); własna wersja zostaje pod PICO_EEPROM_I2C_LIB=0.
// Magistrala: I2C0 (obiekt WireCompat, ten sam co „Wire” w kodzie projektu), piny PICO_EEPROM_I2C_SDA/SCL.
// Inne urządzenia I2C (dotyk, RTC) muszą używać tych samych pinów I2C0.
#pragma once

#include <Arduino.h>
#include <EEPROM.h>

#ifndef PICO_EEPROM_I2C
#define PICO_EEPROM_I2C 1 // 0 = zawsze flash (jak arduino-pico)
#endif
#ifndef PICO_EEPROM_I2C_ADDR
#define PICO_EEPROM_I2C_ADDR 0x50 // 24LC128 / 24C128: A0..A2 (24C128: A0, A1) do GND
#endif
#ifndef PICO_EEPROM_I2C_SDA
#define PICO_EEPROM_I2C_SDA 4
#endif
#ifndef PICO_EEPROM_I2C_SCL
#define PICO_EEPROM_I2C_SCL 5
#endif
#ifndef PICO_EEPROM_I2C_CLOCK
#define PICO_EEPROM_I2C_CLOCK 400000
#endif
#ifndef PICO_EEPROM_I2C_SIZE
#define PICO_EEPROM_I2C_SIZE 16384 // 24LC128
#endif
#ifndef PICO_EEPROM_I2C_PAGE
#define PICO_EEPROM_I2C_PAGE 64 // 24LC128: strona 64 B
#endif
#ifndef PICO_EEPROM_I2C_WRITE_MS
#define PICO_EEPROM_I2C_WRITE_MS 10 // maks. czas zapisu strony: 24LC128 5 ms, 24C128 (np. AT24C128, M24128) do 10 ms
#endif
#ifndef PICO_EEPROM_I2C_LIB
#define PICO_EEPROM_I2C_LIB 1 // 1 = odczyt/zapis kości przez bibliotekę robtillaart/I2C_EEPROM 1.9.4, 0 = własny kod
#endif
#ifndef PICO_EEPROM_I2C_BASE
#define PICO_EEPROM_I2C_BASE 0 // adres nagłówka w pamięci I2C
#endif

class EEPROMCompat {
  public:
    enum Backend : uint8_t { NONE, FLASH, I2C };

    void begin(size_t size);
    uint8_t read(int const address);
    void write(int const address, uint8_t const val);
    bool commit();
    bool end();
    size_t length() const { return _size; }

    uint8_t* getDataPtr();
    uint8_t const* getConstDataPtr() const;

    template <typename T> T& get(int const address, T& t) {
        if (_backend != I2C) { return ::EEPROM.get(address, t); }
        if (address < 0 || address + sizeof(T) > _size) { return t; }
        memcpy((uint8_t*)&t, _data + address, sizeof(T));
        return t;
    }

    template <typename T> const T& put(int const address, const T& t) {
        if (_backend != I2C) { return ::EEPROM.put(address, t); }
        if (address < 0 || address + sizeof(T) > _size) { return t; }
        memcpy(_data + address, (const uint8_t*)&t, sizeof(T));
        return t;
    }

    // Diagnostyka (testy 09/07a2)
    Backend backend() const { return _backend; }
    const char* backendName() const { return _backend == I2C ? "EEPROM I2C" : _backend == FLASH ? "flash" : "brak"; }
    bool migrated() const { return _migrated; }
    uint32_t lastCommitUs() const { return _lastCommitUs; }
    uint32_t lastCommitPages() const { return _lastCommitPages; }
    uint32_t commitErrors() const { return _commitErrors; }
    static bool chipPresent(); // pamięć odpowiada pod PICO_EEPROM_I2C_ADDR (magistrala musi być uruchomiona)
    static void busBegin();    // I2C0 na pinach PICO_EEPROM_I2C_SDA/SCL
    // Surowy odczyt/zapis pamięci I2C (adres w pamięci, nie w danych EEPROM)
    static bool chipRead(uint32_t addr, uint8_t* buf, size_t len);
    static bool chipWrite(uint32_t addr, const uint8_t* buf, size_t len); // dzieli na strony, czeka na zapis
    static uint32_t lastError() { return s_lastError; } // 0 = OK, 10x = błąd adresu (x = kod endTransmission), 2xx = odczytano xx B

  private:
    static uint32_t s_lastError;
    Backend _backend = NONE;
    size_t _size = 0;
    uint8_t* _data = nullptr;   // bieżące dane (RAM)
    uint8_t* _shadow = nullptr; // stan zapisany w pamięci I2C
    bool _migrated = false;
    uint32_t _lastCommitUs = 0, _lastCommitPages = 0, _commitErrors = 0;
    bool writeHeader();
};

extern EEPROMCompat picoEEPROM;
