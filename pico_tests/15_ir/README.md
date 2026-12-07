# Etap 15: odbiornik podczerwieni (IR)

## Cel

Sprawdzić odbiór pilota na Pico 2 W biblioteką `pico_irremote` – kopią IRremoteESP8266 2.9.0 z yoRadio
z odbiorem na Pico (w oryginale timer końca odbioru był tylko dla ESP32/ESP8266; tu alarm sprzętowy Pico, zmiany
oznaczone `PICO` w `pico_irremote/src/IRrecv.cpp`, opis w `pico_irremote/README.md`). Oryginalne
`YORADIO_PICO2W/src/IRremoteESP8266` i wersja ESP32 bez zmian.

Ustawienia jak `core/controls.cpp` yoRadio: `IRrecv irrecv(IR_PIN, 128, 80, true)`, `setUnknownThreshold(12)`,
`setTolerance(35)` (domyślne `irtlp`), `enableIRIn()` w `setup()` – przerwanie pinu i alarm na rdzeniu 0.

## Podłączenie

Moduł VS1838 (z diodą na płytce), ten sam co w yoRadio ESP32:

| VS1838 | Pico 2 W | Nóżka |
|---|---|---|
| OUT (S) | GP9 | 12 |
| GND (−) | GND | 13 |
| VCC (+) | 3V3 OUT (NIE 5 V) | 36 |

Pin GP9 to propozycja (inny nie był wybrany) – zmiana: `-DIR_PIN=…` w `platformio.ini`.

## Jak uruchomić

W katalogu `pico_tests/15_ir`:

```bash
pio run -t upload
```

```bash
pio device monitor
```

## Polecenia (wpisz i Enter)

| Polecenie | Działanie |
|---|---|
| `h` | pomoc |
| `s` | stan pinu (1 = spoczynek), tolerancja, liczniki (kody, powtórzenia, nieznane, przepełnienia) |
| `r` | surowe czasy impulsów wł./wył. |
| `t N` | tolerancja w % (yoRadio domyślnie 35; na stronie www yoRadio też do ustawienia) |

## Co wypisuje

`[IR] NEC          0x0000000000FF30CF  bity 32  nowy  (+1234 ms)` – protokół, wartość (taką zapisuje yoRadio przy
nauce kodów), liczba bitów, `nowy` / `POWTÓRZENIE` (trzymanie klawisza), czas od poprzedniego kodu.

## Co sprawdzić

1. `s` – pin w spoczynku = 1 (dioda modułu zapala się przy naciskaniu pilota).
2. Każdy klawisz krótko, kilka razy: ten sam protokół i ta sama wartość za każdym razem (pilot z zestawu Arduino
   zwykle NEC, 32 bity).
3. Klawisz przytrzymany: pierwszy kod `nowy`, potem `POWTÓRZENIE` co ok. 110 ms (głośność w yoRadio).
4. Brak `PRZEPEŁNIENIE BUFORA` i brak kodów `UNKNOWN` przy zwykłym naciskaniu (pojedyncze UNKNOWN przy krawędzi
   zasięgu są normalne).
5. Kilka klawiszy szybko po sobie – każdy rozpoznany.

Wynik: proszę o log (wystarczy kilka klawiszy, przytrzymanie i `s`).
