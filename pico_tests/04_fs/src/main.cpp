// Etap 04: test SpiffsCompat (obiekt SPIFFS na LittleFS, pico_compat) na RP2350.
//
// Przed testem trzeba wgrać obraz systemu plików z katalogu data/:  pio run -t uploadfs
// Komendy w monitorze: r – ESP.restart(), f – SPIFFS.format() (potem znowu uploadfs), l – lista plików.
#include <Arduino.h>
#include <Preferences.h>
#include <SPIFFS.h>

#if defined(ARDUINO_ADAFRUIT_FEATHER_RP2350_HSTX)
#define TEST_BOARD_NAME "Adafruit Feather RP2350 HSTX (bez Wi-Fi)"
#elif defined(ARDUINO_RASPBERRY_PI_PICO_2W)
#define TEST_BOARD_NAME "Raspberry Pi Pico 2 W"
#else
#define TEST_BOARD_NAME "inna plytka RP2350"
#endif

// Ścieżki jak w yoRadio (core/config.h)
#define PLAYLIST_PATH "/data/playlist.csv"
#define INDEX_PATH "/data/index.dat"
#define TMP_PATH "/data/tmpfile.txt"
#define SSIDS_PATH "/data/wifi.csv"

static bool allOk = true;

static void check(const char* name, bool ok, const char* detail = "") {
    if (!ok) { allOk = false; }
    Serial.printf("[%s] %s %s\n", ok ? "OK  " : "BLAD", name, detail);
}

static void removeTree(const char* path) {
    File dir = SPIFFS.open(path, "r");
    if (!dir) { return; }
    if (!dir.isDirectory()) {
        dir.close();
        SPIFFS.remove(path);
        return;
    }
    String children[16];
    int n = 0;
    for (File f = dir.openNextFile(); f && n < 16; f = dir.openNextFile()) {
        children[n++] = String(path) + "/" + f.name();
    }
    dir.close();
    for (int i = 0; i < n; i++) { removeTree(children[i].c_str()); }
    SPIFFS.rmdir(path);
}

static void listTree(const char* path, int depth) {
    File dir = SPIFFS.open(path, "r");
    if (!dir || !dir.isDirectory()) { return; }
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
        String child = String(path) + (strcmp(path, "/") == 0 ? "" : "/") + f.name();
        Serial.printf("%*s%s%s  %u B\n", depth * 2, "", f.name(), f.isDirectory() ? "/" : "", (unsigned)f.size());
        if (f.isDirectory()) { listTree(child.c_str(), depth + 1); }
    }
}

// ---------------------------------------------------------------------------
static void testMount() {
    Serial.println("\n--- 1. Montowanie, totalBytes/usedBytes ---");
    check("SPIFFS.begin(true)", SPIFFS.begin(true));
    size_t total = SPIFFS.totalBytes(), used = SPIFFS.usedBytes();
    char d[64];
    snprintf(d, sizeof(d), "(total %u B, used %u B)", (unsigned)total, (unsigned)used);
    check("totalBytes() > 0, usedBytes() <= totalBytes()", total > 0 && used <= total, d);
    // wzór z netserver.cpp:918 (miejsce na upload)
    float freeSpace = (float)SPIFFS.totalBytes() / 100 * 68 - SPIFFS.usedBytes();
    char d2[64];
    snprintf(d2, sizeof(d2), "(%.0f B)", freeSpace); // wymaga -u _printf_float (platformio.ini)
    check("freeSpace wg netserver.cpp > 0 i printf z %f działa", freeSpace > 0 && strlen(d2) > 4 && d2[1] != ' ', d2);
    removeTree("/t04"); // sprzątanie po poprzednim uruchomieniu
}

static void testUploadedImage() {
    Serial.println("\n--- 2. Pliki wgrane przez uploadfs (data/) ---");
    File f = SPIFFS.open("/www/index.html.gz", "r");
    uint8_t magic[2] = {0, 0};
    bool ok = f && f.size() > 20 && f.read(magic, 2) == 2 && magic[0] == 0x1f && magic[1] == 0x8b;
    char d[48];
    snprintf(d, sizeof(d), "(%u B)", f ? (unsigned)f.size() : 0);
    if (f) { f.close(); }
    check("/www/index.html.gz istnieje i ma nagłówek gzip", ok, ok ? d : "(brak - czy było pio run -t uploadfs?)");
    check("/data/playlist.csv istnieje", SPIFFS.exists(PLAYLIST_PATH));
}

