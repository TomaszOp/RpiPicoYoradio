// Etap 15: odbiornik IR (VS1838) z biblioteką pico_irremote (IRremoteESP8266 2.9.0 z yoRadio + alarm sprzętowy Pico).
//
// Ustawienia jak core/controls.cpp yoRadio: IRrecv irrecv(IR_PIN, IR_BUFSIZE, IR_TIMEOUT, true),
// setUnknownThreshold(12), setTolerance(35) (config.store.irtlp domyślnie), enableIRIn() w setup() – przerwanie pinu
// i alarm końca odbioru na rdzeniu 0. Dla każdego kodu: protokół, wartość (jak zapisuje yoRadio), bity, powtórzenie
// (trzymanie klawisza), opcjonalnie surowe czasy impulsów.
//
// Polecenia (wpisz i Enter): h, s, r, t N
#include <Arduino.h>
#include <IRrecv.h>
#include <IRremoteESP8266.h>
#include <IRutils.h>

#ifndef IR_PIN
#define IR_PIN 9
#endif
#ifndef IR_BUFSIZE
#define IR_BUFSIZE 128
#endif
#ifndef IR_TIMEOUT
#define IR_TIMEOUT 80
#endif

IRrecv irrecv(IR_PIN, IR_BUFSIZE, IR_TIMEOUT, true);
decode_results irResults;

static const uint16_t kMinUnknownSize = 12; // jak controls.cpp
static uint8_t tolerance = 35;              // jak config.store.irtlp
static bool showRaw = false;
static uint32_t codes = 0, repeats = 0, overflows = 0, unknown = 0;
static uint32_t lastCodeMs = 0;

static void help() {
    Serial.println("Polecenia: h – pomoc, s – stan i liczniki, r – surowe czasy wł./wył., t N – tolerancja % (yoRadio: 35)");
}

static void status() {
    Serial.printf("Pin IR GP%d = %d (%s), tolerancja %u %%, timeout %d ms, bufor %d\n", IR_PIN, digitalRead(IR_PIN),
                  digitalRead(IR_PIN) ? "spoczynek" : "SYGNAŁ", tolerance, IR_TIMEOUT, IR_BUFSIZE);
    Serial.printf("Kody %lu, powtórzenia %lu, nieznane %lu, przepełnienia bufora %lu, surowe czasy %s\n", (unsigned long)codes,
                  (unsigned long)repeats, (unsigned long)unknown, (unsigned long)overflows, showRaw ? "wł." : "wył.");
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
        showRaw = !showRaw;
        Serial.printf("Surowe czasy: %s\n", showRaw ? "wł." : "wył.");
    } else if (cmd == "t" && arg.length()) {
        long t = arg.toInt();
        if (t < 0) t = 0;
        if (t > 100) t = 100;
        tolerance = (uint8_t)t;
        irrecv.setTolerance(tolerance);
        Serial.printf("Tolerancja: %u %%\n", irrecv.getTolerance());
    } else if (cmd.length()) {
        help();
    }
}

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 15000) { delay(10); }
    Serial.println("\n=== Etap 15: odbiornik IR (pico_irremote = IRremoteESP8266 " _IRREMOTEESP8266_VERSION_STR " + alarm Pico) ===");
    Serial.printf("Kompilacja: %s %s | pico_compat %s | arduino-pico %s\n", __DATE__, __TIME__, picoCompatBuildStamp(),
                  ARDUINO_PICO_VERSION_STR);
    Serial.printf("Odbiornik: OUT GP%d (nóżka 12 dla GP9), zasilanie 3V3\n", IR_PIN);

    // jak initControls() w yoRadio
    pinMode(IR_PIN, INPUT);
    irrecv.setUnknownThreshold(kMinUnknownSize);
    irrecv.setTolerance(tolerance);
    irrecv.enableIRIn();
    Serial.printf("Odbiór IR włączony na rdzeniu %d (setup)\n", (int)get_core_num());

    status();
    help();
    Serial.println("Naciskaj klawisze pilota (krótko i przytrzymując).");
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

    if (irrecv.decode(&irResults)) {
        uint32_t now = millis();
        codes++;
        if (irResults.repeat) repeats++;
        if (irResults.overflow) overflows++;
        if (irResults.decode_type == decode_type_t::UNKNOWN) unknown++;
        Serial.printf("[IR] %-12s 0x%08lX%08lX  bity %u  %s  (+%lu ms)%s\n", typeToString(irResults.decode_type, false).c_str(),
                      (unsigned long)(irResults.value >> 32), (unsigned long)(irResults.value & 0xFFFFFFFFUL), irResults.bits,
                      irResults.repeat ? "POWTÓRZENIE" : "nowy", (unsigned long)(lastCodeMs ? now - lastCodeMs : 0),
                      irResults.overflow ? "  [PRZEPEŁNIENIE BUFORA]" : "");
        // yoRadio (controls.cpp irLoop): kody o wartości < 256 są pomijane
        if (irResults.value < 256) { Serial.println("     (yoRadio pominie ten kod: wartość < 256)"); }
        if (showRaw) {
            Serial.print(resultToHumanReadableBasic(&irResults));
            Serial.println(resultToTimingInfo(&irResults));
        }
        lastCodeMs = now;
        irrecv.resume();
    }
    delay(5);
}
