# Etap 07b: radio internetowe na Raspberry Pi Pico 2 W

## Cel

Sprawdzić `Audio::connecttohost()` z `pico_audio`, czyli odtwarzanie stacji internetowych przez wrapper
o interfejsie yoRadio, na **arduino-audio-tools 1.2.6** + **arduino-libhelix 0.9.4**, arduino-pico **6.4.0**:

- HTTP i HTTPS (`setInsecure`, jak na ESP32), przekierowania 30x, kodowanie chunked,
- playlisty `.m3u`, `.pls`, `.asx` (do 3 poziomów); HLS (`.m3u8`) celowo nieobsługiwany (ustalenie),
- wybór dekodera: Content-Type → rozszerzenie → pierwsze bajty (synchronizacja ramki MP3 / ADTS),
- MP3, AAC-LC, HE-AAC v1 (Helix),
- metadane ICY: StreamTitle, icy-name, icy-description, icy-url, icy-br → zdarzenia jak w ESP32-audioI2S,
- bufor strumienia w SRAM (domyślnie 64 KB, `-DAUDIO_STREAM_BUFFER=…`), zbieranie 25% przed startem,
- ponowne łączenie po zerwaniu (brak danych 8 s), odstępy 1 → 10 s,
- zadania: dekodowanie „audio” na rdzeniu 1 (priorytet 5), odczyt sieci „audionet” na rdzeniu 0 razem z lwIP
  (priorytet powyżej `loop()`; `-DAUDIO_NET_CORE=1` przenosi je na rdzeń 1).

Wi-Fi jak w yoRadio (`core/network.cpp`): po utracie sieci odtwarzanie jest zatrzymywane, `WiFi.reconnect()`,
a po GOT_IP stacja jest wznawiana.

## Podłączenie MAX98357A do Pico 2 W

| MAX98357A | Pico 2 W |
|---|---|
| BCLK | GPIO6 |
| LRC (WS) | GPIO7 (= BCLK+1, wymóg I2S arduino-pico) |
| DIN | GPIO8 |
| VIN | VBUS 5 V (lub 3V3) |
| GND | GND |
| SD, GAIN | niepodłączone (mono L+P, 9 dB) |

Piny jak w `projekt.md` („Mapa pinów – sprzęt testowy”). Program wypisuje je przy starcie.

## Dane sieci

Plik `src/secrets.h` tego projektu z `WIFI_SSID` i `WIFI_PASS` (w `.gitignore`). Jeśli go nie ma, program bierze
`../06_wifi_time/src/secrets.h` z etapu 06 (ścieżka w `build_flags`), więc niczego nie trzeba kopiować.
Hasło nie jest wypisywane.

## Jak uruchomić

W katalogu `pico_tests/07b_stream`:

```bash
pio run -t upload
```

```bash
pio device monitor
```

Pierwsza kompilacja pobiera arduino-audio-tools i arduino-libhelix (kilka minut).

## Stacje testowe

| Nr | Stacja | Sprawdza |
|---|---|---|
| 1 | Radio Paradise MP3 128k (HTTP) | MP3, tytuły ICY w UTF-8 |
| 2 | SomaFM Groove Salad MP3 128k (HTTP, ice4) | MP3; porównanie z 6 (ten sam serwer po HTTP) |
| 3 | Radio Paradise AAC-LC 128k (HTTP) | AAC-LC |
| 4 | Radio Paradise AAC 64k (HTTPS) | HTTPS; to HE-AAC v2 (parametric stereo) – Helix gra go jako mono (v2 poza zakresem) |
| 5 | SomaFM Groove Salad `.pls` (HTTPS) | playlista .pls → strumień MP3 128k |
| 6 | SomaFM Groove Salad MP3 128k (HTTPS, ice4) | przepustowość HTTPS (porównanie z 2) |
| 7 | SomaFM Groove Salad `.m3u` (HTTPS) | playlista .m3u |
| 8 | SomaFM Groove Salad AAC+ 64k (HTTPS, ice4) | HE-AAC v1, HTTPS |

Radio Paradise MP3 320k usunięte z listy: serwer odpowiadał „403 Too many clients connected”.

## Komendy

| Klawisz | Działanie |
|---|---|
| `n` | następna stacja |
| `1`…`8` | wybór stacji |
| `p` | pauza / wznowienie |
| `+` / `-` | głośność ±10 |
| `s` | statystyki teraz |
| `x` | zerwanie Wi-Fi (jak utrata sieci): stop, ponowne łączenie, wznowienie stacji |
| `c` | tabela obciążenia zadań FreeRTOS |
| `r` | restart |

## Co obserwować

- Po wyborze stacji: `[OK] connecttohost po … ms`, zdarzenia `info` (kodek, „stream ready”), `bitrate`, `name`,
  `streamtitle` (zmienia się przy zmianie utworu), `SampleRate=…`.
- Co 5 s linia: kodek, częstotliwość, bitrate, **przepływ z sieci (kbit/s, HTTPS) i czas odczytu TCP+TLS (ms/s)**, **zapełnienie bufora**, **przerwy strumienia** (opróżnienia bufora),
  niedopełnienia I2S, **ponowne łączenia**, VU, **CPU zadania audio i sieci**, **wolny heap**, tytuł.
- Odsłuch: czysty dźwięk, bez przerw.

## Kryterium zaliczenia

- Stacje 1–8 grają (MP3, AAC-LC, HE-AAC, HTTP i HTTPS, playlisty .pls i .m3u), metadane ICY docierają.
- Bez przerw przez dłuższy czas (docelowo 1 h na jednej stacji): przerwy strumienia 0, bufor nie spada do zera.
- Zadanie audio poniżej około 60% rdzenia (kryterium z analizy).
- `x`: po utracie Wi-Fi stacja wznawia się sama.
- Wolny heap zanotowany przy każdej stacji (płytka bez PSRAM).
