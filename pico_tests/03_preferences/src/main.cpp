// Etap 03: test wrappera Preferences (pico_compat) na RP2350 – zapis w LittleFS (/nvs/<ns>.kv).
//
// Komendy w monitorze portu szeregowego:
//   r – ESP.restart() (sprawdzenie trwałości: licznik startów rośnie, zapisane dane wracają po restarcie)
//   f – wyczyszczenie przestrzeni testowych (clear) – następny start zacznie liczyć od 1
#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>

#if defined(ARDUINO_ADAFRUIT_FEATHER_RP2350_HSTX)
#define TEST_BOARD_NAME "Adafruit Feather RP2350 HSTX (bez Wi-Fi)"
#elif defined(ARDUINO_RASPBERRY_PI_PICO_2W)
#define TEST_BOARD_NAME "Raspberry Pi Pico 2 W"
#else
#define TEST_BOARD_NAME "inna plytka RP2350"
#endif

static bool allOk = true;

static void check(const char* name, bool ok, const char* detail = "") {
    if (!ok) { allOk = false; }
    Serial.printf("[%s] %s %s\n", ok ? "OK  " : "BLAD", name, detail);
}

// ---------------------------------------------------------------------------
// 0. Trwałość po restarcie: licznik startów w przestrzeni "boot"
// ---------------------------------------------------------------------------
static void testPersistence() {
    Serial.println("\n--- 0. Trwałość po restarcie ---");
    Preferences p;
    check("begin(\"boot\")", p.begin("boot"));
    uint32_t prev = p.getUInt("cnt", 0);
    String prevTag = p.getString("tag", "");
    char expectTag[24];
    snprintf(expectTag, sizeof(expectTag), "start-%lu", (unsigned long)prev);
    if (prev == 0) {
        Serial.println("Pierwszy start (albo po 'f'): brak zapisanych danych - to oczekiwane.");
    } else {
        char d[64];
        snprintf(d, sizeof(d), "(odczytany znacznik \"%s\")", prevTag.c_str());
        check("dane z poprzedniego startu odczytane po restarcie", prevTag == expectTag, d);
    }
    uint32_t now = prev + 1;
    char tag[24];
    snprintf(tag, sizeof(tag), "start-%lu", (unsigned long)now);
    check("zapis licznika startów", p.putUInt("cnt", now) == 4 && p.putString("tag", tag) == strlen(tag));
    Serial.printf(">>> LICZNIK STARTÓW: %lu  (po 'r' powinien wynosić %lu)\n", (unsigned long)now, (unsigned long)(now + 1));
    p.end();
}

// ---------------------------------------------------------------------------
// 1. Wszystkie typy
// ---------------------------------------------------------------------------
static void testTypes() {
    Serial.println("\n--- 1. Zapis i odczyt wszystkich typów ---");
    Preferences p;
    p.begin("ytest");
    p.clear();
    bool ok = true;
    ok &= p.putChar("c", -12) == 1 && p.getChar("c") == -12;
    ok &= p.putUChar("uc", 250) == 1 && p.getUChar("uc") == 250;
    ok &= p.putShort("s", -30000) == 2 && p.getShort("s") == -30000;
    ok &= p.putUShort("us", 65000) == 2 && p.getUShort("us") == 65000;
    ok &= p.putInt("i", -2000000000) == 4 && p.getInt("i") == -2000000000;
    ok &= p.putUInt("ui", 4000000000u) == 4 && p.getUInt("ui") == 4000000000u;
    ok &= p.putLong("l", -123456) == 4 && p.getLong("l") == -123456;
    ok &= p.putULong("ul", 3456789u) == 4 && p.getULong("ul") == 3456789u;
    ok &= p.putLong64("l64", -9000000000000LL) == 8 && p.getLong64("l64") == -9000000000000LL;
    ok &= p.putULong64("u64", 18000000000000000000ULL) == 8 && p.getULong64("u64") == 18000000000000000000ULL;
    ok &= p.putFloat("f", 3.25f) == 4 && p.getFloat("f") == 3.25f;
    ok &= p.putDouble("d", 2.718281828459) == 8 && p.getDouble("d") == 2.718281828459;
    ok &= p.putBool("b", true) == 1 && p.getBool("b") == true;
    check("put/get: Char, UChar, Short, UShort, Int, UInt, Long, ULong, Long64, ULong64, Float, Double, Bool", ok);

    ok = p.getType("c") == PT_I8 && p.getType("uc") == PT_U8 && p.getType("s") == PT_I16 && p.getType("us") == PT_U16 &&
         p.getType("i") == PT_I32 && p.getType("ui") == PT_U32 && p.getType("l64") == PT_I64 && p.getType("u64") == PT_U64 &&
         p.getType("f") == PT_BLOB && p.getType("b") == PT_U8 && p.getType("brak") == PT_INVALID;
    check("getType() jak w NVS (float/double = BLOB, bool = U8)", ok);

    check("wartości domyślne dla brakujących kluczy", p.getInt("brak", 77) == 77 && p.getString("brak", "def") == "def" &&
                                                          isnan(p.getFloat("brak")));
    Serial.printf("freeEntries() = %u (przybliżenie)\n", (unsigned)p.freeEntries());
    check("plik /nvs/ytest.kv istnieje", LittleFS.exists("/nvs/ytest.kv"));
    p.end();
}

