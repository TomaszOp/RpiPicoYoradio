// Etap 09: ustawienia (EEPROM yoRadio, 1024 B) w pamięci I2C 24LC128 zamiast we flash.
//
// W kodzie projektu „EEPROM” to picoEEPROM (pico_compat/src/eeprom_compat.h): przy begin() wykrywa pamięć I2C,
// przy pierwszym uruchomieniu kopiuje do niej ustawienia z flash, commit() zapisuje tylko zmienione strony.
// Ten test sprawdza: wykrycie, kopiowanie, zapis/odczyt, czas commit() i to, czy zapis NIE wyłącza przerwań
// (zapis do flash wyłącza je na obu rdzeniach na ok. 60 ms – porównanie komendą F).
//
// Komendy: s – skan I2C, i – informacje, d – podgląd danych, w – zmiana 1 bajtu + commit,
//          b – 20 x (zmiana 1 bajtu + commit), f – zmiana wszystkich 1024 B + commit, v – weryfikacja wzorcem
//          (odczyt bezpośrednio z pamięci I2C), F – to samo co w, ale w EEPROM flash (porównanie),
//          D – diagnostyka magistrali I2C (20 prób różnymi sposobami, 100/10/400 kHz),
//          x – skasowanie nagłówka w pamięci I2C (następny start = ponowne kopiowanie z flash), r – restart.
#include <Arduino.h>
#include <pico/time.h>

static const size_t EE_SIZE = 1024; // jak yoRadio: EEPROM.begin(EEPROM_SIZE = 1024)
static const int COUNTER_ADDR = 10; // licznik zapisów (sprawdzenie po restarcie)

// Czas z wyłączonymi przerwaniami: zegar sprzętowy co 1 ms, procedura w RAM zapisuje najdłuższy odstęp
// (jak w teście 07a). Zapis do flash: ok. 60 ms; zapis do pamięci I2C: powinno być ok. 1 ms (sam odstęp zegara).
static volatile uint32_t irqLastUs = 0, irqMaxGapUs = 0;
static repeating_timer_t irqTimer;
static bool __not_in_flash_func(irqProbe)(repeating_timer_t*) {
    uint32_t now = time_us_32();
    if (irqLastUs) {
        uint32_t g = now - irqLastUs;
        if (g > irqMaxGapUs) { irqMaxGapUs = g; }
    }
    irqLastUs = now;
    return true;
}

static void irqReset() {
    delay(5);
    irqMaxGapUs = 0;
}

static void irqReport(const char* what, uint32_t opUs) {
    delay(5);
    uint32_t blocked = irqMaxGapUs > 1000 ? irqMaxGapUs - 1000 : 0;
    Serial.printf("  %s: %lu.%03lu ms; przerwania wyłączone maks. %lu.%lu ms -> %s\n", what, (unsigned long)(opUs / 1000),
                  (unsigned long)(opUs % 1000), (unsigned long)(blocked / 1000), (unsigned long)(blocked % 1000 / 100),
                  blocked < 2000 ? "rdzenie NIE stały (OK)" : "rdzenie STAŁY (jak przy zapisie do flash)");
}

static void scanI2C() {
    EEPROMCompat::busBegin();
    Serial.printf("Skan I2C0 (SDA %d, SCL %d):", PICO_EEPROM_I2C_SDA, PICO_EEPROM_I2C_SCL);
    int n = 0;
    for (uint8_t a = 0x08; a < 0x78; a++) {
        Wire.beginTransmission(a);
        if (Wire.endTransmission() == 0) {
            Serial.printf(" 0x%02X", a);
            n++;
        }
    }
    Serial.printf("%s\n", n ? "" : " brak urządzeń – sprawdź połączenia i rezystory podciągające 4,7 kΩ");
}

static void info() {
    Serial.printf("Ustawienia: %s, %u B; pamięć I2C 0x%02X %s; licznik zapisów (bajt %d) = %u; ostatni commit %lu us, stron %lu, "
                  "błędów %lu%s\n",
                  EEPROM.backendName(), (unsigned)EEPROM.length(), PICO_EEPROM_I2C_ADDR,
                  EEPROMCompat::chipPresent() ? "odpowiada" : "NIE odpowiada", COUNTER_ADDR, EEPROM.read(COUNTER_ADDR),
                  (unsigned long)EEPROM.lastCommitUs(), (unsigned long)EEPROM.lastCommitPages(), (unsigned long)EEPROM.commitErrors(),
                  EEPROM.migrated() ? "; przy tym starcie skopiowano ustawienia z flash" : "");
}

