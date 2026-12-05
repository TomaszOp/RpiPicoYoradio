# Zależności yoRadio od ESP32 / ESP-IDF

Inwentaryzacja wykonana 2026-11-27 (tylko odczyt) na kodzie z `YORADIO_ESP32-S3-Touch-LCD-1.54`.

Zakres: `src/core`, `src/displays`, `src/network` (DLNA), `src/plugins`, `src/pluginsManager`, `src/boards`,
`src/main.cpp`, `yoRadio.ino`. Biblioteki dołączone do `src/` (audioI2S, AsyncWebServer, async-mqtt-client,
IRremoteESP8266, yoEncoder) opisane są osobno, na końcu.

Liczby w nawiasach oznaczają liczbę wystąpień w kodzie.

## API używane przez kod yoRadio

| Biblioteka / API | Pliki | Używane funkcje | Uwagi o odpowiedniku na Pico 2 W (arduino-pico) |
|---|---|---|---|
| **Preferences** (NVS) | core/presets.cpp | `begin`, `end`, `getString`, `putString`, `getUShort`, `putUShort`, `putUChar`, `isKey`, `remove` | Arduino-pico nie ma Preferences. Wrapper o tym samym interfejsie, np. na plikach w LittleFS (klucz → plik lub jeden plik key-value). Dotyczy tylko presetów. |
| **EEPROM** | core/config.cpp, config.h, main.cpp | `begin`, `read`, `write`, `put`, `commit` | Główne ustawienia (`config.store`) są w EEPROM. Arduino-pico ma EEPROM (emulacja we flash) z tym samym API, więc prawdopodobnie bez wrappera. |
| **WiFi.h** | core/network.cpp/.h, netserver.cpp, telnet.cpp/.h, commandhandler.cpp, timekeeper.cpp, display.cpp, mqtt.cpp, main.cpp, displays/nextion.cpp, network/dlna_* | `begin`, `status`, `isConnected`, `reconnect`, `disconnect`, `mode`, `getMode`, `softAP`, `softAPIP`, `localIP`, `gatewayIP`, `subnetMask`, `RSSI`, `SSID`, `scanNetworks`, `encryptionType`, `setSleep`, **`onEvent`** (2), klasy `WiFiClient`, `WiFiServer` (telnet), `WiFiUDP` (SSDP) | Arduino-pico ma zgodne `WiFi.h` (CYW43). Różnice: brak `WiFi.onEvent` i zdarzeń ESP (`ARDUINO_EVENT_*`), inne stałe szyfrowania i trybów. Potrzebna cienka warstwa zgodności. |
| **FreeRTOS** | core/player.cpp/.h, display.cpp, network.cpp, timekeeper.cpp, netserver.cpp, mqtt.cpp, controls.cpp, commandhandler.cpp, config.cpp, sdmanager.cpp, main.cpp, displays/nextion.cpp, displays/tools/commongfx.h, network/dlna_* | `xTaskCreatePinnedToCore` (6), `vTaskDelete` (4), `vTaskDelay` (21), `xQueueCreate/Send/Receive/Reset/Peek`, `uxQueueMessagesWaiting`, `xSemaphoreCreateMutex/Take/Give`, `xTimerCreate/Start`, `xPortGetCoreID`, `pdMS_TO_TICKS`, `portMAX_DELAY` | Arduino-pico ma opcjonalny FreeRTOS SMP (2 rdzenie). Brakuje `xTaskCreatePinnedToCore`: trzeba je zmapować na `xTaskCreateAffinitySet` albo makro. Szczegóły w sekcji niżej. |
| **SPIFFS** (FS) | core/config.cpp/.h, netserver.cpp, commandhandler.cpp, telnet.cpp, main.cpp, network/dlna_* | `begin`, `end`, `format`, `open` (29), `exists` (23), `remove` (21), `rename`, `totalBytes`, `usedBytes`, `fs::File` | Arduino-pico ma LittleFS z API `fs::FS`. Wystarczy alias `SPIFFS` → `LittleFS` (np. nagłówek `SPIFFS.h`). Trzeba sprawdzić, czy `totalBytes`/`usedBytes` są dostępne (w LittleFS przez `FSInfo`). |
| **SD / SD_MMC** | core/sdmanager.cpp/.h | `SDManager` dziedziczy po `fs::SDFS` albo `fs::SDMMCFS`. Używa `begin`, `open`, `exists` i iteracji katalogów. | Arduino-pico ma `SD.h` (SPI, na SdFat) oraz SDIO przez PIO (SdFat). Potrzebny wrapper klasy bazowej `SDManager`. |
| **Update** (OTA przez WWW) | core/netserver.cpp | `begin`, `write`, `end`, `hasError`, `getError`, `errorString`, `printError` | Arduino-pico ma `Updater` (OTA przez LittleFS) z podobnym API. Prawdopodobnie zgodne lub prawie zgodne. |
| **ArduinoOTA** | main.cpp | `begin`, `handle`, `setHostname`, `setPassword`, `getCommand` | Arduino-pico ma ArduinoOTA (espota zgodne). |
| **ESPmDNS** | core/network.cpp, netserver.cpp | `MDNS.begin` | Arduino-pico ma `LEAmDNS` (`MDNS.begin`), trzeba tylko zmienić nagłówek. |
| **HTTPClient** | network/dlna_desc.cpp, dlna_index.cpp | `begin`, `GET`, `POST`, `addHeader`, `getString`, `getStreamPtr`, `end` | Tylko DLNA. Arduino-pico ma `HTTPClient` z podobnym API. |
| **ESPAsyncWebServer + AsyncTCP** | core/netserver.cpp/.h, timekeeper.cpp, network/dlna_worker.cpp | `AsyncWebServer`, `AsyncWebServerRequest` (`send` 37, `url`, `getParam`, `hasParam`, `hasArg`, `arg`, `params`, `method`, `redirect`, `beginResponse(_P)`, `beginChunkedResponse`, `send_P`, `authenticate`, `requestAuthentication`, `client`, `_tempFile` – upload), `AsyncWebServerResponse`, **`AsyncWebSocket`** + `AsyncWebSocketClient`, **`AsyncClient`** (pogoda w timekeeper, DLNA) | Największy element do zastąpienia. Opcje: wersja AsyncTCP/ESPAsyncWebServer dla RP2040/RP2350 (np. khoih-prog AsyncWebServer_RP2040W, AsyncTCP_RP2040W) albo własny wrapper. Musi obsługiwać WebSocket i upload plików. |
| **AsyncMqttClient** | core/mqtt.cpp/.h | `setServer`, `setCredentials`, `onConnect`, `onDisconnect`, `onMessage`, `connect`, `connected`, `subscribe`, `publish` + `xTimerCreate` do ponownego łączenia | Działa na AsyncTCP, więc zależy od wyboru dla serwera WWW. Alternatywa: wrapper o tym API na PubSubClient. |
| **configTime / czas** | core/timekeeper.cpp, config.cpp, displays/nextion.cpp | `configTime` (9), `getLocalTime` | Arduino-pico ma NTP (`NTP.begin`) oraz `time()`, `setenv("TZ")`, `tzset`. `configTime` i `getLocalTime` trzeba dopisać jako wrapper. |
| **esp_* / ESP.*** | core/config.cpp/.h, controls.cpp, netserver.cpp, commandhandler.cpp, telnet.cpp, network.cpp, main.cpp | `ESP.restart` (15), `ESP.getEfuseMac` (ID chipu, nazwa mDNS), `ESP.getFreeHeap`, `getHeapSize`, `getPsramSize`, `getFreePsram`, `getChipModel`, `getChipRevision`, `getChipCores`, `esp_random`, `esp_task_wdt_add/reset`, `esp_err_t`, `esp_log` | Klasa `ESP` jest częściowo obecna w arduino-pico (`rp2040.reboot()`, `rp2040.getFreeHeap()` itd.). Potrzebny wrapper `ESP` z tymi metodami. Watchdog: `rp2040.wdt_begin/reset`. |
| **heap_caps / PSRAM** | core/telnet.cpp, config.cpp, timekeeper.cpp, displays/tools/psframebuffer.h | `heap_caps_get_free_size`, `heap_caps_get_largest_free_block`, `MALLOC_CAP_DEFAULT`, `psramFound`, `ps_calloc` | Arduino-pico ma `pmalloc`/`pcalloc` i informację o PSRAM na RP2350. Wrapper mapujący `ps_*` i `heap_caps_*`. |
| **Deep sleep** | core/controls.cpp, config.cpp | `esp_sleep_enable_ext1_wakeup`, `esp_sleep_enable_timer_wakeup`, `esp_deep_sleep_start`, `esp_sleep_get_wakeup_cause`, `esp_sleep_get_ext1_wakeup_status`, `rtc_gpio_*` (`driver/rtc_io.h`) | Na RP2350 nie ma odpowiednika 1:1 (dormant/sleep działa inaczej). Na start można dać atrapy (stub) albo wyłączyć tę funkcję. |
| **Ticker** | core/netserver.cpp | tylko zakomentowany | Nie dotyczy. |
| **analogWrite** (podświetlenie) | core/display.cpp, config.cpp | `analogWrite` | Standardowe Arduino. Działa na Pico (PWM). |
| **Wire, SPI** | core, displays, boards | standardowe | Działają na Pico. Trzeba tylko inaczej przypisać piny (`setSDA/setSCL`, `setRX/setTX/setSCK`). |
| **IRremoteESP8266** (dołączone) | core/controls.cpp, options.h, main.cpp | `IRrecv` | Biblioteka zależy od timerów ESP. Na Pico trzeba wrappera lub innej biblioteki (np. IRremote). Opcjonalne. |
| **Kodek ES8311** (`src/boards/ws_s3_lcd154`) | es8311.cpp/.h | `esp_err_t`, `esp_log`, `esp_check`, `driver/gpio.h`, `hal/i2c_types.h` | Nie przenosimy, bo zgodnie z ustaleniami używamy zwykłego DAC I2S. |

