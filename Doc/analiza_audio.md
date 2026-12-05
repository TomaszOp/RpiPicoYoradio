# Analiza: audio – wykonalność na RP2350 (Pico 2 W)

Data: 2026-11-27. Analiza tylko na odczyt.

**Oznaczenia źródeł:**

| Oznaczenie | Znaczenie |
|---|---|
| **[kod]** | sprawdzone w kodzie (`YORADIO_ESP32-S3-Touch-LCD-1.54/src/audioI2S`, `src/core`) |
| **[pico]** | sprawdzone w zainstalowanym arduino-pico 6.1.0 |
| **[wiedza]** | z mojej wiedzy o bibliotekach i układach, niesprawdzone lokalnie |
| **[szac.]** | szacunek, wymaga pomiaru |

## A. Czego yoRadio potrzebuje od audio [kod]

`class Player : public Audio` (core/player.h:35). Player dziedziczy po `Audio`, więc interfejs musi się zgadzać 1:1.

**Metody wywoływane przez core** (liczba wywołań):

- **Odtwarzanie:**
  - `connecttohost(url, user, pwd)` (4),
  - `connecttoFS(fs::FS&, path, startTime)` (2, SD),
  - `stopSong`,
  - `isRunning` (22),
  - `loop` (46).
- **Głośność i dźwięk:**
  - `setVolume(vol, curve)` (6),
  - `setVolumeSteps(100)`,
  - `setTone(low, mid, high)` (15, 3-pasmowy EQ biquad),
  - `setBalance` (7),
  - `forceMono`.
- **Stan i postęp:**
  - `getVUlevel` (3, wskaźnik VU w widgets.cpp:423),
  - `inBufferFilled` (4, wskaźnik bufora),
  - `getAudioFilePosition`, `getAudioCurrentTime`, `getAudioFileDuration` (pasek postępu SD).
- **Konfiguracja:** `setPinout(BCLK, LRC, DOUT, MCLK)`, `setConnectionTimeout`.

**Zdarzenia** przez `Audio::audio_info_callback(msg_t)` (core/audiohandlers.h):

- `evt_info`: m.in. kodek, częstotliwość, kanały, „stream ready”, błędy,
- `evt_name` (icy-name), `evt_streamtitle`, `evt_icydescription`, `evt_icyurl`, `evt_bitrate`,
- `evt_id3data`, `evt_eof`, `evt_lasthost`, `evt_icylogo`, `evt_image`, `evt_lyrics`, `evt_log`.

**Możliwości strumieniowe biblioteki** (Audio.cpp):

- HTTP i **HTTPS**, przekierowania, transfer chunked, metadane ICY,
- playlisty `.m3u`, `.pls`, `.asx` oraz **HLS `.m3u8`** (domyślny kodek m3u8 to AAC),
- pliki z FS z pozycjonowaniem, ID3.

**Formaty:** MP3, AAC (libfaad = FAAD2; SBR/PS, czyli HE-AAC v1/v2, włączone tylko dla ESP32-S3/P4 w `settings.h`),
FLAC, Vorbis, Opus, WAV, M4A.

**Model wątków:**

- `loop()` jest wołane z pętli głównej, a dekodowanie i wyjście I2S robi osobne zadanie `PeriodicTask`
  (prio 4, rdzeń 1, statyczny stos 3500).
- Bufor wejściowy: `UINT16_MAX × 10` ≈ **640 KB** (+ 64 KB rezerwy) przez `ps_ptr`, czyli w PSRAM.
- Bufor DMA I2S: 16 × 512 ramek.

## B. Co w `audioI2S` jest przenośne, a co specyficzne dla ESP [kod]

Około 75 tys. linii, z czego większość to dekodery.

