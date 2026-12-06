// Etap 14b: enkoder KY-040 z filtrem programowym (picoEncoder) – kontynuacja testu 14 bez kondensatorów.
//
// Test 14 (yoEncoder, przerwania CHANGE): drgania styków dawały setki–tysiące przerwań na ruch, zgubione przejścia
// i – przez przyspieszenie – skoki po kilkadziesiąt kroków. Tu picoEncoder: odczyt pinów co PICO_ENC_SAMPLE_US
// z timera, ząbek liczony dopiero po cyklu kończącym się w spoczynku (A=1 B=1), przyspieszenie od ząbków.
//
// Ustawienia jak core/controls.cpp yoRadio: picoEncoder(ENC_BTNL, ENC_BTNR, 4, ENC_INTERNALPULLUP), setup(),
// setBoundaries(0, 254, true), przyspieszenie 200 (config.store.encacc), encoderChanged() do int8_t w loop();
// przycisk OneButton(ENC_BTNB, true, ENC_INTERNALPULLUP), klik 300 ms, długie 500 ms.
//
// Polecenia (wpisz i Enter): h, s, r, a N
#include <Arduino.h>
#include "picoEncoder.h"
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
#ifndef ENC_INTERNALPULLUP
#define ENC_INTERNALPULLUP true
#endif
#ifndef BTN_CLICK_TICKS
#define BTN_CLICK_TICKS 300
#endif
#ifndef BTN_PRESS_TICKS
#define BTN_PRESS_TICKS 500
#endif
#define ENCODER_STEPS 4 // jak ENC_HALFQUARD false (wynik testu 14)

picoEncoder encoder = picoEncoder(ENC_BTNL, ENC_BTNR, ENCODER_STEPS, ENC_INTERNALPULLUP);
OneButton button(ENC_BTNB, true, ENC_INTERNALPULLUP);

// zbocza na SW (diagnostyka drgań przycisku, jak test 14)
static volatile uint32_t swEdges = 0;
static uint32_t swEdgesAtPress = 0;
void swISR() {
    swEdges = swEdges + 1;
}

static void printSwEdges(const char* what) {
    uint32_t e = swEdges;
    Serial.printf("[SW] %s (zboczy od poprzedniego zdarzenia: %lu)\n", what, (unsigned long)(e - swEdgesAtPress));
    swEdgesAtPress = e;
}

// głośność symulowana jak controlsEvent() yoRadio (volsteps = 1)
static int volume = 50;
static long stepsSum = 0;
static int eventsInMove = 0;
static picoEncoder::Diag atStart, prevSnap;
static uint32_t lastActivityMs = 0;
static uint32_t lastValid = 0, lastRejected = 0, lastIllegal = 0;
static bool moving = false;

static void status() {
    uint8_t ab = encoder.pinsAB();
    picoEncoder::Diag d = encoder.diag();
    Serial.printf("Piny: A(CLK) GP%d = %d, B(DT) GP%d = %d, SW GP%d = %d (%s)\n", ENC_BTNL, ab & 1, ENC_BTNR, (ab >> 1) & 1, ENC_BTNB,
                  digitalRead(ENC_BTNB), digitalRead(ENC_BTNB) ? "puszczony" : "WCIŚNIĘTY");
    Serial.printf("Próbkowanie co %d us na rdzeniu %d, przyspieszenie %lu\n", PICO_ENC_SAMPLE_US, d.core, encoder.getAcceleration());
    Serial.printf("Od zerowania: ząbki %+ld, przejścia %lu, niedozwolone %lu, odrzucone drgania %lu, kroki z przyspieszenia %.2f, "
                  "odczytów %lu, zbocza SW %lu\n",
                  (long)d.detents, (unsigned long)d.valid, (unsigned long)d.illegal, (unsigned long)d.rejected,
                  (double)d.accelRaw / encoder.steps(), (unsigned long)d.samples, (unsigned long)swEdges);
    Serial.printf("Pozycja (0–254, zawijana): %ld, głośność sym.: %d\n", encoder.readEncoder(), volume);
}

static void help() {
    Serial.println("Polecenia: h – pomoc, s – stan i liczniki, r – zeruj liczniki, a N – przyspieszenie (0 = wył., yoRadio: 200)");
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
        encoder.resetDiag();
        noInterrupts();
        swEdges = 0;
        interrupts();
        swEdgesAtPress = 0;
        lastValid = lastRejected = lastIllegal = 0;
        prevSnap = encoder.diag();
        moving = false;
        Serial.println("Liczniki wyzerowane");
    } else if (cmd == "a" && arg.length()) {
        encoder.setAcceleration((unsigned long)arg.toInt());
        Serial.printf("Przyspieszenie: %lu\n", encoder.getAcceleration());
    } else if (cmd.length()) {
        help();
    }
}

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 15000) { delay(10); }
    Serial.println("\n=== Etap 14b: enkoder KY-040 z filtrem programowym (picoEncoder) ===");
    Serial.printf("Kompilacja: %s %s | pico_compat %s | arduino-pico %s\n", __DATE__, __TIME__, picoCompatBuildStamp(),
                  ARDUINO_PICO_VERSION_STR);
    Serial.printf("Piny: CLK GP%d, DT GP%d, SW GP%d (zasilanie modułu 3V3)\n", ENC_BTNL, ENC_BTNR, ENC_BTNB);

    // jak initControls() w yoRadio
    encoder.begin();
    encoder.setup();
    encoder.setBoundaries(0, 254, true);
    encoder.setAcceleration(200);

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

    picoEncoder::Diag d = encoder.diag();
    if (d.valid != lastValid || d.rejected != lastRejected || d.illegal != lastIllegal) {
        lastValid = d.valid;
        lastRejected = d.rejected;
        lastIllegal = d.illegal;
        lastActivityMs = millis();
        if (!moving) {
            moving = true;
            atStart = prevSnap; // stan sprzed pierwszej zmiany – ta zmiana też wchodzi do podsumowania
            stepsSum = 0;
            eventsInMove = 0;
        }
    }
    prevSnap = d;

    // jak encodersLoop() w yoRadio: delta do int8_t
    int8_t delta = encoder.encoderChanged();
    if (delta != 0) {
        stepsSum += delta;
        eventsInMove++;
        int nv = volume + delta;
        if (nv < 0) nv = 0;
        if (nv > 100) nv = 100;
        volume = nv;
        Serial.printf("[ENC] delta %+d  -> głośność sym. %d  (pozycja %ld)\n", delta, volume, encoder.readEncoder());
    }

    // podsumowanie po zatrzymaniu pokrętła
    if (moving && millis() - lastActivityMs > 300) {
        moving = false;
        uint8_t ab = encoder.pinsAB();
        Serial.printf("[ENC] ruch: ząbki %+ld | kroki %+ld w %d odczytach (z przyspieszenia %.2f) | przejścia %lu, "
                      "niedozwolone %lu, odrzucone drgania %lu | spoczynek A=%d B=%d\n",
                      (long)(d.detents - atStart.detents), stepsSum, eventsInMove,
                      (double)(d.accelRaw - atStart.accelRaw) / encoder.steps(),
                      (unsigned long)(d.valid - atStart.valid), (unsigned long)(d.illegal - atStart.illegal),
                      (unsigned long)(d.rejected - atStart.rejected), ab & 1, (ab >> 1) & 1);
    }

    button.tick();
    delay(2);
}
