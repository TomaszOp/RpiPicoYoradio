// Etap 13: karta SD przez zwykłe SPI1 (moduł microSD 3,3 V bez pinu wykrywania karty) – przygotowanie trybu SD yoRadio.
//
// Sprawdza: montowanie (arduino-pico SD/SDFS na SdFat), informacje o karcie, przeglądanie folderów jak yoRadio
// (start z /music, jeśli jest, inaczej /), szybkość odczytu, odtwarzanie MP3/AAC z karty przez pico_audio
// (connecttoFS, jak Player w yoRadio), wykrywanie obecności karty bez pinu CD jak w wersji ESP32 (odczyt surowego
// sektora – SDManager::cardPresent()), zapis na kartę (yoRadio zapisuje tam listę folderu /data/playlistsd.csv).
//
// Polecenia (wpisz i Enter):
//   i          – informacje o karcie
//   l          – lista bieżącego folderu (numery do cd / r / p)
//   cd N       – wejdź do folderu nr N      up – folder wyżej
//   r N        – szybkość odczytu pliku nr N
//   p N        – odtwarzaj plik nr N (MP3/AAC)        s – stop
//   + / -      – głośność
//   x          – sprawdź obecność karty teraz (odczyt sektora 0)
//   a          – automatyczne sprawdzanie obecności co 2 s wł./wył. (tylko gdy nic nie gra)
//   w          – test zapisu: /data/test13.txt (zapis, odczyt, usunięcie)
//   m          – zamontuj kartę ponownie
#include <Arduino.h>
#include <SD.h>
#include <vector>

#include "Audio.h"

static Audio audio;
static bool mounted = false;
static uint32_t mountHz = 0;
static String curDir = "/";
static std::vector<String> names;   // pełne ścieżki pozycji z ostatniej listy
static std::vector<bool> isDir;
static bool autoPresence = true;
static bool lastPresent = false;
static uint8_t volume = 30;

// Dostęp do SdFat pod SDFS (getImpl()/getFs() są chronione; klasa SDClass z SD.h jest ich „przyjacielem”).
// Pochodne klasy pomocnicze dają dostęp do składowych protected – potrzebne do odczytu surowego sektora.
struct FSAccess : fs::FS {
    static fs::FSImplPtr impl(fs::FS& f) { return static_cast<FSAccess&>(f).getImpl(); }
};
struct SDFSAccess : sdfs::SDFSImpl {
    static SdFat* fat(sdfs::SDFSImpl* p) { return static_cast<SDFSAccess*>(p)->getFs(); }
};
static SdFat* sdFat() {
    return SDFSAccess::fat(static_cast<sdfs::SDFSImpl*>(FSAccess::impl(SDFS).get()));
}

// Jak SDManager::cardPresent() w yoRadio ESP32: karta jest, jeśli da się odczytać surowy sektor
static bool cardPresent() {
    if (!mounted) { return false; }
    static uint8_t buf[512];
    return sdFat()->card()->readSector(0, buf);
}

static bool mountCard() {
    SD.end();
    const uint32_t speeds[] = {20000000, 10000000, 4000000};
    for (uint32_t hz : speeds) {
        uint32_t t0 = millis();
        if (SD.begin(SD_CS, SD_SCK_HZ(hz), SPI1)) {
            mountHz = hz;
            Serial.printf("Karta zamontowana: SPI1 %lu MHz (%lu ms)\n", (unsigned long)(hz / 1000000), (unsigned long)(millis() - t0));
            mounted = true;
            return true;
        }
        Serial.printf("  montowanie przy %lu MHz: nieudane\n", (unsigned long)(hz / 1000000));
    }
    mounted = false;
    Serial.println("[BLAD] karta nie zamontowana – sprawdź podłączenie, zasilanie 3,3 V i format (FAT32/exFAT)");
    return false;
}

static void info() {
    if (!mounted) {
        Serial.println("Karta nie zamontowana (m – ponów)");
        return;
    }
    static const char* TYPES[] = {"?", "SD1", "SD2", "SDHC/SDXC"};
    uint8_t t = SD.type();
    Serial.printf("Karta: typ %s, system plików FAT%u, rozmiar %.1f GB, klaster %u B, SPI1 %lu MHz\n", t < 4 ? TYPES[t] : "?", SD.fatType(),
                  SD.size64() / 1e9, (unsigned)SD.clusterSize(), (unsigned long)(mountHz / 1000000));
}

