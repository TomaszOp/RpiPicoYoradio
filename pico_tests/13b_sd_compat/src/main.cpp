// Etap 13b: nakładka SD w pico_compat (sd_compat.h) – API arduino-esp32 tak, jak używa go core/sdmanager.cpp yoRadio.
//
// Klasa SDManager poniżej to kopia z yoRadio (sdmanager.h/.cpp: start, stop, cardPresent, listSD, indexSDPlaylist)
// z jedną zmianą: root.getNextFileName(&isDir) -> picoGetNextFileName(root, &isDir) (w File arduino-pico nie ma tej
// metody). Ekran, config i display z yoRadio zastąpione prostymi zmiennymi testu.
//
// Sprawdza: montowanie przez nakładkę (SPI1 mimo podanego SPI, jak w yoRadio), cardType/cardSize, wykrywanie karty
// odczytem sektora (cardPresent, co 2 s – TAKŻE w czasie odtwarzania, czyli test blokady między zadaniami),
// listę folderu zapisaną na karcie (/data/playlistsd.csv + indexsd.dat), odtwarzanie przez connecttoFS(sdman, …),
// wyjęcie/włożenie karty (stop + start, jak PR_CHECKSD w yoRadio).
//
// Polecenia (wpisz i Enter): i, l, cd N, up, p N, s, + / -, x, a, w, m
#include <Arduino.h>
#include <SPI.h>
#include <SD.h> // jak sdmanager.h (na Pico fs::SDFS daje nakładka z pico_compat)
#include "sd_diskio.h"
#include "vfs_api.h"
#include "diskio_impl.h"
#include <algorithm>
#include <vector>

#include "Audio.h"

#define PLAYLIST_SD_PATH "/data/playlistsd.csv" // jak core/config.h yoRadio
#define INDEX_SD_PATH    "/data/indexsd.dat"
#define SD_SCAN_DIR      "/music"
#define SDREALSPI        SPI // jak sdmanager.cpp bez SD_SPIPINS (nakładka i tak użyje SPI1)
#define SDSPISPEED       20000000

// ---------------------------------------------------------------------------
// Kopia SDManager z yoRadio (core/sdmanager.h/.cpp)
// ---------------------------------------------------------------------------
class SDManager : public fs::SDFS {
  public:
    bool ready;

  public:
    SDManager(FSImplPtr impl) : fs::SDFS(impl) {}
    bool start();
    void stop();
    bool cardPresent();
    void listSD(File& plSDfile, File& plSDindex, const char* dirname, uint8_t levels);
    void indexSDPlaylist();

  private:
    uint32_t _sdFCount;

  private:
    bool _checkNoMedia(const char* path);
};

SDManager sdman(FSImplPtr(new VFSImpl()));

// zamiast config yoRadio
static char sdDir[128] = "";
static uint16_t sdFirstFile = 1;
static const char* sdRootDir() { return sdman.exists(SD_SCAN_DIR) ? SD_SCAN_DIR : "/"; }

bool SDManager::start() {
    ready = begin(SDC_CS, SDREALSPI, SDSPISPEED);
    vTaskDelay(10);
    if (!ready) ready = begin(SDC_CS, SDREALSPI, SDSPISPEED);
    vTaskDelay(20);
    if (!ready) ready = begin(SDC_CS, SDREALSPI, SDSPISPEED);
    vTaskDelay(50);
    if (!ready) ready = begin(SDC_CS, SDREALSPI, SDSPISPEED);
    return ready;
}

void SDManager::stop() {
    end();
    ready = false;
}

bool SDManager::cardPresent() {
    if (!ready) return false;
    if (sectorSize() < 1) { return false; }
    uint8_t buff[sectorSize()] = {0};
    bool bread = readRAW(buff, 1);
    if (sectorSize() > 0 && !bread) return false;
    return bread;
}

bool SDManager::_checkNoMedia(const char* path) {
    char buf[160];
    if (path[strlen(path) - 1] == '/')
        snprintf(buf, sizeof(buf), "%s%s", path, ".nomedia");
    else
        snprintf(buf, sizeof(buf), "%s/%s", path, ".nomedia");
    return exists(buf);
}