static void dump() {
    Serial.println("Dane EEPROM (pierwsze 64 B):");
    for (int i = 0; i < 64; i++) {
        Serial.printf("%02X%s", EEPROM.read(i), (i % 16 == 15) ? "\n" : " ");
    }
    uint8_t h[16];
    if (EEPROM.backend() == EEPROMCompat::I2C && EEPROMCompat::chipRead(PICO_EEPROM_I2C_BASE, h, sizeof(h))) {
        Serial.print("Nagłówek w pamięci I2C: ");
        for (int i = 0; i < 16; i++) { Serial.printf("%02X ", h[i]); }
        Serial.println();
    }
}

static void writeOne() {
    EEPROM.write(COUNTER_ADDR, (uint8_t)(EEPROM.read(COUNTER_ADDR) + 1));
    irqReset();
    uint32_t t0 = micros();
    bool ok = EEPROM.commit();
    uint32_t t = micros() - t0;
    char what[96];
    snprintf(what, sizeof(what), "commit 1 B (%s, stron %lu)%s", EEPROM.backendName(), (unsigned long)EEPROM.lastCommitPages(),
             ok ? "" : " BŁĄD");
    irqReport(what, t);
    Serial.printf("  licznik = %u (po restarcie ma zostać ta wartość)\n", EEPROM.read(COUNTER_ADDR));
}

static void bench() {
    uint32_t sum = 0, mx = 0, mn = 0xFFFFFFFF;
    irqReset();
    for (int i = 0; i < 20; i++) {
        EEPROM.write(COUNTER_ADDR, (uint8_t)(EEPROM.read(COUNTER_ADDR) + 1));
        uint32_t t0 = micros();
        EEPROM.commit();
        uint32_t t = micros() - t0;
        sum += t;
        if (t > mx) { mx = t; }
        if (t < mn) { mn = t; }
    }
    Serial.printf("  20 x commit 1 B: średnio %lu us, min %lu us, maks %lu us\n", (unsigned long)(sum / 20), (unsigned long)mn,
                  (unsigned long)mx);
    irqReport("cała seria", sum);
}

static void full() {
    for (size_t i = 0; i < EEPROM.length(); i++) {
        if ((int)i != COUNTER_ADDR) { EEPROM.write(i, (uint8_t)(EEPROM.read(i) ^ 0x5A)); }
    }
    irqReset();
    uint32_t t0 = micros();
    bool ok = EEPROM.commit();
    uint32_t t = micros() - t0;
    char what[80];
    snprintf(what, sizeof(what), "commit %u B (stron %lu)%s", (unsigned)EEPROM.length(), (unsigned long)EEPROM.lastCommitPages(),
             ok ? "" : " BŁĄD");
    irqReport(what, t);
    Serial.println("  (dane odwrócone XOR 0x5A – drugie f przywraca oryginał)");
}

static void verify() {
    if (EEPROM.backend() != EEPROMCompat::I2C) {
        Serial.println("  v: tylko dla pamięci I2C");
        return;
    }
    static uint8_t orig[EE_SIZE], back[EE_SIZE];
    size_t n = min(EEPROM.length(), sizeof(orig));
    memcpy(orig, EEPROM.getConstDataPtr(), n);
    for (size_t i = 0; i < n; i++) { EEPROM.write(i, (uint8_t)(i * 7 + 13)); }
    bool wr = EEPROM.commit();
    memset(back, 0, sizeof(back));
    bool rd = EEPROMCompat::chipRead(PICO_EEPROM_I2C_BASE + 16, back, n);
    uint32_t rdErr = EEPROMCompat::lastError();
    size_t bad = 0;
    for (size_t i = 0; i < n; i++) {
        if (back[i] != (uint8_t)(i * 7 + 13)) { bad++; }
    }
    for (size_t i = 0; i < n; i++) { EEPROM.write(i, orig[i]); }
    EEPROM.commit();
    Serial.printf("  weryfikacja wzorcem %u B: %s (%u błędnych bajtów; zapis %s, odczyt %s, kod %lu); oryginalne dane przywrócone\n",
                  (unsigned)n, rd && wr && bad == 0 ? "OK" : "BŁĄD", (unsigned)bad, wr ? "OK" : "BŁĄD", rd ? "OK" : "BŁĄD",
                  (unsigned long)rdErr);
    if (bad) {
        Serial.print("  pierwsze 16 B odczytane: ");
        for (int i = 0; i < 16; i++) { Serial.printf("%02X ", back[i]); }
        Serial.print("\n  oczekiwane:              ");
        for (int i = 0; i < 16; i++) { Serial.printf("%02X ", (uint8_t)(i * 7 + 13)); }
        Serial.println();
    }
}

