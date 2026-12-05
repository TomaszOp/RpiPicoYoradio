# Etap 06: Wi-Fi + czas (Raspberry Pi Pico 2 W)

## Cel

Sprawdzić warstwę zgodności `wifi_compat` z `pico_compat`. Daje ona kodowi yoRadio interfejs Wi-Fi i czasu z ESP32
(ustalenia: `projekt.md`, „Wi-Fi i czas”; szczegóły: `analiza_wifi_czas.md`):

- `WiFi.begin` nie blokuje (jak na ESP32), `WiFi.reconnect()` = rozłączenie + ponowne `begin`,
- `WiFi.setSleep(false)` → `noLowPowerMode()`,
- `WiFi.onEvent(…, ARDUINO_EVENT_WIFI_STA_GOT_IP / _DISCONNECTED)` – zdarzenia emulowane zadaniem FreeRTOS
  (co 500 ms, rdzeń 1, niski priorytet); przy braku sieci DISCONNECTED powtarza się co 10 s jak na ESP32,
- `WIFI_AUTH_OPEN`, skanowanie, tryb AP (`softAP`),
- `configTime(gmt, dst, serwer1, serwer2)` jak na ESP32 (strefa stała z offsetów) i `getLocalTime`,
- kod kraju CYW43: Polska (`-DWIFICC=CYW43_COUNTRY_POLAND`).

Test wywołuje te funkcje tak jak yoRadio (`core/network.cpp`, `config.cpp`, `telnet.cpp`, `timekeeper.cpp`).

## Sprzęt

Sam Raspberry Pi Pico 2 W na USB, bez dodatkowych połączeń. Feather RP2350 nie ma Wi-Fi.

## Jak uruchomić

W katalogu `pico_tests/06_wifi_time`:

1. Pierwsze wgranie: przytrzymaj **BOOTSEL** na Pico 2 W i podłącz USB (pojawi się dysk RP2350), potem:

   ```bash
   pio run -t upload
   ```

   Następne wgrania działają bez BOOTSEL.

2. Monitor:

   ```bash
   pio device monitor
   ```

3. Dane sieci: plik `src/secrets.h` (w `.gitignore`, wzór `src/secrets.h.example`) z `WIFI_SSID` i `WIFI_PASS`.
   Po starcie program sam łączy się z tą siecią (jak komenda `c`). Hasło nie jest wypisywane na konsoli.

   Bez pliku albo dla innej sieci: `s`, potem SSID i hasło (Enter po każdym). Taki zapis (Preferences na płytce)
   zastępuje `secrets.h`; puste SSID w `s` usuwa zapis i przywraca dane z `secrets.h`.

## Komendy

| Klawisz | Działanie |
|---|---|
| `s` | podaj SSID i hasło ręcznie (zastępuje `secrets.h`; puste SSID = powrót do `secrets.h`) |
| `c` | połącz jak yoRadio (`disconnect`, `mode(OFF)`, `mode(STA)`, `begin`, czekanie do 20 s) |
| `i` | stan, SSID, IP, maska, brama, DNS, RSSI, MAC, kanał, nazwa hosta, liczniki zdarzeń |
| `x` | zerwij połączenie jak przy utracie sieci – oczekiwane zdarzenia DISCONNECTED → reconnect → GOT_IP |
| `n` | skanowanie sieci (`*` = sieć z hasłem) |
| `t` | czas jak yoRadio: `configTime(3600, 0, pool.ntp.org, time.google.com)` + `getLocalTime` |
| `z` | czas ze strefą Polski z czasem letnim (`CET-1CEST,M3.5.0,M10.5.0/3`) |
| `a` | tryb AP „yoRadioAP-test” (hasło 12345987, IP 192.168.4.1); ponownie `a` = powrót do STA |
| `h` | HTTP GET do example.com z zadania na rdzeniu 0, potem z zadania na rdzeniu 1 |
| `m` | pamięć (heap) |
| `k` | skasuj zapisaną sieć (Preferences), wróć do `secrets.h` |
| `r` | restart |

Przez 3 s po starcie: `k` kasuje zapisaną sieć, `p` pomija automatyczne łączenie (gdy łączenie się zawiesza).

Co 10 s linia `[stan]`: tryb, stan, IP, RSSI, liczniki zdarzeń, heap, czas.

## Co sprawdzić i oczekiwane wyniki

1. **Połączenie (`c`):** `begin() wrócił po` kilka ms (nie czeka na połączenie), potem `[OK] połączono`.
   Zanotuj heap przed Wi-Fi i po połączeniu (płytka bez PSRAM – ważne dla dalszych etapów).
2. **Informacje (`i`):** poprawne IP, brama, DNS, RSSI, MAC.
3. **Utrata sieci:**
   - `x`: `[zdarzenie DISCONNECTED] utrata połączenia…`, potem `[zdarzenie GOT_IP] … ponowne połączenie po … ms`;
   - wyłącz router (albo punkt dostępu w telefonie) na około 30 s: DISCONNECTED, co 10 s „kolejna próba”,
     a po włączeniu routera GOT_IP.
4. **Skan (`n`):** lista sieci z RSSI i kanałami (kanały 12–13 widoczne, jeśli są w okolicy – kod kraju PL).
5. **Czas (`t`, `z`):** `[OK] getLocalTime`, czas zgodny z zegarkiem: `t` – UTC+1 bez czasu letniego
   (tak działa yoRadio z `getTimezoneOffset() = 0`), `z` – czas polski (zimą CET, latem CEST).
6. **AP (`a`):** telefon widzi sieć „yoRadioAP-test” i łączy się (liczba stacji w `i`); potem `a` wraca do STA.
7. **HTTP (`h`):** dwie linie `[OK] HTTP GET … status 200` – z rdzenia 0 i z rdzenia 1.

## Kryterium zaliczenia

- zdarzenia DISCONNECTED i GOT_IP przy zerwaniu i powrocie sieci, ponowne połączenie bez restartu,
- poprawny czas lokalny po synchronizacji NTP,
- AP działa, skanowanie działa, HTTP działa z zadań na obu rdzeniach,
- heap po połączeniu zanotowany (budżet RAM dla Pico 2 W bez PSRAM).
