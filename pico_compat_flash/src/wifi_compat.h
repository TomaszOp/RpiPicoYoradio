// wifi_compat.h – Wi-Fi i czas w interfejsie ESP32 (WiFi.h z arduino-esp32 3.x) na arduino-pico 6.1.0 (CYW43).
//
// Ustalenia: projekt.md („Wi-Fi i czas”), analiza_wifi_czas.md rozdz. 6:
//   - WiFi.begin -> beginNoBlock (yoRadio samo czeka w pętli na status()), reconnect() = disconnect + beginNoBlock,
//   - setSleep(false) -> noLowPowerMode(),
//   - onEvent emulowane zadaniem FreeRTOS (GOT_IP / DISCONNECTED, odpytywanie co 250 ms, niski priorytet;
//     rdzeń 0 razem z zadaniem lwIP – zmiana względem ustalenia „rdzeń 1” po teście 06),
//   - ślad wywołań sterownika: -DWIFI_COMPAT_TRACE=1,
//   - WIFI_AUTH_OPEN -> ENC_TYPE_NONE,
//   - configTime: #undef makra arduino-pico + funkcja zgodna z ESP32 (offsety -> TZ, NTP.begin),
//   - getLocalTime: time() + localtime_r, czas ważny od 2021 r., z limitem czasu.
//
// Obiekt WiFi: kod projektu (wymuszony pico_compat.h) widzi „WiFi” jako WiFiCompat – cienką nakładkę, która
// przekazuje wywołania do jedynego obiektu ::WiFi z arduino-pico (stan sterownika jest jeden, biblioteki
// kompilowane bez pico_compat.h używają tego samego ::WiFi).
//
// Tylko płytki z CYW43 (Pico W / Pico 2 W); na innych płytkach plik jest pusty.
#pragma once

#if defined(PICO_CYW43_SUPPORTED)

#include <Arduino.h>
#include <WiFi.h>
#include <time.h>

#include <functional>

#ifdef configTime
#undef configTime // makro ESP8266 z WiFiNTP.h: inne znaczenie argumentów (timeout, offset ignorowany)
#endif

// ----- zdarzenia (podzbiór arduino-esp32 3.x; emulowane są GOT_IP i DISCONNECTED) -----
enum arduino_event_id_t {
    ARDUINO_EVENT_NONE = 0,
    ARDUINO_EVENT_WIFI_READY,
    ARDUINO_EVENT_WIFI_SCAN_DONE,
    ARDUINO_EVENT_WIFI_STA_START,
    ARDUINO_EVENT_WIFI_STA_STOP,
    ARDUINO_EVENT_WIFI_STA_CONNECTED,
    ARDUINO_EVENT_WIFI_STA_DISCONNECTED,
    ARDUINO_EVENT_WIFI_STA_AUTHMODE_CHANGE,
    ARDUINO_EVENT_WIFI_STA_GOT_IP,
    ARDUINO_EVENT_WIFI_STA_GOT_IP6,
    ARDUINO_EVENT_WIFI_STA_LOST_IP,
    ARDUINO_EVENT_WIFI_AP_START,
    ARDUINO_EVENT_WIFI_AP_STOP,
    ARDUINO_EVENT_WIFI_AP_STACONNECTED,
    ARDUINO_EVENT_WIFI_AP_STADISCONNECTED,
    ARDUINO_EVENT_MAX
};
typedef arduino_event_id_t WiFiEvent_t;

// Na ESP32 unia z danymi zdarzenia; yoRadio jej nie czyta – tu tylko powód rozłączenia (kod CYW43).
struct WiFiEventInfo_t {
    struct {
        uint8_t reason;
    } wifi_sta_disconnected;
};

typedef void (*WiFiEventCb)(WiFiEvent_t event);
typedef std::function<void(WiFiEvent_t event, WiFiEventInfo_t info)> WiFiEventFuncCb;
typedef size_t wifi_event_id_t;

#define WIFI_AUTH_OPEN ENC_TYPE_NONE

// Dostęp do prawdziwego obiektu arduino-pico (przed #define WiFi niżej).
inline WiFiClass& picoWiFi() {
    return ::WiFi;
}

