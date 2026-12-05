# Analiza: Preferences / NVS (oraz EEPROM konfiguracji)

Data: 2026-11-27. Analiza tylko na odczyt.

**Źródła:**

- kod yoRadio z `YORADIO_ESP32-S3-Touch-LCD-1.54`,
- zainstalowany arduino-pico 6.1.0 (`libraries/EEPROM`, `libraries/LittleFS`, `lib/rp2350/memmap_default.ld`),
- platforma `~/.platformio/platforms/raspberrypi` (`builder/main.py`).

**Klasyfikacja:**

| Klasa | Znaczenie |
|---|---|
| **OK** | identyczne, działa bez zmian |
| **MAP** | prosty `#define` lub funkcja inline |
| **WRAP** | wymaga kodu |
| **STUB** | atrapa |
| **BRAK** | brak odpowiednika |

## 1. Gdzie yoRadio używa Preferences

- Jedyne miejsce to `src/core/presets.cpp` (ekran presetów/ulubionych: 6 banków po 8 slotów, edytowalne etykiety FAV).
- W pozostałym kodzie (core, displays, network, main.cpp) Preferences nie występuje.
- Nie ma też żadnych wywołań `nvs_*` z ESP-IDF, ani w yoRadio, ani w zachowywanych bibliotekach (audioI2S,
  AsyncWebServer/AsyncTCP, async-mqtt-client, yoEncoder, OneButton).

**Ważne:** cała treść `presets.cpp` jest w bloku `#if (DSP_WIDTH == 480) && (DSP_HEIGHT == 320)` (linie 16–1077),
czyli kompiluje się tylko dla ekranów 480x320 (ILI9488/ST7796).

- Przy obecnym ekranie ST7789 240x240 kod Preferences **w ogóle się nie kompiluje**.
- Mimo to `#include <Preferences.h>` (linia 7) stoi **przed** tym `#if`, więc nagłówek musi istnieć, żeby kod się skompilował.
- Funkcji `presets_*` nie wywołuje żaden inny plik: komentarz w `presets.h` mówi o `touchscreen.cpp`,
  ale grep nie znajduje tam wywołań. Ekran presetów jest więc w tej wersji niepodłączony.

### 1.1 Wywoływane metody

| Metoda (sygnatura ESP32 Preferences) | Miejsca (presets.cpp) | Klasa na Pico |
|---|---|---|
| `bool begin(const char* name, bool readOnly=false)` | 118 (`"presets"`, false); 200 (lokalny obiekt, `"presets"`, false) | WRAP |
| `void end()` | 217 | WRAP |
| `bool isKey(const char* key)` | 180, 186, 341 | WRAP |
| `size_t getString(const char* key, char* value, size_t maxLen)` | 181, 187, 342 | WRAP |
| `String getString(const char* key, String defaultValue)` | 208, 209 | WRAP |
| `size_t putString(const char* key, const char* value)` | 983, 985 | WRAP |
| `size_t putString(const char* key, String value)` | 355 | WRAP |
| `uint16_t getUShort(const char* key, uint16_t defaultValue=0)` | 192, 210 | WRAP |
| `size_t putUShort(const char* key, uint16_t value)` | 995, 1041 | WRAP |
| `size_t putUChar(const char* key, uint8_t value)` | 360 | WRAP |
| `bool remove(const char* key)` | 214, 1057, 1059, 1061 | WRAP |

**Nieużywane:** `clear`, `getBytes`/`putBytes`, `freeEntries`, `getUChar` (zapisany `fav_sel` nie jest nigdzie odczytywany),
typy `Int`/`Long`/`Float`/`Bool`.

### 1.2 Przestrzeń nazw, klucze, rozmiary

- **Przestrzeń nazw:** jedna, `"presets"`.
- **Klucze:**

  | Klucz | Typ | Znaczenie |
  |---|---|---|
  | `p<slot>_name`, `p<slot>_url`, `p<slot>_id` | | bank 0, slot 0–7 |
  | `b<bank>_p<slot>_name`, `b<bank>_p<slot>_url`, `b<bank>_p<slot>_id` | | banki 1–5 |
  | `fav<n>_label` | String, ≤ 64 znaki | etykieta FAV |
  | `fav_sel` | UChar | wybrany bank |

  Najdłuższy klucz (`b5_p7_name`) ma 10 znaków, mieści się w limicie NVS (15).
