# Analiza: wrapper `Audio` na arduino-audio-tools

Data: 2026-11-27. Analiza tylko na odczyt.

**Źródło:** lokalna kopia **arduino-audio-tools 1.2.4** (+ arduino-libhelix) z projektu użytkownika
`~/Documents/PlatformIO/Projects/ArduinoAudioTools/lib/` (projekt na ESP32-S2 z przykładem `AudioPlayer` + `ICYStream`).
Wszystko poniżej sprawdziłem w tych źródłach, chyba że opis zaznacza [wiedza] (z mojej wiedzy, niesprawdzone) albo [szac.] (szacunek).

**Statusy w tabelach:**

| Status | Znaczenie |
|---|---|
| **GOTOWE** | jest w audio-tools, wrapper tylko przekazuje wywołanie |
| **DO DOPISANIA** | trzeba napisać we wrapperze |
| **BRAK** | brak odpowiednika |

## 1. Platforma RP2350 w audio-tools

- **Konfiguracja:** `PlatformConfig/rp2040hower.h` (arduino-pico):
  - `USE_I2S`, `USE_PWM`, `USE_TIMER`, `USE_SD_NO_NS`, `IRAM_ATTR` pusty,
  - domyślne piny I2S: BCK 26, WS 27, DATA 28, MCK −1.
- **I2S:** `I2SRP2040.h` używa klasy `I2S` z arduino-pico (`#include <I2S.h>`, `setFrequency`, `setBitsPerSample`,
  `begin`, `write`, `availableForWrite`, `getOverUnderflow`). To ta sama warstwa, którą rekomendowaliśmy, więc **GOTOWE**.
- **Wątki:** `Concurrency/RP2040` (`BufferRP2040`: kolejka między rdzeniami, `MutexRP2040`) oraz `Concurrency/RTOS` (`Task`).
- **PSRAM:** **GOTOWE (poprawka 2026-11-27).** Konfiguracja RP2040 w wersji 1.2.4 (`rp2040hower.h:59–65`) przy
  `RP2350_PSRAM_CS` (zdefiniowane w opisie płytki z PSRAM) sama definiuje `USE_PSRAM` oraz
  `ps_malloc/ps_calloc` → `pmalloc/pcalloc`. Wcześniej błędnie podałem, że trzeba to dopisać.
- **HTTPS:** `URLStream` sam tworzy `WiFiClientSecure` i woła `setInsecure()` (URLStream.h:358–359), co jest zgodne
  z zachowaniem ESP32. **GOTOWE.**

## 2. Mapowanie metod `Audio` używanych przez yoRadio

