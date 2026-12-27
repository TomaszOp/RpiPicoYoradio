// sd_diag.h – własna, prosta rozmowa z kartą SD przez SPI (bez SdFat), tylko odczyt.
// Nie zależy od Arduino: szyna i wypisywanie są podawane z zewnątrz (na Pico SPI1 i Serial, na PC udawana karta).
#pragma once
#include <stdint.h>
#include <string.h>

namespace sddiag {

struct Bus {
    virtual uint8_t xfer(uint8_t b) = 0;
    virtual void cs(bool low) = 0;
    virtual void speed(uint32_t hz) = 0;
    virtual uint32_t ms() = 0;
    virtual void print(const char* fmt, ...) __attribute__((format(printf, 2, 3))) = 0;
};

enum ReadState { RD_NONE, RD_OK, RD_CMD, RD_TOKEN, RD_TIMEOUT, RD_CRC };

struct Read {
    ReadState st = RD_NONE;
    uint8_t r1 = 0xFF;      // odpowiedź na CMD17
    uint8_t token = 0xFF;   // znacznik początku danych (0xFE = dobrze)
    uint16_t block = 0;     // rozmiar bloku wykryty z sumy kontrolnej CRC16: 512 albo 1024
};

struct Card {
    bool init = false;
    uint8_t type = 0;       // 1 = SD1, 2 = SD2 (do 2 GB), 3 = SDHC/SDXC
    uint8_t cmd0 = 0xFF, cmd8 = 0xFF, acmd41 = 0xFF, cmd16 = 0xFF;
    uint32_t ocr = 0;
};

inline uint8_t crc7(const uint8_t* d, int n) {
    uint8_t c = 0;
    while (n--) {
        uint8_t b = *d++;
        for (int i = 0; i < 8; i++, b <<= 1) {
            c <<= 1;
            if ((b ^ c) & 0x80) { c ^= 0x09; }
        }
    }
    return (uint8_t)(c << 1) | 1;
}

inline uint16_t crc16(const uint8_t* d, int n) {
    uint16_t c = 0;
    while (n--) {
        c ^= (uint16_t)(*d++) << 8;
        for (int i = 0; i < 8; i++) { c = (c & 0x8000) ? (c << 1) ^ 0x1021 : c << 1; }
    }
    return c;
}

inline uint16_t le16(const uint8_t* p) { return p[0] | (p[1] << 8); }
inline uint32_t le32(const uint8_t* p) { return le16(p) | ((uint32_t)le16(p + 2) << 16); }

class Diag {
  public:
    explicit Diag(Bus& b) : _b(b) {}
    uint8_t buf[1026]; // blok do 1024 B + 2 B sumy kontrolnej

    // Polecenie; karta zostaje wybrana (CS nisko), żeby można było odebrać resztę odpowiedzi
    uint8_t cmd(uint8_t c, uint32_t arg) {
        _b.cs(true);
        if (c != 0) {
            uint32_t t = _b.ms();
            while (_b.xfer(0xFF) != 0xFF && _b.ms() - t < 300) {}
        }
        uint8_t f[6] = {(uint8_t)(0x40 | c), (uint8_t)(arg >> 24), (uint8_t)(arg >> 16), (uint8_t)(arg >> 8), (uint8_t)arg, 0};
        f[5] = crc7(f, 5);
        for (uint8_t x : f) { _b.xfer(x); }
        uint8_t r = 0xFF;
        for (int i = 0; i < 10 && ((r = _b.xfer(0xFF)) & 0x80); i++) {}
        return r;
    }
    void done() {
        _b.cs(false);
        _b.xfer(0xFF);
    }
    uint8_t simple(uint8_t c, uint32_t arg) {
        uint8_t r = cmd(c, arg);
        done();
        return r;
    }

