// spi_wire_compat.h – nakładki SPI/Wire/ADC: wywołania w stylu arduino-esp32 na arduino-pico (RP2350).
//
// Ustalenia (analiza_pozostale.md, pkt 6–7) i to, jak yoRadio faktycznie używa magistral:
//
// SPI
//  - Ekran (Adafruit_ILI9341/ST7789) i dotyk XPT2046 w konfiguracji domyślnej (DSP_HSPI/TS_HSPI = false) używają
//    globalnego obiektu SPI i wywołują SPI.begin() bez pinów. Na RP2350 piny SPI ustawia się PRZED begin():
//    robi to funkcja pico_compat::spiSetPins() wołana z haka płytki yoradio_on_setup() (main.cpp yoRadio woła go
//    na początku setup()), więc rdzeń yoRadio zostaje bez zmian.
//  - Konstrukcje ESP32 "SPIClass X(HSPI)" (DSP_HSPI/TS_HSPI/SD_HSPI) w gałęzi Pico NIE są używane: w arduino-pico
//    SPIClass to abstrakcyjny HardwareSPI, a podmiana tej nazwy makrem złamałaby nagłówki bibliotek Adafruit
//    (inne sygnatury w kodzie projektu i w skompilowanej bibliotece). Gałąź Pico w options.h ustawia *_HSPI = false.
//    Druga magistrala (SPI1) dla karty SD obsługiwana jest we wrapperze SD (etap 09).
//  - Dla kodu, który chce ustawić piny i wystartować magistralę w stylu ESP32 (SPI.begin(sck, miso, mosi, ss)),
//    jest pico_compat::spiBegin(SPI, sck, miso, mosi, ss).
//
// Wire
//  - yoRadio woła Wire.begin(TS_SDA, TS_SCL) (config.cpp, dla CST816/FT6X36/GT911/RTC). W arduino-pico nie ma
//    begin(sda, scl), a begin(uint8_t) uruchamia tryb SLAVE. Dlatego w kodzie projektu "Wire" to obiekt
//    TwoWireCompat (pochodny od TwoWire, ta sama sprzętowa magistrala I2C co Wire z arduino-pico), który dodaje
//    begin(int sda, int scl, uint32_t freq = 0) jak w arduino-esp32. begin() i begin(uint8_t) działają jak dotąd.
//    Uwaga: używamy tylko jednego z obiektów (WireCompat) – oryginalny Wire nie jest uruchamiany.
//
// ADC
//  - analogRead() zwraca 12 bitów (0..4095) jak na ESP32: analogReadResolution(12) przy starcie programu.
#pragma once

#include <Arduino.h>
#include <SPI.h>
#include <Wire.h> // najpierw oryginalna deklaracja "extern TwoWire Wire;", dopiero potem makro niżej

// Stałe magistral ESP32 (używane tylko w gałęziach *_HSPI, które w wersji Pico są wyłączone)
#ifndef HSPI
#define FSPI 0
#define HSPI 1
#define VSPI 2
#endif

namespace pico_compat {

// Ustawia piny magistrali SPI (wywołać PRZED begin()). Wartość < 0 = nie zmieniaj.
// Zwraca false, jeśli któryś pin nie należy do tej instancji SPI (ograniczenia RP2350).
bool spiSetPins(SPIClassRP2040& spi, int sck, int miso, int mosi, int ss = -1);

// Odpowiednik SPI.begin(sck, miso, mosi, ss) z arduino-esp32.
bool spiBegin(SPIClassRP2040& spi, int sck, int miso, int mosi, int ss = -1);

} // namespace pico_compat

class TwoWireCompat : public TwoWire {
  public:
    TwoWireCompat(i2c_inst_t* i2c, pin_size_t sda, pin_size_t scl) : TwoWire(i2c, sda, scl) {}

    using TwoWire::begin; // begin() – master, begin(uint8_t) – slave, jak w arduino-pico

    // Jak arduino-esp32: begin(sda, scl, frequency) – tryb master na podanych pinach.
    bool begin(int sda, int scl, uint32_t frequency = 0);
};

extern TwoWireCompat WireCompat;


#define Wire WireCompat
