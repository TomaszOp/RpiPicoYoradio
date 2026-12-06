// Etap 14: enkoder KY-040 – kod yoRadio (yoEncoder + OneButton, kopie bez zmian) na Pico 2 W.
//
// Konfiguracja jak core/controls.cpp yoRadio: yoEncoder(ENC_BTNL, ENC_BTNR, ENCODER_STEPS, ENC_INTERNALPULLUP),
// przerwanie CHANGE na obu pinach, setBoundaries(0, 254, true), przyspieszenie 200 (config.store.encacc),
// odczyt encoderChanged() w loop() do int8_t (jak encodersLoop), przycisk OneButton(ENC_BTNB, true, ENC_INTERNALPULLUP)
// z BTN_CLICK_TICKS 300 i BTN_PRESS_TICKS 500.
//
// Diagnostyka (poza kodem yoRadio): przed wywołaniem readEncoder_ISR() przerwanie zapisuje stan pinów A/B do
// bufora i liczy przejścia: poprawne (±1), bez zmiany stanu (drganie styku krótsze niż obsługa przerwania)
// i niedozwolone (zmiana obu bitów naraz – zgubione przejście). Po zatrzymaniu pokrętła (300 ms bez ruchu) wypisuje
// podsumowanie ruchu i stan spoczynkowy A/B – z niego wynika ENC_HALFQUARD (patrz README).
// Pin SW: dodatkowe przerwanie liczy zbocza (drgania przycisku); OneButton czyta pin jak w yoRadio (w loop()).
//
// Polecenia (wpisz i Enter): h, s, r, a N, t
#include <Arduino.h>
#include "yoEncoder.h"
#include "OneButton.h"

#ifndef ENC_BTNL
#define ENC_BTNL 26
#endif
#ifndef ENC_BTNR
#define ENC_BTNR 27
#endif
#ifndef ENC_BTNB
#define ENC_BTNB 28
#endif
// jak core/options.h yoRadio
#ifndef ENC_INTERNALPULLUP
#define ENC_INTERNALPULLUP true
#endif
#ifndef ENC_HALFQUARD
#define ENC_HALFQUARD false
#endif
#ifndef BTN_CLICK_TICKS
#define BTN_CLICK_TICKS 300
#endif
#ifndef BTN_PRESS_TICKS
#define BTN_PRESS_TICKS 500
#endif
// jak core/controls.cpp yoRadio
#if ENC_HALFQUARD == false
#define ENCODER_STEPS 4
#elif ENC_HALFQUARD == true
#define ENCODER_STEPS 2
#elif ENC_HALFQUARD == 255
#define ENCODER_STEPS 1
#endif

yoEncoder encoder = yoEncoder(ENC_BTNL, ENC_BTNR, ENCODER_STEPS, ENC_INTERNALPULLUP);
OneButton button(ENC_BTNB, true, ENC_INTERNALPULLUP);

// ---------------------------------------------------------------------------
// Diagnostyka przerwań
// ---------------------------------------------------------------------------
static const int8_t kQuad[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};

static volatile uint32_t isrCount = 0;   // wywołania przerwania A/B
static volatile int32_t rawPos = 0;      // suma poprawnych przejść (±1)
static volatile uint32_t sameState = 0;  // przerwanie bez zmiany stanu (drganie)
static volatile uint32_t illegal = 0;    // zmiana obu bitów naraz (zgubione przejście)
static volatile uint8_t lastAB = 0;
static volatile uint32_t lastIsrMs = 0;
static volatile int8_t isrCore = -1;
static volatile uint32_t swEdges = 0;    // zbocza na SW (przerwanie diagnostyczne)

// bufor śladu: czas (us) i stan AB każdego przerwania
static const int kTraceLen = 128;
static volatile uint32_t traceT[kTraceLen];
static volatile uint8_t traceAB[kTraceLen];
static volatile uint32_t traceHead = 0;
static uint32_t traceTail = 0;
static bool traceOn = false;

static inline uint8_t readAB() {
    return (digitalRead(ENC_BTNR) ? 2 : 0) | (digitalRead(ENC_BTNL) ? 1 : 0); // jak yoEncoder: B = bit 1, A = bit 0
}

