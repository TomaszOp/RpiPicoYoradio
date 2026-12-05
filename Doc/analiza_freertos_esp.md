# Analiza: nagłówek zgodności FreeRTOS i wrapper ESP.* / esp_*

Data: 2026-11-27. Analiza tylko na odczyt.

**Źródła:**

- Kod yoRadio z `YORADIO_ESP32-S3-Touch-LCD-1.54`.
- Zainstalowany **arduino-pico 6.1.0**: `~/.platformio/packages/framework-arduinopico`.
  - `cores/rp2040/freertos/FreeRTOSConfig.h`,
  - `freertos-main.cpp`, `freertos-lwip.cpp`,
  - `FreeRTOS-Kernel/portable/ThirdParty/GCC/RP2350_ARM_NTZ/non_secure/portmacro.h`,
  - `RP2040Support.h`,
  - pico-sdk.

Wszystko poniżej sprawdziłem w źródłach, chyba że opis zaznacza inaczej.

**Klasyfikacja:**

| Klasa | Znaczenie |
|---|---|
| **OK** | identyczne, działa bez zmian |
| **MAP** | prosty `#define` lub funkcja inline |
| **WRAP** | wymaga kodu |
| **STUB** | atrapa |
| **BRAK** | brak odpowiednika |

## 1. FreeRTOS w arduino-pico (stan faktyczny)

**Włączenie.** W PlatformIO FreeRTOS włącza flaga `-DPIO_FRAMEWORK_ARDUINO_ENABLE_FREERTOS`. Builder definiuje wtedy `__FREERTOS=1`.

**Konfiguracja** (`FreeRTOSConfig.h`):

- `configNUMBER_OF_CORES 2`
- `configUSE_CORE_AFFINITY 1`
- `configTICK_RATE_HZ 1000`, tak jak na ESP32, więc `portTICK_PERIOD_MS` = 1
- `configMAX_PRIORITIES 8`. Na ESP-IDF jest 25.
- `configMAX_TASK_NAME_LEN 10`, więc dłuższe nazwy zadań zostaną obcięte.
- `configUSE_TIMERS 1`, zadanie timerów ma priorytet 2
- `configUSE_MUTEXES 1`, `configUSE_RECURSIVE_MUTEXES 1`, `configUSE_COUNTING_SEMAPHORES 1`
- `configSUPPORT_STATIC_ALLOCATION 1`, `configSUPPORT_DYNAMIC_ALLOCATION 1`
- `configTASK_NOTIFICATION_ARRAY_ENTRIES 4`
- `INCLUDE_uxTaskGetStackHighWaterMark 1`, `INCLUDE_xTaskGetCurrentTaskHandle 1`, `INCLUDE_vTaskDelete 1`
- `configCHECK_FOR_STACK_OVERFLOW 2`

**Zadania systemowe arduino-pico:**

| Zadanie | Rdzeń | Priorytet | Uwagi |
|---|---|---|---|
| `CORE0`: `setup()` + `loop()` | 0 | 4 (`configMAX_PRIORITIES/2`) | `loop()` jest wywoływane w pętli **bez oddawania czasu** (`while(1){ loop(); __loop(); }`). |
| `CORE1`: `setup1()/loop1()` | 1 | 4 | Tworzone **tylko**, gdy program definiuje `setup1` albo `loop1`. |
| `LWIP` (stos sieciowy CYW43/lwIP) | 0 | 6 | |
| `IdleCore0/1` | po jednym na rdzeń | 7 | Używane przy zapisie do flash. |

**Rdzenie.** Na ESP32 `loop()` działa na rdzeniu 1 z priorytetem 1, a Wi-Fi na rdzeniu 0.
Na Pico jest odwrotnie: `loop()` **i** lwIP działają na rdzeniu 0, a rdzeń 1 jest wolny, jeśli nie ma `loop1`.

**Funkcje SMP:**

- `xTaskCreateAffinitySet(fn, name, depth, param, prio, uxCoreAffinityMask, &handle)`
- `vTaskCoreAffinitySet(handle, mask)`, gdzie maska `1<<rdzeń`
- `portGET_CORE_ID()` → `get_core_num()`