static void listDir() {
    names.clear();
    isDir.clear();
    File dir = SD.open(curDir.c_str());
    if (!dir || !dir.isDirectory()) {
        Serial.printf("[BLAD] nie można otworzyć folderu %s\n", curDir.c_str());
        return;
    }
    uint32_t t0 = millis();
    Serial.printf("Folder %s:\n", curDir.c_str());
    int nd = 0, nf = 0;
    while (true) {
        File f = dir.openNextFile();
        if (!f) { break; }
        String path = curDir + (curDir.endsWith("/") ? "" : "/") + f.name();
        bool d = f.isDirectory();
        names.push_back(path);
        isDir.push_back(d);
        if (names.size() <= 200) {
            if (d) {
                Serial.printf("  %3u [folder] %s\n", (unsigned)names.size(), f.name());
            } else {
                Serial.printf("  %3u %s (%lu KB)\n", (unsigned)names.size(), f.name(), (unsigned long)(f.size() / 1024));
            }
        }
        d ? nd++ : nf++;
        f.close();
    }
    dir.close();
    Serial.printf("  %d folderów, %d plików, odczyt listy %lu ms%s\n", nd, nf, (unsigned long)(millis() - t0),
                  names.size() > 200 ? " (pokazane pierwsze 200)" : "");
}

static bool argIndex(const String& arg, int& idx) {
    idx = arg.toInt() - 1;
    if (idx < 0 || idx >= (int)names.size()) {
        Serial.println("Zły numer – najpierw l (lista)");
        return false;
    }
    return true;
}

static void readSpeed(int idx) {
    File f = SD.open(names[idx].c_str());
    if (!f || f.isDirectory()) {
        Serial.println("[BLAD] to nie plik");
        return;
    }
    static uint8_t buf[32768];
    uint32_t total = 0, t0 = micros();
    while (total < 4u * 1024 * 1024) {
        size_t n = f.read(buf, sizeof(buf));
        if (n == 0) { break; }
        total += n;
    }
    uint32_t us = micros() - t0;
    f.close();
    Serial.printf("Odczyt %lu KB w %lu ms = %lu KB/s (MP3 320 kbit/s potrzebuje 40 KB/s)\n", (unsigned long)(total / 1024),
                  (unsigned long)(us / 1000), us ? (unsigned long)((uint64_t)total * 1000000 / us / 1024) : 0);
}

static void writeTest() {
    SD.mkdir("/data");
    const char* path = "/data/test13.txt";
    File f = SD.open(path, FILE_WRITE);
    if (!f) {
        Serial.println("[BLAD] zapis: nie można utworzyć pliku");
        return;
    }
    uint32_t t0 = millis();
    for (int i = 0; i < 100; i++) { f.printf("linia %d – test zapisu yoRadio Pico\n", i); }
    f.close();
    uint32_t tw = millis() - t0;
    f = SD.open(path);
    size_t sz = f ? f.size() : 0;
    String first = f ? f.readStringUntil('\n') : "";
    if (f) { f.close(); }
    bool rm = SD.remove(path);
    Serial.printf("Zapis: %u B w %lu ms, odczyt: „%s”, usunięcie %s\n", (unsigned)sz, (unsigned long)tw, first.c_str(), rm ? "OK" : "BŁĄD");
}

static void play(int idx) {
    if (isDir[idx]) {
        Serial.println("To folder – użyj cd");
        return;
    }
    Serial.printf("Odtwarzanie: %s\n", names[idx].c_str());
    if (!audio.connecttoFS(SDFS, names[idx].c_str())) { Serial.println("[BLAD] connecttoFS"); }
}

static void onAudioInfo(Audio::msg_t m) {
    Serial.printf("  [audio %d] %s\n", (int)m.e, m.msg ? m.msg : "");
}

