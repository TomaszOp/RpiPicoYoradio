// Etap 07b: radio internetowe na Raspberry Pi Pico 2 W – Audio::connecttohost z pico_audio (arduino-audio-tools 1.2.6):
// HTTP/HTTPS, przekierowania, playlisty .m3u/.pls, metadane ICY, bufor strumienia w SRAM, ponowne łączenie.
// Wi-Fi przez wifi_compat jak w yoRadio (core/network.cpp): handler utraty sieci zatrzymuje odtwarzanie i woła
// WiFi.reconnect(), handler GOT_IP wznawia ostatnią stację.
//
// Komendy (monitor portu, 115200):
//   n – następna stacja, 1..8 – wybór stacji
//   p – pauza / wznowienie
//   + / - – głośność ±10 (skala 0–100 jak w yoRadio)
//   s – statystyki teraz (bufor, przerwy, ponowne łączenia, CPU, heap, bitrate, tytuł)
//   x – zerwij Wi-Fi (jak utrata sieci): yoRadio zatrzymuje odtwarzanie, łączy ponownie i wznawia stację
//   c – tabela obciążenia zadań FreeRTOS
//   r – restart
#include <Arduino.h>
#include <WiFi.h>

#include "Audio.h"

#if __has_include("secrets.h")
#include "secrets.h" // src/secrets.h tego projektu albo ../06_wifi_time/src/secrets.h (build_flags -I)
#endif
#if !defined(WIFI_SSID) && defined(TEST_WIFI_SSID)
#define WIFI_SSID TEST_WIFI_SSID
#define WIFI_PASS TEST_WIFI_PASS
#endif

#ifndef I2S_BCLK
#define I2S_BCLK 6
#define I2S_LRC 7
#define I2S_DOUT 8
#endif

struct Station {
    const char* name;
    const char* url;
};
// Publiczne stacje testowe (sprawdzone 2026-11-28: odpowiedź 200/206 i Content-Type).
// 2 i 6: ten sam serwer SomaFM po HTTP i HTTPS – porównanie przepustowości (KB/s w linii stanu).
static const Station STATIONS[] = {



    {"Radio Paradise MP3 128k (HTTP)", "http://stream.radioparadise.com/mp3-128"},
    {"SomaFM Groove Salad MP3 128k (HTTP, ice4)", "http://ice4.somafm.com/groovesalad-128-mp3"},
    {"Radio Paradise AAC-LC 128k (HTTP)", "http://stream.radioparadise.com/aac-128"},
    {"Radio Paradise AAC 64k (HTTPS)", "https://stream.radioparadise.com/aac-64"},
    {"SomaFM Groove Salad, playlista .pls (HTTPS) -> MP3 128k", "https://somafm.com/groovesalad.pls"},
    {"SomaFM Groove Salad MP3 128k (HTTPS, ice4)", "https://ice4.somafm.com/groovesalad-128-mp3"},
    {"SomaFM Groove Salad, playlista .m3u (HTTPS)", "https://somafm.com/m3u/groovesalad.m3u"},
    {"SomaFM Groove Salad AAC+ 64k (HTTPS, ice4)", "https://ice4.somafm.com/groovesalad-64-aac"},
};
static const int NSTATIONS = sizeof(STATIONS) / sizeof(STATIONS[0]);

static Audio audio;
static int current = 0;
static uint8_t volume = 40;
static volatile bool lostPlaying = false, beginReconnect = false, replayRequest = false;
static String lastTitle = "-";
static volatile uint32_t loopAliveMs = 0;

// Puls z rdzenia 1: gdy loop() nie odpowiada > 3 s, co 2 s wypisuje, co robi zadanie sieci (jak w etapie 06)
static void heartbeatTask(void*) {
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        uint32_t now = millis();
        if (now - loopAliveMs > 3000) {
            Audio::StreamStats st;
            audio.diagStream(st);
            Serial.printf("[puls rdzeń %u] %lu ms: loop() nie odpowiada od %lu ms | sieć: „%s” od %lu ms | stos wolny: sieć %lu B, audio %lu B | heap %lu B\n",
                          get_core_num(), (unsigned long)now, (unsigned long)(now - loopAliveMs), st.netPhase, (unsigned long)st.netPhaseMs,
                          (unsigned long)st.netStackFree, (unsigned long)st.audioStackFree, (unsigned long)rp2040.getFreeHeap());
        }
    }
}
static uint32_t connectMs = 0;