// WORKAROUND(W6): patrz projekt.md, „WAŻNE: obejścia do usunięcia”.
// Blokada wszystkich wywołań ::WiFi (rekurencyjny muteks FreeRTOS). Test 06: odczyt stanu albo RSSI z innego zadania
// w czasie begin()/reconnect() (inicjalizacja CYW43, dołączanie do sieci) zawieszał sterownik. Każda metoda
// WiFiCompat bierze tę blokadę; kod, który woła picoWiFi() bezpośrednio, też powinien (WiFiCompatLock l;).
// Uwaga: w czasie begin()/reconnect() (3–7 s) inne wywołania WiFi.* czekają.
void wifiCompatStatusSeen(int st);         // wewnętrzne: sygnał zmiany stanu dla zadania zdarzeń
void wifiCompatTrace(const char* what);    // wewnętrzne: ślad (WIFI_COMPAT_TRACE)

struct WiFiCompatLock {
    WiFiCompatLock();
    ~WiFiCompatLock();
    WiFiCompatLock(const WiFiCompatLock&) = delete;
    WiFiCompatLock& operator=(const WiFiCompatLock&) = delete;
};

class WiFiCompatClass {
  public:
    // ----- tryb, połączenie -----
    // WIFI_AP / WIFI_OFF wybrane przez aplikację: koniec automatycznych ponowień STA (jak ESP32, gdzie STA jest
    // wtedy wyłączone, a reconnect() nic nie robi).
    bool mode(WiFiMode_t m);
    WiFiMode_t getMode() {
        WiFiCompatLock l;
        return picoWiFi().getMode();
    }
    // beginNoBlock arduino-pico: nie czeka na adres IP (jak ESP32), ale czeka na dołączenie do sieci (3–7 s, test 06).
    // channel ignorowany, bssid przekazywany.
    wl_status_t begin(const char* ssid, const char* passphrase = nullptr, int32_t channel = 0, const uint8_t* bssid = nullptr,
                      bool connect = true);
    bool reconnect();
    bool disconnect(bool wifioff = false, bool eraseap = false);
    wl_status_t status() {
        WiFiCompatLock l;
        wl_status_t st = (wl_status_t)picoWiFi().status();
        wifiCompatStatusSeen(st);
        return st;
    }
    bool isConnected() { return status() == WL_CONNECTED; }
    bool setSleep(bool enabled);
    bool setAutoReconnect(bool autoReconnect) {
        _autoReconnect = autoReconnect;
        return true;
    }
    bool getAutoReconnect() { return _autoReconnect; }
    bool setHostname(const char* name) {
        WiFiCompatLock l;
        picoWiFi().setHostname(name);
        return true;
    }
    const char* getHostname() {
        WiFiCompatLock l;
        return picoWiFi().getHostname();
    }

    // ----- zdarzenia -----
    wifi_event_id_t onEvent(WiFiEventCb cb, WiFiEvent_t event = ARDUINO_EVENT_MAX);
    wifi_event_id_t onEvent(WiFiEventFuncCb cb, WiFiEvent_t event = ARDUINO_EVENT_MAX);
    void removeEvent(wifi_event_id_t id);

    // ----- adresy -----
    IPAddress localIP() {
        WiFiCompatLock l;
        return picoWiFi().localIP();
    }
    IPAddress subnetMask() {
        WiFiCompatLock l;
        return picoWiFi().subnetMask();
    }
    IPAddress gatewayIP() {
        WiFiCompatLock l;
        return picoWiFi().gatewayIP();
    }
    IPAddress dnsIP(uint8_t n = 0) {
        WiFiCompatLock l;
        return picoWiFi().dnsIP(n);
    }
    bool config(IPAddress ip, IPAddress gw, IPAddress mask, IPAddress dns1 = (uint32_t)0, IPAddress dns2 = (uint32_t)0) {
        WiFiCompatLock l;
        // kolejność argumentów jak na ESP32 (ip, gateway, subnet, dns); arduino-pico: (ip, dns, gateway, subnet)
        picoWiFi().config(ip, dns1 == IPAddress((uint32_t)0) ? gw : dns1, gw, mask);
        if (dns2 != IPAddress((uint32_t)0)) { picoWiFi().setDNS(dns1, dns2); }
        return true;
    }
    String macAddress() {
        WiFiCompatLock l;
        return picoWiFi().macAddress();
    }
    uint8_t* macAddress(uint8_t* mac) {
        WiFiCompatLock l;
        return picoWiFi().macAddress(mac);
    }
    String SSID() {
        WiFiCompatLock l;
        return picoWiFi().SSID();
    }
    int32_t RSSI() {
        WiFiCompatLock l;
        return picoWiFi().RSSI();
    }
    int32_t channel(); // WORKAROUND(W3): kanał STA z „chanspec” (arduino-pico 6.1.0 channel() zwracał 1 przy sieci na kanale 6)
    int hostByName(const char* host, IPAddress& ip) {
        WiFiCompatLock l;
        return picoWiFi().hostByName(host, ip);
    }

