// Etap 07c, wariant „raw”: sam arduino-pico (WiFi + WiFiClientSecure/BearSSL + lwIP), bez arduino-audio-tools
// i bez dekodera – pobiera strumień SomaFM i tylko liczy bajty. Rozstrzyga, czy limit ok. 28 kbit/s po HTTPS
// jest w arduino-pico (TLS/TCP), czy w bibliotece audio.
// RAW_TLS=1: https://ice4.somafm.com (port 443), RAW_TLS=0: http (port 80) – ten sam serwer i strumień.
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <lwip/priv/tcp_priv.h>
#include <lwip/tcp.h>

#include "secrets.h" // WIFI_SSID, WIFI_PASS

#ifndef RAW_TLS
#define RAW_TLS 1
#endif
// RAW_QUICKACK=1: po każdym obiegu pętli zaległe opóźnione ACK wysyłane od razu (zadanie lwIP)
#ifndef RAW_QUICKACK
#define RAW_QUICKACK 0
#endif
// RAW_CHACHA=1: tylko szyfr ECDHE-RSA-CHACHA20-POLY1305 (zamiast domyślnego AES-GCM)
#ifndef RAW_CHACHA
#define RAW_CHACHA 0
#endif
static uint32_t acks = 0;

static const char* HOST = "ice4.somafm.com";
static const char* PATH = "/groovesalad-128-mp3";

#if RAW_TLS
static WiFiClientSecure* client;
#else
static WiFiClient* client;
#endif
static uint8_t buf[4096];
static uint32_t bytes = 0, reads = 0, lastPrint = 0, maxGap = 0, lastData = 0;

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 10000) { delay(10); }
    Serial.printf("\n=== Etap 07c raw: sam arduino-pico, %s://%s%s, szybkie ACK %d, ChaCha20 %d (kompilacja %s %s) ===\n",
                  RAW_TLS ? "https" : "http", HOST, PATH, RAW_QUICKACK, RAW_CHACHA, __DATE__, __TIME__);
    WiFi.begin(WIFI_SSID, WIFI_PASS); // hasła nie wypisujemy
    while (WiFi.status() != WL_CONNECTED) { delay(200); }
    Serial.printf("Wi-Fi OK, IP %s, RSSI %ld dBm\n", WiFi.localIP().toString().c_str(), (long)WiFi.RSSI());

#if RAW_TLS
    client = new WiFiClientSecure(); // tworzony po starcie systemu
    client->setInsecure();
#if RAW_CHACHA
    static const uint16_t suites[] = {BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256};
    client->setCiphers(suites, 1);
#endif
    int port = 443;
#else
    client = new WiFiClient();
    int port = 80;
#endif
    if (!client->connect(HOST, port)) {
        Serial.println("[BLAD] connect");
        return;
    }
    client->printf("GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: yoRadio-Pico/1.0\r\nIcy-MetaData: 0\r\nConnection: close\r\n\r\n", PATH, HOST);
    String status = client->readStringUntil('\n');
    Serial.printf("Odpowiedź: %s\n", status.c_str());
    lastPrint = lastData = millis();
}

void loop() {
    if (!client || !client->connected()) { return; }
#if RAW_QUICKACK
    lwip_callback([]() {
        for (struct tcp_pcb* pcb = tcp_active_pcbs; pcb; pcb = pcb->next) {
            if (pcb->state == ESTABLISHED && (pcb->flags & TF_ACK_DELAY)) {
                tcp_ack_now(pcb);
                tcp_output(pcb);
                acks++;
            }
        }
    });
#endif
    int av = client->available();
    if (av > 0) {
        int r = client->read(buf, min(av, (int)sizeof(buf)));
        if (r > 0) {
            bytes += r;
            reads++;
            uint32_t now = millis();
            if (now - lastData > maxGap) { maxGap = now - lastData; }
            lastData = now;
        }
    }
    if (millis() - lastPrint >= 5000) {
        uint32_t dt = millis() - lastPrint;
        Serial.printf("sieć %lu kbit/s | odczyty %lu (śr. %lu B) | najdłuższa przerwa %lu ms | szybkie ACK %lu | heap %lu B\n",
                      (unsigned long)(bytes * 8 / dt), (unsigned long)reads, (unsigned long)(reads ? bytes / reads : 0),
                      (unsigned long)maxGap, (unsigned long)acks, (unsigned long)rp2040.getFreeHeap());
        bytes = reads = maxGap = acks = 0;
        lastPrint = millis();
    }
}