| Część | Linie | ESP-specyficzne | Ocena |
|---|---|---|---|
| Dekodery (mp3 ~4,5 k, aac/libfaad ~41 k z tablicami, flac ~1,5 k, vorbis ~5 k, opus ~10 k, wav) | ~62 k | Tylko `ps_ptr`/`ps_malloc` (alokacja), 3 bloki `#if CONFIG_IDF_TARGET_*` (optymalizacja xtensa w mp3, włączenie SBR/PS w AAC). Poza tym czyste C/C++. | **Przenośne.** Wystarczy dopisać RP2350 do warunku SBR/PS. |
| `psram_unique_ptr.hpp` (`ps_ptr`) | 3,2 k | `ps_malloc`/`ps_calloc`/`psramFound`/`log_*` | MAP przez `pico_compat` (`pmalloc`). |
| `Audio.cpp`/`Audio.h` (sieć, parsery, sterowanie) | 8,5 k | około 330 miejsc ESP (niżej) | Do przeniesienia warstwy sprzętowej. |

**Miejsca specyficzne dla ESP w `Audio.cpp`/`Audio.h`:**

- **I2S przez sterownik IDF `i2s_std`** (65 linii z `i2s_`, około 120 linii logiki):
  - `I2Sstart/I2Sstop` (410–420),
  - `setPinout` (5792),
  - `playChunk` (3406),
  - `setSampleRate/BitsPerSample/Channels/reconfigI2S` (6103–6188).

  Odpowiednik w arduino-pico [pico]: klasa `I2S` (PIO). Ma `setBCLK`, `setDATA`, `setMCLK`, `setBitsPerSample`,
  `setFrequency`, `setBuffers`, `write`.
- **Sieć:** `NetworkClient` / `NetworkClientSecure` (14 miejsc). Odpowiednik: `WiFiClient` / `WiFiClientSecure` (BearSSL) w arduino-pico.
- **Pamięć:** `ps_ptr` (117 miejsc, przenośne po MAP), `heap_caps_*` (6), `psramFound`.
- **FreeRTOS:** semafory (około 35), zadanie (`xTaskCreateStaticPinnedToCore`), `vTaskDelay` (20).
  Pokrywa to zatwierdzony `freertos_compat.h`.
- **esp-dsp:**
  - FFT `dsps_fft2r_*` (4 miejsca, analiza widma/VU),
  - biquad `dsps_biquad_*` (5, korektor `setTone`).

  Zamiana na własny biquad (kilkanaście linii) oraz FFT z CMSIS-DSP albo kissfft.
- **`std::mutex`** (Audio.h:97, 519). W toolchainie arm-none-eabi z newlib zwykle niedostępny (brak gthreads)
  → zamiana na mutex FreeRTOS. **[szac.]**: do sprawdzenia przy kompilacji.
- **Pozostałe:** `log_*`, `esp_timer_get_time`, `esp_err_t`, `IRAM_ATTR`. Pokrywa to zatwierdzony `esp_compat.h`.

**Wariant 1 (port audioI2S na Pico):**

- Zmiany dotyczą około 300–400 linii w `Audio.cpp`/`Audio.h`, głównie I2S, klient sieciowy i DSP,
  plus 3 warunki w dekoderach.
- Interfejs `Audio` i zdarzenia pozostają 1:1, więc Player i core bez zmian.
- Szacunkowy nakład [szac.]: **kilka dni pracy do pierwszego dźwięku, 1–2 tygodnie do stabilności**.
- Główna niewiadoma: wydajność i pamięć, a nie ilość kodu.

## C. Wariant 2: wrapper `Audio` na bibliotece dla Pico

| Biblioteka | Status | Formaty | Wyjście | Sieć / metadane |
|---|---|---|---|---|
| `I2S`, `PWMAudio`, `AudioBufferManager` (w arduino-pico) [pico] | zainstalowane | brak dekoderów | I2S przez PIO, PWM | – |
| **BackgroundAudio** (Earle Philhower) [wiedza] | zewnętrzna, pisana pod RP2040/RP2350 | MP3 (libmad), AAC (Helix: LC, HE-AAC v1 bez PS), WAV | I2S, PWM, A2DP, praca w tle | Brak klienta strumieni i ICY. Dane trzeba podawać samemu. |
| **ESP8266Audio** [wiedza] | zewnętrzna, obsługuje RP2040/RP2350 | MP3 (libmad), AAC (Helix), FLAC, Opus, Vorbis, WAV, MIDI, MOD | `AudioOutputI2S` | `AudioFileSourceICYStream` (HTTP + ICY). HTTPS i HLS ograniczone lub brak. Brak m3u/pls/m3u8. |

