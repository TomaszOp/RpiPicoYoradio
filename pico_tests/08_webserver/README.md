# Etap 08: serwer WWW + WebSocket przy grającym radiu (Pico 2 W)

## Cel

Sprawdzić serwer WWW z WebSocketem na Pico 2 W z bibliotekami **ESP32Async ESPAsyncWebServer v3.12.1** i
**RPAsyncTCP v1.3.2** (decyzja 2026-11-28, `projekt.md`). To samo API, którego używa yoRadio w `core/netserver.cpp`:

- `AsyncWebServer`, `serveStatic` ze stroną spakowaną gzip (`/www/index.html.gz`, jak strona yoRadio),
- upload pliku do LittleFS (`/upload`),
- `AsyncWebSocket` (`/ws`): stan wysyłany do wszystkich klientów co 1 s (`textAll`), polecenia z przeglądarki,
- limit 3 klientów WebSocket (`cleanupClients(3)`, ustalenie z `analiza_www_mqtt.md`),
- **wszystko przy grającym radiu** (pico_audio jak w 07b) – dźwięk nie może przerywać.

arduino-pico 6.4.0, FreeRTOS, `pico_compat` jak w 07b.

## Podłączenie

Jak w 07b: MAX98357A BCLK GPIO6, LRC GPIO7, DIN GPIO8. Dane sieci: `src/secrets.h` albo plik z etapu 06.

## Jak uruchomić

W katalogu `pico_tests/08_webserver`:

1. Obraz plików ze stroną (`data/www/index.html.gz`):

   ```bash
   pio run -t uploadfs
   ```

2. Program:

   ```bash
   pio run -t upload
   ```

3. Monitor – program wypisuje adres strony, np. `Strona testowa: http://192.168.1.28/`:

   ```bash
   pio device monitor
   ```

Źródło strony: `www_src/index.html` (po zmianie: `gzip -9 -k` i skopiować do `data/www/index.html.gz`).

## Co sprawdzić

1. Strona otwiera się w przeglądarce, „WebSocket: połączony”, licznik wiadomości rośnie co 1 s, widać stację,
   tytuł utworu, bufor i heap.
2. Przyciski „Głośność −/+” i „Następna stacja” działają (w konsoli `[WS] głośność …`, zmiana stacji).
3. Upload małego pliku (np. zdjęcia) – w konsoli `[HTTP] upload gotowy: … B`.
4. Trzy karty / urządzenia jednocześnie (limit 3): wszystkie dostają stan; czwarta karta może być odcinana.
5. Obciążenie: kilka razy szybko odświeżyć stronę albo otwierać `http://<IP>/stat`.
6. Przez cały czas radio gra bez przerw: w linii co 10 s `przerwy strumienia 0`, I2S 0.

Linia co 10 s: czas, stan, bufor, przerwy strumienia i I2S, klienci WS, wiadomości WS (we/wy), żądania HTTP,
uploady, heap.

## Kryterium zaliczenia

- strona, WebSocket (3 klienty) i upload działają,
- dźwięk bez przerw w czasie korzystania ze strony,
- heap stabilny (bez stałego spadku przy kolejnych połączeniach).
