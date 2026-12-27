# Etap 13c: diagnostyka karty SD, która się nie montuje

## Cel

Znaleźć przyczynę, gdy karta (np. stara 2 GB) nie działa w radiu ani w teście 13, a na ESP32 działa.
Program **tylko czyta**, nic nie zapisuje na karcie. Wi-Fi i dźwięk nie są używane.

**Wynik pierwszej wersji (2026-12-27, stara karta 2 GB):** własny odczyt pojedynczych bloków (CMD17) działa przy 20/10/4 MHz,
blok 512 B, FAT32 poprawny. SdFat pada zawsze na `SD_CARD_ERROR_CMD12` (dane 0x1F), bo nawet jeden sektor czyta przez
CMD18 i kończy poleceniem „stop” CMD12, na które ta karta odpowiada inaczej.

**Obecna wersja** ma w `platformio.ini` flagę `-DENABLE_DEDICATED_SPI=0` (jeden sektor = CMD17, bez „stop”) i próbę odczytu
pliku. Porcje od 1024 B SdFat nadal czyta przez CMD18 + CMD12, dlatego próba porównuje małe i duże porcje.
Radio i test 13 tej flagi nie mają.

## Podłączenie

Jak test 13: moduł microSD na SPI1 – SCK GP10 (nóżka 14), MOSI GP11 (15), MISO GP12 (16), CS GP13 (17), VCC 3V3 (36), GND.

## Jak uruchomić

W katalogu `pico_tests/13c_sd_diag`:

```bash
pio run -t upload
```

```bash
pio device monitor
```

Badanie rusza samo po otwarciu monitora. `m` i Enter powtarza je (np. po zmianie karty).

## Co wypisuje

| Część | Zawartość |
|---|---|
| `SdFat z ENABLE_DEDICATED_SPI=0` przy 20, 10 i 4 MHz | czas i kod błędu startu karty i montowania, typ karty; po błędzie montowania druga próba po CMD16 |
| `Próba odczytu pliku` | pierwszy MP3 od 1 MB z `/music` albo `/` (inaczej największy plik), do 1 MB, porcjami 512, 4096 i 32768 B: szybkość, kod błędu, zgodność danych |
| `Własny start karty` | odpowiedzi na CMD0, CMD8, ACMD41, CMD58; CSD (READ_BL_LEN = rozmiar bloku, pojemność), CID (producent, nazwa) |
| `Własny odczyt` przy 20, 10 i 4 MHz | odczyt sektora 0 bez CMD16 i po CMD16, rozmiar bloku poznany po sumie kontrolnej |
| tabela partycji | typ, znacznik, początek i rozmiar partycji, rodzaj FAT i klaster partycji 1 (albo karta bez partycji) |
| `=== WNIOSEK` | najbardziej prawdopodobna przyczyna w jednej linii |

Numer seryjny karty nie jest wypisywany.

## Jak czytać wynik

| Wynik | Znaczenie |
|---|---|
| porcje 512 B OK, a 4096/32768 B BŁĄD | flaga pomaga, ale radio musi czytać po 512 B |
| wszystkie porcje OK, dane zgodne | wystarczy sama flaga |
| „SdFat po CMD16 512: … montowanie OK” | przyczyna to rozmiar bloku, do poprawienia w programie radia |
| „Sektor 0 bez CMD16: OK, blok 1024 B” | karta sama ustawia blok 1024 B |
| montowanie OK tylko przy 10 lub 4 MHz | za szybko dla tej karty lub przewodów |
| odczyty OK, a partycja 1 pusta lub „to nie jest początek FAT” | podział karty albo format |
| CMD0 `0xFF` | karta nie odpowiada: przewody, CS, zasilanie, styk |
| CMD0 `0x00` | linia MISO stale 0 |
| „BŁĄD sumy kontrolnej” | przekłamania: przewody, masa, zasilanie |

Do porównania warto uruchomić test także z nową, działającą kartą.
