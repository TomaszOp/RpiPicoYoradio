// Etap 05: nakładki SPI/Wire/ADC (pico_compat) + ekran ILI9341 (Adafruit) + dotyk XPT2046 na RP2350.
//
// Wzorce jak w yoRadio (konfiguracja DSP_ILI9341 + TS_MODEL_XPT2046, DSP_HSPI/TS_HSPI = false):
//  - piny SPI ustawiane przed begin() (w yoRadio: hak płytki yoradio_on_setup()),
//  - Adafruit_ILI9341(TFT_CS, TFT_DC, TFT_RST) na domyślnym obiekcie SPI,
//  - XPT2046_Touchscreen(TS_CS, TS_IRQ).begin() na tym samym SPI (osobny CS),
//  - Wire.begin(sda, scl) w stylu ESP32 (config.cpp) + skan I2C,
//  - analogRead 12-bit, podświetlenie przez analogWrite (PWM).
// Komendy w monitorze: r – restart, c – ponowny test kolorów/fps, s – skan I2C.
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>

#include "XPT2046_Touchscreen.h"
#include "hardware/spi.h"

#if defined(ARDUINO_ADAFRUIT_FEATHER_RP2350_HSTX)
#define TEST_BOARD_NAME "Adafruit Feather RP2350 HSTX (bez Wi-Fi)"
#elif defined(ARDUINO_RASPBERRY_PI_PICO_2W)
#define TEST_BOARD_NAME "Raspberry Pi Pico 2 W"
#else
#define TEST_BOARD_NAME "inna plytka RP2350"
#endif

static Adafruit_ILI9341 tft(TFT_CS, TFT_DC, TFT_RST); // jak displayILI9341.cpp bez DSP_HSPI
static XPT2046_Touchscreen ts(TS_CS, TS_IRQ);          // jak touchscreen.cpp bez TS_HSPI

static bool allOk = true;

static void check(const char* name, bool ok, const char* detail = "") {
    if (!ok) { allOk = false; }
    Serial.printf("[%s] %s %s\n", ok ? "OK  " : "BLAD", name, detail);
}

// Odpowiednik haka yoradio_on_setup() płytki Pico: piny SPI przed begin().
static void boardInit() {
    bool ok = pico_compat::spiSetPins(SPI, TFT_SCK, TFT_MISO, TFT_MOSI);
    char d[64];
    snprintf(d, sizeof(d), "(SCK %d, MOSI %d, MISO %d)", TFT_SCK, TFT_MOSI, TFT_MISO);
    check("piny SPI0 ustawione (dozwolone dla tej instancji SPI)", ok, d);
    pinMode(TFT_BL, OUTPUT);
    analogWrite(TFT_BL, 255);
}

static void testDisplay() {
    Serial.println("\n--- 1. Ekran ILI9341 przez Adafruit_GFX ---");
    // Odczyt rejestrów ILI9341 działa tylko przy wolnym zegarze (zapis do ~40 MHz, odczyt maks. ok. 6 MHz)
    // i tylko gdy moduł ma wyprowadzone SDO. Dlatego odczyt przy 4 MHz i wyłącznie informacyjnie.
    tft.begin(4000000);
    uint8_t mode = tft.readcommand8(ILI9341_RDMODE);
    uint8_t pixfmt = tft.readcommand8(ILI9341_RDPIXFMT);
    tft.begin(TFT_SPI_HZ);
    tft.setRotation(1); // 320x240 poziomo
    Serial.printf("ILI9341 (odczyt przy 4 MHz): RDMODE=0x%02X, RDPIXFMT=0x%02X (0x94 / 0x05, gdy SDO ekranu jest podłączone)\n", mode, pixfmt);
    Serial.printf("[%s] odczyt rejestru ekranu przez MISO (opcjonalne, nie wpływa na wynik)\n", pixfmt == 0x05 ? "OK  " : "INFO");
    check("rozmiar ekranu 320x240", tft.width() == 320 && tft.height() == 240);
}

