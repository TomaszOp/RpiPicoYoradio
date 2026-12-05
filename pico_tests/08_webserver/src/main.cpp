// Etap 08: serwer WWW + WebSocket (ESP32Async ESPAsyncWebServer + RPAsyncTCP) przy grającym radiu na Pico 2 W.
// API jak w yoRadio (core/netserver.cpp): AsyncWebServer, serveStatic z plikami .gz, upload, AsyncWebSocket textAll.
// Radio jak w etapie 07b (pico_audio, Audio::connecttohost); Wi-Fi przez wifi_compat jak w yoRadio.
//
// Komendy (monitor portu, 115200):
//   s – statystyki teraz, n – następna stacja, + / - – głośność, c – tabela zadań FreeRTOS, r – restart
// Strona: http://<IP Pico>/  (przyciski głośności i stacji przez WebSocket, upload pliku do LittleFS /upload)
#include <Arduino.h>
#include <ESPAsyncWebServer.h>
#include <LittleFS.h>
#include <WiFi.h>

#include "Audio.h"

#if __has_include("secrets.h")
#include "secrets.h" // src/secrets.h tego projektu albo ../06_wifi_time/src/secrets.h (build_flags -I)
#endif

#ifndef I2S_BCLK
#define I2S_BCLK 6
#define I2S_LRC 7
#define I2S_DOUT 8
#endif

static const int WS_MAX_CLIENTS = 3; // ustalenie: limit klientów WebSocket ok. 3 (analiza_www_mqtt.md)

struct Station {
    const char* name;
    const char* url;
};
static const Station STATIONS[] = {
    {"Radio Paradise MP3 128k", "http://stream.radioparadise.com/mp3-128"},
    {"Radio Paradise AAC-LC 128k", "http://stream.radioparadise.com/aac-128"},
    {"SomaFM Groove Salad MP3 128k (HTTP)", "http://ice4.somafm.com/groovesalad-128-mp3"},
};
static const int NSTATIONS = sizeof(STATIONS) / sizeof(STATIONS[0]);

static Audio audio;
static AsyncWebServer server(80);
static AsyncWebSocket ws("/ws");
static int current = 0;
static uint8_t volume = 40;
static String lastTitle = "-";
static volatile int pendingCmd = 0; // polecenia z WebSocketu wykonywane w loop() (connecttohost blokuje)
static uint32_t wsMsgsIn = 0, wsMsgsOut = 0, httpRequests = 0, uploads = 0; // liczniki diagnostyczne

static void onAudioInfo(Audio::msg_t m) {
    if (m.e == Audio::evt_streamtitle && m.msg) {
        lastTitle = m.msg;
        Serial.printf("  [tytuł] %s\n", m.msg);
    } else if (m.e == Audio::evt_log && m.msg) {
        Serial.printf("  [audio] %s\n", m.msg);
    }
}

static void playStation(int idx) {
    current = (idx + NSTATIONS) % NSTATIONS;
    lastTitle = "-";
    Serial.printf("\n>>> Stacja %d/%d: %s\n", current + 1, NSTATIONS, STATIONS[current].name);
    bool ok = audio.connecttohost(STATIONS[current].url);
    Serial.printf("%s connecttohost, heap %lu B\n", ok ? "[OK]  " : "[BLAD]", (unsigned long)rp2040.getFreeHeap());
}

