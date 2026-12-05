# Analiza: Wi-Fi i czas

Data: 2026-11-27. Analiza tylko na odczyt.

**Źródła:**

- kod yoRadio z `YORADIO_ESP32-S3-Touch-LCD-1.54/src`,
- arduino-pico 6.1.0: `libraries/WiFi/src` (`WiFiClass.h/.cpp`, `WiFiNTP.h`), `cores/rp2040/cyw43_wrappers.cpp`.

Wszystko poniżej sprawdziłem w tych źródłach, chyba że opis zaznacza [wiedza].

**Klasyfikacja:**

| Klasa | Znaczenie |
|---|---|
| **OK** | identyczne, działa bez zmian |
| **MAP** | prosty `#define` lub funkcja inline |
| **WRAP** | wymaga kodu |
| **STUB** | atrapa |
| **BRAK** | brak odpowiednika |

## 1. Wi-Fi: użycie w yoRadio i odpowiedniki

| API (ESP32) | Miejsca | arduino-pico 6.1.0 | Klasa |
|---|---|---|---|
| `WiFi.begin(ssid, pass)` | network.cpp:99 | `begin(ssid, pass)`. Uwaga: w arduino-pico jest **blokujące** (czeka na połączenie), a nieblokujące to `beginNoBlock`. yoRadio samo czeka w pętli na `status()`, więc należy mapować na `beginNoBlock`. | MAP |
| `WiFi.mode(WIFI_OFF/STA/AP)`, `getMode()` | network.cpp:64–110, 209; telnet.cpp:478 | jest (`WiFiMode_t` z `WIFI_OFF/STA/AP/AP_STA`) | OK |
| `WiFi.softAP(ssid, pass)`, `softAPIP()` | network.cpp:210; display.cpp:261; telnet.cpp:24, 479 | jest. AP+STA też jest obsługiwane (WiFiClass.cpp:35, 67). | OK |
| `WiFi.status()` + `WL_CONNECTED/WL_DISCONNECTED/WL_IDLE_STATUS` | network.cpp:79–118; telnet.cpp | jest. Wartości zwracane przez sterownik CYW43 trzeba sprawdzić w teście: yoRadio czeka na `WL_DISCONNECTED` i `WL_IDLE_STATUS` (network.cpp:88, 93). | OK (test) |
| `WiFi.isConnected()` | mqtt.cpp:76 | jest | OK |
| `WiFi.disconnect(true)` | network.cpp:63, 77; telnet.cpp:503 | `disconnect(bool wifi_off)` | OK |
| **`WiFi.reconnect()`** | network.cpp:58 (w handlerze utraty połączenia) | **brak** | WRAP: `disconnect()` + `beginNoBlock(ostatnie ssid, pass)` |
| **`WiFi.setSleep(false)`** | network.cpp:185 | brak, jest `noLowPowerMode()`. Arduino-pico **samo wyłącza oszczędzanie energii** przy `begin` (WiFiClass.cpp:110, 243). | MAP → `noLowPowerMode()` |
| **`WiFi.onEvent(cb, ARDUINO_EVENT_WIFI_STA_GOT_IP / _DISCONNECTED)`**, typy `WiFiEvent_t`, `WiFiEventInfo_t` | network.cpp:186–187; handlery network.cpp:25–60 (`WiFiReconnected`, `WiFiLostConnection`) | **brak** zdarzeń | WRAP: emulacja (rozdział 4) |
| `WiFi.scanNetworks()`, `SSID(i)`, `RSSI(i)`, `encryptionType(i)` | telnet.cpp:414–425 | jest (`scanNetworks(bool async)`) | OK |
| **`WIFI_AUTH_OPEN`** | telnet.cpp:425 | brak (arduino-pico ma `ENC_TYPE_NONE`) | MAP |
| `WiFi.RSSI()`, `SSID()`, `localIP()`, `subnetMask()`, `gatewayIP()` | display, telnet, timekeeper, netserver, mqtt, nextion | jest (`SSID()` zwraca `const String&`) | OK |
| `WiFiServer` (telnet, port 23), `WiFiClient` | telnet.h:23 i inne | jest | OK |
| `WiFiUDP` | network/dlna_ssdp.h:11 (DLNA) | jest (`WiFiUdp.h`) | OK |
| `NetworkUdp.h` | main.cpp:27 (pod `USE_OTA`) | brak; przy braku OTA nieużywane (`USE_OTA false`). Zatwierdzony nagłówek `NetworkUdp.h` → `WiFiUdp.h` i tak go pokrywa. | OK |
| `WiFiClientSecure` | biblioteka audio (arduino-audio-tools), HTTPClient DLNA | jest (BearSSL, `setInsecure`) | OK |
| `WiFiMulti`, `esp_wifi_*`, `DNSServer` (captive portal), `setHostname`, `setAutoReconnect` | **nieużywane** w yoRadio (grep) | – | – |