void SDManager::listSD(File& plSDfile, File& plSDindex, const char* dirname, uint8_t levels) {
    (void)levels;
    File root = sdman.open(dirname);
    if (!root) {
        Serial.println("##[ERROR]#\tFailed to open directory");
        return;
    }
    if (!root.isDirectory()) {
        Serial.println("##[ERROR]#\tNot a directory");
        root.close();
        return;
    }
    std::vector<String> dirs, files;
    while (true) {
        bool isDir;
        String path = picoGetNextFileName(root, &isDir); // PICO: zamiast root.getNextFileName(&isDir)
        if (path.isEmpty()) break;
        int slash = path.lastIndexOf('/');
        String name = path.substring(slash + 1);
        if (name.length() == 0 || name[0] == '.') continue;
        if (isDir) {
            if (name == "System Volume Information" || path == "/data") continue;
            if (_checkNoMedia(path.c_str())) continue;
            dirs.push_back(path);
        } else {
            String low = name;
            low.toLowerCase();
            if (low.endsWith(".mp3") || low.endsWith(".m4a") || low.endsWith(".aac") || low.endsWith(".wav") || low.endsWith(".flac")) {
                files.push_back(path);
            }
        }
        if ((dirs.size() + files.size()) % 32 == 0) vTaskDelay(1);
    }
    root.close();
    auto byName = [](const String& x, const String& y) {
        return strcasecmp(x.c_str() + x.lastIndexOf('/') + 1, y.c_str() + y.lastIndexOf('/') + 1) < 0;
    };
    std::sort(dirs.begin(), dirs.end(), byName);
    std::sort(files.begin(), files.end(), byName);

    uint16_t n = 0;
    auto add = [&](const char* name, const char* url) {
        uint32_t pos = plSDfile.position();
        plSDfile.printf("%s\t%s\t0\n", name, url);
        plSDindex.write((uint8_t*)&pos, 4);
        n++;
    };
    if (strcmp(dirname, sdRootDir()) != 0) {
        String parent = dirname;
        parent = parent.substring(0, parent.lastIndexOf('/'));
        if (parent.length() == 0) parent = "/";
        if (!parent.endsWith("/")) parent += "/";
        add("..", parent.c_str());
    }
    for (auto& d : dirs) {
        String name = "[" + d.substring(d.lastIndexOf('/') + 1) + "]";
        add(name.c_str(), (d + "/").c_str());
    }
    sdFirstFile = n + 1;
    for (auto& f : files) {
        add(f.c_str() + f.lastIndexOf('/') + 1, f.c_str());
        _sdFCount++;
    }
    Serial.printf("##[SD]#\t%s: %u folders, %u files\n", dirname, (unsigned)dirs.size(), (unsigned)files.size());
}

void SDManager::indexSDPlaylist() {
    _sdFCount = 0;
    if (exists(PLAYLIST_SD_PATH)) remove(PLAYLIST_SD_PATH);
    if (exists(INDEX_SD_PATH)) remove(INDEX_SD_PATH);
    File playlist = open(PLAYLIST_SD_PATH, "w", true);
    if (!playlist) { return; }
    File index = open(INDEX_SD_PATH, "w", true);
    if (sdDir[0] == '\0' || !exists(sdDir)) strlcpy(sdDir, sdRootDir(), sizeof(sdDir));
    listSD(playlist, index, sdDir, 0);
    index.flush();
    index.close();
    playlist.flush();
    playlist.close();
}

// ---------------------------------------------------------------------------
// Test
// ---------------------------------------------------------------------------
static Audio audio;
static uint8_t volume = 30;
static bool autoPresence = true;
static std::vector<String> urls; // pozycje z /data/playlistsd.csv (jak lista stacji yoRadio w trybie SD)