static void testColorsFps() {
    Serial.println("\n--- 2. Kolory i szybkość (fillScreen) ---");
    const uint16_t colors[] = {ILI9341_RED, ILI9341_GREEN, ILI9341_BLUE, ILI9341_WHITE, ILI9341_BLACK};
    uint32_t t0 = millis();
    const int frames = 10;
    for (int i = 0; i < frames; i++) { tft.fillScreen(colors[i % 5]); }
    uint32_t dt = millis() - t0;
    char d[96];
    snprintf(d, sizeof(d), "(%d klatek w %lu ms = %.1f fps przy SPI %.1f MHz)", frames, (unsigned long)dt, dt ? frames * 1000.0f / dt : 0.0f,
             TFT_SPI_HZ / 1e6f);
    check("fillScreen 320x240", dt > 0, d);

    // Rzeczywisty zegar SPI (RP2350: dzielnik z clk_peri, więc np. 40 MHz -> 37,5 MHz)
    uint32_t realHz = spi_get_baudrate(spi0);
    Serial.printf("  zegar SPI0: żądany %.1f MHz, rzeczywisty %.2f MHz; teoretycznie %.1f fps dla 320x240x16 bit\n", TFT_SPI_HZ / 1e6f,
                  realHz / 1e6f, realHz / (320.0f * 240.0f * 16.0f));

    // Dla porównania: wypełnienie przez writePixels (blokowy zapis 16-bit). fillScreen w Adafruit_SPITFT na RP2040
    // wysyła piksel po pikselu (spi_write_blocking po 2 B), stąd mniejsza szybkość.
    static uint16_t line[320];
    t0 = millis();
    for (int f = 0; f < frames; f++) {
        for (int i = 0; i < 320; i++) { line[i] = colors[f % 5]; }
        tft.startWrite();
        tft.setAddrWindow(0, 0, 320, 240);
        for (int y = 0; y < 240; y++) { tft.writePixels(line, 320); }
        tft.endWrite();
    }
    uint32_t dt2 = millis() - t0;
    Serial.printf("  writePixels (blokowo): %d klatek w %lu ms = %.1f fps (informacyjnie: możliwy zysk po optymalizacji)\n", frames,
                  (unsigned long)dt2, dt2 ? frames * 1000.0f / dt2 : 0.0f);

    tft.fillScreen(ILI9341_BLACK);
    for (int i = 0; i < 8; i++) { tft.fillRect(i * 40, 0, 40, 40, tft.color565(i * 32, 255 - i * 32, 128)); }
    tft.setTextColor(ILI9341_WHITE);
    tft.setTextSize(2);
    tft.setCursor(8, 56);
    tft.print("yoRadio -> RP2350");
    tft.setTextSize(1);
    tft.setCursor(8, 82);
    tft.printf("%s", TEST_BOARD_NAME);
    tft.setCursor(8, 96);
    tft.printf("SPI %.1f MHz, %lu ms / 10 klatek", TFT_SPI_HZ / 1e6f, (unsigned long)dt);
    tft.setCursor(8, 112);
    tft.print("Dotknij ekranu: punkt + wspolrzedne w monitorze");
    tft.drawRect(0, 0, 320, 240, ILI9341_YELLOW);
}

static void testBacklight() {
    Serial.println("\n--- 3. Podświetlenie PWM (analogWrite) ---");
    for (int v = 255; v >= 16; v -= 8) {
        analogWrite(TFT_BL, v);
        delay(8);
    }
    for (int v = 16; v <= 255; v += 8) {
        analogWrite(TFT_BL, v);
        delay(8);
    }
    analogWrite(TFT_BL, 255);
    check("analogWrite na pinie podświetlenia (widoczne przyciemnienie i rozjaśnienie)", true);
}