| Metoda `Audio` (yoRadio) | Komponent audio-tools | Status | Uwagi |
|---|---|---|---|
| `connecttohost(url, user, pwd)` | `ICYStream` (`URLStream` + `MetaDataICY`) → `MultiDecoder` (wybór po Content-Type) → `I2SStream`, uruchamiane przez `AudioPlayer` + `AudioSourceURL` albo własny potok + `StreamCopy` | DO DOPISANIA | Wrapper składa potok. Przekierowania 30x są **GOTOWE** (URLStream.h:324–338, nagłówek `Location`), chunked **GOTOWE** (`HttpChunkReader`). Wymaga też dopisania obsługi playlist (wiersz niżej) i auth (user/pwd). |
| Playlisty `.m3u` / `.pls` / `.asx` | – | **BRAK** → DO DOPISANIA | W bibliotece nie ma parsera m3u/pls/asx (sprawdzone grepem). Prosty parser: pobrać tekst, wyciągnąć pierwszy URL. Szacunek: około 100–150 linii. |
| HLS `.m3u8` | `HLSStream` (`#EXT-X-…`, segmenty) | GOTOWE (do testu) | W audio-tools HLS jest uznawany za mniej dojrzały [wiedza]. Segmenty AAC/TS wymagają demuxera (`CodecTSDemux`/`CodecADTS` są w bibliotece). |
| `connecttoFS(fs, path, startTime)` | `AudioSourceSD`/`AudioSourceLittleFS` lub `File` jako `Stream` → `MultiDecoder` | DO DOPISANIA | Wybór dekodera po rozszerzeniu albo przez `MimeDetector`. Start od pozycji: `File.seek` (dla MP3 działa, dla innych formatów ograniczenia). |
| `stopSong()` | `AudioPlayer::stop()` / `end()` | GOTOWE | |
| `isRunning()` | `AudioPlayer::isActive()` | GOTOWE | |
| `loop()` | `AudioPlayer::copy()` / `StreamCopy::copy()` | GOTOWE | Lepiej we własnym zadaniu FreeRTOS: na rdzeniu wybranym po pomiarze, z `URLStreamBuffered` / `BufferRP2040` jako buforem. |
| `setVolume(vol, curve)`, `setVolumeSteps(n)` | `VolumeStream` / `AudioPlayer::setVolume(float 0–1)` + `VolumeControl` (krzywe log/lin) | DO DOPISANIA (mało) | Przeliczenie `vol/steps` → float i krzywa. |
| `setTone(low, mid, high)` | `Equalizer3Bands` | GOTOWE + mapowanie | Przeliczenie dB z yoRadio na wzmocnienia pasm. |
| `setBalance(b)` | – | DO DOPISANIA | Brak gotowego balansu (grep „balance” nic nie znalazł). `VolumeStream` ma głośność per kanał (`setVolume(v, channel)`), więc balans = różne głośności L/R. |
| `forceMono(bool)` | `ChannelFormatConverter` / własny filtr (L+R)/2 | DO DOPISANIA (mało) | |
| `getVUlevel()` | `VolumeMeter` (AudioStreams.h:1823) | GOTOWE + mapowanie | Format yoRadio: L/R w jednym `uint16_t`. |
| `inBufferFilled()` | `URLStreamBuffered` / bufor potoku (`available`) | DO DOPISANIA (mało) | |
| `getAudioFilePosition()`, `getAudioCurrentTime()`, `getAudioFileDuration()` | `File.position/size` + bitrate/sample rate z dekodera | DO DOPISANIA | Dla MP3 CBR proste (rozmiar/bitrate), dla VBR przybliżone. W audioI2S też przybliżone. |
| `setPinout(BCLK, LRC, DOUT, MCLK)` | `I2SStream::defaultConfig(TX_MODE)`: `pin_bck`, `pin_ws`, `pin_data`, `pin_mck` | GOTOWE | Na RP2040 LRC = BCLK+1 (wymóg PIO w arduino-pico) [wiedza], więc przy projektowaniu GPIO trzeba to uwzględnić. |
| `setConnectionTimeout(ms, msSSL)` | `URLStream::setTimeout` / `setConnectionClose` | GOTOWE + mapowanie | |

## 3. Mapowanie zdarzeń `msg_t` (callback yoRadio)

| Zdarzenie yoRadio | Źródło w audio-tools | Status |
|---|---|---|
| `evt_streamtitle` | `MetaDataICY` → `MetaDataType::Title` (StreamTitle) | GOTOWE + mapowanie |
| `evt_name` (icy-name) | `MetaDataICY` → `Name` (MetaDataICY.h:320) | GOTOWE + mapowanie |
| `evt_icydescription` | `MetaDataICY` → `Description` (:315) | GOTOWE + mapowanie |
| `evt_icyurl` (icy-url) | `URLStream::getReplyHeader("icy-url")` | DO DOPISANIA (mało): MetaDataICY nie zgłasza go sam |
| `evt_bitrate` | `getReplyHeader("icy-br")` lub informacja z ramki dekodera | DO DOPISANIA (mało) |
| `evt_id3data` | `MetaDataID3` (Title/Artist/Album/Genre) | GOTOWE + mapowanie |
| `evt_eof` | `AudioPlayer::setOnEOFCallback` | GOTOWE + mapowanie |
| `evt_info` (kodek, sample rate, kanały, „stream ready”, błędy) | `AudioInfo` (`addNotifyAudioChange`), `MultiDecoder` (wybrany mime), logi | DO DOPISANIA (składanie komunikatów tekstowych, które parsuje audiohandlers.h) |
| `evt_lasthost` | wrapper (zapamiętany URL) | DO DOPISANIA (trywialne) |
| `evt_icylogo`, `evt_image`, `evt_lyrics`, `evt_log` | – | BRAK. Dla yoRadio niekrytyczne. |

## 4. Dekodery (dostępne w 1.2.4)

