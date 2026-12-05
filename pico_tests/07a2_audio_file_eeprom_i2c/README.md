# Etap 07a2: audio z pliku + ustawienia w pamięci EEPROM I2C (24LC128)

Kopia testu `07a_audio_file` z **nową** wersją `pico_compat` (ustawienia w pamięci I2C, opis w `../09_eeprom_i2c`).
Stara wersja testu (ustawienia we flash, `pico_compat_flash`) zostaje bez zmian w `../07a_audio_file`.

Najważniejszy jest krok **w2** (`EEPROM.commit()` w trakcie odtwarzania). W 07a przerwania były wtedy wyłączone
56–59 ms. Z pamięcią I2C ma być bez wyłączania przerwań i bez trzasku.

## Podłączenie

- MAX98357A jak w 07a/07b: BCLK GPIO6, LRC GPIO7, DIN GPIO8.
- 24LC128 jak w teście 09: SDA GPIO4, SCL GPIO5, adres 0x50.

## Jak uruchomić

W katalogu `pico_tests/07a2_audio_file_eeprom_i2c` (pliki testowe brane z `../07a_audio_file/data`):

```bash
pio run -t uploadfs
```

```bash
pio run -t upload
```

```bash
pio device monitor
```

Na starcie linia `Ustawienia (EEPROM): EEPROM I2C`.

**Uwaga:** system plików tego testu ma 2 MB, a yoRadio 1 MB – `pio run -t uploadfs` tutaj nadpisuje pliki yoRadio
(strona, lista stacji, zapisane sieci Wi-Fi). Po teście w `YORADIO_PICO2W`: `pio run -e pico2w_200mhz -t uploadfs`
i ponowne podanie sieci Wi-Fi w trybie AP (2026-11-30).

## Co sprawdzić

- `2` (tylko krok w2) kilka razy w trakcie odtwarzania: w linii wyniku `EEPROM.commit() (I2C)`,
  „przerwania wyłączone maks.” ok. 0 ms, bez trzasku (odsłuch).
- `1` (krok w1, Preferences – nadal flash) dla porównania: tu przerwa i możliwy trzask zostają (ulubione/Wi-Fi
  zostają we flash, zapisują się rzadko).
- Pozostałe komendy jak w 07a (n, p, +/-, t, b, m, s, c, r).