// ---------------------------------------------------------------------------
// Zdarzenia audio (jak my_audio_info w yoRadio)
// ---------------------------------------------------------------------------
static void onAudioInfo(Audio::msg_t m) {
    static const char* const NAMES[] = {"info", "id3", "eof", "name", "icydescription", "streamtitle", "bitrate",
                                        "icyurl", "icylogo", "lasthost", "image", "lyrics", "log"};
    const char* n = (m.e <= Audio::evt_log) ? NAMES[m.e] : "?";
    Serial.printf("  [zdarzenie %s] %s\n", n, m.msg ? m.msg : "");
    if (m.e == Audio::evt_streamtitle && m.msg) { lastTitle = m.msg; }
}

// ---------------------------------------------------------------------------
// Wi-Fi jak yoRadio (MyNetwork::wifiBegin / setWifiParams / handlery)
// ---------------------------------------------------------------------------
static void onGotIP(WiFiEvent_t, WiFiEventInfo_t) {
    beginReconnect = false;
    Serial.printf("[Wi-Fi] GOT_IP %s\n", WiFi.localIP().toString().c_str());
    if (lostPlaying) { replayRequest = true; } // yoRadio: player.sendCommand({PR_PLAY, lastStation})
}

static void onLost(WiFiEvent_t, WiFiEventInfo_t info) {
    if (!beginReconnect) {
        Serial.printf("[Wi-Fi] utrata połączenia (powód %u), zatrzymuję odtwarzanie i łączę ponownie\n", info.wifi_sta_disconnected.reason);
        lostPlaying = audio.isRunning();
        if (lostPlaying) { audio.stopSong(); }
    }
    beginReconnect = true;
    WiFi.reconnect();
}

static bool wifiBegin() {
#ifdef WIFI_SSID
    Serial.printf("Łączenie z Wi-Fi „%s”...", WIFI_SSID); // hasła nie wypisujemy
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 30000) {
        Serial.print(".");
        delay(500);
    }
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println(" [BLAD] brak połączenia");
        return false;
    }
    Serial.printf(" OK, IP %s, RSSI %ld dBm (%lu ms)\n", WiFi.localIP().toString().c_str(), (long)WiFi.RSSI(), (unsigned long)(millis() - t0));
    WiFi.setSleep(false);
    WiFi.onEvent(onGotIP, WiFiEvent_t::ARDUINO_EVENT_WIFI_STA_GOT_IP);
    WiFi.onEvent(onLost, WiFiEvent_t::ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
    return true;
#else
    Serial.println("[BLAD] brak src/secrets.h z WIFI_SSID/WIFI_PASS (wzór: ../06_wifi_time/src/secrets.h.example)");
    return false;
#endif
}

// ---------------------------------------------------------------------------
// Obciążenie CPU z liczników FreeRTOS (zadania „audio” i „audionet”), jak w 07a
// ---------------------------------------------------------------------------
static void taskLoad(float& total, float& audioPct, float& netPct) {
    static TaskStatus_t st[32];
    static TaskHandle_t prevH[32];
    static uint32_t prevC[32];
    static int prevN = 0;
    static uint32_t lastTotal = 0;
    uint32_t now = 0;
    UBaseType_t n = uxTaskGetSystemState(st, 32, &now);
    uint32_t idle = 0, aud = 0, net = 0;
    for (UBaseType_t i = 0; i < n; i++) {
        uint32_t prev = 0;
        for (int j = 0; j < prevN; j++) {
            if (prevH[j] == st[i].xHandle) {
                prev = prevC[j];
                break;
            }
        }
        uint32_t d = st[i].ulRunTimeCounter - prev;
        if (strncmp(st[i].pcTaskName, "IDLE", 4) == 0) { idle += d; }
        if (strcmp(st[i].pcTaskName, "audio") == 0) { aud = d; }
        if (strcmp(st[i].pcTaskName, "audionet") == 0) { net = d; }
    }
    prevN = (int)n;
    for (UBaseType_t i = 0; i < n; i++) {
        prevH[i] = st[i].xHandle;
        prevC[i] = st[i].ulRunTimeCounter;
    }
    uint32_t dt = now - lastTotal;
    bool ok = lastTotal && dt;
    lastTotal = now;
    total = ok ? 100.0f - 100.0f * (float)idle / (2.0f * dt) : 0;
    audioPct = ok ? 100.0f * (float)aud / dt : 0;
    netPct = ok ? 100.0f * (float)net / dt : 0;
}

