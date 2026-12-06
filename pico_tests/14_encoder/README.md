# Etap 14: enkoder KY-040

## Cel

Sprawdzić na Pico 2 W obsługę enkodera z yoRadio, zanim zostanie włączona w YORADIO_PICO2W. W `src/` są kopie
`yoEncoder` i `OneButton` z YORADIO_PICO2W (bez zmian), a `main.cpp` ustawia je tak jak `core/controls.cpp`:

- `yoEncoder(ENC_BTNL, ENC_BTNR, ENCODER_STEPS, ENC_INTERNALPULLUP)`, przerwanie CHANGE na CLK i DT,
- `setBoundaries(0, 254, true)` i przyspieszenie 200 (domyślne `encacc` yoRadio),
- odczyt `encoderChanged()` w `loop()` do `int8_t` (jak `encodersLoop`),
- przycisk: `OneButton(ENC_BTNB, true, ENC_INTERNALPULLUP)`, klik po 300 ms, długie po 500 ms (jak yoRadio).

Brakujące rzeczy z ESP32 (`portMUX_TYPE`, `portENTER_CRITICAL_ISR`, `IRAM_ATTR`, `esp_log.h`) daje pico_compat.
Przerwania są dołączane w `setup()`, czyli na rdzeniu 0 (jak `initControls()` w yoRadio); test wypisuje rdzeń.
Piny mają podciąganie w górę (INPUT_PULLUP) – bez podciągania w dół (erratum RP2350-E9).

Sprawdzenie yoRadio (2026-12-06): YORADIO_PICO2W kompiluje się z `ENC_BTNL=26 ENC_BTNR=27 ENC_BTNB=28` podanymi tylko
w poleceniu kompilacji – bez zmian w rdzeniu i w `myoptions.h`.

## Podłączenie

| KY-040 | Pico 2 W | Nóżka |
|---|---|---|
| CLK | GP26 | 31 |
| DT | GP27 | 32 |
| SW | GP28 | 34 |
| + | 3V3 OUT (NIE 5 V) | 36 |
| GND | GND | 33 |

## Jak uruchomić

W katalogu `pico_tests/14_encoder`:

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
| `s` | stan pinów (A, B, SW), liczniki przerwań, rdzeń przerwań, pozycja i głośność symulowana |
| `r` | zerowanie liczników |
| `a N` | przyspieszenie (0 = wyłączone, yoRadio domyślnie 200) |
| `t` | ślad przerwań wł./wył. – każde przerwanie: czas od poprzedniego i stan A/B |

## Co wypisuje

- `[ENC] delta +1 -> głośność sym. 51` – to, co dostaje yoRadio w `encodersLoop()` (obrót = głośność),
- po zatrzymaniu pokrętła (300 ms): `[ENC] ruch: kroki … | przejścia … (pełne cykle …) | przerwań …, bez zmiany …,
  niedozwolonych … | spoczynek A=… B=…`,
- `[SW] klik / podwójny klik / długie – początek / koniec` z liczbą zboczy na pinie SW (drgania styku).

## Przebieg testu

1. Start: `s` – w spoczynku A=1, B=1 (lub A=0, B=0), SW=1 (puszczony). Rdzeń przerwań 0.
2. **Jeden ząbek** w prawo, potem w lewo (kilka razy): ma być `delta +1` / `delta -1` i `kroki +1` / `-1` w podsumowaniu.
   - **przejścia ±4** na ząbek i ten sam stan spoczynkowy za każdym razem → `ENC_HALFQUARD false` (domyślnie) jest dobre,
   - **przejścia ±2** na ząbek, a stan spoczynkowy zmienia się co ząbek (11 → 00 → 11) → wtedy wychodzi pół kroku
     na ząbek; wgraj `pio run -e pico2w_half -t upload` (`ENC_HALFQUARD true`) i powtórz.
   - kierunek odwrotny (prawo = minus) → zamienimy CLK i DT (piny w myoptions.h albo przewody).
3. **Wolne kręcenie** kilku ząbków: liczba kroków = liczba ząbków; `niedozwolonych` powinno być 0.
4. **Szybkie kręcenie**: kroki większe niż ząbki (to przyspieszenie, jak w yoRadio). `a 0` wyłącza przyspieszenie –
   wtedy znów kroki = ząbki; `niedozwolonych` > 0 oznacza zgubione przejścia.
5. **Drgania**: `bez zmiany` > 0 to krótkie drgania styku – tabela przejść je odrzuca, ważne, żeby kroki się zgadzały.
   W razie wątpliwości `t` pokazuje każde przerwanie z czasem (µs).
6. **Przycisk**: klik, podwójny klik, długie przytrzymanie – każde rozpoznane raz. Zboczy SW więcej niż 2 na klik
   = drgania (OneButton je odfiltrowuje, ważne, żeby nie było podwójnych zdarzeń).
7. Przejście przez granicę pozycji 0/254 (zawijanie jak w yoRadio): przy kręceniu w lewo od 0 zobacz, czy `delta`
   nie przeskakuje (np. `-2` zamiast `-1`) – to zachowanie kodu yoRadio, sprawdzamy dla informacji.

Wynik: proszę o log z punktów 2–7.
