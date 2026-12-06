// yoEncoder_pico.h – PICO: klasa yoEncoder dla Raspberry Pi Pico 2 W (RP2040/RP2350), dołączana przez yoEncoder.h.
// Enkoder odporny na drgania styków (KY-040 bez kondensatorów), to samo API co oryginalny yoEncoder – core/controls.cpp
// bez zmian. Sprawdzone w pico_tests/14b_encoder_filtr (klasa picoEncoder, 2026-12-06).
//
// Oryginał (przerwania CHANGE, test 14): drgania KY-040 dawały setki–tysiące przerwań na ruch, zgubione przejścia
// i przez przyspieszenie skoki po kilkadziesiąt kroków.
//
// Zamiast przerwań CHANGE na pinach: odczyt CLK/DT co PICO_ENC_SAMPLE_US (domyślnie 2 ms) z timera sprzętowego
// (add_repeating_timer_us, przerwanie alarmu na rdzeniu, który wywołał setup()). Drgania krótsze niż okres
// próbkowania w ogóle nie są widoczne; dłuższe dekoduje tablica stanów:
//   - poprawne przejście (zmiana jednego bitu) dodaje ±1 do licznika w obrębie ząbka,
//   - niedozwolone (zmiana obu bitów naraz – zgubione przejście) jest liczone i pomijane,
//   - ząbek liczy się dopiero w stanie spoczynkowym (A=1 B=1), gdy licznik ≥ +2 albo ≤ −2 (pełny cykl = ±4,
//     tolerancja jednego zgubionego przejścia); drganie wokół spoczynku (licznik ±1) jest odrzucane.
// Przyspieszenie liczone od prawdziwych ząbków (czas między ząbkami), ten sam współczynnik co yoEncoder
// (config.store.encacc yoRadio): dodatkowo coef / ms jednostek surowych przy ząbkach szybszych niż 200 ms.
// Pozycja w jednostkach surowych jak yoEncoder (ząbek = encoderSteps), readEncoder() = pozycja / encoderSteps.
// encoderChanged() liczy kroki z osobnego licznika bez zawijania – na granicy setBoundaries (np. 0/254) delta jest
// taka sama jak gdzie indziej (oryginalny yoEncoder dawał tam ±2 zamiast ±1).
//
// Jeden timer obsługuje wszystkie obiekty (do PICO_ENC_MAX, np. ENC i ENC2 yoRadio).
#pragma once

#include <Arduino.h>

#ifndef PICO_ENC_SAMPLE_US
#define PICO_ENC_SAMPLE_US 2000 // test 14b (2026-12-06): przy 1 ms fałszywe kroki KY-040, przy 2 ms poprawnie
#endif
#ifndef PICO_ENC_MAX
#define PICO_ENC_MAX 2
#endif

class yoEncoder {
  public:
    // diagnostyka (liczniki od startu lub od resetDiag())
    struct Diag {
        uint32_t samples;    // odczyty timera
        uint32_t valid;      // poprawne przejścia
        uint32_t illegal;    // niedozwolone (obie linie naraz)
        uint32_t rejected;   // odrzucone drgania: powrót do spoczynku z licznikiem ±1
        int32_t detents;     // ząbki (+ w prawo, − w lewo)
        uint32_t accelRaw;   // dodane przez przyspieszenie, jednostki surowe (kroki = accelRaw / encoderSteps)
        int8_t core;         // rdzeń, na którym działa timer
    };

    yoEncoder(uint8_t encoderAPin, uint8_t encoderBPin, uint8_t encoderSteps, bool internalPullup = true);

    // jak yoEncoder
    void setBoundaries(long minValue = -100, long maxValue = 100, bool circleValues = false);
    // uruchamia próbkowanie; ISR_callback nieużywany (zgodność) – warunek z readEncoderISR() w controls.cpp (LOST/UPDATING)
    // nie działa, ale encodersLoop()/loopControls() sprawdzają te same stany przed użyciem kroków
    void setup(void (*ISR_callback)(void) = nullptr);
    void begin();
    void reset(long newValue = 0);
    void enable();
    void disable();
    long readEncoder();
    void setEncoderValue(long newValue);
    long encoderChanged();
    unsigned long getAcceleration() { return rotaryAccelerationCoef; }
    void setAcceleration(unsigned long acceleration) { rotaryAccelerationCoef = acceleration; }
    void disableAcceleration() { setAcceleration(0); }
    void readEncoder_ISR() {} // zgodność z yoEncoder (próbkowanie robi timer)

    // dodatkowe
    Diag diag();
    void resetDiag();
    uint8_t pinsAB(); // bieżący stan: bit 0 = A (CLK), bit 1 = B (DT)
    long steps() { return encoderSteps; }

  private:
    static bool timerCallback(struct repeating_timer* t);
    void sample();

    portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    uint8_t encoderAPin, encoderBPin;
    long encoderSteps;
    volatile long encoder0Pos = 0; // pozycja zawijana w granicach setBoundaries
    volatile long rawTotal = 0;    // suma ruchu bez zawijania (dla encoderChanged)
    long lastSteps = 0;            // rawTotal / encoderSteps przy ostatnim encoderChanged()
    long _minEncoderValue = -32768;
    long _maxEncoderValue = 1 << 15;
    bool _circleValues = false;
    volatile bool isEnabled = true;
    unsigned long rotaryAccelerationCoef = 150;

    uint8_t prevAB = 3;
    int8_t acc = 0; // przejścia w obrębie bieżącego ząbka
    int8_t lastDir = 0;
    uint32_t lastDetentMs = 0;
    volatile Diag d = {};
};