**Czego brakuje względem rozdziału A** (wariant 2):

- trzeba napisać własne: parsowanie playlist (m3u/pls/asx), HLS m3u8, przekierowania, HTTPS, chunked,
  pełny zestaw zdarzeń `msg_t`, ID3/postęp dla SD, VU/FFT, 3-pasmowy EQ, balans, krzywe głośności,
- HE-AAC v2 (PS) jest niedostępne.

Wyszłoby więc w dużej mierze ponowne napisanie `Audio.cpp` (około 8 k linii). Nakład [szac.] jest większy
niż w wariancie 1, a funkcji mniej.

## D. Budżet CPU i RAM na RP2350

**Platforma:**

- 2 × Cortex-M33 150 MHz (oficjalnie; podkręcanie do 200+ MHz popularne) z FPU pojedynczej precyzji i DSP [wiedza],
- 520 KB SRAM,
- PSRAM przez QMI z cache XIP. Dostęp sekwencyjny jest dobry, losowy wolniejszy.

| Obciążenie (jeden rdzeń, 150 MHz) | Szacunek | Źródło |
|---|---|---|
| MP3 128–320 kbps, 44,1 kHz stereo (Helix/libmad) | około 15–25% rdzenia | [wiedza/szac.] (na M4 około 20–30 MHz) |
| AAC-LC (FAAD2) | około 20–35% | [szac.] |
| HE-AAC v1 (SBR) | około 40–60% | [szac.] (SBR około 2× AAC-LC) |
| HE-AAC v2 (PS) | około 50–75% | [szac.] Ryzyko przy jednoczesnym TLS i UI. |
| FLAC 44,1/16 | około 10–20%, za to dużo danych (700–1000 kbps) | [szac.] Realne z SD, rzadkie w radiu. |
| Vorbis (Tremor) | około 25–40%, około 100+ KB RAM | [szac.] |
| Opus 48 kHz | około 30–50% | [szac.] |
| TLS (BearSSL): handshake | około 0,5–2 s przy RSA-2048/ECDHE | [wiedza/szac.] |
| TLS: deszyfrowanie 128–320 kbps | kilka % | [szac.] |
| TLS: RAM na połączenie | około 30–40 KB | [szac.] |
| Wi-Fi CYW43439 | kilka–kilkanaście Mbit/s TCP, ponad 10× więcej niż potrzeba | [wiedza] |

**RAM:**

- Bufor strumienia (640 KB) może zostać w PSRAM.
- Bufory dekoderów i DMA I2S powinny być w SRAM.
- Szacunek [szac.] SRAM:

  | Pozycja | Rozmiar |
  |---|---|
  | dekoder | 30–100 KB |
  | TLS | 40 KB |
  | lwIP + CYW43 | około 60–80 KB |
  | ekran (bufory widgetów) | do 115 KB przy pełnym framebufferze 240x240 |
  | FreeRTOS + stosy | około 60 KB |

  Mieści się w 520 KB, jeśli duże bufory pójdą do PSRAM.

**Przydział rdzeni** (zatwierdzony): `loop`, lwIP i audio (ESP rdzeń 1) na Pico rdzeniu 0, a zadania pomocnicze
na rdzeniu 1. Przy HE-AAC i TLS **rdzeń 0 może być przeciążony**. Do rozważenia: zadanie audio na rdzeniu 1
(wyjątek od mapowania).

## E. Werdykt

- **Projekt jest wykonalny** dla radia internetowego z **MP3 i AAC-LC / HE-AAC v1** po HTTP i HTTPS.
  To pokrywa zdecydowaną większość stacji.
