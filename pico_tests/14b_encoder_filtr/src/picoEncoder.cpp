// picoEncoder.cpp – enkoder próbkowany timerem (opis w picoEncoder.h)
#include "picoEncoder.h"
#include <pico/time.h>

static picoEncoder* g_encoders[PICO_ENC_MAX] = {};
static struct repeating_timer g_timer;
static bool g_timerOn = false;

// przejście prev -> cur: +1 / −1, 0 = bez zmiany albo niedozwolone (jak tablica yoEncoder, indeks prev<<2 | cur)
static const int8_t kQuad[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};
static const uint8_t kRest = 3; // spoczynek KY-040: A=1 B=1

picoEncoder::picoEncoder(uint8_t a, uint8_t b, uint8_t steps, bool internalPullup)
    : encoderAPin(a), encoderBPin(b), encoderSteps(steps) {
    pinMode(encoderAPin, internalPullup ? INPUT_PULLUP : INPUT);
    pinMode(encoderBPin, internalPullup ? INPUT_PULLUP : INPUT);
}

uint8_t picoEncoder::pinsAB() {
    return (digitalRead(encoderBPin) ? 2 : 0) | (digitalRead(encoderAPin) ? 1 : 0);
}

bool picoEncoder::timerCallback(struct repeating_timer*) {
    for (int i = 0; i < PICO_ENC_MAX; i++) {
        if (g_encoders[i]) { g_encoders[i]->sample(); }
    }
    return true;
}

void picoEncoder::sample() {
    d.samples = d.samples + 1;
    uint8_t ab = pinsAB();
    if (ab == prevAB) { return; }
    uint8_t prev = prevAB;
    prevAB = ab;
    if ((ab ^ prev) == 3) {
        d.illegal = d.illegal + 1; // zgubione przejście – pomijamy, ząbek rozstrzygnie stan spoczynkowy
    } else {
        d.valid = d.valid + 1;
        acc += kQuad[(prev << 2) | ab];
    }
    if (ab != kRest) { return; }

    // spoczynek: rozstrzygnięcie ząbka
    int8_t dir = acc >= 2 ? 1 : (acc <= -2 ? -1 : 0);
    if (dir == 0 && acc != 0) { d.rejected = d.rejected + 1; }
    acc = 0;
    if (dir == 0 || !isEnabled) { return; }

    uint32_t now = millis();
    long delta = dir * encoderSteps;
    // przyspieszenie jak yoEncoder: przy ząbkach w tę samą stronę szybciej niż co 200 ms dodatkowo coef / ms
    // (najwyżej coef / 4) jednostek surowych
    if (rotaryAccelerationCoef > 1 && dir == lastDir) {
        uint32_t dt = now - lastDetentMs;
        if (dt < 200) {
            if (dt < 4) { dt = 4; }
            long extra = (long)(rotaryAccelerationCoef / dt);
            delta += dir * extra;
            d.accelRaw = d.accelRaw + (uint32_t)extra;
        }
    }
    lastDir = dir;
    lastDetentMs = now;
    d.detents = d.detents + dir;

    portENTER_CRITICAL_ISR(&mux);
    long p = encoder0Pos + delta;
    if (p > _maxEncoderValue) { p = _circleValues ? _minEncoderValue : _maxEncoderValue; }
    if (p < _minEncoderValue) { p = _circleValues ? _maxEncoderValue : _minEncoderValue; }
    encoder0Pos = p;
    rawTotal = rawTotal + delta;
    portEXIT_CRITICAL_ISR(&mux);
}

// dzielenie z zaokrągleniem w dół (także dla ujemnych), żeby ułamki z przyspieszenia nie dawały kroku w złą stronę
static long floorDiv(long a, long b) {
    long q = a / b;
    return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q;
}

void picoEncoder::setBoundaries(long minValue, long maxValue, bool circleValues) {
    _minEncoderValue = minValue * encoderSteps;
    _maxEncoderValue = maxValue * encoderSteps;
    _circleValues = circleValues;
}

void picoEncoder::setup(void (*)(void)) {
    prevAB = pinsAB();
    acc = 0;
    d.core = (int8_t)get_core_num();
    for (int i = 0; i < PICO_ENC_MAX; i++) {
        if (g_encoders[i] == this) { return; }
    }
    for (int i = 0; i < PICO_ENC_MAX; i++) {
        if (!g_encoders[i]) {
            g_encoders[i] = this;
            break;
        }
    }
    if (!g_timerOn) {
        // ujemny okres: odstęp między początkami wywołań (stały rytm)
        g_timerOn = add_repeating_timer_us(-(int64_t)PICO_ENC_SAMPLE_US, timerCallback, nullptr, &g_timer);
    }
}

void picoEncoder::begin() {
    portENTER_CRITICAL(&mux);
    lastSteps = floorDiv(rawTotal, encoderSteps);
    portEXIT_CRITICAL(&mux);
}

void picoEncoder::reset(long newValue) {
    newValue = newValue * encoderSteps;
    portENTER_CRITICAL(&mux);
    encoder0Pos = newValue;
    if (encoder0Pos > _maxEncoderValue) { encoder0Pos = _circleValues ? _minEncoderValue : _maxEncoderValue; }
    if (encoder0Pos < _minEncoderValue) { encoder0Pos = _circleValues ? _maxEncoderValue : _minEncoderValue; }
    lastSteps = floorDiv(rawTotal, encoderSteps); // jak yoEncoder: po reset() encoderChanged() zwraca 0
    portEXIT_CRITICAL(&mux);
}

void picoEncoder::enable() {
    isEnabled = true;
}

void picoEncoder::disable() {
    isEnabled = false;
}

long picoEncoder::readEncoder() {
    portENTER_CRITICAL(&mux);
    long p = encoder0Pos;
    portEXIT_CRITICAL(&mux);
    return p / encoderSteps;
}

void picoEncoder::setEncoderValue(long newValue) {
    reset(newValue);
}

long picoEncoder::encoderChanged() {
    portENTER_CRITICAL(&mux);
    long s = floorDiv(rawTotal, encoderSteps);
    portEXIT_CRITICAL(&mux);
    long diff = s - lastSteps;
    lastSteps = s;
    return diff;
}

picoEncoder::Diag picoEncoder::diag() {
    Diag c;
    portENTER_CRITICAL(&mux);
    c.samples = d.samples;
    c.valid = d.valid;
    c.illegal = d.illegal;
    c.rejected = d.rejected;
    c.detents = d.detents;
    c.accelRaw = d.accelRaw;
    c.core = d.core;
    portEXIT_CRITICAL(&mux);
    return c;
}

void picoEncoder::resetDiag() {
    portENTER_CRITICAL(&mux);
    int8_t core = d.core;
    d.samples = d.valid = d.illegal = d.rejected = d.accelRaw = 0;
    d.detents = 0;
    d.core = core;
    portEXIT_CRITICAL(&mux);
}
