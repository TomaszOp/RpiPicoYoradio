# Etap 13b: nakładka SD w pico_compat (API arduino-esp32 dla sdmanager yoRadio)

## Cel

Sprawdzić `pico_compat/src/sd_compat.*` – kartę SD z takim API, jakiego używa `core/sdmanager.cpp` yoRadio
(`fs::SDFS`, `VFSImpl`, `begin(cs, spi, freq)`, `cardType`, `cardSize`, `sectorSize`, `readRAW`, `open(path, mode, create)`),
zanim tryb SD zostanie włączony w YORADIO_PICO2W. Logika sdmanager bez zmian – w teście jest jej kopia
(start, stop, cardPresent, listSD, indexSDPlaylist) z jedną zmianą: `root.getNextFileName(&isDir)` →
`picoGetNextFileName(root, &isDir)` (w File arduino-pico nie ma tej metody).

Nakładka:
- włączana flagą `-DPICO_COMPAT_SD=1` (bez niej nic nie dodaje – YORADIO_PICO2W bez zmian),
- karta zawsze na SPI1 (`-DPICO_SD_SPI1`, piny `PICO_SD_SCK/MOSI/MISO`), choć sdmanager podaje SPI (SPI0 ekranu),
- jedna blokada (muteks) na wszystkie operacje na karcie: odczyt pliku w zadaniu audio, lista folderu i sprawdzanie
  obecności karty w loop() nie mogą się nakładać (SdFat nie jest bezpieczny dla dwóch zadań),
- `begin()` zawsze najpierw zamyka SdFat (po wyjęciu i włożeniu karty inicjuje ją od nowa).

## Podłączenie

Jak test 13: moduł microSD na SPI1 – SCK GP10 (nóżka 14), MOSI GP11 (15), MISO GP12 (16), CS GP13 (17), VCC 3V3, GND;
MAX98357A: BCLK GP6, LRC GP7, DIN GP8.

## Jak uruchomić

W katalogu `pico_tests/13b_sd_compat`:

```bash
pio run -t upload
```

```bash
pio device monitor
```

## Polecenia (wpisz i Enter)

| Polecenie | Działanie |
|---|---|
| `i` | cardType, cardSize, sectorSize, numSectors, totalBytes (usedBytes pominięte – czyta całą tablicę FAT, na dużej karcie kilkanaście sekund) |
| `l` | indeksowanie bieżącego folderu jak yoRadio (zapis `/data/playlistsd.csv` i `indexsd.dat` na karcie) i lista |
| `cd N` / `up` | folder nr N / folder wyżej |
| `p N` / `s` | odtwarzanie przez `connecttoFS(sdman, …)` / stop |
| `+` / `-` | głośność |
| `x` | `cardPresent()` teraz (odczyt sektora, jak yoRadio) |
| `a` | sprawdzanie obecności co 2 s wł./wył. – domyślnie wł., **także w czasie odtwarzania** |
| `w` | `open(path, "w", true)` z tworzeniem folderów `/data/test13b/podfolder/` (potem usuwane) |
| `m` | stop() + start() |

## Co sprawdzić

1. `sdman.start(): OK`, `i` – poprawne dane karty.
2. Lista `/music` (folder `..`, foldery `[nazwa]`, potem pliki, alfabetycznie – jak w yoRadio), `cd`/`up`.
3. `p N` (MP3) – dźwięk bez przerw przez kilka minut przy włączonym sprawdzaniu obecności co 2 s
   („niedopełnienia I2S 0”) – to test blokady.
4. `w` – OK.
5. Wyjęcie karty w czasie odtwarzania: „[SD] karta wyjęta – stop()”, bez zawieszenia; włożenie: „start() OK” i lista.
6. FLAC: na razie nieobsługiwany (odłożony) – `p` na pliku .flac zwróci błąd connecttoFS.