**Uwaga do mDNS** (osobny wiersz w tabeli): `MDNS.begin` w network.cpp/netserver.cpp → LEAmDNS w arduino-pico.

## 2. Czas: użycie w yoRadio i odpowiedniki

| API | Miejsca | arduino-pico 6.1.0 | Klasa |
|---|---|---|---|
| **`configTime(gmtOffset, dstOffset, server1[, server2])`** (wersje z 3 i 4 argumentami) | config.cpp:605, 608, 699, 1251, 1253; nextion.cpp:254–265 | **Konflikt.** `WiFiNTP.h:106` definiuje **makro** `configTime(timeout, tzoffsec, server1, server2)` → `NTP.begin(server1, server2, timeout)`. Semantyka jest inna (pierwszy argument to timeout, offsety są ignorowane), a wersja z 3 argumentami **się nie skompiluje**. | WRAP: `#undef configTime` w `pico_compat` + własne `configTime(long gmt, int dst, const char* s1, const char* s2 = nullptr)`, które ustawia strefę (rozdział 4) i woła `NTP.begin(s1[, s2])` |
| **`getLocalTime(struct tm*, timeout)`** | timekeeper.cpp:284 | **brak** | WRAP: `time()` + `localtime_r`. Zwraca `false`, dopóki rok < 2020 (czas niezsynchronizowany), z pętlą do `timeout` ms. |
| `mktime`, `strftime`, `localtime`, `time` | timekeeper, rtcsupport, network, telnet, widgets, clock_tts | newlib | OK |
| `setenv("TZ")`/`tzset` | nieużywane bezpośrednio (strefa idzie przez offsety `configTime`) | newlib obsługuje TZ w formacie POSIX [wiedza] | – |
| RTC DS3231 (`class RTC : public RTC_DS3231`, RTClib) | rtcsupport.h:10, config.cpp:87, timekeeper.cpp:226/291, network.cpp:175 | RTClib działa na Wire w arduino-pico [wiedza]. Opcjonalne (`RTC_MODULE` wyłączone w myoptions). | OK |
| `sntp_*`, `configTzTime` | nieużywane | – | – |

## 3. Specyfika CYW43439 / arduino-pico

- **Oszczędzanie energii:** arduino-pico przy `begin` ustawia `noLowPowerMode()`, więc dla strumieniowania jest dobrze.
  Mapowanie `setSleep(false)` → `noLowPowerMode()` gwarantuje to jawnie.
- **AP + STA jednocześnie:** obsługiwane (druga instancja lwIP dla AP, WiFiClass.cpp:35).
  yoRadio używa samego AP tylko w trybie konfiguracji, gdy nie ma znanej sieci.
- **Skanowanie przy połączeniu:** `scanNetworks()` jest dostępne. Wpływ na trwający strumień (CYW43 przełącza
  kanały) jest [wiedza/szac.] krótki, ale może wywołać przerwę. Skan robi tylko telnet na żądanie, więc to niekrytyczne.
- **Kod kraju:** domyślnie `CYW43_COUNTRY_WORLDWIDE` (`cyw43_wrappers.cpp:113`, można zmienić przez `-DWIFICC=...`).
  Dla Polski: `CYW43_COUNTRY_POLAND` (kanały 1–13).
- **`begin` blokujące:** opisane w rozdziale 1. Mapowanie na `beginNoBlock`, bo yoRadio ma własną pętlę z timeoutem
  i animacją na ekranie.

## 4. Proponowany wrapper (`pico_compat/wifi_compat.h/.cpp`)

**Klasa** (np. `WiFiCompat`, z obiektem `WiFi` przez `#define` albo przez cienką nakładkę):

