# yoRadio for Raspberry Pi Pico 2 W

🇵🇱 [Polska wersja](README.PL.md)

## What this is

A port of **yoRadio** (an internet radio originally written for the ESP32) to the **Raspberry Pi Pico 2 W**
(RP2350, CYW43439 Wi-Fi, no PSRAM). The starting point is the ESP32 version in `YORADIO_ESP32-S3-Touch-LCD-1.54`
(<https://github.com/TomaszOp/YORADIO_ESP32-S3-Touch-LCD-1.54>; the reference – it is never modified).

[![YoRadio on Raspberry Pi Pico 2W](https://img.youtube.com/vi/U5Oj2onnHCs/hqdefault.jpg)](https://www.youtube.com/watch?v=U5Oj2onnHCs)

[Watch the video on YouTube](https://www.youtube.com/watch?v=U5Oj2onnHCs)




## Origin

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

## Design principle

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

## Directories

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

## pico_audio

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

## pico_compat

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

## pico_compat_flash

A frozen copy of `pico_compat` made on 2026-11-30, before the external I2C EEPROM was added: yoRadio settings are
kept only in flash. It is used by the older tests (01–08) so they keep working exactly as when they were passed.
It does not receive later fixes; new work goes into `pico_compat`.

## Tests (`pico_tests/`)

`pico_tests/` holds small separate PlatformIO projects, each checking one part of the port (Wi-Fi, display, audio, SD card,
encoder, IR and others). They are useful for checking the wiring of a single module. Each has its own `README.md` with wiring
and commands. The full list with the purpose of each test is in [SOURCE.md](SOURCE.md#7-test-programs-pico_tests).

## Hardware and wiring

All pins and connections are defined in [`myoptions.h`](YORADIO_PICO2W/myoptions.h).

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

> **Note: some old SD cards (up to 2 GB) do not work.** The SD icon is shown on the web page, but the radio cannot switch to
> the card, even though the same card works e.g. on an ESP32. The SdFat library stops reading with `SD_CARD_ERROR_CMD12`.
>
> **What to do:** use a newer SDHC/SDXC card (4 GB or larger) formatted as FAT32.
>
> You can check a card with the `pico_tests/13c_sd_diag` test (read-only). A possible workaround for an old card is the
> `-DENABLE_DEDICATED_SPI=0` flag plus reading files in 512-byte chunks. It was tried only in that test, with one card, and
> is not enabled in the radio.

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

**XPT2046 touch (optional)**

Resistive touch of the ILI9341 module, sharing SPI0 with the display:

| XPT2046 | Pico 2 W | Pin |
|---|---|---|
| T_CLK | GP18 (shared with display SCK) | 24 |
| T_DIN | GP19 (shared with display MOSI) | 25 |
| T_DO | GP16 (MISO) | 21 |
| T_CS | GP15 | 20 |
| T_IRQ | GP14 | 19 |

Touch is enabled as in the original yoRadio, by the line `#define TS_MODEL TS_MODEL_XPT2046` in
[`myoptions.h`](YORADIO_PICO2W/myoptions.h) (enabled by default). To turn it off, put `//` in front of that line and compile
again. The radio works normally with no touch panel connected.

Tap = start/stop (selects a station in the list), horizontal swipe = volume, vertical swipe = station list, hold for more than
1 s = station list ↔ player. If touches land diagonally opposite, change "Flip touch" on the web page: it should have the same
setting as "Flip screen".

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

**Free pins** (for buttons): GP1, GP2, GP3, GP22 (+ GP14, GP15, GP16 without XPT2046 touch). Do not use GP22 for PWM (it made the radio hang, the cause is not known). GP23, 24, 25, 29 are used by Wi-Fi.

## Building yoRadio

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

## Troubleshooting

Start with the console: `pio device monitor -f time` in `YORADIO_PICO2W`. The start log shows most wiring and Wi-Fi problems.
Compare the wiring with the tables in [Hardware and wiring](#hardware-and-wiring); a missing ground wire is easy to overlook.

| Symptom | What to check or do |
|---|---|
| The board does not start, or restarts by itself | Hold BOOTSEL while connecting USB and upload `pico2w_200mhz`. If that helps, the board is not stable at 250 MHz. |
| The radio does not join the Wi-Fi network | After failed attempts it starts its own access point `yoRadioAP` (password `12345987`). Connect to it, open `http://192.168.4.1/` and enter the network name and password again. |
| The web page does not open | Use the IP address of the radio; `.local` names do not work in this version. |
| The web page is empty or incomplete | Upload the files with `pio run -e pico2w_250mhz -t uploadfs`. This overwrites the saved Wi-Fi networks and station list. |
| The display is dark, white or shows rubbish | Check its power, LED (GP0), CS, DC and RESET wires, then run `pico_tests/05_spi_wire_display` with `-e pico2w`. |
| No sound | Check the volume, 5 V power and the BCLK, LRC and DIN wires (GP6, GP7, GP8). Leave SD and GAIN of the MAX98357A unconnected. |
| One station breaks up, others play well | If its address starts with `https://`, try `http://` (this helps with SomaFM). |
| AAC stations break up | Use `pico2w_250mhz`; slower clocks may not be enough for AAC at 48 kHz. |
| A station does not play at all | FLAC and HLS (`.m3u8`) are not supported. Use an MP3 or AAC address of the station. |
| Sound breaks up while a file is uploaded through the web page | This is normal and stops when the upload ends. |
| The SD card does not work | Use a FAT32 card with MP3 or AAC files. If there is a `music` folder on the card, only that folder is used. The SD icon on the web page does not mean that the card was found; look for `SD Not Found` in the console. Old cards up to 2 GB: see the note under the SD wiring table. Test: `pico_tests/13_sd`. |
| Settings are lost, or the sound crackles when they are saved | Look for the `EEPROM` line in the start log. If it says `brak pamięci I2C` (no I2C memory), check the power, ground, SDA and SCL wires of the AT24C128 module. |
| The encoder turns the wrong way | Swap the CLK and DT wires. |
| The encoder or the IR remote does not react | Both modules must be powered from 3.3 V. Tests: `pico_tests/14b_encoder_filtr`, `pico_tests/15_ir`. IR codes are assigned on the web page of the radio. |
| The radio hangs | Save the console log, especially the lines with `[hangmon]`; they show which task stopped. |

Limitations that cannot be fixed with settings or wiring are listed in
[Known problems and further work](SOURCE.md#12-known-problems-and-further-work) in SOURCE.md.

## Libraries used by the Pico version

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

## Licence

yoRadio ([e2002/yoradio](https://github.com/e2002/yoradio), [VaraiTamas/yoRadio](https://github.com/VaraiTamas/yoRadio))
is licensed under the **GNU General Public License v3.0**, so this port (`YORADIO_PICO2W`) is distributed under the same
licence. The wrapper libraries `pico_compat` and `pico_audio` are **GPL-3.0-or-later**; `pico_irremote` keeps the
LGPL-2.1 of IRremoteESP8266 (`pico_irremote/LICENSE`) and `pico_wifi` the LGPL-2.1 of arduino-pico
(`pico_wifi/LICENSE`). Full text: [`LICENSE`](LICENSE).
The libraries listed above keep their own licences.
