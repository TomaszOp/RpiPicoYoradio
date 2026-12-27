// Etap 13c: diagnostyka karty SD, której radio ani test 13 nie montują (np. stara karta 2 GB działająca na ESP32).
//
// Dla 20, 10 i 4 MHz:
//   1. SdFat z flagą ENABLE_DEDICATED_SPI=0 (pojedynczy sektor przez CMD17; radio jej nie ma): start karty, montowanie,
//      czas i kod błędu,
//   2. to samo po poleceniu CMD16 (blok 512 B) – biblioteka SD na ESP32 je wysyła, SdFat nie,
//   3. własny odczyt bez SdFat (sd_diag.h): odpowiedzi karty, rozmiar bloku z sumy kontrolnej, CSD, CID, partycje.
// Potem próba odczytu jednego pliku porcjami 512, 4096 i 32768 B: szybkość, kod błędu, zgodność danych.
// Program tylko czyta, nic nie zapisuje na karcie.
//
// Polecenie: m (i Enter) – powtórz badanie
#include <Arduino.h>
#include <SPI.h>
#include <SdFat.h>
#include <stdarg.h>

#include "sd_diag.h"

struct PicoBus : sddiag::Bus {
    uint32_t hz = 400000;
    uint8_t xfer(uint8_t b) override {
        // Transakcja na każdy bajt wystarcza: to tylko diagnostyka, a szybkość zegara w bajcie jest prawdziwa
        SPI1.beginTransaction(SPISettings(hz, MSBFIRST, SPI_MODE0));
        uint8_t r = SPI1.transfer(b);
        SPI1.endTransaction();
        return r;
    }
    void cs(bool low) override { digitalWrite(SD_CS, low ? LOW : HIGH); }
    void speed(uint32_t h) override { hz = h; }
    uint32_t ms() override { return millis(); }
    void print(const char* fmt, ...) override {
        char s[256];
        va_list a;
        va_start(a, fmt);
        vsnprintf(s, sizeof(s), fmt, a);
        va_end(a);
        Serial.print(s);
    }
};

static PicoBus bus;
static sddiag::Diag diag(bus);
static SdFat sd;

static void sdError() {
    uint8_t e = sd.sdErrorCode();
    Serial.printf("kod błędu 0x%02X (", e);
    printSdErrorSymbol(&Serial, e);
    Serial.printf("), dane 0x%02X", sd.sdErrorData());
}

// Montowanie; przy błędzie jeszcze raz po CMD16
static void trySdFat(uint32_t hz, sddiag::Summary& s) {
    static const char* TYPES[] = {"?", "SD1", "SD2", "SDHC/SDXC"};
    sd.end();
    uint32_t t0 = millis();
    bool card = sd.cardBegin(SdSpiConfig(SD_CS, SHARED_SPI, hz, &SPI1));
    uint32_t t1 = millis();
    if (!card) {
        Serial.printf("  SdFat start karty:   BŁĄD po %lu ms, ", (unsigned long)(t1 - t0));
        sdError();
        Serial.println();
        return;
    }
    uint8_t t = sd.card()->type();
    Serial.printf("  SdFat start karty:   OK, %lu ms, typ %s\n", (unsigned long)(t1 - t0), t < 4 ? TYPES[t] : "?");
    bool vol = sd.volumeBegin();
    Serial.printf("  SdFat montowanie:    %s, %lu ms", vol ? "OK" : "BŁĄD", (unsigned long)(millis() - t1));
    if (vol) {
        Serial.printf(", FAT%u\n", sd.fatType());
        s.sdfat = true;
        if (hz == 20000000) { s.sdfat20 = true; }
        if (hz > s.sdfatHz) { s.sdfatHz = hz; }
        return;
    }
    Serial.print(", ");
    sdError();
    Serial.println();

    bus.speed(hz);
    uint8_t r = diag.simple(16, 512);
    t1 = millis();
    vol = sd.volumeBegin();
    Serial.printf("  SdFat po CMD16 512:  CMD16 0x%02X, montowanie %s, %lu ms", r, vol ? "OK" : "BŁĄD", (unsigned long)(millis() - t1));
    if (vol) {
        Serial.printf(", FAT%u", sd.fatType());
        s.sdfat512 = true;
    } else {
        Serial.print(", ");
        sdError();
    }
    Serial.println();
}

