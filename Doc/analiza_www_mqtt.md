# Analiza: serwer WWW (ESPAsyncWebServer/AsyncTCP) i MQTT

Data: 2026-11-27. Analiza tylko na odczyt.

**Źródła:**

- kod yoRadio z `YORADIO_ESP32-S3-Touch-LCD-1.54/src` (dołączony `src/AsyncWebServer`, około 8 tys. linii, oraz `src/async-mqtt-client`),
- arduino-pico 6.1.0: `cores/rp2040/lwip_wrap.cpp`, `freertos/freertos-lwip.cpp`, `include/lwipopts.h`,
  `libraries/WebServer`, `libraries/Hash`, `cores/rp2040/libb64`.

Oznaczenia: [wiedza] = z mojej wiedzy, niesprawdzone lokalnie; [szac.] = szacunek.

## 1. Jak yoRadio używa serwera WWW

`core/netserver.cpp`:

- **Trasy:**
  - `on("/", HTTP_ANY, handleIndex)`,
  - `onNotFound`,
  - `onFileUpload(handleUpload)`,
  - 7 tras DLNA (`/dlna/*`, `/playlist/*`),
  - `serveStatic("/", SPIFFS, "/www/")` (pliki `.gz`).
- **Żądania:** `url`, `method`, `getParam`/`hasParam` (POST i GET), `arg`/`hasArg`, `params`, `authenticate` /
  `requestAuthentication` (opcjonalne HTTP auth), `redirect`.
- **Odpowiedzi:** `send` (37 wywołań), `send_P`, `beginResponse(_P)`, `beginChunkedResponse`, `addHeader`.
- **Upload** (`handleUpload`, netserver.cpp:899–970):
  - playlista i wifi.csv przez `/data/tmpfile.txt`,
  - pliki WWW do `/www/`,
  - `/update` (OTA, u nas stub),
  - `request->_tempFile`.
- **WebSocket** `/ws` (`AsyncWebSocket`):
  - `onEvent(onWsEvent)`,
  - `textAll` (wysyłka do wszystkich: stan, tytuł, głośność itd.), `text(clientId)`,
  - `count`, `cleanupClients`, `closeAll`,
  - własny ping co 15 s.
- **`AsyncClient` (surowy klient TCP):**
  - pogoda w `timekeeper.cpp:311–330` (`onConnect`, `onData`, `onError`, `onDisconnect`),
  - DLNA (`dlna_worker.cpp`).

## 2. Od czego zależy AsyncTCP (dołączony, `AsyncTCP.cpp` 1387 linii)

- **Surowe API lwIP:**
  - `tcp_new_ip_type`, `tcp_arg`, `tcp_recv`, `tcp_sent`, `tcp_err`, `tcp_poll`, `tcp_accept`, `tcp_write`,
    `tcp_output`, `tcp_recved`, `tcp_close`, `tcp_abort`, `tcp_bind`, `tcp_listen_with_backlog`, `tcp_connect`,
  - `dns_gethostbyname`, `pbuf_*`.
- **`tcpip_api_call`** (25×) i `lwip/priv/tcpip_priv.h`. To mechanizm ESP-IDF/lwIP z wątkiem tcpip (`NO_SYS=0`).
- **Zadanie FreeRTOS `async_tcp`** (`xTaskCreateUniversal`, prio 3, rdzeń 0) z kolejką zdarzeń.
- **Pozostałe:** `esp_task_wdt` (wyłączony przez `CONFIG_ASYNC_TCP_USE_WDT 0`), `sdkconfig.h`, `LWIP_CORE_LOCK_QUERY_HOLDER`.
- **ESPAsyncWebServer poza TCP:**
  - SHA1 do handshake WebSocket (`mbedtls/sha1.h`) oraz base64 (`libb64`),
  - MD5 do HTTP Digest (`mbedtls/md5.h`, WebAuthentication.cpp),
  - `rom/ets_sys.h`.

**arduino-pico 6.1.0 (sprawdzone):**

- `lwipopts.h`: **`NO_SYS 1`**, więc nie ma wątku tcpip ani `tcpip_api_call`.
- `lwip_wrap.cpp` **opakowuje surowe API** (`__wrap_tcp_*`, `__wrap_pbuf_*`, `__wrap_dns_*`, `__wrap_udp_*`).
  Pod FreeRTOS wywołania trafiają przez kolejkę do zadania `LWIP` (rdzeń 0, prio 6), dlatego **są bezpieczne
  z dowolnego zadania i rdzenia**.
- Callbacki lwIP (`recv`/`sent`/`err`/`poll`/`accept`) wykonują się w kontekście zadania `LWIP`.
- **Na tym samym mechanizmie działa `WiFiClient` arduino-pico**, więc droga jest sprawdzona.
- `cores/rp2040/libb64`: jest. Biblioteka `Hash` (SHA1): jest. `MD5Builder`: jest.

## 3. Warianty dla Pico

### a) Port dołączonego AsyncTCP na lwIP z arduino-pico (ESPAsyncWebServer bez zmian w API)

- **Zmiany:**
  - usunąć `tcpip_api_call` (25 miejsc) i wywoływać `tcp_*` bezpośrednio, bo arduino-pico i tak kieruje je do zadania LWIP,
  - `xTaskCreateUniversal` → compat FreeRTOS,
  - usunąć `sdkconfig.h`, `esp_task_wdt`, `LWIP_CORE_LOCK_*`,
  - w ESPAsyncWebServer: SHA1 → `Hash`, MD5 → `MD5Builder`, `libb64` jest, usunąć `rom/ets_sys.h`.