    // ----- AP -----
    bool softAP(const char* ssid, const char* passphrase = nullptr, int channel = 1, int ssid_hidden = 0, int max_connection = 4) {
        WiFiCompatLock l;
        return picoWiFi().softAP(ssid, passphrase, channel, ssid_hidden, max_connection);
    }
    // WORKAROUND(W1): arduino-pico 6.4.0: softAPdisconnect() w samym trybie AP woła disconnect(), który zamyka tylko STA – AP (i jego
    // interfejs lwIP jako domyślny) zostaje. Test 06: po powrocie do STA ruch szedł przez martwy interfejs AP.
    bool softAPdisconnect(bool wifioff = false);
    IPAddress softAPIP() {
        WiFiCompatLock l;
        return picoWiFi().softAPIP();
    }
    uint8_t softAPgetStationNum() {
        WiFiCompatLock l;
        return picoWiFi().softAPgetStationNum();
    }
    String softAPmacAddress() {
        WiFiCompatLock l;
        return picoWiFi().softAPmacAddress();
    }

    // ----- skanowanie -----
    int16_t scanNetworks(bool async = false, bool show_hidden = false) {
        (void)show_hidden;
        WiFiCompatLock l;
        wifiCompatTrace("scanNetworks");
        return picoWiFi().scanNetworks(async);
    }
    int16_t scanComplete() {
        WiFiCompatLock l;
        return picoWiFi().scanComplete();
    }
    void scanDelete() {
        WiFiCompatLock l;
        picoWiFi().scanDelete();
    }
    // Uwaga: na ESP32 SSID(i) zwraca String; tu const char* (yoRadio przekazuje wynik do printf("%s")).
    const char* SSID(uint8_t i) {
        WiFiCompatLock l;
        return picoWiFi().SSID(i);
    }
    int32_t RSSI(uint8_t i) {
        WiFiCompatLock l;
        return picoWiFi().RSSI(i);
    }
    uint8_t encryptionType(uint8_t i) {
        WiFiCompatLock l;
        return picoWiFi().encryptionType(i);
    }
    int32_t channel(uint8_t i) {
        WiFiCompatLock l;
        return picoWiFi().channel(i);
    }

    // ----- diagnostyka (nie ma na ESP32) -----
    uint32_t eventCount(WiFiEvent_t e);

  private:
    bool _autoReconnect = true;
};

extern WiFiCompatClass WiFiCompat;
#define WiFi WiFiCompat

// ----- czas (jak arduino-esp32: esp32-hal-time.c) -----
// Strefa stała z offsetów jak na ESP32: TZ = "UTC<-gmt>DST<-gmt-dst>". Serwery NTP: od razu, gdy jest połączenie,
// inaczej po zdarzeniu GOT_IP (NTP.begin w arduino-pico rozwiązuje nazwę przez DNS).
void configTime(long gmtOffset_sec, int daylightOffset_sec, const char* server1, const char* server2 = nullptr,
                const char* server3 = nullptr);
void configTzTime(const char* tz, const char* server1, const char* server2 = nullptr, const char* server3 = nullptr);
bool getLocalTime(struct tm* info, uint32_t ms = 5000);

#endif // PICO_CYW43_SUPPORTED
