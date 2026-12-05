# Etap 05: SPI / Wire / ADC + ekran ILI9341 + dotyk XPT2046

## Cel

Sprawdzić nakładki z `pico_compat/src/spi_wire_compat.h/.cpp` w konfiguracji, której yoRadio używa z ekranem
`DSP_ILI9341` i dotykiem `TS_MODEL_XPT2046` (`DSP_HSPI`/`TS_HSPI` = false):

- piny SPI ustawiane przed `begin()` (`pico_compat::spiSetPins`; w yoRadio zrobi to hak płytki `yoradio_on_setup()`),
- `Adafruit_ILI9341(TFT_CS, TFT_DC, TFT_RST)` na domyślnym `SPI` (SPI0),
- `XPT2046_Touchscreen(TS_CS, TS_IRQ)` na tym samym SPI. Sterownik jest skopiowany z yoRadio do `lib/XPT2046`.
- `Wire.begin(sda, scl)` w stylu ESP32: w arduino-pico `begin(uint8_t)` oznacza tryb slave, a nakładka
  `TwoWireCompat` dodaje wersję z pinami,
- `analogRead()` 12-bit,
- podświetlenie przez `analogWrite` (PWM).

## Mapa pinów (sprzęt testowy)

Ta sama mapa obowiązuje w kolejnych etapach (I2S w 07, karta SD w 09), więc połączenia zostają na stałe.

### Adafruit Feather RP2350 HSTX (domyślne środowisko `feather_rp2350_psram`)

Nie używać:

- GPIO8 (CS PSRAM),
- GPIO7 (LED),
- GPIO21 (NeoPixel),
- GPIO12–19 (złącze HSTX).

Numery GPIO pinów D24/D25/D5/D6/D9/D10/D11 trzeba **sprawdzić z nadrukiem i pinoutem Adafruit**.

| Funkcja | Moduł | Pin modułu | GPIO Feather | Uwagi |
|---|---|---|---|---|
| SPI0 SCK | ILI9341 + XPT2046 | SCK + T_CLK | 22 (SCK) | wspólne |
| SPI0 MOSI | ILI9341 + XPT2046 | SDI(MOSI) + T_DIN | 23 (MO) | wspólne |
| SPI0 MISO | ILI9341 + XPT2046 | SDO(MISO) + T_DO | 20 (MI) | potrzebne dla dotyku i odczytu rejestrów ekranu |
| CS ekranu | ILI9341 | CS | 24 (D24) | |
| DC | ILI9341 | DC/RS | 25 (D25) | |
| RESET | ILI9341 | RESET | 6 (D6) | |
| Podświetlenie (PWM) | ILI9341 | LED/BL | 9 (D9) | jeśli moduł ma tranzystor na LED; inaczej przez rezystor |
| CS dotyku | XPT2046 | T_CS | 10 (D10) | |
| IRQ dotyku | XPT2046 | T_IRQ | 11 (D11) | |
| I2C SDA | (np. RTC, CST816) | SDA | 2 (SDA / STEMMA QT) | w tym etapie tylko skan |
| I2C SCL | | SCL | 3 (SCL / STEMMA QT) | |
| ADC | czujnik światła/potencjometr | wyjście | 26 (A0) | opcjonalnie |
| *I2S BCLK (etap 07a)* | MAX98357A | BCLK | 28 (A2) | LRC musi być BCLK+1 |
| *I2S LRC (etap 07a)* | MAX98357A | LRC | 29 (A3) | |
| *I2S DIN (etap 07a)* | MAX98357A | DIN | 27 (A1) | |
| *MAX98357A SD (wł.)* | MAX98357A | SD | 3V3 albo bez połączenia | wzmacniacz włączony |
| *Karta SD (etap 09)* | moduł SD (SPI) | SCK/MOSI/MISO | 22/23/20 (wspólne SPI0) | |
| *CS karty SD (etap 09)* | moduł SD | CS | 5 (D5) | |
| Zasilanie | wszystkie moduły | VCC/GND | 3V3 / GND | MAX98357A może być z USB (5 V) |