static void testOpenModes() {
    Serial.println("\n--- 3. Tryby otwarcia, zapis/dopisanie/odczyt, FILE_* ---");
    File f = SPIFFS.open("/t04/modes.txt", FILE_WRITE); // katalog /t04 tworzy się sam
    bool ok = f && f.print("linia1\n") == 7;
    f.close();
    f = SPIFFS.open("/t04/modes.txt", FILE_APPEND);
    ok &= f && f.printf("linia%d\n", 2) == 7;
    f.close();
    f = SPIFFS.open("/t04/modes.txt", FILE_READ);
    String l1 = f.readStringUntil('\n'), l2 = f.readStringUntil('\n');
    ok &= l1 == "linia1" && l2 == "linia2" && !f.available();
    f.close();
    check("FILE_WRITE / FILE_APPEND / FILE_READ (\"w\"/\"a\"/\"r\")", ok);

    f = SPIFFS.open("/t04/modes.txt", "w"); // "w" obcina plik
    f.print("x");
    f.close();
    f = SPIFFS.open("/t04/modes.txt", "r");
    check("\"w\" obcina istniejący plik", f && f.size() == 1);
    f.close();

    f = SPIFFS.open("/t04/seek.bin", "w");
    for (uint32_t i = 0; i < 64; i++) { f.write((uint8_t*)&i, 4); }
    f.close();
    f = SPIFFS.open("/t04/seek.bin", "r");
    uint32_t v = 0;
    ok = f.seek(40 * 4) && f.read((uint8_t*)&v, 4) == 4 && v == 40 && f.position() == 41 * 4;
    f.close();
    check("seek / position / read (binarnie)", ok);
    check("open nieistniejącego pliku do odczytu zwraca pusty File", !SPIFFS.open("/t04/nie_ma.txt", "r"));
}

static void testExistsRemoveRename() {
    Serial.println("\n--- 4. exists / remove / rename (wzorzec tmpfile -> plik docelowy z yoRadio) ---");
    File f = SPIFFS.open(SSIDS_PATH, "w");
    f.print("stara zawartosc\n");
    f.close();
    f = SPIFFS.open(TMP_PATH, "w");
    f.print("nowa zawartosc\n");
    f.close();
    // config.cpp:1244 / netserver.cpp:856: zapis do tmpfile, potem rename na plik docelowy (który już istnieje)
    bool ok = SPIFFS.rename(TMP_PATH, SSIDS_PATH) && !SPIFFS.exists(TMP_PATH);
    f = SPIFFS.open(SSIDS_PATH, "r");
    ok &= f && f.readStringUntil('\n') == "nowa zawartosc";
    f.close();
    check("rename tmpfile -> istniejący plik zastępuje go", ok);
    ok = SPIFFS.remove(SSIDS_PATH) && !SPIFFS.exists(SSIDS_PATH) && !SPIFFS.remove(SSIDS_PATH);
    check("remove / exists / remove nieistniejącego == false", ok);
}

static void testDirectories() {
    Serial.println("\n--- 5. Katalogi: mkdir, openNextFile, isDirectory, name ---");
    bool ok = SPIFFS.mkdir("/t04/dir") && SPIFFS.mkdir("/t04/dir/sub");
    const char* files[] = {"/t04/dir/a.txt", "/t04/dir/b.mp3", "/t04/dir/sub/c.flac"};
    for (const char* p : files) {
        File f = SPIFFS.open(p, "w");
        ok &= (bool)f;
        f.print(p);
        f.close();
    }
    File dir = SPIFFS.open("/t04/dir", "r");
    ok &= dir && dir.isDirectory();
    int nFiles = 0, nDirs = 0;
    bool namesOk = true;
    for (File e = dir.openNextFile(); e; e = dir.openNextFile()) {
        if (e.isDirectory()) {
            nDirs++;
            namesOk &= strcmp(e.name(), "sub") == 0;
        } else {
            nFiles++;
            namesOk &= strcmp(e.name(), "a.txt") == 0 || strcmp(e.name(), "b.mp3") == 0;
            namesOk &= String(e.fullName()).startsWith("/t04/dir/");
        }
    }
    dir.close();
    char d[64];
    snprintf(d, sizeof(d), "(plików %d, katalogów %d)", nFiles, nDirs);
    check("iteracja katalogu: 2 pliki + 1 podkatalog, name() bez ścieżki, fullName() ze ścieżką", ok && nFiles == 2 && nDirs == 1 && namesOk, d);
}

// Uproszczony parseCSV z yoRadio: nazwa \t url \t ovol
static bool parseCSV(const char* line, char* name, char* url, int& ovol) {
    const char* t1 = strchr(line, '\t');
    if (!t1) { return false; }
    const char* t2 = strchr(t1 + 1, '\t');
    if (!t2) { return false; }
    strlcpy(name, line, min((size_t)(t1 - line + 1), (size_t)64));
    strlcpy(url, t1 + 1, min((size_t)(t2 - t1), (size_t)256));
    ovol = atoi(t2 + 1);
    return true;
}

