// PICO (2026-12-27): dotyk XPT2046 na wspólnym SPI0 z ekranem ILI9341.
//
// touchscreen.loop() działa w loop() (rdzeń 0), a ekran rysuje DspTask (rdzeń 1). SPI.beginTransaction() w arduino-pico nie
// ma blokady (patrz pico_ili9341.h), więc odczyt dotyku musi trzymać blokadę ekranu. Blokada jest brana BEZ czekania:
// gdy ekran akurat rysuje, odczyt jest pomijany i powtarza się przy następnym sprawdzeniu (co 20 ms). Czekanie podnosiłoby
// priorytet DspTask do priorytetu loop() (dziedziczenie priorytetu w muteksie) i rysowanie wyprzedzałoby zadanie audio.
//
// T_IRQ (TS_IRQ) jest tylko odczytywany, bez przerwania: stan wysoki = nikt nie dotyka, wtedy SPI nie jest używane wcale.
// Podciągnięcie pinu sprawia, że bez podłączonego dotyku radio działa normalnie.
#pragma once

#include "../Touch/XPT2046/XPT2046_Touchscreen.h"

#ifndef TS_IRQ
#define TS_IRQ 255 // bez T_IRQ: odczyt przez SPI co 20 ms, jak w oryginale
#endif

class PicoXPT2046 : public XPT2046_Touchscreen {
  public:
    explicit PicoXPT2046(uint8_t cs) : XPT2046_Touchscreen(cs) {}

    bool begin() {
        if (TS_IRQ != 255) { pinMode(TS_IRQ, INPUT_PULLUP); }
        dsp.lock(); // ustawianie SPI; tu wolno czekać (setup(), jeszcze nic nie gra)
        bool ok = XPT2046_Touchscreen::begin();
        XPT2046_Touchscreen::touched(); // pierwszy odczyt włącza w układzie wyjście T_IRQ
        dsp.unlock();
        Serial.printf("[dotyk] XPT2046: CS %d, IRQ %d, wspólne SPI0 z ekranem\n", TS_CS, TS_IRQ);
        return ok;
    }

    void setRotation(uint8_t n) {
        _rotation = n % 4;
        XPT2046_Touchscreen::setRotation(n);
    }

    bool touched() {
        if (!_pressed && TS_IRQ != 255 && digitalRead(TS_IRQ) == HIGH) { return false; }
        if (!dsp.tryLock()) { return _pressed; } // ekran rysuje: zostaje poprzedni stan
        _pressed = XPT2046_Touchscreen::touched();
        if (_pressed) { _point = XPT2046_Touchscreen::getPoint(); } // z pamięci, bez drugiego odczytu SPI
        dsp.unlock();
        return _pressed;
    }

    // Ostatni punkt. TS_X_MIN..TS_Y_MAX są zmierzone przy obrocie 3 (test 05); przy obrocie 1 („Flip touch” wyłączone) surowe
    // wartości biegną odwrotnie, więc są przesuwane tak, żeby ta sama kalibracja pasowała do obu położeń. Ograniczenie do
    // zakresu: przy samej krawędzi touchscreen.cpp dostałby ujemną współrzędną w uint16_t.
    TS_Point getPoint() {
        TS_Point p = _point;
        if (_rotation == 1) {
            p.x += TS_X_MIN + TS_X_MAX - 4095;
            p.y += TS_Y_MIN + TS_Y_MAX - 4095;
        }
        p.x = constrain(p.x, TS_X_MIN, TS_X_MAX - 1);
        p.y = constrain(p.y, TS_Y_MIN, TS_Y_MAX - 1);
        return p;
    }

  private:
    TS_Point _point;
    uint8_t _rotation = 1;
    bool _pressed = false;
};