**Funkcje, których nie ma (sprawdzone w źródłach):**

- `xTaskCreatePinnedToCore`, `xTaskCreateStaticPinnedToCore`, `xTaskCreateUniversal`
- `xPortGetCoreID`
- `portMUX_TYPE` / `portMUX_INITIALIZER_UNLOCKED`
- `portENTER_CRITICAL(mux)` z argumentem. Na Pico `portENTER_CRITICAL()` jest **bez argumentu**,
  a `portENTER_CRITICAL_FROM_ISR()` zwraca maskę, którą trzeba przekazać do `EXIT`.

**Jednostki stosu.** Na ESP-IDF głębokość stosu podaje się w **bajtach** (`StackType_t` = `uint8_t`).
W FreeRTOS na RP2350 podaje się ją w **słowach** po 4 bajty (`StackType_t` = `uint32_t`).

## 2. FreeRTOS: użycie w yoRadio

### 2.1 Zadania (`xTaskCreatePinnedToCore` i warianty)

| Zadanie | Miejsce | Stos (ESP, bajty) | Prio | Rdzeń ESP | Klasa | Uwagi |
|---|---|---|---|---|---|---|
| `DspTask` | core/display.cpp:68 | `CORE_STACK_SIZE` = 4096 | 2 | 0 (`DSP_TASK_CORE_ID`) | MAP | |
| `syncTask` | core/timekeeper.cpp:184 | `SYNC_STACK_SIZE` = 4096 | 3 | 0 (`SYNC_TASK_CORE`) | MAP | |
| `searchWiFi` (×2) | core/network.cpp:130, 167 | 4096 | 3 | 0 (`SEARCH_WIFI_CORE_ID`) | MAP | |
| `TaskCore0` (Nextion) | displays/nextion.cpp:57 | 4096 | 4 | `!xPortGetCoreID()` | MAP | Tylko dla ekranu Nextion, u nas nieużywane. |
| `dlna_worker` | network/dlna_worker.cpp:282 | 24 KB | 2 | 0 | MAP | Tylko przy `USE_DLNA`. |
| `PeriodicTask` (audio) | audioI2S/Audio.cpp:7689, `xTaskCreateStaticPinnedToCore` | 3500 (statyczny) | 4 | 1 (`m_audioTaskCoreId`) | – | Znika razem z biblioteką audio, którą zastąpi wrapper. |
| `async_tcp` | AsyncWebServer/AsyncTCP.cpp:238, `xTaskCreateUniversal` | 5120 | 3 | 0 (`CONFIG_ASYNC_TCP_RUNNING_CORE`) | – | Zależy od decyzji w sprawie serwera WWW. |

Usuwanie zadań: `vTaskDelete(NULL)` w display.cpp:64, timekeeper.cpp:61, network.cpp:141 i nextion.cpp:32 → **OK**.

### 2.2 Pozostałe API FreeRTOS