// ---------------------------------------------------------------------------
// WebSocket (jak netserver.cpp: onWsEvent, textAll)
// ---------------------------------------------------------------------------
static void onWsEvent(AsyncWebSocket* srv, AsyncWebSocketClient* client, AwsEventType type, void* arg, uint8_t* data, size_t len) {
    (void)srv;
    if (type == WS_EVT_CONNECT) {
        Serial.printf("[WS] klient #%lu połączony (%s), klientów %u\n", (unsigned long)client->id(), client->remoteIP().toString().c_str(),
                      (unsigned)ws.count());
    } else if (type == WS_EVT_DISCONNECT) {
        Serial.printf("[WS] klient #%lu rozłączony\n", (unsigned long)client->id());
    } else if (type == WS_EVT_DATA) {
        AwsFrameInfo* info = (AwsFrameInfo*)arg;
        if (info->final && info->index == 0 && info->len == len && info->opcode == WS_TEXT) {
            wsMsgsIn++;
            String cmd((const char*)data, len);
            if (cmd == "vol+") { pendingCmd = 1; }
            if (cmd == "vol-") { pendingCmd = 2; }
            if (cmd == "next") { pendingCmd = 3; }
        }
    }
}

static void wsBroadcast() {
    if (ws.count() == 0) { return; }
    char buf[320];
    String t = lastTitle;
    t.replace("\"", "'");
    Audio::StreamStats st;
    audio.diagStream(st);
    snprintf(buf, sizeof(buf), "{\"station\":\"%s\",\"title\":\"%s\",\"buf\":%u,\"heap\":%lu,\"clients\":%u,\"t\":%lu,\"vol\":%u}",
             STATIONS[current].name, t.c_str(), st.bufferSize ? (unsigned)(100 * st.bufferFilled / st.bufferSize) : 0,
             (unsigned long)rp2040.getFreeHeap(), (unsigned)ws.count(), (unsigned long)audio.getAudioCurrentTime(), volume);
    ws.textAll(buf);
    wsMsgsOut++;
}

// ---------------------------------------------------------------------------
// Serwer HTTP (jak netserver.cpp: serveStatic z .gz, upload)
// ---------------------------------------------------------------------------
static void onUpload(AsyncWebServerRequest* request, const String& filename, size_t index, uint8_t* data, size_t len, bool final) {
    static File f;
    if (index == 0) {
        LittleFS.mkdir("/upload");
        String path = "/upload/" + filename;
        f = LittleFS.open(path, "w");
        Serial.printf("[HTTP] upload %s ...\n", path.c_str());
    }
    if (f && len) { f.write(data, len); }
    if (final && f) {
        Serial.printf("[HTTP] upload gotowy: %lu B\n", (unsigned long)(index + len));
        f.close();
        uploads++;
    }
    (void)request;
}

static void setupServer() {
    ws.onEvent(onWsEvent);
    server.addHandler(&ws);
    server.on("/upload", HTTP_POST, [](AsyncWebServerRequest* request) {
        httpRequests++;
        request->send(200, "text/html; charset=utf-8", "<p>Plik zapisany w /upload.</p><p><a href=\"/\">Powrót</a></p>");
    }, onUpload);
    server.on("/stat", HTTP_GET, [](AsyncWebServerRequest* request) { // krótka odpowiedź tekstowa do testu obciążenia
        httpRequests++;
        char b[96];
        snprintf(b, sizeof(b), "heap %lu, ws %u, czas %lu s\n", (unsigned long)rp2040.getFreeHeap(), (unsigned)ws.count(),
                 (unsigned long)audio.getAudioCurrentTime());
        request->send(200, "text/plain; charset=utf-8", b);
    });
    // index.html.gz -> wysyłany z Content-Encoding: gzip (jak strona yoRadio w /www)
    server.serveStatic("/", LittleFS, "/www/").setDefaultFile("index.html");
    server.onNotFound([](AsyncWebServerRequest* request) {
        httpRequests++;
        request->send(404, "text/plain", "404");
    });
    server.begin();
}

