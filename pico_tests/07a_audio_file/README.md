# Etap 07a: audio z pliku → I2S → MAX98357A

## Cel

Sprawdzić klasę `Audio` z `pico_audio`, czyli wrapper z interfejsem używanym przez yoRadio na
**arduino-audio-tools v1.2.6** i **arduino-libhelix v0.9.4** (wersje przypięte w `platformio.ini`).

- **Potok:** plik (LittleFS) → dekoder Helix (MP3 albo AAC-LC ADTS, wybór po rozszerzeniu) → głośność → korektor 3-pasmowy
  → mono/balans/VU → I2S (PIO arduino-pico) → MAX98357A.
- **Wątki:** dekodowanie w osobnym zadaniu FreeRTOS `audio` na Pico rdzeniu 1 (ESP core 0 przez `YO_CORE_MAP`), priorytet 5.

Na Pico 2 W (bez sieci w tym etapie) test działa tak samo. Strumienie z sieci są w etapie 07b.

## Podłączenie MAX98357A

| MAX98357A | Feather RP2350 (domyślne) | Pico 2 W (`-e pico2w`) |
|---|---|---|
| BCLK | GPIO28 (A2) | GPIO6 |
| LRC (WS) | GPIO29 (A3) | GPIO7 |
| DIN | GPIO27 (A1) | GPIO8 |
| VIN | USB 5 V (lub 3V3) | VBUS 5 V (lub 3V3) |
| GND | GND | GND |
| SD | **niepodłączony** (moduł ma rezystor podciągający: miks L+R = mono) | jak obok |
| GAIN | niepodłączone = 9 dB | jak obok |
| Głośnik | wyjścia + / − (4–8 Ω) | jak obok |

LRC musi być na GPIO = BCLK+1 (wymóg I2S arduino-pico).

Pin SD wybiera kanał (karta katalogowa MAX98357A):

| Napięcie na SD | Wyjście wzmacniacza |
|---|---|
| > 1,4 V | tylko LEWY kanał |
| 0,77–1,4 V | tylko PRAWY kanał |
| 0,355–0,77 V | (L+P)/2 |
| < 0,16 V | wyłączenie |

- SD niepodłączony: na typowych modułach (np. Adafruit) rezystor podciągający daje miks L+P, czyli mono.
  Tak zalecam podłączyć do testu.
- SD bezpośrednio do VIN/3V3: tylko lewy kanał. Przydaje się do sprawdzenia balansu (`b`) i segmentów
  „tylko LEWY / tylko PRAWY” w plikach testowych: w trybie „tylko lewy” segment 5–10 s (prawy kanał) ma być cichy.

## Jak uruchomić

W katalogu `pico_tests/07a_audio_file`:

1. Wgrać pliki testowe (`data/audio`, około 1,7 MB):

   ```bash
   pio run -t uploadfs
   ```

2. Wgrać program:

   ```bash
   pio run -t upload
   ```

3. Otworzyć monitor:

   ```bash
   pio device monitor
   ```

Pierwsza kompilacja pobiera arduino-audio-tools (około 110 MB) i arduino-libhelix.

## Pliki testowe (wygenerowane, bez muzyki)

| Plik | Format | Czas |
|---|---|---|
| `t1_mp3_128k.mp3` | MP3 128 kbps CBR, 44,1 kHz stereo | 30 s |
| `t2_mp3_320k.mp3` | MP3 320 kbps | 20 s |
| `t3_aaclc_128k.aac` | AAC-LC 128 kbps, ADTS | 30 s |

Zawartość każdego pliku:

| Czas | Dźwięk |
|---|---|
| 0–5 s | tylko LEWY kanał, 440 Hz |
| 5–10 s | tylko PRAWY kanał, 660 Hz |
| 10–20 s | przemiatanie 50 Hz → 12 kHz |
| 20–30 s | 100 Hz + 1 kHz + 8 kHz (do testu korektora) |

HE-AAC (AAC+) nie został wygenerowany: dostępny lokalnie koder (FFmpeg w PyAV) nie ma profilu HE.
Ten format sprawdzimy na prawdziwych stacjach w etapie 07b.

## Komendy

| Klawisz | Działanie |
|---|---|
| `n` | następny plik |
| `p` | pauza / wznowienie |
| `+` / `-` | głośność ±10 (skala 0–100 jak w yoRadio) |
| `t` | barwa: płasko → bas +6 dB → bas −20 dB → soprany +6 dB → soprany −20 dB → środek −20 dB |
| `b` | balans: środek → −16 (ściszony prawy) → +16 (ściszony lewy) |
| `m` | mono wł./wył. |
| `s` | przewinięcie +5 s |
| `w` | zapis do flash w trakcie odtwarzania: krok w1 = Preferences (LittleFS), po 1,5 s krok w2 = `EEPROM.commit()`. Dla każdego: czas zapisu, jak długo przerwania były wyłączone, długość jednego bufora DMA I2S, niedopełnienia (czy słychać trzask?) |
| `1` / `2` | tylko krok w1 / tylko w2 (do odsłuchu osobno) |
| `c` | tabela obciążenia wszystkich zadań FreeRTOS |
| `r` | restart |

## Bufory I2S a zapis do flash

W czasie zapisu do flash przerwania są wyłączone na obu rdzeniach (zmierzone 56–59 ms przy `EEPROM.commit()`).
Przerwanie DMA I2S nie może wtedy przestawić bufora. Jeśli postój trwa dłużej niż jeden bufor DMA, słychać trzask.
Dlatego domyślnie są 3 bufory po 4096 ramek (92 ms każdy; 48 KB + 16 KB bufor ciszy). Inny rozmiar przy kompilacji:
`-DAUDIO_I2S_BUF_FRAMES=... -DAUDIO_I2S_BUF_COUNT=...` (w `build_flags`).

## Co obserwować

- **Co 5 s linia z pomiarami:**
  - czas / długość, kodek, częstotliwość, kanały, bitrate,
  - VU L/P,
  - CPU: zadanie audio (% jednego rdzenia) i całość,
  - wolny heap i PSRAM,
  - przerwy w podawaniu danych do I2S.
- **Zdarzenia jak w yoRadio:**
  - `[zdarzenie info] MPEG-1 Layer III` / `AAC`, `Audio-Length: …`, `stream ready`, `SampleRate=…`,
  - `[zdarzenie bitrate] 128000`,
  - `[zdarzenie eof] …` i automatycznie następny plik.
- **Odsłuch:**
  - dźwięk czysty, bez trzasków,
  - głośność, barwa i mono działają,
  - przewijanie działa.

## Kryterium zaliczenia

- Wszystkie 3 pliki odtwarzają się bez przerw: „przerwy 0” albo pojedyncze przy starcie pliku.
- Zadanie audio zajmuje poniżej około 60% rdzenia (kryterium z analizy audio).
- Głośność, barwa, mono i VU działają.
- Wynik `w`: czas zapisu i to, czy wywołuje słyszalną przerwę (decyduje o tym, czy zapisy ustawień trzeba będzie
  odkładać na czas bez odtwarzania).