static void command(String line) {
    line.trim();
    if (!line.length()) { return; }
    int sp = line.indexOf(' ');
    String cmd = sp < 0 ? line : line.substring(0, sp);
    String arg = sp < 0 ? "" : line.substring(sp + 1);
    int idx;
    if (cmd == "i") {
        info();
    } else if (cmd == "l") {
        listDir();
    } else if (cmd == "cd" && argIndex(arg, idx)) {
        if (isDir[idx]) {
            curDir = names[idx];
            listDir();
        } else {
            Serial.println("To nie folder");
        }
    } else if (cmd == "up") {
        int p = curDir.lastIndexOf('/');
        curDir = p <= 0 ? "/" : curDir.substring(0, p);
        listDir();
    } else if (cmd == "r" && argIndex(arg, idx)) {
        readSpeed(idx);
    } else if (cmd == "p" && argIndex(arg, idx)) {
        play(idx);
    } else if (cmd == "s") {
        audio.stopSong();
        Serial.println("Stop");
    } else if (cmd == "+" || cmd == "-") {
        volume = cmd == "+" ? min(100, volume + 10) : (volume >= 10 ? volume - 10 : 0);
        audio.setVolume(volume);
    } else if (cmd == "x") {
        uint32_t t0 = micros();
        bool p = cardPresent();
        Serial.printf("Obecność karty (odczyt sektora 0): %s, %lu us\n", p ? "JEST" : "BRAK", (unsigned long)(micros() - t0));
    } else if (cmd == "a") {
        autoPresence = !autoPresence;
        Serial.printf("Automatyczne sprawdzanie obecności: %s\n", autoPresence ? "wł." : "wył.");
    } else if (cmd == "w") {
        writeTest();
    } else if (cmd == "m") {
        mountCard();
        info();
    } else {
        Serial.println("Polecenia: i, l, cd N, up, r N, p N, s, + / -, x, a, w, m");
    }
}

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 15000) { delay(10); }
    Serial.println("\n=== Etap 13: karta SD przez SPI1 (yoRadio na Pico 2 W) ===");
    Serial.printf("Kompilacja: %s %s | pico_audio %s | pico_compat %s | arduino-pico %s\n", __DATE__, __TIME__, Audio::buildStamp(),
                  picoCompatBuildStamp(), ARDUINO_PICO_VERSION_STR);
    Serial.printf("Piny SD (SPI1): SCK %d, MOSI %d, MISO %d, CS %d | I2S BCLK %d LRC %d DIN %d\n", SD_SCK, SD_MOSI, SD_MISO, SD_CS, I2S_BCLK,
                  I2S_LRC, I2S_DOUT);
    if (!pico_compat::spiSetPins(SPI1, SD_SCK, SD_MISO, SD_MOSI)) { Serial.println("[BLAD] piny spoza SPI1"); }

    Audio::audio_info_callback = onAudioInfo;
    audio.setPinout(I2S_BCLK, I2S_LRC, I2S_DOUT);
    audio.setVolumeSteps(100);
    audio.setVolume(volume);

    if (mountCard()) {
        info();
        curDir = SD.exists("/music") ? "/music" : "/"; // jak Config::sdRootDir() w yoRadio
        listDir();
        lastPresent = true;
    }
    Serial.println("Polecenia: i, l, cd N, up, r N, p N, s, + / -, x, a, w, m (wpisz i Enter)");
}

void loop() {
    audio.loop(); // zdarzenia pico_audio (koniec pliku itd.)
    static String line;
    while (Serial.available()) {
        char c = (char)Serial.read();
        // Echo wpisywanych znaków (monitor PlatformIO domyślnie ich nie pokazuje)
        if (c == '\n' || c == '\r') {
            if (line.length()) {
                Serial.println();
                command(line);
            }
            line = "";
        } else if (c == 8 || c == 127) { // Backspace
            if (line.length()) {
                line.remove(line.length() - 1);
                Serial.print("\b \b");
            }
        } else {
            line += c;
            Serial.print(c);
        }
    }
    // Obecność karty co 2 s (jak PR_CHECKSD w yoRadio). Nie w czasie odtwarzania: SdFat nie jest bezpieczny dla dwóch
    // zadań naraz (odczyt pliku w zadaniu audio) – w yoRadio trzeba będzie to zabezpieczyć blokadą w nakładce SD.
    static uint32_t lastCheck = 0;
    if (autoPresence && millis() - lastCheck > 2000 && !audio.isRunning()) {
        lastCheck = millis();
        bool p = cardPresent();
        if (!p && lastPresent) { Serial.println("[SD] karta wyjęta (odczyt sektora nieudany)"); }
        if (!p && !mounted) {
            static uint32_t lastMount = 0;
            if (millis() - lastMount > 4000) { // próba ponownego montowania po włożeniu karty
                lastMount = millis();
                SD.end(); // bez tego SDFS uznaje kartę za zamontowaną i nie inicjuje jej od nowa (pętla wyjęta/włożona)
                if (SD.begin(SD_CS, SD_SCK_HZ(mountHz ? mountHz : 10000000), SPI1)) {
                    mounted = true;
                    p = true;
                    Serial.println("[SD] karta włożona – zamontowana ponownie");
                }
            }
        }
        if (!p && mounted) {
            mounted = false;
            SD.end();
        }
        lastPresent = p;
    }
    static uint32_t lastStat = 0;
    if (audio.isRunning() && millis() - lastStat > 5000) {
        lastStat = millis();
        Serial.printf("  [%lu/%lu s] gra, niedopełnienia I2S %lu, heap %lu B\n", (unsigned long)audio.getAudioCurrentTime(),
                      (unsigned long)audio.getAudioFileDuration(), (unsigned long)audio.diagUnderruns(), (unsigned long)rp2040.getFreeHeap());
    }
    delay(5);
}