// Test podświetlenia PWM na obrazie (2026-12-01/05: w yoRadio każda jasność < 100 % gasiła obraz ILI9341).
// Czerwony kwadrat, 3 s pełnego podświetlenia (bez PWM), potem stopniowe ściemnianie PWM 100 % -> 5 % i z powrotem.
// Obserwacja: czy czerwony kwadrat zostaje przez cały czas. Bez Wi-Fi – oddziela wpływ na ekran od wpływu na Wi-Fi.
static void testBacklightPwm(uint32_t hz) {
    Serial.printf("\n--- 7. Podświetlenie PWM %lu Hz z obrazem (czerwony kwadrat) ---\n", (unsigned long)hz);
    tft.fillScreen(ILI9341_BLACK);
    tft.fillRect(60, 40, 200, 160, ILI9341_RED);
    tft.setTextColor(ILI9341_WHITE, ILI9341_BLACK);
    tft.setTextSize(1);
    tft.setCursor(4, 4);
    tft.printf("Test PWM podswietlenia %lu Hz (GP%d)", (unsigned long)hz, TFT_BL);
    pinMode(TFT_BL, OUTPUT);
    digitalWrite(TFT_BL, HIGH); // pełne podświetlenie bez PWM
    Serial.println("  3 s: podświetlenie 100 % bez PWM (stały poziom)");
    delay(3000);
    analogWriteFreq(hz);
    Serial.println("  PWM: ściemnianie 100 % -> 5 % (co 5 %, 0,5 s) – patrz, czy czerwony kwadrat zostaje");
    for (int pct = 100; pct >= 5; pct -= 5) {
        analogWrite(TFT_BL, map(pct, 0, 100, 0, 255));
        Serial.printf("  [PWM] %3d %%\n", pct);
        delay(500);
    }
    Serial.println("  PWM 5 % przez 5 s");
    delay(5000);
    for (int pct = 5; pct <= 100; pct += 5) {
        analogWrite(TFT_BL, map(pct, 0, 100, 0, 255));
        delay(200);
    }
    pinMode(TFT_BL, OUTPUT);
    digitalWrite(TFT_BL, HIGH);
    Serial.println("  koniec: podświetlenie 100 % bez PWM. Czy czerwony kwadrat był widoczny przez cały czas? (zanotuj)");
    analogWriteFreq(1000); // domyślna częstotliwość arduino-pico
}

static void scanI2C() {
    int found = 0;
    for (uint8_t addr = 1; addr < 127; addr++) {
        Wire.beginTransmission(addr);
        if (Wire.endTransmission() == 0) {
            Serial.printf("  urządzenie I2C: 0x%02X\n", addr);
            found++;
        }
    }
    if (!found) { Serial.println("  brak urządzeń I2C (to poprawne, jeśli nic nie podłączono)"); }
}

static void testWire() {
    Serial.println("\n--- 4. Wire.begin(sda, scl) w stylu ESP32 + skan I2C ---");
    bool ok = Wire.begin(I2C_SDA, I2C_SCL); // w arduino-pico bez nakładki: begin(uint8_t) = tryb SLAVE
    Wire.setClock(400000);
    char d[48];
    snprintf(d, sizeof(d), "(SDA %d, SCL %d)", I2C_SDA, I2C_SCL);
    check("Wire.begin(sda, scl) – tryb master na podanych pinach", ok, d);
    uint32_t t0 = millis();
    scanI2C();
    snprintf(d, sizeof(d), "(skan 126 adresów w %lu ms)", (unsigned long)(millis() - t0));
    check("skan I2C zakończony (master działa, brak zawieszenia)", millis() - t0 < 2000, d);
}

static void testAdc() {
    Serial.println("\n--- 5. ADC 12-bit ---");
    uint32_t sum = 0, mx = 0;
    for (int i = 0; i < 16; i++) {
        uint32_t v = analogRead(ADC_PIN);
        sum += v;
        mx = v > mx ? v : mx;
    }
    char d[64];
    snprintf(d, sizeof(d), "(GPIO%d: średnio %lu, max %lu z 4095)", ADC_PIN, (unsigned long)(sum / 16), (unsigned long)mx);
    check("analogRead w zakresie 0..4095 (rozdzielczość 12 bitów)", mx <= 4095, d);
    Serial.println("  Wskazówka: pin podłączony do 3V3 powinien dać ok. 4095 (12 bit), a nie 1023 (10 bit).");
}

// Ekran z celami do dotknięcia: 4 rogi + środek. Dotyk rysuje duży punkt i mówi, który cel trafiono.
static const int TGT_X[5] = {20, 299, 299, 20, 160}, TGT_Y[5] = {20, 20, 219, 219, 120};
static bool tgtHit[5] = {false, false, false, false, false};

static int tgtNext = 0;      // numer celu do dotknięcia (kolejno 1..5)
// Przeliczanie dotyku dokładnie jak yoRadio (core/touchscreen.cpp, XPT2046):
//   ts.setRotation(config.store.fliptouch ? 3 : 1);
//   touchX = map(p.x, TS_X_MIN, TS_X_MAX, 0, _width);   (X_TOUCH_MIRRORING: map(..., _height, 0) – uwaga niżej)
//   touchY = map(p.y, TS_Y_MIN, TS_Y_MAX, 0, _height);  (Y_TOUCH_MIRRORING: map(..., _height, 0))
// Uwaga: w yoRadio przy X_TOUCH_MIRRORING jest _height zamiast _width (błąd w oryginale) – tutaj używamy _width.
#define YO_TS_X_MIN 400
#define YO_TS_X_MAX 3800
#define YO_TS_Y_MIN 260
#define YO_TS_Y_MAX 3800

