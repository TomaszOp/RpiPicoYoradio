# Analiza: pozostałe elementy (SD, mDNS, HTTPClient, stuby, sprzęt, reszta ESP)

Data: 2026-11-27. Analiza tylko na odczyt.

**Źródła:** kod yoRadio (`YORADIO_ESP32-S3-Touch-LCD-1.54/src`) i arduino-pico 6.1.0 (`libraries/SD`, `SDFS`,
`LEAmDNS`, `HTTPClient`, `SPI`, `Wire`).

Oznaczenia: [wiedza] = niesprawdzone lokalnie.

**Klasyfikacja:**

| Klasa | Znaczenie |
|---|---|
| **OK** | identyczne, działa bez zmian |
| **MAP** | prosty `#define` lub funkcja inline |
| **WRAP** | wymaga kodu |
| **STUB** | atrapa |
| **BRAK** | brak odpowiednika |

## a) Karta SD (`core/sdmanager.*`)

**Na ESP32:**

- `class SDManager : public SDMANAGER_BASE`, czyli `fs::SDMMCFS` (SD_MMC 4-bit) albo `fs::SDFS` (SPI).
- `start()` (sdmanager.cpp:38–60):
  - SD_MMC: `setPins(SD_SDMMC_PINS)` + `begin("/sdcard", 1bit?, …, SDMMC_FREQ_DEFAULT)`, z próbą trybu 1-bit,
  - SPI: `begin(SDC_CS, SDSPI(HSPI), 20 MHz)` z ponowieniami,
  - na koniec `end()`.
- `listSD` / przeglądanie folderów: `open(dir)`, `isDirectory()`, **`getNextFileName(&isDir)`** (sdmanager.cpp:110).
- `connecttoFS(sdman, path)` w playerze. `config._SDplaylistFS` przełącza między `&sdman` a `&SPIFFS`.

**arduino-pico 6.1.0** (sprawdzone):

- `SDFS` (na SdFat) jest obiektem `fs::FS`.
- `SDFSConfig` ma dwa tryby:
  - **SPI** (`csPin`, prędkość, `HardwareSPI&`),
  - **SDIO** (`clkPin, cmdPin, dat0Pin`, SDFS.h:49), realizowany przez PIO. Linie DAT0–DAT3 muszą być
    na kolejnych GPIO [wiedza].
- `SD.begin(...)` to tylko nakładka na `SDFS`.

| Element | Klasa | Rozwiązanie |
|---|---|---|
| Klasa bazowa `SDManager` | WRAP | `SDManager : public fs::FS` delegujący do `SDFS` (analogicznie do `SpiffsCompat`). `start()`/`end()` przez `SDFS.setConfig(...)` + `begin()`. |
| SD_MMC 4-bit | MAP → SDIO | SDIO arduino-pico (PIO) przy `SD_SDMMC_PINS`, a SPI przy `SDC_CS` + `SD_SPIPINS`. |
| `getNextFileName(&isDir)` | BRAK → WRAP | Pętla `openNextFile()` + `name()` + `isDirectory()`. Z decyzji FS pkt 6 trafia do wrappera SD. Na Pico jest `File::openNextFile` [kod FS.h arduino-pico]. |
| Iteracja, `open`, `exists`, `File` | OK | API `fs::FS` |
| Wykrywanie karty | – | yoRadio nie używa pinu CD (tylko próba montowania). |
| Prędkość | OK | MP3 320 kbps = 40 KB/s, FLAC 44,1/16 ≈ 100–150 KB/s. SPI 20–25 MHz daje około 1–2 MB/s, więc w zupełności wystarcza. SDIO nie jest konieczne. |

**Uwaga do pinów:**

- SPI SD może dzielić magistralę z ekranem (wtedy uwaga na migotanie, jest `SDSPISPEED` w myoptions)
  albo mieć własny SPI1.
- Na RP2350 są tylko dwa sprzętowe SPI: SPI0 i SPI1.

## b) mDNS

- **Użycie:** `MDNS.begin(config.store.mdnsname)` (network.cpp:189); w netserver.cpp zakomentowane.
  `addService` nie jest używane.
- **arduino-pico:** `LEAmDNS` (`MDNS.begin(hostname)`, `addService`, `update()`).
  Komentarz w `LEAmDNS_Control.cpp:64` mówi, że `MDNS.update()` należy wołać w każdej pętli.
