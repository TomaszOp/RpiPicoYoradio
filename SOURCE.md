# yoRadio on Raspberry Pi Pico 2 W – source guide for developers

🇵🇱 [Polska wersja](SOURCE.PL.md)

This document is for a programmer who wants to understand or continue this port. It describes the **current state of the
code**, not its history. For wiring, build commands, the list of libraries and licences see [README.md](README.md).

The working notes in `Doc/` (in Polish) are a chronological journal: older entries may no longer match the code. When this
document, the journal and the code disagree, trust the code. Most comments in the code are in Polish too.

## Contents

1. [Goal of the project](#1-goal-of-the-project)
2. [How the port is built](#2-how-the-port-is-built)
3. [How the radio works](#3-how-the-radio-works)
4. [Tasks, cores and priorities](#4-tasks-cores-and-priorities)
5. [Changes, file by file](#5-changes-file-by-file)
6. [Status of features](#6-status-of-features)
7. [Test programs](#7-test-programs-pico_tests)
8. [Pitfalls](#8-pitfalls)
9. [Workarounds W1–W14](#9-workarounds-w1w14)
10. [Diagnostics](#10-diagnostics)
11. [Flags and parameters](#11-flags-and-parameters)
12. [Known problems and further work](#12-known-problems-and-further-work)
13. [How to add a feature](#13-how-to-add-a-feature)

## 1. Goal of the project

yoRadio is an internet radio written for the ESP32. The goal is to run it on a **Raspberry Pi Pico 2 W** (RP2350, CYW43439
Wi-Fi, 520 KB SRAM, no PSRAM) with as much of the ESP32 functionality as possible.

The starting point is yoRadio 0.8.8 for the Waveshare ESP32-S3-Touch-LCD-1.54 board, kept in
`YORADIO_ESP32-S3-Touch-LCD-1.54/`. That directory is the reference and is never modified.

## 2. How the port is built

**The yoRadio core stays almost unchanged.** Whatever it expects from the ESP32 is supplied by separate libraries:

```text
YORADIO_PICO2W/src        yoRadio code (copy of the ESP32 version, small edits marked PICO)
        |
        +-- pico_compat    ESP32 / ESP-IDF API: FreeRTOS, ESP, Wi-Fi, Preferences, SPIFFS, SPI, Wire, EEPROM, SD, Serial
        +-- pico_audio     class Audio (ESP32-audioI2S interface) on arduino-audio-tools + libhelix
        +-- pico_irremote  IRremoteESP8266 with a Pico receive timer
        +-- pico_wifi      WiFi library of arduino-pico 6.4.0 with two fixes
        |
arduino-pico 6.4.0 + FreeRTOS SMP
```

The mechanisms that make this work, all set in `YORADIO_PICO2W/platformio.ini`:

- **Forced header.** `build_src_flags = -include pico_compat.h` puts the compatibility layer in front of every yoRadio source
  file. It also redefines three global names: `Serial` → `picoSerial`, `EEPROM` → `picoEEPROM`, `Wire` → `WireCompat`.
  Libraries are not affected, only project sources.
- **Local libraries** are linked with `symlink://../pico_…` in `lib_deps`. The entry `WiFi=symlink://../pico_wifi` replaces the
  library bundled with arduino-pico.
- **Excluded sources** (`build_src_filter`): `network/` (DLNA), `boards/` (Waveshare), `async-mqtt-client/` and
  `IRremoteESP8266/`. yoRadio still takes the IR *headers* from `src/IRremoteESP8266`; the compiled code comes from
  `pico_irremote`.
- **Linker wraps:** `helix_malloc` / `helix_free` (decoder memory, see W13) and `analogWrite` (backlight, see
  `src/pico/pico_board.cpp`).
- **Board hook.** `main.cpp` calls the optional function `yoradio_on_setup()` early in `setup()`. The Pico version of it is in
  `src/pico/pico_board.cpp` and sets the display SPI pins and the backlight PWM.

**Pins** are defined in one place, `YORADIO_PICO2W/myoptions.h`. `pico_compat` cannot see that file, so it asks for the SD and
EEPROM pins through two functions declared in `pico_compat/src/pin_config.h`. The library contains weak versions with default
pins (or pins from `-D` flags, as the test programs use), and `pico_board.cpp` overrides them with the values from `myoptions.h`.

## 3. How the radio works

### Start

`setup()` in `src/main.cpp`: `EEPROM.begin()` (looks for the I2C EEPROM) → IR and backlight → `yoradio_on_setup()` →
`config.init()` → `display.init()` → `player.init()` → `network.begin()` → web server, telnet, controls. If no saved network can
be joined, yoRadio starts its access point and only the web server and controls run.

### Internet station

1. A choice made on the web page, encoder, remote or telnet becomes a command in `playerQueue`. `Player::loop()`, called from
   `loop()`, takes it out and calls `Audio::connecttohost()`.
2. The `audionet` task opens the HTTP or HTTPS connection, follows redirects and resolves `.m3u` / `.pls` / `.asx` playlists. The
   decoder is chosen from Content-Type, then the file extension, then the first bytes.
3. `audionet` fills a 64 KB ring buffer in SRAM. Decoding starts when it is 25 % full.
4. The `audio` task moves data through the pipeline: Helix MP3 or AAC decoder → volume → 3-band equaliser (bypassed when flat) →
   balance / mono / VU meter → I2S → MAX98357A.
5. Events (station name, title, bitrate) go into a queue and are delivered by `Audio::loop()` in the yoRadio main loop, as in
   ESP32-audioI2S. They are never delivered from the audio or network task.
6. If no data arrives for 8 s, `audionet` reconnects by itself with growing delays.

### Web page

The page is served from LittleFS (`/www`) by ESP32Async ESPAsyncWebServer over RPAsyncTCP; live state goes over a WebSocket.
`netserver.loop()` runs only from `loop()` (`NETSERVER_LOOP1`), and WebSocket calls are executed in the lwIP task by
`PicoAsyncWebSocket`.

### Display

`DspTask` draws on the ILI9341 through Adafruit GFX over SPI0. Other tasks also send commands to the display (backlight,
rotation, inversion), so `PicoILI9341` holds a mutex for every transfer.

The XPT2046 touch shares SPI0. `loop()` reads it through `PicoXPT2046` (`src/pico/pico_touch.h`), which takes the display mutex
without waiting: while the display is drawing, the read is skipped and repeated 20 ms later. Waiting would raise the priority of
`DspTask` above the `audio` task. When T_IRQ is high (nobody is touching), SPI is not used at all.

### SD card

`core/sdmanager.cpp` uses an arduino-esp32 style `fs::SDFS` provided by `pico_compat/src/sd_compat.*` on top of SdFat, on SPI1.
Only the current folder is indexed, starting from `/music` if it exists, otherwise `/`. The folder playlist and index are stored
on the card. Playback goes through `Audio::connecttoFS()` and the same decoder pipeline.

### Where data is stored

| Data | Place |
|---|---|
| Settings and IR codes (1024 bytes) | AT24C128 on I2C0 if present, otherwise the flash EEPROM sector |
| Favourites (`Preferences`) | LittleFS, one file per namespace: `/nvs/<name>.kv` |
| Station list, Wi-Fi networks | LittleFS: `/data/playlist.csv`, `/data/wifi.csv` |
| Web page | LittleFS: `/www` |
| SD folder playlists and indexes | on the SD card, `/data/…` |

LittleFS is 1 MB (`board_build.filesystem_size`).

## 4. Tasks, cores and priorities

On the ESP32 `loop()` runs on core 1 and helper tasks on core 0. On the Pico, `loop()` and lwIP run on core 0. The wrapper of
`xTaskCreatePinnedToCore()` therefore **swaps the cores** (`YO_CORE_MAP`: ESP core 0 → Pico core 1 and the reverse), converts
stack sizes from bytes to words, and limits priorities to 29.

| Task | Pico core | Priority | Created in | Job |
|---|---|---|---|---|
| `LWIP` | 0 | 30 | arduino-pico | network stack; web server callbacks run here |
| `audionet` | 0 | 17 | `pico_audio/src/Audio.cpp` | stream connection, TLS, filling the ring buffer |
| `CORE0` = `loop()` | 0 | 16 | arduino-pico | player commands, web server loop, telnet, controls, audio events |
| `wifiev` | 0 | 2 | `pico_compat/src/wifi_compat.cpp` | emulates ESP32 Wi-Fi events by polling every 250 ms |
| `hangmon` | 1 | 29 | `pico_compat/src/hang_monitor.cpp` | watchdog, hang report, `[usage]` log |
| `audio` | 1 | 5 | `pico_audio/src/Audio.cpp` | decoding, sound processing, I2S |
| `syncTask` | 1 | 3 | `core/timekeeper.cpp` | short-lived: time and weather |
| `searchWiFi` | 1 | 3 | `core/network.cpp` | short-lived: looks for a network again |
| `conlog` | 1 | 3 | `pico_compat/src/serial_compat.cpp` | sends the boot log when a terminal connects |
| `DspTask` | 1 | 2 | `core/display.cpp` | display |

Interrupts: the encoder sampling timer (every 2 ms), the IR pin and the IR alarm are all set up in `setup()`, so they run on
core 0.

`audionet` has a higher priority than `loop()` on the same core. `pump()` therefore makes at most 16 reads and then sleeps, so
that it cannot starve `loop()`. While playing, `loop()` itself rests 1 ms per pass (`PL_QUEUE_TICKS 1`).

## 5. Changes, file by file

Edits in the yoRadio sources are small and marked `PICO` in a comment. To list them:

```bash
grep -rn "PICO" YORADIO_PICO2W/src --include=*.h --include=*.cpp
diff -r YORADIO_ESP32-S3-Touch-LCD-1.54/src YORADIO_PICO2W/src
```

### yoRadio core (`YORADIO_PICO2W/src`)

| File | Change | Reason |
|---|---|---|
| `core/options.h`, `core/optionschecker.h` | branch for `ARDUINO_ARCH_RP2040` | board check and LED definition |
| `core/display.h` | `setBrightnessPercent()` in the no-display variant | missing in the original; `config.cpp` calls it unconditionally |
| `core/config.cpp` | saving the brightness can be disabled with `PICO_BRIGHTNESS_NO_SAVE` | diagnostic switch, off by default |
| `core/player.cpp` | SD code inside `#ifdef USE_SD` | the original compiled only with an SD card |
| `core/sdmanager.cpp` | `picoGetNextFileName()` instead of `File::getNextFileName()` | the method does not exist in arduino-pico |
| `core/netserver.cpp`, `core/netserver.h` | `websocket` is a `PicoAsyncWebSocket`; `const AsyncWebParameter*`; footer link | thread safety; ESPAsyncWebServer 3.x API; link to this repository |
| `core/telnet.cpp` | `WiFiClient::clear()` only on the ESP32 | the method does not exist in arduino-pico |
| `core/touchscreen.cpp` | on RP2040 with the ILI9341 the touch object is `PicoXPT2046` | SPI0 shared with the display |
| `displays/displayILI9341.h`, `.cpp` | `yoDisplay` is `PicoILI9341`; optional `TFT_SPI_FREQ` | display mutex; adjustable SPI speed |
| `displays/conf/displayILI9341conf.h` | scrolling every 60 ms with a doubled step; `TITLE2_NO_SCROLL` | less drawing on core 1 |
| `displays/widgets/widgets.cpp` | scroll time 0 means "do not scroll" | needed by `TITLE2_NO_SCROLL` |
| `yoEncoder/yoEncoder.h`, `.cpp` | on RP2040 the class comes from `yoEncoder_pico.*` | contact bounce of the KY-040 |

### Files replaced or added in `YORADIO_PICO2W`

| File | Purpose |
|---|---|
| `myoptions.h` | the whole Pico configuration: pins, display, options |
| `platformio.ini` | environments, library versions, build flags |
| `src/pico/pico_board.cpp` | board hook, backlight, SD and EEPROM pins for `pico_compat` |
| `src/pico/pico_ili9341.h` | Adafruit_ILI9341 with a recursive mutex |
| `src/pico/pico_touch.h` | XPT2046 under the display mutex, T_IRQ, one calibration for both "Flip touch" settings |
| `src/yoEncoder/yoEncoder_pico.*` | encoder sampled by a hardware timer, same API as `yoEncoder` |
| `src/audioI2S/Audio.h` | includes `pico_audio` instead of ESP32-audioI2S |
| `src/AsyncWebServer/ESPAsyncWebServer.h` | includes the external library and defines `PicoAsyncWebSocket` |
| `data/www/*` | new look (`style.css`, `theme.css`), slider and station list fixes (`script.js`), footer link in the HTML pages |

The files in `data/www` are gzip-compressed (except `theme.css`): unpack, edit and pack them again, then run `uploadfs`.

### `pico_compat` – ESP32 API on arduino-pico

| File in `src/` | Provides |
|---|---|
| `pico_compat.h` | the forced header that includes everything below |
| `freertos_compat.*` | ESP-IDF task functions, core mapping, `portMUX`, `IRAM_ATTR` |
| `esp_compat.*` | `ESP` object, heap and chip info, `ps_malloc`, `log_x`, sleep stubs |
| `wifi_compat.*` | `WiFi` with ESP32 events and non-ESP8266 behaviour, `configTime()`, `getLocalTime()` |
| `Preferences.*` | NVS-style storage in LittleFS, written atomically |
| `SPIFFS.*`, `fs_lock.*` | `SPIFFS` object on LittleFS and one lock shared by all LittleFS access |
| `spi_wire_compat.*` | SPI pins set before `begin()`, `Wire.begin(sda, scl)`, 12-bit ADC |
| `eeprom_compat.*` | `EEPROM` in an I2C memory, with flash as fallback |
| `sd_compat.*` | `fs::SDFS` and `VFSImpl` on SdFat with a lock; only with `-DPICO_COMPAT_SD=1` |
| `serial_compat.*` | USB console that never blocks the program and keeps the first 4 KB of the log |
| `hang_monitor.cpp` | watchdog, hang report, HardFault record, `[usage]` log |
| `pin_config.h` | functions through which the program supplies the EEPROM and SD pins |
| `ESPmDNS.h`, `Update.h`, `driver/rtc_io.h`, `esp_*.h`, `NetworkUdp.h`, `sd_diskio.h`, `vfs_api.h`, `diskio_impl.h` | stubs and forwarding headers so that yoRadio compiles |

### Other libraries

| Library | Content |
|---|---|
| `pico_audio` | `src/Audio.h` is the interface used by yoRadio; everything else is hidden in `src/Audio.cpp` (struct `Pipeline`) |
| `pico_irremote` | IRremoteESP8266 2.9.0; only `src/IRrecv.cpp` is changed: a Pico hardware alarm ends the reception instead of the ESP32 timer |
| `pico_wifi` | WiFi library of arduino-pico 6.4.0; changed `src/include/ClientContext.h` (W12) and `src/WiFiClass.cpp` (W14) |
| `pico_compat_flash` | frozen copy of `pico_compat` from 2026-11-30, used only by the older tests; it receives no fixes |

## 6. Status of features

"Works" means that the result was confirmed on a real Pico 2 W.

| Feature | Status |
|---|---|
| MP3, AAC-LC, HE-AAC v1 over HTTP / HTTPS, playlists, ICY titles | works; some HTTPS servers are too slow, see [section 12](#12-known-problems-and-further-work) |
| Web page, WebSocket, telnet, access point mode, NTP time | works |
| ILI9341 display, PWM backlight on GP0 | works |
| Settings in the I2C EEPROM | works |
| SD card, MP3 / AAC | works with SDHC cards; some old cards up to 2 GB fail |
| KY-040 encoder, IR remote | works |
| SD and EEPROM pins taken from `myoptions.h` | works |
| Overclocking to 250 MHz | works, measured on a 48 kHz AAC station; no long-run or temperature test |
| Quick station changes (fixes W12 and W13, sample rate after a change) | works |
| Start to "Ready!" after every power-on (fix W14) | works |
| "Largest block" in `[usage]` | **compiles, but not yet confirmed on the Pico** |
| Weather, joining a second saved network when the first one is missing | code is compiled in; no test result recorded |
| Touch (XPT2046) | **compiles, but not yet confirmed in the radio on a Pico**; the panel itself passed test 05 |
| mDNS (`name.local`) | stub; use the IP address |
| OTA update | stub; upload over USB |
| MQTT, DLNA | not compiled |
| FLAC, HLS (`.m3u8`), spoken clock (Google TTS) | not supported |
| HE-AAC v2 | plays, but in mono |

## 7. Test programs (`pico_tests/`)

Every wrapper was first checked in its own small PlatformIO project and only then used in the radio. The projects are kept: they
are the quickest way to find out whether a fault is in the wiring, in a library or in the radio. Each has its own `README.md`
(in Polish) with wiring, console commands and pass criteria.

```bash
cd pico_tests/13_sd
pio run -t upload
pio device monitor
```

Uploading a test replaces the radio program. Afterwards upload the radio again from `YORADIO_PICO2W`.

| Test | What it is for | Default board | Compat library |
|---|---|---|---|
| `01_freertos_compat` | tasks on both cores, stack conversion, queues, mutexes, timer, interrupts with the ESP-IDF calls | Feather | flash |
| `02_esp_compat` | `ESP` object, heap and chip info, PSRAM allocation with fallback to SRAM, stub headers, restart | Feather | flash |
| `03_preferences` | `Preferences`: data types, limits, persistence after restart, writes from both cores | Feather | flash |
| `04_fs` | `SPIFFS` on LittleFS: files uploaded with `uploadfs`, speed, locking between cores | Feather | flash |
| `05_spi_wire_display` | ILI9341, XPT2046 touch with calibration, I2C scan, ADC; use it to check display wiring | Feather | flash |
| `05b_spi_wire_display_pwm` | copy of 05 that dims the backlight with PWM (GP0) while an image is shown | Pico 2 W | flash |
| `06_wifi_time` | connection, loss and return of the network, access point, scan, NTP time, HTTP from both cores | Pico 2 W | flash |
| `07a_audio_file` | `pico_audio` from LittleFS: MP3 and AAC, equaliser, balance, CPU load, effect of flash writes on sound | Feather | flash |
| `07a2_audio_file_eeprom_i2c` | copy of 07a with settings in the I2C EEPROM; shows that saving no longer disturbs the sound | Pico 2 W | current |
| `07b_stream` | internet radio without yoRadio: HTTP/HTTPS, playlists, ICY, reconnecting, detailed stream statistics | Pico 2 W | flash |
| `07c_audiotools_czysty` | plain arduino-audio-tools, and plain `WiFiClient` (`raw_*` environments), without our wrappers; tells whether a fault is ours | Pico 2 W | none |
| `08_webserver` | web server, WebSocket with several clients and file upload while the radio plays | Pico 2 W | flash |
| `09_eeprom_i2c` | detecting the I2C EEPROM, copying settings from flash, write time, verification | Pico 2 W | current |
| `13_sd` | SD card on SPI1: mounting at 20/10/4 MHz, folder list, read speed, playback, card removal, writing | Pico 2 W | current |
| `13b_sd_compat` | the SD wrapper with a copy of the yoRadio `sdmanager` logic, card check during playback | Pico 2 W | current |
| `13c_sd_diag` | read-only diagnosis of a card that does not mount: replies, error codes, block size, partitions, file read in small and large blocks | Pico 2 W | current |
| `14_encoder` | KY-040 with the original interrupt-driven yoRadio code; demonstrates the contact bounce problem | Pico 2 W | current |
| `14b_encoder_filtr` | KY-040 sampled every 2 ms with a bounce-proof decoder; this is the version used in the radio | Pico 2 W | current |
| `15_ir` | VS1838 receiver: protocol, code value, repeats, raw timings | Pico 2 W | current |
| `tools` | `build_stamp.py`, refreshes the build time shown by a test program (not a test) | – | – |

- *Feather* is the Adafruit Feather RP2350 HSTX with 8 MB PSRAM and no Wi-Fi, used for the early stages. For the Pico add
  `-e pico2w`, e.g. `pio run -e pico2w -t upload`.
- *Compat library*: `flash` = `pico_compat_flash`, `current` = `pico_compat`. A test marked `flash` does **not** check changes made
  in `pico_compat`.
- Tests that use Wi-Fi read the network name and password from `src/secrets.h`; `06_wifi_time/src/secrets.h.example` is the
  template. Do not commit the real file.

## 8. Pitfalls

**Cores and locking**

- Call `attachInterrupt()` only from core 0 (`setup()` or `loop()`). Called from a task on core 1 it hung that core.
- Call CYW43 driver functions (`cyw43_*`) only inside `lwip_callback()`. Called from another task they can deadlock with lwIP.
- ESPAsyncWebServer has no mutexes on RP2040. Do not send WebSocket data except through `PicoAsyncWebSocket`, and keep
  `NETSERVER_LOOP1` defined.
- Do not call yoRadio callbacks from audio or network tasks. Queue the event and let `Audio::loop()` deliver it. A program that
  uses `pico_audio` must call `audio.loop()`.
- SdFat, LittleFS and the display each have one lock. New code must use the wrappers, not the libraries directly.
- The display must use the default `SPI` object. Adafruit_SPITFT compares the pointer with `&SPI`; any other object ends up on
  SPI1 and hangs at start.

**Flash and memory**

- A write to flash stops both cores with interrupts off; `EEPROM.commit()` took about 40–60 ms. One I2S buffer must last longer than
  that, otherwise the sound crackles. This is why settings go to the I2C EEPROM.
- There is no PSRAM. The decoder needs up to 80 KB including one block of 51 KB, which a fragmented heap may not provide, so it has
  a permanent static area (W13). Avoid large allocations at every station change.
- `printf` with `%f` prints nothing without `-Wl,-u,_printf_float`.

**Pins**

- Do not use PWM on GP22: a PWM-driven backlight on this pin made the radio hang. The cause is not known; on GP0 the problem does
  not occur. GP23, 24, 25 and 29 belong to the Wi-Fi chip.
- I2S needs LRC = BCLK ± 1.
- `TS_SDA`/`TS_SCL` and `PICO_EEPROM_I2C_SDA`/`_SCL` describe the same I2C0 bus and must stay equal.

**Building and uploading**

- After changing `pico_compat.h` or a header it includes, run `pio run -t clean`. PlatformIO does not rebuild yoRadio sources when
  the forced header changes.
- `uploadfs` in `YORADIO_PICO2W` overwrites the whole file system: saved Wi-Fi networks, favourites and the edited station list.
- Tests with a file system also overwrite it. Test `07a2` even uses a different size (2 MB), so `uploadfs` of the radio is needed
  afterwards.
- PlatformIO keeps a single copy of arduino-pico. Tests `01`–`04` and `07a` do not pin the version, so building them may replace
  6.4.0 with another one.

## 9. Workarounds W1–W14

These are fixes for behaviour of external libraries. **Go through this table whenever arduino-pico, arduino-audio-tools or
arduino-libhelix is updated.** Most places are marked `WORKAROUND(Wn)` in the code; W12 and W14 are marked `PICO` in `pico_wifi`.
The full descriptions and check procedures are in `Doc/projekt.md`.

| ID | Where | What it works around | When to remove |
|---|---|---|---|
| W1 | `wifi_compat.*`: `stopAp()`, `ensureStaDefault()`, `mode()` | access point is not closed in AP-only mode and stays the default route | arduino-pico with PR #3653 |
| W2 | `wifi_compat.cpp`: `reconnect()` | `begin` in AP mode starts an access point with the station's credentials | when the core changes this behaviour |
| W3 | `wifi_compat.cpp`: `channel()` | wrong Wi-Fi channel number | when fixed in arduino-pico |
| W4 | `wifi_compat.cpp`: `disconnectReason()` | the reason code is always 255 | when the driver reports the reason |
| W5 | `wifi_compat.cpp`: `WIFI_COMPAT_REG_OFF_MS` | CYW43 left in a bad state after a hang | already inactive since 6.3; remove once no project uses an older core |
| W6 | `wifi_compat.*`: `WiFiCompatLock` | parallel calls to the Wi-Fi driver | may stay; review |
| W7 | `freertos_compat.h`: `YO_MAX_TASK_PRIORITY` | cores up to 6.2 have only 8 priorities | once all tests use 6.3 or newer |
| W8 | `fs_lock.*` | LittleFS without multitasking support up to 6.3 | review; 6.4.0 supports it |
| W9 | `Audio.cpp`: `copyOnce()` | `StreamCopy` reads files byte by byte | when fixed in arduino-audio-tools |
| W10 | `Audio.cpp`: `AUDIO_I2S_BUF_*` | interrupts are off during flash writes | permanent, hardware property |
| W11 | `Audio.cpp`: `AUDIO_TCP_QUICKACK` | experiment for slow HTTPS; did not help, off by default | can be removed |
| W12 | `pico_wifi/src/include/ClientContext.h` | received data list changed without a lock; probable cause of hangs when changing stations | when fixed in arduino-pico |
| W13 | `Audio.cpp`: `DecoderArena`, `GuardedAac`, `ArenaMp3`; `helix_*` wraps in `platformio.ini` | decoder start fails silently when memory is fragmented; Helix can loop or read out of bounds on damaged data | when fixed in both audio libraries |
| W14 | `pico_wifi/src/WiFiClass.cpp`: `*LowPowerMode()` | deadlock between the calling task and lwIP right after connecting | when fixed in arduino-pico |

### Updating arduino-pico

1. Change the version in `platform_packages` of `YORADIO_PICO2W/platformio.ini` and of the tests.
2. Copy `libraries/WiFi` from the new version into `pico_wifi` and apply the `PICO` changes again, or, if both errors are fixed
   upstream, delete `pico_wifi` and its line in `lib_deps`. `pico_wifi/README.md` gives the `diff` command.
3. Review the table above.
4. Run `pio run -t clean`, build, then repeat at least tests 06 and 07b and a series of quick station changes in the radio.

## 10. Diagnostics

The console is USB serial: `pio device monitor -f time`. Messages are in Polish.

### Load log `[usage]`

Printed every 5 s with `-DSHOW_LOG_USAGE` (also needs `-DPICO_HANG_MONITOR=1`; both are on):

```text
[usage] rdzeń0: …% + loop …% | rdzeń1: …% (audio …%, ekran …%) | RAM wolne … KB, największy blok … KB, min … KB
        | bufor …%, sieć … kb/s, pusty bufor …x, przerwy I2S …, wznowienia …
```

| Field | Meaning | What to look for |
|---|---|---|
| `rdzeń0`, `loop` | core 0 load without `loop()`, and `loop()` alone | – |
| `rdzeń1`, `audio`, `ekran` | core 1 load, share of the decoder and of the display | near 100 % means dropouts |
| `RAM wolne`, `min` | free heap now and its minimum | a steadily falling value means a leak |
| `największy blok` | largest block that can be allocated | much less than the free heap means fragmentation |
| `bufor`, `sieć` | ring buffer level, network speed | network slower than the station bitrate empties the buffer |
| `pusty bufor`, `przerwy I2S` | buffer ran empty; I2S got no data (since the last line) | an empty buffer points to the network; I2S gaps with a full buffer point to the CPU |
| `wznowienia` | reconnections | – |

### Hang monitor `[hangmon]`

- When `loop()` gets no CPU time for 5 s, a report is printed: every task with its state (`R` running, `G` ready, `B` blocked),
  priority, CPU share and free stack, plus the current step of the audio and network tasks.
- After 20 s the monitor restarts the Pico. The report is kept in RAM that survives the restart and is printed once a terminal is
  connected. If the monitor itself is stuck, the 8 s hardware watchdog restarts the board.
- A processor error (HardFault) is stored in the same way, with the `PC` and `LR` addresses. To turn an address into a source line
  use the ELF file **of exactly the same build**:

```bash
arm-none-eabi-addr2line -e .pio/build/pico2w_250mhz/firmware.elf -f -C <address>
```

### Other switches

`-DCORE_DEBUG_LEVEL=0…5` sets the amount of `log_x` output; `-DWIFI_COMPAT_TRACE=1` traces the Wi-Fi layer.

## 11. Flags and parameters

| Parameter | Where | Current value | Notes |
|---|---|---|---|
| `board_build.f_cpu` | `platformio.ini` | 250 MHz | 200 and 150 MHz environments exist; core voltage is not raised |
| `AUDIO_STREAM_BUFFER` | build flag | 64 KB | about 4 s at 128 kbit/s; rounded down to a power of 2 |
| `AUDIO_STREAM_PREBUFFER` | build flag | ¼ of the buffer | smaller = faster start, less reserve |
| `AUDIO_STREAM_STALL_MS` | build flag | 8000 | time without data before reconnecting |
| `AUDIO_I2S_BUF_FRAMES` × `AUDIO_I2S_BUF_COUNT` | build flag | 4096 × 3 | about 64 KB with the silence buffer, 279 ms delay; keep a single buffer longer than 60 ms |
| `AUDIO_NET_CORE` | build flag | 0 | core of `audionet` |
| `AUDIO_TLS_MFL`, `AUDIO_TCP_QUICKACK` | build flag | 0 | unsuccessful experiments that were followed by hangs; leave off |
| `PL_QUEUE_TICKS` | `myoptions.h` | 1 | 0 makes `loop()` spin and raises the load of both cores |
| `TITLE2_NO_SCROLL` | `myoptions.h` | 1 | track title does not scroll, saves CPU time |
| `NETSERVER_LOOP1` | `myoptions.h` | defined | required, see pitfalls |
| `WIFI_ATTEMPTS` | `myoptions.h` | 30 (15 s) | with the default 8 s the radio went to AP mode |
| `TFT_SPI_FREQ` | `myoptions.h` | not set (24 MHz) | lower it for a poor display connection |
| `TS_MODEL` | `myoptions.h` | `TS_MODEL_XPT2046` | comment it out to build without touch |
| `TS_IRQ` | `myoptions.h` | 14 | 255 = T_IRQ not connected, touch is then read every 20 ms |
| `TS_X_MIN` … `TS_Y_MAX` | `myoptions.h` | 365, 3600, 445, 3785 | touch calibration, measured with test 05 (command `t`) |
| `BRIGHTNESS_ONOFF`, `BRIGHTNESS_MAX_PERCENT` | `myoptions.h` | not set | backlight without PWM; limited brightness |
| `PICO_ENC_SAMPLE_US` | build flag | 2000 | 1000 gave false steps |
| `PICO_COMPAT_SD`, `PICO_SD_SPI1` | `platformio.ini` | on | SD support; must stay in `platformio.ini`, the library does not see `myoptions.h` |
| `PICO_EEPROM_I2C` | build flag | 1 | 0 = always use flash |

*Build flag* means that the default is in the library source and can be changed with `-DNAME=value` in `build_flags`.

## 12. Known problems and further work

**To confirm on the Pico**

- "Largest block" in `[usage]`: check that `największy blok` shows a sensible value and does not keep falling.

**Known problems**

- **HTTPS from SomaFM is limited to about 28 kbit/s**, so the sound breaks up. The same server works over HTTP. The limit also
  appears with a plain `WiFiClientSecure` (test `07c`, `raw_https`), so it is not caused by this port. Use the HTTP address.
- **Some old SD cards up to 2 GB do not mount** (`SD_CARD_ERROR_CMD12`): SdFat reads even one sector with the multi-block command.
  With `-DENABLE_DEDICATED_SPI=0` and reads of 512 bytes one such card worked in test `13c`; the radio does not use this.
- **PWM on GP22 makes the radio hang** for an unknown reason. The backlight is on GP0, where the problem does not occur.
- **`WiFi.begin()` blocks** for several seconds in arduino-pico, which the ESP32 version does not. `loop()` waits meanwhile.
- **Sound may break up while a file is uploaded** through the web page, as in the original yoRadio.

**Ideas for further work**

- Long test (hours) at 250 MHz, including temperature, and a test with the router switched off for 30 s.
- Test the XPT2046 touch in the radio: accuracy in the corners, and sound without breaks while swiping.
- Real mDNS on LEAmDNS instead of the stub.
- MQTT: the sources are present but not compiled.
- FLAC decoder from arduino-audio-tools; check CPU and RAM first.
- Faster display: Adafruit_SPITFT sends `fillRect` pixel by pixel on RP2040/RP2350; block writes were 2.3 times faster in test 05.
- Move tests 01–08 to the current `pico_compat` and drop `pico_compat_flash`.
- Report W2–W4, W9 and W12–W14 to the library authors.

## 13. How to add a feature

1. **Find what yoRadio needs.** Look for the ESP32 calls in `YORADIO_PICO2W/src/core` and compare with the ESP32 version. The
   first analyses are in `Doc/zaleznosci_esp32.md` and `Doc/analiza_*.md`.
2. **Write a test program** `pico_tests/NN_name` with its own `platformio.ini` and `README.md`: wiring, console commands, pass
   criteria. `13b_sd_compat` is a good pattern, because it runs a copy of the yoRadio logic.
3. **Put the replacement in a library** (`pico_compat` or a new `pico_…`), keeping the ESP32 interface, so that the core does not
   change. Do not modify `pico_compat_flash`.
4. **Decide on locking and the core** before enabling it in the radio: which tasks will call it ([section 4](#4-tasks-cores-and-priorities))
   and what happens during a flash write.
5. **Enable it in the radio:** pins and options in `myoptions.h`, libraries and flags in `platformio.ini`. If the core must change,
   keep the edit small and mark it `PICO`.
6. **Test in the radio while a station is playing** and compare the `[usage]` log before and after.
7. **Update this file**, `SOURCE.PL.md` and both READMEs; add decisions and measurements to `Doc/projekt.md`.
