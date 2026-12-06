# Test: tryb SD w yoRadio na Pico 2 W

Nakładka SD z `pico_compat` (sprawdzona w `pico_tests/13b_sd_compat`) włączona w yoRadio (2026-12-05):
`platformio.ini` – `-DPICO_COMPAT_SD=1 -DPICO_SD_SPI1` i piny SPI1, `myoptions.h` – `SDC_CS 13`,
`core/sdmanager.cpp` – jedna linia `PICO:` (`picoGetNextFileName`). Logika trybu SD yoRadio bez zmian (jak w ESP32):
indeksowany tylko bieżący folder, start z `/music` (jeśli jest) albo `/`, lista folderu zapisywana na karcie.

## Podłączenie karty (SPI1)

| Moduł microSD | Pico 2 W | nóżka |
|---|---|---|
| VCC | 3V3 | 36 |
| GND | GND | 18 |
| SCK | GP10 | 14 |
| MOSI | GP11 | 15 |
| MISO | GP12 | 16 |
| CS | GP13 | 17 |

Reszta jak dotąd (ekran SPI0, MAX98357A, EEPROM I2C).

## Wgranie

W katalogu `YORADIO_PICO2W` (bez `uploadfs`):

```bash
pio run -e pico2w_200mhz -t upload
```

```bash
pio device monitor -f time
```

## Co sprawdzić

1. Start z kartą: w logu karta zamontowana, radio startuje normalnie.
2. Przełączenie radio → SD (strona: tryb SD / przycisk karty): lista `/music` (`..`, foldery, pliki), odtwarzanie MP3.
3. Foldery: wejście i wyjście, następny/poprzedni plik, koniec pliku → następny.
4. Wyjęcie karty w trybie SD: yoRadio wraca do radia (jak w ESP32), bez zawieszenia; włożenie karty i ponowne
   przejście do trybu SD.
5. Po restarcie w trybie SD: gra ostatni plik (numer zapisany w EEPROM I2C).
6. FLAC: na razie nieobsługiwany (odłożony) – plik się nie odtworzy.
