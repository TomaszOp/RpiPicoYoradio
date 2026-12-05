# Etap 04: system plików (SPIFFS → LittleFS)

## Cel

Sprawdzić `pico_compat/src/SPIFFS.h/.cpp`, czyli obiekt `SPIFFS` z arduino-esp32 zrealizowany na LittleFS
z arduino-pico, zgodnie z decyzjami w `analiza_fs.md`:

- `SpiffsCompat` dziedziczy po `fs::FS`, więc działa jako `fs::FS*`/`fs::FS&` (jak `_SDplaylistFS`, `serveStatic`),
- `begin(bool)`, `totalBytes()`, `usedBytes()`, `format()`, `end()`,
- `FILE_READ`/`FILE_WRITE`/`FILE_APPEND` = `"r"`/`"w"`/`"a"`, `U_SPIFFS` → `U_FS`,
- każda operacja (także odczyt i zapis otwartego pliku) idzie przez wspólną blokadę LittleFS (`fs_lock.h`),
  tę samą co Preferences,
- struktura plików jak w yoRadio: `/www`, `/data`, `/nvs`.

LittleFS: 1 MB (`board_build.filesystem = littlefs`, `board_build.filesystem_size = 1m`).

## Sprzęt

Adafruit Feather RP2350 HSTX z PSRAM (domyślne środowisko `feather_rp2350_psram`) albo Pico 2 W (`-e pico2w`).

## Jak uruchomić

W katalogu `pico_tests/04_fs`, w tej kolejności:

1. Wgrać obraz systemu plików z katalogu `data/` (przykładowa strona `/www/index.html.gz` i przykładowa
   playlista `/data/playlist.csv` z adresami example.com):

   ```bash
   pio run -t uploadfs
   ```

2. Wgrać program:

   ```bash
   pio run -t upload
   ```

3. Otworzyć monitor:

   ```bash
   pio device monitor
   ```

Uwaga: `uploadfs` nadpisuje cały LittleFS, także `/nvs` (dane Preferences z etapu 03).

Jeśli wgrywanie się nie uda: BOOT + RESET i ponów komendę.

## Co sprawdza test

1. `SPIFFS.begin(true)`, `totalBytes`/`usedBytes`, wzór wolnego miejsca z `netserver.cpp`.
2. Pliki z `uploadfs`: `/www/index.html.gz` (nagłówek gzip) i `/data/playlist.csv`.
3. Tryby `FILE_WRITE`/`FILE_APPEND`/`FILE_READ`, obcinanie przy `"w"`, `seek`/`position`, otwarcie nieistniejącego pliku.
4. `exists`/`remove`/`rename`: wzorzec yoRadio „tmpfile → plik docelowy”, czyli rename na istniejący plik.
5. Katalogi: `mkdir`, `openNextFile`, `isDirectory`, `name()` (bez ścieżki), `fullName()`.
6. Wzorzec `Config::indexPlaylist()`: budowa `/data/index.dat` i odczyt stacji nr 3 przez indeks
   (z polskimi znakami w nazwie).
7. `fs::FS* = &SPIFFS` oraz Preferences i SPIFFS jednocześnie na tym samym LittleFS (`/nvs/t04.kv`).
8. Równoczesne zapisy z zadań na obu rdzeniach: pliki i Preferences.
9. Przepustowość: zapis i odczyt pliku 256 KB z kontrolą danych (KB/s).

Na końcu program wypisuje drzewo plików. Komendy:

- `r`: restart,
- `f`: `SPIFFS.format()` (potem znowu `uploadfs`),
- `l`: lista plików.

## Kryterium zaliczenia

- Wszystkie sprawdzenia `OK` i `WYNIK ETAPU 04: ZALICZONY`.
- Po `r` program startuje ponownie z tym samym wynikiem, a pliki z `data/` nadal są obecne.
