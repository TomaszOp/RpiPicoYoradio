# yoRadio for Raspberry Pi Pico 2 W

*Polska wersja poniżej.*

## English

### What this is

A port of **yoRadio** (an internet radio originally written for the ESP32) to the **Raspberry Pi Pico 2 W**
(RP2350, CYW43439 Wi-Fi, no PSRAM). The starting point is the ESP32 version in `YORADIO_ESP32-S3-Touch-LCD-1.54`
(<https://github.com/TomaszOp/YORADIO_ESP32-S3-Touch-LCD-1.54>; the reference – it is never modified).

[![YoRadio on Raspberry Pi Pico 2W](https://img.youtube.com/vi/U5Oj2onnHCs/hqdefault.jpg)](https://www.youtube.com/watch?v=U5Oj2onnHCs)

[Watch the video on YouTube](https://www.youtube.com/watch?v=U5Oj2onnHCs)




### Origin

This port continues a chain of forks of yoRadio:

1. [e2002/yoradio](https://github.com/e2002/yoradio) – the original yoRadio (ёRadio) for the ESP32, by e2002,
2. [VaraiTamas/yoRadio](https://github.com/VaraiTamas/yoRadio) – fork by VaraiTamas (version 0.8.8 was the base
   of the next step),
3. [TomaszOp/YORADIO_ESP32-S3-Touch-LCD-1.54](https://github.com/TomaszOp/YORADIO_ESP32-S3-Touch-LCD-1.54) – fork
   of VaraiTamas/yoRadio 0.8.8 for the Waveshare ESP32-S3-Touch-LCD-1.54 board (parts of the display code from
   e2002/yoradio; board pins and drivers from
   [waveshareteam/ESP32-S3-Touch-LCD-1.54](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-1.54)),
4. this project – the code of step 3 ported to the Raspberry Pi Pico 2 W (`YORADIO_PICO2W`) plus the wrapper
   libraries `pico_compat`, `pico_audio`, `pico_compat_flash`, `pico_irremote` and `pico_wifi`.

All credit for yoRadio itself goes to its authors; changes made for the Pico are marked `PICO` in the code and listed
in `Doc/projekt.md`.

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
| `pico_irremote` | IRremoteESP8266 2.9.0 (copy from yoRadio) with IR reception on the Pico (hardware alarm instead of the ESP32 timer) |
| `pico_wifi` | the `WiFi` library from arduino-pico 6.4.0 with a fix for hangs when changing stations (`ClientContext.h`, see `pico_wifi/README.md`) |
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
| `14_encoder` | KY-040 encoder with the original yoRadio code (yoEncoder, interrupts) – showed heavy contact bounce |
| `14b_encoder_filtr` | KY-040 encoder sampled by a timer every 2 ms, bounce-proof decoder (used in yoRadio) |
| `15_ir` | IR receiver (VS1838) with `pico_irremote` – protocol, code, repeats |
| `tools` | helper scripts (build time stamp) |

Each test has its own `README.md` with wiring and commands.

### Hardware and wiring

Raspberry Pi Pico 2 W. “Pin” = physical position on the header (pin 1 = top-left corner next to USB).
All modules share GND with the Pico (GND pins: 3, 8, 13, 18, 23, 28, 33, 38). Full pin notes: `Doc/projekt.md`.

**ILI9341 display (SPI0)**

| ILI9341 | Pico 2 W | Pin |
|---|---|---|
| VCC | 3V3 OUT | 36 |
| GND | GND | 23 |
| CS | GP17 | 22 |
| RESET | GP21 | 27 |
| DC (D/C, RS) | GP20 | 26 |
| SDI (MOSI) | GP19 | 25 |
| SCK | GP18 | 24 |
| LED (backlight, PWM dimming) | GP0 | 1 |
| SDO (MISO), optional | GP16 | 21 |

**MAX98357A I2S DAC / amplifier**

| MAX98357A | Pico 2 W | Pin |
|---|---|---|
| VIN | VBUS 5 V | 40 |
| GND | GND | 8 |
| BCLK | GP6 | 9 |
| LRC (WS) | GP7 | 10 |
| DIN | GP8 | 11 |
| SD, GAIN | not connected (mono L+R, 9 dB) | – |

**microSD card module (SPI1, 3.3 V module)**

| microSD | Pico 2 W | Pin |
|---|---|---|
| VCC | 3V3 OUT | 36 |
| GND | GND | 18 |
| SCK (CLK) | GP10 | 14 |
| MOSI (DI) | GP11 | 15 |
| MISO (DO) | GP12 | 16 |
| CS | GP13 | 17 |

No card-detect pin is needed (card presence is checked by reading a sector, as in the ESP32 version).

**AT24C128 settings EEPROM (I2C0, address 0x50)**

| AT24C128 (SOIC-8) | Pico 2 W | Pin |
|---|---|---|
| 1 A0, 2 A1, 3 (NC) | GND | 3 |
| 4 GND | GND | 3 |
| 5 SDA | GP4 | 6 |
| 6 SCL | GP5 | 7 |
| 7 WP | GND | 3 |
| 8 VCC | 3V3 OUT | 36 |

Plus 4.7 kΩ pull-up resistors: SDA → 3V3 and SCL → 3V3.

**Touch (planned – not enabled in yoRadio yet)**

XPT2046 resistive touch of the ILI9341 module, sharing SPI0 with the display (tested in `pico_tests/05_spi_wire_display`):

| XPT2046 | Pico 2 W | Pin |
|---|---|---|
| T_CLK | GP18 (shared with display SCK) | 24 |
| T_DIN | GP19 (shared with display MOSI) | 25 |
| T_DO | GP16 (MISO) | 21 |
| T_CS | GP15 | 20 |
| T_IRQ | GP14 | 19 |

An I2C capacitive touch (FT6X36 / GT911 / CST816) would use the I2C0 bus of the EEPROM: SDA GP4, SCL GP5.

**KY-040 rotary encoder**

| KY-040 | Pico 2 W | Pin |
|---|---|---|
| CLK | GP26 | 31 |
| DT | GP27 | 32 |
| SW | GP28 | 34 |
| + | 3V3 OUT (not 5 V) | 36 |
| GND | GND | 33 |

No capacitors needed: on the Pico the encoder pins are sampled every 2 ms by a hardware timer with a bounce-proof
decoder (`src/yoEncoder/yoEncoder_pico.*`, test `pico_tests/14b_encoder_filtr`). Turn = volume (cursor in the station
list), click = play/stop (choose station in the list), long press = station list ↔ player, double click = radio ↔ SD card.

**IR receiver (VS1838 module)**

| VS1838 | Pico 2 W | Pin |
|---|---|---|
| OUT (S) | GP9 | 12 |
| GND (−) | GND | 13 |
| VCC (+) | 3V3 OUT (not 5 V) | 36 |

The pin order differs between modules – connect by the labels on the board. At rest OUT is high (test `15_ir`:
`s` shows 1). Library: `pico_irremote` (IRremoteESP8266 with a Pico hardware alarm). Remote codes are learned on the
yoRadio web page (IR settings); the code values are the same as on the ESP32.

**Free pins** (for buttons): GP1, GP2, GP3, GP22 (+ GP14, GP15, GP16 without XPT2046 touch). Do not use GP22 for PWM (it disturbs the Wi-Fi chip). GP23, 24, 25, 29 are used by Wi-Fi.

### Building yoRadio

```bash
cd YORADIO_PICO2W
pio run -e pico2w_250mhz -t uploadfs   # web pages and station list (once; overwrites saved Wi-Fi)
pio run -e pico2w_250mhz -t upload     # program
pio device monitor -f time
```

| Environment | Clock | Notes |
|---|---|---|
| **`pico2w_250mhz`** | 250 MHz (overclocked) | **recommended**, default in `platformio.ini`; the most CPU headroom, needed for smooth AAC stations at 48 kHz (measured on a 96 kbit/s station: audio 74–78 % of core 1, no I2S gaps; at 200 MHz up to 98 % with gaps) |
| `pico2w_200mhz` | 200 MHz | use it if the board is unstable at 250 MHz (restarts, crackles, Wi-Fi problems) |
| `pico2w` | 150 MHz | standard Pico 2 W clock, the least CPU headroom |

250 MHz is above the standard clock of the Pico 2 W, so not every board has to run stably with it; the core
voltage is not raised. If the board does not start, hold BOOTSEL while connecting USB and upload `pico2w_200mhz`.

Wi-Fi credentials are entered in the yoRadio access-point mode (they are not stored in the repository).

### Libraries used by the Pico version

| Library | Author | Licence | Used for |
|---|---|---|---|
| [arduino-pico](https://github.com/earlephilhower/arduino-pico) 6.4.0 | Earle F. Philhower III | LGPL-2.1 | Arduino core for RP2040/RP2350 (with FreeRTOS SMP); modified copy of its `WiFi` library in `pico_wifi` |
| [arduino-audio-tools](https://github.com/pschatzmann/arduino-audio-tools) 1.2.6 | Phil Schatzmann | GPL-3.0 | streams, I2S output (inside `pico_audio`) |
| [arduino-libhelix](https://github.com/pschatzmann/arduino-libhelix) 0.9.4 | Phil Schatzmann | GPL-3.0; Helix decoder: RealNetworks RPSL | MP3/AAC decoding |
| [ESPAsyncWebServer](https://github.com/ESP32Async/ESPAsyncWebServer) 3.12.1 | ESP32Async (originally me-no-dev) | LGPL-3.0 | web server and WebSocket |
| [RPAsyncTCP](https://github.com/ayushsharma82/RPAsyncTCP) 1.3.2 | Ayush Sharma | LGPL-3.0 | asynchronous TCP for ESPAsyncWebServer on RP2040/RP2350 |
| [Adafruit GFX Library](https://github.com/adafruit/Adafruit-GFX-Library) | Adafruit | BSD | graphics |
| [Adafruit ILI9341](https://github.com/adafruit/Adafruit_ILI9341) | Adafruit | BSD | display driver |
| [I2C_EEPROM](https://github.com/RobTillaart/I2C_EEPROM) 1.9.4 | Rob Tillaart | MIT | settings in AT24C128 (inside `pico_compat`) |
| [IRremoteESP8266](https://github.com/crankyoldgit/IRremoteESP8266) 2.9.0 | David Conran (crankyoldgit) and contributors | LGPL-2.1 | IR remote; modified copy in `pico_irremote` |

Libraries bundled in the yoRadio source tree (e.g. OneButton, yoEncoder based on ai-esp32-rotary-encoder) keep their
original authors and licences, as in the ESP32 version.

### Licence

yoRadio ([e2002/yoradio](https://github.com/e2002/yoradio), [VaraiTamas/yoRadio](https://github.com/VaraiTamas/yoRadio))
is licensed under the **GNU General Public License v3.0**, so this port (`YORADIO_PICO2W`) is distributed under the same
licence. The wrapper libraries `pico_compat` and `pico_audio` are **GPL-3.0-or-later**; `pico_irremote` keeps the
LGPL-2.1 of IRremoteESP8266 (`pico_irremote/LICENSE`) and `pico_wifi` the LGPL-2.1 of arduino-pico
(`pico_wifi/LICENSE`). Full text: [`LICENSE`](LICENSE).
The libraries listed above keep their own licences.

---

## Polski

### Co to jest

Przeniesienie **yoRadio** (radia internetowego napisanego dla ESP32) na **Raspberry Pi Pico 2 W**
(RP2350, Wi-Fi CYW43439, bez PSRAM). Punktem wyjścia jest wersja ESP32 w `YORADIO_ESP32-S3-Touch-LCD-1.54`
(<https://github.com/TomaszOp/YORADIO_ESP32-S3-Touch-LCD-1.54>; wzorzec – nigdy nie jest zmieniana).

[![YoRadio na Raspberry Pi Pico 2W](https://img.youtube.com/vi/U5Oj2onnHCs/hqdefault.jpg)](https://www.youtube.com/watch?v=U5Oj2onnHCs)

[Obejrzyj film na YouTube](https://www.youtube.com/watch?v=U5Oj2onnHCs)

### Pochodzenie

Ten port jest kolejnym ogniwem łańcucha forków yoRadio:

1. [e2002/yoradio](https://github.com/e2002/yoradio) – oryginalne yoRadio (ёRadio) dla ESP32, autor: e2002,
2. [VaraiTamas/yoRadio](https://github.com/VaraiTamas/yoRadio) – fork autorstwa VaraiTamas (wersja 0.8.8 była
   podstawą następnego kroku),
3. [TomaszOp/YORADIO_ESP32-S3-Touch-LCD-1.54](https://github.com/TomaszOp/YORADIO_ESP32-S3-Touch-LCD-1.54) – fork
   VaraiTamas/yoRadio 0.8.8 dla płytki Waveshare ESP32-S3-Touch-LCD-1.54 (część kodu ekranu z e2002/yoradio; piny
   i sterowniki płytki z [waveshareteam/ESP32-S3-Touch-LCD-1.54](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-1.54)),
4. ten projekt – kod z kroku 3 przeniesiony na Raspberry Pi Pico 2 W (`YORADIO_PICO2W`) oraz biblioteki-nakładki
   `pico_compat`, `pico_audio`, `pico_compat_flash`, `pico_irremote` i `pico_wifi`.

Zasługi za samo yoRadio należą do jego autorów; zmiany zrobione dla Pico są oznaczone w kodzie `PICO` i opisane
w `Doc/projekt.md`.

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
| `pico_irremote` | IRremoteESP8266 2.9.0 (kopia z yoRadio) z odbiorem IR na Pico (alarm sprzętowy zamiast timera ESP32) |
| `pico_wifi` | biblioteka `WiFi` z arduino-pico 6.4.0 z poprawką zawieszeń przy zmianie stacji (`ClientContext.h`, opis w `pico_wifi/README.md`) |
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
| `14_encoder` | enkoder KY-040 z oryginalnym kodem yoRadio (yoEncoder, przerwania) – pokazał silne drgania styków |
| `14b_encoder_filtr` | enkoder KY-040 odczytywany z timera co 2 ms, dekoder odporny na drgania (użyty w yoRadio) |
| `15_ir` | odbiornik IR (VS1838) z `pico_irremote` – protokół, kod, powtórzenia |
| `tools` | skrypty pomocnicze (znacznik czasu kompilacji) |

Każdy test ma własny `README.md` z podłączeniem i poleceniami.

### Sprzęt i podłączenie

Raspberry Pi Pico 2 W. „Nóżka” = fizyczna pozycja na złączu (nóżka 1 = lewy górny róg przy USB).
Wszystkie moduły mają wspólną masę z Pico (nóżki GND: 3, 8, 13, 18, 23, 28, 33, 38). Pełne notatki o pinach:
`Doc/projekt.md`.

**Ekran ILI9341 (SPI0)**

| ILI9341 | Pico 2 W | Nóżka |
|---|---|---|
| VCC | 3V3 OUT | 36 |
| GND | GND | 23 |
| CS | GP17 | 22 |
| RESET | GP21 | 27 |
| DC (D/C, RS) | GP20 | 26 |
| SDI (MOSI) | GP19 | 25 |
| SCK | GP18 | 24 |
| LED (podświetlenie, ściemnianie PWM) | GP0 | 1 |
| SDO (MISO), opcjonalnie | GP16 | 21 |

**Przetwornik/wzmacniacz I2S MAX98357A**

| MAX98357A | Pico 2 W | Nóżka |
|---|---|---|
| VIN | VBUS 5 V | 40 |
| GND | GND | 8 |
| BCLK | GP6 | 9 |
| LRC (WS) | GP7 | 10 |
| DIN | GP8 | 11 |
| SD, GAIN | niepodłączone (mono L+P, 9 dB) | – |

**Moduł karty microSD (SPI1, moduł 3,3 V)**

| microSD | Pico 2 W | Nóżka |
|---|---|---|
| VCC | 3V3 OUT | 36 |
| GND | GND | 18 |
| SCK (CLK) | GP10 | 14 |
| MOSI (DI) | GP11 | 15 |
| MISO (DO) | GP12 | 16 |
| CS | GP13 | 17 |

Pin wykrywania karty nie jest potrzebny (obecność karty sprawdzana odczytem sektora, jak w wersji ESP32).

**Pamięć ustawień EEPROM AT24C128 (I2C0, adres 0x50)**

| AT24C128 (SOIC-8) | Pico 2 W | Nóżka |
|---|---|---|
| 1 A0, 2 A1, 3 (NC) | GND | 3 |
| 4 GND | GND | 3 |
| 5 SDA | GP4 | 6 |
| 6 SCL | GP5 | 7 |
| 7 WP | GND | 3 |
| 8 VCC | 3V3 OUT | 36 |

Do tego rezystory podciągające 4,7 kΩ: SDA → 3V3 i SCL → 3V3.

**Dotyk (planowany – jeszcze nie włączony w yoRadio)**

Dotyk rezystancyjny XPT2046 modułu ILI9341 na wspólnej magistrali SPI0 z ekranem (sprawdzony w
`pico_tests/05_spi_wire_display`):

| XPT2046 | Pico 2 W | Nóżka |
|---|---|---|
| T_CLK | GP18 (wspólny z SCK ekranu) | 24 |
| T_DIN | GP19 (wspólny z MOSI ekranu) | 25 |
| T_DO | GP16 (MISO) | 21 |
| T_CS | GP15 | 20 |
| T_IRQ | GP14 | 19 |

Dotyk pojemnościowy I2C (FT6X36 / GT911 / CST816) korzystałby z magistrali I2C0 pamięci EEPROM: SDA GP4, SCL GP5.

**Enkoder KY-040**

| KY-040 | Pico 2 W | Nóżka |
|---|---|---|
| CLK | GP26 | 31 |
| DT | GP27 | 32 |
| SW | GP28 | 34 |
| + | 3V3 OUT (nie 5 V) | 36 |
| GND | GND | 33 |

Kondensatory niepotrzebne: na Pico piny enkodera są odczytywane co 2 ms z timera sprzętowego z dekoderem odpornym na
drgania (`src/yoEncoder/yoEncoder_pico.*`, test `pico_tests/14b_encoder_filtr`). Obrót = głośność (na liście stacji
kursor), klik = start/stop (na liście wybór stacji), długie przytrzymanie = lista stacji ↔ odtwarzacz, podwójny klik =
radio ↔ karta SD.

**Odbiornik podczerwieni (moduł VS1838)**

| VS1838 | Pico 2 W | Nóżka |
|---|---|---|
| OUT (S) | GP9 | 12 |
| GND (−) | GND | 13 |
| VCC (+) | 3V3 OUT (nie 5 V) | 36 |

Kolejność pinów różni się między modułami – łączyć według napisów na płytce. W spoczynku OUT ma stan wysoki (test
`15_ir`: `s` pokazuje 1). Biblioteka: `pico_irremote` (IRremoteESP8266 z alarmem sprzętowym Pico). Kody pilota uczy się
na stronie www yoRadio (ustawienia IR); wartości kodów są takie same jak na ESP32.

**Wolne piny** (przyciski): GP1, GP2, GP3, GP22 (+ GP14, GP15, GP16 bez dotyku XPT2046). GP22 nie używać do PWM (zakłóca układ Wi-Fi). GP23, 24, 25, 29 zajmuje Wi-Fi.

### Kompilacja yoRadio

```bash
cd YORADIO_PICO2W
pio run -e pico2w_250mhz -t uploadfs   # strona WWW i lista stacji (raz; nadpisuje zapisane sieci Wi-Fi)
pio run -e pico2w_250mhz -t upload     # program
pio device monitor -f time
```

| Środowisko | Zegar | Uwagi |
|---|---|---|
| **`pico2w_250mhz`** | 250 MHz (przetaktowanie) | **zalecane**, domyślne w `platformio.ini`; największy zapas mocy, potrzebny do płynnego grania stacji AAC 48 kHz (pomiar na stacji 96 kbit/s: audio 74–78 % rdzenia 1, bez przerw I2S; przy 200 MHz do 98 % i przerwy) |
| `pico2w_200mhz` | 200 MHz | gdy płytka działa niestabilnie przy 250 MHz (restarty, trzaski, problemy z Wi-Fi) |
| `pico2w` | 150 MHz | standardowy zegar Pico 2 W, najmniejszy zapas mocy |

250 MHz to więcej niż standardowy zegar Pico 2 W, więc nie każda płytka musi działać z nim stabilnie; napięcie
rdzenia nie jest podnoszone. Jeśli płytka nie startuje, przytrzymaj BOOTSEL przy podłączaniu USB i wgraj `pico2w_200mhz`.

Dane sieci Wi-Fi podaje się w trybie punktu dostępowego yoRadio (nie są przechowywane w repozytorium).

### Biblioteki używane przez wersję Pico

| Biblioteka | Autor | Licencja | Do czego |
|---|---|---|---|
| [arduino-pico](https://github.com/earlephilhower/arduino-pico) 6.4.0 | Earle F. Philhower III | LGPL-2.1 | rdzeń Arduino dla RP2040/RP2350 (z FreeRTOS SMP); zmieniona kopia jego biblioteki `WiFi` w `pico_wifi` |
| [arduino-audio-tools](https://github.com/pschatzmann/arduino-audio-tools) 1.2.6 | Phil Schatzmann | GPL-3.0 | strumienie, wyjście I2S (wewnątrz `pico_audio`) |
| [arduino-libhelix](https://github.com/pschatzmann/arduino-libhelix) 0.9.4 | Phil Schatzmann | GPL-3.0; dekoder Helix: RealNetworks RPSL | dekodowanie MP3/AAC |
| [ESPAsyncWebServer](https://github.com/ESP32Async/ESPAsyncWebServer) 3.12.1 | ESP32Async (pierwotnie me-no-dev) | LGPL-3.0 | serwer WWW i WebSocket |
| [RPAsyncTCP](https://github.com/ayushsharma82/RPAsyncTCP) 1.3.2 | Ayush Sharma | LGPL-3.0 | asynchroniczne TCP dla ESPAsyncWebServer na RP2040/RP2350 |
| [Adafruit GFX Library](https://github.com/adafruit/Adafruit-GFX-Library) | Adafruit | BSD | grafika |
| [Adafruit ILI9341](https://github.com/adafruit/Adafruit_ILI9341) | Adafruit | BSD | sterownik ekranu |
| [I2C_EEPROM](https://github.com/RobTillaart/I2C_EEPROM) 1.9.4 | Rob Tillaart | MIT | ustawienia w AT24C128 (wewnątrz `pico_compat`) |
| [IRremoteESP8266](https://github.com/crankyoldgit/IRremoteESP8266) 2.9.0 | David Conran (crankyoldgit) i współautorzy | LGPL-2.1 | pilot IR; zmieniona kopia w `pico_irremote` |

Biblioteki dołączone do źródeł yoRadio (np. OneButton, yoEncoder oparty na ai-esp32-rotary-encoder) zachowują swoich
autorów i licencje, jak w wersji ESP32.

### Licencja

yoRadio ([e2002/yoradio](https://github.com/e2002/yoradio), [VaraiTamas/yoRadio](https://github.com/VaraiTamas/yoRadio))
jest na licencji **GNU General Public License v3.0**, więc ten port (`YORADIO_PICO2W`) jest udostępniany na tej samej
licencji. Biblioteki-nakładki `pico_compat` i `pico_audio`: **GPL-3.0-or-later**; `pico_irremote` zachowuje
LGPL-2.1 biblioteki IRremoteESP8266 (`pico_irremote/LICENSE`), a `pico_wifi` LGPL-2.1 z arduino-pico
(`pico_wifi/LICENSE`). Pełny tekst: [`LICENSE`](LICENSE).
Wymienione wyżej biblioteki zachowują własne licencje.