struct TouchMode {
    const char* name;
    uint8_t rotation;
    bool mirrorX, mirrorY;
};
static const TouchMode TOUCH_MODES[] = {
    {"normalnie (fliptouch=0, rotation 1)", 1, false, false},
    {"fliptouch=1 (rotation 3, obrót 180°)", 3, false, false},
    {"X_TOUCH_MIRRORING", 1, true, false},
    {"Y_TOUCH_MIRRORING", 1, false, true},
    {"zamiana osi (rotation 0)", 0, false, false},
};
static const int TOUCH_MODE_COUNT = sizeof(TOUCH_MODES) / sizeof(TOUCH_MODES[0]);
static int touchMode = 0;

static void applyTouchMode(int m) {
    touchMode = m;
    ts.setRotation(TOUCH_MODES[m].rotation);
    Serial.printf("[INFO] orientacja dotyku: %s\n", TOUCH_MODES[m].name);
}

static void yoMapTouch(const TS_Point& p, int& x, int& y) {
    const TouchMode& m = TOUCH_MODES[touchMode];
    x = m.mirrorX ? map(p.x, YO_TS_X_MIN, YO_TS_X_MAX, 320, 0) : map(p.x, YO_TS_X_MIN, YO_TS_X_MAX, 0, 320);
    y = m.mirrorY ? map(p.y, YO_TS_Y_MIN, YO_TS_Y_MAX, 240, 0) : map(p.y, YO_TS_Y_MIN, YO_TS_Y_MAX, 0, 240);
    x = constrain(x, 0, 319);
    y = constrain(y, 0, 239);
}

// Przy pierwszym celu (lewy górny róg) rozpoznajemy orientację: punkt po przekątnej = fliptouch,
// tylko X lub tylko Y daleko = lustro tej osi. Zwraca true, jeśli zmieniono tryb.
static bool autoDetectOrientation(int x, int y) {
    if (tgtNext != 0) { return false; }
    bool farX = x > 160, farY = y > 120;
    int newMode = touchMode;
    if (farX && farY) {
        newMode = (touchMode == 1) ? 0 : 1;
    } else if (farX) {
        newMode = 2;
    } else if (farY) {
        newMode = 3;
    }
    if (newMode == touchMode) { return false; }
    applyTouchMode(newMode);
    Serial.println("       Wykryto automatycznie po pierwszym dotyku. Ustawienie dla yoRadio jest w podsumowaniu (komenda 'o' zmienia ręcznie).");
    return true;
}

static void drawTarget(int i, uint16_t color) {
    tft.drawCircle(TGT_X[i], TGT_Y[i], 12, color);
    tft.drawFastHLine(TGT_X[i] - 16, TGT_Y[i], 33, color);
    tft.drawFastVLine(TGT_X[i], TGT_Y[i] - 16, 33, color);
}

static void drawTouchPrompt() {
    tft.fillRect(40, 146, 240, 30, ILI9341_BLACK);
    tft.setTextColor(ILI9341_WHITE);
    tft.setTextSize(1);
    tft.setCursor(48, 150);
    if (tgtNext < 5) {
        tft.printf("TEST DOTYKU: dotknij czerwonego celu %d z 5", tgtNext + 1);
    } else {
        tft.print("TEST DOTYKU: wszystkie cele trafione - OK");
    }
    tft.setCursor(48, 164);
    tft.print("(rysikiem lub paznokciem, ekran rezystancyjny)");
}

// Cele pokazywane kolejno: aktualny czerwony, trafione zielone, pozostałe szare.
static void drawTargets() {
    tft.fillScreen(ILI9341_BLACK);
    tgtNext = 0;
    for (int i = 0; i < 5; i++) {
        tgtHit[i] = false;
        drawTarget(i, i == 0 ? ILI9341_RED : ILI9341_DARKGREY);
    }
    drawTouchPrompt();
}

static void testTouchInit() {
    Serial.println("\n--- 6. Dotyk XPT2046 na wspólnym SPI ---");
    check("ts.begin() (SPI.begin() na tych samych pinach co ekran)", ts.begin());
    applyTouchMode(0);
    drawTargets();
    Serial.println("  Na ekranie jest 5 celów (4 rogi + środek). Dotykaj kolejno tego, który jest CZERWONY:");
    Serial.println("  po trafieniu robi się zielony, a czerwony staje się następny. W miejscu dotyku pojawia się punkt.");
}