### Raspberry Pi Pico 2 W (`-e pico2w`)

Nie używać: GPIO23/24/25/29 (Wi-Fi CYW43, wewnątrz modułu).

| Funkcja | Moduł | Pin modułu | GPIO Pico 2 W | Uwagi |
|---|---|---|---|---|
| SPI0 SCK | ILI9341 + XPT2046 | SCK + T_CLK | 18 | wspólne |
| SPI0 MOSI | ILI9341 + XPT2046 | SDI + T_DIN | 19 | wspólne |
| SPI0 MISO | ILI9341 + XPT2046 | SDO + T_DO | 16 | |
| CS ekranu | ILI9341 | CS | 17 | |
| DC | ILI9341 | DC | 20 | |
| RESET | ILI9341 | RESET | 21 | |
| Podświetlenie (PWM) | ILI9341 | LED | 22 | |
| CS dotyku | XPT2046 | T_CS | 15 | |
| IRQ dotyku | XPT2046 | T_IRQ | 14 | |
| I2C SDA / SCL | | SDA/SCL | 4 / 5 | |
| ADC | | | 26 (ADC0) | opcjonalnie |
| *I2S BCLK / LRC / DIN (07b)* | MAX98357A | BCLK/LRC/DIN | 6 / 7 / 8 | LRC = BCLK+1 |
| *Karta SD (SPI1)* | moduł SD | SCK/MOSI/MISO/CS | 10 / 11 / 12 / 13 | osobna magistrala SPI1 |

## Jak uruchomić

W katalogu `pico_tests/05_spi_wire_display`:

```bash
pio run -t upload
```

```bash
pio device monitor
```

Dla Pico 2 W: `pio run -e pico2w -t upload`.

Zegar SPI ekranu: `-DTFT_SPI_HZ=40000000` w `platformio.ini`. Przy problemach z obrazem (długie przewody)
zmniejsz do 20000000.

## Co sprawdza test i oczekiwany wynik

1. Piny SPI0 przyjęte (dozwolone dla SPI0).
2. Ekran:
   - odczyt rejestru `RDPIXFMT` przy 4 MHz: tylko informacyjnie (`[INFO]`), bo wiele modułów ILI9341 nie ma wyprowadzonego SDO,
   - rozmiar 320x240,
   - 10 × `fillScreen` z czasem i fps,
   - ekran testowy (paski kolorów, napisy, ramka).
3. Podświetlenie: widoczne przyciemnienie i rozjaśnienie.
4. `Wire.begin(sda, scl)` w trybie master i skan I2C („brak urządzeń” jest poprawne bez modułów I2C).
5. `analogRead` w zakresie 0..4095 (pin podłączony do 3V3 → około 4095).
6. Dotyk: po dotknięciu na ekranie pojawia się punkt, a w monitorze współrzędne surowe i przeliczone.

Komendy:

- `r` = restart,
- `c` = ponowny test kolorów/fps,
- `s` = skan I2C,
- `t` = kalibracja dotyku: dotknij 4 rogów, a program poda surowe zakresy x/y do porównania z `TS_X_MIN`/`TS_X_MAX`/
  `TS_Y_MIN`/`TS_Y_MAX` z yoRadio (domyślnie 400/3800/260/3800).

W teście 2 program wypisuje też rzeczywisty zegar SPI i szybkość wypełniania przez `writePixels` (zapis blokowy).
`fillScreen` w Adafruit_SPITFT na RP2040/RP2350 wysyła piksel po pikselu, stąd około 1/3 teoretycznej szybkości.

## Kryterium zaliczenia

- Wszystkie sprawdzenia automatyczne mają `OK`.
- Obraz poprawny (kolory, napisy).
- Podświetlenie reguluje się PWM.
- Dotyk zwraca sensowne współrzędne w całym obszarze ekranu.

Wskazówka: po zmianach w `pico_compat` przy dziwnych błędach zrób `pio run -t clean`, bo nagłówek dołączany
przez `-include` nie zawsze jest śledzony jako zależność.
