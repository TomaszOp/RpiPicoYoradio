# yoRadio na Raspberry Pi Pico 2 W – przewodnik po kodzie dla programistów

🇬🇧 [English version](SOURCE.md)

Ten dokument jest dla programisty, który chce zrozumieć lub kontynuować ten port. Opisuje **obecny stan kodu**, a nie jego
historię. Podłączenie, polecenia kompilacji, lista bibliotek i licencje są w [README.PL.md](README.PL.md).

Notatki robocze w `Doc/` (po polsku) to dziennik prowadzony chronologicznie: starsze wpisy mogą już nie zgadzać się z kodem.
Gdy ten dokument, dziennik i kod się różnią, wierz kodowi. Większość komentarzy w kodzie też jest po polsku.

## Spis treści

1. [Cel projektu](#1-cel-projektu)
2. [Jak zbudowany jest port](#2-jak-zbudowany-jest-port)
3. [Jak działa radio](#3-jak-działa-radio)
4. [Zadania, rdzenie i priorytety](#4-zadania-rdzenie-i-priorytety)
5. [Zmiany plik po pliku](#5-zmiany-plik-po-pliku)
6. [Stan funkcji](#6-stan-funkcji)
7. [Programy testowe](#7-programy-testowe-pico_tests)
8. [Pułapki](#8-pułapki)
9. [Obejścia W1–W14](#9-obejścia-w1w14)
10. [Diagnostyka](#10-diagnostyka)
11. [Flagi i parametry](#11-flagi-i-parametry)
12. [Znane problemy i dalsze prace](#12-znane-problemy-i-dalsze-prace)
13. [Jak dodać funkcję](#13-jak-dodać-funkcję)

## 1. Cel projektu

yoRadio to radio internetowe napisane na ESP32. Celem jest uruchomienie go na **Raspberry Pi Pico 2 W** (RP2350, Wi-Fi CYW43439,
520 KB SRAM, bez PSRAM) z możliwie największą częścią funkcji wersji ESP32.

Punktem wyjścia jest yoRadio 0.8.8 na płytkę Waveshare ESP32-S3-Touch-LCD-1.54, przechowywane w
`YORADIO_ESP32-S3-Touch-LCD-1.54/`. Ten katalog jest wzorcem i nigdy się go nie zmienia.

## 2. Jak zbudowany jest port

**Rdzeń yoRadio pozostaje prawie bez zmian.** Wszystko, czego oczekuje od ESP32, dostarczają osobne biblioteki:

```text
YORADIO_PICO2W/src        kod yoRadio (kopia wersji ESP32, małe zmiany oznaczone PICO)
        |
        +-- pico_compat    API ESP32 / ESP-IDF: FreeRTOS, ESP, Wi-Fi, Preferences, SPIFFS, SPI, Wire, EEPROM, SD, Serial
        +-- pico_audio     klasa Audio (interfejs ESP32-audioI2S) na arduino-audio-tools + libhelix
        +-- pico_irremote  IRremoteESP8266 z timerem odbioru Pico
        +-- pico_wifi      biblioteka WiFi z arduino-pico 6.4.0 z dwiema poprawkami
        |
arduino-pico 6.4.0 + FreeRTOS SMP
```

Mechanizmy, dzięki którym to działa, są ustawione w `YORADIO_PICO2W/platformio.ini`:

- **Wymuszony nagłówek.** `build_src_flags = -include pico_compat.h` dołącza warstwę zgodności przed każdym plikiem źródłowym
  yoRadio. Podmienia też trzy nazwy globalne: `Serial` → `picoSerial`, `EEPROM` → `picoEEPROM`, `Wire` → `WireCompat`.
  Dotyczy to tylko źródeł projektu, nie bibliotek.
- **Biblioteki lokalne** są dołączone przez `symlink://../pico_…` w `lib_deps`. Wpis `WiFi=symlink://../pico_wifi` zastępuje
  bibliotekę dostarczaną z arduino-pico.
- **Pominięte źródła** (`build_src_filter`): `network/` (DLNA), `boards/` (Waveshare), `async-mqtt-client/` oraz
  `IRremoteESP8266/`. *Nagłówki* IR yoRadio nadal bierze z `src/IRremoteESP8266`; skompilowany kod pochodzi z `pico_irremote`.
- **Podmiany funkcji w linkerze (wrap):** `helix_malloc` / `helix_free` (pamięć dekodera, patrz W13) i `analogWrite`
  (podświetlenie, patrz `src/pico/pico_board.cpp`).
- **Funkcja startowa płytki.** `main.cpp` wywołuje na początku `setup()` opcjonalną funkcję `yoradio_on_setup()`. Wersja dla Pico
  jest w `src/pico/pico_board.cpp` i ustawia piny SPI ekranu oraz PWM podświetlenia.

**Piny** są zdefiniowane w jednym miejscu, `YORADIO_PICO2W/myoptions.h`. `pico_compat` nie widzi tego pliku, więc pyta o piny SD
i EEPROM przez dwie funkcje zadeklarowane w `pico_compat/src/pin_config.h`. Biblioteka zawiera ich słabe (weak) wersje z pinami
domyślnymi (lub z flag `-D`, jak w programach testowych), a `pico_board.cpp` zastępuje je wartościami z `myoptions.h`.

## 3. Jak działa radio

### Start

`setup()` w `src/main.cpp`: `EEPROM.begin()` (szuka pamięci EEPROM I2C) → IR i podświetlenie → `yoradio_on_setup()` →
`config.init()` → `display.init()` → `player.init()` → `network.begin()` → serwer WWW, telnet, sterowanie. Jeśli nie da się
połączyć z żadną zapisaną siecią, yoRadio uruchamia punkt dostępowy i działa tylko serwer WWW oraz sterowanie.

### Stacja internetowa

1. Wybór na stronie WWW, enkoderem, pilotem lub przez telnet staje się poleceniem w `playerQueue`. `Player::loop()`, wywoływane
   z `loop()`, odbiera je i wywołuje `Audio::connecttohost()`.
2. Zadanie `audionet` otwiera połączenie HTTP lub HTTPS, obsługuje przekierowania i playlisty `.m3u` / `.pls` / `.asx`. Dekoder
   wybierany jest według Content-Type, potem rozszerzenia pliku, na końcu pierwszych bajtów.
3. `audionet` napełnia bufor pierścieniowy 64 KB w SRAM. Dekodowanie zaczyna się, gdy jest pełny w 25 %.
4. Zadanie `audio` przesyła dane przez kolejne stopnie: dekoder Helix MP3 lub AAC → głośność → korektor 3-pasmowy (pomijany przy
   płaskim ustawieniu) → balans / mono / VU-metr → I2S → MAX98357A.
5. Zdarzenia (nazwa stacji, tytuł, bitrate) trafiają do kolejki i są przekazywane przez `Audio::loop()` w głównej pętli yoRadio,
   jak w ESP32-audioI2S. Nigdy nie są przekazywane z zadania audio ani sieciowego.
6. Gdy przez 8 s nie przychodzą dane, `audionet` łączy się ponownie sam, z rosnącymi odstępami.

### Strona WWW

Stronę wysyła z LittleFS (`/www`) serwer ESPAsyncWebServer (ESP32Async) działający na RPAsyncTCP; bieżący stan idzie przez
WebSocket. `netserver.loop()` działa tylko z `loop()` (`NETSERVER_LOOP1`), a wywołania WebSocket wykonuje w zadaniu lwIP klasa
`PicoAsyncWebSocket`.

### Ekran

`DspTask` rysuje na ILI9341 przez Adafruit GFX i SPI0. Inne zadania też wysyłają polecenia do ekranu (podświetlenie, obrót,
inwersja), dlatego `PicoILI9341` zajmuje mutex na czas każdej transmisji.

Dotyk XPT2046 jest na tym samym SPI0. Czyta go `loop()` przez `PicoXPT2046` (`src/pico/pico_touch.h`), który bierze mutex ekranu bez
czekania: gdy ekran rysuje, odczyt jest pomijany i powtarza się po 20 ms. Czekanie podniosłoby priorytet `DspTask` ponad zadanie
`audio`. Gdy T_IRQ jest w stanie wysokim (nikt nie dotyka), SPI nie jest używane.

### Karta SD

`core/sdmanager.cpp` używa `fs::SDFS` w stylu arduino-esp32, dostarczanego przez `pico_compat/src/sd_compat.*` na bazie SdFat,
na SPI1. Indeksowany jest tylko bieżący folder, zaczynając od `/music`, jeśli istnieje, a w przeciwnym razie od `/`. Playlista
i indeks folderu są zapisywane na karcie. Odtwarzanie idzie przez `Audio::connecttoFS()` i te same stopnie dekodera.

### Gdzie są dane

| Dane | Miejsce |
|---|---|
| Ustawienia i kody IR (1024 bajty) | AT24C128 na I2C0, jeśli jest; w przeciwnym razie sektor EEPROM we flash |
| Ulubione (`Preferences`) | LittleFS, jeden plik na przestrzeń nazw: `/nvs/<nazwa>.kv` |
| Lista stacji, sieci Wi-Fi | LittleFS: `/data/playlist.csv`, `/data/wifi.csv` |
| Strona WWW | LittleFS: `/www` |
| Playlisty i indeksy folderów SD | na karcie SD, `/data/…` |

LittleFS ma 1 MB (`board_build.filesystem_size`).

## 4. Zadania, rdzenie i priorytety

Na ESP32 `loop()` działa na rdzeniu 1, a zadania pomocnicze na rdzeniu 0. Na Pico `loop()` i lwIP działają na rdzeniu 0. Dlatego
nakładka `xTaskCreatePinnedToCore()` **zamienia rdzenie** (`YO_CORE_MAP`: rdzeń 0 ESP → rdzeń 1 Pico i odwrotnie), przelicza
rozmiar stosu z bajtów na słowa i ogranicza priorytety do 29.

| Zadanie | Rdzeń Pico | Priorytet | Tworzone w | Rola |
|---|---|---|---|---|
| `LWIP` | 0 | 30 | arduino-pico | stos sieciowy; tu działają funkcje zwrotne serwera WWW |
| `audionet` | 0 | 17 | `pico_audio/src/Audio.cpp` | połączenie ze stacją, TLS, napełnianie bufora |
| `CORE0` = `loop()` | 0 | 16 | arduino-pico | polecenia odtwarzacza, pętla serwera WWW, telnet, sterowanie, zdarzenia audio |
| `wifiev` | 0 | 2 | `pico_compat/src/wifi_compat.cpp` | odtwarza zdarzenia Wi-Fi z ESP32, sprawdzając stan co 250 ms |
| `hangmon` | 1 | 29 | `pico_compat/src/hang_monitor.cpp` | watchdog, raport zawieszenia, log `[usage]` |
| `audio` | 1 | 5 | `pico_audio/src/Audio.cpp` | dekodowanie, obróbka dźwięku, I2S |
| `syncTask` | 1 | 3 | `core/timekeeper.cpp` | krótkotrwałe: czas i pogoda |
| `searchWiFi` | 1 | 3 | `core/network.cpp` | krótkotrwałe: ponowne szukanie sieci |
| `conlog` | 1 | 3 | `pico_compat/src/serial_compat.cpp` | wysyła log startowy po podłączeniu terminala |
| `DspTask` | 1 | 2 | `core/display.cpp` | ekran |

Przerwania: timer próbkowania enkodera (co 2 ms), pin IR i alarm IR są ustawiane w `setup()`, więc działają na rdzeniu 0.

`audionet` ma wyższy priorytet niż `loop()` na tym samym rdzeniu. Dlatego `pump()` wykonuje najwyżej 16 odczytów, a potem zasypia,
żeby nie zagłodzić `loop()`. Podczas grania samo `loop()` odpoczywa 1 ms w każdym przebiegu (`PL_QUEUE_TICKS 1`).

## 5. Zmiany plik po pliku

Zmiany w źródłach yoRadio są małe i oznaczone w komentarzu słowem `PICO`. Lista zmian:

```bash
grep -rn "PICO" YORADIO_PICO2W/src --include=*.h --include=*.cpp
diff -r YORADIO_ESP32-S3-Touch-LCD-1.54/src YORADIO_PICO2W/src
```

### Rdzeń yoRadio (`YORADIO_PICO2W/src`)

| Plik | Zmiana | Powód |
|---|---|---|
| `core/options.h`, `core/optionschecker.h` | gałąź dla `ARDUINO_ARCH_RP2040` | sprawdzanie płytki i definicja diody LED |
| `core/display.h` | `setBrightnessPercent()` w wariancie bez ekranu | brak w oryginale; `config.cpp` wywołuje ją bezwarunkowo |
| `core/config.cpp` | zapis jasności można wyłączyć przez `PICO_BRIGHTNESS_NO_SAVE` | przełącznik diagnostyczny, domyślnie wyłączony |
| `core/player.cpp` | kod SD wewnątrz `#ifdef USE_SD` | oryginał kompilował się tylko z kartą SD |
| `core/sdmanager.cpp` | `picoGetNextFileName()` zamiast `File::getNextFileName()` | tej metody nie ma w arduino-pico |
| `core/netserver.cpp`, `core/netserver.h` | `websocket` jest typu `PicoAsyncWebSocket`; `const AsyncWebParameter*`; odnośnik w stopce | bezpieczeństwo między zadaniami; API ESPAsyncWebServer 3.x; odnośnik do tego repozytorium |
| `core/telnet.cpp` | `WiFiClient::clear()` tylko na ESP32 | tej metody nie ma w arduino-pico |
| `core/touchscreen.cpp` | na RP2040 z ILI9341 obiekt dotyku to `PicoXPT2046` | wspólne SPI0 z ekranem |
| `displays/displayILI9341.h`, `.cpp` | `yoDisplay` to `PicoILI9341`; opcjonalne `TFT_SPI_FREQ` | mutex ekranu; regulowana szybkość SPI |
| `displays/conf/displayILI9341conf.h` | przewijanie co 60 ms z podwójnym krokiem; `TITLE2_NO_SCROLL` | mniej rysowania na rdzeniu 1 |
| `displays/widgets/widgets.cpp` | czas przewijania 0 oznacza „nie przewijaj” | potrzebne dla `TITLE2_NO_SCROLL` |
| `yoEncoder/yoEncoder.h`, `.cpp` | na RP2040 klasa pochodzi z `yoEncoder_pico.*` | drgania styków KY-040 |

### Pliki podmienione lub dodane w `YORADIO_PICO2W`

| Plik | Przeznaczenie |
|---|---|
| `myoptions.h` | cała konfiguracja Pico: piny, ekran, opcje |
| `platformio.ini` | środowiska, wersje bibliotek, flagi kompilacji |
| `src/pico/pico_board.cpp` | funkcja startowa płytki, podświetlenie, piny SD i EEPROM dla `pico_compat` |
| `src/pico/pico_ili9341.h` | Adafruit_ILI9341 z mutexem rekurencyjnym |
| `src/pico/pico_touch.h` | XPT2046 pod mutexem ekranu, T_IRQ, jedna kalibracja dla obu ustawień „Flip touch” |
| `src/yoEncoder/yoEncoder_pico.*` | enkoder próbkowany timerem sprzętowym, to samo API co `yoEncoder` |
| `src/audioI2S/Audio.h` | dołącza `pico_audio` zamiast ESP32-audioI2S |
| `src/AsyncWebServer/ESPAsyncWebServer.h` | dołącza zewnętrzną bibliotekę i definiuje `PicoAsyncWebSocket` |
| `data/www/*` | nowy wygląd (`style.css`, `theme.css`), poprawki suwaków i listy stacji (`script.js`), odnośnik w stopce stron HTML |

Pliki w `data/www` są spakowane gzipem (oprócz `theme.css`): rozpakuj, zmień i spakuj ponownie, a potem uruchom `uploadfs`.

### `pico_compat` – API ESP32 na arduino-pico

| Plik w `src/` | Co dostarcza |
|---|---|
| `pico_compat.h` | wymuszony nagłówek, który dołącza wszystko poniżej |
| `freertos_compat.*` | funkcje zadań ESP-IDF, zamiana rdzeni, `portMUX`, `IRAM_ATTR` |
| `esp_compat.*` | obiekt `ESP`, informacje o pamięci i układzie, `ps_malloc`, `log_x`, zaślepki uśpienia |
| `wifi_compat.*` | `WiFi` ze zdarzeniami ESP32 i zachowaniem innym niż na ESP8266, `configTime()`, `getLocalTime()` |
| `Preferences.*` | zapis w stylu NVS w LittleFS, wykonywany atomowo |
| `SPIFFS.*`, `fs_lock.*` | obiekt `SPIFFS` na LittleFS i jedna blokada dla wszystkich dostępów do LittleFS |
| `spi_wire_compat.*` | piny SPI ustawiane przed `begin()`, `Wire.begin(sda, scl)`, ADC 12-bitowy |
| `eeprom_compat.*` | `EEPROM` w pamięci I2C, z flash jako rezerwą |
| `sd_compat.*` | `fs::SDFS` i `VFSImpl` na SdFat z blokadą; tylko z `-DPICO_COMPAT_SD=1` |
| `serial_compat.*` | konsola USB, która nigdy nie blokuje programu i zachowuje pierwsze 4 KB logu |
| `hang_monitor.cpp` | watchdog, raport zawieszenia, zapis HardFault, log `[usage]` |
| `pin_config.h` | funkcje, przez które program podaje piny EEPROM i SD |
| `ESPmDNS.h`, `Update.h`, `driver/rtc_io.h`, `esp_*.h`, `NetworkUdp.h`, `sd_diskio.h`, `vfs_api.h`, `diskio_impl.h` | zaślepki i nagłówki przekierowujące, żeby yoRadio się kompilowało |

### Pozostałe biblioteki

| Biblioteka | Zawartość |
|---|---|
| `pico_audio` | `src/Audio.h` to interfejs używany przez yoRadio; cała reszta jest ukryta w `src/Audio.cpp` (struktura `Pipeline`) |
| `pico_irremote` | IRremoteESP8266 2.9.0; zmieniony tylko `src/IRrecv.cpp`: odbiór kończy alarm sprzętowy Pico zamiast timera ESP32 |
| `pico_wifi` | biblioteka WiFi z arduino-pico 6.4.0; zmienione `src/include/ClientContext.h` (W12) i `src/WiFiClass.cpp` (W14) |
| `pico_compat_flash` | zamrożona kopia `pico_compat` z 2026-11-30, używana tylko przez starsze testy; nie dostaje poprawek |

## 6. Stan funkcji

„Działa” oznacza, że wynik został potwierdzony na prawdziwym Pico 2 W.

| Funkcja | Stan |
|---|---|
| MP3, AAC-LC, HE-AAC v1 przez HTTP / HTTPS, playlisty, tytuły ICY | działa; niektóre serwery HTTPS są za wolne, patrz [część 12](#12-znane-problemy-i-dalsze-prace) |
| Strona WWW, WebSocket, telnet, tryb punktu dostępowego, czas NTP | działa |
| Ekran ILI9341, podświetlenie PWM na GP0 | działa |
| Ustawienia w EEPROM I2C | działa |
| Karta SD, MP3 / AAC | działa z kartami SDHC; niektóre stare karty do 2 GB nie działają |
| Enkoder KY-040, pilot IR | działa |
| Piny SD i EEPROM brane z `myoptions.h` | działa |
| Przetaktowanie do 250 MHz | działa, zmierzone na stacji AAC 48 kHz; bez testu długotrwałego i pomiaru temperatury |
| Szybka zmiana stacji (poprawki W12 i W13, częstotliwość próbkowania po zmianie) | działa |
| Start do „Ready!” po każdym włączeniu zasilania (poprawka W14) | działa |
| „Największy blok” w `[usage]` | **kompiluje się, ale nie jest jeszcze potwierdzony na Pico** |
| Pogoda, łączenie z drugą zapisaną siecią, gdy brakuje pierwszej | kod jest skompilowany; brak zapisanego wyniku testu |
| Dotyk (XPT2046) | **kompiluje się, ale nie jest jeszcze potwierdzony w radiu na Pico**; sam panel przeszedł test 05 |
| mDNS (`nazwa.local`) | zaślepka; użyj adresu IP |
| Aktualizacja OTA | zaślepka; wgrywaj przez USB |
| MQTT, DLNA | niekompilowane |
| FLAC, HLS (`.m3u8`), mówiony zegar (Google TTS) | nieobsługiwane |
| HE-AAC v2 | gra, ale w mono |

## 7. Programy testowe (`pico_tests/`)

Każda nakładka była najpierw sprawdzana we własnym małym projekcie PlatformIO, a dopiero potem użyta w radiu. Projekty zostały
zachowane: to najszybszy sposób, żeby sprawdzić, czy usterka jest w podłączeniu, w bibliotece, czy w radiu. Każdy ma własny
`README.md` (po polsku) z podłączeniem, poleceniami konsoli i kryteriami zaliczenia.

```bash
cd pico_tests/13_sd
pio run -t upload
pio device monitor
```

Wgranie testu zastępuje program radia. Po teście wgraj radio ponownie z `YORADIO_PICO2W`.

| Test | Do czego służy | Domyślna płytka | Biblioteka zgodności |
|---|---|---|---|
| `01_freertos_compat` | zadania na obu rdzeniach, przeliczanie stosu, kolejki, mutexy, timer, przerwania z wywołaniami ESP-IDF | Feather | flash |
| `02_esp_compat` | obiekt `ESP`, informacje o pamięci i układzie, przydział PSRAM z przejściem na SRAM, nagłówki-zaślepki, restart | Feather | flash |
| `03_preferences` | `Preferences`: typy danych, limity, trwałość po restarcie, zapis z obu rdzeni | Feather | flash |
| `04_fs` | `SPIFFS` na LittleFS: pliki wgrane przez `uploadfs`, szybkość, blokada między rdzeniami | Feather | flash |
| `05_spi_wire_display` | ILI9341, dotyk XPT2046 z kalibracją, skan I2C, ADC; użyj go do sprawdzenia podłączenia ekranu | Feather | flash |
| `05b_spi_wire_display_pwm` | kopia 05, która ściemnia podświetlenie przez PWM (GP0) przy wyświetlanym obrazie | Pico 2 W | flash |
| `06_wifi_time` | połączenie, utrata i powrót sieci, punkt dostępowy, skan, czas NTP, HTTP z obu rdzeni | Pico 2 W | flash |
| `07a_audio_file` | `pico_audio` z LittleFS: MP3 i AAC, korektor, balans, obciążenie procesora, wpływ zapisu do flash na dźwięk | Feather | flash |
| `07a2_audio_file_eeprom_i2c` | kopia 07a z ustawieniami w EEPROM I2C; pokazuje, że zapis nie zakłóca już dźwięku | Pico 2 W | bieżąca |
| `07b_stream` | radio internetowe bez yoRadio: HTTP/HTTPS, playlisty, ICY, ponowne łączenie, szczegółowe statystyki strumienia | Pico 2 W | flash |
| `07c_audiotools_czysty` | czyste arduino-audio-tools oraz czysty `WiFiClient` (środowiska `raw_*`), bez naszych nakładek; pokazuje, czy usterka jest po naszej stronie | Pico 2 W | brak |
| `08_webserver` | serwer WWW, WebSocket z kilkoma klientami i wgrywanie plików przy grającym radiu | Pico 2 W | flash |
| `09_eeprom_i2c` | wykrywanie EEPROM I2C, kopiowanie ustawień z flash, czas zapisu, weryfikacja | Pico 2 W | bieżąca |
| `13_sd` | karta SD na SPI1: montowanie przy 20/10/4 MHz, lista folderu, szybkość odczytu, odtwarzanie, wyjęcie karty, zapis | Pico 2 W | bieżąca |
| `13b_sd_compat` | nakładka SD z kopią logiki `sdmanager` yoRadio, sprawdzanie karty podczas odtwarzania | Pico 2 W | bieżąca |
| `13c_sd_diag` | diagnostyka karty, która się nie montuje (tylko odczyt): odpowiedzi, kody błędów, rozmiar bloku, partycje, odczyt pliku małymi i dużymi blokami | Pico 2 W | bieżąca |
| `14_encoder` | KY-040 z oryginalnym kodem yoRadio na przerwaniach; pokazuje problem drgań styków | Pico 2 W | bieżąca |
| `14b_encoder_filtr` | KY-040 próbkowany co 2 ms z dekoderem odpornym na drgania; tej wersji używa radio | Pico 2 W | bieżąca |
| `15_ir` | odbiornik VS1838: protokół, wartość kodu, powtórzenia, surowe czasy | Pico 2 W | bieżąca |
| `tools` | `build_stamp.py`, odświeża czas kompilacji pokazywany przez program testowy (to nie test) | – | – |

- *Feather* to Adafruit Feather RP2350 HSTX z 8 MB PSRAM i bez Wi-Fi, używany w początkowych etapach. Dla Pico dodaj `-e pico2w`,
  np. `pio run -e pico2w -t upload`.
- *Biblioteka zgodności*: `flash` = `pico_compat_flash`, `bieżąca` = `pico_compat`. Test z oznaczeniem `flash` **nie** sprawdza
  zmian zrobionych w `pico_compat`.
- Testy z Wi-Fi czytają nazwę sieci i hasło z `src/secrets.h`; wzorem jest `06_wifi_time/src/secrets.h.example`. Nie dodawaj
  prawdziwego pliku do repozytorium.

## 8. Pułapki

**Rdzenie i blokady**

- `attachInterrupt()` wywołuj tylko z rdzenia 0 (`setup()` lub `loop()`). Wywołane z zadania na rdzeniu 1 zawieszało ten rdzeń.
- Funkcje sterownika CYW43 (`cyw43_*`) wywołuj tylko wewnątrz `lwip_callback()`. Z innego zadania mogą się wzajemnie zablokować
  z lwIP.
- ESPAsyncWebServer nie ma mutexów na RP2040. Dane WebSocket wysyłaj wyłącznie przez `PicoAsyncWebSocket` i zostaw zdefiniowane
  `NETSERVER_LOOP1`.
- Nie wywołuj funkcji zwrotnych yoRadio z zadań audio ani sieciowych. Wstaw zdarzenie do kolejki, a przekaże je `Audio::loop()`.
  Program używający `pico_audio` musi wywoływać `audio.loop()`.
- SdFat, LittleFS i ekran mają po jednej blokadzie. Nowy kod musi używać nakładek, a nie bibliotek bezpośrednio.
- Ekran musi używać domyślnego obiektu `SPI`. Adafruit_SPITFT porównuje wskaźnik z `&SPI`; każdy inny obiekt trafia na SPI1
  i zawiesza się przy starcie.

**Flash i pamięć**

- Zapis do flash zatrzymuje oba rdzenie z wyłączonymi przerwaniami; `EEPROM.commit()` trwał około 40–60 ms. Jeden bufor I2S musi
  wystarczyć na dłużej, inaczej słychać trzask. Dlatego ustawienia trafiają do EEPROM I2C.
- Nie ma PSRAM. Dekoder potrzebuje do 80 KB, w tym jednego bloku 51 KB, którego może zabraknąć w pofragmentowanej pamięci, więc ma
  stały obszar statyczny (W13). Unikaj dużych przydziałów pamięci przy każdej zmianie stacji.
- `printf` z `%f` nic nie wypisuje bez `-Wl,-u,_printf_float`.

**Piny**

- Nie używaj PWM na GP22: podświetlenie sterowane PWM na tym pinie zawieszało radio. Przyczyna nie jest znana, na GP0 problem nie
  występuje. GP23, 24, 25 i 29 należą do układu Wi-Fi.
- I2S wymaga LRC = BCLK ± 1.
- `TS_SDA`/`TS_SCL` oraz `PICO_EEPROM_I2C_SDA`/`_SCL` opisują tę samą magistralę I2C0 i muszą być równe.

**Kompilacja i wgrywanie**

- Po zmianie `pico_compat.h` lub dołączanego przez niego nagłówka uruchom `pio run -t clean`. PlatformIO nie kompiluje ponownie
  źródeł yoRadio po zmianie wymuszonego nagłówka.
- `uploadfs` w `YORADIO_PICO2W` nadpisuje cały system plików: zapisane sieci Wi-Fi, ulubione i zmienioną listę stacji.
- Testy z systemem plików też go nadpisują. Test `07a2` używa nawet innego rozmiaru (2 MB), więc potem trzeba wykonać `uploadfs`
  radia.
- PlatformIO trzyma jedną kopię arduino-pico. Testy `01`–`04` i `07a` nie mają ustalonej wersji, więc ich kompilacja może zastąpić
  6.4.0 inną wersją.

## 9. Obejścia W1–W14

To poprawki na zachowanie zewnętrznych bibliotek. **Przejrzyj tę tabelę przy każdej aktualizacji arduino-pico, arduino-audio-tools
lub arduino-libhelix.** Większość miejsc jest oznaczona w kodzie `WORKAROUND(Wn)`; W12 i W14 są oznaczone `PICO` w `pico_wifi`.
Pełne opisy i sposoby sprawdzenia są w `Doc/projekt.md`.

| ID | Gdzie | Co obchodzi | Kiedy usunąć |
|---|---|---|---|
| W1 | `wifi_compat.*`: `stopAp()`, `ensureStaDefault()`, `mode()` | punkt dostępowy nie zamyka się w trybie samego AP i pozostaje trasą domyślną | arduino-pico z PR #3653 |
| W2 | `wifi_compat.cpp`: `reconnect()` | `begin` w trybie AP uruchamia punkt dostępowy z danymi sieci klienta | gdy arduino-pico zmieni to zachowanie |
| W3 | `wifi_compat.cpp`: `channel()` | zły numer kanału Wi-Fi | gdy będzie poprawione w arduino-pico |
| W4 | `wifi_compat.cpp`: `disconnectReason()` | kod przyczyny rozłączenia to zawsze 255 | gdy sterownik zacznie podawać przyczynę |
| W5 | `wifi_compat.cpp`: `WIFI_COMPAT_REG_OFF_MS` | CYW43 w złym stanie po zawieszeniu | nieaktywne już od 6.3; usunąć, gdy żaden projekt nie używa starszej wersji |
| W6 | `wifi_compat.*`: `WiFiCompatLock` | równoległe wywołania sterownika Wi-Fi | może zostać; do przeglądu |
| W7 | `freertos_compat.h`: `YO_MAX_TASK_PRIORITY` | arduino-pico do 6.2 ma tylko 8 priorytetów | gdy wszystkie testy będą na 6.3 lub nowszym |
| W8 | `fs_lock.*` | LittleFS bez obsługi wielozadaniowości do 6.3 | do przeglądu; 6.4.0 ją obsługuje |
| W9 | `Audio.cpp`: `copyOnce()` | `StreamCopy` czyta pliki bajt po bajcie | gdy będzie poprawione w arduino-audio-tools |
| W10 | `Audio.cpp`: `AUDIO_I2S_BUF_*` | przerwania są wyłączone podczas zapisu do flash | stałe, właściwość sprzętu |
| W11 | `Audio.cpp`: `AUDIO_TCP_QUICKACK` | eksperyment dla wolnego HTTPS; nie pomógł, domyślnie wyłączony | można usunąć |
| W12 | `pico_wifi/src/include/ClientContext.h` | lista odebranych danych zmieniana bez blokady; prawdopodobna przyczyna zawieszeń przy zmianie stacji | gdy będzie poprawione w arduino-pico |
| W13 | `Audio.cpp`: `DecoderArena`, `GuardedAac`, `ArenaMp3`; podmiany `helix_*` w `platformio.ini` | dekoder po cichu nie startuje przy pofragmentowanej pamięci; Helix może się zapętlić lub czytać poza buforem przy uszkodzonych danych | gdy będzie poprawione w obu bibliotekach audio |
| W14 | `pico_wifi/src/WiFiClass.cpp`: `*LowPowerMode()` | wzajemna blokada zadania wywołującego i lwIP zaraz po połączeniu | gdy będzie poprawione w arduino-pico |

### Aktualizacja arduino-pico

1. Zmień wersję w `platform_packages` w `YORADIO_PICO2W/platformio.ini` i w testach.
2. Skopiuj `libraries/WiFi` z nowej wersji do `pico_wifi` i nanieś ponownie zmiany `PICO` albo, jeśli oba błędy są już poprawione
   w arduino-pico, usuń `pico_wifi` i jego wpis w `lib_deps`. Polecenie `diff` jest w `pico_wifi/README.md`.
3. Przejrzyj tabelę powyżej.
4. Uruchom `pio run -t clean`, skompiluj, a potem powtórz co najmniej testy 06 i 07b oraz serię szybkich zmian stacji w radiu.

## 10. Diagnostyka

Konsola to port szeregowy USB: `pio device monitor -f time`. Komunikaty są po polsku.

### Log obciążenia `[usage]`

Wypisywany co 5 s z `-DSHOW_LOG_USAGE` (wymaga też `-DPICO_HANG_MONITOR=1`; oba są włączone):

```text
[usage] rdzeń0: …% + loop …% | rdzeń1: …% (audio …%, ekran …%) | RAM wolne … KB, największy blok … KB, min … KB
        | bufor …%, sieć … kb/s, pusty bufor …x, przerwy I2S …, wznowienia …
```

| Pole | Znaczenie | Na co patrzeć |
|---|---|---|
| `rdzeń0`, `loop` | obciążenie rdzenia 0 bez `loop()` i samego `loop()` | – |
| `rdzeń1`, `audio`, `ekran` | obciążenie rdzenia 1, udział dekodera i ekranu | blisko 100 % oznacza przerwy w dźwięku |
| `RAM wolne`, `min` | wolna pamięć teraz i jej minimum | stale malejąca wartość oznacza wyciek |
| `największy blok` | największy blok, jaki można przydzielić | dużo mniejszy niż wolna pamięć oznacza fragmentację |
| `bufor`, `sieć` | wypełnienie bufora, szybkość sieci | sieć wolniejsza niż bitrate stacji opróżnia bufor |
| `pusty bufor`, `przerwy I2S` | bufor się opróżnił; I2S nie dostał danych (od poprzedniej linii) | pusty bufor wskazuje na sieć; przerwy I2S przy pełnym buforze na procesor |
| `wznowienia` | ponowne połączenia | – |

### Monitor zawieszeń `[hangmon]`

- Gdy `loop()` przez 5 s nie dostaje czasu procesora, wypisywany jest raport: każde zadanie ze stanem (`R` działa, `G` gotowe,
  `B` zablokowane), priorytetem, udziałem procesora i wolnym stosem oraz bieżący krok zadań audio i sieciowego.
- Po 20 s monitor restartuje Pico. Raport jest trzymany w pamięci RAM, która przetrwa restart, i wypisywany po podłączeniu
  terminala. Jeśli zawiesi się sam monitor, płytkę restartuje watchdog sprzętowy po 8 s.
- Błąd procesora (HardFault) jest zapisywany tak samo, z adresami `PC` i `LR`. Żeby zamienić adres na linię kodu, użyj pliku ELF
  **z dokładnie tej samej kompilacji**:

```bash
arm-none-eabi-addr2line -e .pio/build/pico2w_250mhz/firmware.elf -f -C <adres>
```

### Inne przełączniki

`-DCORE_DEBUG_LEVEL=0…5` ustawia ilość komunikatów `log_x`; `-DWIFI_COMPAT_TRACE=1` śledzi warstwę Wi-Fi.

## 11. Flagi i parametry

| Parametr | Gdzie | Obecna wartość | Uwagi |
|---|---|---|---|
| `board_build.f_cpu` | `platformio.ini` | 250 MHz | są też środowiska 200 i 150 MHz; napięcie rdzenia nie jest podnoszone |
| `AUDIO_STREAM_BUFFER` | flaga kompilacji | 64 KB | około 4 s przy 128 kbit/s; zaokrąglane w dół do potęgi 2 |
| `AUDIO_STREAM_PREBUFFER` | flaga kompilacji | ¼ bufora | mniej = szybszy start, mniejszy zapas |
| `AUDIO_STREAM_STALL_MS` | flaga kompilacji | 8000 | czas bez danych przed ponownym łączeniem |
| `AUDIO_I2S_BUF_FRAMES` × `AUDIO_I2S_BUF_COUNT` | flaga kompilacji | 4096 × 3 | około 64 KB z buforem ciszy, opóźnienie 279 ms; pojedynczy bufor musi być dłuższy niż 60 ms |
| `AUDIO_NET_CORE` | flaga kompilacji | 0 | rdzeń zadania `audionet` |
| `AUDIO_TLS_MFL`, `AUDIO_TCP_QUICKACK` | flaga kompilacji | 0 | nieudane eksperymenty, po których występowały zawieszenia; zostaw wyłączone |
| `PL_QUEUE_TICKS` | `myoptions.h` | 1 | 0 sprawia, że `loop()` kręci się bez przerwy i obciąża oba rdzenie |
| `TITLE2_NO_SCROLL` | `myoptions.h` | 1 | tytuł utworu się nie przewija, oszczędza czas procesora |
| `NETSERVER_LOOP1` | `myoptions.h` | zdefiniowane | wymagane, patrz pułapki |
| `WIFI_ATTEMPTS` | `myoptions.h` | 30 (15 s) | przy domyślnych 8 s radio przechodziło w tryb AP |
| `TFT_SPI_FREQ` | `myoptions.h` | nieustawione (24 MHz) | zmniejsz przy słabym połączeniu ekranu |
| `TS_MODEL` | `myoptions.h` | `TS_MODEL_XPT2046` | zakomentuj, aby skompilować bez dotyku |
| `TS_IRQ` | `myoptions.h` | 14 | 255 = T_IRQ niepodłączony, dotyk jest wtedy czytany co 20 ms |
| `TS_X_MIN` … `TS_Y_MAX` | `myoptions.h` | 365, 3600, 445, 3785 | kalibracja dotyku, zmierzona testem 05 (komenda `t`) |
| `BRIGHTNESS_ONOFF`, `BRIGHTNESS_MAX_PERCENT` | `myoptions.h` | nieustawione | podświetlenie bez PWM; ograniczona jasność |
| `PICO_ENC_SAMPLE_US` | flaga kompilacji | 2000 | 1000 dawało fałszywe kroki |
| `PICO_COMPAT_SD`, `PICO_SD_SPI1` | `platformio.ini` | włączone | obsługa SD; muszą zostać w `platformio.ini`, biblioteka nie widzi `myoptions.h` |
| `PICO_EEPROM_I2C` | flaga kompilacji | 1 | 0 = zawsze używaj flash |

*Flaga kompilacji* oznacza, że wartość domyślna jest w źródle biblioteki i można ją zmienić przez `-DNAZWA=wartość` w `build_flags`.

## 12. Znane problemy i dalsze prace

**Do potwierdzenia na Pico**

- „Największy blok” w `[usage]`: sprawdź, czy `największy blok` pokazuje sensowną wartość i nie maleje stale.

**Znane problemy**

- **HTTPS z SomaFM jest ograniczone do około 28 kbit/s**, więc dźwięk się rwie. Ten sam serwer działa przez HTTP. Ograniczenie
  występuje też z czystym `WiFiClientSecure` (test `07c`, `raw_https`), więc nie powoduje go ten port. Użyj adresu HTTP.
- **Niektóre stare karty SD do 2 GB się nie montują** (`SD_CARD_ERROR_CMD12`): SdFat nawet jeden sektor czyta poleceniem odczytu
  wielu bloków. Z `-DENABLE_DEDICATED_SPI=0` i odczytem po 512 bajtów jedna taka karta działała w teście `13c`; radio tego nie używa.
- **PWM na GP22 zawiesza radio** z nieznanej przyczyny. Podświetlenie jest na GP0, gdzie problem nie występuje.
- **`WiFi.begin()` blokuje** program na kilka sekund w arduino-pico, czego nie robi wersja ESP32. `loop()` w tym czasie czeka.
- **Dźwięk może się rwać podczas wgrywania pliku** przez stronę WWW, jak w oryginalnym yoRadio.

**Pomysły na dalsze prace**

- Długi test (godziny) przy 250 MHz, z pomiarem temperatury, oraz test z routerem wyłączonym na 30 s.
- Test dotyku XPT2046 w radiu: trafianie w rogach i dźwięk bez przerw podczas przeciągania.
- Prawdziwe mDNS na LEAmDNS zamiast zaślepki.
- MQTT: źródła są, ale nie są kompilowane.
- Dekoder FLAC z arduino-audio-tools; najpierw sprawdzić procesor i RAM.
- Szybszy ekran: Adafruit_SPITFT wysyła `fillRect` piksel po pikselu na RP2040/RP2350; zapis blokami był w teście 05 2,3 raza szybszy.
- Przeniesienie testów 01–08 na obecne `pico_compat` i usunięcie `pico_compat_flash`.
- Zgłoszenie W2–W4, W9 i W12–W14 autorom bibliotek.

## 13. Jak dodać funkcję

1. **Ustal, czego potrzebuje yoRadio.** Znajdź wywołania ESP32 w `YORADIO_PICO2W/src/core` i porównaj z wersją ESP32. Pierwsze
   analizy są w `Doc/zaleznosci_esp32.md` i `Doc/analiza_*.md`.
2. **Napisz program testowy** `pico_tests/NN_nazwa` z własnym `platformio.ini` i `README.md`: podłączenie, polecenia konsoli,
   kryteria zaliczenia. Dobrym wzorem jest `13b_sd_compat`, bo uruchamia kopię logiki yoRadio.
3. **Umieść zamiennik w bibliotece** (`pico_compat` lub nowej `pico_…`), zachowując interfejs ESP32, żeby rdzeń yoRadio się nie
   zmieniał. Nie zmieniaj `pico_compat_flash`.
4. **Ustal blokady i rdzeń** przed włączeniem w radiu: które zadania będą to wywoływać
   ([część 4](#4-zadania-rdzenie-i-priorytety)) i co się dzieje podczas zapisu do flash.
5. **Włącz w radiu:** piny i opcje w `myoptions.h`, biblioteki i flagi w `platformio.ini`. Jeśli rdzeń yoRadio musi się zmienić,
   zrób małą zmianę i oznacz ją `PICO`.
6. **Sprawdź w radiu podczas grania stacji** i porównaj log `[usage]` przed zmianą i po niej.
7. **Zaktualizuj ten plik**, `SOURCE.md` i oba README; decyzje i pomiary dopisz do `Doc/projekt.md`.