static void showList() {
    uint32_t t0 = millis();
    sdman.indexSDPlaylist();
    uint32_t tIdx = millis() - t0;
    urls.clear();
    File pl = sdman.open(PLAYLIST_SD_PATH);
    if (!pl) {
        Serial.println("[BLAD] brak /data/playlistsd.csv");
        return;
    }
    Serial.printf("Folder %s (lista zapisana na karcie w %lu ms, pierwszy plik: nr %u):\n", sdDir, (unsigned long)tIdx, sdFirstFile);
    while (pl.available()) {
        String line = pl.readStringUntil('\n');
        int t1 = line.indexOf('\t'), t2 = line.indexOf('\t', t1 + 1);
        if (t1 < 0 || t2 < 0) { continue; }
        urls.push_back(line.substring(t1 + 1, t2));
        if (urls.size() <= 200) { Serial.printf("  %3u %s\n", (unsigned)urls.size(), line.substring(0, t1).c_str()); }
    }
    pl.close();
    File ix = sdman.open(INDEX_SD_PATH);
    Serial.printf("  pozycji: %u, indeks %u B (4 B na pozycję)\n", (unsigned)urls.size(), ix ? (unsigned)ix.size() : 0);
    if (ix) { ix.close(); }
}

static bool argIndex(const String& arg, int& idx) {
    idx = arg.toInt() - 1;
    if (idx < 0 || idx >= (int)urls.size()) {
        Serial.println("Zły numer – najpierw l (lista)");
        return false;
    }
    return true;
}

static void info() {
    static const char* T[] = {"brak", "MMC", "SD", "SDHC/SDXC", "nieznany"};
    sdcard_type_t t = sdman.cardType();
    uint32_t t0 = millis();
    Serial.printf("Karta: ready %d, cardType %s, cardSize %.1f GB, sectorSize %u, numSectors %u, total %.1f GB (%lu ms)\n",
                  sdman.ready, T[t], sdman.cardSize() / 1e9, (unsigned)sdman.sectorSize(), (unsigned)sdman.numSectors(),
                  sdman.totalBytes() / 1e9, (unsigned long)(millis() - t0));
    // usedBytes() celowo pominięte: liczy wolne miejsce (czyta całą tablicę FAT – na dużej karcie kilkanaście sekund)
}

static void writeTest() {
    const char* path = "/data/test13b/podfolder/test.txt"; // open(..., "w", true) tworzy brakujące foldery
    File f = sdman.open(path, "w", true);
    if (!f) {
        Serial.println("[BLAD] open(path, \"w\", true) – plik nie utworzony");
        return;
    }
    f.println("test nakładki SD yoRadio Pico");
    f.close();
    bool ok = sdman.exists(path);
    sdman.remove(path);
    sdman.rmdir("/data/test13b/podfolder");
    sdman.rmdir("/data/test13b");
    Serial.printf("Zapis z tworzeniem folderów: %s\n", ok ? "OK" : "BŁĄD");
}

static void onAudioInfo(Audio::msg_t m) {
    Serial.printf("  [audio %d] %s\n", (int)m.e, m.msg ? m.msg : "");
}

