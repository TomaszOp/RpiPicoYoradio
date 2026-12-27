# Projekt: yoRadio na RP Pico 2 W – ustalenia

Cel projektu: zob. `cel_projektu.md`.

## Koncepcja

_2026-11-27_

- Rdzeń yoRadio (`src/core` i reszta logiki) modyfikujemy w jak najmniejszym stopniu.
- Biblioteki i API specyficzne dla ESP32 zastępujemy warstwą wrapperów na Pico. Wrapper ma ten sam
  interfejs, którego używa yoRadio.
  - Przykład: wrapper na NVS/Preferences (nvsparams) zbudowany na mechanizmach Pico, który udostępnia
    wszystkie funkcje używane przez yoRadio.
  - Tak samo audio: wrapper na bibliotekę dostępną dla Pico. Wybór tej biblioteki ustalimy później.
- Do ustalenia teraz:
  - framework,
  - czy używamy FreeRTOS,
  - lista bibliotek i API, które trzeba dostarczyć yoRadio (inwentaryzacja: `zaleznosci_esp32.md`).

## Do dostrojenia w gotowej wersji

Lista parametrów do ponownego sprawdzenia i dostrojenia w projekcie integracyjnym (etap 11) na docelowej płytce.

1. **Bufory DMA I2S (rozmiar i liczba)**
   - Obecnie: **3 × 4096 ramek** (ustalenie 2026-11-28).
   - Gdzie: `pico_audio/src/Audio.cpp`, makra `AUDIO_I2S_BUF_FRAMES` i `AUDIO_I2S_BUF_COUNT`; zmiana bez edycji kodu
     przez `build_flags`: `-DAUDIO_I2S_BUF_FRAMES=… -DAUDIO_I2S_BUF_COUNT=…`.
   - Ograniczenie: przy zapisie do flash przerwania są wyłączone na obu rdzeniach – zmierzone 56–59 ms
     (`EEPROM.commit()`, test 07a). Jeden bufor musi trwać dłużej niż ten postój, inaczej słychać trzask.
   - Warianty (44,1 kHz; RAM = bufory + bufor ciszy o rozmiarze jednego bufora):

     | Wariant | Jeden bufor | Opóźnienie (całość) | RAM | Uwagi |
     |---|---|---|---|---|
     | 12 × 1024 | 23 ms | 279 ms | 52 KB | trzaski przy zapisie do flash (zmierzone) |
     | 4 × 3072 | 70 ms | 279 ms | 60 KB | mały zapas nad 59 ms |
     | **3 × 4096** | **92 ms** | **279 ms** | **64 KB** | **obecnie** |
     | 4 × 4096 | 92 ms | 372 ms | 80 KB | bez trzasków (zmierzone), większy zapas na dekodowanie |

   - Do sprawdzenia: zapas heap na Pico 2 W bez PSRAM (Wi-Fi + TLS + dekoder AAC), czas kasowania sektora na docelowej
     kości flash.
   - Obserwacja z 07a: przy 3 buforach jeden dłuższy zapis LittleFS (Preferences 81 ms, przerwa w podawaniu danych
     75 ms) dał jedno niedopełnienie (wstawiony bufor ciszy, +1, niesłyszalne). Przyczyna: zadanie audio czytało plik
     z LittleFS i czekało na wspólną blokadę `FsLock` na czas zapisu, a przy 3 dużych buforach w kolejce bywa mniej
     gotowego dźwięku (bufor wypełniany częściowo nie gra). Przy strumieniach z sieci odczyt nie idzie przez LittleFS.
     Jeśli stanie się słyszalne: 4 × 3072 lub 4 × 4096 albo punkt 2 (odkładanie zapisów).
2. **Odkładanie zapisów Preferences/EEPROM w trakcie odtwarzania**
   - yoRadio odkłada zapis głośności o 3 s (`player.cpp`, `_volTimer`), ale inne zapisy (stacja, ustawienia z WWW)
     idą od razu. Do zrobienia w etapie 11: łączenie i odkładanie zapisów, przegląd wszystkich miejsc zapisu.

3. **`WiFi.begin` blokuje w arduino-pico** (test 06): `beginNoBlock` czeka w `CYW43::begin` na dołączenie do sieci
   (zmierzone 3–7 s, limit `WiFi.setTimeout`, domyślnie 15 s), a na ESP32 `begin` wraca od razu. W yoRadio
   (`MyNetwork::wifiBegin`, `WiFi.reconnect()` w handlerze utraty sieci) ekran nie odświeża się w tym czasie.
   Do rozważenia w etapie 11: `begin` w osobnym zadaniu na rdzeniu 0 (uwaga: równoległe odczyty stanu w czasie `begin`
   zawieszały sterownik – patrz Ustalenia, Wi-Fi) albo krótszy limit `WiFi.setTimeout`.
4. **Wi-Fi – do przeglądu w etapie 11** (test 06):
   - zadanie zdarzeń Wi-Fi na rdzeniu 0 (zamiast ustalonego rdzenia 1) i priorytety po przejściu na 6.4.0
     (`loop()` = 16, zadania yoRadio na rdzeniu 0 zawsze niżej) – sprawdzić z całym yoRadio,
   - obejścia w wifi_compat (`stopAp`, `ensureStaDefault`, pomijanie `reconnect()` w trybie AP) – usunąć, gdy
     arduino-pico wyda poprawkę PR #3653 (`softAPdisconnect` w samym trybie AP),
   - `getLocalTime` blokuje wywołującego (yoRadio: do 5 s, jak na ESP32).
6. **WAŻNE – obejścia do usunięcia:** osobna sekcja „WAŻNE: obejścia do usunięcia” (poniżej).
7. **Do sprawdzenia w przyszłości: HTTPS z SomaFM tylko ok. 28 kbit/s** (zanotowane na prośbę użytkownika 2026-11-28).
   - Objaw: stacje SomaFM po HTTPS (np. `https://ice4.somafm.com/groovesalad-128-mp3`) grają z przerwami (ok. pół
     sekundy dźwięku, pół sekundy przerwy); dane przychodzą po ok. 417 B (jedna ramka MP3 = jeden rekord TLS)
     co ok. 175 ms. Ten sam serwer po HTTP: 131–349 kbit/s, bez przerw. Radio Paradise po HTTPS działa.
   - Ustalone: to nie nasz kod ani arduino-audio-tools – czysty przykład biblioteki (`pico_tests/07c_audiotools_czysty`)
     i sam `WiFiClientSecure` z arduino-pico 6.4.0 (env `raw_https`) mają ten sam limit; ESP32 (yoRadio) i curl na PC
     działają. Wyłączone przyczyny: bufor strumienia, okno TCP (min. 10 KB), oszczędzanie energii Wi-Fi (PM wyłączone),
     MFL (SomaFM nie obsługuje), natychmiastowe ACK w wrapperze (W11, nie pomogło).
   - Gotowe do uruchomienia (jeszcze nie sprawdzone): `pio run -e raw_https_ack -t upload` (natychmiastowe ACK w czystym
     arduino-pico) i `pio run -e raw_https_chacha -t upload` (szyfr ChaCha20).
   - Do decyzji użytkownika: zgłoszenie błędu autorowi arduino-pico (GitHub) z przykładem `raw_https`.
   - Obejście na razie: stacje SomaFM przez HTTP.