static void testPlaylistIndex() {
    Serial.println("\n--- 6. Wzorzec yoRadio: indeksowanie playlisty (Config::indexPlaylist) i odczyt stacji ---");
    File playlist = SPIFFS.open(PLAYLIST_PATH, "r");
    if (!playlist) {
        check("otwarcie /data/playlist.csv", false, "(brak pliku - uploadfs)");
        return;
    }
    File index = SPIFFS.open(INDEX_PATH, "w");
    char name[64], url[256];
    int ovol, count = 0;
    while (playlist.available()) {
        uint32_t pos = playlist.position();
        if (parseCSV(playlist.readStringUntil('\n').c_str(), name, url, ovol)) {
            index.write((uint8_t*)&pos, 4);
            count++;
        }
    }
    index.close();
    playlist.close();

    // odczyt stacji nr 3 przez indeks (jak Config::loadStation)
    index = SPIFFS.open(INDEX_PATH, "r");
    playlist = SPIFFS.open(PLAYLIST_PATH, "r");
    uint32_t pos = 0;
    bool ok = index.size() == (size_t)count * 4 && index.seek(2 * 4) && index.read((uint8_t*)&pos, 4) == 4 && playlist.seek(pos);
    ok &= parseCSV(playlist.readStringUntil('\n').c_str(), name, url, ovol);
    index.close();
    playlist.close();
    char d[400];
    snprintf(d, sizeof(d), "(%d stacji; nr 3: \"%s\" %s ovol=%d)", count, name, url, ovol);
    check("index.dat zbudowany i stacja nr 3 odczytana przez indeks", ok && count == 5 && strcmp(name, "Łódź Test Radio") == 0 && ovol == 2, d);
}

static void testPointerAndPreferences() {
    Serial.println("\n--- 7. SPIFFS jako fs::FS* (jak _SDplaylistFS) i współpraca z Preferences (/nvs) ---");
    fs::FS* plfs = &SPIFFS;
    File f = plfs->open(PLAYLIST_PATH, "r");
    check("fs::FS* = &SPIFFS: exists/open", plfs->exists(PLAYLIST_PATH) && f && f.size() > 0);
    if (f) { f.close(); }

    Preferences p;
    bool ok = p.begin("t04") && p.putString("k", "wartosc") > 0;
    File g = SPIFFS.open("/t04/z_prefs.txt", "w"); // plik otwarty w trakcie zapisu Preferences
    ok &= p.putUInt("n", 42) == 4 && g.print("ok") == 2;
    g.close();
    ok &= SPIFFS.exists("/nvs/t04.kv") && p.getString("k") == "wartosc" && p.getUInt("n") == 42;
    p.clear();
    p.end();
    check("Preferences i SPIFFS na tym samym LittleFS (plik /nvs/t04.kv widoczny przez SPIFFS)", ok);
}

// ---------------------------------------------------------------------------
static const int CONC_ROUNDS = 20;
static volatile int concDone = 0;
static volatile int concErrors = 0;

static void concFileTask(void* arg) {
    const char id = (char)(uintptr_t)arg;
    char path[32];
    snprintf(path, sizeof(path), "/t04/conc_%c.txt", id);
    SPIFFS.remove(path);
    char line[40];
    for (int i = 0; i < CONC_ROUNDS; i++) {
        File f = SPIFFS.open(path, "a");
        snprintf(line, sizeof(line), "%c:%02d:0123456789abcdef\n", id, i);
        if (!f || f.print(line) != strlen(line)) { concErrors++; }
        f.close();
        if (id == 'p') { // trzecie zadanie miesza zapisy Preferences
            Preferences p;
            p.begin("t04c");
            p.putUInt("i", (uint32_t)i);
            p.end();
        }
    }
    __atomic_add_fetch(&concDone, 1, __ATOMIC_SEQ_CST);
    vTaskDelete(NULL);
}