| Symbol | Miejsca | Klasa | Uwagi |
|---|---|---|---|
| `vTaskDelay` | 21 w yoRadio (sdmanager, config, netserver, display, nextion, commongfx.h, dlna_*); 20 w audioI2S | OK | Tick = 1 ms, więc `vTaskDelay(50)` = 50 ms, tak jak na ESP. |
| `pdMS_TO_TICKS`, `portMAX_DELAY`, `pdTRUE`, `pdPASS` | wiele | OK | |
| `xQueueCreate` / `Send` / `Receive` / `Reset` / `Peek`, `uxQueueMessagesWaiting` | player.cpp (5), display.cpp (5), netserver.cpp (20), main.cpp `irQueue` (4), nextion.cpp (10), dlna_worker.cpp (6) | OK | Standardowe API. |
| `QueueHandle_t`, `TaskHandle_t`, `SemaphoreHandle_t`, `TimerHandle_t`, `BaseType_t` | wiele | OK | |
| `xQueueHandle` (stara nazwa typu) | AsyncTCP | MAP | Tylko jeśli zostaje AsyncTCP. `#define xQueueHandle QueueHandle_t`, o ile `deprecated_definitions.h` tego nie zapewnia. **Do sprawdzenia.** |
| `xSemaphoreCreateMutex`, `Take`, `Give` | dlna_worker.cpp:277/279, dlna_http_guard.h; async-mqtt-client; audioI2S | OK | |
| `xSemaphoreCreateBinary` | AsyncTCP, audioI2S | OK | |
| `xSemaphoreTakeRecursive` / `GiveRecursive` | audioI2S | OK | `configUSE_RECURSIVE_MUTEXES 1`. Uwaga: audioI2S używa ich na mutexie utworzonym przez `xSemaphoreCreateMutex`, a nie `CreateRecursiveMutex`. Na Pico `configASSERT` może to wychwycić. Nieistotne, jeśli audioI2S zostanie zastąpione. |
| `xTimerCreate` / `xTimerStart` | mqtt.cpp:21, 77 | OK | `configUSE_TIMERS 1`. |
| `uxTaskGetStackHighWaterMark` | audioI2S | OK | Wynik w słowach, nie w bajtach. |
| `xPortGetCoreID()` | nextion.cpp:57, controls.cpp:373 (zakomentowane) | MAP | `#define xPortGetCoreID() ((BaseType_t)get_core_num())` |
| `portMUX_TYPE`, `portMUX_INITIALIZER_UNLOCKED`, `portENTER_CRITICAL_ISR(&mux)` / `portEXIT_CRITICAL_ISR(&mux)` | yoEncoder.h:23–24, yoEncoder.cpp:14/78 | WRAP | Inna sygnatura niż na Pico, szczegóły w rozdziale 4. |
| `IRAM_ATTR` | yoEncoder.cpp:10, audioI2S | MAP | W arduino-pico jest zdefiniowany tylko w `PolledTimeout.h`. W nagłówku zgodności: `#ifndef IRAM_ATTR` / `#define IRAM_ATTR` (pusty) albo `__not_in_flash_func`. |
| `TimerCallbackFunction_t` (rzutowanie) | mqtt.cpp:21 | OK | |
| powiadomienia zadań, `xTaskGetCurrentTaskHandle`, grupy zdarzeń, ringbuffer | – | – | Nieużywane w yoRadio. |
| `esp_task_wdt_*` | dlna_worker.cpp (zakomentowane), AsyncTCP (gdy `CONFIG_ASYNC_TCP_USE_WDT`=0, nieaktywne) | STUB | Pico ma tylko sprzętowy watchdog całego układu (`rp2040.wdt_begin/wdt_reset`), nie dla pojedynczych zadań. |

## 3. ESP.* / esp_*: użycie w yoRadio