static void command(String line) {
    line.trim();
    int sp = line.indexOf(' ');
    String cmd = sp < 0 ? line : line.substring(0, sp);
    String arg = sp < 0 ? "" : line.substring(sp + 1);
    int idx;
    if (cmd == "i") {
        info();
    } else if (cmd == "l") {
        showList();
    } else if (cmd == "cd" && argIndex(arg, idx)) {
        if (urls[idx].endsWith("/")) {
            strlcpy(sdDir, urls[idx].c_str(), sizeof(sdDir));
            if (strlen(sdDir) > 1) { sdDir[strlen(sdDir) - 1] = 0; } // bez „/” na końcu, jak config.sdDir
            showList();
        } else {
            Serial.println("To nie folder");
        }
    } else if (cmd == "up") {
        String d = sdDir;
        int p = d.lastIndexOf('/');
        strlcpy(sdDir, p <= 0 ? "/" : d.substring(0, p).c_str(), sizeof(sdDir));
        showList();
    } else if (cmd == "p" && argIndex(arg, idx)) {
        if (urls[idx].endsWith("/")) {
            Serial.println("To folder – użyj cd");
        } else {
            Serial.printf("Odtwarzanie: %s\n", urls[idx].c_str());
            if (!audio.connecttoFS(sdman, urls[idx].c_str())) { Serial.println("[BLAD] connecttoFS (FLAC nieobsługiwany)"); }
        }
    } else if (cmd == "s") {
        audio.stopSong();
    } else if (cmd == "+" || cmd == "-") {
        volume = cmd == "+" ? min(100, volume + 10) : (volume >= 10 ? volume - 10 : 0);
        audio.setVolume(volume);
    } else if (cmd == "x") {
        uint32_t t0 = micros();
        bool p = sdman.cardPresent();
        Serial.printf("cardPresent(): %s (%lu us)\n", p ? "JEST" : "BRAK", (unsigned long)(micros() - t0));
    } else if (cmd == "a") {
        autoPresence = !autoPresence;
        Serial.printf("Sprawdzanie obecności co 2 s: %s\n", autoPresence ? "wł." : "wył.");
    } else if (cmd == "w") {
        writeTest();
    } else if (cmd == "m") {
        sdman.stop();
        Serial.printf("start(): %s\n", sdman.start() ? "OK" : "BŁĄD");
    } else if (cmd.length()) {
        Serial.println("Polecenia: i, l, cd N, up, p N, s, + / -, x, a, w, m");
    }
}

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 15000) { delay(10); }
    Serial.println("\n=== Etap 13b: nakładka SD w pico_compat (API arduino-esp32 dla sdmanager yoRadio) ===");
    Serial.printf("Kompilacja: %s %s | pico_audio %s | pico_compat %s | arduino-pico %s\n", __DATE__, __TIME__, Audio::buildStamp(),
                  picoCompatBuildStamp(), ARDUINO_PICO_VERSION_STR);
    Serial.printf("Karta: SPI1 SCK %d MOSI %d MISO %d, CS %d (SDC_CS)\n", PICO_SD_SCK, PICO_SD_MOSI, PICO_SD_MISO, SDC_CS);
    Audio::audio_info_callback = onAudioInfo;
    audio.setPinout(I2S_BCLK, I2S_LRC, I2S_DOUT);
    audio.setVolumeSteps(100);
    audio.setVolume(volume);

    uint32_t ts = millis();
    bool ok = sdman.start();
    Serial.printf("sdman.start(): %s (%lu ms)\n", ok ? "OK" : "BŁĄD – sprawdź kartę", (unsigned long)(millis() - ts));
    if (ok) {
        info();
        showList();
    }
    Serial.println("Polecenia: i, l, cd N, up, p N, s, + / -, x, a, w, m (wpisz i Enter)");
}

void loop() {
    audio.loop();
    static String line;
    while (Serial.available()) {
        char c = (char)Serial.read();
        if (c == '\n' || c == '\r') {
            if (line.length()) {
                Serial.println();
                command(line);
            }
            line = "";
        } else if (c == 8 || c == 127) {
            if (line.length()) {
                line.remove(line.length() - 1);
                Serial.print("\b \b");
            }
        } else {
            line += c;
            Serial.print(c);
        }
    }
    // Jak PR_CHECKSD w yoRadio: co 2 s, także w czasie odtwarzania (odczyt sektora w loop(), odczyt pliku w zadaniu audio
    // – test blokady w nakładce). Brak karty: stop(); potem próby start() co 4 s.
    static uint32_t lastCheck = 0, lastStart = 0;
    if (autoPresence && millis() - lastCheck > 2000) {
        lastCheck = millis();
        if (sdman.ready && !sdman.cardPresent()) {
            Serial.println("[SD] karta wyjęta – stop()");
            audio.stopSong();
            sdman.stop();
        } else if (!sdman.ready && millis() - lastStart > 4000) {
            lastStart = millis();
            if (sdman.start()) {
                Serial.println("[SD] karta włożona – start() OK");
                showList();
            }
        }
    }
    static uint32_t lastStat = 0;
    if (audio.isRunning() && millis() - lastStat > 5000) {
        lastStat = millis();
        Serial.printf("  [%lu/%lu s] gra, niedopełnienia I2S %lu, heap %lu B\n", (unsigned long)audio.getAudioCurrentTime(),
                      (unsigned long)audio.getAudioFileDuration(), (unsigned long)audio.diagUnderruns(), (unsigned long)rp2040.getFreeHeap());
    }
    delay(5);
}