static void printStats() {
    Audio::StreamStats st;
    audio.diagStream(st);
    static uint32_t pBytes = 0, pMs = 0, pBusy = 0, pReads = 0, pAvail = 0, pAcks = 0;
    uint32_t nowMs = millis();
    float kbps = (pMs && nowMs > pMs && st.netBytes >= pBytes) ? (float)(st.netBytes - pBytes) * 8.0f / (float)(nowMs - pMs) : 0; // kbit/s
    float busyMsPerS = (pMs && nowMs > pMs) ? (float)(st.netBusyUs - pBusy) / (float)(nowMs - pMs) : 0; // ms/s (us/ms)
    uint32_t reads = st.netReadCalls - pReads, avails = st.netAvailCalls - pAvail, acks = st.quickAcks - pAcks;
    pAcks = st.quickAcks;
    uint32_t bytesPerRead = reads ? (st.netBytes - pBytes) / reads : 0;
    pReads = st.netReadCalls;
    pAvail = st.netAvailCalls;
    pBytes = st.netBytes;
    pBusy = st.netBusyUs;
    pMs = nowMs;
    float tot, aud, net;
    taskLoad(tot, aud, net);
    uint16_t vu = audio.getVUlevel();
    Serial.printf("[%4lu s]%s %s %lu Hz %u ch %lu bps | sieć %.0f kbit/s%s, odczyt %.0f ms/s | bufor %u/%u KB (%u%%)%s | przerwy strumienia %lu, I2S %lu | "
                  "ponowne łączenia %lu | VU L%3u P%3u | CPU audio %.1f%% sieć %.1f%% razem %.0f%% | heap %lu B\n",
                  (unsigned long)audio.getAudioCurrentTime(), audio.isRunning() ? "" : " [STOP/PAUZA]", audio.getCodecname(),
                  (unsigned long)audio.getSampleRate(), audio.getChannels(), (unsigned long)audio.getBitRate(), kbps,
                  st.secure ? " HTTPS" : "", busyMsPerS, (unsigned)(st.bufferFilled / 1024), (unsigned)(st.bufferSize / 1024),
                  st.bufferSize ? (unsigned)(100 * st.bufferFilled / st.bufferSize) : 0, st.prebuffering ? " (zbieranie)" : "",
                  (unsigned long)st.underflows, (unsigned long)audio.diagUnderruns(), (unsigned long)st.reconnects, vu & 0xFF, vu >> 8,
                  aud, net, tot, (unsigned long)rp2040.getFreeHeap());
    Serial.printf("         sieć: odczyty %lu (śr. %lu B), available() %lu, szybkie ACK %lu, najdłuższe wywołanie %lu ms, TLS %s, stos wolny sieć %lu B audio %lu B | tytuł: %s\n",
                  (unsigned long)reads, (unsigned long)bytesPerRead, (unsigned long)avails, (unsigned long)acks, (unsigned long)(st.netMaxCallUs / 1000),
                  st.tlsMfl < 0 ? "-" : (st.tlsMfl == 0 ? "rekordy 16 KB" : "MFL 4 KB"), (unsigned long)st.netStackFree,
                  (unsigned long)st.audioStackFree, lastTitle.c_str());
    Serial.printf("         TCP/Wi-Fi: porcje danych %lu, odstęp śr. %lu ms, maks. %lu ms | okno TCP min %lu B | RTT ok. %lu ms | Wi-Fi PM 0x%lx\n",
                  (unsigned long)st.gapCount, (unsigned long)st.gapAvgMs, (unsigned long)st.gapMaxMs, (unsigned long)st.tcpMinWnd,
                  (unsigned long)st.tcpRttMs, (unsigned long)st.wifiPm);
}