| Symbol | Miejsca | Klasa | Odpowiednik na Pico |
|---|---|---|---|
| `ESP.restart()` | 15× (telnet, commandhandler ×4, netserver ×4, config ×4, network, main) | MAP | `rp2040.reboot()` |
| `ESP.getEfuseMac()` | config.h:390 i config.cpp:1408 (`getChipId()`, nazwa mDNS „yoradio-xxxx”); async-mqtt-client:54 (ClientId) | WRAP | MAC z `WiFi.macAddress(mac)`, spakowany do `uint64_t` w kolejności bajtów jak na ESP (bajt 0 = najmłodszy). Alternatywa: `pico_get_unique_board_id()` (pico/unique_id.h). |
| `ESP.getFreeHeap()` | config.cpp:1441 | MAP | `rp2040.getFreeHeap()` |
| `ESP.getHeapSize()` | config.cpp:1440 | MAP | `rp2040.getTotalHeap()` |
| `ESP.getPsramSize()` | config.cpp:1409, 1443 | MAP | `rp2040.getTotalPSRAMHeap()`. Zwraca 0 bez PSRAM, wymaga `RP2350_PSRAM_CS` w definicji płytki. |
| `ESP.getFreePsram()` | config.cpp:1444 | MAP | `rp2040.getFreePSRAMHeap()` |
| `psramFound()` | config.cpp:1442; audioI2S (25×) | MAP | `rp2040.getTotalPSRAMHeap() > 0` |
| `ESP.getChipModel()` | config.cpp:1409 | MAP | stała `"RP2350"` |
| `ESP.getChipRevision()` | config.cpp:1409 | MAP | `rp2350_chip_version()` z pico-sdk |
| `ESP.getChipCores()` | config.cpp:1409 | MAP | `2` |
| `ESP.getMaxAllocHeap()` | async-mqtt-client Helpers.hpp:42 (`GET_FREE_MEMORY`) | WRAP | Brak bezpośredniego odpowiednika. Przybliżenie przez `mallinfo()` albo po prostu `rp2040.getFreeHeap()`. |
| `ESP.getChipId`, `ESP.wdtFeed`, `ESP.getMaxFreeBlockSize` | async-mqtt-client | – | Tylko gałąź ESP8266 albo zakomentowane, więc nieużywane. |
| `esp_random()` | config.h:407 | MAP | `get_rand_32()` (pico/rand.h) albo `rp2040.hwrand32()` |
| `heap_caps_get_free_size(MALLOC_CAP_DEFAULT)` | telnet.cpp:204, timekeeper.cpp:35; audioI2S | MAP | `rp2040.getFreeHeap()`. Dla `MALLOC_CAP_SPIRAM`: `getFreePSRAMHeap()`. |
| `heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT)` | telnet.cpp:205, timekeeper.cpp:36 | WRAP | Brak odpowiednika. Przybliżenie: `mallinfo().fordblks` albo wolny heap. Służy tylko do diagnostyki. |
| `heap_caps_check_integrity_all` | audioI2S | STUB | `true` |
| `ps_malloc` / `ps_calloc` | psframebuffer.h:58; audioI2S (26 + 4) | MAP | `pmalloc` / `pcalloc` (Arduino.h arduino-pico, RP2350 z PSRAM) |
| `esp_timer_get_time()` | audioI2S (4) | MAP | `time_us_64()` |
| `esp_err_t`, `ESP_OK` | yoRadio tylko w `boards/ws_s3_lcd154` (odpada); AsyncTCP, audioI2S | MAP | `typedef int esp_err_t; #define ESP_OK 0` |
| `log_e/w/i/d/v` | player.cpp:110, 373; audioI2S (60+); AsyncTCP; async-mqtt-client (47) | MAP | Arduino-pico ich nie definiuje. Makra na `Serial.printf` zależne od `CORE_DEBUG_LEVEL` albo puste. |
| `#include "esp_log.h"`, `"esp_task_wdt.h"`, `"esp_heap_caps.h"` | yoEncoder.cpp:5, dlna_worker.cpp:8, telnet.cpp:8 (zakomentowane) | STUB | Puste nagłówki o tych nazwach w katalogu zgodności, żeby nie zmieniać `#include` w rdzeniu. |
| `ESP_ARDUINO_VERSION`, `ESP_ARDUINO_VERSION_VAL`, `_MAJOR/_MINOR/_PATCH` | config.h:43, main.cpp:26 (wybór `NetworkUdp.h` / `WiFiUdp.h`), config.cpp:1406, nextion.cpp:47 | MAP | Zdefiniować jako `ARDUINO_PICO_MAJOR/MINOR/REVISION`. Uwaga: ≥3.0.0 włącza `ESP_ARDUINO_3` i `<NetworkUdp.h>`, a tego nagłówka nie ma w arduino-pico. Trzeba ustawić wersję < 3 albo dostarczyć `NetworkUdp.h` → `WiFiUdp.h`. **Do decyzji.** |
| `ARDUINO_ESP32S3_DEV`, `CONFIG_IDF_TARGET_ESP32` | options.h:276, 590; optionschecker.h:16; myoptions.h | MAP | `myoptions.h` wymusza `ARDUINO_ESP32S3_DEV`, co włącza gałąź S3 w options.h (`#define VSPI FSPI`, `ESP_S3C3`). Do decyzji: udawać S3 albo dodać gałąź Pico (to minimalna zmiana rdzenia). |
| `esp_sleep_*`, `esp_deep_sleep_start`, `rtc_gpio_*` (`driver/rtc_io.h`) | controls.cpp, config.cpp | STUB | Zgodnie z wcześniejszą analizą; osobny wiersz w tabeli bibliotek. |