- **HE-AAC v2, Opus, Vorbis i FLAC są prawdopodobnie wykonalne**, ale z mniejszym zapasem.
  Ostateczna ocena dopiero po pomiarze.
- **Rekomendacja: wariant 1.** Port istniejącego audioI2S z wymianą warstwy sprzętowej (I2S → arduino-pico `I2S`,
  `NetworkClient` → `WiFiClient(Secure)`, esp-dsp → własny biquad + CMSIS FFT, pamięć i FreeRTOS przez `pico_compat`).
  - Zachowuje interfejs `Audio` 1:1 (koncepcja: rdzeń bez zmian).
  - Zachowuje wszystkie funkcje strumieniowe (m3u8, ICY, HTTPS).
  - Dekodery są już przenośne.
- **Główne ryzyka:**
  1. obciążenie rdzenia przez AAC+SBR/PS + TLS + UI na jednym rdzeniu,
  2. PSRAM przez QMI: wydajność bufora strumienia,
  3. `commit()` EEPROM wstrzymujący drugi rdzeń (przerwy w dźwięku),
  4. ilość SRAM przy TLS + dekoder + ekran,
  5. `std::mutex` i inne elementy toolchaina.

**Proponowany prototyp** (przed dalszą pracą):

1. Pico 2 W (na start bez PSRAM, bufor 64–128 KB w SRAM) + dowolny DAC I2S (np. PCM5102A).
2. Minimalny szkic: arduino-pico + FreeRTOS + dekoder MP3 i AAC z audioI2S (albo, szybciej, BackgroundAudio/ESP8266Audio
   tylko do pomiaru) + `WiFiClient` / `WiFiClientSecure`.
3. Testy:
   - (a) MP3 128 kbps po HTTP,
   - (b) MP3 po HTTPS,
   - (c) AAC-LC i HE-AAC 64 kbps,
   - (d) opcjonalnie FLAC z SD.
4. Pomiary:
   - obciążenie każdego rdzenia (`vTaskGetRunTimeStats`, `configGENERATE_RUN_TIME_STATS` jest włączone [pico]),
   - wolna SRAM (`rp2040.getFreeHeap`),
   - przerwy w dźwięku przez 1 h,
   - czas handshake TLS.
5. Kryterium: poniżej około 60% obciążenia rdzenia audio dla HE-AAC + TLS, bez przerw.

## F. Do zatwierdzenia

1. **Wariant realizacji audio:**
   - wariant 1: port audioI2S (wymiana I2S, sieci, DSP, pamięci), interfejs `Audio` 1:1,
   - wariant 2: wrapper `Audio` na BackgroundAudio/ESP8266Audio.

   **Rekomendacja: wariant 1.**
2. **Formaty w pierwszej wersji:** MP3 + AAC-LC + HE-AAC v1, a HE-AAC v2, FLAC, Vorbis, Opus i WAV dopiero
   po pomiarach z prototypu.
   **Rekomendacja: tak** (kod pozostałych dekoderów zostaje, tylko nie jest testowany na start).
3. **HTTPS od pierwszej wersji** (BearSSL, `WiFiClientSecure`, bez weryfikacji certyfikatu jak w ESP32 `setInsecure`).
   **Rekomendacja: tak.**
4. **Prototyp pomiarowy przed portem całości** (rozdział E).
   **Rekomendacja: tak.** To decydujący test wykonalności.
5. **Rdzeń dla zadania audio:** zostawić mapowanie ESP1→Pico0 (razem z `loop` i lwIP) czy przypiąć audio
   do rdzenia 1 (razem z zadaniami pomocniczymi).
   **Rekomendacja: decyzja po pomiarze z prototypu.** Domyślnie rdzeń 1 dla audio, jeśli rdzeń 0 przekroczy około 60%.
