// Etap 07a2 = kopia 07a z NOWĄ wersją pico_compat: EEPROM (ustawienia) w pamięci I2C 24LC128 zamiast we flash.
// Cel: krok w2 (EEPROM.commit() w trakcie odtwarzania) nie może już wyłączać przerwań ani dawać trzasku.
// Stara wersja testu (ustawienia we flash): pico_tests/07a_audio_file.
//
// Etap 07a: wrapper Audio (pico_audio, na arduino-audio-tools 1.2.6) – odtwarzanie plików z LittleFS przez I2S
// na MAX98357A. Wzorce jak w yoRadio: Audio::audio_info_callback, setPinout, setVolumeSteps(100), setVolume,
// setTone (dB), setBalance (-16..16), forceMono, connecttoFS, getVUlevel, getAudioCurrentTime/Duration.
//
// Komendy: n – następny plik, p – pauza/wznowienie, + / - – głośność, t – barwa (presety), b – balans (presety),
//          m – mono wł./wył., s – przewinięcie +5 s, w – zapis do flash w trakcie odtwarzania: krok w1 Preferences
//          (LittleFS), potem w2 EEPROM.commit() (pomiar czasu z wyłączonymi przerwaniami), 1 / 2 – tylko w1 / tylko w2,
//          c – tabela obciążenia zadań, r – restart.
#include <Arduino.h>
#include <EEPROM.h>
#include <Preferences.h>
#include <SPIFFS.h>
#include <pico/time.h>

#include "Audio.h"

#if defined(ARDUINO_ADAFRUIT_FEATHER_RP2350_HSTX)
#define TEST_BOARD_NAME "Adafruit Feather RP2350 HSTX (bez Wi-Fi)"
#elif defined(ARDUINO_RASPBERRY_PI_PICO_2W)
#define TEST_BOARD_NAME "Raspberry Pi Pico 2 W"
#else
#define TEST_BOARD_NAME "inna plytka RP2350"
#endif

static Audio audio;
static const char* FILES[] = {"/audio/t1_mp3_128k.mp3", "/audio/t2_mp3_320k.mp3", "/audio/t3_aaclc_128k.aac"};
static const int NFILES = sizeof(FILES) / sizeof(FILES[0]);
static int current = -1;
static volatile bool eofFlag = false;
static uint8_t volume = 40;
static int tonePreset = 0, balPreset = 0;
static bool mono = false;

// Zdarzenia jak w yoRadio (core/audiohandlers.h: my_audio_info)
static void onAudioInfo(Audio::msg_t m) {
    const char* names[] = {"info", "id3", "eof", "name", "icydesc", "title", "bitrate", "icyurl", "icylogo", "lasthost", "image", "lyrics", "log"};
    Serial.printf("  [zdarzenie %s] %s\n", (m.e >= 0 && m.e <= Audio::evt_log) ? names[m.e] : "?", m.msg ? m.msg : "");
    if (m.e == Audio::evt_eof) { eofFlag = true; }
}

// ---------------------------------------------------------------------------
// Obciążenie CPU z liczników FreeRTOS (configGENERATE_RUN_TIME_STATS w arduino-pico)
// ---------------------------------------------------------------------------
// Licznik czasu FreeRTOS w arduino-pico = time_us_32() (mikrosekundy). Każde zadanie ma własny licznik czasu wykonania.
// W FreeRTOS SMP zadania bezczynności (IDLE0, IDLE1) NIE są przypięte do rdzeni – każde może działać na dowolnym rdzeniu,
// więc z ich liczników da się policzyć tylko obciążenie całkowite. Obciążenie rdzeni liczymy z zadań przypiętych
// (maska powinowactwa = jeden rdzeń); zadania nieprzypięte pokazujemy osobno.
static const int MAX_TASKS = 32;
static uint32_t lastTotal = 0;