## 4. Proponowany projekt warstwy zgodności

Katalog `pico_compat/` jest dodany do ścieżki include (`-I pico_compat`) i dołączany przed resztą
(np. `-include pico_compat/pico_compat.h` w `build_flags`).

```
pico_compat/
  pico_compat.h          // dołącza poniższe, wymuszany przez -include
  freertos_compat.h      // FreeRTOS: ESP-IDF API → SMP RP2350
  esp_compat.h           // klasa EspClass + obiekt ESP, esp_random, heap_caps, ps_*, log_*, esp_err_t, wersje
  esp_log.h              // pusty / przekierowanie do esp_compat.h
  esp_task_wdt.h         // stub
  esp_heap_caps.h        // przekierowanie do esp_compat.h
  driver/rtc_io.h        // stub (sleep)
```

### freertos_compat.h

- **Mapowanie numeru rdzenia** przez makro konfiguracyjne `YO_CORE_MAP(c)`. Na start proponuję
  `ESP 0 → Pico 1` i `ESP 1 → Pico 0`, żeby zachować rozdział „zadania pomocnicze z dala od `loop()`”.
  `tskNO_AFFINITY` → maska `0x3`.
- **`xTaskCreatePinnedToCore`:**

  ```cpp
  static inline BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char* name,
        uint32_t stackBytes, void* p, UBaseType_t prio, TaskHandle_t* h, BaseType_t core) {
      return xTaskCreateAffinitySet(fn, name, (stackBytes + 3) / 4, p, YO_PRIO_MAP(prio),
                                    core == tskNO_AFFINITY ? 0x3 : (1u << YO_CORE_MAP(core)), h);
  }
  ```

  Przelicza bajty na słowa i obcina priorytet do `configMAX_PRIORITIES-1`.
- **`xTaskCreateUniversal`** jako analogiczne inline. **`xTaskCreateStaticPinnedToCore`** jako inline na
  `xTaskCreateStaticAffinitySet`; tylko jeśli coś z tego zostanie.
- **`xPortGetCoreID()`** → `get_core_num()`.
- **`portMUX_TYPE`:**

  ```cpp
  struct portMUX_TYPE { UBaseType_t isrMask; };
  #define portMUX_INITIALIZER_UNLOCKED {0}
  #define portENTER_CRITICAL(m)     taskENTER_CRITICAL()
  #define portEXIT_CRITICAL(m)      taskEXIT_CRITICAL()
  #define portENTER_CRITICAL_ISR(m) ((m)->isrMask = taskENTER_CRITICAL_FROM_ISR())
  #define portEXIT_CRITICAL_ISR(m)  taskEXIT_CRITICAL_FROM_ISR((m)->isrMask)
  ```

  Sekcje krytyczne SMP w RP2350 blokują oba rdzenie spinlockiem, więc semantyka jest zachowana.
  Wariant awaryjny: `critical_section_t` z pico-sdk (wymaga inicjalizacji w czasie działania).
- **`IRAM_ATTR`** pusty, `xQueueHandle` → `QueueHandle_t`.

### esp_compat.h

- **`class EspClass`** z metodami:
  - `restart()`,
  - `getFreeHeap()`, `getHeapSize()`, `getMaxAllocHeap()`,
  - `getPsramSize()`, `getFreePsram()`,
  - `getEfuseMac()`,
  - `getChipModel()`, `getChipRevision()`, `getChipCores()`,
  - `getCpuFreqMHz()` (`rp2040.f_cpu()/1e6`).

  Do tego `extern EspClass ESP;`, a w `esp_compat.cpp` jedna definicja.