// Diagnostyka magistrali (D): to samo zapytanie wiele razy, różnymi sposobami i z różną prędkością.
// Kody endTransmission: 0 OK, 2 brak ACK adresu (kość nie odpowiada), 3 brak ACK danych, 4 inny błąd, 5 limit czasu.
static void busDiag() {
    EEPROMCompat::busBegin();
    const uint32_t clocks[] = {100000, 10000, 400000};
    for (uint32_t clk : clocks) {
        Wire.setClock(clk);
        int probeOk = 0, wrCodes[6] = {0}, rdOk = 0;
        for (int i = 0; i < 20; i++) {
            Wire.beginTransmission(PICO_EEPROM_I2C_ADDR); // pusty zapis = programowe sprawdzenie (arduino-pico)
            if (Wire.endTransmission() == 0) { probeOk++; }
            Wire.beginTransmission(PICO_EEPROM_I2C_ADDR); // sprzętowo: adres 0x0000 (2 B)
            Wire.write((uint8_t)0);
            Wire.write((uint8_t)0);
            uint8_t e = Wire.endTransmission();
            wrCodes[e < 6 ? e : 4]++;
            if (e == 0 && Wire.requestFrom((uint8_t)PICO_EEPROM_I2C_ADDR, (size_t)1) == 1) {
                Wire.read();
                rdOk++;
            }
            delay(2);
        }
        Serial.printf("  %6lu Hz: sprawdzenie programowe %d/20; zapis adresu sprzętowo: OK %d, brak ACK adresu %d, brak ACK danych %d, "
                      "inny %d, limit czasu %d; odczyt 1 B OK %d/20\n",
                      (unsigned long)clk, probeOk, wrCodes[0], wrCodes[2], wrCodes[3], wrCodes[4], wrCodes[5], rdOk);
    }
    Wire.setClock(PICO_EEPROM_I2C_CLOCK);
    pinMode(PICO_EEPROM_I2C_SDA, INPUT); // podgląd poziomów bez podciągania wewnętrznego
    pinMode(PICO_EEPROM_I2C_SCL, INPUT);
    delay(1);
    int sda = digitalRead(PICO_EEPROM_I2C_SDA), scl = digitalRead(PICO_EEPROM_I2C_SCL);
    gpio_set_function(PICO_EEPROM_I2C_SDA, GPIO_FUNC_I2C);
    gpio_set_function(PICO_EEPROM_I2C_SCL, GPIO_FUNC_I2C);
    Serial.printf("  linie bez podciągania wewnętrznego: SDA=%d SCL=%d (1 = zewnętrzne rezystory działają, 0 = brak/przerwa)\n", sda, scl);
}

#undef EEPROM // dalej: EEPROM = oryginalna EEPROM z arduino-pico (flash), do porównania
static void flashCompare() {
    if (picoEEPROM.backend() == EEPROMCompat::FLASH) {
        Serial.println("  F: ustawienia i tak są we flash – użyj w");
        return;
    }
    EEPROM.begin(EE_SIZE);
    EEPROM.write(COUNTER_ADDR, (uint8_t)(EEPROM.read(COUNTER_ADDR) + 1));
    irqReset();
    uint32_t t0 = micros();
    EEPROM.commit();
    uint32_t t = micros() - t0;
    irqReport("PORÓWNANIE: commit 1 B we FLASH", t);
    EEPROM.end();
}
#define EEPROM picoEEPROM

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 15000) { delay(10); }
    Serial.println("\n=== Etap 09: ustawienia w pamięci EEPROM I2C (24LC128) ===");
    Serial.printf("Kompilacja: %s %s | pico_compat %s | arduino-pico %s\n", __DATE__, __TIME__, picoCompatBuildStamp(),
                  ARDUINO_PICO_VERSION_STR);
    add_repeating_timer_us(-1000, irqProbe, nullptr, &irqTimer);
    scanI2C();
    uint32_t tb = millis();
    EEPROM.begin(EE_SIZE); // jak main.cpp yoRadio
    Serial.printf("EEPROM.begin(%u): %lu ms\n", (unsigned)EE_SIZE, (unsigned long)(millis() - tb));
    info();
    Serial.println("Komendy: s i d w b f v F x r D");
}

void loop() {
    if (!Serial.available()) {
        delay(10);
        return;
    }
    int c = Serial.read();
    switch (c) {
        case 's': scanI2C(); break;
        case 'i': info(); break;
        case 'd': dump(); break;
        case 'w': writeOne(); break;
        case 'b': bench(); break;
        case 'f': full(); break;
        case 'v': verify(); break;
        case 'F': flashCompare(); break;
        case 'D': busDiag(); break;
        case 'x': {
            uint8_t ff[16];
            memset(ff, 0xFF, sizeof(ff));
            bool ok = EEPROMCompat::chipWrite(PICO_EEPROM_I2C_BASE, ff, sizeof(ff));
            Serial.printf("  nagłówek skasowany: %s – po restarcie (r) ustawienia zostaną ponownie skopiowane z flash\n", ok ? "OK" : "BŁĄD");
            break;
        }
        case 'r': rp2040.reboot(); break;
        default: break;
    }
}
