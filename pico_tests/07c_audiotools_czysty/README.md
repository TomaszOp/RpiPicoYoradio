# Etap 07c: czysty arduino-audio-tools na Pico 2 W (próba porównawcza)

Cel: sprawdzić, czy przerwy na **https://ice4.somafm.com/groovesalad-128-mp3** występują też w czystym przykładzie
biblioteki arduino-audio-tools 1.2.6 (bez naszego `pico_compat`, bez wrappera `pico_audio`, bez FreeRTOS).

Program to przykład biblioteki `examples-communication/http-client/streams-url_mp3_helix-i2s` z trzema zmianami:
adres stacji i piny I2S, User-Agent (bez niego SomaFM odpowiada 403) oraz linia co 5 s z przepływem sieci (kbit/s)
i wolnym heapem.

- arduino-pico 6.4.0, arduino-audio-tools v1.2.6, arduino-libhelix v0.9.4 (jak w 07b),
- MAX98357A: BCLK GPIO6, LRC GPIO7, DIN GPIO8 (jak w 07b),
- dane sieci: `src/secrets.h` albo plik z etapu 06 (`WIFI_SSID`, `WIFI_PASS`).

Uwaga: czysty `StreamCopy` na arduino-pico czyta strumień bajt po bajcie (obejście W9 w `projekt.md` dotyczy
właśnie tego), więc wynik pokazuje też wpływ tego zachowania.

```bash
pio run -t upload
```

```bash
pio device monitor
```

Oczekiwane dla płynnego dźwięku: „sieć” około 128 kbit/s (na początku więcej).

## Wariant „raw” – sam arduino-pico, bez arduino-audio-tools

`raw/main.cpp`: łączy się z SomaFM przez `WiFiClient` / `WiFiClientSecure` z arduino-pico, wysyła żądanie GET
i tylko liczy odebrane bajty (bez dekodera i bez I2S). Rozstrzyga, czy limit po HTTPS jest w arduino-pico
(BearSSL / lwIP / CYW43), czy w bibliotece audio.

```bash
pio run -e raw_https -t upload
```

```bash
pio run -e raw_http -t upload
```

Linia co 5 s: przepływ (kbit/s), liczba odczytów i średni rozmiar, najdłuższa przerwa między danymi, heap.
