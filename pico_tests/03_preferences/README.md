# Etap 03: Preferences (na LittleFS)

## Cel

Sprawdzić wrapper `pico_compat/src/Preferences.h/.cpp`, czyli API biblioteki Preferences z arduino-esp32 (NVS)
zrealizowane na LittleFS zgodnie z `analiza_preferences.md`:

- jedna przestrzeń nazw = plik `/nvs/<nazwa>.kv`,
- dane w RAM; kilka obiektów z tą samą nazwą współdzieli dane (jak NVS),
- zapis od razu przy `put*`/`remove`/`clear`, atomowo (plik tymczasowy + `rename`),
- typy jak w NVS (odczyt innym typem zwraca wartość domyślną),
- limity 15 znaków dla nazwy przestrzeni i klucza,
- `readOnly` blokuje zapis,
- bezpieczne z wielu zadań i obu rdzeni (wspólna blokada LittleFS: `fs_lock.h`).

System plików LittleFS ma w tym teście 1 MB (`board_build.filesystem_size = 1m`), co obejmuje rezerwę 64 KB na `/nvs`.

## Sprzęt

Adafruit Feather RP2350 HSTX z PSRAM (domyślne środowisko `feather_rp2350_psram`) albo Pico 2 W (`-e pico2w`).
Nic nie trzeba podłączać.

## Jak uruchomić

W katalogu `pico_tests/03_preferences`:

```bash
pio run -t upload
```

```bash
pio device monitor
```

Jeśli wgrywanie się nie uda: BOOT + RESET i ponów komendę (albo skopiuj `.pio/build/<env>/firmware.uf2` na dysk `RP2350`).

## Co sprawdza test

0. Trwałość: licznik startów w przestrzeni `boot` i znacznik `start-N` z poprzedniego startu.
1. Wszystkie typy: Char … ULong64, Float, Double, Bool, `getType()`, wartości domyślne, plik `/nvs/ytest.kv`.
2. Napisy (`char*` i `String`, polskie znaki), za mały bufor, pusty napis, `putBytes`/`getBytes`/`getBytesLength`.
3. `isKey`/`remove`/`clear`, odczyt innym typem, zastąpienie typu, limity 15/16 znaków, `readOnly`, izolacja dwóch przestrzeni.
4. Wzorzec z `presets.cpp`:
   - przestrzeń `presets`, klucze `p<slot>_name/url/id`, `b<bank>_p<slot>_…`, `fav0_label`, `fav_sel`,
   - drugi obiekt na tę samą przestrzeń usuwa klucz, a zmiana jest widoczna w pierwszym,
   - czas jednego zapisu (ms).
5. Równoległe zapisy z zadań na dwóch rdzeniach i ponowny odczyt z pliku.

Komendy w monitorze:

- `r`: `ESP.restart()`. Po ponownym otwarciu monitora licznik startów ma być o 1 większy, a test 0 ma pokazać `[OK]`
  dla danych z poprzedniego startu.
- `f`: czyści dane testowe; następny start zaczyna od licznika 1.

## Oczekiwany wynik

- Wszystkie linie `[OK  ]` i `WYNIK ETAPU 03: ZALICZONY`.
- Linia `>>> LICZNIK STARTÓW: N`. Po `r` i ponownym otwarciu monitora: `N+1` oraz
  `[OK  ] dane z poprzedniego startu odczytane po restarcie`.
- W teście 4 średni czas zapisu (informacyjnie: zapis do flash wstrzymuje drugi rdzeń, ważne dla audio).

## Kryterium zaliczenia

- Wszystkie sprawdzenia `OK`.
- Licznik startów rośnie o 1 przy każdym `r`, a dane z poprzedniego startu są poprawne.
- Dane zostają także po odłączeniu i ponownym podłączeniu zasilania (licznik rośnie dalej).