| Format | Klasa | Biblioteka | Uwagi |
|---|---|---|---|
| MP3 | `MP3DecoderHelix` | arduino-libhelix (już u użytkownika) | Alternatywnie MAD, mini. |
| AAC-LC, HE-AAC v1 | `AACDecoderHelix` | arduino-libhelix | |
| HE-AAC v2 (PS) | `AACDecoderFAAD` | arduino-libfaad (osobna) | Cięższy [szac.]. |
| FLAC | `FLACDecoder` / `FLACDecoderFoxen` | arduino-libflac lub foxen (osobne) | |
| Opus | `OpusAudioDecoder` / `OpusOggDecoder` | arduino-libopus (osobna) | |
| Vorbis | `VorbisDecoder` | arduino-libvorbis-tremor (osobna) | |
| WAV | `WAVDecoder` | wbudowany | |
| Kontenery | `ContainerM4A`, `ContainerOgg`, `CodecADTS`, `CodecTSDemux` | wbudowane | |
| Automatyczny wybór | `MultiDecoder` (`addDecoder(dec, mime)`, `selectDecoder(mime)`) + `MimeDetector` | wbudowane | Wybór po Content-Type albo po treści. |

## 5. Szacunek wrappera [szac.]

| Element | Linie |
|---|---|
| Klasa `Audio` (interfejs yoRadio), konfiguracja potoku, zadanie FreeRTOS, bufor w PSRAM | około 400–600 |
| Parser m3u/pls/asx + obsługa auth | około 100–150 |
| Mapowanie zdarzeń i komunikatów `evt_info` | około 150–250 |
| Balans, mono, krzywa głośności, VU, postęp i czas dla SD | około 150–250 |
| **Razem** | **około 0,8–1,3 tys. linii**, rdzeń yoRadio bez zmian |

## 6. Ryzyka

1. **HLSStream** jest mniej dojrzały. Trzeba sprawdzić, czy stacje użytkownika używają m3u8.
2. **Zmiany API między wersjami audio-tools.** Trzeba przypiąć wersję (np. 1.2.4 lub nowszą sprawdzoną)
   i nie aktualizować bez testu.
3. **Komunikaty `evt_info`:** yoRadio parsuje część tekstów (np. bitrate, „stream ready”), więc wrapper musi
   generować zgodne napisy. Do zweryfikowania z audiohandlers.h.
4. **Pozycjonowanie w plikach SD** dla formatów innych niż MP3 jest ograniczone.
5. **Wydajność i pamięć na RP2350** są wspólne dla obu wariantów, więc wymagają prototypu (analiza_audio.md, rozdz. E).
6. **Licencja:** audio-tools jest na GPLv3 (nagłówek przykładu). yoRadio też jest na GPL [wiedza], więc to zgodne,
   ale warto potwierdzić.

## 7. Do zatwierdzenia

1. [x] **ZATWIERDZONE 2026-11-27.** **Wybór drogi:** arduino-audio-tools jako wrapper `Audio` (plan awaryjny: port audioI2S).
   **Rekomendacja: tak.**
2. [x] **ZATWIERDZONE 2026-11-27.** **Wersja biblioteki:** przypięta, start od 1.2.4 z projektu użytkownika (sprawdzona przez niego na ESP32-S2)
   albo najnowsza wydana. **Rekomendacja: zacząć od 1.2.4 i przypiąć.**
3. [x] **ZATWIERDZONE 2026-11-27.** **Dekodery w pierwszej wersji:** MP3 (Helix) + AAC-LC/HE-AAC v1 (Helix) przez `MultiDecoder`. FAAD (HE-AAC v2),
   FLAC, Opus i Vorbis po pomiarach. **Rekomendacja: tak.**
4. [x] **ZATWIERDZONE 2026-11-27.** **Playlisty m3u/pls/asx:** własny prosty parser we wrapperze. **Rekomendacja: tak.**
5. [x] **ZATWIERDZONE 2026-11-27.** (HLS pominięty w pierwszej wersji, bo lista stacji nie ma żadnego .m3u8) **HLS (m3u8):** wspierać przez `HLSStream` od pierwszej wersji czy dopiero, gdy stacje tego wymagają.
   **Rekomendacja: zależy od odpowiedzi użytkownika, czy używa stacji .m3u8.**
6. [x] **ZATWIERDZONE 2026-11-27.** (audio na rdzeniu 1, najwyższy priorytet wśród zadań yoRadio, do potwierdzenia pomiarem) **Model wątków:** dekodowanie we własnym zadaniu FreeRTOS z buforem w PSRAM (`USE_PSRAM` + `pmalloc`),
   rdzeń wybrany po pomiarze z prototypu. **Rekomendacja: tak.**