- **Klasa:** MAP: nagłówek `ESPmDNS.h` w `pico_compat` → `LEAmDNS.h`. Do tego **cykliczne `MDNS.update()`**
  w zadaniu compat (np. razem z emulacją zdarzeń Wi-Fi co 500 ms), bo rdzeń yoRadio go nie woła.

## c) HTTPClient (tylko DLNA)

- **Użycie** (dlna_desc.cpp, dlna_index.cpp): `begin(url)`, `addHeader`, `GET`, `POST`, `getString`, `getStreamPtr`, `end`.
- **arduino-pico:** `HTTPClient` z tymi metodami (HTTPClient.h:404–478; `getStreamPtr()` zwraca `WiFiClient*`).
- **Klasa:** OK. DLNA jest opcjonalne (`USE_DLNA` wyłączone w myoptions).

## d) Stuby i sprzęt

| Element | Gdzie / do czego | Pico | Klasa | Rekomendacja |
|---|---|---|---|---|
| **Deep sleep** (`esp_sleep_enable_ext1_wakeup`, `_timer_wakeup`, `esp_deep_sleep_start`, `esp_sleep_get_wakeup_cause`, `rtc_gpio_*`, `driver/rtc_io.h`) | config.cpp:1320–1371 (`doSleep`, `doSleepW`, `sleepForAfter`: wyłącznik czasowy i uśpienie przyciskiem z wybudzeniem przez `WAKE_PIN1/2`), controls.cpp:95, 306, 339 | RP2350 ma tryby dormant/sleep z wybudzeniem przez GPIO/RTC [wiedza], ale inaczej niż ESP: brak RTC GPIO i restartu po wybudzeniu jak w deep sleep | STUB | Stuby: `esp_deep_sleep_start()` → zatrzymanie audio, wygaszenie ekranu i `rp2040.reboot()` po naciśnięciu `WAKE_PIN` (pętla oczekiwania) albo samo wygaszenie; `get_wakeup_cause` → `UNDEFINED`. Prawdziwy dormant jako ewentualna funkcja później. |
| **IR** (IRremoteESP8266) | controls.cpp, main.cpp; `IR_PIN` wyłączone w myoptions | Biblioteka IRremote (Arduino-IRremote, z obsługą RP2040) [wiedza] | – | Poza MVP. Ewentualnie później wrapper na IRremote. |
| **ES8311** | `src/boards/ws_s3_lcd154` | – | odpada | Zewnętrzny DAC I2S (zatwierdzone). Katalog boards nie jest kompilowany dla Pico. |
| **Dotyk CST816** | core/touchscreen.cpp (własny sterownik I2C), `Wire.begin(TS_SDA, TS_SCL)` | `Wire.setSDA/setSCL` + `Wire.begin()` | MAP | Patrz `Wire.begin(sda, scl)` niżej. |
| **Enkoder** (`yoEncoder`: `portMUX`, `IRAM_ATTR`, `attachInterrupt`) | yoEncoder.cpp | `attachInterrupt` OK. `portMUX` i `IRAM_ATTR` pokrywa zatwierdzony `freertos_compat`. | OK/MAP | – |
| **Przyciski** (OneButton) | OneButton.cpp (`pinMode`, `digitalRead`) | OK | OK | – |
| **Ekran ST7789 przez Adafruit** | displays/displayST7789.cpp: `Adafruit_ST7789(&SPI2, CS, DC, RST)` przy `DSP_HSPI`, inaczej domyślne `SPI` | Adafruit_ST7789 działa na `SPIClassRP2040` (`SPI`/`SPI1`) [wiedza]. Piny ustawia się `SPI.setSCK/setTX` przed `begin`. | MAP | Na Pico ekran na `SPI` albo `SPI1` z pinami z gałęzi Pico w `options.h`. Zegar SPI do około 62,5 MHz (połowa `clk_peri` 125–150 MHz) [wiedza]. |
| **Nextion** | displays/nextion.cpp (`Serial` + zadanie) | – | – | Nieużywany (brak `DSP_MODEL` Nextion). Pomijamy. |
| **Podświetlenie** (`analogWrite(BRIGHTNESS_PIN)`) | display.cpp, config.cpp | `analogWrite` (PWM) w arduino-pico | OK | Zakres 0–255 jak w Arduino. Do sprawdzenia `analogWriteRange` (domyślnie 255) [wiedza]. |
| **Czujnik światła** (`analogRead(LIGHT_SENSOR)`) | display.cpp:677 (opcjonalne) | ADC 12-bit, ale `analogRead` domyślnie 10-bit (`analogReadResolution`) [wiedza]; ESP32 ma 12-bit | MAP | `analogReadResolution(12)` w inicjalizacji compat. Opcjonalne. |