// Kalibracja: dotknij 4 rogów, program poda surowe min/max do porównania z TS_X_MIN/MAX, TS_Y_MIN/MAX z yoRadio
static void calibrateTouch() {
    Serial.println("\n--- Kalibracja dotyku: dotknij kolejno 4 rogów (lewy górny, prawy górny, prawy dolny, lewy dolny) ---");
    const int cx[4] = {10, 309, 309, 10}, cy[4] = {10, 10, 229, 229};
    int minX = 4095, maxX = 0, minY = 4095, maxY = 0;
    int rx[4], ry[4];
    for (int c = 0; c < 4; c++) {
        tft.fillScreen(ILI9341_BLACK);
        tft.drawCircle(cx[c], cy[c], 8, ILI9341_YELLOW);
        tft.fillCircle(cx[c], cy[c], 3, ILI9341_RED);
        tft.setCursor(80, 116);
        tft.setTextColor(ILI9341_WHITE);
        tft.printf("Dotknij rogu %d z 4", c + 1);
        while (!ts.touched()) { delay(10); }
        long sx = 0, sy = 0;
        int n = 0;
        while (ts.touched() && n < 20) {
            TS_Point p = ts.getPoint();
            if (p.z > 400) {
                sx += p.x;
                sy += p.y;
                n++;
            }
            delay(10);
        }
        if (n == 0) { n = 1; }
        int x = sx / n, y = sy / n;
        Serial.printf("  róg %d: surowe x=%d y=%d\n", c + 1, x, y);
        rx[c] = x;
        ry[c] = y;
        minX = min(minX, x);
        maxX = max(maxX, x);
        minY = min(minY, y);
        maxY = max(maxY, y);
        while (ts.touched()) { delay(10); }
        delay(300);
    }
    Serial.printf("Wynik: x %d..%d, y %d..%d (rogi ekranu przesunięte o ok. 10 px od krawędzi)\n", minX, maxX, minY, maxY);
    // Ekstrapolacja do krawędzi ekranu (cele w x=10/309, y=10/229; yoRadio mapuje na 0..320 i 0..240)
    float xl = (rx[0] + rx[3]) / 2.0f, xr = (rx[1] + rx[2]) / 2.0f, yt = (ry[0] + ry[1]) / 2.0f, yb = (ry[2] + ry[3]) / 2.0f;
    float sx = (xr - xl) / (309 - 10), sy = (yb - yt) / (229 - 10);
    int tsXmin = (int)(xl - 10 * sx), tsXmax = (int)(xl + (320 - 10) * sx);
    int tsYmin = (int)(yt - 10 * sy), tsYmax = (int)(yt + (240 - 10) * sy);
    Serial.printf("Do myoptions.h (krawędzie ekranu): #define TS_X_MIN %d / TS_X_MAX %d / TS_Y_MIN %d / TS_Y_MAX %d\n", tsXmin, tsXmax, tsYmin,
                  tsYmax);
    Serial.println("yoRadio (touchscreen.cpp) domyślnie: TS_X_MIN 400, TS_X_MAX 3800, TS_Y_MIN 260, TS_Y_MAX 3800");
    Serial.println("Jeśli wartości wyraźnie się różnią, wpisz je w myoptions.h (TS_X_MIN itd.) projektu łączącego.");
    tft.fillScreen(ILI9341_BLACK);
    tft.setCursor(8, 116);
    tft.printf("x %d..%d  y %d..%d", minX, maxX, minY, maxY);
}

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 15000) { delay(10); }
    Serial.println("\n=== Etap 05: SPI/Wire/ADC + ILI9341 + XPT2046 (yoRadio -> RP2350) ===");
    Serial.printf("Plytka (wg kompilacji): %s\n", TEST_BOARD_NAME);
    Serial.printf("Piny: TFT SCK %d MOSI %d MISO %d CS %d DC %d RST %d BL %d | TS CS %d IRQ %d | I2C %d/%d | ADC %d\n", TFT_SCK, TFT_MOSI, TFT_MISO,
                  TFT_CS, TFT_DC, TFT_RST, TFT_BL, TS_CS, TS_IRQ, I2C_SDA, I2C_SCL, ADC_PIN);

    boardInit();
    testDisplay();
    testColorsFps();
    testBacklight();
    testWire();
    testAdc();
    testTouchInit();
    // Test 7 (2026-12-05): podświetlenie PWM z obrazem – 1 kHz (domyślne arduino-pico, jak w yoRadio), potem 25 kHz
    testBacklightPwm(1000);
    testBacklightPwm(25000);
    drawTargets(); // z powrotem ekran dotyku

    Serial.printf("\nWYNIK ETAPU 05 (część automatyczna): %s\n", allOk ? "ZALICZONY" : "NIEZALICZONY");
    Serial.println("Sprawdź też wzrokowo: kolory, napisy, przyciemnianie, punkty przy dotyku.");
    Serial.println("Komendy: 'r' = restart, 'c' = test kolorów/fps, 's' = skan I2C, 't' = kalibracja dotyku (4 rogi), 'd' = cele dotyku,\n          'o' = następna orientacja dotyku, 'n' = pomiń cel,\n          'p' / 'q' = test podświetlenia PWM 1 kHz / 25 kHz z czerwonym kwadratem.");
}