7. [x] **ZATWIERDZONE 2026-11-27.** **Prototyp pomiarowy** od razu na audio-tools: Pico 2 W + DAC, MP3/AAC po HTTP i HTTPS, pomiar obciążenia
   rdzeni i pamięci. **Rekomendacja: tak.**

### Decyzje 2026-11-27 (punkty 2, 3, 5 i rdzeń audio)

1. **Wersja:** arduino-audio-tools **1.2.6** (wrzesień 2026), przypięta na sztywno, + arduino-libhelix zgodna z 1.2.6, przypięta.
2. **Formaty na start:** MP3 + AAC-LC + HE-AAC v1 (Helix). HE-AAC v2 (FAAD), FLAC, Opus i Vorbis po pomiarach z prototypu.
3. **HLS:** pominięty w pierwszej wersji. Na liście 86 stacji nie ma żadnego `.m3u8`, za to 52 stacje są na HTTPS.
   HTTPS i parser `.m3u/.pls/.asx` zostają.
4. **Rdzeń audio:** zadanie dekodowania na **rdzeniu 1** z najwyższym priorytetem wśród zadań yoRadio. To wyjątek
   od mapowania ESP1→Pico0, bo rdzeń 0 zajmują `loop()` i lwIP. Pomiar w prototypie potwierdzi wybór
   (próg około 60% obciążenia rdzenia).

Punkty 4 (parser playlist) i 7 (prototyp) zatwierdzone odpowiedzią „Tak” (2026-11-27, 17:07).

**Uwaga do wersji (2026-11-27):**

- Zatwierdzona wersja to **1.2.6**, potwierdzona przez koordynatora: zawiera usprawnienia dla RP2040/RP2350
  (wybór rdzenia w `Task`, FreeRTOS, wybór pinu I2S, `ps_malloc` dla RP2350).
- Analizę z tego dokumentu robiłem na lokalnej wersji 1.2.4. Wersji 1.2.6 nie sprawdzałem lokalnie, więc przed
  rozpoczęciem prac trzeba ją pobrać i ponownie sprawdzić mapowanie z rozdziałów 2–3.

## 8. Weryfikacja na wersji 1.2.6 (2026-11-28, przy etapie 07a)

Analizę z rozdziałów 1–7 wykonałem na wersji 1.2.4. W wersji 1.2.6 (tag `v1.2.6`, commit `b3ff639`, 2026-09-02):

- **I2S RP2040:** `I2SRP2040.h` przemianowano na `CoreAudio/AudioI2S/I2SDriverRP2040.h`. Nadal używa klasy `I2S`
  z arduino-pico. Nowość: obsługuje też odwrotną kolejność pinów (LRC = BCLK−1).
- **`VolumeStream`:** przeniesiony do `CoreAudio/Analysis/VolumeStream.h`. API bez zmian:
  `VolumeStreamConfig.allow_boost`, `setVolume(float)` i `setVolume(float, channel)`.
- **`Equalizer3Bands`:** jest teraz szablonem `Equalizer3BandsT<float>` (alias `Equalizer3Bands`), z opcją stałoprzecinkową.
  Na RP2350 jest `PREFER_FIXEDPOINT false` (ma FPU). `ConfigEqualizer3Bands` (gain_low/medium/high, freq_low 880, freq_high 5000) bez zmian.
- **`rp2040hower.h`:**
  - przy `__FREERTOS` włącza `USE_CONCURRENCY`,
  - mapowanie PSRAM (`RP2350_PSRAM_CS` → `USE_PSRAM`, `ps_malloc` → `pmalloc`) jak w 1.2.4.
- **`Task`:** parametr `core`, a priorytet obcinany do maks. 7 na arduino-pico. Wrapper i tak tworzy zadanie przez `pico_compat`.
- **`MultiDecoder` i `URLStream`:** zmienione (107 i 76 linii). Na pliki nie są potrzebne, bo dekoder wybierany jest
  po rozszerzeniu. Do ponownego sprawdzenia w etapie 07b (strumienie).
- **`MetaDataICY`:** bez zmian.
- **arduino-libhelix:** przypięta `v0.9.4` (2026-06-20, wcześniejsza od audio-tools 1.2.6). Pola
  `MP3FrameInfo.bitrate/samprate/nChans` i `_AACFrameInfo.bitRate/sampRateOut/nChans` bez zmian.
- Brak zmian łamiących dla wrappera w zakresie etapu 07a. Kompilacja OK.
