# Analiza: system plików (SPIFFS → LittleFS)

Data: 2026-11-27. Analiza tylko na odczyt.

**Źródła:**

- kod yoRadio z `YORADIO_ESP32-S3-Touch-LCD-1.54`,
- arduino-pico 6.1.0 (`cores/rp2040/FS.h`, `libraries/LittleFS`, `libraries/SD`, `libraries/SDFS`, `libraries/Updater`),
- platforma `~/.platformio/platforms/raspberrypi` (`builder/main.py`).

**Klasyfikacja:**

| Klasa | Znaczenie |
|---|---|
| **OK** | identyczne, działa bez zmian |
| **MAP** | prosty `#define` lub funkcja inline |
| **WRAP** | wymaga kodu |
| **STUB** | atrapa |
| **BRAK** | brak odpowiednika |

## 1. Do czego yoRadio używa SPIFFS

Rozmieszczenie danych w wersji ESP32:

| Gdzie | Co |
|---|---|
| EEPROM | ustawienia |
| Preferences | presety |
| **SPIFFS** | **wszystkie pliki** (lista niżej) |

Zawartość SPIFFS:

| Plik / katalog | Zawartość | Kto pisze |
|---|---|---|
| `/www/*` (około 100 KB, pliki `.gz`) | strona WWW | obraz `data/` (uploadfs), upload przez WWW (netserver.cpp:964) |
| `/data/playlist.csv`, `/data/index.dat` | lista stacji i jej indeks | WWW (tmp → rename, netserver.cpp:856), config.cpp:961–1037 |
| `/data/wifi.csv` | zapisane sieci Wi-Fi | config.cpp:1230 (tmp → rename :1244) |
| `/data/playlistsd.csv`, `indexsd.dat`, `playlistsdplay.csv`, `indexsdplay.dat` | listy i indeksy karty SD | indeksowanie SD |
| `/data/playlist_dlna.csv`, `indexdlna.dat`, `dlna_index.json` | DLNA | dlna_worker.cpp |
| `/data/tmpfile.txt` | plik tymczasowy uploadów i zapisów | netserver, config, dlna |
| (nowe) `/nvs/*.kv` | Preferences (zatwierdzone), około 64 KB | wrapper Preferences |

## 2. Używane API

Liczba w nawiasie to liczba wystąpień.

| API | Miejsca | Klasa na Pico (LittleFS z arduino-pico) |
|---|---|---|
| `SPIFFS` (obiekt globalny), `#include <SPIFFS.h>` (5) | core, network, main | MAP: `pico_compat/SPIFFS.h` z `#define SPIFFS LittleFS` albo obiekt-alias |
| `SPIFFS.begin(true)` (formatuj przy błędzie) | config.cpp:131 | MAP: `LittleFS.begin()`. Arduino-pico ma domyślnie auto-format (`_autoFormat`). |
| `SPIFFS.end()` | main.cpp:48 (przed OTA systemu plików) | OK |
| `SPIFFS.format()` | commandhandler.cpp:341 | OK |
| `open(path, "r"/"w")` (12 / 15), `FILE_READ`, `FILE_WRITE`, `FILE_APPEND` (dlna_worker) | wiele | `"r"/"w"/"a"`: OK. **`FILE_READ/WRITE/APPEND`: MAP.** W arduino-pico są zdefiniowane tylko w `SD.h`, jako flagi SdFat (`O_READ`…), a nie napisy. Trzeba zdefiniować `"r"`, `"w"`, `"a"`. |
| `exists` (23), `remove` (21), `rename` (5) | wiele | OK. Uwaga: w LittleFS `rename` na istniejący plik nadpisuje go, jak w SPIFFS ESP32. Do sprawdzenia w teście. |
| `totalBytes()`, `usedBytes()` | netserver.cpp:918 (wolne miejsce przed uploadem: 68% pojemności minus zajęte) | **WRAP**: brak w arduino-pico. Liczy się przez `LittleFS.info(FSInfo&)` (`totalBytes`, `usedBytes`). |
| `File`: `close`, `read`, `readBytes`, `readBytesUntil`, `readStringUntil`, `readString`, `write`, `print/printf`, `available`, `seek`, `position`, `size`, `flush`, `isDirectory` | wiele | OK (Stream/File w arduino-pico) |
| `File::getNextFileName(bool* isDir)` | sdmanager.cpp:110 (przeglądanie folderów SD) | **BRAK** w arduino-pico. Zastąpić przez `openNextFile()` + `name()` + `isDirectory()` w wrapperze klasy SD. |
| `fs::FS*` (wspólny wskaźnik dla SD i SPIFFS) | config.h:366/399, config.cpp:140–240 (`_SDplaylistFS = &sdman` albo `&SPIFFS`) | OK: w arduino-pico zarówno `LittleFS`, jak i `SDFS` są obiektami `fs::FS`. Warunek: `SDManager` musi dziedziczyć po `fs::FS` (wrapper SD). |
| `Update.begin(UPDATE_SIZE_UNKNOWN, U_SPIFFS / U_FLASH)` | netserver.cpp:933–937 (OTA przez WWW) | **WRAP**, szczegóły w rozdziale 4. |
| `ArduinoOTA.getCommand() == U_SPIFFS` | main.cpp:48 | MAP: `U_SPIFFS` → `U_FS` |
| `webserver.serveStatic("/", SPIFFS, "/www/")`, `request->_tempFile` (upload) | netserver.cpp:308, 919–970 | Zależy od wyboru serwera WWW. Musi przyjmować `fs::FS&` z arduino-pico. |
| `SPIFFSEditor` w AsyncWebServer | AsyncWebServer/SPIFFSEditor.* | Nieużywany przez yoRadio (do sprawdzenia przy wyborze serwera). |
| audioI2S: `FFat`, `SD_MMC`, `connecttoFS(fs, path)` | Audio.h, player.cpp:144, 387 | Odpada razem z audioI2S. Wrapper `Audio` musi przyjąć `connecttoFS(fs::FS&, path)`. |