// ---------------------------------------------------------------------------
// 2. Napisy i bloby
// ---------------------------------------------------------------------------
static void testStringsBytes() {
    Serial.println("\n--- 2. Napisy (char* i String) oraz bajty ---");
    Preferences p;
    p.begin("ytest");
    const char* url = "http://stream.example.com:8000/radio.mp3";
    check("putString(char*) zwraca długość", p.putString("url", url) == strlen(url));
    check("putString(String)", p.putString("name", String("Radio Płońsk")) == strlen("Radio Płońsk"));
    char buf[64];
    size_t n = p.getString("url", buf, sizeof(buf));
    check("getString(key, char*, max) jak ESP32 (zwraca długość + 1)", n == strlen(url) + 1 && strcmp(buf, url) == 0);
    char small[8];
    check("getString do za małego bufora zwraca 0", p.getString("url", small, sizeof(small)) == 0);
    check("getString(key, String) z polskimi znakami", p.getString("name") == "Radio Płońsk");
    check("pusty napis", p.putString("empty", "") == 0 && p.isKey("empty") && p.getString("empty", "x") == "");

    uint8_t blob[100];
    for (int i = 0; i < 100; i++) { blob[i] = (uint8_t)(i * 3); }
    check("putBytes(100 B)", p.putBytes("blob", blob, sizeof(blob)) == 100);
    check("getBytesLength() == 100", p.getBytesLength("blob") == 100);
    uint8_t rd[100] = {0};
    check("getBytes() zgodne", p.getBytes("blob", rd, sizeof(rd)) == 100 && memcmp(rd, blob, 100) == 0);
    check("getBytes do za małego bufora zwraca 0", p.getBytes("blob", rd, 50) == 0);
    p.end();
}

// ---------------------------------------------------------------------------
// 3. isKey / remove / clear, typy niezgodne, limity, readOnly, dwie przestrzenie
// ---------------------------------------------------------------------------
static void testSemantics() {
    Serial.println("\n--- 3. isKey/remove/clear, zgodność typów, limity, readOnly, izolacja przestrzeni ---");
    Preferences p;
    p.begin("ytest");
    p.putInt("k", 5);
    check("isKey / remove / isKey", p.isKey("k") && p.remove("k") && !p.isKey("k"));
    check("remove nieistniejącego klucza == false", !p.remove("k"));

    p.putInt("tm", 5);
    check("get innego typu zwraca wartość domyślną (Int odczytany jako UShort/String)",
          p.getUShort("tm", 7) == 7 && p.getString("tm", "def") == "def" && p.getInt("tm") == 5);
    p.putString("tm", "tekst");
    check("put innego typu zastępuje wpis", p.getType("tm") == PT_STR && p.getInt("tm", -1) == -1);

    check("klucz 15 znaków OK", p.putUChar("abcdefghijklmno", 1) == 1);
    check("klucz 16 znaków odrzucony", p.putUChar("abcdefghijklmnop", 1) == 0);
    Preferences longNs;
    check("przestrzeń o nazwie 16 znaków odrzucona", !longNs.begin("abcdefghijklmnop"));

    Preferences ro;
    ro.begin("ytest", true);
    check("readOnly: odczyt działa", ro.getString("tm") == "tekst");
    check("readOnly: zapis/remove/clear odrzucone", ro.putInt("x", 1) == 0 && !ro.remove("tm") && !ro.clear() && !ro.isKey("x"));
    ro.end();

    Preferences other;
    other.begin("ytest2");
    other.clear();
    other.putInt("tm", 99);
    check("dwie przestrzenie są rozdzielone", other.getInt("tm") == 99 && p.getType("tm") == PT_STR);
    other.clear();
    check("clear() usuwa wszystkie klucze", !other.isKey("tm"));
    other.end();
    p.end();
}

