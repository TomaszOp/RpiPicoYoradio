# Etap 02: esp_compat

## Cel

Sprawdzić, że funkcje systemowe ESP32 używane przez rdzeń yoRadio działają na Pico 2 W przez warstwę
`pico_compat/src/esp_compat.h/.cpp`:

- `ESP.*`: `restart`, heap, PSRAM, `getEfuseMac`, `getChipModel/Revision/Cores`, `getCpuFreqMHz`, `getFlashChipSize`,
- `psramFound`, `ps_malloc`/`ps_calloc` (PSRAM, a bez PSRAM zwykły `malloc`), `heap_caps_*`,
- `esp_random`, `esp_timer_get_time`, `log_e/w/i/d/v`,
- atrapy nagłówków `esp_log.h`, `esp_task_wdt.h`, `esp_heap_caps.h`, `driver/rtc_io.h`, `NetworkUdp.h`.

Test zawiera fragmenty rdzenia yoRadio: `getChipId()` z `config.h`, log startowy z `config.cpp`
i warunek `ESP_ARDUINO_VERSION` z `main.cpp`.

## Sprzęt

Raspberry Pi Pico 2 W i kabel USB.

Dla testu PSRAM potrzebna jest płytka RP2350 z PSRAM. Taka płytka ma pin CS PSRAM (`RP2350_PSRAM_CS`)
zdefiniowany w swoim wariancie arduino-pico, jak Feather RP2350 niżej.
Na zwykłej Pico 2 W test pokazuje PSRAM = 0 i sprawdza tylko przejście `ps_malloc` na SRAM (bufor 64 KB).

## Płytka testowa: Adafruit Feather RP2350 HSTX z 8 MB PSRAM (bez Wi-Fi)

Środowisko `feather_rp2350_psram`:

- Płytka `adafruit_feather_rp2350_hstx` z arduino-pico.
- **PSRAM CS = GPIO8** (zdefiniowane w wariancie płytki), rozmiar PSRAM wykrywany przy starcie.
- LED: GPIO7, NeoPixel: GPIO21.

Wgrywanie przez USB:

```bash
pio run -e feather_rp2350_psram -t upload
```

```bash
pio device monitor
```

Jeśli wgrywanie się nie uda: przytrzymaj **BOOT**, naciśnij **RESET**, puść BOOT (płytka zgłosi się jako dysk
`RP2350`) i ponów komendę albo skopiuj `.pio/build/feather_rp2350_psram/firmware.uf2` na ten dysk.

Domyślne środowisko (`pio run` bez `-e`, także przycisk Upload w VS Code) to **`feather_rp2350_psram`**.
Dla Pico 2 W użyj `-e pico2w` albo zmień `default_envs = pico2w` w `platformio.ini`.

Na Featherze (bez Wi-Fi):

- `getEfuseMac()` zwraca 48 bitów z **unikalnego ID pamięci flash** zamiast MAC Wi-Fi.
  Chip ID i nazwa `yoradio-xxxx` mają być stałe między restartami.
- Sprawdzenie `NetworkUDP` jest pomijane (`[----]`).
- Test PSRAM alokuje pełne **640 KB** w PSRAM. Oczekiwany wynik: `PSRAM found!`, `Total PSRAM` około 8 MB.

## Jak uruchomić (Pico 2 W)

```bash
pio run -e pico2w -t upload
```

```bash
pio device monitor
```

Po wyniku wpisz `r` i Enter: płytka zrestartuje się przez `ESP.restart()`,
a po starcie pokaże przyczynę resetu „programowy (ESP.restart)”.

## Oczekiwany wynik

- Log jak w yoRadio: `chip: model: RP2350 | rev: ... | id: ... | cores: 2 | psram: ...`, heap i PSRAM, MAC
  oraz nazwa `yoradio-xxxx`.
- Wszystkie linie `[OK  ]`.
- Logi `log_e`, `log_w`, `log_i` widoczne, a `log_d` i `log_v` nie (`CORE_DEBUG_LEVEL=3`).
- `WYNIK ETAPU 02: ZALICZONY`.

## Kryterium zaliczenia

- Wszystkie sprawdzenia mają `OK`.
- Chip ID i nazwa `yoradio-xxxx` są takie same po każdym restarcie.
- Na płytce z PSRAM: bufor 640 KB (jak bufor strumienia audio) zapisuje się i czyta bez błędów, a wolna PSRAM spada.
- `ESP.restart()` restartuje płytkę (przyczyna resetu: programowy).
- Nagłówki ESP-IDF dołączane przez rdzeń yoRadio kompilują się bez zmian.