**Ścieżki.**

- LittleFS ma prawdziwe katalogi. `open(..., "w")` w arduino-pico **sam zakłada brakujące katalogi**
  (LittleFS.cpp:60–75), więc `/data/...`, `/www/...` i `/nvs/...` działają bez `mkdir`.
- Limit nazwy to 255 znaków (`LFS_NAME_MAX`), w SPIFFS było 31.
- `File::name()` zwraca nazwę bez ścieżki, a pełną ścieżkę daje `fullName()`. yoRadio nie używa `path()`.

## 3. Obraz danych (`data/`) i wgrywanie

- **PlatformIO dla arduino-pico:**
  - `board_build.filesystem = littlefs`,
  - rozmiar `board_build.filesystem_size = <np. 2m>`,
  - `pio run -t buildfs` / `-t uploadfs` budują obraz `mklittlefs` z katalogu `data/` i wgrywają go.
- Struktura `data/www`, `data/data` przechodzi 1:1.
- **Układ flasha** (builder/main.py): `[program][LittleFS][EEPROM 4 KB]`.
  Maksymalny rozmiar programu = flash − 4 KB − rozmiar LittleFS.

## 4. OTA a system plików (istotna różnica)

Na ESP32 nowy firmware trafia do drugiej partycji (`app1`).

Na Pico **`Updater` (U_FLASH) zapisuje nowy firmware jako plik `firmware.bin` w LittleFS**.
Potem `picoOTA` przy restarcie kopiuje go na miejsce programu (Updater.cpp:99–112, 284–288). Wnioski:

- **LittleFS musi mieć wolne miejsce ≥ rozmiar firmware.** To główny czynnik przy doborze rozmiaru FS.
- **`Update.begin(UPDATE_SIZE_UNKNOWN, …)`:** na ESP32 to 0xFFFFFFFF.
  Arduino-pico sprawdza `size == 0` (błąd) oraz `_FS_start + size > _FS_end`, więc 0xFFFFFFFF zawsze zwróci błąd miejsca.
  Wrapper/netserver musi podać rzeczywisty rozmiar, np. z nagłówka Content-Length uploadu.
  Obecny kod tego nie robi, więc potrzebny jest WRAP w `Update`.
- **`U_FS`** (aktualizacja obrazu systemu plików przez WWW lub espota) nadpisuje **cały** LittleFS:
  WWW, playlisty, `wifi.csv` i `/nvs` (presety). Na ESP32 było podobnie, bo SPIFFS był jedną partycją,
  ale warto to opisać w instrukcji.

## 5. Proponowany układ flasha

Płytka nie jest jeszcze wybrana:

- Pico 2 W ma 4 MB flasha.
- Płytki RP2350 z PSRAM mają zwykle 8–16 MB, np. Pimoroni Pico Plus 2 W: 16 MB flash + 8 MB PSRAM.

Zapotrzebowanie:

- program około 1–1,5 MB (szacunek: dekodery, TLS, serwer WWW; do weryfikacji po pierwszej kompilacji),
- WWW około 0,1 MB,
- dane/playlisty około 0,1–0,3 MB,
- `/nvs` 64 KB,
- **miejsce na `firmware.bin` przy OTA = rozmiar programu**.

| Flash | Program (max) | LittleFS | EEPROM | Uwagi |
|---|---|---|---|---|
| 4 MB | 1,75 MB | około 2,25 MB | 4 KB | Wystarcza, jeśli program ≤ około 1,75 MB (OTA + dane mieszczą się w FS). Ciasno. |
| 8 MB | 3 MB | około 5 MB | 4 KB | Wygodnie. |
| 16 MB | 4 MB | około 12 MB | 4 KB | Duży zapas, np. na cache playlist z SD/DLNA. |

## 6. SD i LittleFS razem

- **arduino-pico:**
  - `LittleFS` (fs::FS) i `SDFS` (fs::FS, na SdFat) to dwa niezależne obiekty.
  - `SD` to tylko nakładka na `SDFS`.
  - Mogą działać jednocześnie.
