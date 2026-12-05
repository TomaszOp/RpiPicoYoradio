// ESPAsyncWebServer.h – zamiast dołączonej kopii: ESP32Async ESPAsyncWebServer + RPAsyncTCP (decyzja 2026-11-28).
#pragma once
#include <ESPAsyncWebServer.h>

#if defined(ARDUINO_ARCH_RP2040)
// PICO (2026-12-01): WebSocket bezpieczny dla wielu zadań.
// Na RP2040 ESPAsyncWebServer nie ma muteksów (ASYNCWEBSERVER_USE_MUTEX = 0; std::recursive_mutex niedostępny
// w toolchainie – brak gthreads). Wysyłanie z loop() yoRadio (textAll/text) i obsługa potwierdzeń TCP (onAck ->
// _runQueue) w zadaniu lwIP zmieniały tę samą kolejkę ramek naraz: ramki się przeplatały (powtórzony nagłówek),
// przeglądarka: „Could not decode a text frame as UTF-8”, strona ustawień pusta, zrywane połączenia.
// Rozwiązanie: każda operacja na WebSocket z kodu yoRadio wykonuje się w zadaniu lwIP (lwip_callback, synchronicznie;
// wywołane już w zadaniu lwIP – od razu), tam gdzie biblioteka robi wszystko inne.
#include <lwip_wrap.h>

class PicoAsyncWebSocket : public AsyncWebSocket {
  public:
    using AsyncWebSocket::AsyncWebSocket;

    bool text(uint32_t id, const char* message) {
        bool r = false;
        lwip_callback([&]() { r = AsyncWebSocket::text(id, message); });
        return r;
    }
    void textAll(const char* message) {
        lwip_callback([&]() { AsyncWebSocket::textAll(message); });
    }
    void cleanupClients(uint16_t maxClients = DEFAULT_MAX_WS_CLIENTS) {
        lwip_callback([&]() { AsyncWebSocket::cleanupClients(maxClients); });
    }
    void closeAll(uint16_t code = 0, const char* message = NULL) {
        lwip_callback([&]() { AsyncWebSocket::closeAll(code, message); });
    }
    size_t count() {
        size_t n = 0;
        lwip_callback([&]() { n = AsyncWebSocket::count(); });
        return n;
    }
};
#else
typedef AsyncWebSocket PicoAsyncWebSocket;
#endif