- **Nakład [szac.]:** około 150–300 zmienionych linii w AsyncTCP + kilkanaście w ESPAsyncWebServer.
- **Ryzyka:**
  - zależności czasowe i blokady: callback w zadaniu LWIP plus kolejka zdarzeń AsyncTCP,
  - konieczność testu obciążeniowego (WebSocket + strumień audio jednocześnie).
- **Zalety:**
  - `netserver.cpp`, `timekeeper.cpp` (`AsyncClient`), DLNA i MQTT bez zmian,
  - kod znany i działający w yoRadio.

### b) Gotowe porty [wiedza]

- **khoih-prog AsyncTCP_RP2040W + AsyncWebServer_RP2040W:**
  - pisane pod Pico W i starsze arduino-pico, bez FreeRTOS,
  - repozytoria autora są **zarchiwizowane** (około 2023),
  - zgodność z arduino-pico 6.x i RP2350 niepewna.
  - **Odradzam.**
- **ESPAsyncWebServer z organizacji ESP32Async (dawniej mathieucarbou) + RPAsyncTCP (ayushsharma82):**
  - nowszy fork z obsługą RP2040/RP2350 przez RPAsyncTCP, aktywnie rozwijany,
  - API zbliżone, ale **nowsze niż wersja dołączona do yoRadio** (różnice m.in. w `AsyncWebSocket`, nagłówkach
    i upload), więc zmiany w netserver.cpp byłyby prawdopodobne,
  - dojrzałość na RP2350 średnia.
  - Do sprawdzenia, jeśli wariant a) napotka problemy.

### c) Synchroniczny `WebServer` z arduino-pico + biblioteka WebSockets (Links2004) + wrapper emulujący API Async

- Wrapper musiałby emulować `AsyncWebServerRequest` (37× `send`, parametry, upload z `_tempFile`, chunked,
  `serveStatic` z `.gz`), `AsyncWebSocket` oraz osobno `AsyncClient` (pogoda, DLNA).
- **Nakład [szac.]:** około 1–2 tys. linii.
- **Ryzyka:**
  - obsługa synchroniczna w `loop()` blokuje rdzeń 0 przy dłuższych żądaniach,
  - MQTT i pogoda wymagałyby osobnych zamienników.
- **Najdroższy wariant.**

## 4. MQTT

- `core/mqtt.cpp/.h` jest kompilowany tylko przy `MQTT_ROOT_TOPIC`, które pochodzi z pliku `mqttoptions.h`.
  **Tego pliku w projekcie nie ma, więc MQTT jest obecnie wyłączone.**
- `async-mqtt-client` działa na AsyncTCP (`AsyncClient`), więc przy wariancie a) działa bez zmian
  (poza `ESP.getEfuseMac` w ClientId, który pokrywa `esp_compat`).
- **Alternatywa:** wrapper API `AsyncMqttClient` na PubSubClient (synchroniczny, użytkownik ma go w projekcie
  RadioFM). Potrzebny tylko, gdyby AsyncTCP nie działał.

## 5. Ryzyka wspólne

- **Rdzeń 0:** zadanie LWIP (prio 6), `loop()` (prio 4) i `async_tcp`. Zgodnie z mapowaniem ESP0→Pico1 zadanie
  `async_tcp` trafi na rdzeń 1. Callbacki i tak przechodzą przez zadanie LWIP na rdzeniu 0.
- **Pamięć:**
  - każde połączenie WebSocket/HTTP to bufory (kilka KB),
  - przy wielu przeglądarkach naraz plus TLS audio SRAM może być ciasna,
  - limit klientów WebSocket (np. 2–3) do ustawienia.
- **Wydajność `serveStatic` z LittleFS** przy jednoczesnym strumieniu: do sprawdzenia w teście.

## 6. Do zatwierdzenia

1. **Wariant serwera WWW: a)** port dołączonego AsyncTCP na lwIP arduino-pico (bez `tcpip_api_call`, wywołania
   `tcp_*` przez wrapper arduino-pico) + drobne zmiany w ESPAsyncWebServer (SHA1/MD5/base64 z arduino-pico).
   API dla yoRadio bez zmian.
   **Rekomendacja: a).** Plan awaryjny: b) ESP32Async ESPAsyncWebServer + RPAsyncTCP.
2. **`AsyncClient`** (pogoda, DLNA) korzysta z tego samego portu AsyncTCP. **Rekomendacja: tak** (wynika z pkt 1).
3. **MQTT:** zostaje opcjonalne (wyłączone, bo brak `mqttoptions.h`). Po porcie AsyncTCP `async-mqtt-client` bez zmian.
   PubSubClient tylko awaryjnie. **Rekomendacja: tak, MQTT poza MVP.**
4. **Limit klientów WebSocket** (np. 3) i test obciążeniowy (WWW + WebSocket + strumień HTTPS jednocześnie)
   w ramach prototypu. **Rekomendacja: tak.**
5. **HTTP Digest auth** (`HTTP_USER/HTTP_PASS`, obecnie wyłączone w myoptions): MD5 przez `MD5Builder` z arduino-pico.
   **Rekomendacja: tak** (mała zmiana, funkcja opcjonalna).

## 7. Decyzje (zatwierdzone 2026-11-27)

- [x] **1.** Wariant a): port dołączonego AsyncTCP na lwIP arduino-pico + drobne zmiany w ESPAsyncWebServer
  (SHA1/MD5/base64). Plan awaryjny: ESP32Async ESPAsyncWebServer + RPAsyncTCP.
- [x] **2.** `AsyncClient` (pogoda, DLNA) korzysta z tego samego portu.
- [x] **3.** MQTT opcjonalne, poza MVP. Po porcie `async-mqtt-client` bez zmian.
- [x] **4.** Limit klientów WebSocket (około 3) i test obciążeniowy w prototypie.
- [x] **5.** HTTP Digest auth: MD5 przez `MD5Builder`.