static void testConcurrency() {
    Serial.println("\n--- 8. Równoczesny dostęp z obu rdzeni (pliki + Preferences) ---");
    uint32_t t0 = millis();
    xTaskCreatePinnedToCore(concFileTask, "fsA", 1024 * 8, (void*)(uintptr_t)'a', 3, NULL, 0); // Pico 1
    xTaskCreatePinnedToCore(concFileTask, "fsB", 1024 * 8, (void*)(uintptr_t)'b', 5, NULL, 1); // Pico 0
    xTaskCreatePinnedToCore(concFileTask, "fsP", 1024 * 8, (void*)(uintptr_t)'p', 3, NULL, 0); // Pico 1
    while (concDone < 3 && millis() - t0 < 60000) { delay(10); }
    bool ok = concDone == 3 && concErrors == 0;
    const char ids[] = {'a', 'b', 'p'};
    for (char id : ids) {
        char path[32];
        snprintf(path, sizeof(path), "/t04/conc_%c.txt", id);
        File f = SPIFFS.open(path, "r");
        int lines = 0;
        while (f && f.available()) {
            String l = f.readStringUntil('\n');
            char expect[32];
            snprintf(expect, sizeof(expect), "%c:%02d:0123456789abcdef", id, lines);
            if (l != expect) { ok = false; }
            lines++;
        }
        if (f) { f.close(); }
        ok &= lines == CONC_ROUNDS;
    }
    Preferences p;
    p.begin("t04c");
    ok &= p.getUInt("i", 999) == (uint32_t)(CONC_ROUNDS - 1);
    p.clear();
    p.end();
    char d[64];
    snprintf(d, sizeof(d), "(3 zadania x %d zapisów w %lu ms)", CONC_ROUNDS, (unsigned long)(millis() - t0));
    check("pliki i Preferences spójne po równoczesnych zapisach", ok, d);
}

static void testThroughput() {
    Serial.println("\n--- 9. Przepustowość: plik 256 KB ---");
    static uint8_t buf[4096];
    const size_t total = 256 * 1024;
    size_t usedBefore = SPIFFS.usedBytes();
    uint32_t t0 = millis();
    File f = SPIFFS.open("/t04/big.bin", "w");
    bool ok = (bool)f;
    for (size_t off = 0; off < total && ok; off += sizeof(buf)) {
        for (size_t i = 0; i < sizeof(buf); i++) { buf[i] = (uint8_t)((off + i) * 13u >> 3); }
        ok &= f.write(buf, sizeof(buf)) == sizeof(buf);
    }
    f.close();
    uint32_t tw = millis() - t0;
    t0 = millis();
    f = SPIFFS.open("/t04/big.bin", "r");
    ok &= f && f.size() == total;
    for (size_t off = 0; off < total && ok; off += sizeof(buf)) {
        ok &= f.read(buf, sizeof(buf)) == (int)sizeof(buf);
        for (size_t i = 0; i < sizeof(buf) && ok; i++) { ok &= buf[i] == (uint8_t)((off + i) * 13u >> 3); }
    }
    f.close();
    uint32_t tr = millis() - t0;
    size_t usedAfter = SPIFFS.usedBytes();
    char d[128];
    snprintf(d, sizeof(d), "(zapis %lu ms = %lu KB/s, odczyt %lu ms = %lu KB/s, used +%u KB)", (unsigned long)tw,
             (unsigned long)(tw ? 256000 / tw : 0), (unsigned long)tr, (unsigned long)(tr ? 256000 / tr : 0),
             (unsigned)((usedAfter - usedBefore) / 1024));
    check("zapis i odczyt 256 KB bez błędów, usedBytes() rośnie", ok && usedAfter > usedBefore, d);
    SPIFFS.remove("/t04/big.bin");
}

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 15000) { delay(10); }

    Serial.println("\n=== Etap 04: SPIFFS -> LittleFS (yoRadio -> RP2350) ===");
    Serial.printf("Plytka (wg kompilacji): %s\n", TEST_BOARD_NAME);

    testMount();
    testUploadedImage();
    testOpenModes();
    testExistsRemoveRename();
    testDirectories();
    testPlaylistIndex();
    testPointerAndPreferences();
    testConcurrency();
    testThroughput();

    Serial.println("\nZawartość systemu plików:");
    listTree("/", 1);
    Serial.printf("total %u B, used %u B\n", (unsigned)SPIFFS.totalBytes(), (unsigned)SPIFFS.usedBytes());

    Serial.printf("\nWYNIK ETAPU 04: %s\n", allOk ? "ZALICZONY" : "NIEZALICZONY");
    Serial.println("Komendy: 'r' = ESP.restart(), 'f' = SPIFFS.format() (potem ponownie uploadfs), 'l' = lista plików.");
}

void loop() {
    if (Serial.available()) {
        int ch = Serial.read();
        if (ch == 'r' || ch == 'R') {
            Serial.println("ESP.restart() ... (zamknij i otwórz monitor ponownie)");
            delay(100);
            ESP.restart();
        } else if (ch == 'f' || ch == 'F') {
            Serial.println(SPIFFS.format() ? "SPIFFS.format() OK - wgraj ponownie obraz: pio run -t uploadfs" : "SPIFFS.format() BLAD");
        } else if (ch == 'l' || ch == 'L') {
            listTree("/", 1);
        }
    }
    delay(10);
}