6. **DSP:** korektor `setTone` jako własny biquad, a FFT/VU przez CMSIS-DSP (dostępny w pico-sdk) albo kissfft.
   **Rekomendacja: własny biquad + CMSIS-DSP.**

## G. Uzupełnienie 2026-11-27: arduino-audio-tools czy port audioI2S

Użytkownik wyklucza wszystko, co jest związane z ESP8266Audio. Dotyczy to też BackgroundAudio (ten sam autor, wspólne
dekodery i koncepcja). Do wyboru zostają dwie drogi:

- **arduino-audio-tools** (pschatzmann), którą użytkownik zna z praktyki: trudna w konfiguracji, ale działa bardzo dobrze,
- **port audioI2S**.

Opis arduino-audio-tools pochodzi z mojej wiedzy [wiedza]; lokalnie biblioteka nie jest zainstalowana.

| Kryterium | arduino-audio-tools (wrapper `Audio`) | Port audioI2S |
|---|---|---|
| Wsparcie RP2040/RP2350 | Oficjalne. Wyjście `I2SStream` na I2S z arduino-pico. | Brak. Port robimy i utrzymujemy sami (fork rozjedzie się z upstreamem, który jest tylko dla ESP32). |
| Doświadczenie użytkownika | Działa bardzo dobrze. | Działa bardzo dobrze na ESP32, na Pico niesprawdzone. |
| Strumienie | `URLStream` / `ICYStream` (HTTP/HTTPS przez `WiFiClientSecure`, metadane ICY, przekierowania, chunked), `HLSStream` (m3u8, mniej dojrzały). Playlisty m3u/pls do dopisania. | Wszystko gotowe: ICY, przekierowania, chunked, m3u/pls/asx/m3u8, HTTPS. |
| Dekodery | Przez osobne biblioteki: libhelix (MP3, AAC, HE-AAC v1), libfaad (HE-AAC v2), libflac, libopus, libvorbis-tremor. | Wbudowane: MP3, AAC (FAAD2 z SBR/PS), FLAC, Vorbis, Opus, WAV. |
| Efekty i pomiary | Głośność, `Equalizer3Bands`, `VolumeMeter` (VU), FFT. | Własne: biquad, VU, FFT (do przeniesienia z esp-dsp). |
| Zgodność z interfejsem yoRadio | Wrapper `Audio` (około 17 metod + zdarzenia `msg_t`) na potoku audio-tools. Mapowanie zdarzeń: ICY title/name/description/url, ID3, EOF, info o kodeku. Bitrate częściowo. | 1:1 bez pracy. |
| Nakład [szac.] | Wrapper około 1–1,5 tys. linii + konfiguracja potoku (jednorazowo, potem ukryta we wrapperze). | Około 300–400 linii zmian w kodzie 8 tys. linii nieprojektowanym pod Pico, plus `std::mutex`, PSRAM, timingi I2S. |
| Utrzymanie | Biblioteka rozwijana przez autora z myślą o wielu platformach. Ryzyko: częste zmiany API, więc trzeba przypiąć wersję. | Cały kod portu na nas. |
| Zgodność z koncepcją („wrapper na bibliotekę Pico”) | Pełna. | Częściowa: to przeniesienie biblioteki ESP, a nie wrapper. |

**Wniosek (zmienia rekomendację z rozdz. E/F pkt 1):**

- Wobec pozytywnego doświadczenia użytkownika, oficjalnego wsparcia RP2350 i zgodności z koncepcją
  **rekomenduję arduino-audio-tools jako wrapper `Audio`**, z przypiętą wersją biblioteki.
- Port audioI2S zostaje jako plan awaryjny.
- Prototyp z rozdz. E robimy od razu na arduino-audio-tools, bo jednocześnie mierzy wydajność i sprawdza wybraną drogę.
- **Do zweryfikowania w prototypie:**
  - HTTPS + HE-AAC na RP2350,
  - `HLSStream` (m3u8), jeśli stacje użytkownika go używają,
  - pełność metadanych ICY i bitrate dla zdarzeń yoRadio.