// jak readEncoderISR() w controls.cpp, z diagnostyką przed wywołaniem
void readEncoderISR() {
    uint8_t ab = readAB();
    uint8_t prev = lastAB;
    isrCount = isrCount + 1;
    isrCore = (int8_t)get_core_num();
    lastIsrMs = millis();
    if (ab == prev) {
        sameState = sameState + 1;
    } else if ((ab ^ prev) == 3) {
        illegal = illegal + 1;
    } else {
        rawPos = rawPos + kQuad[(prev << 2) | ab];
    }
    lastAB = ab;
    uint32_t h = traceHead;
    traceT[h % kTraceLen] = micros();
    traceAB[h % kTraceLen] = ab;
    traceHead = h + 1;

    encoder.readEncoder_ISR();
}

void swISR() {
    swEdges = swEdges + 1;
}

// ---------------------------------------------------------------------------
// Przycisk – jak onBtnClick / onBtnDoubleClick / onBtnLongPressStart / Stop w yoRadio (tu tylko wypis)
// ---------------------------------------------------------------------------
static uint32_t swEdgesAtPress = 0;

static void printSwEdges(const char* what) {
    uint32_t e = swEdges;
    Serial.printf("[SW] %s (zboczy od poprzedniego zdarzenia: %lu; bez drgań: klik = 2, podwójny = 4)\n", what,
                  (unsigned long)(e - swEdgesAtPress));
    swEdgesAtPress = e;
}

// ---------------------------------------------------------------------------
// Stan symulowany jak w yoRadio: głośność 0–100 (controlsEvent: volume + delta * volsteps, volsteps = 1)
// ---------------------------------------------------------------------------
static int volume = 50;
static long stepsSum = 0;      // suma delta od początku ruchu
static int eventsInMove = 0;   // ile razy loop() zobaczył zmianę
static int32_t rawAtStart = 0;
static uint32_t isrAtStart = 0, sameAtStart = 0, illegalAtStart = 0;
static bool moving = false;

static void resetCounters() {
    noInterrupts();
    isrCount = 0;
    rawPos = 0;
    sameState = 0;
    illegal = 0;
    swEdges = 0;
    interrupts();
    swEdgesAtPress = 0;
    stepsSum = 0;
    eventsInMove = 0;
    rawAtStart = 0;
    isrAtStart = sameAtStart = illegalAtStart = 0;
    moving = false;
}

static void status() {
    uint8_t ab = readAB();
    Serial.printf("Piny: A(CLK) GP%d = %d, B(DT) GP%d = %d, SW GP%d = %d (%s)\n", ENC_BTNL, ab & 1, ENC_BTNR, (ab >> 1) & 1, ENC_BTNB,
                  digitalRead(ENC_BTNB), digitalRead(ENC_BTNB) ? "puszczony" : "WCIŚNIĘTY");
    Serial.printf("ENC_HALFQUARD %s -> ENCODER_STEPS %d, przyspieszenie %lu, podciąganie wewn. %s\n", ENC_HALFQUARD ? "true" : "false",
                  ENCODER_STEPS, encoder.getAcceleration(), ENC_INTERNALPULLUP ? "tak" : "nie");
    Serial.printf("Przerwania: %lu (rdzeń %d), poprawne przejścia %ld, bez zmiany stanu %lu, niedozwolone %lu, zbocza SW %lu\n",
                  (unsigned long)isrCount, isrCore, (long)rawPos, (unsigned long)sameState, (unsigned long)illegal,
                  (unsigned long)swEdges);
    Serial.printf("Pozycja yoEncoder (0–254, zawijana): %ld, głośność sym.: %d\n", encoder.readEncoder(), volume);
}

static void help() {
    Serial.println("Polecenia: h – pomoc, s – stan pinów i liczniki, r – zeruj liczniki, a N – przyspieszenie (0 = wył., yoRadio: 200),");
    Serial.println("           t – ślad przerwań wł./wył. (każde przerwanie: czas i stan AB)");
}

