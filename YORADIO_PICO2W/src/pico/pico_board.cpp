// PICO: hak płytki Raspberry Pi Pico 2 W dla yoRadio (main.cpp woła yoradio_on_setup() na początku setup(),
// przed config.init() i display.init()). Nowy plik – rdzeń yoRadio bez zmian.
//
// Na RP2350 piny magistrali SPI trzeba ustawić PRZED SPI.begin() (sterownik ekranu woła SPI.begin() bez pinów,
// jak na ESP32). Ustalenie i test: projekt.md, etap 05 (pico_tests/05_spi_wire_display).
#include <Arduino.h>

#include "../core/options.h"
#include <hardware/gpio.h>
#include <pin_config.h> // pico_compat

#if DSP_MODEL != DSP_DUMMY && defined(TFT_SCK) && defined(TFT_MOSI)
#ifndef TFT_MISO
#define TFT_MISO -1
#endif

void yoradio_on_setup() {
#if BRIGHTNESS_PIN != 255
    // Częstotliwość PWM podświetlenia (2026-12-01): arduino-pico domyślnie 1 kHz. Przy jasności < 100 % podświetlenie
    // pobiera prąd impulsami 1 kHz, napięcie zasilania (3V3 Pico) pulsuje: ekran gasł (biały), zakłócenia dźwięku,
    // przy 100 % (stały prąd) – OK. Wyższa częstotliwość = mniejsze tętnienia przy tej samej średniej jasności.
#ifndef BRIGHTNESS_PWM_HZ
#define BRIGHTNESS_PWM_HZ 25000
#endif
    analogWriteFreq(BRIGHTNESS_PWM_HZ);
    // Łagodne zbocza i mały prąd wyjścia na pinie podświetlenia: mniej zakłóceń z PWM (2026-12-01: PWM na GP22 zawieszał
    // Wi-Fi). Pin LED modułu ILI9341 steruje tranzystorem, więc 2 mA wystarcza.
    gpio_set_slew_rate(BRIGHTNESS_PIN, GPIO_SLEW_RATE_SLOW);
    gpio_set_drive_strength(BRIGHTNESS_PIN, GPIO_DRIVE_STRENGTH_2MA);
#endif
#if defined(BRIGHTNESS_MAX_PERCENT) && BRIGHTNESS_MAX_PERCENT > 0 && BRIGHTNESS_MAX_PERCENT < 100
    // Ograniczenie podświetlenia bez zmian w yoRadio: yoRadio ustawia jasność analogWrite(pin, 0..255); większy zakres
    // PWM sprawia, że 255 = BRIGHTNESS_MAX_PERCENT % wypełnienia (np. 50% -> zakres 510). Jedyne analogWrite w yoRadio
    // to podświetlenie.
    analogWriteRange(255 * 100 / BRIGHTNESS_MAX_PERCENT);
#endif
#if TS_MODEL == TS_MODEL_XPT2046
    // Dotyk jest na tym samym SPI: jego CS musi być wysoki, zanim ruszy ekran
    pinMode(TS_CS, OUTPUT);
    digitalWrite(TS_CS, HIGH);
#endif
    bool ok = pico_compat::spiSetPins(SPI, TFT_SCK, TFT_MISO, TFT_MOSI);
#ifndef TFT_SPI_FREQ
#define TFT_SPI_FREQ 24000000
#endif
#ifndef BRIGHTNESS_MAX_PERCENT
#define BRIGHTNESS_MAX_PERCENT 100
#endif
    Serial.printf("[pico] SPI ekranu: SCK %d, MOSI %d, MISO %d, CS %d, DC %d, RST %d, podświetlenie %d (maks. %d%%), SPI %lu Hz%s\n",
                  TFT_SCK, TFT_MOSI, TFT_MISO, TFT_CS, TFT_DC, TFT_RST, BRIGHTNESS_PIN, BRIGHTNESS_MAX_PERCENT,
                  (unsigned long)TFT_SPI_FREQ, ok ? "" : " – BŁĄD: pin spoza SPI0");
}
#endif

#if defined(BRIGHTNESS_PIN) && BRIGHTNESS_PIN != 255 && defined(BRIGHTNESS_ONOFF)
// PICO (2026-12-01): podświetlenie tylko włącz/wyłącz, bez PWM. Test użytkownika: każda jasność < 100 % (PWM, nawet
// 99 %, także przy 25 kHz) – ekran traci obraz (biały) do restartu; przy 100 % OK. Do czasu poprawki sprzętowej
// (tranzystor na LED, zasilanie ekranu 5 V) analogWrite na pinie podświetlenia zamieniamy na digitalWrite:
// jasność > 0 = pełne podświetlenie, 0 = wyłączone. Przechwycenie przez linker (-Wl,--wrap=analogWrite, platformio.ini),
// rdzeń yoRadio bez zmian.
extern "C" void __real_analogWrite(pin_size_t pin, int val);
extern "C" void __wrap_analogWrite(pin_size_t pin, int val) {
    if (pin == BRIGHTNESS_PIN) {
        pinMode(pin, OUTPUT);
        digitalWrite(pin, val > 0 ? HIGH : LOW);
        return;
    }
    __real_analogWrite(pin, val);
}
#else
// -Wl,--wrap=analogWrite jest w platformio.ini na stałe – bez BRIGHTNESS_ONOFF zwykłe przekazanie
extern "C" void __real_analogWrite(pin_size_t pin, int val);
extern "C" void __wrap_analogWrite(pin_size_t pin, int val) {
    __real_analogWrite(pin, val);
}
#endif

// PICO (2026-12-27): piny pamięci ustawień i karty SD z myoptions.h dla biblioteki pico_compat, która tego pliku nie widzi.
// Zastępują wersje „weak” z biblioteki; bez wpisów w myoptions.h zostają piny domyślne.
namespace pico_compat {
#if defined(PICO_EEPROM_I2C_SDA) && defined(PICO_EEPROM_I2C_SCL)
EepromPins eepromPins() {
    return {PICO_EEPROM_I2C_SDA, PICO_EEPROM_I2C_SCL};
}
#endif
#if defined(PICO_SD_SCK) && defined(PICO_SD_MOSI) && defined(PICO_SD_MISO)
SdPins sdPins() {
    return {PICO_SD_SCK, PICO_SD_MOSI, PICO_SD_MISO};
}
#endif
} // namespace pico_compat
