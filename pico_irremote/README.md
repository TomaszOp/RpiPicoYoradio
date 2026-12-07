# pico_irremote

Kopia biblioteki **IRremoteESP8266 2.9.0** (<https://github.com/crankyoldgit/IRremoteESP8266>, autorzy: David Conran
i współautorzy, na podstawie IRremote Kena Shirriffa; licencja **LGPL-2.1**) w takiej postaci, w jakiej jest
w yoRadio (`YORADIO_PICO2W/src/IRremoteESP8266`, identyczna z wersją ESP32), z odbiorem IR na Raspberry Pi Pico /
Pico 2 (arduino-pico). Oryginały w yoRadio (ESP32 i `YORADIO_PICO2W/src`) nie są zmieniane.

## Zmiany (tylko `src/IRrecv.cpp`, oznaczone `PICO`, gałąź `ARDUINO_ARCH_RP2040`)

Biblioteka odbiera kod tak: przerwanie na każde zbocze sygnału z odbiornika mierzy czasy impulsów, a timer kończy
odbiór po `timeout` ms ciszy. Timer był tylko dla ESP32/ESP8266 – na Pico odbiór nigdy by się nie kończył.

- alarm sprzętowy Pico (`hardware_alarm_claim_unused`, `hardware_alarm_set_callback`) zajmowany w `enableIRIn()`,
  zwalniany w `disableIRIn()`; przerwanie alarmu na rdzeniu, który wywołał `enableIRIn()` (yoRadio: rdzeń 0),
- `gpio_intr()`: na każde zbocze `hardware_alarm_set_target(…, timeout)` (odpowiednik `timerWrite(timer, 0)` ESP32),
- `read_timeout()` dla Pico: koniec odbioru z wyłączonymi przerwaniami (zamiast `portMUX` ESP32),
- `ESP.restart()` przy braku pamięci → `rp2040.reboot()`.

API, protokoły i wartości kodów bez zmian – kody zapisane w yoRadio ESP32 pasują.

Test: `pico_tests/15_ir`.