void loop() {
    static uint32_t lastTouch = 0;
    if (ts.touched() && millis() - lastTouch > 50) {
        lastTouch = millis();
        TS_Point p = ts.getPoint();
        // Przybliżona kalibracja (surowe 200..3900 -> ekran); dokładną robi yoRadio
        int x, y;
        yoMapTouch(p, x, y);
        if (autoDetectOrientation(x, y)) {
            // Biblioteka XPT2046 zwraca odczyt z pamięci podręcznej przez kilka ms (MSEC_THRESHOLD),
            // więc przed ponownym odczytem w nowej orientacji trzeba chwilę odczekać.
            delay(10);
            p = ts.getPoint();
            yoMapTouch(p, x, y);
        }
        Serial.printf("dotyk: surowe x=%d y=%d z=%d -> ekran %d,%d\n", p.x, p.y, p.z, x, y);
        tft.fillCircle(x, y, 6, ILI9341_MAGENTA);
        if (tgtNext < 5 && abs(x - TGT_X[tgtNext]) < 30 && abs(y - TGT_Y[tgtNext]) < 30) {
            int hit = tgtNext;
            tgtHit[hit] = true;
            tft.fillCircle(TGT_X[hit], TGT_Y[hit], 10, ILI9341_GREEN);
            tgtNext++;
            if (tgtNext < 5) { drawTarget(tgtNext, ILI9341_RED); }
            drawTouchPrompt();
            Serial.printf("[OK  ] trafiony cel %d (%d/5)%s\n", hit + 1, tgtNext, tgtNext == 5 ? " - wszystkie cele trafione, dotyk działa" : "");
            if (tgtNext == 5) {
                Serial.printf("       Ustawienie dla yoRadio: %s\n", TOUCH_MODES[touchMode].name);
            }
        } else if (tgtNext < 5) {
            Serial.printf("       poza celem (cel %d jest w punkcie %d,%d)\n", tgtNext + 1, TGT_X[tgtNext], TGT_Y[tgtNext]);
        }
    }
    if (Serial.available()) {
        int ch = Serial.read();
        if (ch == 'r' || ch == 'R') {
            Serial.println("ESP.restart() ...");
            delay(100);
            ESP.restart();
        } else if (ch == 'c' || ch == 'C') {
            testColorsFps();
        } else if (ch == 'p' || ch == 'P') {
            testBacklightPwm(1000);
            drawTargets();
        } else if (ch == 'q' || ch == 'Q') {
            testBacklightPwm(25000);
            drawTargets();
        } else if (ch == 's' || ch == 'S') {
            scanI2C();
        } else if (ch == 't' || ch == 'T') {
            calibrateTouch();
        } else if (ch == 'd' || ch == 'D') {
            drawTargets();
        } else if (ch == 'o' || ch == 'O') {
            applyTouchMode((touchMode + 1) % TOUCH_MODE_COUNT);
            drawTargets();
        } else if (ch == 'n' || ch == 'N') {
            if (tgtNext < 5) {
                Serial.printf("[----] cel %d pominięty\n", tgtNext + 1);
                drawTarget(tgtNext, ILI9341_DARKGREY);
                tgtNext++;
                if (tgtNext < 5) { drawTarget(tgtNext, ILI9341_RED); }
                drawTouchPrompt();
            }
        }
    }
    delay(5);
}
