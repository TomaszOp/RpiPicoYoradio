/* myoptions.h – yoRadio na Raspberry Pi Pico 2 W (projekt.md, etap 11).
   Etap 11: WWW + radio + ustawienia; etap 12: ekran ILI9341; potem SD, enkoder, IR i dotyk. Przyciski, mDNS – później. */
#ifndef myoptions_h
#define myoptions_h

/* Język programu i imieniny */
#define L10N_LANGUAGE PL
#define NAMEDAYS_FILE PL

#define USE_BUILTIN_LED false
/* OTA: brak w wersji Pico (ustalenie 2026-11-27) */
#define USE_OTA false

/*----- Ekran (etap 12, 2026-11-30): ILI9341 320x240 SPI (projekt.md, „Mapa pinów”) -----*/
#define DSP_MODEL DSP_ILI9341
/* SPI0 – piny ustawiane przed SPI.begin() w src/pico/pico_board.cpp (yoradio_on_setup) */
#define TFT_SCK        18
#define TFT_MOSI       19
#define TFT_MISO       16 /* nieużywany przez ekran, potrzebny dla dotyku XPT2046 (T_DO) */
#define TFT_CS         17
#define TFT_DC         20
#define TFT_RST        21
/* Podświetlenie: GP0 (nóżka 1, róg przy USB). 2026-12-01: PWM na GP22 zawieszał układ Wi-Fi CYW43 (sieć audio stała
   w cyw43_wifi_get_pm, dźwięk cichł) i gasił obraz, nawet bez niczego podłączonego do GP22 – GP22 sąsiaduje
   z liniami CYW43 (GP23 WL_ON, GP24/25/29). GP0 jest daleko od CYW43, I2S (GP6–8) i I2C (GP4/5). */
/* 2026-12-05: moduł ILI9341 bez tranzystora na pinie LED – pin GPIO nie uciągnie podświetlenia (40–80 mA), a PWM
   zakłócał zasilanie (znikający obraz, Wi-Fi). Do czasu dodania tranzystora: LED modułu na stałe do 3V3, bez sterowania
   jasnością (255 = brak pinu). Po przeróbce: BRIGHTNESS_PIN 0 (GP0, nie GP22 – obok linii Wi-Fi CYW43). */
#define BRIGHTNESS_PIN 0 /* 2026-12-05: ściemnianie na GP0 (test 05b: obraz i ściemnianie OK) */
/* PICO (2026-12-01): podświetlenie bez PWM (tylko włącz/wyłącz) – przy PWM ekran traci obraz (problem sprzętowy:
   zasilanie / brak tranzystora na LED). Po poprawce sprzętu usunąć tę linię, wróci przyciemnianie. */
// #define BRIGHTNESS_ONOFF   /* tylko włącz/wyłącz (gdy BRIGHTNESS_PIN != 255) */
/* PICO (test 2026-12-01): jasność ze strony bez zapisu do pamięci ustawień (flash) – sprawdzenie, czy zapis do
   flash przy zmianie jasności psuje ekran. Jasność działa do restartu, po restarcie wraca zapisana. */
// #define PICO_BRIGHTNESS_NO_SAVE   /* test zakończony: zapis jasności nie był przyczyną */
/* PICO: opcjonalnie wolniejsze SPI ekranu i ograniczenie podświetlenia (próba 2026-12-01, wyłączone na życzenie):
   #define TFT_SPI_FREQ           12000000   // Hz; Adafruit_ILI9341 na RP2040 domyślnie 24 MHz
   #define BRIGHTNESS_MAX_PERCENT 50         // 100 % jasności w yoRadio = 50 % wypełnienia PWM */

/*----- Dotyk XPT2046 modułu ILI9341 (2026-12-27), włączany jak w oryginalnym yoRadio: linią TS_MODEL.
   Wyłączenie: // na początku linii TS_MODEL i ponowna kompilacja. Wspólne SPI0 z ekranem: T_CLK GP18, T_DIN GP19, T_DO GP16.
   Punkt po przekątnej = na stronie WWW przełączyć „Flip touch” (ma być ustawione tak samo jak „Flip screen”). -----*/
#define TS_MODEL TS_MODEL_XPT2046
#define TS_CS  15 /* T_CS */
#define TS_IRQ 14 /* T_IRQ: bez dotknięcia SPI nie jest używane; 255 = niepodłączony (odczyt co 20 ms) */
/* Kalibracja panelu (test 05, komenda t, 2026-11-28); pasuje do obu ustawień „Flip touch” */
#define TS_X_MIN 365
#define TS_X_MAX 3600
#define TS_Y_MIN 445
#define TS_Y_MAX 3785

/*----- I2S -> MAX98357A (projekt.md, „Mapa pinów”: LRC = BCLK+1) -----*/
#define I2S_DOUT 8
#define I2S_BCLK 6
#define I2S_LRC  7

