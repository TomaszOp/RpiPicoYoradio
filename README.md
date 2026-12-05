# yoRadio for Raspberry Pi Pico 2 W

*Polska wersja poniżej.*

## English

### What this is

A port of **yoRadio** (an internet radio originally written for the ESP32) to the **Raspberry Pi Pico 2 W**
(RP2350, CYW43439 Wi-Fi, no PSRAM). The starting point is the ESP32 version in `YORADIO_ESP32-S3-Touch-LCD-1.54`
(<https://github.com/TomaszOp/YORADIO_ESP32-S3-Touch-LCD-1.54>; the reference – it is never modified).

### Design principle

**The yoRadio core stays unchanged.** Instead of rewriting yoRadio for the Pico, the ESP32 APIs it uses are provided
on top of arduino-pico by separate wrapper libraries:

- the yoRadio source tree is copied as-is into `YORADIO_PICO2W`,
- a compatibility header (`pico_compat.h`) is force-included into every yoRadio source file
  (`build_src_flags = -include pico_compat.h`), so ESP32 code compiles on the Pico without edits,
- the ESP32 audio library (ESP32-audioI2S) is replaced by `pico_audio`, which offers the same `Audio` class interface,
- the few unavoidable core changes are small, marked in the code with `PICO:` and listed in `Doc/projekt.md`
  (“Zmiany w rdzeniu yoRadio”),
- every new piece is first checked in a separate test program (`pico_tests/`), only then used in yoRadio.

Platform: PlatformIO, arduino-pico 6.4.0 (pinned), FreeRTOS SMP (both cores).

### Directories

| Directory | Contents |
|---|---|
| `YORADIO_ESP32-S3-Touch-LCD-1.54` | reference ESP32 version (not modified) |
| `YORADIO_PICO2W` | yoRadio for the Pico 2 W: copy of the ESP32 code + `myoptions.h`, `platformio.ini`, small `PICO:` changes, `src/pico/` (board hook, display lock) |
| `pico_compat` | ESP32 → RP2350 compatibility layer (current version) |
| `pico_compat_flash` | frozen copy of `pico_compat` from 2026-11-30 (settings stored in flash only), kept for older tests |
| `pico_audio` | the `Audio` class (ESP32-audioI2S interface) on arduino-audio-tools |
| `pico_tests` | test programs, one per stage |
| `Doc/projekt.md` | project log: decisions, test results, workarounds, pin map (Polish) |
| `Doc/analiza_*.md`, `Doc/cel_projektu.md`, `Doc/zaleznosci_esp32.md` | initial analyses (Polish) |

### pico_audio

Replacement for ESP32-audioI2S with the same `Audio` API that yoRadio calls (`connecttohost`, `connecttoFS`,
`setVolume`, `setTone`, `setBalance`, `pauseResume`, `stopSong`, `audio_info_callback` events …), built on
**arduino-audio-tools** + **libhelix**:

- decoding MP3 and AAC (HE-AAC v1) to I2S (MAX98357A), volume, 3-band equaliser, balance, mono,
- internet streams over HTTP/HTTPS (redirects, playlists .m3u/.pls/.asx, ICY metadata – titles, station name),
- a 64 KB ring buffer in SRAM, a network task and a decoding task on separate cores, automatic reconnect,
- files from LittleFS or the SD card (`connecttoFS`),
- audio events are queued and delivered in `Audio::loop()` (yoRadio's loop task), like on the ESP32,
- diagnostics (stream statistics, I2S underruns, task phases).

FLAC is not supported yet (postponed).

### pico_compat

The ESP32 → arduino-pico compatibility layer (force-included header `pico_compat.h`):

- **FreeRTOS**: `xTaskCreatePinnedToCore` and other ESP-IDF calls, core mapping, priorities,
- **ESP**: `ESP.restart()`, heap/chip info, `esp_*` stubs (sleep, OTA `Update`, mDNS), `log_x` logging,
- **Wi-Fi**: `WiFi` object with ESP32 events, `configTime`/`getLocalTime` (NTP), reconnect logic,
- **Preferences / SPIFFS** on LittleFS, with a file-system lock,
- **SPI / Wire / ADC** in ESP32 style (`Wire.begin(sda, scl)`, SPI pins set before `begin()`),
- **EEPROM** (yoRadio settings) in an external I2C memory (AT24C128) when present, otherwise in flash – writing to
  flash stops both cores for ~40–60 ms, the I2C memory does not,
- **SD card** in ESP32 style (`fs::SDFS`, `VFSImpl`) on SdFat over SPI1, with a lock between tasks
  (enabled with `-DPICO_COMPAT_SD=1`),
- **console** (`Serial`) that never blocks the program on USB and keeps the start-up log until a terminal connects,
- **hang monitor**: watchdog, task report when the main loop stalls, HardFault capture.

### pico_compat_flash

A frozen copy of `pico_compat` made on 2026-11-30, before the external I2C EEPROM was added: yoRadio settings are
kept only in flash. It is used by the older tests (01–08) so they keep working exactly as when they were passed.
It does not receive later fixes; new work goes into `pico_compat`.

### Tests (`pico_tests/`)

| Test | What it checks |
|---|---|
| `01_freertos_compat` | FreeRTOS calls in ESP-IDF style, tasks, queues, interrupts |
| `02_esp_compat` | `ESP` object, chip/heap info, stubs |
| `03_preferences` | Preferences on LittleFS |
| `04_fs` | SPIFFS/LittleFS layer, file lock |
| `05_spi_wire_display` | SPI/Wire/ADC, ILI9341 display, XPT2046 touch |
| `05b_spi_wire_display_pwm` | copy of 05 + backlight PWM dimming with an image on screen |
| `06_wifi_time` | Wi-Fi, events, NTP time |
| `07a_audio_file` | `pico_audio`: playback from LittleFS, equaliser, flash-write test |
| `07a2_audio_file_eeprom_i2c` | copy of 07a with settings in the I2C EEPROM (no crackle on save) |
| `07b_stream` | internet radio: HTTP/HTTPS, playlists, ICY |
| `07c_audiotools_czysty` | plain arduino-audio-tools example (comparison) |
| `08_webserver` | web server + WebSocket while the radio plays |
| `09_eeprom_i2c` | external I2C EEPROM for settings |
| `13_sd` | SD card over SPI1: mount, list, read speed, MP3 playback, card presence |
| `13b_sd_compat` | SD wrapper in `pico_compat` with the yoRadio `sdmanager` logic |
| `tools` | helper scripts (build time stamp) |

Each test has its own `README.md` with wiring and commands.

### Hardware (current)

Raspberry Pi Pico 2 W, MAX98357A (I2S: GP6/7/8), ILI9341 display (SPI0: GP16–21, backlight PWM GP0),
AT24C128 settings memory (I2C0: GP4/5), microSD module (SPI1: GP10–13). Full pin list: `Doc/projekt.md`.

### Building yoRadio

```bash
cd YORADIO_PICO2W
pio run -e pico2w_200mhz -t uploadfs   # web pages and station list (once; overwrites saved Wi-Fi)
pio run -e pico2w_200mhz -t upload     # program
pio device monitor -f time
```

Wi-Fi credentials are entered in the yoRadio access-point mode (they are not stored in the repository).

---

## Polski

### Co to jest

Przeniesienie **yoRadio** (radia internetowego napisanego dla ESP32) na **Raspberry Pi Pico 2 W**
(RP2350, Wi-Fi CYW43439, bez PSRAM). Punktem wyjścia jest wersja ESP32 w `YORADIO_ESP32-S3-Touch-LCD-1.54`
(<https://github.com/TomaszOp/YORADIO_ESP32-S3-Touch-LCD-1.54>; wzorzec – nigdy nie jest zmieniana).

### Zasada budowy

**Rdzeń yoRadio zostaje bez zmian.** Zamiast przepisywać yoRadio pod Pico, funkcje ESP32, z których korzysta,
dostarczają osobne biblioteki-nakładki na arduino-pico:

- kod yoRadio jest skopiowany bez zmian do `YORADIO_PICO2W`,
- nagłówek zgodności (`pico_compat.h`) jest wymuszony w każdym pliku yoRadio
  (`build_src_flags = -include pico_compat.h`), więc kod pisany pod ESP32 kompiluje się na Pico bez edycji,
- biblioteka audio ESP32 (ESP32-audioI2S) jest zastąpiona przez `pico_audio` z tym samym interfejsem klasy `Audio`,
- nieliczne konieczne zmiany w rdzeniu są małe, oznaczone w kodzie komentarzem `PICO:` i wypisane w `Doc/projekt.md`
  („Zmiany w rdzeniu yoRadio”),
- każdy nowy element jest najpierw sprawdzany w osobnym programie testowym (`pico_tests/`), dopiero potem trafia do yoRadio.

Platforma: PlatformIO, arduino-pico 6.4.0 (przypięte), FreeRTOS SMP (oba rdzenie).

### Katalogi

| Katalog | Zawartość |
|---|---|
| `YORADIO_ESP32-S3-Touch-LCD-1.54` | wzorcowa wersja ESP32 (bez zmian) |
| `YORADIO_PICO2W` | yoRadio dla Pico 2 W: kopia kodu ESP32 + `myoptions.h`, `platformio.ini`, małe zmiany `PICO:`, `src/pico/` (hak płytki, blokada ekranu) |
| `pico_compat` | warstwa zgodności ESP32 → RP2350 (wersja bieżąca) |
| `pico_compat_flash` | zamrożona kopia `pico_compat` z 2026-11-30 (ustawienia tylko we flash), dla starszych testów |
| `pico_audio` | klasa `Audio` (interfejs ESP32-audioI2S) na arduino-audio-tools |
| `pico_tests` | programy testowe, po jednym na etap |
| `Doc/projekt.md` | dziennik projektu: decyzje, wyniki testów, obejścia, mapa pinów |
| `Doc/analiza_*.md`, `Doc/cel_projektu.md`, `Doc/zaleznosci_esp32.md` | analizy początkowe |

### pico_audio

Zamiennik ESP32-audioI2S z tym samym API klasy `Audio`, które woła yoRadio (`connecttohost`, `connecttoFS`,
`setVolume`, `setTone`, `setBalance`, `pauseResume`, `stopSong`, zdarzenia `audio_info_callback` …), zbudowany na
**arduino-audio-tools** + **libhelix**:

- dekodowanie MP3 i AAC (HE-AAC v1) do I2S (MAX98357A), głośność, 3-pasmowy korektor, balans, mono,
- strumienie internetowe HTTP/HTTPS (przekierowania, playlisty .m3u/.pls/.asx, metadane ICY – tytuły, nazwa stacji),
- bufor pierścieniowy 64 KB w SRAM, zadanie sieci i zadanie dekodowania na osobnych rdzeniach, automatyczne
  ponowne łączenie,
- pliki z LittleFS albo z karty SD (`connecttoFS`),
- zdarzenia audio przez kolejkę, wywoływane w `Audio::loop()` (w pętli yoRadio), tak jak na ESP32,
- diagnostyka (statystyki strumienia, niedopełnienia I2S, fazy zadań).

FLAC na razie nieobsługiwany (odłożony).

### pico_compat

Warstwa zgodności ESP32 → arduino-pico (wymuszony nagłówek `pico_compat.h`):

- **FreeRTOS**: `xTaskCreatePinnedToCore` i inne wywołania ESP-IDF, mapowanie rdzeni, priorytety,
- **ESP**: `ESP.restart()`, informacje o pamięci i układzie, zaślepki `esp_*` (uśpienie, OTA `Update`, mDNS), logi `log_x`,
- **Wi-Fi**: obiekt `WiFi` ze zdarzeniami jak w ESP32, `configTime`/`getLocalTime` (NTP), ponowne łączenie,
- **Preferences / SPIFFS** na LittleFS, z blokadą systemu plików,
- **SPI / Wire / ADC** w stylu ESP32 (`Wire.begin(sda, scl)`, piny SPI ustawiane przed `begin()`),
- **EEPROM** (ustawienia yoRadio) w zewnętrznej pamięci I2C (AT24C128), jeśli jest, inaczej we flash – zapis do flash
  zatrzymuje oba rdzenie na ok. 40–60 ms, zapis do pamięci I2C nie,
- **karta SD** w stylu ESP32 (`fs::SDFS`, `VFSImpl`) na SdFat przez SPI1, z blokadą między zadaniami
  (włączana flagą `-DPICO_COMPAT_SD=1`),
- **konsola** (`Serial`), która nigdy nie blokuje programu na USB i zachowuje log startowy do podłączenia terminala,
- **strażnik zawieszeń**: watchdog, raport zadań, gdy pętla główna stoi, zapis błędu procesora (HardFault).

### pico_compat_flash

Zamrożona kopia `pico_compat` z 2026-11-30, sprzed dodania zewnętrznej pamięci EEPROM I2C: ustawienia yoRadio tylko
we flash. Używają jej starsze testy (01–08), żeby działały dokładnie tak, jak w chwili zaliczenia.
Nie dostaje późniejszych poprawek; nowe prace idą do `pico_compat`.

### Testy (`pico_tests/`)

| Test | Co sprawdza |
|---|---|
| `01_freertos_compat` | wywołania FreeRTOS w stylu ESP-IDF, zadania, kolejki, przerwania |
| `02_esp_compat` | obiekt `ESP`, informacje o układzie i pamięci, zaślepki |
| `03_preferences` | Preferences na LittleFS |
| `04_fs` | warstwa SPIFFS/LittleFS, blokada plików |
| `05_spi_wire_display` | SPI/Wire/ADC, ekran ILI9341, dotyk XPT2046 |
| `05b_spi_wire_display_pwm` | kopia 05 + ściemnianie podświetlenia PWM z obrazem na ekranie |
| `06_wifi_time` | Wi-Fi, zdarzenia, czas NTP |
| `07a_audio_file` | `pico_audio`: odtwarzanie z LittleFS, korektor, test zapisu do flash |
| `07a2_audio_file_eeprom_i2c` | kopia 07a z ustawieniami w EEPROM I2C (zapis bez trzasków) |
| `07b_stream` | radio internetowe: HTTP/HTTPS, playlisty, ICY |
| `07c_audiotools_czysty` | czysty przykład arduino-audio-tools (porównanie) |
| `08_webserver` | serwer WWW + WebSocket przy grającym radiu |
| `09_eeprom_i2c` | zewnętrzna pamięć EEPROM I2C na ustawienia |
| `13_sd` | karta SD przez SPI1: montowanie, lista, szybkość odczytu, odtwarzanie MP3, obecność karty |
| `13b_sd_compat` | nakładka SD w `pico_compat` z logiką `sdmanager` yoRadio |
| `tools` | skrypty pomocnicze (znacznik czasu kompilacji) |

Każdy test ma własny `README.md` z podłączeniem i poleceniami.

### Sprzęt (obecnie)

Raspberry Pi Pico 2 W, MAX98357A (I2S: GP6/7/8), ekran ILI9341 (SPI0: GP16–21, podświetlenie PWM GP0),
pamięć ustawień AT24C128 (I2C0: GP4/5), moduł microSD (SPI1: GP10–13). Pełna lista pinów: `Doc/projekt.md`.

### Kompilacja yoRadio

```bash
cd YORADIO_PICO2W
pio run -e pico2w_200mhz -t uploadfs   # strona WWW i lista stacji (raz; nadpisuje zapisane sieci Wi-Fi)
pio run -e pico2w_200mhz -t upload     # program
pio device monitor -f time
```

Dane sieci Wi-Fi podaje się w trybie punktu dostępowego yoRadio (nie są przechowywane w repozytorium).