5. **Test do zrobienia w przyszłości (zanotowane przez użytkownika 2026-11-28):** wyłączenie routera na ok. 30 s
   i automatyczne wznowienie połączenia. Oczekiwane: DISCONNECTED (powód 200), ponowienia co ok. 15 s, GOT_IP po
   włączeniu routera, potem `h` i `t` OK. Wykonać razem z przejściem na nowszą wersję arduino-pico/FreeRTOS
   (np. wydanie z PR #3653, gdy będziemy usuwać obejścia w wifi_compat) albo przy migracji pozostałych testów na 6.4.0.

## WAŻNE: obejścia do usunięcia

Zapisane na prośbę użytkownika (2026-11-28). Każde miejsce w kodzie ma komentarz `WORKAROUND(Wn)` z tym samym
numerem. **Przy każdej zmianie wersji arduino-pico albo arduino-audio-tools przejrzeć tę listę**, usunąć to, co
poprawiono, i powtórzyć wskazany test.

| ID | Gdzie (plik, symbol) | Co obchodzi | Oczekiwana poprawka | Rodzaj | Sprawdzenie po usunięciu |
|---|---|---|---|---|---|
| W1 | `pico_compat/src/wifi_compat.cpp`: `stopAp()`, `ensureStaDefault()`, `WiFiCompatClass::softAPdisconnect()`, zamykanie AP w `mode()` | arduino-pico 6.4.0: `softAPdisconnect()`/`mode()` w samym trybie AP nie zamykają AP, interfejs AP zostaje domyślną trasą (brak internetu po powrocie do STA) | arduino-pico z PR #3653 („Fix softAPdisconnect() in AP-only mode on Pico W”) | do usunięcia | test 06: `a`, `a`, `g` (jeden interfejs STA z `*`), `h` (200 z obu rdzeni) |
| W2 | `wifi_compat.cpp`: `WiFiCompatClass::reconnect()` – pomijanie w trybie AP | `WiFiClass::_beginInternal`: `begin` w trybie AP uruchamia AP z danymi sieci STA (zgodność ESP8266) | brak zgłoszonej poprawki – sprawdzać w źródłach | do usunięcia, gdy rdzeń się zmieni; pomijanie po rozłączeniu zleconym przez aplikację zostaje (świadoma decyzja) | test 06: `a` (AP zostaje, „reconnect: pominięty (tryb AP)”) |
| W3 | `wifi_compat.cpp`: `WiFiCompatClass::channel()` (iovar „chanspec”) | `CYW43lwIP::channel()` czyta 4 B z 12-bajtowego `WLC_GET_CHANNEL` (1 zamiast 6) | brak – sprawdzać | do usunięcia | test 06: `i` – oba kanały zgodne ze skanem `n` |
| W4 | `wifi_compat.cpp`: `disconnectReason()` (kody 8/200) | `WiFiClass::reasonCode()` zwraca zawsze 255 | brak – sprawdzać | do usunięcia, gdy sterownik poda powód | test 06: `x` (200), `c` przy połączeniu (8) |
| W5 | `wifi_compat.cpp`: konstruktor `wifiCompatPowerCycleCyw43()`, `WIFI_COMPAT_REG_OFF_MS` | arduino-pico 6.1.0: zła blokada CYW43 – układ zostawał w złym stanie po zawieszeniu | arduino-pico 6.3.0 (PR #3551); od 6.3 domyślnie wyłączone | do usunięcia po migracji wszystkich projektów na ≥ 6.3 | start testu 06 (połączenie po restarcie) |
| W6 | `wifi_compat.h/.cpp`: `WiFiCompatLock` (blokada wszystkich wywołań `::WiFi`), odpytywanie z `try-lock` w `eventTask` | równoległe wywołania sterownika CYW43 z kilku zadań w 6.1.0 (zawieszenia w teście 06) | arduino-pico 6.3.0 (PR #3551) – blokada CYW43 działa | do przeglądu: może zostać (porządek wywołań), ocenić w etapie 11 | test 06 w całości + obciążenie (audio + WWW) w etapie 11 |
| W7 | `pico_compat/src/freertos_compat.h`: `YO_MAX_TASK_PRIORITY` – gałąź dla 8 priorytetów | arduino-pico ≤ 6.2: 8 priorytetów FreeRTOS (od 6.3: 32) | — | gałąź 8 priorytetów do usunięcia po migracji testów na 6.4.0 | test 01 |
| W8 | `pico_compat/src/fs_lock.h/.cpp`: `FsLock` | LittleFS w arduino-pico ≤ 6.3 bez obsługi wielu zadań/rdzeni | arduino-pico 6.4.0 (LittleFS multithread) | do przeglądu przy migracji etapów 03/04 | testy 03, 04 (zapis/odczyt z dwóch rdzeni) |
| W9 | `pico_audio/src/Audio.cpp`: `Pipeline::copyOnce()` zamiast `StreamCopy` | arduino-audio-tools 1.2.6: `StreamCopy` czyta przez `Stream*`, a na arduino-pico (bez `USE_STREAM_READ_OVERRIDE`) `Stream::readBytes` nie jest wirtualne – plik czytany bajt po bajcie (60–100% rdzenia, trzaski) | brak (arduino-audio-tools) | stałe, dopóki biblioteka się nie zmieni | test 07a: obciążenie zadania audio (ok. 30% rdzenia), brak niedopełnień |
| W10 | `pico_audio/src/Audio.cpp`: `AUDIO_I2S_BUF_FRAMES/COUNT` (3 × 4096) | zapis do flash wyłącza przerwania na obu rdzeniach (56–59 ms), przerwanie DMA I2S musi zdążyć w czasie jednego bufora | — (właściwość sprzętu i rdzenia) | stałe (do dostrojenia, „Do dostrojenia” pkt 1) | test 07a: `1`, `2` w trakcie odtwarzania, bez trzasków |
| W11 | `pico_audio/src/Audio.cpp`: `Pipeline::quickAck()`, `AUDIO_TCP_QUICKACK` (domyślnie 0 – wyłączone) | próba: natychmiastowe ACK TCP dla SomaFM po HTTPS (ok. 28 kbit/s) – **nie pomogła** (dane dalej co ok. 175 ms po ok. 600 B), po włączeniu raz zawiesił się cały układ | — | eksperyment; do usunięcia, jeśli przyczyna SomaFM HTTPS okaże się inna | test 07b: stacje 6 i 8 |
| W12 | `pico_wifi/` (kopia biblioteki WiFi z arduino-pico 6.4.0): `src/include/ClientContext.h` – `unref()`, `discard_received()`, `_consume()` w zadaniu LWIP (2026-12-23) | zmiana listy odebranych danych bez blokady: pakiet odebrany w chwili zamykania połączenia trafiał do zwolnionego pbuf; prawdopodobna przyczyna zawieszeń przy zmianie stacji (hangmon: LWIP 97 % rdzenia 0) | brak zgłoszenia; w master (2026-12-23) bez zmian | usunąć katalog i wpis `WiFi=symlink://../pico_wifi`, gdy arduino-pico to naprawi; **przy każdej nowej wersji arduino-pico odświeżyć kopię** | 30–40 szybkich przełączeń Tuba ↔ Yanosik (do zrobienia); w razie zawieszenia raport podaje położenie LWIP (PC/LR) |
| W13 | `pico_audio/src/Audio.cpp`: `DecoderArena` – jedna stała pamięć 80 KB wspólna dla dekoderów AAC i MP3 (nigdy naraz; MP3 przez flagi `-Wl,--wrap=helix_malloc,--wrap=helix_free` w `platformio.ini`); klasy `GuardedAac`, `SafeAACDecoder`, `ArenaMp3`, `SafeMP3Decoder` – do dekodera AAC trafiają tylko całe ramki ADTS, za którymi widać nagłówek następnej ramki, a nieudany start dekodera zatrzymuje stację z jednym komunikatem; zmiana 44,1 ↔ 48 kHz przez `I2S::setFrequency()` zamiast `end()`/`begin()` (bez ponownego przydzielania 64 KB buforów). `pico_compat/src/hang_monitor.cpp`: „największy blok” w `[usage]` (2026-12-23) | arduino-libhelix 0.9.4 i arduino-audio-tools 1.2.6: (1) dekoder AAC potrzebuje ok. 80 KB, w tym jednego bloku 51 KB, przy każdej zmianie stacji; gdy go nie dostanie, `begin()` i tak zwraca true, a wszystkie dane są odrzucane: w starym kodzie pętla bez końca w `CodecAACHelix::write()` i stojący `loop()`, po dodaniu resetu cisza i setki „dekoder zablokowany”. Podział sterty przy zmianach stacji to najbardziej prawdopodobna przyczyna na Pico (symulacja; bloku na Pico nie zmierzono). (2) Na uszkodzonych danych AAC Helix potrafi się zapętlić albo czytać poza buforem (tylko test na komputerze). (3) MP3: przypadkowe bajty wzięte za nagłówek „free format” dają rozmiar -1 i `memcpy()` poza pamięć (tylko test na komputerze); `ArenaMp3::decode()` pomija takie ramki | brak zgłoszenia | gdy biblioteki to naprawią: `SafeAACDecoder` -> `AACDecoderHelix`, `SafeMP3Decoder` -> `MP3DecoderHelix`, usunąć flagi `--wrap` | komputer: 2000 przełączeń AAC/MP3 bez nieudanego startu, także z kontrolą pamięci; start MP3 od losowego miejsca: awaria w 37 z 300 serii po 20 startów, po poprawce 0; uszkodzone dane AAC, 6 rodzajów po 300 prób: stary kod 577 pętli w `write()`, 4 w dekoderze, 9 błędów pamięci, nowy 4/300 tylko przy pojedynczych zmienionych bajtach wewnątrz ramki (błąd samego Helixa). Pico: do zrobienia (przełączanie Yanosik ↔ Tuba, „największy blok” w `[usage]`) |
| W14 | `pico_wifi/src/WiFiClass.cpp`: `noLowPowerMode()`, `defaultLowPowerMode()`, `aggressiveLowPowerMode()` przez `lwip_callback()` w zadaniu LWIP (2026-12-23) | arduino-pico 6.4.0 z FreeRTOS: `cyw43_wifi_pm()` wołane spoza zadania LWIP trzyma muteks CYW43 i czeka na odpowiedź; pakiet odebrany w tym czasie idzie do zadania LWIP, które czeka na ten sam muteks. Objaw: start staje po połączeniu z Wi-Fi (`WiFi.setSleep(false)`), hangmon: `CORE0` i `LWIP` w stanie B, `CORE0` z priorytetem 30, potem „NTP: BŁĄD DNS”. Przyczyna ustalona z logu i kodu, nie odtworzona | brak zgłoszenia | gdy arduino-pico będzie wykonywać `cyw43_wifi_pm()` w zadaniu LWIP (jak `cyw43_ioctl()`); do tego czasu przy odświeżaniu kopii `pico_wifi` przenieść zmianę | ok. 20 startów, każdy do „Ready!” (do zrobienia) |

## Ustalenia

### 2026-11-27

- **Płytka:** Raspberry Pi Pico 2 W **z PSRAM**. PSRAM przejmuje rolę 8 MB PSRAM z ESP32-S3: bufor strumienia i dekodery.
  Konkretną płytkę i pojemność PSRAM dobierzemy później.
- **Ekran:** odtwarzamy kod z wersji ESP32, czyli **Adafruit GFX** (biblioteka działa na RP2350). TFT_eSPI odpada.
  Model ekranu i dotyk zależą od płytki/sprzętu i ustalimy je później.
- **Audio:** dźwięk wychodzi na zewnętrzny DAC I2S, bez kodeka ES8311 (odpada konfiguracja przez I2C i MCLK).
  Model DAC dowolny (standardowy I2S). Co jest za DAC-iem (wzmacniacz, głośnik), jest poza zakresem projektu.
- **Formaty audio:** do omówienia w następnym kroku.
- **Wersja arduino-pico: 6.4.0** (decyzja użytkownika 2026-11-28; przypięta w `platformio.ini`:
  `platform_packages = framework-arduinopico@https://github.com/earlephilhower/arduino-pico.git#6.4.0`).
  - Powód: w 6.1.0 (wersja zainstalowana lokalnie przy analizach, nie wybrana świadomie) blokada CYW43 pod FreeRTOS
    nie działała (`cyw43_thread_enter` z limitem 1 tiku i ignorowanym wynikiem, synchroniczne czekanie na zadanie lwIP
    pod tą blokadą). Skutek w teście 06: zawieszenie przy rozłączaniu Wi-Fi i układ CYW43 w złym stanie do odłączenia
    zasilania. Poprawka w 6.3.0 (PR #3551, #3550); 6.4.0 dodatkowo: LittleFS z wielu zadań/rdzeni,
    `WiFi.powerOff()/powerOn()`, `attachInterrupt` w RAM.
  - Zmiany: 32 priorytety FreeRTOS zamiast 8 – `loop()` ma 16 (było 4), lwIP 30, IdleCore 31; limit priorytetu zadań
    z kodu ESP `YO_MAX_TASK_PRIORITY` = 29 (dla starszych wersji bez zmian: 6). Priorytety yoRadio (2–5) przechodzą
    bez zmian, ale zadania na rdzeniu 0 mają teraz zawsze niższy priorytet niż `loop()` – do przejrzenia w etapie 11.
    Wyłączanie CYW43 przy starcie (`WIFI_COMPAT_REG_OFF_MS`) od 6.3 domyślnie wyłączone.
  - Stan: na 6.4.0 jest etap 06; pozostałe testy (01–05, 07a) na razie mają w `platformio.ini` domyślną wersję
    platformy (6.1.0) i będą przeniesione później. Uwaga: PlatformIO trzyma jedną kopię `framework-arduinopico`,
    więc budowanie starszych testów może pobrać 6.1.0 ponownie (około 11 min) i podmienić pakiet.
  - `FsLock` (pico_compat) zostaje; czy jest zbędny przy LittleFS z 6.4.0 – do oceny przy migracji etapów 03/04.
- **Framework:** arduino-pico (Earle Philhower) w PlatformIO, z **FreeRTOS SMP**. Rdzeń yoRadio korzysta z FreeRTOS
  (6 zadań, 5 kolejek, 2 mutexy, timer). Zgodność zapewnia nagłówek kompatybilności
  (np. `xTaskCreatePinnedToCore` → `xTaskCreateAffinitySet`).
- **Warstwa zgodności FreeRTOS i ESP.*** (szczegóły: `analiza_freertos_esp.md`, rozdz. 6):
  - FreeRTOS SMP włączany flagą `PIO_FRAMEWORK_ARDUINO_ENABLE_FREERTOS`.
  - Katalog `pico_compat/` wymuszony przez `-include`: `freertos_compat.h`, `esp_compat.h` (klasa `EspClass`
    i obiekt `ESP`) oraz nagłówki-atrapy o nazwach z ESP.
  - Mapowanie rdzeni `YO_CORE_MAP`: ESP0→Pico1, ESP1→Pico0.
  - Wrapper zadań przelicza stos z bajtów na słowa (/4) i obcina priorytety do 0–7.
  - `ESP_ARDUINO_VERSION`: dostarczamy własny `NetworkUdp.h` → `WiFiUdp.h`.
  - W `options.h` i `optionschecker.h` dodajemy gałąź dla Pico (świadoma, minimalna zmiana rdzenia).
  - **Zasada (z testu etapu 01):** `attachInterrupt()` wołamy tylko z rdzenia 0 (`setup()`/`loop()`).
    Wołane z zadania na rdzeniu 1 zawiesza rdzeń 1 pod FreeRTOS w arduino-pico. yoRadio rejestruje przerwania
    w `setup()`, więc spełnia tę zasadę.

- **Preferences** (szczegóły: `analiza_preferences.md`, rozdz. 5):
  - Pełny wrapper `pico_compat/Preferences.h/.cpp` na LittleFS: plik `/nvs/<ns>.kv`, dane w RAM,
    zapis natychmiastowy i atomowy (tmp + rename).
  - Główna konfiguracja zostaje w EEPROM z arduino-pico (wpływ `commit()` na audio sprawdzamy w testach).
  - W LittleFS rezerwujemy 64 KB na `/nvs`.

- **Audio: wrapper klasy Audio na arduino-audio-tools (plan awaryjny: port audioI2S)** (zatwierdzone 2026-11-27;
  szczegóły: `analiza_audio_tools.md`, porównanie: `analiza_audio.md`, rozdz. G). ESP8266Audio i BackgroundAudio są wykluczone.
  Rdzeń yoRadio (`Player : public Audio`) zostaje bez zmian.

  **Co trzeba zrobić:**

  - [ ] **Klasa `Audio` w `pico_compat`** z metodami używanymi przez Player:
    - `connecttohost`, `connecttoFS`, `stopSong`, `isRunning`, `loop`,
    - `setVolume`, `setVolumeSteps`, `setTone`, `setBalance`, `forceMono`,
    - `getVUlevel`, `inBufferFilled`, `inBufferFree`,
    - `getAudioFilePosition`, `getAudioCurrentTime`, `getAudioFileDuration`,
    - `setPinout`, `setConnectionTimeout`.
  - [ ] **Mapowanie zdarzeń na `msg_t` / `audio_info_callback`:**
    - StreamTitle, icy-name, icy-description, icy-url, icy-br / bitrate,
    - ID3, EOF,
    - teksty `evt_info` zgodne z `core/audiohandlers.h`,
    - `evt_lasthost`.
  - [ ] **Strumienie:**
    - potok `ICYStream` → `MultiDecoder` + `MimeDetector` → `VolumeStream` / `Equalizer3Bands` / `VolumeMeter` → `I2SStream`,
    - HTTPS (`WiFiClientSecure`, `setInsecure`),
    - przekierowania i chunked (w bibliotece),
    - auth user/pwd,
    - `setConnectionTimeout`.
  - [ ] **Parser playlist** `.m3u` / `.pls` / `.asx` (biblioteka go nie ma).
  - [ ] **Sterowanie dźwiękiem:**
    - balans (głośność L/R),
    - `forceMono`,
    - krzywa głośności i kroki (`setVolumeSteps`),
    - `setTone` → `Equalizer3Bands`,
    - `getVUlevel` → `VolumeMeter`.
  - [ ] **Pliki z SD/FS** (`connecttoFS`):
    - wybór dekodera,
    - start od pozycji,
    - pozycja, czas i długość.
  - [ ] **`I2SStream`:** konfiguracja pinów (`setPinout`; na RP2040/RP2350 LRC = BCLK+1).
  - [ ] **PSRAM dla RP2350 w audio-tools:** już w bibliotece przy `RP2350_PSRAM_CS` (wystarczy płytka z PSRAM w konfiguracji), do sprawdzenia w prototypie.
  - [ ] **Zadanie FreeRTOS** dla dekodowania.
  - [ ] **Opcjonalnie (później):** `HLSStream` (`.m3u8`), na razie pominięte.

  **Szczegóły audio** (zatwierdzone 2026-11-27):

  - wersja arduino-audio-tools **1.2.6** (wrzesień 2026), przypięta na sztywno, + arduino-libhelix w wersji zgodnej z 1.2.6, przypięta,
  - formaty na start: **MP3 + AAC-LC + HE-AAC v1**, a reszta po pomiarach,
  - **HLS pominięty** w pierwszej wersji (brak stacji `.m3u8`), HTTPS wymagany (52 z 86 stacji),
  - zadanie audio na **rdzeniu 1** z najwyższym priorytetem wśród zadań yoRadio (wyjątek od `YO_CORE_MAP`),
    do potwierdzenia pomiarem.

  - własny parser playlist `.m3u/.pls/.asx` we wrapperze,
  - prototyp pomiarowy na arduino-audio-tools przed portem całości
    (Pico 2 W + DAC, MP3/AAC po HTTP/HTTPS, pomiar rdzeni i pamięci).

  Wszystkie punkty audio są zatwierdzone.

- **OTA: brak w wersji Pico** (2026-11-27).
  - `Update`/`ArduinoOTA`/espota mają w `pico_compat` tylko zaślepki (stub), żeby rdzeń kompilował się bez zmian.
  - Środowisko `ota` w platformio.ini pomijamy.
  - OTA jest wyłączone w `myoptions.h` / gałęzi Pico (`USE_OTA false`).
  - Firmware i obraz FS wgrywa się przez USB (`pio run -t upload` / `-t uploadfs`).
  - Miejsca w rdzeniu objęte stubem `Update`:
    - `netserver.cpp:6` (`#include <Update.h>`),
    - `:80–82` (`updateError()`: `getError`, `errorString`),
    - `:931–955` (handler uploadu `/update`: `begin(UPDATE_SIZE_UNKNOWN, U_SPIFFS/U_FLASH)`, `write`, `end`,
      `hasError`, `printError`),
    - `:1092–1097` (odpowiedź `/update`: `hasError`).

    Strona `data/www/updform.html.gz` (formularz `action="/update"`, `updatetarget` = firmware/spiffs) zostaje,
    a wysłanie zwróci błąd „OTA wyłączone”. Część z `ArduinoOTA` w `main.cpp` (25, 40, 119, 139) jest pod `#if USE_OTA`.

- **FS: SPIFFS → LittleFS** (zatwierdzone 2026-11-27; szczegóły: `analiza_fs.md`, rozdz. 9):
  - klasa `SpiffsCompat` w `pico_compat/SPIFFS.h` (`begin(bool)`, `totalBytes`, `usedBytes`), rdzeń bez zmian,
  - `FILE_READ/WRITE/APPEND` = `"r"/"w"/"a"`, `U_SPIFFS` → `U_FS`,
  - struktura `/www`, `/data`, `/nvs` bez zmian, obraz przez `pio run -t uploadfs` (`board_build.filesystem = littlefs`),
  - LittleFS minimum 1 MB (4 MB flash: program około 3 MB / FS 1 MB); ostatecznie po wyborze płytki,
  - przeglądanie katalogów SD przechodzi do wrappera SD.

- **Wi-Fi i czas** (zatwierdzone 2026-11-27; szczegóły: `analiza_wifi_czas.md`, rozdz. 6):
  - **Wi-Fi** (`pico_compat/wifi_compat`):
    - `begin` → `beginNoBlock`,
    - `reconnect()` (disconnect + beginNoBlock),
    - `setSleep(false)` → `noLowPowerMode()`,
    - `onEvent` emulowane zadaniem FreeRTOS (GOT_IP/DISCONNECTED, około 500 ms, rdzeń 1),
      **zmiana po teście 06 (2026-11-28): rdzeń 0, odpytywanie co 250 ms** – zadanie na rdzeniu 1 odczytujące stan
      `::WiFi` równolegle z inicjalizacją CYW43 i dołączaniem do sieci (`begin` na rdzeniu 0) zawieszało `begin` na stałe.
      Poprawka: wspólny muteks dla wywołań `::WiFi` w warstwie zgodności, odpytywanie pomijane w trakcie
      `begin`/`reconnect`, zadanie na rdzeniu 0 (tym samym co zadanie lwIP),
    - `WIFI_AUTH_OPEN` → `ENC_TYPE_NONE`,
    - kod kraju `-DWIFICC=CYW43_COUNTRY_POLAND`.
  - **Czas** (`pico_compat/time_compat`):
    - `#undef configTime` arduino-pico + własne `configTime` (offsety → TZ + `NTP.begin`),
    - własne `getLocalTime`,
    - RTC DS3231 bez zmian.

- **Serwer WWW – zmiana 2026-11-28 (decyzja użytkownika):** w etapie 08 zaczynamy od gotowych bibliotek z obsługą
  RP2350: **ESP32Async ESPAsyncWebServer v3.12.1 + RPAsyncTCP v1.3.2** (przypięte; README: „ESP32, ESP8266, RP2040,
  RP2350”), czyli dotychczasowego planu awaryjnego, zamiast portu AsyncTCP dołączonego do yoRadio. API to samo, którego
  używa `netserver.cpp`; port AsyncTCP zostaje planem awaryjnym, jeśli test 08 wypadnie źle.
- **Serwer WWW i MQTT** (zatwierdzone 2026-11-27; szczegóły: `analiza_www_mqtt.md`, rozdz. 7):
  - port dołączonego AsyncTCP na lwIP arduino-pico (bez `tcpip_api_call`), ESPAsyncWebServer bez zmian API
    (SHA1/MD5/base64 z arduino-pico),
  - `AsyncClient` (pogoda, DLNA) korzysta z tego samego portu,
  - MQTT opcjonalne, poza MVP,
  - limit klientów WebSocket około 3 i test obciążeniowy w prototypie,
  - Digest auth przez `MD5Builder`,
  - plan awaryjny: ESP32Async ESPAsyncWebServer + RPAsyncTCP.

- **Pozostałe** (zatwierdzone 2026-11-27; szczegóły: `analiza_pozostale.md`, decyzje):
  - **SD:** `SDManager` jako `fs::FS` na `SDFS` (SPI podstawowo, SDIO opcjonalnie), `getNextFileName` przez `openNextFile`.
  - **mDNS:** LEAmDNS + cykliczne `MDNS.update()` w zadaniu compat.
  - **DLNA wycięte całkowicie:** nie definiujemy `USE_DLNA` (makro obejmuje `network/dlna_*`, trasy DLNA w netserver,
    `config`, `player`, `audiohandlers`, `main`). HTTPClient, `AsyncClient` dla DLNA, zadanie `dlna_worker`,
    pliki `playlist_dlna` i `WiFiUDP` (SSDP) odpadają razem z nim.
  - **Deep sleep:** stuby.
  - **IR:** poza MVP.
  - **Nakładki SPI/Wire** w `pico_compat` (`SPIClass(HSPI)`, `SPI.begin(piny)`, `Wire.begin(sda, scl)`).
  - **ADC:** `analogReadResolution(12)`.
  - Nextion, ES8311 i `boards/ws_s3_lcd154` nie są kompilowane.
- **RP2350 ma 2 sprzętowe kontrolery SPI (SPI0, SPI1) i 2 I2C.** Wi-Fi CYW43 używa PIO, a PSRAM QMI, więc oba SPI
  są wolne dla ekranu i karty SD. Przydział pinów do ustalenia po wyborze płytki.

- **Bufory DMA I2S: 3 × 4096 ramek** (zatwierdzone przez użytkownika 2026-11-28):
  - 3 bufory po 92 ms (44,1 kHz) = 48 KB + 16 KB bufor ciszy w AudioBufferManager, razem ok. 64 KB SRAM;
    opóźnienie dźwięku bez zmian (279 ms, jak przy 12 × 1024).
  - Powód: przy zapisie do flash (EEPROM, LittleFS/Preferences) arduino-pico pod FreeRTOS wyłącza przerwania
    na OBU rdzeniach (`idleOtherCore`). Zmierzone: `EEPROM.commit()` 57–60 ms, przerwania wyłączone 56–59 ms.
    Przerwanie DMA, które przestawia bufory, może się spóźnić najwyżej o JEDEN bufor; dłużej = DMA odtwarza pamięć
    za buforem (trzask, niewidoczny w liczniku niedopełnień). Liczy się rozmiar bufora, nie ich liczba.
  - Wyniki testu 07a: 1024 ramki (23 ms) – trzaski; 4096 ramek (92 ms) – bez trzasków.
  - Zmiana przy kompilacji: `-DAUDIO_I2S_BUF_FRAMES=… -DAUDIO_I2S_BUF_COUNT=…`.
  - Do sprawdzenia: zapas heap na Pico 2 W (bez PSRAM) w etapach 06/07b, gdy dojdą Wi-Fi i TLS.
- **Odkładanie zapisów ustawień w trakcie odtwarzania** (zatwierdzone 2026-11-28, do zrobienia w etapie 11):
  zapisy Preferences/EEPROM w czasie grania łączone i odkładane (yoRadio już odkłada zapis głośności o 3 s –
  `player.cpp`, `_volTimer`); przejrzeć pozostałe zapisy (stacja, ustawienia z WWW) i ograniczyć ich liczbę.

- **Organizacja prac** (propozycja użytkownika, 2026-11-27):
  - **każda biblioteka/wrapper to osobny etap** z **własnym programem testowym**,
  - na końcu **osobny projekt integracyjny**, który łączy funkcje (rdzeń yoRadio + wszystkie wrappery).
  - Kolejność etapów i struktura katalogów: propozycja w sekcji „Plan etapów” (do zatwierdzenia).

## Plan etapów (kolejność zatwierdzona 2026-11-27; struktura katalogów do zatwierdzenia)

Zasada (pomysł użytkownika):

- każda biblioteka/wrapper to osobny etap z własnym programem testowym i kryterium zaliczenia,
- na końcu jest projekt łączący funkcje.

### Ryzyka (z testów)

- Zapis do flash trwa około 115 ms na zapis Preferences (kasowanie sektora + LittleFS); w tym czasie arduino-pico
  wstrzymuje drugi rdzeń i wyłącza przerwania na obu rdzeniach. Zmierzone w 07a: `EEPROM.commit()` – przerwania
  wyłączone 56–59 ms. Przy buforze DMA I2S 23 ms były trzaski; rozwiązanie: bufory 3 × 4096 ramek (92 ms) i odkładanie
  zapisów w etapie 11 (patrz Ustalenia). Przy wolniejszej kości flash kasowanie sektora może trwać dłużej (W25Q: maks. 400 ms).
- Zapis LittleFS trwa około 50 KB/s (kasowanie flash). Wystarcza dla playlist, indeksów i uploadu plików WWW,
  ale nie nadaje się na bufor audio.
- **Szybkość ekranu:** `fillRect`/`fillScreen` w Adafruit_SPITFT na RP2040/RP2350 wysyła piksel po pikselu
  (`spi_write_blocking` po 2 B). Daje to 11,7 fps pełnego ekranu, około 1/3 teoretycznej (30,5 fps przy 37,5 MHz).
  Zapis blokowy (`writePixels`) daje 26,7 fps, czyli możliwy zysk 2,3×.
  - yoRadio przerysowuje głównie fragmenty (widgety, przewijany tekst), więc to nie blokuje.
  - Ewentualna optymalizacja bez zmiany rdzenia: poprawiona kopia Adafruit GFX (`writeColor` przez zapis 16-bit / DMA)
    w projekcie łączącym. Test 05 mierzy dla porównania zapis blokowy (`writePixels`).
- **`printf`/`snprintf` z `%f`:** arduino-pico linkuje newlib-nano bez obsługi float w printf, więc wynik jest pusty
  (wykryte w teście 04). yoRadio używa `%f` (pogoda, fragmentacja, jasność), dlatego we wszystkich projektach
  dodajemy `-Wl,-u,_printf_float` do `build_flags` (około 12 KB flash). Sama arytmetyka float działa bez zmian.

### Struktura katalogów (propozycja)

| Katalog | Zawartość |
|---|---|
| `Yoradio/pico_compat/` | wspólna biblioteka PlatformIO ze wszystkimi wrapperami (`library.json`), używana przez testy i projekt łączący (`lib_extra_dirs` lub `symlink://`) |
| `Yoradio/pico_tests/NN_nazwa/` | osobny projekt PlatformIO na etap: `platformio.ini` (arduino-pico, `rpipico2w`, FreeRTOS), `src/main.cpp` z testem, `README.md` z kryteriami zaliczenia |
| `Yoradio/YORADIO_PICO2W/` | projekt łączący: kopia źródeł yoRadio z wersji ESP32 (rdzeń bez zmian) + `pico_compat`; funkcje włączane kolejno po zaliczeniu etapów |
| `YORADIO_ESP32-S3-Touch-LCD-1.54/` | bez zmian (wzorzec) |

### Sprzęt testowy i podział etapów (ustalone 2026-11-28)

- **Płytki:**
  - Adafruit Feather RP2350 HSTX z 8 MB PSRAM (bez Wi-Fi),
  - Raspberry Pi Pico 2 W (bez PSRAM).
- **Ekran testowy:** ILI9341 320x240 SPI z dotykiem rezystancyjnym XPT2046 (SPI). yoRadio obsługuje oba układy
  (`DSP_ILI9341`, `TS_MODEL_XPT2046`), więc konfiguracja testowa ich używa.
  Docelowo nadal Pico 2 W + PSRAM i ekran zgodnie z wcześniejszymi ustaleniami (Adafruit GFX).
- **DAC:** MAX98357A (I2S: BCLK, LRC/WS, DIN; piny SD i GAIN).
- **Podział:**
  - Feather: etapy 05 (SPI/Wire/ADC + ekran/dotyk), 09 (SD) i **07a** (dekodowanie z pliku + I2S),
  - Pico 2 W: etapy 06 (Wi-Fi + czas) i **07b** (strumienie; mniejszy bufor w SRAM, `ps_malloc` przechodzi na RAM).

### PSRAM na Pico 2 W (decyzja 2026-11-30)

- Pico 2 W nie ma PSRAM; dołożenie wymaga lutowania kości na barana na kość flash (QSPI) + CS na GPIO0 (XIP_CS1). Odrzucone.
- **Decyzja użytkownika: z PSRAM czekamy na odpowiednią płytkę** (np. z PSRAM i Wi-Fi na pokładzie). Obecnie RAM wystarcza (ok. 92 KB statycznie, bufor strumienia 64 KB). pico_audio obsługuje PSRAM (test na Feather RP2350).

### Ustawienia w zewnętrznym EEPROM I2C (decyzja 2026-11-30: robimy teraz)

- Cel: zapis ustawień yoRadio (obszar EEPROM 1024 B: kody IR + `config.store`) bez zatrzymywania rdzeni (zapis do flash = ok. 60 ms przerwy na obu rdzeniach).
- Układ użytkownika: **24LC128** (16 KB, I2C 400 kHz, strony 64 B, ok. 5 ms/stronę, 10^6 zapisów), adres 0x50, I2C0 SDA GPIO4 / SCL GPIO5, WP do GND, podciąganie 4,7 kΩ.
- Realizacja: klasa EEPROM w pico_compat (to samo API), kopia w RAM, `commit()` zapisuje tylko zmienione bajty; wybór przy starcie: kość odpowiada → EEPROM I2C, brak → flash jak dotąd; pierwsze uruchomienie z kością → kopia ustawień z flash. Ulubione (presets), Wi-Fi, lista stacji zostają we flash.
- Kolejność: test `09_eeprom_i2c` (skan, zapis/odczyt, czas, dźwięk bez przerw), potem pico_compat.
- **Wersje bibliotek (decyzja użytkownika 2026-11-30):** stara wersja zamrożona jako `pico_compat_flash` (ustawienia tylko we flash) – używają jej YORADIO_PICO2W i testy 01–08 (zmieniona tylko ścieżka w `lib_deps`). Nowa wersja w `pico_compat`: `eeprom_compat.{h,cpp}` + `#define EEPROM picoEEPROM` w `pico_compat.h`. pico_audio bez zmian (jedna wersja).
- **Nowe testy** (stare zostają): `pico_tests/09_eeprom_i2c` (wykrycie, kopiowanie z flash, czas commit, pomiar wyłączenia przerwań, porównanie z flash, weryfikacja, restart) i `pico_tests/07a2_audio_file_eeprom_i2c` (kopia 07a, krok w2 = commit do I2C w trakcie odtwarzania; pliki z `../07a_audio_file/data`).
- Po zaliczeniu testów: YORADIO_PICO2W przełączyć z `pico_compat_flash` na `pico_compat` (`pio run -t clean` – wymuszony nagłówek).
- Test 09 (2026-11-30): wykrycie i kopiowanie OK, zapis bez wyłączania przerwań (0,0 ms; flash 39–40 ms), ale zapis 12,6 ms/stronę i odczyt z powtórzonym startem nie działał, potem kość przestawała odpowiadać na sprzętowe I2C. **Decyzja użytkownika: odczyt/zapis kości przez gotową bibliotekę robtillaart/I2C_EEPROM 1.9.4** (zależność w `pico_compat/library.json`); własny kod zostaje pod `PICO_EEPROM_I2C_LIB=0`. Test 09 diagnostycznie na 100 kHz. **Przyczyna problemów: odłączona masa kości** (nie program, nie rezystory). Po naprawie (2026-11-30 17:45): weryfikacja 1024 B OK, commit 1 B 9–12,5 ms, 1 KB 285 ms, przerwania wyłączone 0,0 ms (flash: 40 ms). Do zrobienia: restart/odłączenie zasilania (licznik), test 07a2 (dźwięk); później ewentualnie 400 kHz i szybsze czekanie na kość.
- Ograniczenie: magistrala I2C0 na GPIO4/5 wspólna – dotyk/RTC w yoRadio muszą używać tych samych pinów (`Wire.begin(sda, scl)` z innymi pinami przestawiłby magistralę pamięci).

### Mapa pinów – sprzęt testowy

Szczegóły i tabele połączeń: `pico_tests/05_spi_wire_display/README.md`.

| Funkcja | Feather RP2350 (GPIO) | Pico 2 W (GPIO) |
|---|---|---|
| SPI0 SCK / MOSI / MISO (ekran + dotyk) | 22 / 23 / 20 | 18 / 19 / 16 |
| ILI9341 CS / DC / RST / BL(PWM) | 24 / 25 / 6 / 9 | 17 / 20 / 21 / 22 |
| XPT2046 T_CS / T_IRQ | 10 / 11 | 15 / 14 |
| I2C SDA / SCL | 2 / 3 | 4 / 5 |
| ADC (opcjonalnie) | 26 (A0) | 26 |
| I2S MAX98357A BCLK / LRC / DIN (LRC = BCLK+1) | 28 / 29 / 27 | 6 / 7 / 8 |
| Karta SD | SPI0 wspólne, CS 5 | SPI1: SCK 10, MOSI 11, MISO 12, CS 13 |
| Nie używać | 7 (LED), 8 (PSRAM CS), 12–19 (HSTX), 21 (NeoPixel) | 23, 24, 25, 29 (CYW43) |

Numery GPIO pinów złącza Feathera (D5/D6/D9–D11/D24/D25) trzeba potwierdzić z pinoutem Adafruit.

**Ustawienia sprzętu testowego (yoRadio):**

- Dotyk XPT2046 tego panelu jest obrócony o 180° względem ILI9341 (punkt pojawiał się po przekątnej).
  W yoRadio trzeba więc włączyć opcję **„flip touch” (`config.store.fliptouch` = 1 → `ts.setRotation(3)`)**.
  **Potwierdzone testem 05** (2026-11-28, 5/5 celów).
- **Kalibracja dotyku** (test 05, komenda `t`, 2026-11-28; rogi 10 px od krawędzi, rotation 3):

  | Róg | Surowe x | Surowe y |
  |---|---|---|
  | lewy górny | 451 | 548 |
  | prawy górny | 3462 | 619 |
  | prawy dolny | 3511 | 3477 |
  | lewy dolny | 482 | 3786 |

  Po przeliczeniu na krawędzie ekranu 320x240 do `myoptions.h` projektu łączącego:
  **`TS_X_MIN 365`, `TS_X_MAX 3600`, `TS_Y_MIN 445`, `TS_Y_MAX 3785`**.
  Domyślne wartości yoRadio to 400/3800/260/3800; największa różnica dotyczy `TS_Y_MIN`, która przy domyślnej
  wartości przesuwa dotyk przy górnej krawędzi o około 13 px.
- Uwaga: w yoRadio `X_TOUCH_MIRRORING` mapuje na `_height` zamiast `_width` (`touchscreen.cpp`). Przy ekranie 320x240
  to błąd w oryginale, ale nie dotyczy nas, jeśli wystarczy fliptouch.

### Status etapów

| Etap | Status |
|---|---|
| 01 freertos_compat | **ZALICZONY 2026-11-27**: test na Adafruit Feather RP2350, build env `pico2w`; punkty 1–6 OK, stabilność ponad 2 min bez spadku heapu (`pico_tests/01_freertos_compat`). Uwaga: `attachInterrupt` z zadania na rdzeniu 1 zawiesza rdzeń 1 pod FreeRTOS w arduino-pico. W yoRadio `attachInterrupt` jest w `setup()` na rdzeniu 0, więc to nie przeszkadza. Zasada: `attachInterrupt` wołamy tylko z rdzenia 0 / `setup()`. |
| 02 esp_compat | **ZALICZONY 2026-11-28** na Adafruit Feather RP2350 + 8 MB PSRAM (env `feather_rp2350_psram`): wszystkie sprawdzenia OK, PSRAM 8 MB wykryta, bufor 639 KB w PSRAM bez błędów (zapis+odczyt 236 ms), chip ID `yoradio-6b563a` z unikalnego ID flash. `ESP.restart()` zweryfikowany: płytka restartuje się, konsola łączy się ponownie, przyczyna resetu „programowy”. Wcześniejszy brak konsoli wynikał z ponownego podłączania portu USB. Poprawka licznika restartów (kosmetyczna, licznik pokazywał zawsze 1) czeka na ponowne sprawdzenie. (`pico_tests/02_esp_compat`) |
| 03 Preferences | **ZALICZONY 2026-11-28** na Adafruit Feather RP2350 (env `feather_rp2350_psram`): wszystkie sprawdzenia OK, trwałość po restarcie potwierdzona (znacznik `start-1` odczytany, licznik 2), równoległe zapisy z 2 rdzeni spójne; trwałość po odłączeniu zasilania do potwierdzenia przez użytkownika. Zmierzone: około 115 ms na zapis (cała przestrzeń + rename w LittleFS). (`pico_tests/03_preferences`; wrapper `pico_compat/src/Preferences.*`, blokada LittleFS `fs_lock.*`) |
| 04 FS (SpiffsCompat) | **ZALICZONY 2026-11-28** na Adafruit Feather RP2350: wszystkie 9 sekcji OK, pliki z `uploadfs` czytelne, indeks playlisty jak w yoRadio, równoczesny dostęp z 2 rdzeni spójny. Pomiary: zapis 256 KB w 5116 ms (około 50 KB/s), odczyt 4923 KB/s, zajęte 76 KB z 1 MB. (`pico_tests/04_fs`; `pico_compat/src/SPIFFS.*`) |
| 05 SPI/Wire/ADC + ekran | **ZALICZONY 2026-11-28** na Feather RP2350 (wszystkie sprawdzenia OK, potwierdzenie wzrokowe użytkownika). Pomiary i ustalenia: SPI0 żądane 40 MHz = rzeczywiste 37,5 MHz (teoretycznie 30,5 fps); `fillScreen` 11,7 fps, `writePixels` (blokowo) 26,7 fps (możliwy zysk 2,3×); odczyt rejestru ILI9341 działa przy 4 MHz (RDPIXFMT 0x05); `Wire.begin(sda, scl)` master OK; ADC 12-bit OK; XPT2046 na wspólnym SPI: 5/5 celów trafionych, orientacja wykryta automatycznie = **fliptouch=1** (obrót 180°), kalibracja domyślna yoRadio wystarcza. (`pico_tests/05_spi_wire_display`; `pico_compat/src/spi_wire_compat.*`) |
| 07a Audio z pliku | **ZALICZONY 2026-11-28** na Adafruit Feather RP2350 + 8 MB PSRAM: MP3 128k, MP3 320k i AAC-LC 128k bez przerw i bez niedopełnień; zadanie audio MP3 128k 26–29%, MP3 320k 29–31%, AAC 30–33% rdzenia, z korektorem ok. 40% (kryterium < 60%); heap przy MP3 369 KB. Pauza/wznowienie, głośność, korektor, balans, mono, przewijanie: OK (odsłuch). Zapis do flash w trakcie odtwarzania przy buforach 3 × 4096 ramek (92 ms): bez trzasków (powtórzone kilka razy); `EEPROM.commit()` 57–59 ms, przerwania wyłączone 55,9–58,3 ms; Preferences 17 ms / przerwania 0,4 ms, raz 81 ms / 52,4 ms z przerwą w podawaniu 75 ms i 1 niedopełnieniem (niesłyszalne, patrz „Do dostrojenia”). Naprawione w trakcie: muteks w pauseResume() bez zwolnienia; odczyt pliku bajt po bajcie przez StreamCopy (teraz blokowo 2 KB); bufory DMA 23 ms za krótkie na zapis flash; pomiar obciążenia rdzeni. (`pico_tests/07a_audio_file`; `pico_audio/src/Audio.*`) |
| 06 Wi-Fi + czas | **ZALICZONY 2026-11-28** na Raspberry Pi Pico 2 W, arduino-pico 6.4.0 (`pico_tests/06_wifi_time`; `pico_compat/src/wifi_compat.h/.cpp`). Wyniki: połączenie ok. 6 s od `begin` (sam `begin` 0,8 s, potem DHCP); utrata sieci (`x`) → DISCONNECTED (powód 200) → reconnect → GOT_IP po 6–7 s; rozłączenie przez program (`c`) – powód 8, bez podwójnego łączenia; AP (`a`) i powrót do STA; skan; NTP 0,3–0,9 s, czas lokalny poprawny (`configTime` jak ESP32 i strefa Polski); HTTP 200 z zadań na rdzeniu 0 i 1 w 90–230 ms; kanał 6 poprawny; heap 426 KB przed Wi-Fi, ok. 411 KB po połączeniu (−15 KB). Obejścia błędów arduino-pico: (1) blokada CYW43 pod FreeRTOS w 6.1.0 (zawieszenia przy rozłączaniu, układ do odłączenia zasilania) → przejście na 6.4.0 (PR #3551); (2) `softAPdisconnect()`/`mode(STA/OFF)` w samym trybie AP nie zamykają AP – interfejs AP zostaje domyślną trasą (poprawka upstream: PR #3653, poza 6.4.0) → `stopAp()` (`disconnectAP()`) + `ensureStaDefault()` w wifi_compat; (3) `begin` w trybie AP uruchamia AP z danymi STA (zgodność ESP8266) → `reconnect()` pomijany w trybie AP i po rozłączeniu zleconym przez aplikację; (4) `channel()` czyta 4 B z 12-bajtowego `WLC_GET_CHANNEL` → kanał z „chanspec”; (5) `reasonCode()` zawsze 255 → kody ESP-IDF 8/200. Własne poprawki w trakcie: zadanie zdarzeń na rdzeniu 0, wspólna blokada wywołań `::WiFi`, ponowienie liczone od końca próby (DHCP), GOT_IP od razu po zmianie stanu. AP widoczny w telefonie (potwierdzone). Odłożone (nie blokuje, później albo w etapie 11): wyłączenie routera na ok. 30 s (prawdziwa utrata sieci; symulacja `x` przeszła). |
| 07b Radio internetowe | **w trakcie** (2026-11-28): `Audio::connecttohost()` w `pico_audio` (tylko płytki z CYW43): ICYStream z arduino-audio-tools 1.2.6, HTTP/HTTPS, przekierowania, playlisty .m3u/.pls/.asx (HLS odrzucany), dekoder z Content-Type / rozszerzenia / synchronizacji ramki, zdarzenia ICY jak ESP32-audioI2S, bufor pierścieniowy w SRAM (`AUDIO_STREAM_BUFFER`, domyślnie 64 KB, start po 25%), zadanie sieci „audionet” (rdzeń 1, priorytet 4), ponowne łączenie po 8 s bez danych, User-Agent (SomaFM bez niego odpowiada 403). Program testowy `pico_tests/07b_stream` (env `pico2w`, arduino-pico 6.4.0) skompilowany: RAM 86 580 B, Flash 632 056 B; Test na Pico 2 W (2026-11-28): HTTP (MP3 128k, AAC-LC) bez przerw, bufor 100%, tytuły ICY (także UTF-8) OK, Radio Paradise po HTTPS OK, playlisty .pls/.m3u OK; zadanie audio MP3 ok. 46–52% rdzenia; heap 112–199 KB zależnie od stacji (najmniej HTTPS + AAC). SomaFM po HTTPS z przerwami – błąd po stronie arduino-pico (TLS/TCP), odłożony do sprawdzenia („Do dostrojenia”, pkt 7). Zostało: `x` (utrata Wi-Fi), długi test bez przerw. |
| 08 Serwer WWW + WebSocket | **ZALICZONY 2026-11-29** na Raspberry Pi Pico 2 W (arduino-pico 6.4.0): ESP32Async ESPAsyncWebServer v3.12.1 + RPAsyncTCP v1.3.2 (`pico_tests/08_webserver`). Strona z LittleFS (gzip), WebSocket (3 klienty naraz, stan co 1 s, polecenia), upload do LittleFS – działają przy grającym radiu; heap stabilny (MP3 ok. 196–203 KB, AAC ok. 138–143 KB). Przełączanie stacji po poprawce w `pico_audio` (ponowna próba przy błędzie połączenia, dłuższe odstępy przy odmowie serwera 4xx) „znacznie lepiej” (test z 2 kartami). Uwagi: w czasie uploadu dźwięk charczy – jak w oryginalnym yoRadio, akceptowane; Radio Paradise przy bardzo szybkim przełączaniu może chwilowo odmawiać (limit serwera). |
| 09 EEPROM I2C (ustawienia) | **ZALICZONY 2026-11-30** (także w yoRadio: ustawienia zachowane, zmiana głośności bez trzasków) na Pico 2 W z AT24C128 (Atmel, SU27): test 09 – weryfikacja 1024 B OK, licznik po restarcie i odłączeniu zasilania zachowany, przerwania wyłączone 0,0 ms (flash 40 ms); test 07a2 – commit w trakcie odtwarzania 5–6 ms, przerwania 0,0 ms, niedopełnienia 0, bez trzasków (odsłuch). Problemy po drodze: odłączona masa kości. 07a2: dodane `audio.loop()` (zdarzenia z kolejki, inaczej brak eof i automatycznego następnego pliku). YORADIO_PICO2W przełączone na `pico_compat` (2026-11-30, czysta kompilacja obu env, RAM 91 552 B, Flash 765 196 B); `myoptions.h`: `TS_SDA 4`, `TS_SCL 5` (dotyk/RTC na tej samej magistrali I2C0 co pamięć; domyślne 8/7 to piny I2S). Test w yoRadio 2026-11-30 18:17: start z ustawieniami z pamięci I2C (głośność 18, stacja 5 zachowane), Wi-Fi i NTP OK. Restart ze strony: Wi-Fi nie połączyło się w limicie (8 s) -> tryb AP; poprawki: `ESP.restart()` najpierw `WiFi.disconnect()`, `myoptions.h` `WIFI_ATTEMPTS 30` (15 s), hangmon nie zgłasza zwykłego restartu jako zawieszenia (`watchdog_enable_caused_reboot()`). **Restart przez WWW OK (2026-11-30 18:24).** Dodany bufor logu startowego w `serial_compat` (4 KB wypisane przed podłączeniem terminala, wysyłane po podłączeniu). Pierwszy start po teście 07a2: tryb AP – uploadfs 07a2 (LittleFS 2 MB) nadpisał LittleFS yoRadio (1 MB: www, playlist, wifi.csv); ustawienia EEPROM osobno. Po testach z innym rozmiarem FS: uploadfs w YORADIO_PICO2W + Wi-Fi od nowa. Wcześniej: nowa wersja `pico_compat` z `eeprom_compat` (24LC128, I2C0 GPIO4/5, 0x50, zapas: flash); testy `pico_tests/09_eeprom_i2c` i `pico_tests/07a2_audio_file_eeprom_i2c` skompilowane (env `pico2w`, arduino-pico 6.4.0). Opis: sekcja „Ustawienia w zewnętrznym EEPROM I2C”. |
| 09 SD, 10 mDNS | **odłożone** (decyzja użytkownika 2026-11-29); potrzebne zaślepki z etapu 10 wchodzą do 11a |
| 11a Szkielet + kompilacja | **ZROBIONE 2026-11-29**: `YORADIO_PICO2W` kompiluje się i linkuje (env `pico2w`, arduino-pico 6.4.0): RAM 89 372 B (17%), Flash 750 176 B (24%). Zmiany w rdzeniu – lista „Zmiany w rdzeniu yoRadio” niżej. Czeka na 11b (uruchomienie na płytce). |
| 11b Start i ustawienia | **ZALICZONY 2026-11-30**: start, Wi-Fi/AP, strona, ustawienia zachowane po restarcie (ustawienia w AT24C128, restart ze strony OK). Historia (test 2026-11-29): yoRadio na Pico 2 W startuje, łączy się z Wi-Fi, strona działa, stacje z listy użytkownika grają (HTTP, HTTPS, przekierowania, playlisty, 48 kHz), tytuły ICY. Do wyjaśnienia: (1) zmiana głośności z WWW czasem działa po ok. 20 s – przyczyna: connecttohost blokował `loop()` do 34 s; poprawione (numery poleceń, anulowanie, limit 2 × timeoutSsl + 3 s); (2) `##SYS.DATE#: 1900` – NTP działa (log `[pico_compat] NTP: czas ustawiony po 5341 ms`), ale oryginalny yoRadio z `DSP_DUMMY` pomija synchronizację czasu i pogody (`timekeeper.cpp`: `#if defined(DUMMYDISPLAY)` → `return true`) – tak samo na ESP32; wróci z ekranem; (3) **zawieszenie całego Pico po Radio ZET (HTTP 503) → RMF FM** (2026-11-29): callbacki yoRadio (`my_audio_info` → `config.setTitle()` → `netserver.loop()`) były wywoływane z zadania sieci pico_audio, równolegle z `loop()`; ESPAsyncWebServer na RP2040 nie ma muteksów (`ASYNCWEBSERVER_USE_MUTEX`). Poprawka w pico_audio: zdarzenia z zadań audio i sieci idą do kolejki (16 × 256 B) i są wywoływane w `Audio::loop()` / w czasie czekania w connecttohost – jak w ESP32-audioI2S (callbacki w zadaniu `loop()`). Uwaga: testy 07b/08 nie wołają `audio.loop()` – przy ich przenoszeniu dodać. Czeka na test. (4) Pusta lista stacji po zawieszeniach (2026-11-29): najpewniej pusty `/data/index.dat` po restarcie w trakcie zapisu (yoRadio odbudowuje indeks tylko, gdy pliku nie ma); użytkownik wgrał ponownie obraz plików. (5) Zegar 200 MHz: env `pico2w_200mhz` (`board_build.f_cpu = 200000000L`, w specyfikacji RP2350) – użytkownik: „na 200 MHz jest lepiej”; do decyzji, czy zostaje domyślny. (6) Diagnostyka „głośność zmienia się sama”: log każdej zmiany głośności/barwy/balansu w pico_audio. Log 2026-11-29: zmiany po 1 krok (12→17→11→17) z zadania loop() z poleceniem yoRadio `##CLI.VOL#` – do potwierdzenia, czy to suwak/przyciski strony. (7) Zawieszenie przy szybkim przełączaniu stacji (2026-11-29, 200 MHz): log urywa się w połowie linii. Dodane: `pico_compat/src/hang_monitor.cpp` (`-DPICO_HANG_MONITOR=1`: watchdog 8 s, raport zadań, gdy loop() stoi 5 s, stan zapisany w rejestrach scratch na wypadek restartu) i ograniczenie pętli odczytu w `pump()` (najwyżej 16 odczytów, wyjście, gdy available() > 0, a nic nie przeczytano) – zadanie sieci (priorytet 17) nie może zagłodzić loop() (16) na rdzeniu 0. Test 2026-11-29 19:20 (200 MHz, szybkie przełączanie): bez zawieszenia, bez raportu hangmon – do potwierdzenia dłuższym testem. Trójka (`mp3.polskieradio.pl:8904`) odpowiadała HTTP 401 (serwer) – sprawdzić na ESP32. Kosmetyka: „[connecting]” w tytule chwilę po „stream ready” (zdarzenia z kolejki docierają później). Drugi test 19:21: zawieszenie po przekroczeniu limitu connecttohost (Czwórka, po nagłówkach); dźwięk i log ucichły, bez restartu → najpewniej rdzeń 0 stoi z wyłączonymi przerwaniami (USB też na nim), rdzeń 1 (hangmon) karmił watchdog. hangmon zmieniony: raport w RAM przetrwającym restart (`__uninitialized_ram`), restart po 20 s bezruchu loop(), raport wypisywany po starcie (z fazą zadania audio i flagą zapisu flash `__otherCoreIdled`). Test 19:31: **Radio ZET powtarzalnie** – trzeci wybór = zawieszenie, bez restartu (mimo watchdoga). Znaleziona przyczyna-kandydat w arduino-audio-tools: `URLStream::end()` zamyka klienta tylko, gdy żądanie się udało (`active`); po HTTPS 503 połączenie TLS zostaje otwarte, a następne żądanie do tego hosta idzie przez nie („process is already connected”). Poprawka w pico_audio `beginHttp()`: `icy.httpRequest().stop()` przed każdym żądaniem i po błędzie. Do zgłoszenia w arduino-audio-tools. hangmon: watchdog bez pauzy w stanie debug (`watchdog_enable(8000, false)`), własny `isr_hardfault` – zapis PC/LR/CFSR w RAM przetrwającym restart, restart, wypis po starcie. **Kluczowa obserwacja 19:33:** po „zawieszeniu” (ZET, bez restartu) zamknięcie i ponowne otwarcie terminala VS Code ożywiło radio → Pico stało na zapisie do konsoli USB: `SerialUSB::write` (arduino-pico) czeka na komputer bez limitu, trzymając muteks USB (kręci się, gdy `tud_cdc_write()` zapisuje 0 B mimo wolnego miejsca); na ESP32 Serial = UART, nigdy nie blokuje. Poprawka: `pico_compat/src/serial_compat.{h,cpp}` – `picoSerial`, zapis przez TinyUSB z limitem 20 ms, bez terminala (DTR) nic nie czeka, pominięte bajty zgłaszane później; `pico_compat.h`: `#define Serial picoSerial` (kod yoRadio), log_x z esp_compat.h, pico_audio, pico_compat i log arduino-audio-tools (`AudioLogger::begin(picoSerial)`) też przez picoSerial. Biblioteki (ESPAsyncWebServer, libhelix) dalej używają Serial (rzadkie logi błędów). Uwaga: zmiana `pico_compat.h` (wymuszony nagłówek) nie powoduje przebudowy źródeł yoRadio – po jej zmianie `pio run -t clean`. Do zgłoszenia w arduino-pico. |
| 11c Radio ze strony | **ZALICZONY 2026-11-30** (test użytkownika): wybór stacji z listy, stop/pauza, następna stacja, głośność, barwa dźwięku, kilka kart przeglądarki naraz, po włączeniu gra ostatnia stacja; tytuły ICY i bitrate na stronie; zmiana głośności (zapis do AT24C128) bez trzasków. Poprawki po drodze (11b/11c): zdarzenia audio w loop(), zamykanie połączenia po błędzie HTTP, konsola bez blokowania, hangmon. |
| 11d Funkcje bez ekranu | **w trakcie** (2026-11-30): telnet OK, czas NTP OK, ustawienia sieci Wi-Fi „chyba OK” (test użytkownika; przełączanie na drugą sieć przy braku pierwszej – do sprawdzenia przy okazji). Zostało: edycja/import listy stacji (`TEST_11d.md`). |
| 11e | do zrobienia (test długotrwały, przegląd) |
| 12 Ekran | **12a skompilowane** (2026-11-30): ILI9341 320x240 bez dotyku (decyzja użytkownika); `myoptions.h`: `DSP_ILI9341`, SPI0 SCK 18 / MOSI 19 / MISO 16, CS 17, DC 20, RST 21, podświetlenie PWM 22; piny SPI przed `SPI.begin()` w nowym pliku `src/pico/pico_board.cpp` (`yoradio_on_setup`); `lib_deps` Adafruit ILI9341 ^1.6.2; `copy_glcdfont.py` (czcionka z polskimi znakami jak w ESP32); `pico_compat.h`: `#include <algorithm>` (pages.cpp, std::find_if). RAM 97 916 B, Flash 822 364 B. Data/godzina w yoRadio wraca razem z ekranem (koniec DSP_DUMMY). **Test 2026-11-30:** podświetlenie świeci, brak obrazu; ten sam ekran i piny w teście LCD (05) działają idealnie → błąd w konfiguracji/uruchomieniu ekranu w yoRadio (nie połączenia). Sprawdzone bez wyniku: piny SPI przed startem, brak kolizji pinów (dotyk, I2C, PWR_AMP, wtyczki). Następny krok: pełny log startu (czy `display.init … done`, czy radio gra). **Projekt odłożony przez użytkownika 2026-11-30.** **2026-12-01: strona ustawień pusta** – w przeglądarce „WebSocket … Could not decode a text frame as UTF-8” i chwilowy brak odpowiedzi strony: `netserver.loop()` wołany z zadania ekranu (DspTask, rdzeń 1) i z loop() (rdzeń 0) naraz, ESPAsyncWebServer bez muteksów na RP2040 → przeplatane ramki. Poprawka: `#define NETSERVER_LOOP1` w `myoptions.h` (opcja yoRadio, rdzeń bez zmian). To nie wystarczyło (dalej błędne ramki i przerwy strumienia „brak danych”): wyścig wewnątrz biblioteki – `textAll/text` z loop() i `onAck -> _runQueue` w zadaniu lwIP na tej samej kolejce ramek (podgląd surowych ramek: powtórzony nagłówek). Poprawka 2: `PicoAsyncWebSocket` w `src/AsyncWebServer/ESPAsyncWebServer.h` (text/textAll/cleanupClients/closeAll/count przez `lwip_callback`) + typ obiektu `websocket` w `core/netserver.cpp/.h` (zmiana w rdzeniu, oznaczona PICO). `ASYNCWEBSERVER_USE_MUTEX=1` niemożliwe (brak gthreads -> brak std::recursive_mutex). Czeka na test. Suwak jasności zmienia głośność i gasi ekran – podejrzenie: zasilanie 3,3 V (podświetlenie), użytkownik przełożył DAC na 5 V. **2026-12-01: niestabilność z ekranem (zawieszanie ekranu, brak startu, strona nie reaguje) tylko przy zasilonym LCD → zasilanie z 3V3 OUT Pico za słabe (Pico+Wi-Fi + podświetlenie); zalecenie: VCC ekranu z VBUS 5 V (moduł ze stabilizatorem, J1 rozwarta) albo osobny LDO 3,3 V, kondensatory, zasilacz ≥ 1 A; MAX98357A na 5 V (zrobione).** **2026-12-01 (seria testów użytkownika): ekran działa, ale każda zmiana jasności < 100 % ze strony gasi obraz (białe tło) i psuje dźwięk; po restarcie obraz wraca dopiero przy jasności 100 %** → PWM podświetlenia (1 kHz) pulsuje prądem na 3V3 Pico. Programowo: `analogWriteFreq(25000)` w `src/pico/pico_board.cpp` (`BRIGHTNESS_PWM_HZ`); sprzętowo zalecane: tranzystor na LED, zasilanie ekranu z 5 V, kondensatory. Diagnostyka poleceń ekranu (`[ekran] polecenie 0x..`) w `src/pico/pico_ili9341.h`. Test 17:54: także 25 kHz i nowe przewody – przy 99 % obraz znika, przy 100 % jest. Tymczasowo `BRIGHTNESS_ONOFF` w `myoptions.h`: podświetlenie tylko włącz/wyłącz (`-Wl,--wrap=analogWrite`, `__wrap_analogWrite` w `src/pico/pico_board.cpp`, rdzeń bez zmian). Do zrobienia sprzętowo: tranzystor na LED, zasilanie ekranu 5 V, kondensator; potem usunąć `BRIGHTNESS_ONOFF`. **Dalsze testy 18:00–18:28:** RESET na 3V3 (`TFT_RST -1`) – bez zmian; bez zapisu jasności (`PICO_BRIGHTNESS_NO_SAVE`) – bez zmian; `dim 80` w telnecie (tylko `analogWrite(22)`) – obraz gaśnie; bez niczego na GP22: obraz zostaje, ale **dźwięk cichnie – zadanie sieci zawieszone w `cyw43_wifi_get_pm` (hangmon)** → PWM na GP22 zakłóca układ Wi-Fi CYW43 (GP22 obok GP23 WL_ON i linii CYW43 na płytce). Zmiana: podświetlenie na **GP0** (`BRIGHTNESS_PIN 0`), łagodne zbocza i 2 mA na pinie podświetlenia (`gpio_set_slew_rate`, `gpio_set_drive_strength` w `pico_board.cpp`). Mapa pinów: GP22 nie używać do PWM. 18:34: na GP0 to samo – obraz gaśnie, podświetlenie świeci, brak poleceń do ekranu w logu → przyczyna sprzętowa (przełączany prąd podświetlenia przy zasilaniu ekranu z 3V3 Pico), nie pin ani program. Przy okazji poprawione: wywołania sterownika CYW43 (`cyw43_wifi_get_pm` w pico_audio, `cyw43_ioctl` w `WiFi.channel()`) tylko przez `lwip_callback`. Stan: `BRIGHTNESS_ONOFF` włączone (podświetlenie bez PWM), zapis jasności przywrócony, `TFT_RST -1`, podświetlenie na GP0. **2026-12-05: przyczyna znaleziona – moduł ILI9341 bez tranzystora na pinie LED** (oryginalny test 05: LED na GP22 = czarny ekran, LED na 3V3 = OK; GPIO nie daje 40–80 mA podświetlenia, PWM bezpośrednio z GPIO zakłócał zasilanie). Stan „standardowy”: LED modułu na 3V3, RESET na GP21 (`TFT_RST 21`), `BRIGHTNESS_PIN 255` (bez sterowania jasnością). Do zrobienia: tranzystor (PNP w „plusie” LED albo moduł z tranzystorem), potem `BRIGHTNESS_PIN 0`. Aktualizacja 2026-12-05 16:59 (użytkownik): `pico_tests/05_spi_wire_display` z podświetleniem na GP0 (`TFT_BL=0`) działa prawidłowo, obraz poprawny – wniosek o braku tranzystora do weryfikacji. Dalsza praca na `05b_spi_wire_display_pwm` według poleceń użytkownika. Testy: `pico_tests/05_spi_wire_display` przywrócony do oryginału; kopia z testem PWM z obrazem: `pico_tests/05b_spi_wire_display_pwm` (GP0). **2026-12-01: użytkownik – ekran LCD w yoRadio działa OK** (przyczyna poprzedniego braku obrazu nieustalona; prawdopodobnie połączenie/zasilanie modułu). |

**Płytka testowa dla etapów 01–02:** Adafruit Feather RP2350 HSTX z 8 MB PSRAM, bez Wi-Fi
(środowisko `feather_rp2350_psram`, PSRAM CS = GPIO8).

- Płytka docelowa pozostaje bez zmian: Pico 2 W z PSRAM.
- Na płytce bez Wi-Fi `ESP.getEfuseMac()` zwraca ID z unikalnego ID flash.

**Wnioski z testów etapu 01:**

- `portENTER_CRITICAL_ISR(&mux)` nie może wołać FreeRTOS: przerwania GPIO arduino-pico (priorytet 0x80) są
  powyżej `configMAX_SYSCALL_INTERRUPT_PRIORITY`. W `pico_compat` jest to zrealizowane przez wyłączenie przerwań
  i sprzętowy spinlock.
- `attachInterrupt()` wołane z zadania na rdzeniu 1 zatrzymywało rdzeń 1 przy pierwszym przerwaniu.
  **Zasada:** przerwania GPIO rejestrujemy z `setup()`/`loop()` (rdzeń 0), tak jak robi to yoRadio.
- Zadanie o niskim priorytecie na rdzeniu 0 jest zagłodzone przez `loop()`. Potwierdza to mapowanie rdzeni ESP0→Pico1.

**Wnioski z testu etapu 03:**

- Jeden zapis Preferences trwa około 115 ms: przepisanie pliku przestrzeni + rename, z kasowaniem flash.
  Podczas operacji na flash arduino-pico wstrzymuje drugi rdzeń.
- W yoRadio Preferences zapisuje tylko przy akcjach użytkownika (presety), więc to akceptowalne.
- Wpływ zapisów do flash (Preferences i EEPROM `commit()`) na ciągłość audio trzeba zmierzyć w etapie 07.

**Struktura katalogów:** przyjęto osobne projekty (`pico_compat/` + `pico_tests/NN_nazwa/`) przy starcie
etapów 01–02. Użytkownik może to jeszcze zmienić.

### Etapy

**01 freertos_compat**

- **Zakres:**
  - zadania `PinnedToCore` z mapowaniem rdzeni (`YO_CORE_MAP`),
  - przeliczanie stosu (bajty → słowa),
  - kolejki, mutexy, timer, `portMUX`.
- **Test:** zadania na obu rdzeniach, raport `get_core_num()`, high-water mark stosu.
- **Kryterium:** zadania działają na przypisanych rdzeniach, bez przepełnień stosu, kolejki i mutexy poprawne.

**02 esp_compat**

- **Zakres:** `ESP.*` (restart, heap, PSRAM, `getEfuseMac`), `ps_malloc`, `esp_random`, `log_*`.
- **Test:** wydruk wartości, alokacja w PSRAM.
- **Kryterium:** wartości sensowne, alokacja w PSRAM działa.

**03 Preferences** (na LittleFS)

- **Test:** zapis i odczyt typów, `isKey`/`remove`, trwałość po restarcie.
- **Kryterium:** dane zgodne po restarcie, zapis atomowy.

**04 FS (SpiffsCompat)**

- **Test:** `begin`/`format`, `totalBytes`/`usedBytes`, `FILE_*`, katalogi, `uploadfs` z `data/`.
- **Kryterium:** wszystkie operacje jak na ESP32, obraz `data/` czytelny.

**05 SPI/Wire/ADC compat + ekran**

- **Test:**
  - ST7789 przez Adafruit GFX z nakładką SPI,
  - skan I2C przez `Wire.begin(sda, scl)`,
  - `analogRead` 12-bit,
  - podświetlenie PWM.
- **Kryterium:** obraz poprawny, urządzenia I2C wykryte.

**06 Wi-Fi + czas**

- **Test:**
  - STA, AP, scan,
  - emulowane `onEvent` (GOT_IP/DISCONNECTED, reconnect),
  - `configTime`/`getLocalTime`,
  - `noLowPowerMode`, kod kraju PL.
- **Kryterium:** zdarzenia przy zerwaniu i powrocie sieci, poprawny czas lokalny.

**07 Audio (prototyp pomiarowy)**

- **Zakres:** wrapper `Audio` na arduino-audio-tools 1.2.6.
- **Test:**
  - MP3/AAC/HE-AAC po HTTP i HTTPS,
  - ICY StreamTitle, playlisty m3u/pls,
  - głośność/EQ/balans/VU,
  - pomiar obciążenia rdzeni (`vTaskGetRunTimeStats`), heap,
  - przerwy w dźwięku przez 1 h.
- **Kryterium:** poniżej około 60% rdzenia audio, bez przerw.
- **To bramka wykonalności projektu.**

**08 AsyncTCP + ESPAsyncWebServer + WebSocket**

- **Test:** `serveStatic` z `.gz`, upload, WebSocket `textAll`, 3 klienty, równolegle ze strumieniem z etapu 07.
- **Kryterium:** strona i WebSocket działają, dźwięk bez przerw.

**09 SD (SDManager na SDFS)**

- **Decyzja 2026-12-05:** karta przez zwykłe SPI (nie SDIO/PIO); moduł microSD 3,3 V z rezystorami, bez pinu wykrywania karty – obecność karty jak w wersji ESP32 (`SDManager::cardPresent()`: odczyt surowego sektora `readRAW`, `sectorSize`), nakładka w pico_compat musi to zapewnić.
- **Wynik 13_sd (2026-12-05):** karta SDHC 30,9 GB FAT32 – montowanie 20 MHz w 5 ms, lista /music (15 pozycji) 76 ms, odczyt 1722 KB/s, MP3 320 kbit/s bez niedopełnień, wyjęcie/włożenie karty wykrywane (po poprawce: `SD.end()` przy wyjęciu i przed ponownym `SD.begin()`). Starsza karta 2 GB SD2: montowanie 236 ms. Na karcie pliki FLAC – `pico_audio` obsługuje tylko MP3/AAC (do decyzji). Do sprawdzenia: zapis (`w`), foldery.
- **Test `pico_tests/13_sd` (2026-12-05, skompilowany, czeka na uruchomienie):** SPI1 GP10–13, montowanie 20/10/4 MHz, lista folderu, szybkość odczytu, odtwarzanie przez `pico_audio` (`connecttoFS(SDFS, …)`), obecność karty przez odczyt sektora 0 (dostęp do SdFat pod SDFS przez klasy pomocnicze – `getImpl()`/`getFs()` są protected), test zapisu. Uwaga na 09b/09c: SdFat nie jest bezpieczny dla dwóch zadań – blokada w nakładce SD.
- **FLAC: odłożony** (decyzja użytkownika 2026-12-05: najpierw karta SD) – `pico_audio` gra tylko MP3/AAC; dekoder FLAC z arduino-audio-tools później (sprawdzić CPU i RAM bez PSRAM).
- **Nakładka SD (2026-12-05, `pico_compat/src/sd_compat.*`, tylko z `-DPICO_COMPAT_SD=1`):** `VFSImpl` = SdFat (`sdfs::SDFSImpl`) z jednym rekurencyjnym muteksem na wszystkie operacje (pliki i foldery opakowane: `LockedFileImpl`, `LockedDirImpl`), `fs::SDFS` z API arduino-esp32 (`begin(cs, spi, freq)` – z `PICO_SD_SPI1` zawsze SPI1 na `PICO_SD_SCK/MOSI/MISO`; `begin()` najpierw `end()`; `cardType`, `cardSize`, `sectorSize`, `numSectors`, `readRAW`, `open(path, mode, create)` z tworzeniem folderów), `picoGetNextFileName()` zamiast `File::getNextFileName()` (w yoRadio sdmanager.cpp: 1 linia PICO), puste nagłówki `sd_diskio.h`, `vfs_api.h`, `diskio_impl.h`. `<SD.h>` arduino-pico dołączany przed `fs::SDFS` (inaczej niejednoznaczność z globalnym `SDFS` – `using namespace fs` w SDFS.h). Test: `pico_tests/13b_sd_compat` (kopia logiki sdmanager, sprawdzanie obecności co 2 s także w czasie odtwarzania – test blokady). YORADIO_PICO2W nie zmieniony (bez flagi nakładka pusta, sprawdzone: brak SdFat w firmware).
- **Wynik 13b (2026-12-05):** start 84 ms; odtwarzanie MP3 320k przez nakładkę kilka minut z równoległym sprawdzaniem obecności co 2 s – bez niedopełnień (blokada działa); zapis z tworzeniem folderów OK; wyjęcie karty w czasie odtwarzania – „karta wyjęta – stop()”, bez zawieszenia. Poprawka po drodze: `mounted()` przez typ FAT zamiast `info()` (liczenie wolnego miejsca czytało całą FAT – kilkanaście s na karcie 32 GB). Ponowne włożenie karty i odtwarzanie po nim OK, przechodzenie po folderach OK – **13b ZALICZONY**. Następny krok (na polecenie użytkownika): tryb SD w YORADIO_PICO2W (`USE_SD`, `PICO_COMPAT_SD`, piny SPI1, 1 linia w sdmanager.cpp).
- **Test `pico_tests/13c_sd_diag` (2026-12-27, polecenie użytkownika):** stara karta 2 GB nie montuje się na Pico przy 20/10/4 MHz (test 13), a na ESP32 działa. Test tylko czyta: SdFat jak w radiu z czasem i kodem błędu, to samo po CMD16 (blok 512 B; biblioteka SD ESP32 wysyła CMD16, SdFat nie), własny odczyt bez SdFat (`src/sd_diag.h`: odpowiedzi CMD0/CMD8/ACMD41/CMD58, CSD, CID, rozmiar bloku z sumy CRC16, tabela partycji, boot sector FAT) i wniosek w jednej linii. Część własna sprawdzona na PC z udawaną kartą, kompilacja OK; Pico: czeka na uruchomienie. Radio i test 13 bez zmian. **Wynik (2026-12-27):** własny odczyt CMD17 OK przy 20/10/4 MHz, blok 512 B, FAT32; SdFat pada na `SD_CARD_ERROR_CMD12` (dane 0x1F), bo nawet jeden sektor czyta przez CMD18 + CMD12. Ta sama karta 2026-12-05 montowała się w teście 13 (236 ms) – powód różnicy nieznany. Druga wersja testu (zgoda użytkownika): `-DENABLE_DEDICATED_SPI=0` (jeden sektor = CMD17) i odczyt pliku porcjami 512/4096/32768 B; Pico: czeka na uruchomienie.
- **Enkoder KY-040 (2026-12-06, etap 14):** CLK GP26, DT GP27, SW GP28, zasilanie 3V3. Test `pico_tests/14_encoder` (oryginalny yoEncoder + OneButton, przerwania CHANGE): 4 przejścia na ząbek (`ENC_HALFQUARD false`), kierunek i przycisk OK, ale bardzo duże drgania styków (500–5600 przerwań na ruch przy 30–50 przejściach, zgubione przejścia) – przez przyspieszenie yoEncoder skoki po kilkadziesiąt kroków; kondensatorów brak. Test `pico_tests/14b_encoder_filtr`: `picoEncoder` – odczyt pinów z timera sprzętowego (`add_repeating_timer_us`, rdzeń 0), ząbek liczony w spoczynku A=1 B=1 (≥ 2 przejścia w jedną stronę), niedozwolone przejścia pomijane, przyspieszenie od ząbków (ten sam współczynnik `encacc`), `encoderChanged()` z licznika bez zawijania (oryginał dawał ±2 na granicy 0/254). Wynik: przy 1 ms fałszywe kroki, **przy 2 ms poprawnie – ZALICZONY**. W YORADIO_PICO2W: `src/yoEncoder/yoEncoder_pico.*` (klasa `yoEncoder` = picoEncoder, 2 ms), `yoEncoder.h`/`.cpp` z warunkiem `ARDUINO_ARCH_RP2040` (oznaczone PICO), `core/controls.cpp` bez zmian; `myoptions.h`: `ENC_BTNL 26`, `ENC_BTNR 27`, `ENC_BTNB 28`. Kompilacja `pico2w_200mhz` OK (RAM 100 552 B, Flash 865 872 B). Czeka na test w yoRadio.
- **Podczerwień (2026-12-06/07, etap 15):** biblioteka `pico_irremote` (osobny katalog, jak `pico_audio`): kopia IRremoteESP8266 2.9.0 z yoRadio (identyczna z ESP32), LGPL-2.1; zmiany tylko w `src/IRrecv.cpp` (gałąź `ARDUINO_ARCH_RP2040`, oznaczone PICO): alarm sprzętowy Pico (`hardware_alarm_*`) zamiast timera ESP32 kończy odbiór po `timeout` ms ciszy (przestawiany na każde zbocze w `gpio_intr()`), bloki tylko dla ESP wyłączone, `ESP.restart()` → `rp2040.reboot()`. API i wartości kodów bez zmian (kody z yoRadio ESP32 pasują). Odbiornik VS1838 (moduł z diodą): OUT → GP9 (nóżka 12), GND → 13, VCC → 3V3. Test `pico_tests/15_ir` (ustawienia jak controls.cpp: bufor 128, timeout 80 ms, tolerancja 35 %, przerwanie i alarm na rdzeniu 0): pierwsze uruchomienie – pin stale 0 (zły przewód OUT), po poprawce **ZALICZONY 2026-12-07** (użytkownik: „jest ok”). Włączenie w YORADIO_PICO2W (2026-12-07, polecenie użytkownika): `platformio.ini` – `pico_irremote` w `lib_deps` (pliki .cpp `src/IRremoteESP8266` dalej wyłączone w `build_src_filter`, yoRadio bierze z tego katalogu tylko nagłówki – identyczne), `myoptions.h` – `IR_PIN 9`; `pico_compat/src/esp_compat.h` – zaślepka `esp_sleep_get_ext1_wakeup_status()` (0; `controls.cpp` `irWakeup()`). Rdzeń bez zmian. Kompilacja `pico2w_200mhz` (czysta) OK: RAM 101 252 B, Flash 908 672 B (+43 KB). Czeka na test w radiu (nauka kodów na stronie www, klawisze, wpływ na audio/Wi-Fi).
- **Tryb SD w YORADIO_PICO2W (2026-12-05, polecenie użytkownika):** `platformio.ini` `-DPICO_COMPAT_SD=1 -DPICO_SD_SPI1` + piny SPI1, `myoptions.h` `SDC_CS 13` (włącza `USE_SD`), `sdmanager.cpp` 1 linia PICO. Czysta kompilacja OK: RAM 99 544 B, Flash 863 072 B. Instrukcja: `YORADIO_PICO2W/TEST_13_sd.md`. Czeka na test.
- **Piny SD i EEPROM w `myoptions.h` (2026-12-27, polecenie użytkownika):** `PICO_SD_SCK/MOSI/MISO` (wcześniej `-D` w `platformio.ini`) i `PICO_EEPROM_I2C_SDA/SCL` (wcześniej tylko wartości domyślne w bibliotece). `pico_compat` nie widzi `myoptions.h`, dlatego pyta o piny funkcje `pico_compat::sdPins()` i `eepromPins()` (`pico_compat/src/pin_config.h`): w bibliotece wersje „weak” z wartościami domyślnymi lub z `-D` (programy testowe bez zmian), w yoRadio własne w `src/pico/pico_board.cpp`. `PICO_COMPAT_SD` i `PICO_SD_SPI1` zostają w `platformio.ini`. Kompilacja `pico2w_250mhz` i testów 07a2, 09, 13, 13b OK; Pico: do sprawdzenia.
- **Dotyk XPT2046 w yoRadio (2026-12-27, polecenie użytkownika):** włączany jak w oryginale, `TS_MODEL TS_MODEL_XPT2046` w `myoptions.h` (strona WWW ma tylko „Flip touch” i „Debug touch”). Wspólne SPI0 z ekranem, T_CS GP15, T_IRQ GP14. Nowy `src/pico/pico_touch.h` (`PicoXPT2046`): odczyt pod blokadą `PicoILI9341`, brana bez czekania (`tryLock()`; czekanie podniosłoby `DspTask` do priorytetu `loop()`, ponad zadanie audio); T_IRQ tylko odczytywany, bez przerwania. Zmiana rdzenia: `core/touchscreen.cpp` (gałąź PICO). `pico_board.cpp` ustawia T_CS wysoko przed startem ekranu. Kalibracja z testu 05 zmierzona przy obrocie dotyku 3; `getPoint()` przelicza ją dla obrotu 1 (sprawdzone na PC na zmierzonych rogach: błąd do 12 px). **Sprostowanie do „Ustawień sprzętu testowego”:** test 05 miał ekran w obrocie 1, a yoRadio przy wyłączonym „Flip screen” używa 3, więc „Flip touch” ma być takie samo jak „Flip screen” (domyślnie oba wyłączone). Kompilacja `pico2w_250mhz`: z dotykiem RAM 183 912 B, Flash 915 280 B; bez dotyku RAM 183 860 B, Flash 913 540 B. Pico: do sprawdzenia.
- **Zachować zachowanie wersji ESP32 (użytkownik 2026-12-05, sprawdzone w kodzie):** indeksowany tylko bieżący folder (`SDManager::indexSDPlaylist` → `listSD(config.sdDir)`), start z `/music` (`SD_SCAN_DIR`), jeśli istnieje, inaczej `/` (`Config::sdRootDir`); listy i indeksy folderu (`/data/playlistsd*.csv`, `indexsd*.dat`) zapisywane na karcie SD, nie we flash. Do pamięci ustawień trafia tylko numer ostatniego pliku (`store.lastSdStation`) – teraz w AT24C128.

- **Test:** montowanie przez SPI, listowanie katalogów (emulacja `getNextFileName`), odtwarzanie MP3 z SD przez wrapper `Audio`.
- **Kryterium:** przeglądanie folderów i odtwarzanie bez przerw.

**10 mDNS + zaślepki** (sleep, `Update`/OTA, IR)

- **Test:** `yoradio.local`, zaślepki zwracają oczekiwane wartości.
- **Kryterium:** nazwa rozwiązywana w sieci, zaślepki bez skutków ubocznych.

**Zmiany w rdzeniu yoRadio (`YORADIO_PICO2W/src/core`)** – każda oznaczona w kodzie komentarzem `PICO:`:

| Plik | Zmiana | Powód |
|---|---|---|
| `options.h`, `optionschecker.h` | gałąź `ARDUINO_ARCH_RP2040` (dioda, sprawdzenie płytki) | ustalenie z 2026-11-27 (wariant b, `analiza_freertos_esp.md`) |
| `display.h` | `setBrightnessPercent()` w klasie dla wersji bez ekranu (`DSP_DUMMY`) | błąd yoRadio: `config.cpp` woła tę metodę bez warunku |
| `player.cpp` | kod karty SD w `#ifdef USE_SD` (5 miejsc) | ta wersja yoRadio kompilowała się tylko z kartą SD; SD odłożone |
| `netserver.cpp` | `const AsyncWebParameter*` (1 wiersz) | ESPAsyncWebServer 3.x (ESP32Async) zwraca wskaźnik do `const` |
| `telnet.cpp` | `WiFiClient::clear()` tylko na ESP32 | brak w arduino-pico (zostaje `flush()`) |
| `displays/displayILI9341.h`, `displays/displayILI9341.cpp` | `yoDisplay` = `PicoILI9341` (`src/pico/pico_ili9341.h`: rekurencyjny muteks FreeRTOS w startWrite/endWrite, sendCommand, setRotation, invertDisplay); konstruktor `yoDisplay(...)` (2026-12-01) | arduino-pico `SPI.beginTransaction()` nie ma blokady (ESP32 ma); yoRadio wysyła polecenia do ekranu także spoza zadania ekranu (wake/sleep, podświetlenie, flip/invert z WWW) – transmisje się przeplatały: miganie, zawieszony ekran (test 05 z jednym zadaniem działał). Nieudana próba: podklasa SPI z blokadą – Adafruit_SPITFT na RP2040 wybiera sprzęt porównaniem z `&SPI`, inny obiekt = SPI1 i zawieszenie przy starcie |
| `displays/displayILI9341.cpp` | `begin(TFT_SPI_FREQ)`, gdy zdefiniowane w `myoptions.h` (2026-12-01) | wolniejsze SPI ekranu (12 MHz) przy problemach z zasilaniem; podświetlenie maks. 50 % bez zmian w rdzeniu (`analogWriteRange` w `src/pico/pico_board.cpp`, `BRIGHTNESS_MAX_PERCENT`) |
| `sdmanager.cpp` | `picoGetNextFileName(root, &isDir)` zamiast `root.getNextFileName(&isDir)` na RP2040 (2026-12-05) | w File arduino-pico nie ma `getNextFileName()` (arduino-esp32 3.x); zamiennik w `pico_compat/src/sd_compat.*` |
| `netserver.cpp`, `netserver.h` | typ obiektu `websocket`: `PicoAsyncWebSocket` (2 wiersze, 2026-12-01) | wyścig w ESPAsyncWebServer na RP2040 (brak muteksów) – operacje WebSocket w zadaniu lwIP; klasa w `src/AsyncWebServer/ESPAsyncWebServer.h` |
| `netserver.h` | link w stopce strony `/webboard` → `https://github.com/TomaszOp/RpiPicoYoradio` (1 wiersz, 2026-12-23) | prośba użytkownika; tak samo w `data/www/*.html.gz` (player, options, updform, search, irrecord, dlna) |
| `displays/conf/displayILI9341conf.h` | przewijanie nazwy stacji, tytułu i pogody co 60 ms z krokiem 2× większym (było 30 ms; 4 wiersze, 2026-12-23) | podobna prędkość, mniej rysowania: ekran zajmował 34–38 % rdzenia 1 (log `[usage]`, Radio Tuba) |
| `displays/widgets/widgets.cpp`, `displays/conf/displayILI9341conf.h` | `scrolltime` 0 = napis bez przewijania, za długi jest ucięty (1 wiersz w `ScrollWidget::loop()`); włącza to `#define TITLE2_NO_SCROLL 1` w `myoptions.h` dla drugiej linii – tytułu utworu (2026-12-23) | prośba użytkownika: długi tytuł obciążał rdzeń 1 (ekran do 25 %) |
| `myoptions.h` (poza `src/core`) | `#define PL_QUEUE_TICKS 1` – opcja yoRadio z `player.cpp`, domyślnie 0 (2026-12-23) | `loop()` podczas grania odpoczywa 1 ms w każdym obiegu. Pomiar `[usage]`, Radio Tuba MP3 128k po http, 200 MHz: audio 61 % → 48–49 %, rdzeń 0 razem z `loop()` 100 % → 58 %, RAM bez zmian |

Poza rdzeniem: `src/audioI2S/Audio.h` → `pico_audio`, `src/AsyncWebServer/ESPAsyncWebServer.h` → ESP32Async
ESPAsyncWebServer + RPAsyncTCP, pominięte katalogi (`network/` DLNA, `boards/`, `IRremoteESP8266/`,
`async-mqtt-client/`), `src/yoEncoder/` – na RP2040 klasa `yoEncoder` z `yoEncoder_pico.*` (próbkowanie timerem, odporna
na drgania KY-040; 2026-12-06), `myoptions.h` dla Pico (bez ekranu, I2S 6/7/8), zaślepki w `pico_compat` (`Update.h`,
`ESPmDNS.h`, `esp_sleep_*`, `psramInit`) i `Audio::connecttospeech()` (Google TTS – nieobsługiwane).

**Poprawka w `pico_audio/src/Audio.cpp` – częstotliwość I2S po zmianie stacji** (2026-12-23): `checkInfo()` porównywało
format z `AudioInfo()`, czyli domyślnie 44100 Hz / stereo / 16 bitów, więc dla stacji 44,1 kHz stereo nie widziało zmiany
i po stacji 48 kHz (np. Radio Yanosik) I2S zostawało na 48 kHz: dźwięk ok. 9 % za szybki, bufor strumienia malał (log
`[usage]`, Radio Tuba: 97 → 65 % w 15 s przy sieci 127–129 kb/s). Teraz pierwsza zdekodowana ramka każdej stacji i pliku
zawsze ustawia potok i I2S (`infoApplied`). Skompilowane; test na Pico: do zrobienia (Yanosik, potem Tuba).

**Środowisko `pico2w_250mhz`** (2026-12-23, próba na prośbę użytkownika): jak `pico2w_200mhz`, ale zegar 250 MHz, żeby
dać zapas dla HE-AAC (Radio Yanosik: audio do 98 % rdzenia 1 przy 200 MHz). Od 250 MHz arduino-pico zwalnia magistralę
układu Wi-Fi (dzielnik 4 zamiast 2); napięcia rdzenia na RP2350 nie podnosi. Test użytkownika na Pico (2026-12-23), Radio Yanosik (AAC 48 kHz), log `[usage]`:
audio 74–78 % (przy 200 MHz 94–98 %), rdzeń 1 razem 86–92 %, przerwy I2S 0 (przy 200 MHz 3–4 na 5 s), bufor 67–86 %.
Decyzja użytkownika: wersja zalecana i domyślna (`default_envs`); `pico2w_200mhz` zostaje jako zapasowa.
Długi test (godziny, temperatura): brak wyniku.

**Etap 11 – podział** (zatwierdzony 2026-11-29; na początek bez ekranu: WWW + radio + ustawienia)

- **11a Szkielet i kompilacja:** katalog `YORADIO_PICO2W` – kopia kodu yoRadio z wersji ESP32, rdzeń (`core/`) bez zmian;
  `platformio.ini` (Pico 2 W, arduino-pico 6.4.0, FreeRTOS, `pico_compat`, `pico_audio` zamiast audioI2S),
  ESP32Async ESPAsyncWebServer + RPAsyncTCP zamiast dołączonego AsyncWebServer, `myoptions.h` dla Pico (bez ekranu
  `DSP_DUMMY`, bez dotyku, enkodera, IR, OTA, DLNA, MQTT, SD), potrzebne zaślepki. Cel: całość się kompiluje.
- **11b Start i ustawienia:** konfiguracja (EEPROM/Preferences na LittleFS), Wi-Fi, tryb AP, strona yoRadio z LittleFS.
  Cel: strona działa, ustawienia zostają po restarcie.
- **11c Radio:** playlista z przeglądarki, play/stop/następna/głośność z WWW, tytuł i bitrate przez WebSocket.
- **11d Pozostałe funkcje bez ekranu:** NTP (timekeeper), lista sieci, edycja i upload playlisty, telnet, ewentualnie pogoda.
  Decyzja 2026-11-30: data/godzina w yoRadio bez ekranu zostaje jak w oryginale (1900, `DSP_DUMMY` wyłącza przepisywanie czasu w timekeeper) – sprawdzamy przy ekranie; w 11d tylko NTP w pico_compat. Pogoda odłożona do ekranu. Instrukcja: `YORADIO_PICO2W/TEST_11d.md`.
- **11e Test długotrwały** i przegląd punktów „do etapu 11” (priorytety, blokujące `WiFi.begin`, odkładanie zapisów).
- Później osobno: ekran i dotyk, przyciski/enkoder, karta SD, mDNS, MQTT, IR.

**11 Integracja** (`YORADIO_PICO2W`)

- **Test:**
  - kompilacja pełnego yoRadio z `pico_compat`,
  - uruchamianie funkcji kolejno: wyświetlacz → Wi-Fi → audio → WWW → SD,
  - test długotrwały.
- **Zadanie zaplanowane:** odkładanie i łączenie zapisów Preferences/EEPROM w trakcie odtwarzania
  (przegląd wszystkich zapisów ustawień w yoRadio; patrz Ustalenia, bufory DMA I2S).
- **Kryterium:** pełna funkcjonalność jak w wersji ESP32 (bez DLNA i OTA).

### Zależności

- Etapy 01–02 idą pierwsze, bo wszystkie pozostałe od nich zależą.
- Etap 07 to bramka wykonalności.
- MQTT (opcjonalne) można dodać po etapie 08.
- Etapy sprzętowe (05, 07, 09) wymagają wybranej płytki, DAC-a i podłączenia karty SD.

## Biblioteki/wrappery do dostarczenia yoRadio

Szczegóły (pliki, wywoływane funkcje): `zaleznosci_esp32.md`.

| Element | Zakres | Sposób realizacji | Status |
|---|---|---|---|
| Audio | klasa `Audio` (~17 metod, m.in. `loop`, `isRunning`, `connecttohost`, `setVolume`, `setTone`) i komunikaty `msg_t` | zatwierdzone – szczegóły w Ustaleniach | do zrobienia |
| Serwer WWW | ESPAsyncWebServer / AsyncTCP / WebSocket / upload plików. Od AsyncTCP zależy też AsyncMqttClient. | zatwierdzone (patrz analiza_www_mqtt.md) | do zrobienia |
| MQTT | `async-mqtt-client` (na AsyncTCP), opcjonalne | zatwierdzone (patrz analiza_www_mqtt.md) | do zrobienia |
| Preferences | `presets.cpp`, 9 metod | zatwierdzone – pico_compat/Preferences na LittleFS (patrz analiza_preferences.md) | do zrobienia |
| WiFi | uzupełnić `onEvent` | zatwierdzone (patrz analiza_wifi_czas.md) | do zrobienia |
| FS | SPIFFS → LittleFS | zatwierdzone – SpiffsCompat na LittleFS (patrz analiza_fs.md) | do zrobienia |
| Update / ArduinoOTA | aktualizacja przez WWW i espota | zatwierdzone – stub (brak OTA) | do zrobienia (stub) |
| mDNS | `ESPmDNS` → LEAmDNS | zatwierdzone – LEAmDNS + MDNS.update() (patrz analiza_pozostale.md) | do zrobienia |
| HTTPClient | tylko DLNA | wycięte – DLNA nie będzie (`USE_DLNA` niezdefiniowane) | nie dotyczy |
| ESP.* | `restart`, heap, `getEfuseMac` | zatwierdzone – pico_compat/ (patrz analiza_freertos_esp.md) | do zrobienia |
| heap_caps / ps_calloc | alokacja w PSRAM, informacje o pamięci | zatwierdzone – esp_compat (patrz analiza_freertos_esp.md) | do zrobienia |
| configTime / getLocalTime | NTP i strefa czasowa | zatwierdzone (patrz analiza_wifi_czas.md) | do zrobienia |
| Klasa bazowa SD | dla `SDManager` (zamiast `fs::SDFS` / `fs::SDMMCFS`) | zatwierdzone – SDManager na SDFS, SPI (piny po wyborze płytki) | do zrobienia |
| Nagłówek zgodności FreeRTOS | `xTaskCreatePinnedToCore`, `xPortGetCoreID`, `portMUX_TYPE` | zatwierdzone – pico_compat/ (patrz analiza_freertos_esp.md) | do zrobienia |
| Stub esp_sleep / rtc_gpio | atrapy funkcji uśpienia | zatwierdzone – stub | do zrobienia |
| IR (opcjonalnie) | zamiennik IRremoteESP8266 | zatwierdzone – poza MVP | później |
| ES8311 (opcjonalnie) | sterownik kodeka | odpada – zewnętrzny DAC I2S (zatwierdzone) | nie dotyczy |
| Nakładki SPI/Wire, ADC | `SPIClass(HSPI)`, `SPI.begin(piny)`, `Wire.begin(sda, scl)`, `analogReadResolution` | zatwierdzone (patrz analiza_pozostale.md) | do zrobienia |

## Zagadnienia

Jedynym zagadnieniem jest ustalenie, jak powstanie każda biblioteka/wrapper z tabeli powyżej
(kolumna „Sposób realizacji”). Ustalenia dla poszczególnych bibliotek dopisujemy w tabeli i w sekcji „Ustalenia”.