// Szuka pliku do próby: najpierw MP3, inaczej największy; tylko podany folder
static bool findFile(const char* dir, String& path, uint64_t& size) {
    FsFile d = sd.open(dir, O_RDONLY);
    if (!d || !d.isDirectory()) { return false; }
    FsFile f;
    char name[256];
    bool mp3 = false;
    while (f.openNext(&d, O_RDONLY)) {
        f.getName(name, sizeof(name));
        uint64_t sz = f.fileSize();
        if (!f.isDirectory() && name[0] != '.' && sz >= 4096) {
            String low = name;
            low.toLowerCase();
            bool m = low.endsWith(".mp3");
            if ((m && !mp3) || (m == mp3 && sz > size)) {
                path = String(dir) + (strcmp(dir, "/") ? "/" : "") + name;
                size = sz;
                mp3 = m;
            }
        }
        f.close();
        if (mp3 && size >= 1024 * 1024) { break; }
    }
    d.close();
    return path.length() > 0;
}

static bool mountAt(uint32_t hz) {
    sd.end();
    return sd.cardBegin(SdSpiConfig(SD_CS, SHARED_SPI, hz, &SPI1)) && sd.volumeBegin();
}

// Odczyt początku pliku (do 1 MB) różnymi porcjami; suma kontrolna porównywana z odczytem po 512 B
static void tryFile(sddiag::Summary& s) {
    static uint8_t buf[32768];
    const uint32_t hz = s.sdfat20 ? 20000000 : s.sdfatHz;
    Serial.printf("\n--- Próba odczytu pliku, %lu MHz ---\n", (unsigned long)(hz / 1000000));
    String path;
    uint64_t size = 0;
    if (!mountAt(hz)) {
        Serial.println("  montowanie: BŁĄD");
        return;
    }
    if (!findFile("/music", path, size) && !findFile("/", path, size)) {
        Serial.println("  brak pliku od 4 KB w /music i w / – wgraj na kartę dowolny MP3");
        return;
    }
    s.fileFound = true;
    const uint32_t want = size < 1024 * 1024 ? (uint32_t)size : 1024 * 1024;
    Serial.printf("  plik: %s (%lu KB), czytam %lu KB\n", path.c_str(), (unsigned long)(size / 1024), (unsigned long)(want / 1024));

    uint32_t ref = 0;
    bool big = true;
    const size_t chunks[] = {512, 4096, 32768};
    for (size_t chunk : chunks) {
        // Montowanie od nowa: błąd jednej próby nie wpływa na następną
        FsFile f;
        if (mountAt(hz)) { f = sd.open(path.c_str(), O_RDONLY); }
        uint32_t got = 0, sum = 2166136261u, us = 0;
        bool err = !f;
        while (!err && got < want) {
            size_t n = want - got < chunk ? want - got : chunk;
            uint32_t t = micros();
            int r = f.read(buf, n);
            us += micros() - t;
            if (r != (int)n) {
                err = true;
                break;
            }
            for (size_t i = 0; i < n; i++) { sum = (sum ^ buf[i]) * 16777619u; } // FNV-1a
            got += n;
        }
        Serial.printf("  porcje %5u B: ", (unsigned)chunk);
        if (err) {
            Serial.printf("BŁĄD po %lu KB, ", (unsigned long)(got / 1024));
            sdError();
            Serial.println();
        } else {
            Serial.printf("OK, %lu KB/s", (unsigned long)(us ? (uint64_t)got * 1000000 / 1024 / us : 0));
            if (chunk == 512) {
                ref = sum;
                s.fileSmall = true;
            } else if (s.fileSmall) {
                Serial.print(sum == ref ? ", dane zgodne" : ", DANE INNE niż przy 512 B");
            }
            Serial.println();
        }
        if (chunk != 512 && (err || (s.fileSmall && sum != ref))) { big = false; }
        f.close();
    }
    s.fileBig = big;
}