// ---------------------------------------------------------------------------
static void printStats() {
    Audio::StreamStats st;
    audio.diagStream(st);
    Serial.printf("[%4lu s] %s | bufor %u%% | przerwy strumienia %lu, I2S %lu | WS klienci %u, wiad. we %lu / wy %lu | HTTP %lu, upload %lu | heap %lu B\n",
                  (unsigned long)audio.getAudioCurrentTime(), audio.isRunning() ? "gra" : "STOP",
                  st.bufferSize ? (unsigned)(100 * st.bufferFilled / st.bufferSize) : 0, (unsigned long)st.underflows,
                  (unsigned long)audio.diagUnderruns(), (unsigned)ws.count(), (unsigned long)wsMsgsIn, (unsigned long)wsMsgsOut,
                  (unsigned long)httpRequests, (unsigned long)uploads, (unsigned long)rp2040.getFreeHeap());
}

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 15000) { delay(10); }
    Serial.println("\n=== Etap 08: serwer WWW + WebSocket (ESPAsyncWebServer + RPAsyncTCP) przy grającym radiu ===");
    Serial.printf("Kompilacja: program %s %s | pico_audio %s | pico_compat %s | arduino-pico %s\n", __DATE__, __TIME__,
                  Audio::buildStamp(), picoCompatBuildStamp(), ARDUINO_PICO_VERSION_STR);
    if (!LittleFS.begin()) { Serial.println("[BLAD] LittleFS – wykonaj pio run -t uploadfs"); }
    Serial.printf("Strona: /www/index.html.gz %s\n", LittleFS.exists("/www/index.html.gz") ? "jest" : "BRAK (pio run -t uploadfs)");

    Audio::audio_info_callback = onAudioInfo;
    audio.setPinout(I2S_BCLK, I2S_LRC, I2S_DOUT);
    audio.setVolumeSteps(100);
    audio.setVolume(volume);

#ifdef WIFI_SSID
    Serial.printf("Łączenie z Wi-Fi „%s”...", WIFI_SSID);
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 45000) {
        Serial.print(".");
        delay(500);
    }
    if (!WiFi.isConnected()) {
        Serial.println(" [BLAD] brak połączenia");
        return;
    }
    WiFi.setSleep(false);
    Serial.printf(" OK\nStrona testowa: http://%s/   (WebSocket: ws://%s/ws)\n", WiFi.localIP().toString().c_str(),
                  WiFi.localIP().toString().c_str());
#else
    Serial.println("[BLAD] brak secrets.h z WIFI_SSID/WIFI_PASS");
    return;
#endif
    setupServer();
    Serial.printf("Heap po starcie serwera: %lu B\n", (unsigned long)rp2040.getFreeHeap());
    Serial.println("Komendy: s n + - c r");
    playStation(0);
}

void loop() {
    static uint32_t lastWs = 0, lastStat = 0, lastClean = 0;
    uint32_t now = millis();
    if (now - lastWs >= 1000) { // stan do przeglądarek co 1 s (jak częste odświeżanie w yoRadio)
        lastWs = now;
        wsBroadcast();
    }
    if (now - lastClean >= 2000) {
        lastClean = now;
        ws.cleanupClients(WS_MAX_CLIENTS);
    }
    if (now - lastStat >= 10000) {
        lastStat = now;
        printStats();
    }
    int cmd = pendingCmd;
    if (cmd) {
        pendingCmd = 0;
        if (cmd == 1) { volume = min(100, volume + 10); }
        if (cmd == 2) { volume = volume >= 10 ? volume - 10 : 0; }
        if (cmd == 1 || cmd == 2) {
            audio.setVolume(volume);
            Serial.printf("[WS] głośność %u/100\n", volume);
        }
        if (cmd == 3) { playStation(current + 1); }
    }
    if (Serial.available()) {
        int ch = Serial.read();
        switch (ch) {
            case 's': printStats(); break;
            case 'n': playStation(current + 1); break;
            case '+': pendingCmd = 1; break;
            case '-': pendingCmd = 2; break;
            case 'c': {
                static char buf[1024];
                vTaskGetRunTimeStats(buf);
                Serial.print(buf);
                break;
            }
            case 'r': ESP.restart(); break;
            default: break;
        }
    }
    delay(10);
}