## Biblioteka audio (`audioI2S`, klasa `Audio`)

`Player` w `core/player.h` **dziedziczy po `Audio`** (`class Player : public Audio`). Wrapper audio musi więc
dostarczyć klasę `Audio` o tym samym interfejsie.

- **Konstruktor:** `Audio(bool internalDAC, uint8_t channelEnabled)` dla wariantu I2S.
  Warianty VS1053 nie są używane.
- **Metody wywoływane z core:**
  - `loop` (46 wywołań, w tym przez `Audio::loop()`),
  - `isRunning` (22),
  - `setTone` (15),
  - `setBalance` (7),
  - `setVolume` (6, w tym `setVolume(v, 0)`),
  - `inBufferFilled` (4),
  - `connecttohost` (4),
  - `getVUlevel` (3),
  - `getAudioFilePosition` (3),
  - `connecttoFS` (2),
  - `stopSong`,
  - `setVolumeSteps`,
  - `setPinout` (z MCLK),
  - `setConnectionTimeout`,
  - `getAudioFileDuration`,
  - `getAudioCurrentTime`,
  - `forceMono`.
- **Zwrotne informacje** (`core/audiohandlers.h`): przez `Audio::msg_t` / `my_audio_info()` przychodzą bitrate,
  nazwa stacji, StreamTitle, opis ICY, tagi ID3, EOF, błędy i postęp.
  Wrapper musi generować te same komunikaty.