static void cpuLoad(float& total, float& core0, float& core1, float& unpinned, float& audioLoad) {
    static TaskStatus_t st[MAX_TASKS];
    static TaskHandle_t prevH[MAX_TASKS];
    static uint32_t prevC[MAX_TASKS];
    static int prevN = 0;
    uint32_t now = 0;
    UBaseType_t n = uxTaskGetSystemState(st, MAX_TASKS, &now);
    uint32_t idle = 0, c0 = 0, c1 = 0, un = 0, aud = 0;
    for (UBaseType_t i = 0; i < n; i++) {
        uint32_t prev = 0; // przyrost licznika od poprzedniego pomiaru (zadania mogą powstawać i znikać)
        for (int j = 0; j < prevN; j++) {
            if (prevH[j] == st[i].xHandle) {
                prev = prevC[j];
                break;
            }
        }
        uint32_t d = st[i].ulRunTimeCounter - prev;
        const char* nm = st[i].pcTaskName;
        UBaseType_t mask = st[i].uxCoreAffinityMask & 3;
        if (strncmp(nm, "IDLE", 4) == 0) {
            idle += d;
        } else if (mask == 1) {
            c0 += d;
        } else if (mask == 2) {
            c1 += d;
        } else {
            un += d;
        }
        if (strcmp(nm, "audio") == 0) { aud = d; }
    }
    prevN = (int)n;
    for (UBaseType_t i = 0; i < n; i++) {
        prevH[i] = st[i].xHandle;
        prevC[i] = st[i].ulRunTimeCounter;
    }
    uint32_t dt = now - lastTotal; // czas rzeczywisty (us) w okresie pomiaru
    bool ok = lastTotal && dt;
    lastTotal = now;
    total = ok ? 100.0f - 100.0f * (float)idle / (2.0f * dt) : 0; // średnio na 2 rdzenie
    core0 = ok ? 100.0f * (float)c0 / dt : 0;
    core1 = ok ? 100.0f * (float)c1 / dt : 0;
    unpinned = ok ? 100.0f * (float)un / dt : 0;
    audioLoad = ok ? 100.0f * (float)aud / dt : 0;
}

static void printTaskTable() {
    static char buf[1024];
    vTaskGetRunTimeStats(buf);
    Serial.println("Zadanie\t\tczas\t\t%");
    Serial.print(buf);
}

static void playNext() {
    current = (current + 1) % NFILES;
    Serial.printf("\n>>> Odtwarzanie %d/%d: %s\n", current + 1, NFILES, FILES[current]);
    Serial.println("    0-5 s: tylko LEWY 440 Hz | 5-10 s: tylko PRAWY 660 Hz | 10-20 s: przemiatanie 50 Hz-12 kHz | 20-30 s: 100 Hz + 1 kHz + 8 kHz");
    audio.diagReset();
    eofFlag = false;
    if (!audio.connecttoFS(SPIFFS, FILES[current], -1)) { Serial.println("[BLAD] connecttoFS"); }
}

static void applyTone() {
    // jak Player::setTone(): wartości w dB po uiToDb()
    const float presets[][3] = {{0, 0, 0}, {6, 0, 0}, {-20, 0, 0}, {0, 0, 6}, {0, 0, -20}, {0, -20, 0}};
    const char* names[] = {"płasko", "bas +6 dB", "bas -20 dB", "soprany +6 dB", "soprany -20 dB", "środek -20 dB"};
    audio.setTone(presets[tonePreset][0], presets[tonePreset][1], presets[tonePreset][2]);
    Serial.printf("Barwa: %s (najlepiej słychać w 20-30 s: 100 Hz / 1 kHz / 8 kHz)\n", names[tonePreset]);
}

static void applyBalance() {
    const float presets[] = {0, -16, 16};
    const char* names[] = {"środek", "-16 (ściszony PRAWY)", "+16 (ściszony LEWY)"};
    audio.setBalance(presets[balPreset]);
    Serial.printf("Balans: %s\n", names[balPreset]);
}

