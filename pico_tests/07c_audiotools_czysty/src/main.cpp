// Etap 07c: czysty przykład arduino-audio-tools (streams-url_mp3_helix-i2s) na Raspberry Pi Pico 2 W.
// Bez pico_compat, bez pico_audio, bez FreeRTOS – do porównania z 07b (przerwy na SomaFM po HTTPS).
// Zmiany względem przykładu biblioteki:
//  - adres stacji i piny I2S (MAX98357A: BCLK 6, LRC 7, DIN 8),
//  - User-Agent (bez niego SomaFM odpowiada 403),
//  - co 5 s linia: ile bajtów przyszło z sieci (kbit/s) i wolny heap.
#include "AudioTools.h"
#include "AudioTools/AudioCodecs/CodecMP3Helix.h"
#include "AudioTools/Communication/AudioHttp.h"

#include "secrets.h" // WIFI_SSID, WIFI_PASS (src/secrets.h albo ../06_wifi_time/src/secrets.h)

URLStream url(WIFI_SSID, WIFI_PASS);
I2SStream i2s;                                       // wyjście I2S
EncodedAudioStream dec(&i2s, new MP3DecoderHelix()); // dekodowanie MP3
StreamCopy copier(dec, url);                         // sieć -> dekoder

static uint32_t bytes = 0, lastPrint = 0;

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 10000) { delay(10); }
    Serial.printf("\n=== Etap 07c: czysty arduino-audio-tools, SomaFM po HTTPS (kompilacja %s %s) ===\n", __DATE__, __TIME__);
    AudioToolsLogger.begin(Serial, AudioToolsLogLevel::Warning);

    auto config = i2s.defaultConfig(TX_MODE);
    config.pin_bck = 6;
    config.pin_ws = 7;
    config.pin_data = 8;
    i2s.begin(config);

    dec.begin();

    url.httpRequest().setAgent("yoRadio-Pico/1.0");
    url.begin("https://ice4.somafm.com/groovesalad-128-mp3", "audio/mp3");
    lastPrint = millis();
}

void loop() {
    bytes += copier.copy();
    if (millis() - lastPrint >= 5000) {
        uint32_t dt = millis() - lastPrint;
        Serial.printf("sieć %lu kbit/s | heap %lu B\n", (unsigned long)(bytes * 8 / dt), (unsigned long)rp2040.getFreeHeap());
        bytes = 0;
        lastPrint = millis();
    }
}
