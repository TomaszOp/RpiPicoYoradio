// pin_config.h – piny pamięci ustawień (I2C0) i karty SD (SPI1) podawane przez program (PICO, 2026-12-27).
// Biblioteka nie widzi myoptions.h yoRadio, dlatego pyta o piny te dwie funkcje. W bibliotece są wersje „weak” z pinami
// domyślnymi albo z build_flags (-DPICO_SD_SCK=..., -DPICO_EEPROM_I2C_SDA=...; tak robią programy z pico_tests).
// Program może zdefiniować własne wersje (yoRadio: src/pico/pico_board.cpp, piny z myoptions.h) – wtedy linker wybiera je.
#pragma once

namespace pico_compat {

struct EepromPins {
    int sda, scl; // I2C0
};
struct SdPins {
    int sck, mosi, miso; // SPI1 (z -DPICO_SD_SPI1); CS podaje program w SD.begin()
};

EepromPins eepromPins(); // wołana w EEPROM.begin(), czyli na samym początku setup()
SdPins sdPins();

} // namespace pico_compat