// Pomiar czasu z wyłączonymi przerwaniami: zegar sprzętowy co 1 ms, procedura w RAM zapisuje najdłuższy odstęp
// między wywołaniami. Przy zapisie do flash przerwania są wyłączone na obu rdzeniach (EEPROM/LittleFS + idleOtherCore
// w arduino-pico), więc ten odstęp = jak długo przerwanie DMA I2S nie mogło przestawić bufora.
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

// Jeden krok testu zapisu: 1 = tylko Preferences (LittleFS), 2 = tylko EEPROM.commit()
static void flashWriteStep(int step) {
    uint32_t cnt, frames;
    audio.diagI2SBuffers(cnt, frames);
    uint32_t dmaBufUs = (uint32_t)((uint64_t)frames * 1000000ULL / (audio.getSampleRate() ? audio.getSampleRate() : 44100));
    delay(300); // pomiar od czystego stanu
    uint32_t under0 = audio.diagUnderruns();
    audio.diagReset();
    irqMaxGapUs = 0;
    uint32_t t0 = micros();
    if (step == 1) {
        Preferences p;
        p.begin("t07");
        p.putUInt("n", p.getUInt("n", 0) + 1);
        p.end();
    } else {
        EEPROM.write(10, (uint8_t)(EEPROM.read(10) + 1));
        EEPROM.commit();
    }
    uint32_t tOp = micros() - t0;
    delay(300);
    uint32_t blocked = irqMaxGapUs > 1000 ? irqMaxGapUs - 1000 : 0;
    Serial.printf("w%d %s: %lu ms | przerwania wyłączone maks. %lu.%lu ms | bufor DMA %lu ms (%lu x %lu ramek) | "
                  "przerwa w podawaniu %lu ms | niedopełnienia I2S +%lu (przed: %lu)\n",
                  step, step == 1 ? "Preferences put (flash)" : (EEPROM.backend() == EEPROMCompat::I2C ? "EEPROM.commit() (I2C)" : "EEPROM.commit() (flash)"), (unsigned long)(tOp / 1000), (unsigned long)(blocked / 1000),
                  (unsigned long)(blocked % 1000 / 100), (unsigned long)(dmaBufUs / 1000), (unsigned long)cnt, (unsigned long)frames,
                  (unsigned long)(audio.diagMaxGapUs() / 1000), (unsigned long)audio.diagUnderruns(), (unsigned long)under0);
    Serial.printf(">>> WYNIK w%d: %s\n", step,
                  blocked >= dmaBufUs ? "RYZYKO TRZASKU: przerwania wyłączone dłużej niż jeden bufor DMA"
                                      : "przerwania wyłączone krócej niż jeden bufor DMA (trzasku nie powinno być)");
}