## e) Pozostałe elementy specyficzne dla ESP (przegląd grepem)

| Element | Miejsca | Klasa | Rozwiązanie |
|---|---|---|---|
| **`SPIClass SPI2(HSPI)`, `SPIClass SDSPI(HSPI)`, `TSSPI`** (konstruktor ESP32 z numerem magistrali) | main.cpp:35, sdmanager.cpp:22, touchscreen.cpp, config.h:416 | WRAP | Na Pico nie ma `SPIClass(int bus)`. Albo `pico_compat` definiuje `HSPI`/`FSPI`/`VSPI` i nakładkę `SPIClass(int)` → referencja do `SPI1`/`SPI`, albo minimalna zmiana w gałęzi Pico (`#define SPI2 SPI1`). **Rekomendacja: nakładka w compat** (rdzeń bez zmian). |
| **`SPI.begin(sck, miso, mosi[, ss])`** (sygnatura ESP32) | config.cpp:102 (`SD_SPIPINS`), touchscreen.cpp (`TS_SPIPINS`) | WRAP | Nakładka: `setSCK/setRX/setTX` + `begin()`. Przy CST816 i SD przez SDIO nie jest używane. |
| **`Wire.begin(sda, scl)`** (sygnatura ESP32) | config.cpp, touchscreen.cpp, rtcsupport.cpp, GT911 | WRAP | Arduino-pico ma `begin()` bez pinów, a `begin(uint8_t address)` to tryb slave, więc **`Wire.begin(42, 41)` skompiluje się błędnie**. Potrzebna nakładka `begin(int sda, int scl)` → `setSDA/setSCL` + `begin()`. **Ważne.** |
| `HSPI`, `VSPI`, `FSPI` (stałe) | options.h, display*.cpp | MAP | Definicje w compat (0/1) |
| `ESP_ARDUINO_VERSION*`, `ESP_ARDUINO_3` | config.h, main.cpp, telnet.cpp, nextion.cpp, config.cpp | MAP | Zatwierdzone (esp_compat). Wersja 3.x + `NetworkUdp.h` → `WiFiUdp.h`. |
| `ARDUINO_ESP32S3_DEV`, `CONFIG_IDF_TARGET_ESP32`, `ESP_S3C3` | options.h, optionschecker.h | MAP | Zatwierdzone: gałąź Pico w `options.h` / `optionschecker.h` |
| `esp_task_wdt_*` | dlna_worker.cpp | STUB | Zatwierdzone (esp_compat) |
| `Ticker` | netserver.cpp:70 (zakomentowane) | – | Nieużywany |
| `ledc*`, `touchRead`, `driver/gpio.h`, `gpio_*` z IDF, `DRAM_ATTR` | – (poza `boards/ws_s3_lcd154`, który odpada) | – | Nieużywane w rdzeniu |
| `heap_caps_*` / `ps_calloc` (osobny wiersz w tabeli) | telnet, timekeeper, psframebuffer | MAP | Pokryte zatwierdzonym `esp_compat.h` (`pmalloc`/`pcalloc`, `rp2040.getFree*`) |

## Do zatwierdzenia

1. **Karta SD:** `SDManager` jako `fs::FS` delegujący do `SDFS` arduino-pico. Tryb SPI (domyślny, około 20 MHz,
   wystarcza do MP3/FLAC), a SDIO (PIO) opcjonalnie przy `SD_SDMMC_PINS`. `getNextFileName` emulowane przez `openNextFile`.
   **Rekomendacja: tak, SPI jako podstawowy tryb.**