- **yoRadio** przełącza `_SDplaylistFS` między `&sdman` a `&SPIFFS`, więc wystarczy, że `SDManager`
  będzie `fs::FS` (osobny wiersz w tabeli bibliotek: „Klasa bazowa SD”).
- **Iteracja katalogów SD** (`getNextFileName`) do zastąpienia w tym wrapperze.

## 7. Proponowany wrapper `pico_compat/SPIFFS.h`

```cpp
#include <LittleFS.h>
#define SPIFFS LittleFS                      // wszystkie wywołania SPIFFS.* idą do LittleFS
#ifndef FILE_READ
#define FILE_READ   "r"
#define FILE_WRITE  "w"
#define FILE_APPEND "a"
#endif
#define U_SPIFFS U_FS
```

Do tego `totalBytes()` / `usedBytes()`. Ponieważ `LittleFS` jest obiektem klasy `FS`, są dwie możliwości:

- (a) cienka klasa `SpiffsCompat : public fs::FS` z tymi metodami (przez `info()`) i obiekt `SPIFFS`
  współdzielący implementację z `LittleFS`,
- (b) jedna drobna zmiana w netserver.cpp:918.

Zgodnie z koncepcją (bez zmian w rdzeniu) rekomenduję (a).

`SPIFFS.begin(true)` z argumentem `formatOnFail` też wymaga przeciążenia `begin(bool)`, więc i z tego powodu wariant (a).

## 8. Do zatwierdzenia

> **Aktualizacja 2026-11-27: brak OTA** (decyzja użytkownika). Rozdział 4 nie obowiązuje, pkt 4 jest odrzucony, pkt 5 przepisany.

1. **Alias SPIFFS:** klasa `SpiffsCompat` (obiekt `SPIFFS` z `begin(bool)`, `totalBytes()`, `usedBytes()`,
   delegujący do LittleFS) w `pico_compat/SPIFFS.h` czy sam `#define SPIFFS LittleFS` + jedna poprawka w netserver.cpp.
   **Rekomendacja: klasa `SpiffsCompat` (rdzeń bez zmian).**
2. **Stałe `FILE_READ/FILE_WRITE/FILE_APPEND`** jako napisy `"r"/"w"/"a"` oraz `U_SPIFFS` → `U_FS` w `pico_compat`.
   **Rekomendacja: tak.** Uwaga: kolizja z definicjami w `SD.h` arduino-pico, które trzeba dołączać ostrożnie
   (dotyczy wrappera SD).
3. **Struktura plików bez zmian** (`/www`, `/data`, nowy `/nvs`), obraz z `data/` przez `pio run -t uploadfs`
   (`board_build.filesystem = littlefs`). **Rekomendacja: tak.**
4. ~~**OTA:** mechanizm arduino-pico + wrapper `Update`~~ **ODRZUCONY – brak OTA.** Zamiast tego stub `Update` (błąd „OTA wyłączone”).
5. **Rozmiar LittleFS (bez OTA):** FS nie potrzebuje miejsca na firmware.
   Zasada: **FS = WWW (około 0,1 MB) + dane (playlisty, indeksy, wifi.csv, SD/DLNA, około 0,3 MB) + `/nvs` (64 KB) + zapas, minimum 1 MB**.
   Reszta flasha idzie na program.

   | Flash | Program (max) | LittleFS | EEPROM |
   |---|---|---|---|
   | 4 MB | około 3 MB | 1 MB | 4 KB |
   | 8 MB | około 6 MB | 2 MB | 4 KB |
   | 16 MB | około 12 MB | 4 MB | 4 KB |

   **Rekomendacja:** przyjąć minimum 1 MB. Dla 4 MB: program około 3 MB / FS 1 MB. Dla większego flasha FS 2–4 MB
   (zapas na cache playlist SD/DLNA), ostatecznie po wyborze płytki.
6. **Przeglądanie katalogów SD** (`getNextFileName`) przenosimy do analizy wrappera SD.
   **Rekomendacja: tak (osobny podpunkt).**

## 9. Decyzje (zatwierdzone 2026-11-27)

- [x] **1.** Klasa `SpiffsCompat` (obiekt `SPIFFS`: `begin(bool)`, `totalBytes()`, `usedBytes()`, delegacja do LittleFS)
  w `pico_compat/SPIFFS.h`. Rdzeń bez zmian.
- [x] **2.** `FILE_READ/WRITE/APPEND` jako `"r"/"w"/"a"`, `U_SPIFFS` → `U_FS` w `pico_compat`. Uwaga na kolizję z `SD.h`.
- [x] **3.** Struktura plików bez zmian (`/www`, `/data`, `/nvs`), obraz z `data/` przez `pio run -t uploadfs`,
  `board_build.filesystem = littlefs`.
- [ ] **4.** ODRZUCONY: brak OTA (stub `Update`).
- [x] **5.** LittleFS bez rezerwy na OTA: minimum 1 MB. Dla 4 MB: program około 3 MB / FS 1 MB. Dla większego flasha
  FS 2–4 MB, ostatecznie po wyborze płytki.
- [x] **6.** Przeglądanie katalogów SD (`getNextFileName`) przenosimy do analizy wrappera SD.