- `begin(ssid, pass)` → `beginNoBlock`; zapamiętuje ssid/pass do `reconnect()`,
- `reconnect()` → `disconnect()` + `beginNoBlock(zapamiętane)`,
- `setSleep(bool)` → `noLowPowerMode()` / `defaultLowPowerMode()`,
- **`onEvent(cb, event)`** → rejestruje callback. Typy `WiFiEvent_t` (`ARDUINO_EVENT_WIFI_STA_GOT_IP`,
  `ARDUINO_EVENT_WIFI_STA_DISCONNECTED`) i `WiFiEventInfo_t` są atrapami.

**Emulacja zdarzeń:**

- Małe zadanie FreeRTOS (rdzeń 1, niski priorytet, co 250–500 ms) śledzi przejścia
  `status()` / `localIP()`:
  - `!= WL_CONNECTED` → `WL_CONNECTED` z niezerowym IP: wywołuje `GOT_IP`,
  - `WL_CONNECTED` → inny stan: wywołuje `DISCONNECTED`.
- Callbacki są wywoływane w kontekście tego zadania, tak jak na ESP32 (zadanie zdarzeń Wi-Fi).
  Handlery yoRadio robią `delay(100)`, `display.putRequest` i `player.sendCommand`, a to kolejki FreeRTOS, więc jest to bezpieczne.

**Stałe:** `WIFI_AUTH_OPEN` → `ENC_TYPE_NONE`.

**Czas** (`pico_compat/time_compat.h`):

- `#undef configTime` + własne `configTime(gmt, dst, s1, s2 = nullptr)`:
  - strefa: `setenv("TZ", "<-gmt-dst>", 1); tzset();`, czyli strefa stała z offsetu, jak na ESP32,
  - `NTP.begin(s1[, s2])`.
- `getLocalTime(tm*, timeout = 5000)`.

## 5. Do zatwierdzenia

1. **Emulacja `WiFi.onEvent`** zadaniem FreeRTOS śledzącym `status()`/IP (zdarzenia GOT_IP i DISCONNECTED,
   odpytywanie co około 500 ms, rdzeń 1, niski priorytet). **Rekomendacja: tak.** Handlery yoRadio bez zmian.
2. **`WiFi.begin` → `beginNoBlock`** oraz `reconnect()` jako `disconnect` + `beginNoBlock` z zapamiętanymi danymi.
   **Rekomendacja: tak** (yoRadio ma własną pętlę oczekiwania).
3. **`setSleep(false)` → `noLowPowerMode()`** (oszczędzanie energii wyłączone, ważne dla strumienia).
   **Rekomendacja: tak.**
4. **Kod kraju CYW43:** `-DWIFICC=CYW43_COUNTRY_POLAND` w platformio.ini zamiast WORLDWIDE.
   **Rekomendacja: tak** (pełne kanały 1–13).
5. **`configTime`:** `#undef` makra arduino-pico i własna funkcja zgodna z ESP32 (offsety → TZ + `NTP.begin`).
   **Rekomendacja: tak**, bo bez tego kod się nie skompiluje.
6. **`getLocalTime`:** własna implementacja (`time` + `localtime_r`, ważność od roku 2020, timeout).
   **Rekomendacja: tak.**
7. **RTC DS3231:** bez zmian (RTClib), opcjonalnie jak w wersji ESP32. **Rekomendacja: tak.**

## 6. Decyzje (zatwierdzone 2026-11-27)

- [x] **1.** Emulacja `WiFi.onEvent` zadaniem FreeRTOS (GOT_IP, DISCONNECTED, co około 500 ms, rdzeń 1, niski priorytet).
- [x] **2.** `WiFi.begin` → `beginNoBlock`; `reconnect()` = `disconnect` + `beginNoBlock` z zapamiętanymi danymi.
- [x] **3.** `setSleep(false)` → `noLowPowerMode()`.
- [x] **4.** `-DWIFICC=CYW43_COUNTRY_POLAND`.
- [x] **5.** `#undef configTime` + własna funkcja zgodna z ESP32 (offsety → TZ + `NTP.begin`).
- [x] **6.** Własne `getLocalTime` (`time` + `localtime_r`, ważność od 2020, timeout).
- [x] **7.** RTC DS3231 bez zmian (RTClib), opcjonalnie.