    // Start karty przy 400 kHz, każda odpowiedź wypisana
    Card start(bool verbose) {
        Card k;
        _b.speed(400000);
        _b.cs(false);
        for (int i = 0; i < 20; i++) { _b.xfer(0xFF); }

        uint32_t t0 = _b.ms();
        int n = 0;
        do {
            k.cmd0 = simple(0, 0);
            n++;
        } while (k.cmd0 != 1 && _b.ms() - t0 < 2000);
        if (verbose) { _b.print("  CMD0 (reset):        odpowiedź 0x%02X %s, prób %d, %lu ms\n", k.cmd0, k.cmd0 == 1 ? "OK" : "BŁĄD (ma być 0x01)", n, (unsigned long)(_b.ms() - t0)); }
        if (k.cmd0 != 1) { return k; }

        k.cmd8 = cmd(8, 0x1AA);
        uint32_t echo = 0;
        bool v2 = !(k.cmd8 & 0x04);
        if (v2) { echo = be32(); }
        done();
        if (verbose) {
            if (v2) {
                _b.print("  CMD8 (wersja):       odpowiedź 0x%02X, echo 0x%03lX %s\n", k.cmd8, (unsigned long)(echo & 0xFFF), (echo & 0xFFF) == 0x1AA ? "OK – karta SD 2.0 lub nowsza" : "BŁĄD (ma być 0x1AA)");
            } else {
                _b.print("  CMD8 (wersja):       odpowiedź 0x%02X – stara karta SD 1.x (to nie błąd)\n", k.cmd8);
            }
        }

        t0 = _b.ms();
        n = 0;
        do {
            simple(55, 0);
            k.acmd41 = simple(41, v2 ? 0x40000000 : 0);
            n++;
        } while (k.acmd41 != 0 && _b.ms() - t0 < 2000);
        if (verbose) { _b.print("  ACMD41 (gotowość):   odpowiedź 0x%02X %s, prób %d, %lu ms\n", k.acmd41, k.acmd41 == 0 ? "OK" : "BŁĄD (ma być 0x00)", n, (unsigned long)(_b.ms() - t0)); }
        if (k.acmd41 != 0) { return k; }

        uint8_t r = cmd(58, 0);
        if (r == 0) { k.ocr = be32(); }
        done();
        k.type = !v2 ? 1 : (k.ocr & 0x40000000) ? 3 : 2;
        k.init = true;
        if (verbose) { _b.print("  CMD58 (OCR):         odpowiedź 0x%02X, OCR 0x%08lX -> typ karty %s\n", r, (unsigned long)k.ocr, typeName(k.type)); }
        return k;
    }

    static const char* typeName(uint8_t t) {
        return t == 1 ? "SD1 (do 2 GB)" : t == 2 ? "SD2 (SDSC, do 2 GB)" : t == 3 ? "SDHC/SDXC (od 4 GB)" : "?";
    }

    // Rejestr 16 B: CMD9 = CSD, CMD10 = CID
    bool reg(uint8_t c, uint8_t* out) {
        bool ok = cmd(c, 0) == 0 && waitToken() == 0xFE;
        if (ok) {
            for (int i = 0; i < 16; i++) { out[i] = _b.xfer(0xFF); }
            _b.xfer(0xFF);
            _b.xfer(0xFF);
        }
        done();
        return ok;
    }

    // Rozmiar bloku poznany po sumie kontrolnej, którą karta zawsze dokłada na końcu bloku.
    Read read(const Card& k, uint32_t sector) {
        Read r;
        r.r1 = cmd(17, k.type == 3 ? sector : sector << 9);
        if (r.r1 != 0) {
            done();
            r.st = RD_CMD;
            return r;
        }
        r.token = waitToken();
        if (r.token != 0xFE) {
            done();
            r.st = r.token == 0xFF ? RD_TIMEOUT : RD_TOKEN;
            return r;
        }
        // Zawsze 1026 B: po bloku 512 B karta wysyła dalej 0xFF, więc nic się nie psuje
        for (int i = 0; i < 1026; i++) { buf[i] = _b.xfer(0xFF); }
        done();
        if (crc16(buf, 512) == ((buf[512] << 8) | buf[513])) {
            r.block = 512;
        } else if (crc16(buf, 1024) == ((buf[1024] << 8) | buf[1025])) {
            r.block = 1024;
        }
        r.st = r.block ? RD_OK : RD_CRC;
        return r;
    }

    void printRead(const char* what, const Read& r) {
        switch (r.st) {
        case RD_OK: _b.print("  %s: OK, blok %u B%s\n", what, r.block, r.block == 512 ? "" : "  <-- radio oczekuje 512 B"); break;
        case RD_CMD: _b.print("  %s: BŁĄD, karta odrzuciła polecenie (0x%02X)\n", what, r.r1); break;
        case RD_TOKEN: _b.print("  %s: BŁĄD, karta zgłosiła błąd odczytu (0x%02X)\n", what, r.token); break;
        case RD_TIMEOUT: _b.print("  %s: BŁĄD, brak danych przez 300 ms\n", what); break;
        case RD_CRC: _b.print("  %s: BŁĄD sumy kontrolnej, dane przekłamane\n", what); break;
        default: break;
        }
    }