static void playStation(int idx) {
    current = (idx + NSTATIONS) % NSTATIONS;
    lastTitle = "-";
    Serial.printf("\n>>> Stacja %d/%d: %s\n    %s\n", current + 1, NSTATIONS, STATIONS[current].name, STATIONS[current].url);
    uint32_t h0 = rp2040.getFreeHeap();
    uint32_t t0 = millis();
    loopAliveMs = millis();
    bool ok = audio.connecttohost(STATIONS[current].url);
    connectMs = millis() - t0;
    Serial.printf("%s connecttohost po %lu ms, heap %lu -> %lu B\n", ok ? "[OK]  " : "[BLAD]", (unsigned long)connectMs, (unsigned long)h0,
                  (unsigned long)rp2040.getFreeHeap());
    audio.diagReset();
}

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 15000) { delay(10); }
    loopAliveMs = millis();
    xTaskCreateAffinitySet(heartbeatTask, "puls", 1024, nullptr, 1, 1 << 1, nullptr); // rdzeń 1
    Serial.println("\n=== Etap 07b: radio internetowe (pico_audio + arduino-audio-tools 1.2.6) na Raspberry Pi Pico 2 W ===");
    Serial.printf("Kompilacja: program %s %s | pico_audio %s | pico_compat %s | arduino-pico %s\n", __DATE__, __TIME__,
                  Audio::buildStamp(), picoCompatBuildStamp(), ARDUINO_PICO_VERSION_STR);
    Serial.printf("I2S -> MAX98357A: BCLK GPIO%d, LRC GPIO%d, DIN GPIO%d\n", I2S_BCLK, I2S_LRC, I2S_DOUT);
    Serial.printf("Heap na starcie: %lu B\n", (unsigned long)rp2040.getFreeHeap());

    Audio::audio_info_callback = onAudioInfo; // jak main.cpp yoRadio
    if (!audio.setPinout(I2S_BCLK, I2S_LRC, I2S_DOUT)) { Serial.println("[BLAD] setPinout (piny I2S)"); }
    audio.setVolumeSteps(100); // jak Player::init()
    audio.setVolume(volume);
    audio.setConnectionTimeout(5000, 8000);
    Serial.printf("Heap po inicjalizacji audio: %lu B\n", (unsigned long)rp2040.getFreeHeap());

    if (!wifiBegin()) { return; }
    Serial.printf("Heap po Wi-Fi: %lu B\n", (unsigned long)rp2040.getFreeHeap());
    Serial.println("Komendy: n 1..8 p + - s x c r (opis na początku main.cpp i w README)");
    for (int i = 0; i < NSTATIONS; i++) { Serial.printf("  %d: %s\n", i + 1, STATIONS[i].name); }
    playStation(0);
}

void loop() {
    static uint32_t lastPrint = 0;
    loopAliveMs = millis();
    if (millis() - lastPrint > 5000) {
        lastPrint = millis();
        printStats();
    }
    if (replayRequest && WiFi.isConnected()) {
        replayRequest = false;
        lostPlaying = false;
        Serial.println("[Wi-Fi] wznawiam stację po ponownym połączeniu");
        playStation(current);
    }
    if (Serial.available()) {
        int ch = Serial.read();
        switch (ch) {
            case 'n': playStation(current + 1); break;
            case '1':
            case '2':
            case '3':
            case '4':
            case '5':
            case '6':
            case '7':
            case '8': playStation(ch - '1'); break;
            case 'p': audio.pauseResume(); Serial.printf(">>> %s\n", audio.isRunning() ? "WZNOWIONO" : "PAUZA"); break;
            case '+': volume = min(100, volume + 10); audio.setVolume(volume); Serial.printf("głośność %u/100\n", volume); break;
            case '-': volume = volume >= 10 ? volume - 10 : 0; audio.setVolume(volume); Serial.printf("głośność %u/100\n", volume); break;
            case 's': printStats(); break;
            case 'x': {
                Serial.println("Zrywam Wi-Fi (sterownik CYW43). Oczekiwane: utrata połączenia, stop, ponowne łączenie, wznowienie stacji.");
                WiFiCompatLock l;
                picoWiFi().disconnect(false);
                break;
            }
            case 'c': {
                static char buf[1024];
                vTaskGetRunTimeStats(buf);
                Serial.println("Zadanie\t\tczas\t\t%");
                Serial.print(buf);
                break;
            }
            case 'r': Serial.println("ESP.restart() ..."); delay(100); ESP.restart(); break;
            default: break;
        }
    }
    delay(10);
}