static void flashWriteTest(int which) {
    Serial.println("\n=========== TEST zapisu do flash w trakcie odtwarzania (ryzyko z etapu 03) ===========");
    Serial.println("Uwaga: niedopełnienie I2S liczy tylko wstawienie bufora ciszy; odtworzenie pamięci za buforem");
    Serial.println("(przerwanie DMA spóźnione o więcej niż jeden bufor) NIE jest liczone – słychać je jako trzask.");
    if (which == 0 || which == 1) { flashWriteStep(1); }
    if (which == 0) { delay(1500); }
    if (which == 0 || which == 2) { flashWriteStep(2); }
    Serial.println("Posłuchaj: przy którym kroku (w1 / w2) był trzask?");
    Serial.println("=====================================================================================");
}

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 15000) { delay(10); }
    Serial.println("\n=== Etap 07a2: Audio z pliku + ustawienia w EEPROM I2C (24LC128) ===");
    Serial.printf("Plytka (wg kompilacji): %s, I2S BCLK %d LRC %d DIN %d\n", TEST_BOARD_NAME, I2S_BCLK, I2S_LRC, I2S_DOUT);

    if (!SPIFFS.begin(true)) { Serial.println("[BLAD] LittleFS"); }
    for (int i = 0; i < NFILES; i++) {
        File f = SPIFFS.open(FILES[i], "r");
        Serial.printf("  %s: %s (%u B)\n", FILES[i], f ? "OK" : "BRAK - wykonaj pio run -t uploadfs", f ? (unsigned)f.size() : 0);
        if (f) { f.close(); }
    }
    EEPROM.begin(1024);
    Serial.printf("Ustawienia (EEPROM): %s%s\n", EEPROM.backendName(),
                  EEPROM.backend() == EEPROMCompat::I2C ? "" : " – pamięć I2C nie wykryta, test w2 pokaże zapis do flash jak w 07a");
    add_repeating_timer_us(-1000, irqProbe, nullptr, &irqTimer); // pomiar czasu z wyłączonymi przerwaniami (test w)

    Audio::audio_info_callback = onAudioInfo; // jak main.cpp yoRadio
    if (!audio.setPinout(I2S_BCLK, I2S_LRC, I2S_DOUT)) { Serial.println("[BLAD] setPinout (piny I2S)"); }
    audio.setVolumeSteps(100); // jak Player::init()
    audio.setVolume(volume);
    applyTone();
    applyBalance();
    audio.forceMono(mono);
    Serial.println("Komendy: n p + - t b m s w 1 2 c r (opis na początku main.cpp i w README)");
    float a0, a1, a2, a3, a4;
    cpuLoad(a0, a1, a2, a3, a4); // inicjalizacja liczników
    playNext();
}