    void printCsd(const uint8_t* c) {
        int ver = c[0] >> 6;
        unsigned bl = 1u << (c[5] & 0x0F);
        uint64_t bytes;
        if (ver == 0) {
            uint32_t size = ((c[6] & 0x03) << 10) | (c[7] << 2) | (c[8] >> 6);
            int mult = ((c[9] & 0x03) << 1) | (c[10] >> 7);
            bytes = ((uint64_t)(size + 1) << (mult + 2)) * bl;
        } else {
            uint32_t size = ((uint32_t)(c[7] & 0x3F) << 16) | (c[8] << 8) | c[9];
            bytes = (uint64_t)(size + 1) * 512 * 1024;
        }
        _b.print("  CSD: wersja %d, READ_BL_LEN %u B, pojemność %lu MB\n", ver + 1, bl, (unsigned long)(bytes / 1000000));
        hex("  CSD:", c);
    }

    void printCid(const uint8_t* c) {
        char oem[3] = {}, name[6] = {};
        for (int i = 0; i < 2; i++) { oem[i] = asc(c[1 + i]); }
        for (int i = 0; i < 5; i++) { name[i] = asc(c[3 + i]); }
        _b.print("  CID: producent 0x%02X, OEM „%s”, nazwa „%s”, data %d-%02d\n", c[0], oem, name, 2000 + ((c[13] & 0x0F) << 4) + (c[14] >> 4), c[14] & 0x0F);
    }

    // Boot sector FAT/exFAT w buf? Wypisuje opis; zwraca true, gdy SdFat (radio) powinien go przyjąć.
    bool bootSector(const char* where) {
        if (memcmp(buf + 3, "EXFAT   ", 8) == 0) {
            _b.print("  %s: exFAT\n", where);
            return true;
        }
        if (!looksFat()) {
            _b.print("  %s: to nie jest początek FAT (bajty/sektor %u, liczba FAT %u, sektory/klaster %u)\n", where, le16(buf + 11), buf[16], buf[13]);
            return false;
        }
        uint32_t spf = le16(buf + 22) ? le16(buf + 22) : le32(buf + 36);
        uint32_t total = le16(buf + 19) ? le16(buf + 19) : le32(buf + 32);
        uint32_t meta = le16(buf + 14) + buf[16] * spf + (le16(buf + 17) * 32 + 511) / 512;
        uint32_t clusters = total > meta ? (total - meta) / buf[13] : 0;
        int fat = clusters < 4085 ? 12 : clusters < 65525 ? 16 : 32;
        _b.print("  %s: FAT%d, klaster %u B, klastrów %lu, rozmiar %lu MB%s\n", where, fat, buf[13] * 512u, (unsigned long)clusters, (unsigned long)(total / 2048),
                 fat == 12 ? "  <-- FAT12 nieobsługiwany" : "");
        return fat != 12;
    }
    bool isBoot() { return memcmp(buf + 3, "EXFAT   ", 8) == 0 || looksFat(); }

    // Tabela partycji z buf (sektor 0). Zwraca początek partycji nr 1 (0 = SdFat jej nie przyjmie).
    uint32_t mbr() {
        uint32_t first = 0;
        if (buf[510] != 0x55 || buf[511] != 0xAA) { _b.print("  Sektor 0: brak znacznika 55 AA (jest %02X %02X)\n", buf[510], buf[511]); }
        _b.print("  Sektor 0: tabela partycji (MBR)\n");
        for (int i = 0; i < 4; i++) {
            const uint8_t* p = buf + 446 + 16 * i;
            uint32_t st = le32(p + 8), len = le32(p + 12);
            if (!p[4] && !st && !len) {
                _b.print("    partycja %d: pusta\n", i + 1);
                continue;
            }
            bool flag = p[0] == 0 || p[0] == 0x80;
            _b.print("    partycja %d: typ 0x%02X, znacznik 0x%02X%s, start %lu, rozmiar %lu MB\n", i + 1, p[4], p[0], flag ? "" : " (niepoprawny)", (unsigned long)st, (unsigned long)(len / 2048));
            if (i == 0 && p[4] && flag) { first = st; }
        }
        if (!first) { _b.print("    Radio wymaga poprawnej partycji nr 1.\n"); }
        return first;
    }

