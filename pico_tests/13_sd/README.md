# Etap 13: karta SD przez zwykłe SPI1 (przygotowanie trybu SD yoRadio)

## Cel

Sprawdzić kartę microSD na Pico 2 W przed włączeniem trybu SD w yoRadio (decyzje 2026-12-05, `projekt.md`):

- zwykłe SPI (SPI1, osobna magistrala – ekran jest na SPI0), biblioteka SD/SDFS z arduino-pico (SdFat),
- moduł microSD 3,3 V z rezystorami, **bez pinu wykrywania karty** – obecność karty jak w wersji ESP32
  (`SDManager::cardPresent()`: odczyt surowego sektora),
- przeglądanie jak w yoRadio: start z `/music`, jeśli istnieje, inaczej `/`; tylko bieżący folder,
- odtwarzanie MP3/AAC z karty przez `pico_audio` (`connecttoFS`, jak Player w yoRadio),
- zapis na kartę (yoRadio zapisuje tam listę folderu `/data/playlistsd.csv`).

## Podłączenie

| Moduł microSD | Pico 2 W | nóżka |
|---|---|---|
| VCC | 3V3 OUT | 36 |
| GND | GND | 18 |
| SCK (CLK) | GP10 | 14 |
| MOSI (DI) | GP11 | 15 |
| MISO (DO) | GP12 | 16 |
| CS | GP13 | 17 |

Zalecany kondensator 10–100 µF przy zasilaniu modułu (karta pobiera impulsy prądu do ok. 100 mA).
MAX98357A jak w yoRadio: BCLK GP6, LRC GP7, DIN GP8. Karta FAT32 albo exFAT, najlepiej z folderem `/music` i kilkoma MP3.

## Jak uruchomić

W katalogu `pico_tests/13_sd`:

```bash
pio run -t upload
```

```bash
pio device monitor
```

## Polecenia (wpisz i Enter)

| Polecenie | Działanie |
|---|---|
| `i` | informacje o karcie (typ, FAT, rozmiar, szybkość SPI) |
| `l` | lista bieżącego folderu z numerami |
| `cd N` / `up` | wejście do folderu nr N / folder wyżej |
| `r N` | szybkość odczytu pliku nr N |
| `p N` / `s` | odtwarzanie pliku nr N / stop |
| `+` / `-` | głośność |
| `x` | obecność karty teraz (odczyt sektora 0) |
| `a` | automatyczne sprawdzanie obecności co 2 s wł./wył. (tylko gdy nic nie gra) |
| `w` | test zapisu `/data/test13.txt` (zapis, odczyt, usunięcie) |
| `m` | ponowne montowanie |

## Co sprawdzić

1. Start: „Karta zamontowana: SPI1 20 MHz” (albo 10/4 MHz), `i` – poprawny rozmiar i typ.
2. `l`, `cd`, `up` – foldery i pliki, czas odczytu listy dużego folderu.
3. `r N` na pliku MP3 – szybkość (potrzebne ok. 40 KB/s dla 320 kbit/s; spodziewane kilkaset KB/s i więcej).
4. `p N` – dźwięk bez przerw, w linii co 5 s „niedopełnienia I2S 0”; MP3 128k i 320k, ewentualnie AAC.
5. `w` – zapis OK.
6. Wyjmij kartę (nic nie gra): „[SD] karta wyjęta”; włóż: „[SD] karta włożona – zamontowana ponownie”; `x` ręcznie.

## Uwaga na później (yoRadio)

SdFat nie jest bezpieczny przy dostępie z dwóch zadań naraz. W yoRadio odczyt pliku idzie w zadaniu audio, a
sprawdzanie obecności karty (`PR_CHECKSD`) w pętli głównej – nakładka SD w `pico_compat` musi mieć blokadę
(jak `fs_lock` dla LittleFS). W tym teście automatyczne sprawdzanie jest wstrzymane w czasie odtwarzania.
