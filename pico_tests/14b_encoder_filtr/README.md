# Etap 14b: enkoder KY-040 z filtrem programowym

## Cel

Test 14 (yoEncoder z yoRadio, przerwania CHANGE) pokazał bardzo duże drgania styków KY-040: 500–5600 przerwań na
ruch przy 30–50 prawdziwych przejściach, zgubione przejścia i – przez przyspieszenie – skoki po kilkadziesiąt kroków.
Kondensatorów nie ma, więc tu filtr programowy: `src/picoEncoder.*` z API jak yoEncoder (żeby dało się go potem
podstawić w yoRadio).

Jak działa:
- piny CLK i DT odczytywane co 2 ms z timera sprzętowego (`add_repeating_timer_us`) zamiast przerwań CHANGE –
  drgania krótsze niż okres próbkowania w ogóle nie są widoczne (2026-12-06: przy 1 ms fałszywe kroki, przy 2 ms
  poprawnie – 2 ms jest domyślne),
- tablica stanów: poprawne przejście ±1, niedozwolone (obie linie naraz) liczone i pomijane,
- ząbek liczy się dopiero w spoczynku (A=1 B=1), gdy w cyklu było co najmniej 2 przejścia w jedną stronę
  (pełny cykl = 4); drganie wokół spoczynku jest odrzucane,
- przyspieszenie liczone od prawdziwych ząbków (czas między ząbkami), ten sam współczynnik co w yoRadio (`a N`),
- `encoderChanged()` liczy kroki bez zawijania: na granicy pozycji 0/254 delta jest ±1 na ząbek (yoEncoder dawał ±2).

Przycisk SW jak w teście 14 (kopia OneButton z yoRadio, klik 300 ms, długie 500 ms). Test 14 i YORADIO_PICO2W bez zmian.

## Podłączenie

Jak test 14: CLK → GP26 (nóżka 31), DT → GP27 (32), SW → GP28 (34), + → 3V3 OUT (36, NIE 5 V), GND → 33.

## Jak uruchomić

W katalogu `pico_tests/14b_encoder_filtr`:

```bash
pio run -t upload
```

```bash
pio device monitor
```

Wariant z próbkowaniem co 1 ms (do porównania): `pio run -e pico2w_1ms -t upload`.

## Polecenia (wpisz i Enter)

| Polecenie | Działanie |
|---|---|
| `h` | pomoc |
| `s` | stan pinów, rdzeń timera, liczniki (ząbki, przejścia, niedozwolone, odrzucone drgania, kroki z przyspieszenia – z ułamkami) |
| `r` | zerowanie liczników |
| `a N` | przyspieszenie (0 = wyłączone, yoRadio domyślnie 200) |

## Co wypisuje

- `[ENC] delta +1 -> głośność sym. 51` – to, co dostałoby yoRadio (obrót = głośność),
- po zatrzymaniu (300 ms): `[ENC] ruch: ząbki … | kroki … (z przyspieszenia …) | przejścia …, niedozwolone …,
  odrzucone drgania … | spoczynek A=… B=…`,
- `[SW] klik / podwójny klik / długie …` z liczbą zboczy na SW.

## Co sprawdzić

1. `s` – rdzeń timera 0, spoczynek A=1 B=1.
2. `a 0` (bez przyspieszenia): po jednym ząbku w prawo i w lewo – zawsze `delta +1` / `-1`, `ząbki ±1`.
3. `a 0`: wolno i szybko po 10 ząbków (licz kliknięcia) – `ząbki` = liczba kliknięć, kroki = ząbki, brak kroków w złą
   stronę. `odrzucone drgania` i `niedozwolone` mogą być > 0 – ważne, żeby ząbki się zgadzały.
4. `a 200` (jak yoRadio), potem np. `a 50` / `a 100`: szybkie kręcenie daje więcej kroków niż ząbków, ale bez skoków
   po kilkadziesiąt i bez kroków w złą stronę – wybierz wygodną wartość (później ustawienie na stronie www yoRadio).
5. Bardzo szybkie kręcenie: czy ząbki nie giną (jeśli dużo `niedozwolone` i za mało ząbków – zgłoś).
6. Przycisk: klik, podwójny klik, długie – każde raz.

Wynik: proszę o log z punktów 2–6.
