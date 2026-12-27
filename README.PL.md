# yoRadio na Raspberry Pi Pico 2 W

🇬🇧 [English version](README.md)

## Co to jest

Przeniesienie **yoRadio** (radia internetowego napisanego dla ESP32) na **Raspberry Pi Pico 2 W**
(RP2350, Wi-Fi CYW43439, bez PSRAM). Punktem wyjścia jest wersja ESP32 w `YORADIO_ESP32-S3-Touch-LCD-1.54`
(<https://github.com/TomaszOp/YORADIO_ESP32-S3-Touch-LCD-1.54>; wzorzec – nigdy nie jest zmieniana).

[![YoRadio na Raspberry Pi Pico 2W](https://img.youtube.com/vi/U5Oj2onnHCs/hqdefault.jpg)](https://www.youtube.com/watch?v=U5Oj2onnHCs)

[Obejrzyj film na YouTube](https://www.youtube.com/watch?v=U5Oj2onnHCs)

## Pochodzenie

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

## Zasada budowy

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

## Katalogi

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

## pico_audio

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

## pico_compat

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

## pico_compat_flash

Zamrożona kopia `pico_compat` z 2026-11-30, sprzed dodania zewnętrznej pamięci EEPROM I2C: ustawienia yoRadio tylko
we flash. Używają jej starsze testy (01–08), żeby działały dokładnie tak, jak w chwili zaliczenia.
Nie dostaje późniejszych poprawek; nowe prace idą do `pico_compat`.

## Testy (`pico_tests/`)

W `pico_tests/` są małe, osobne projekty PlatformIO, z których każdy sprawdza jedną część portu (Wi-Fi, ekran, dźwięk, kartę SD,
enkoder, pilot IR i inne). Przydają się do sprawdzenia podłączenia pojedynczego modułu. Każdy ma własny `README.md`
z podłączeniem i poleceniami. Pełna lista z opisem, do czego służy każdy test, jest w [SOURCE.PL.md](SOURCE.PL.md#7-programy-testowe-pico_tests).

## Sprzęt i podłączenie

Wszystkie piny i połączenia definiuje się w pliku [`myoptions.h`](YORADIO_PICO2W/myoptions.h).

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

> **Uwaga: niektóre stare karty SD (do 2 GB) nie działają.** Ikona SD jest na stronie WWW, ale nie da się przełączyć na kartę,
> choć ta sama karta działa np. na ESP32. Biblioteka SdFat przerywa odczyt błędem `SD_CARD_ERROR_CMD12`.
>
> **Co zrobić:** użyj nowszej karty SDHC/SDXC (od 4 GB) w formacie FAT32.
>
> Kartę można sprawdzić testem `pico_tests/13c_sd_diag` (tylko czyta). Możliwe obejście dla starej karty to flaga
> `-DENABLE_DEDICATED_SPI=0` i czytanie plików porcjami po 512 B. Sprawdzone tylko w tym teście, na jednej karcie – w radiu
> nie jest włączone.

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

**Dotyk XPT2046 (opcjonalny)**

Dotyk rezystancyjny modułu ILI9341, na wspólnej magistrali SPI0 z ekranem:

| XPT2046 | Pico 2 W | Nóżka |
|---|---|---|
| T_CLK | GP18 (wspólny z SCK ekranu) | 24 |
| T_DIN | GP19 (wspólny z MOSI ekranu) | 25 |
| T_DO | GP16 (MISO) | 21 |
| T_CS | GP15 | 20 |
| T_IRQ | GP14 | 19 |

Dotyk włącza się tak jak w oryginalnym yoRadio, linią `#define TS_MODEL TS_MODEL_XPT2046` w
[`myoptions.h`](YORADIO_PICO2W/myoptions.h) (domyślnie włączony). Wyłączenie: `//` na początku tej linii i ponowna
kompilacja. Bez podłączonego dotyku radio działa normalnie.

Stuknięcie = start/stop (na liście wybór stacji), przeciągnięcie w poziomie = głośność, w pionie = lista stacji, przytrzymanie
ponad 1 s = lista stacji ↔ odtwarzacz. Jeśli punkt dotyku wypada po przekątnej, przełącz na stronie WWW „Flip touch”: ma być
ustawione tak samo jak „Flip screen”.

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

**Wolne piny** (przyciski): GP1, GP2, GP3, GP22 (+ GP14, GP15, GP16 bez dotyku XPT2046). GP22 nie używać do PWM (zawieszało radio, przyczyna nieznana). GP23, 24, 25, 29 zajmuje Wi-Fi.

## Kompilacja yoRadio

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

## Problemy

Zacznij od konsoli: `pio device monitor -f time` w katalogu `YORADIO_PICO2W`. Log startowy pokazuje większość problemów
z podłączeniem i Wi-Fi. Porównaj przewody z tabelami w części [Sprzęt i podłączenie](#sprzęt-i-podłączenie); łatwo przeoczyć
brakujący przewód masy.

| Objaw | Co sprawdzić lub zrobić |
|---|---|
| Płytka nie startuje albo sama się restartuje | Przytrzymaj BOOTSEL przy podłączaniu USB i wgraj `pico2w_200mhz`. Jeśli to pomoże, płytka nie jest stabilna przy 250 MHz. |
| Radio nie łączy się z siecią Wi-Fi | Po nieudanych próbach uruchamia własny punkt dostępowy `yoRadioAP` (hasło `12345987`). Połącz się z nim, otwórz `http://192.168.4.1/` i wpisz ponownie nazwę sieci i hasło. |
| Strona WWW się nie otwiera | Użyj adresu IP radia; nazwy `.local` w tej wersji nie działają. |
| Strona WWW jest pusta lub niepełna | Wgraj pliki poleceniem `pio run -e pico2w_250mhz -t uploadfs`. Nadpisuje ono zapisane sieci Wi-Fi i listę stacji. |
| Ekran jest ciemny, biały albo pokazuje śmieci | Sprawdź zasilanie oraz przewody LED (GP0), CS, DC i RESET, potem uruchom `pico_tests/05_spi_wire_display` z `-e pico2w`. |
| Brak dźwięku | Sprawdź głośność, zasilanie 5 V oraz przewody BCLK, LRC i DIN (GP6, GP7, GP8). Pinów SD i GAIN w MAX98357A nie podłączaj. |
| Jedna stacja się rwie, inne grają dobrze | Jeśli jej adres zaczyna się od `https://`, spróbuj `http://` (pomaga przy SomaFM). |
| Stacje AAC się rwą | Użyj `pico2w_250mhz`; przy wolniejszym zegarze może zabraknąć mocy na AAC 48 kHz. |
| Stacja w ogóle nie gra | FLAC i HLS (`.m3u8`) nie są obsługiwane. Użyj adresu MP3 lub AAC tej stacji. |
| Dźwięk się rwie podczas wgrywania pliku przez stronę WWW | To normalne i mija po zakończeniu wgrywania. |
| Karta SD nie działa | Użyj karty w formacie FAT32 z plikami MP3 lub AAC. Jeśli na karcie jest katalog `music`, używany jest tylko on. Ikona SD na stronie WWW nie oznacza, że karta została wykryta; szukaj w konsoli `SD Not Found`. Stare karty do 2 GB: patrz uwaga pod tabelą podłączenia karty SD. Test: `pico_tests/13_sd`. |
| Ustawienia znikają albo słychać trzask przy ich zapisie | Znajdź w logu startowym linię `EEPROM`. Jeśli jest w niej `brak pamięci I2C`, sprawdź zasilanie, masę oraz przewody SDA i SCL modułu AT24C128. |
| Enkoder działa w odwrotną stronę | Zamień przewody CLK i DT. |
| Enkoder albo pilot IR nie reaguje | Oba moduły muszą być zasilane z 3,3 V. Testy: `pico_tests/14b_encoder_filtr`, `pico_tests/15_ir`. Kody pilota przypisuje się na stronie WWW radia. |
| Radio się zawiesza | Zapisz log z konsoli, zwłaszcza linie z `[hangmon]`; pokazują, które zadanie stanęło. |

Ograniczenia, których nie da się usunąć ustawieniami ani przewodami, są opisane w SOURCE.PL.md w części
[Znane problemy i dalsze prace](SOURCE.PL.md#12-znane-problemy-i-dalsze-prace).

## Biblioteki używane przez wersję Pico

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

## Licencja

yoRadio ([e2002/yoradio](https://github.com/e2002/yoradio), [VaraiTamas/yoRadio](https://github.com/VaraiTamas/yoRadio))
jest na licencji **GNU General Public License v3.0**, więc ten port (`YORADIO_PICO2W`) jest udostępniany na tej samej
licencji. Biblioteki-nakładki `pico_compat` i `pico_audio`: **GPL-3.0-or-later**; `pico_irremote` zachowuje
LGPL-2.1 biblioteki IRremoteESP8266 (`pico_irremote/LICENSE`), a `pico_wifi` LGPL-2.1 z arduino-pico
(`pico_wifi/LICENSE`). Pełny tekst: [`LICENSE`](LICENSE).
Wymienione wyżej biblioteki zachowują własne licencje.