// ---------------------------------------------------------------------------
// 4. Wzorzec z yoRadio presets.cpp: dwa obiekty na tę samą przestrzeń
// ---------------------------------------------------------------------------
static Preferences s_prefs; // jak w presets.cpp

static void makeKey(char* out, size_t outSz, uint8_t bank, uint8_t slot, const char* suffix) {
    if (bank == 0) {
        snprintf(out, outSz, "p%u_%s", slot, suffix);
    } else {
        snprintf(out, outSz, "b%u_p%u_%s", bank, slot, suffix);
    }
}

static void testPresetsPattern() {
    Serial.println("\n--- 4. Wzorzec presets.cpp (przestrzeń \"presets\") ---");
    s_prefs.begin("presets", false);
    s_prefs.clear();
    char key[20];
    uint32_t t0 = millis();
    int writes = 0;
    for (uint8_t bank = 0; bank < 2; bank++) {
        for (uint8_t slot = 0; slot < 8; slot++) {
            char name[32], url[64];
            snprintf(name, sizeof(name), "Stacja %u/%u", bank, slot);
            snprintf(url, sizeof(url), "http://radio%u-%u.example.com/stream", bank, slot);
            makeKey(key, sizeof(key), bank, slot, "url");
            s_prefs.putString(key, url);
            makeKey(key, sizeof(key), bank, slot, "name");
            s_prefs.putString(key, name);
            makeKey(key, sizeof(key), bank, slot, "id");
            s_prefs.putUShort(key, (uint16_t)(bank * 8 + slot + 1));
            writes += 3;
        }
    }
    uint32_t dt = millis() - t0;
    s_prefs.putString("fav0_label", "ULUBIONE");
    s_prefs.putUChar("fav_sel", 1);
    char d[64];
    snprintf(d, sizeof(d), "(%d zapisów, średnio %lu ms/zapis)", writes, (unsigned long)(dt / writes));
    check("zapis 16 presetów (name/url/id)", true, d);

    bool ok = true;
    char nameBuf[64], urlBuf[256];
    makeKey(key, sizeof(key), 1, 3, "name");
    ok &= s_prefs.isKey(key) && s_prefs.getString(key, nameBuf, sizeof(nameBuf)) > 0 && strcmp(nameBuf, "Stacja 1/3") == 0;
    makeKey(key, sizeof(key), 1, 3, "url");
    ok &= s_prefs.getString(key, urlBuf, sizeof(urlBuf)) > 0 && strcmp(urlBuf, "http://radio1-3.example.com/stream") == 0;
    makeKey(key, sizeof(key), 1, 3, "id");
    ok &= s_prefs.getUShort(key, 0) == 12;
    check("odczyt jak loadBankCache() (b1_p3_name/url/id)", ok);

    // sanitizePresets(): osobny obiekt Preferences na tę samą przestrzeń usuwa klucz
    Preferences prefs;
    prefs.begin("presets", false);
    makeKey(key, sizeof(key), 0, 5, "id");
    prefs.remove(key);
    prefs.end();
    check("remove() w drugim obiekcie widoczny w s_prefs (wspólne dane jak NVS)", !s_prefs.isKey(key));
    // s_prefs zostaje otwarte (jak w yoRadio)
}