/*----- Zegar mówiony (Google TTS): wyłączony -----*/
#define CLOCK_TTS_ENABLED          false
#define CLOCK_TTS_LANGUAGE         "PL"
#define CLOCK_TTS_INTERVAL_MINUTES 15

#define WEATHER_FMT_SHORT
#define VU_PEAK
#define DIRECT_CHANNEL_CHANGE
#define STATIONS_LIST_RETURN_TIME 3
#define PLAYLIST_SCROLL_MOVING_CURSOR
/*----- I2C (PICO): jedna magistrala I2C0 na GPIO4/5 – pamięć ustawień AT24C128 (0x50, pico_compat eeprom_compat).
   Dotyk (FT6X36/GT911/CST816) i RTC DS3231 muszą być na tych samych pinach: yoRadio woła Wire.begin(TS_SDA, TS_SCL).
   Domyślne TS_SDA 8 / TS_SCL 7 z options.h to piny I2S na Pico. -----*/
#define TS_SDA 4
#define TS_SCL 5
/* Pamięć ustawień AT24C128 (2026-12-27): te same piny co TS_SDA/TS_SCL, muszą należeć do I2C0.
   Do pico_compat przekazuje je src/pico/pico_board.cpp. */
#define PICO_EEPROM_I2C_SDA 4
#define PICO_EEPROM_I2C_SCL 5

/*----- Wi-Fi (PICO): limit łączenia 30 x 0,5 s = 15 s (domyślnie 16 = 8 s). CYW43 łączy się wolniej niż ESP32
   (ok. 7 s), po restarcie ze strony 8 s nie wystarczało i yoRadio przechodziło w tryb AP. -----*/
#define WIFI_ATTEMPTS 30

/*----- Serwer WWW (PICO, 2026-12-01): netserver.loop() tylko w loop() (opcja yoRadio). Bez tego wywołuje go też
   zadanie ekranu (DspTask, rdzeń 1) równolegle z loop() (rdzeń 0); ESPAsyncWebServer na RP2040 nie ma muteksów –
   ramki WebSocket się przeplatały: przeglądarka „Could not decode a text frame as UTF-8”, strona ustawień pusta. -----*/
#define NETSERVER_LOOP1

/*----- loop() podczas grania (PICO, 2026-12-23): 1 ms odpoczynku w każdym obiegu (opcja yoRadio, domyślnie 0).
   Przy 0 loop() kręci się bez przerwy na rdzeniu 0 i spowalnia oba rdzenie (prawdopodobnie wspólna pamięć podręczna
   flash). Pomiar [usage], Radio Tuba MP3 128k po http: audio 61 -> 49 %, rdzeń 0 bez loop() 50 -> 31 %. -----*/
#define PL_QUEUE_TICKS 1

/*----- Druga linia napisów, tytuł utworu (PICO, 2026-12-23): 1 = bez przewijania, długi tytuł jest ucięty (mniej pracy
   rdzenia 1). Zakomentowanie linii (//) przywraca przewijanie. Nazwa stacji i pierwsza linia przewijają się dalej. -----*/
#define TITLE2_NO_SCROLL 1

/*----- Karta SD (2026-12-05): zwykłe SPI1 – SCK GP10, MOSI GP11, MISO GP12, CS GP13. Piny SCK/MOSI/MISO muszą
   należeć do SPI1; do pico_compat przekazuje je src/pico/pico_board.cpp (2026-12-27, wcześniej platformio.ini).
   Moduł bez pinu wykrywania karty – obecność jak w wersji ESP32 (odczyt sektora, SDManager::cardPresent()). -----*/
#define SDC_CS 13
#define PICO_SD_SCK 10
#define PICO_SD_MOSI 11
#define PICO_SD_MISO 12

/*----- Enkoder KY-040 (2026-12-06): CLK GP26 (nóżka 31), DT GP27 (32), SW GP28 (34), zasilanie 3V3 (nie 5 V).
   Na Pico yoEncoder próbkowany timerem co 2 ms, odporny na drgania (src/yoEncoder/yoEncoder_pico.*, test
   pico_tests/14b_encoder_filtr) – KY-040 bez kondensatorów dawał w oryginale fałszywe kroki. 4 przejścia na ząbek
   (ENC_HALFQUARD false – domyślne, test 14). Przyspieszenie: strona www (encacc, domyślnie 200). -----*/
#define ENC_BTNL 26
#define ENC_BTNR 27
#define ENC_BTNB 28

/*----- Podczerwień (2026-12-07): odbiornik VS1838 (moduł z diodą) – OUT GP9 (nóżka 12), GND nóżka 13, VCC 3V3 (nie 5 V).
   Biblioteka pico_irremote (IRremoteESP8266 z alarmem sprzętowym Pico zamiast timera ESP32), test pico_tests/15_ir.
   Kody pilota: nauka na stronie www (ustawienia IR). -----*/
#define IR_PIN 9

/* Zatrzymanie i ponowny start strumienia, gdy bufor się opróżni (by Andrzej Jaroszuk) */
#define ENABLE_STALL_WATCHDOG

#endif