- **Rozmiary:**
  - nazwa ≤ 63 B (bufor 64),
  - URL ≤ 255 B (bufor 256),
  - id 2 B,
  - etykieta ≤ 64 B.
- **Maksymalnie:** 6 × 8 × (64 + 256 + 2) + 6 × 65 + 1 ≈ **15,9 KB** danych.
  W praktyce znacznie mniej, bo zapisywane są tylko wypełnione sloty.

### 1.3 Częstotliwość zapisów

Zapis następuje tylko przy akcjach użytkownika:

- zapis presetu (długie przytrzymanie 2 s),
- usunięcie presetu (5 s),
- zmiana etykiety FAV,
- zmiana banku (`putUChar fav_sel`),
- jednorazowa poprawka id w `presets_play` (linia 1041),
- `sanitizePresets` przy wczytaniu banku (`remove` tylko dla „duchów”).

**Zużycie flash jest więc pomijalne.**

## 2. Główna konfiguracja: EEPROM (dla kontekstu i ryzyk)

- **Interfejs:** `config.store` (struct) jest zapisywany przez `EEPROM` z Arduino.
  - `EEPROM.begin(EEPROM_SIZE=1024)` w main.cpp:84.
  - Konfiguracja od adresu 500 (`EEPROM_START`), kody IR od 0, blok 2 od 10.
  - Funkcje `saveValue()` / `eepromWrite()` w config.h.
  - Na ESP32 EEPROM jest emulowane na NVS, które ma rozkładanie zapisów (wear leveling).
- **Liczba zapisów:** około 140 wywołań `saveValue` (config.cpp 95, commandhandler 29, player 5, netserver 4…).
  **Domyślnie każde z nich robi `EEPROM.commit()`.**
- **Zapisy w trakcie słuchania:**
  - głośność: `saveVolume()` 3 s po ostatniej zmianie (player.cpp:334),
  - ostatnia stacja przy każdej zmianie stacji (`lastStation`, `lastPlayedSource`, `play_mode`),
  - ton i balans.

**EEPROM w arduino-pico 6.1.0** (`libraries/EEPROM/src/EEPROM.cpp`): API identyczne
(`begin/read/write/put/get/commit`), więc klasa **OK**. Różnice w działaniu:

- **Rozmiar:** maksymalnie **4096 B**. Rozmiar jest zaokrąglany do 256 B. 1024 B od yoRadio się mieści.
- **Położenie:** ostatni sektor 4 KB flasha. Układ flasha (`builder/main.py`): `[program][LittleFS][EEPROM 4 KB]`.
- **Brak rozkładania zapisów:** każdy `commit()` kasuje i programuje **ten sam** sektor 4 KB.
  Wytrzymałość flasha to około 100 tys. cykli. Przy około 50 zmianach stacji/głośności dziennie daje to kilka lat,
  przy intensywnym użyciu mniej.
- **`commit()` wstrzymuje drugi rdzeń** (`rp2040.idleOtherCore()`) na czas kasowania i programowania
  (kasowanie 4 KB to typowo dziesiątki ms). W tym czasie nie działa nic z flasha, także dekoder na drugim rdzeniu.
  Bufor I2S DMA (około 185 ms w obecnej konfiguracji) powinien to przetrwać, **ale trzeba to sprawdzić**,
  szczególnie przy zmianie stacji.

## 3. Co oferuje arduino-pico 6.1.0

