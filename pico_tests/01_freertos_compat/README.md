# Etap 01: freertos_compat

## Cel

Sprawdzić, że API FreeRTOS w wersji ESP-IDF, którego używa rdzeń yoRadio, działa na Pico 2 W
(arduino-pico 6.1.0 + FreeRTOS SMP) przez warstwę `pico_compat/src/freertos_compat.h`:

- `xTaskCreatePinnedToCore()` → `xTaskCreateAffinitySet()`:
  - mapowanie rdzeni `YO_CORE_MAP` (ESP0 → Pico1, ESP1 → Pico0),
  - stos z bajtów na słowa,
  - obcięcie priorytetu.
- Kolejki, mutexy, timer programowy, `vTaskDelay`.
- `portMUX_TYPE`, `portENTER_CRITICAL(&mux)` i `portENTER_CRITICAL_ISR(&mux)` (sygnatura ESP, jak w yoEncoder).
- `xPortGetCoreID()`, `IRAM_ATTR`.

## Sprzęt

Raspberry Pi Pico 2 W i kabel USB. Nic więcej nie trzeba podłączać.
Test przerwania używa GPIO15 jako wyjścia i źródła przerwania jednocześnie (bez kabla).
Inny pin: `-DTEST_ISR_PIN=nn` w `build_flags`.

## Płytka testowa: Adafruit Feather RP2350 HSTX z 8 MB PSRAM (bez Wi-Fi)

Środowisko `feather_rp2350_psram`:

- Płytka `adafruit_feather_rp2350_hstx` z arduino-pico.
- **PSRAM CS = GPIO8** (zdefiniowane w wariancie płytki), rozmiar PSRAM wykrywany przy starcie.
- LED: GPIO7, NeoPixel: GPIO21.

Wgrywanie przez USB:

```bash
pio run -e feather_rp2350_psram -t upload
```

```bash
pio device monitor
```

Jeśli wgrywanie się nie uda: przytrzymaj **BOOT**, naciśnij **RESET**, puść BOOT (płytka zgłosi się jako dysk
`RP2350`) i ponów komendę albo skopiuj `.pio/build/feather_rp2350_psram/firmware.uf2` na ten dysk.

Domyślne środowisko (`pio run` bez `-e`, także przycisk Upload w VS Code) to **`feather_rp2350_psram`**.
Dla Pico 2 W użyj `-e pico2w` albo zmień `default_envs = pico2w` w `platformio.ini`.

Na Featherze test przerwania używa **GPIO6** (pin D6 na złączu): do D6 nic nie może być podłączone.
Ten test nie korzysta z Wi-Fi, więc wynik na Featherze jest równoważny wynikowi na Pico 2 W.

## Jak uruchomić (Pico 2 W)

```bash
pio run -e pico2w -t upload
```

```bash
pio device monitor
```

(Albo wgrać `.pio/build/pico2w/firmware.uf2` przez BOOTSEL.)

## Oczekiwany wynik

Po zakończeniu wszystkich testów (zwykle kilka sekund, najpóźniej po 30 s) pojawia się podsumowanie.
Baner pokazuje płytkę, dla której program skompilowano (np. „Adafruit Feather RP2350 HSTX (bez Wi-Fi)”).
Test przerwania (5) uruchamia się jako ostatni:

```
[OK  ] 1. Mapowanie rdzeni: DspTask ESP0->Pico1 (...)  EspCore1 ESP1->Pico0 (...)
[OK  ] 2. Kolejka: odebrano 2000/2000, peek zgodny 2000, bledy 0
[OK  ] 3. Mutex miedzy rdzeniami: licznik 40000 (oczekiwane 40000)
[OK  ] 4. Timer programowy: wywolany po ~2000 ms (albo „NIE wywolany” przy błędzie)
[OK  ] 5. Przerwanie GPIOnn (attach w setup, Pico 0): A bez sekcji 500/500, B z portENTER_CRITICAL_ISR 500/500
       Puls rdzenia 1 (prio 6): rośnie
[OK  ] 6. Zadanie prio 2 z ESP core 0 (Pico 1) mimo pracujacej loop(): N biegow
       Info: zadanie prio 2 jawnie na Pico 0 (obok loop() prio 4): 0 biegow -> zaglodzone
WYNIK ETAPU 01: ZALICZONY
```

Linia „Info” pokazuje, że zadanie o niskim priorytecie na rdzeniu 0 jest zagłodzone przez `loop()`.
To nie jest błąd, tylko potwierdzenie, dlaczego mapowanie rdzeni jest potrzebne.

Potem co 30 s pojawia się linia stabilności (liczba biegów rośnie, „zly rdzen” = 0, heap stały).

## Test przerwania (punkt 5)

- Tak jak w yoRadio (yoEncoder), `attachInterrupt()` jest wołane z `setup()`, czyli na rdzeniu `loop()` (Pico 0).
- Zbocza generuje zadanie (pin jest wyjściem z włączonym buforem wejściowym).
- Fazy testu:
  - **A**: ISR bez sekcji krytycznej,
  - **B**: ISR z `portENTER_CRITICAL_ISR(&mux)`.
- W trakcie testu co 1 s pojawia się linia `[ISR] faza ..., wyslane ..., A=..., B=..., puls rdz.1 ...`.
- „Puls rdzenia 1” to licznik zadania o wysokim priorytecie na Pico 1:
  - jeśli przestaje rosnąć, rdzeń 1 stanął całkowicie (panika/HardFault),
  - jeśli rośnie, a zadania o niższym priorytecie stoją, to zadania są zablokowane.
- Faza diagnostyczna **C** (`-DTEST_ISR_ATTACH_CORE1=1`): `attachInterrupt()` z zadania na Pico 1, czyli przypadek z pierwszych
  testów sprzętowych, po którym rdzeń 1 przestawał działać. Domyślnie wyłączona.

## Kryterium zaliczenia

- Wszystkie punkty 1–6 mają `OK`.
- Każde zadanie działa na rdzeniu wynikającym z mapowania (licznik „zly rdzen” = 0).
- Zapas stosu > 0. Przy 4096 B (1024 słowa) powinien zostać wyraźny zapas.
- Program działa stabilnie około 10 min: linie stabilności bez zawieszeń i bez spadku heapu.