// ---------------------------------------------------------------------------
// 5. Zapisy równoległe z dwóch rdzeni
// ---------------------------------------------------------------------------
static const int CONC_ITERS = 40;
static volatile int concDone = 0;

static void concTask(void* arg) {
    const char prefix = (char)(uintptr_t)arg;
    Preferences p;
    p.begin("conc");
    char key[8];
    for (int i = 0; i < CONC_ITERS; i++) {
        snprintf(key, sizeof(key), "%c%d", prefix, i % 10);
        p.putUInt(key, (uint32_t)i);
    }
    p.end();
    __atomic_add_fetch(&concDone, 1, __ATOMIC_SEQ_CST);
    vTaskDelete(NULL);
}

static void testConcurrency() {
    Serial.println("\n--- 5. Zapisy równoległe z dwóch rdzeni (jedna przestrzeń) ---");
    Preferences p;
    p.begin("conc");
    p.clear();
    uint32_t t0 = millis();
    xTaskCreatePinnedToCore(concTask, "concA", 1024 * 8, (void*)(uintptr_t)'a', 3, NULL, 0); // Pico 1
    xTaskCreatePinnedToCore(concTask, "concB", 1024 * 8, (void*)(uintptr_t)'b', 5, NULL, 1); // Pico 0
    while (concDone < 2 && millis() - t0 < 30000) { delay(10); }
    bool ok = concDone == 2;
    char key[8];
    for (int k = 0; k < 10 && ok; k++) {
        uint32_t expect = (uint32_t)(CONC_ITERS - 10 + k);
        snprintf(key, sizeof(key), "a%d", k);
        ok &= p.getUInt(key, 999) == expect;
        snprintf(key, sizeof(key), "b%d", k);
        ok &= p.getUInt(key, 999) == expect;
    }
    // ponowne wczytanie z pliku (nowa przestrzeń po zamknięciu wszystkich obiektów)
    p.end();
    Preferences fresh;
    fresh.begin("conc");
    snprintf(key, sizeof(key), "b%d", 9);
    ok &= fresh.getUInt(key, 999) == (uint32_t)(CONC_ITERS - 1);
    fresh.end();
    char d[64];
    snprintf(d, sizeof(d), "(%d+%d zapisów w %lu ms)", CONC_ITERS, CONC_ITERS, (unsigned long)(millis() - t0));
    check("dane spójne po równoległym zapisie i po ponownym odczycie z pliku", ok, d);
}

static void clearAll() {
    const char* names[] = {"boot", "ytest", "ytest2", "conc"};
    for (const char* n : names) {
        Preferences p;
        p.begin(n);
        p.clear();
        p.end();
    }
    s_prefs.clear();
    Serial.println("Przestrzenie testowe wyczyszczone. Następny start zacznie licznik od 1.");
}

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 15000) { delay(10); }

    Serial.println("\n=== Etap 03: Preferences na LittleFS (yoRadio -> RP2350) ===");
    Serial.printf("Plytka (wg kompilacji): %s\n", TEST_BOARD_NAME);

    testPersistence();
    testTypes();
    testStringsBytes();
    testSemantics();
    testPresetsPattern();
    testConcurrency();

    FSInfo info;
    if (LittleFS.info(info)) {
        Serial.printf("\nLittleFS: %lu B, zajęte %lu B\n", (unsigned long)info.totalBytes, (unsigned long)info.usedBytes);
    }
    Serial.printf("\nWYNIK ETAPU 03: %s\n", allOk ? "ZALICZONY (sprawdź jeszcze trwałość: 'r')" : "NIEZALICZONY");
    Serial.println("Komendy: 'r' = ESP.restart() (licznik startów ma wzrosnąć o 1), 'f' = wyczyść dane testowe.");
}

void loop() {
    if (Serial.available()) {
        int ch = Serial.read();
        if (ch == 'r' || ch == 'R') {
            Serial.println("ESP.restart() ... (zamknij i otwórz monitor ponownie)");
            delay(100);
            ESP.restart();
        } else if (ch == 'f' || ch == 'F') {
            clearAll();
        }
    }
    delay(10);
}
