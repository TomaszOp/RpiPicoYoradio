# Etap 09: ustawienia yoRadio w pamięci EEPROM I2C (24LC128)

## Cel

yoRadio zapisuje ustawienia (głośność, ostatnia stacja itd.) w obszarze EEPROM 1024 B. Na Pico EEPROM z arduino-pico
to sektor flash: każde `commit()` kasuje i zapisuje sektor, a oba rdzenie stoją ok. 60 ms. Nowa wersja `pico_compat`
(`src/eeprom_compat.*`) trzyma ustawienia w zewnętrznej pamięci I2C, jeśli jest podłączona:

- przy `EEPROM.begin()` sprawdza, czy pamięć odpowiada pod adresem 0x50,
- odpowiada: dane w RAM, `commit()` zapisuje do pamięci tylko zmienione strony (64 B), bez zatrzymywania rdzeni,
- nie odpowiada: ustawienia we flash jak dotąd,
- pierwsze uruchomienie z nową pamięcią: obecne ustawienia z flash są do niej kopiowane.

Stara wersja biblioteki (ustawienia tylko we flash): `pico_compat_flash` – używają jej YORADIO_PICO2W i testy 01–08.

## Podłączenie 24LC128 do Pico 2 W

| 24LC128 (DIP-8) | Pico 2 W |
|---|---|
| 1 A0, 2 A1, 3 A2 | GND (adres 0x50) |
| 4 VSS | GND |
| 5 SDA | GPIO4 (pin 6) |
| 6 SCL | GPIO5 (pin 7) |
| 7 WP | GND (zapis włączony) |
| 8 VCC | 3V3 OUT (pin 36) |

Rezystory 4,7 kΩ: SDA–3V3 i SCL–3V3 (na gotowym module zwykle są). Kondensator 100 nF przy VCC–GND.

## Jak uruchomić

W katalogu `pico_tests/09_eeprom_i2c`:

```bash
pio run -t upload
```

```bash
pio device monitor
```

## Komendy

| Klawisz | Działanie |
|---|---|
| `s` | skan I2C – powinien pokazać 0x50 |
| `i` | informacje: gdzie są ustawienia (EEPROM I2C / flash), licznik zapisów, ostatni commit |
| `d` | podgląd pierwszych 64 B ustawień i nagłówka w pamięci I2C |
| `w` | zmiana 1 bajtu (licznik) + `commit()`: czas i czy przerwania były wyłączone |
| `b` | 20 × (zmiana 1 bajtu + `commit()`): czas średni/min/maks |
| `f` | zmiana wszystkich 1024 B + `commit()` (drugie `f` przywraca dane) |
| `v` | weryfikacja: wzorzec zapisany, odczytany bezpośrednio z pamięci I2C, porównany; dane przywrócone |
| `F` | porównanie: ten sam zapis 1 B, ale we flash (oczekiwane: rdzenie stoją ok. 60 ms) |
| `x` | skasowanie nagłówka w pamięci I2C – po restarcie ponowne kopiowanie ustawień z flash |
| `r` | restart |

## Co sprawdzić

1. Start: skan pokazuje 0x50; linia `[pico_compat] EEPROM: ustawienia w pamięci I2C 0x50 …`.
   Za pierwszym razem także `… nowa pamięć I2C – skopiowano 1024 B ustawień z flash`.
2. `w`: kilka ms, „rdzenie NIE stały (OK)”. `F` dla porównania: ok. 60 ms, „rdzenie STAŁY”.
3. `b`, `f`, `v`: czasy i weryfikacja OK.
4. Kilka razy `w`, zanotuj licznik, `r` (restart) – po starcie `i` pokazuje ten sam licznik.
5. `x`, `r` – po starcie znów komunikat o skopiowaniu ustawień z flash.
6. Bez pamięci (odłączone SDA albo zasilanie kości): start z komunikatem `brak pamięci I2C … ustawienia we flash`,
   `w` działa jak dawniej (flash).

## Kryterium zaliczenia

- pamięć wykryta, kopiowanie z flash przy pierwszym starcie, dane zostają po restarcie,
- `commit()` bez wyłączania przerwań (rdzenie nie stoją), weryfikacja `v` OK,
- bez pamięci program działa na flash.