| Mechanizm | Dostępność | Uwagi |
|---|---|---|
| EEPROM (emulacja) | jest | Jak w rozdziale 2: 4 KB, ostatni sektor, bez rozkładania zapisów. |
| LittleFS | jest (`libraries/LittleFS`) | Ma rozkładanie zapisów i odporność na zanik zasilania. Rozmiar ustawia się w `board_build.filesystem_size`, a obszar leży przed EEPROM. |
| Preferences | **brak** | Biblioteki dla RP2040/RP2350 z API ESP32 nie ma w frameworku. Zewnętrznych portów nie sprawdzałem (sieć nieużywana). Własny wrapper jest prosty. |
| pico-sdk `flash_range_*` | jest | Za niski poziom jak na tę potrzebę. |

## 4. Proponowany wrapper: `pico_compat/Preferences.h` (+ `Preferences.cpp`)

Klasa `Preferences` o interfejsie ESP32, przechowywana w **LittleFS**:

- **Jeden plik na przestrzeń nazw:** `/nvs/<namespace>.kv` (np. `/nvs/presets.kv`).
- **Format pliku:** prosta lista rekordów `[typ:1][dł. klucza:1][klucz][dł. wartości:2][wartość]`.
- **`begin(ns, readOnly)`:** montuje LittleFS (jeśli trzeba) i wczytuje cały plik do pamięci
  (`std::map<String, Entry>`). Przy obecnych danych to maksymalnie około 16 KB, a w PSRAM bez problemu.
- **`put*` / `remove`:** zmieniają wpis w pamięci i od razu zapisują plik atomowo.
  Zapis idzie do `/nvs/<ns>.tmp`, a potem `LittleFS.rename(tmp, kv)`, więc zanik zasilania nie psuje danych.
  Opcjonalnie zapis opóźniony do `end()`; nie jest potrzebny przy tak rzadkich zapisach.
- **`get*`:** czytają z pamięci i przy braku klucza zwracają wartość domyślną.
  - `getString(key, char*, maxLen)` zachowuje się jak na ESP32: zwraca długość i kopiuje z terminatorem.
  - `getString(key, String def)` zwraca `String`.
- **Kontrola typów jak w NVS:** `getUShort` na kluczu zapisanym jako String zwraca wartość domyślną.
- **Ochrona wątków:** mutex FreeRTOS w obiekcie, bo dostęp może przyjść z `loop` (dotyk) i z zadań.
- **Zakres implementacji:**
  - metody z tabeli 1.1,
  - typy: `UChar`, `UShort`, `Int`, `UInt`, `Bool`, `String`,
  - `clear()`, `freeEntries()` (przybliżone).

  Pozostałe typy (`Float`, `Bytes`, `Long64`) można dodać tym samym schematem, gdy okażą się potrzebne.

**Klasyfikacja po wdrożeniu:** wszystkie metody z 1.1 to WRAP, zrealizowany jednym wrapperem.
Rdzeń yoRadio (`presets.cpp`) **bez zmian**.

**Wpływ na układ flasha:**

- Plik presetów (maksymalnie około 16 KB) trafia do LittleFS. Dochodzi do plików WWW (`data/www`)
  i `playlist.csv`, które i tak są w LittleFS (osobna analiza FS).
- Trzeba to uwzględnić przy ustalaniu `filesystem_size` (zapas około 64 KB na `/nvs`).
- Wrapper nie dotyka obszaru EEPROM, który leży w osobnym sektorze na końcu flasha.

## 5. Decyzje (zatwierdzone 2026-11-27, zgodnie z rekomendacjami)

- [x] **Zakres:** pełny wrapper `Preferences` (metody z 1.1 i typy podstawowe).
- [x] **Backend:** LittleFS, plik `/nvs/<ns>.kv` na przestrzeń nazw, cała przestrzeń w RAM, zapis atomowy (tmp + rename).
- [x] **Moment zapisu:** natychmiast przy każdym `put`/`remove`.
- [x] **EEPROM głównej konfiguracji:** zostaje EEPROM z arduino-pico, bez zmian w rdzeniu. Wpływ `commit()` na audio
  sprawdzamy w testach, a przeniesienie na LittleFS rozważymy tylko w razie problemów.
- [x] **Rezerwa w LittleFS na `/nvs`:** 64 KB, do uwzględnienia w analizie FS.