static void examine() {
    sddiag::Summary s;
    const uint32_t speeds[] = {20000000, 10000000, 4000000};
    for (uint32_t hz : speeds) {
        Serial.printf("\n--- SdFat z ENABLE_DEDICATED_SPI=%d, %lu MHz ---\n", ENABLE_DEDICATED_SPI, (unsigned long)(hz / 1000000));
        trySdFat(hz, s);
    }
    if (s.sdfat) { tryFile(s); }
    sd.end();
    SPI1.begin(); // sd.end() wyłącza SPI1

    Serial.println("\n--- Własny start karty, 400 kHz ---");
    s.card = diag.start(true);
    if (s.card.init) {
        uint8_t reg[16];
        if (diag.reg(9, reg)) { diag.printCsd(reg); } else { Serial.println("  CSD: BŁĄD odczytu"); }
        if (diag.reg(10, reg)) { diag.printCid(reg); } else { Serial.println("  CID: BŁĄD odczytu"); }

        for (uint32_t hz : speeds) {
            Serial.printf("\n--- Własny odczyt, %lu MHz ---\n", (unsigned long)(hz / 1000000));
            sddiag::Card k = diag.start(false); // reset karty: wraca jej własny rozmiar bloku
            if (!k.init) {
                Serial.println("  ponowny start karty: BŁĄD");
                s.readBad = true;
                continue;
            }
            bus.speed(hz);
            sddiag::Read r = diag.read(k, 0);
            diag.printRead("Sektor 0 bez CMD16 ", r);
            if (r.block == 1024) { s.bigBlock = true; }
            Serial.printf("  CMD16 (blok 512 B): odpowiedź 0x%02X\n", diag.simple(16, 512));
            r = diag.read(k, 0);
            diag.printRead("Sektor 0 po CMD16  ", r);
            if (r.st != sddiag::RD_OK || r.block != 512) {
                s.readBad = true;
                continue;
            }
            s.readOk = true;
            uint32_t start = 0;
            bool boot = diag.isBoot();
            if (!s.fsChecked) {
                s.fsChecked = true;
                if (boot) {
                    s.fsOk = diag.bootSector("Sektor 0 (karta bez tabeli partycji)");
                } else if ((start = diag.mbr())) {
                    r = diag.read(k, start);
                    diag.printRead("Początek partycji 1", r);
                    if (r.block == 512) { s.fsOk = diag.bootSector("Partycja 1"); } else { s.fsChecked = false; }
                }
            }
        }
    }
    Serial.printf("\n=== WNIOSEK: %s\n", sddiag::verdict(s));
    Serial.println("Polecenie: m (i Enter) – powtórz badanie");
}

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 15000) { delay(10); }
    Serial.println("\n=== Etap 13c: diagnostyka karty SD (tylko odczyt) ===");
    Serial.printf("Kompilacja: %s %s | pico_compat %s | arduino-pico %s\n", __DATE__, __TIME__, picoCompatBuildStamp(), ARDUINO_PICO_VERSION_STR);
    Serial.printf("Piny SD (SPI1): SCK %d, MOSI %d, MISO %d, CS %d\n", SD_SCK, SD_MOSI, SD_MISO, SD_CS);
    if (!pico_compat::spiSetPins(SPI1, SD_SCK, SD_MISO, SD_MOSI)) { Serial.println("[BLAD] piny spoza SPI1"); }
    pinMode(SD_CS, OUTPUT);
    digitalWrite(SD_CS, HIGH);
    SPI1.begin();
    examine();
}

void loop() {
    static String line;
    while (Serial.available()) {
        char c = (char)Serial.read();
        if (c == '\n' || c == '\r') {
            line.trim();
            if (line == "m") {
                Serial.println();
                examine();
            } else if (line.length()) {
                Serial.println("\nPolecenie: m (i Enter) – powtórz badanie");
            }
            line = "";
        } else {
            line += c;
            Serial.print(c);
        }
    }
    delay(5);
}