  private:
    Bus& _b;
    uint32_t be32() {
        uint32_t v = 0;
        for (int i = 0; i < 4; i++) { v = (v << 8) | _b.xfer(0xFF); }
        return v;
    }
    uint8_t waitToken() {
        uint32_t t = _b.ms();
        uint8_t x;
        while ((x = _b.xfer(0xFF)) == 0xFF && _b.ms() - t < 300) {}
        return x;
    }
    static char asc(uint8_t c) { return c >= 32 && c < 127 ? (char)c : '?'; }
    bool looksFat() {
        uint8_t s = buf[13];
        return le16(buf + 11) == 512 && (buf[16] == 1 || buf[16] == 2) && s && !(s & (s - 1));
    }
    void hex(const char* t, const uint8_t* c) {
        _b.print("%s", t);
        for (int i = 0; i < 16; i++) { _b.print(" %02X", c[i]); }
        _b.print("\n");
    }
};

// Wyniki potrzebne do wniosku
struct Summary {
    Card card;
    bool sdfat = false;       // SdFat zamontował kartę przy którejś szybkości (jak radio / test 13)
    uint32_t sdfatHz = 0;     // ... największa z tych szybkości
    bool sdfat20 = false;     // ... przy 20 MHz (tylko tej używa radio)
    bool sdfat512 = false;    // SdFat zamontował dopiero po ustawieniu bloku 512 B (CMD16)
    bool bigBlock = false;    // karta sama z siebie wysyła blok 1024 B
    bool readOk = false;      // co najmniej jeden poprawny odczyt sektora 0 po CMD16
    bool readBad = false;     // co najmniej jeden zły odczyt po CMD16
    bool fsChecked = false;
    bool fsOk = false;
    bool fileFound = false;   // próba pliku: znaleziony plik do odczytu
    bool fileSmall = false;   // ... porcje 512 B OK
    bool fileBig = false;     // ... wszystkie duże porcje OK i te same dane
};

inline const char* verdict(const Summary& s) {
    if (s.sdfat && !s.sdfat20) { return "Karta montuje się tylko wolniej niż przy 20 MHz, a radio używa tylko 20 MHz."; }
    if (s.sdfat && !s.fileFound) { return "Z flagą ENABLE_DEDICATED_SPI=0 karta się montuje, ale nie ma na niej pliku do próby odczytu."; }
    if (s.sdfat && !s.fileSmall) { return "Karta się montuje, ale odczyt pliku nie działa nawet po 512 B. Potrzebny cały log."; }
    if (s.sdfat && !s.fileBig) { return "Flaga ENABLE_DEDICATED_SPI=0 pomaga, ale plik trzeba czytać porcjami po 512 B (duże porcje nie działają)."; }
    if (s.sdfat) { return "Z flagą ENABLE_DEDICATED_SPI=0 wszystko działa, także duże porcje."; }
    if (s.sdfat512) { return "PRZYCZYNA: rozmiar bloku. Po ustawieniu bloku 512 B (CMD16) karta się montuje. Da się to poprawić w programie radia."; }
    if (!s.card.init) {
        if (s.card.cmd0 == 0xFF) { return "Karta nie odpowiada (same 0xFF): przewody, CS, zasilanie albo styk karty."; }
        if (s.card.cmd0 == 0x00) { return "Linia MISO stale 0: zwarcie, zamienione przewody albo brak zasilania modułu."; }
        if (s.card.cmd0 != 1) { return "Karta odpowiada przekłamanymi danymi: przewody, masa albo zasilanie."; }
        return "Karta odpowiada, ale nie kończy startu (ACMD41): najczęściej zasilanie albo uszkodzona karta.";
    }
    if (s.fsChecked && !s.fsOk) { return "Karta czyta się dobrze, ale układ partycji lub format nie pasuje do biblioteki radia. Pomoże ponowne formatowanie (SD Memory Card Formatter)."; }
    if (s.bigBlock) { return "Karta wysyła blok 1024 B zamiast 512 B, ale samo CMD16 nie wystarczyło. Potrzebny cały log."; }
    if (!s.readOk) { return "Karta startuje, ale nie da się odczytać danych: sygnał, zasilanie albo uszkodzona karta."; }
    if (s.readBad) { return "Odczyt udaje się tylko przy części szybkości: słaby sygnał albo zasilanie."; }
    return "Bezpośredni odczyt działa, a SdFat nie montuje karty. Potrzebny cały log.";
}

} // namespace sddiag
