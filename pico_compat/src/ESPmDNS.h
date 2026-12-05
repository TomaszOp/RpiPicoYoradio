// ESPmDNS.h – zaślepka mDNS ESP32 dla yoRadio na Pico. mDNS odłożony (decyzja użytkownika 2026-11-29, projekt.md);
// strona radia dostępna pod adresem IP. Docelowo: LEAmDNS z arduino-pico (ustalenie z analiza_pozostale.md).
#pragma once

#include <Arduino.h>

class MDNSStub {
  public:
    bool begin(const char* hostname) {
        (void)hostname;
        return true;
    }
    void end() {}
    bool addService(const char* service, const char* proto, uint16_t port) {
        (void)service;
        (void)proto;
        (void)port;
        return true;
    }
    void update() {}
};

static MDNSStub MDNS;