- **Funkcje wolne:**
  - `esp_random()`, `esp_timer_get_time()`, `psramFound()`,
  - `ps_malloc/ps_calloc` → `pmalloc/pcalloc`,
  - `heap_caps_get_free_size/largest_free_block` z `MALLOC_CAP_DEFAULT/SPIRAM`,
  - `heap_caps_check_integrity_all`,
  - `esp_err_t`/`ESP_OK`.
- **Makra:** `log_e/w/i/d/v` (`CORE_DEBUG_LEVEL`) i wersje `ESP_ARDUINO_VERSION*`.

## 5. Ryzyka

1. **Jednostki stosu.** Jeśli `xTaskCreatePinnedToCore` zostanie zmapowane bez dzielenia przez 4,
   każde zadanie dostanie 4× więcej pamięci (np. DLNA 24 KB → 96 KB) i heap się wyczerpie.
   Ten sam problem dotyczy bibliotek, które piszą „words”, a faktycznie podają bajty.
2. **Priorytety i rdzeń 0.** `loop()` na Pico ma priorytet 4 i nie oddaje czasu. Pętla `loop()` yoRadio nie
   wywołuje `delay`/`vTaskDelay`. Zadania yoRadio przypięte do rdzenia 0 z priorytetem ≤ 4 (`DspTask` 2,
   `syncTask` 3, `searchWiFi` 3) **nie dostałyby czasu procesora**. Dlatego trzeba je przenieść na rdzeń 1
   (proponowane `YO_CORE_MAP`) albo dodać `yield`/`vTaskDelay(1)` w `loop()`. Na ESP `loop()` miało priorytet 1.
3. **Wi-Fi/lwIP na rdzeniu 0.** lwIP (priorytet 6) działa na rdzeniu 0 razem z `loop()`. Wywołania sieciowe
   z zadań na rdzeniu 1 przechodzą przez blokadę lwIP arduino-pico (`freertos-lwip`). Trzeba sprawdzić
   wydajność przy strumieniu audio.
4. **Sygnatura sekcji krytycznych.** `portENTER_CRITICAL(&mux)` z ESP nie skompiluje się wprost na Pico;
   rozwiązuje to nagłówek. Długie sekcje krytyczne blokują oba rdzenie, a w ISR enkodera są krótkie.
5. **Mniej priorytetów (8 zamiast 25).** Priorytety yoRadio (2–4) mieszczą się. Priorytety bibliotek
   trzeba obciąć (`YO_PRIO_MAP`), a priorytet 6 jest zajęty przez lwIP.
6. **Nazwy zadań** są obcinane do 10 znaków. Nie ma to wpływu na działanie.
7. **Brak watchdoga per zadanie.** `esp_task_wdt` dostaje stub, a ewentualny watchdog całego systemu to
   `rp2040.wdt_*`.
8. **Gałęzie warunkowe ESP** w `options.h`/`config.h`/`main.cpp` (`ARDUINO_ESP32S3_DEV`,
   `ESP_ARDUINO_VERSION ≥ 3`). Wymagają decyzji: udajemy ESP przez makra albo dodajemy gałąź Pico.
9. **Mutexy w audioI2S.** Rekurencyjne `Take` na zwykłym mutexie mogą wywołać `configASSERT`.
   Nieistotne, jeśli audioI2S zostanie zastąpione.

## 6. Decyzje (zatwierdzone 2026-11-27)

- [x] FreeRTOS włączany flagą `PIO_FRAMEWORK_ARDUINO_ENABLE_FREERTOS`.
- [x] Katalog `pico_compat/` z nagłówkami jak w rozdziale 4, wymuszony przez `-include`.
- [x] Mapowanie rdzeni `YO_CORE_MAP`: ESP0→Pico1, ESP1→Pico0.
- [x] Przeliczanie stosu bajty→słowa i obcinanie priorytetów w nagłówku.
- [x] `ESP_ARDUINO_VERSION`: **wariant b**. Dostarczamy własny `NetworkUdp.h` (→ `WiFiUdp.h`) w `pico_compat/`.
- [x] Gałąź płytki: **wariant b**. Dodajemy gałąź Pico w `options.h` (i `optionschecker.h`). To świadoma, minimalna zmiana rdzenia.