static void command(String cmd) {
    cmd.trim();
    String arg;
    int sp = cmd.indexOf(' ');
    if (sp > 0) {
        arg = cmd.substring(sp + 1);
        arg.trim();
        cmd = cmd.substring(0, sp);
    }
    if (cmd == "h") {
        help();
    } else if (cmd == "s") {
        status();
    } else if (cmd == "r") {
        resetCounters();
        Serial.println("Liczniki wyzerowane");
    } else if (cmd == "a" && arg.length()) {
        encoder.setAcceleration((unsigned long)arg.toInt());
        Serial.printf("Przyspieszenie: %lu\n", encoder.getAcceleration());
    } else if (cmd == "t") {
        traceOn = !traceOn;
        traceTail = traceHead;
        Serial.printf("Ślad przerwań: %s\n", traceOn ? "wł." : "wył.");
    } else if (cmd.length()) {
        help();
    }
}

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 15000) { delay(10); }
    Serial.println("\n=== Etap 14: enkoder KY-040 (yoEncoder + OneButton z yoRadio) ===");
    Serial.printf("Kompilacja: %s %s | pico_compat %s | arduino-pico %s\n", __DATE__, __TIME__, picoCompatBuildStamp(),
                  ARDUINO_PICO_VERSION_STR);
    Serial.printf("Piny: CLK GP%d, DT GP%d, SW GP%d (zasilanie modułu 3V3)\n", ENC_BTNL, ENC_BTNR, ENC_BTNB);

    lastAB = readAB();
    // jak initControls() w yoRadio
    encoder.begin();
    encoder.setup(readEncoderISR);
    encoder.setBoundaries(0, 254, true);
    encoder.setAcceleration(200);
    Serial.printf("Przerwania enkodera dołączone na rdzeniu %d (setup)\n", (int)get_core_num());

    button.attachClick([]() { printSwEdges("klik (yoRadio: start/stop, na liście – wybór)"); });
    button.attachDoubleClick([]() { printSwEdges("podwójny klik (yoRadio: radio <-> karta SD)"); });
    button.attachLongPressStart([]() { printSwEdges("długie – początek (yoRadio: lista stacji <-> odtwarzacz)"); });
    button.attachLongPressStop([]() { printSwEdges("długie – koniec"); });
    button.setClickTicks(BTN_CLICK_TICKS);
    button.setPressTicks(BTN_PRESS_TICKS);
    attachInterrupt(digitalPinToInterrupt(ENC_BTNB), swISR, CHANGE); // tylko diagnostyka drgań

    status();
    help();
    Serial.println("Kręć pokrętłem po jednym ząbku, potem szybko; naciskaj przycisk.");
}

void loop() {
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

    // ślad przerwań
    if (traceOn) {
        uint32_t head = traceHead;
        if (head - traceTail > (uint32_t)kTraceLen) {
            Serial.printf("  [ślad] pominięto %lu wpisów\n", (unsigned long)(head - traceTail - kTraceLen));
            traceTail = head - kTraceLen;
        }
        static uint32_t prevT = 0;
        while (traceTail != head) {
            uint32_t t = traceT[traceTail % kTraceLen];
            uint8_t ab = traceAB[traceTail % kTraceLen];
            Serial.printf("  [ślad] +%6lu us  A=%d B=%d\n", (unsigned long)(t - prevT), ab & 1, (ab >> 1) & 1);
            prevT = t;
            traceTail++;
        }
    }

    // jak encodersLoop() w yoRadio: delta do int8_t
    int8_t delta = encoder.encoderChanged();
    if (delta != 0) {
        if (!moving) {
            moving = true;
            rawAtStart = rawPos;
            isrAtStart = isrCount;
            sameAtStart = sameState;
            illegalAtStart = illegal;
            stepsSum = 0;
            eventsInMove = 0;
        }
        stepsSum += delta;
        eventsInMove++;
        int nv = volume + delta;
        if (nv < 0) nv = 0;
        if (nv > 100) nv = 100;
        volume = nv;
        Serial.printf("[ENC] delta %+d  -> głośność sym. %d  (pozycja %ld)\n", delta, volume, encoder.readEncoder());
    }

    // podsumowanie po zatrzymaniu pokrętła
    if (moving && millis() - lastIsrMs > 300) {
        moving = false;
        int32_t raw = rawPos - rawAtStart;
        uint8_t ab = lastAB;
        Serial.printf("[ENC] ruch: kroki %+ld w %d odczytach | przejścia %+ld (pełne cykle: %ld, reszta %ld) | przerwań %lu, "
                      "bez zmiany %lu, niedozwolonych %lu | spoczynek A=%d B=%d\n",
                      stepsSum, eventsInMove, (long)raw, (long)(raw / 4), (long)(raw % 4), (unsigned long)(isrCount - isrAtStart),
                      (unsigned long)(sameState - sameAtStart), (unsigned long)(illegal - illegalAtStart), ab & 1, (ab >> 1) & 1);
    }

    button.tick();
    delay(2);
}