void loop() {
    static uint32_t lastPrint = 0;
    // Zdarzenia pico_audio (koniec pliku itd.) od 2026-11-29 idą przez kolejkę i są wywoływane w audio.loop(),
    // jak w yoRadio (Player::loop). Bez tego nie przychodzi zdarzenie eof i nie startuje następny plik.
    audio.loop();
    if (eofFlag) {
        eofFlag = false;
        Serial.printf("Koniec pliku. Przerwy: %lu (najdłuższa %lu ms), niedopełnienia I2S: %lu, próbki z przesterem: %lu\n",
                      (unsigned long)audio.diagGaps(), (unsigned long)(audio.diagMaxGapUs() / 1000), (unsigned long)audio.diagUnderruns(),
                      (unsigned long)audio.diagClipped());
        playNext();
    }
    if (millis() - lastPrint > 5000) {
        lastPrint = millis();
        float tot = 0, c0 = 0, c1 = 0, unp = 0, aud = 0;
        cpuLoad(tot, c0, c1, unp, aud);
        // Własny pomiar zadania audio (niezależny od liczników FreeRTOS): praca = czas w copy() - czekanie na I2S
        static uint32_t pCopy = 0, pWait = 0, pWr = 0, pT = 0;
        uint32_t cUs, wUs, iUs;
        bool eqOn;
        audio.diagTiming(cUs, wUs, iUs, eqOn);
        uint32_t nowUs = micros(), dT = nowUs - pT;
        float busy = (pT && dT) ? 100.0f * (float)((cUs - pCopy) - (wUs - pWait)) / dT : 0;
        float i2sPart = (pT && dT) ? 100.0f * (float)(iUs - pWr) / dT : 0;
        pCopy = cUs;
        pWait = wUs;
        pWr = iUs;
        pT = nowUs;
        Serial.printf("           audio (pomiar własny): praca %.1f%% rdzenia (w tym kopiowanie do I2S %.1f%%), korektor %s\n", busy, i2sPart,
                      eqOn ? "wł." : "pominięty (płasko)");
        uint16_t vu = audio.getVUlevel();
        Serial.printf("[%3lu/%3lu s]%s %s %lu Hz %u ch %lu bps | VU L%3u P%3u | CPU (FreeRTOS): audio %.1f%%, razem %.0f%% (zadania przypięte: rdzen0 %.0f%%, rdzen1 %.0f%%, nieprzypięte %.0f%%) | "
                      "heap %d B, PSRAM %d B | przerwy %lu, max %lu ms | niedopełnienia I2S %lu | przester %lu\n",
                      (unsigned long)audio.getAudioCurrentTime(), (unsigned long)audio.getAudioFileDuration(),
                      audio.isRunning() ? "" : " [PAUZA]", audio.getCodecname(), (unsigned long)audio.getSampleRate(), audio.getChannels(),
                      (unsigned long)audio.getBitRate(), vu & 0xFF, vu >> 8, aud, tot, c0, c1, unp,
                      rp2040.getFreeHeap(), rp2040.getFreePSRAMHeap(), (unsigned long)audio.diagGaps(),
                      (unsigned long)(audio.diagMaxGapUs() / 1000), (unsigned long)audio.diagUnderruns(), (unsigned long)audio.diagClipped());
    }
    if (Serial.available()) {
        int ch = Serial.read();
        switch (ch) {
            case 'n': playNext(); break;
            case 'p': {
                audio.pauseResume();
                bool resumed = audio.isRunning();
                Serial.printf(">>> %s (czas %lu s)\n", resumed ? "WZNOWIONO" : "PAUZA", (unsigned long)audio.getAudioCurrentTime());
                if (resumed) { // sprawdzenie, czy po wznowieniu dźwięk faktycznie płynie do I2S
                    uint32_t b0 = audio.diagI2SBytes();
                    auto dump = [](const char* when) {
                        Audio::DiagState d;
                        audio.diagState(d);
                        static const char* const PH[] = {"start", "muteks", "copy", "odczyt pliku", "DSP", "czekanie I2S", "zapis I2S", "info", "bezczynność"};
                        Serial.printf("  [diag %s] I2S wolne %d B | reszta porcji %lu B | paused %d running %d | plik %lu B | do I2S: %lu B | "
                                      "czekanie %lu ms | copy %lu ms, wywołań %lu | stan zadania %d | faza %s od %lu ms\n",
                                      when, d.availableForWrite, (unsigned long)d.pendingBytes, d.paused, d.running, (unsigned long)d.fileBytesRead,
                                      (unsigned long)d.bytesToI2S, (unsigned long)(d.waitUs / 1000), (unsigned long)(d.copyUs / 1000),
                                      (unsigned long)d.copyCalls, d.taskState, d.phase < 9 ? PH[d.phase] : "?", (unsigned long)d.phaseMs);
                    };
                    delay(200);
                    dump("200 ms");
                    delay(800);
                    dump("1 s");
                    uint32_t db = audio.diagI2SBytes() - b0;
                    uint16_t vu = audio.getVUlevel();
                    bool ok = db > 100000 && (vu & 0xFF || vu >> 8);
                    Serial.printf("[%s] po wznowieniu: do I2S w 1 s trafiło %lu B (oczekiwane ok. 176 400), VU L%u P%u\n", ok ? "OK  " : "BLAD",
                                  (unsigned long)db, vu & 0xFF, vu >> 8);
                }
                break;
            }
            case '+': volume = min(100, volume + 10); audio.setVolume(volume); Serial.printf("głośność %u/100\n", volume); break;
            case '-': volume = volume >= 10 ? volume - 10 : 0; audio.setVolume(volume); Serial.printf("głośność %u/100\n", volume); break;
            case 't': tonePreset = (tonePreset + 1) % 6; applyTone(); break;
            case 'b': balPreset = (balPreset + 1) % 3; applyBalance(); break;
            case 'm': mono = !mono; audio.forceMono(mono); Serial.printf("mono: %s\n", mono ? "wł." : "wył."); break;
            case 's': Serial.println(audio.setAudioPlayTime(audio.getAudioCurrentTime() + 5) ? "+5 s" : "przewijanie niedostępne"); break;
            case 'w': flashWriteTest(0); break;
            case '1': flashWriteTest(1); break;
            case '2': flashWriteTest(2); break;
            case 'c': printTaskTable(); break;
            case 'r': Serial.println("ESP.restart() ..."); delay(100); ESP.restart(); break;
            default: break;
        }
    }
    delay(10);
}
