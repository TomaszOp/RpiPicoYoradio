# pico_wifi

Kopia biblioteki **WiFi** z **arduino-pico 6.4.0** (<https://github.com/earlephilhower/arduino-pico>,
`libraries/pico_wifi`; autor: Earle F. Philhower, III; `ClientContext.h` i część plików: Ivan Grokhotkov i autorzy rdzenia
ESP8266 Arduino; licencja **LGPL-2.1**, plik `LICENSE`, prawa autorskie w nagłówkach plików). Bez przykładów.
Oryginał w `~/.platformio` nie jest zmieniany; PlatformIO bierze tę kopię przez `lib_deps` (`WiFi=symlink://../pico_wifi`).

## Zmiany (tylko `src/include/ClientContext.h`, oznaczone `PICO`, 2026-12-23)

Pod FreeRTOS pakiety odbiera zadanie LWIP (najwyższy priorytet), a czyta i zamyka połączenie inne zadanie. Oryginał
zmieniał listę odebranych danych (`_rx_buf`) w zadaniu wywołującym, bez blokady:

- `unref()` / `discard_received()`: dane były zwalniane, zanim połączenie przestało odbierać. Pakiet z tej chwili był
  dopisywany do zwolnionego bufora, co psuje listę wolnych buforów lwIP (prawdopodobna przyczyna zawieszeń radia przy
  zmianie stacji: LWIP 97 % rdzenia 0). Teraz zwolnienie i zamknięcie to jeden krok w zadaniu LWIP (`lwip_callback`).
- `_consume()`: cała zmiana listy w zadaniu LWIP (wcześniej pakiet odebrany w złej chwili mógł zginąć).

## Nowa wersja arduino-pico

Skopiować `libraries/WiFi` od nowa i nanieść zmiany `PICO` albo usunąć ten katalog i wpis w `platformio.ini`, jeśli
autor naprawi błąd (stan 2026-12-23: w gałęzi master ten fragment jest bez zmian). Porównanie:
`diff -r ~/.platformio/packages/framework-arduinopico/libraries/WiFi/src pico_wifi/src`.