- **Wnętrze biblioteki (do zastąpienia w całości):** `driver/i2s_std.h`, `esp_dsp.h`, `NetworkClient(Secure)`,
  `FFat`, `SD_MMC`, `psram_unique_ptr`, własne zadanie FreeRTOS (`xTaskCreate` w Audio.cpp), dekodery
  MP3/AAC/FLAC/Vorbis/Opus/WAV.

## Wykorzystanie FreeRTOS

**Zadania** (6 wywołań `xTaskCreatePinnedToCore`):

| Zadanie | Plik | Rdzeń |
|---|---|---|
| `DspTask` (odświeżanie wyświetlacza) | core/display.cpp | 0, prio 2, stos 4 KB |
| `syncTask` (synchronizacja czasu i pogody) | core/timekeeper.cpp | 0, prio 3 |
| `searchWiFi` (2 miejsca) | core/network.cpp | 0, prio 3, stos 4 KB |
| `TaskCore0` | displays/nextion.cpp | rdzeń przeciwny do bieżącego |
| `dlna_worker` | network/dlna_worker.cpp | – |

Zadania wewnątrz bibliotek: `async_tcp` (AsyncTCP, `xTaskCreateUniversal`) i zadanie audio w Audio.cpp.
Pętla `loop()` Arduino (player, sterowanie, serwer) działa na rdzeniu 1.

**Pozostałe obiekty:**

- **Kolejki:** 5 (`playerQueue` 5, `displayQueue` 5, `nsQueue` 20, nextion 10, DLNA 1).
- **Mutexy:** 2 (DLNA HTTP, SPIFFS w DLNA).
- **Timery programowe:** 1 (ponowne łączenie MQTT).
- **portMUX / sekcje krytyczne:** w `yoEncoder`.
- **Opóźnienia:** `vTaskDelay` (21 miejsc).

**Wniosek:** yoRadio jest zbudowane na FreeRTOS (zadania, kolejki między modułami, przypinanie do rdzeni).
Najmniej zmian w rdzeniu da FreeRTOS SMP w arduino-pico plus nagłówek zgodności
(`xTaskCreatePinnedToCore` → `xTaskCreateAffinitySet`, `xPortGetCoreID` → `get_core_num()`,
`portMUX_TYPE` → `critical_section` lub `taskENTER_CRITICAL`).