2. **mDNS:** `ESPmDNS.h` → LEAmDNS + cykliczne `MDNS.update()` w zadaniu compat. **Rekomendacja: tak.**
3. **HTTPClient (DLNA):** bez zmian (arduino-pico `HTTPClient`), DLNA poza MVP. **Rekomendacja: tak.**
4. **Deep sleep:** stuby (wygaszenie, zatrzymanie, oczekiwanie na `WAKE_PIN` i `rp2040.reboot()`), a prawdziwy
   dormant później. **Rekomendacja: tak.**
5. **IR:** poza MVP. Później ewentualnie wrapper na Arduino-IRremote. **Rekomendacja: tak.**
6. **Nakładki SPI/Wire w `pico_compat`:** `SPIClass(int bus)` / `HSPI`/`FSPI`/`VSPI` → `SPI`/`SPI1`,
   `SPI.begin(sck, miso, mosi, ss)`, **`Wire.begin(sda, scl)`** (krytyczne: na Pico `begin(uint8_t)` oznacza tryb slave).
   **Rekomendacja: tak** (rdzeń bez zmian).
7. **ADC:** `analogReadResolution(12)` w inicjalizacji compat (czujnik światła opcjonalny); podświetlenie przez
   `analogWrite` bez zmian. **Rekomendacja: tak.**
8. **Nextion, ES8311, `boards/ws_s3_lcd154`:** nie kompilujemy dla Pico. **Rekomendacja: tak.**

## Decyzje (zatwierdzone 2026-11-27)

- [x] **1.** Karta SD: `SDManager` jako `fs::FS` delegujący do `SDFS`, podstawowy tryb SPI, SDIO opcjonalnie,
  `getNextFileName` przez `openNextFile`. **Przydział pinów SPI do ustalenia po wyborze płytki.**
- [x] **2.** mDNS: LEAmDNS + cykliczne `MDNS.update()` w zadaniu compat.
- [ ] **3.** ~~HTTPClient (DLNA) bez zmian~~ → **ZMIANA: DLNA wycięte całkowicie** (nie „poza MVP”), więc HTTPClient nie jest potrzebny.
  - Mechanizm: makro **`USE_DLNA`** (niezdefiniowane w `myoptions.h`).
  - `#ifdef USE_DLNA` obejmuje: `network/dlna_*.cpp` (worker, ssdp, index, desc, service, http_guard),
    trasy `/dlna/*` i `/playlist/dlna` w `netserver.cpp` (10 miejsc), `config.cpp/.h`, `player.cpp`,
    `audiohandlers.h` i `main.cpp`.
  - Na Pico wystarczy nie definiować `USE_DLNA`; rdzeń bez zmian.
  - Strona `data/www/dlna.html.gz` zostaje, ale nie jest używana.
- [x] **4.** Deep sleep: stuby (wygaszenie, zatrzymanie, oczekiwanie na `WAKE_PIN` i `rp2040.reboot()`).
- [x] **5.** IR poza MVP.
- [x] **6.** Nakładki SPI/Wire w `pico_compat` (`SPIClass(int bus)`/`HSPI`→`SPI`/`SPI1`, `SPI.begin(piny)`, `Wire.begin(sda, scl)`).
- [x] **7.** `analogReadResolution(12)`; podświetlenie przez `analogWrite` bez zmian.
- [x] **8.** Nextion, ES8311, `boards/ws_s3_lcd154` nie są kompilowane dla Pico.

**Kontrolery SPI/I2C na RP2350:**

- 2 × SPI sprzętowe (`SPI` = SPI0, `SPI1`) i 2 × I2C (`Wire`, `Wire1`).
- Piny w arduino-pico (SPI.cpp, maski `valid`):

  | Kontroler | Sygnał | Dozwolone GPIO |
  |---|---|---|
  | SPI0 | RX | 0, 4, 16, 20 |
  | SPI0 | SCK | 2, 6, 18, 22 |
  | SPI0 | TX | 3, 7, 19, 23 |
  | SPI1 | – | odpowiednio przesunięte grupy (np. RX 8/12/28, SCK 10/14/26, TX 11/15/27) |
- Domyślne w `rpipico2w`:
  - SPI0: SCK 18, MOSI 19, MISO 16,
  - SPI1: SCK 14, MOSI 15, MISO 12.
- Wi-Fi CYW43 używa PIO i wewnętrznych linii modułu, a nie SPI0/SPI1.
- PSRAM używa QMI. Oba SPI są wolne dla ekranu i karty SD.
