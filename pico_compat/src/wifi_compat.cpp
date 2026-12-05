// wifi_compat.cpp – realizacja wifi_compat.h (opis i ustalenia w nagłówku).
#include "wifi_compat.h"
#include "serial_compat.h" // konsola bez blokowania

#if defined(PICO_CYW43_SUPPORTED)

#include <FreeRTOS.h>
#include <semphr.h>
#include <task.h>

#include <RP2040Version.h>
#include <cyw43.h>
#include <lwip_wrap.h>
#include <lwip/netif.h>
#include <hardware/gpio.h>
#include <pico/time.h>

#include <vector>

WiFiCompatClass WiFiCompat;

// WORKAROUND(W5): patrz projekt.md, „WAŻNE: obejścia do usunięcia”.
// Dłuższe wyłączenie CYW43 przy starcie (test 06): po zawieszeniu sterownika układ Wi-Fi nie wracał do pracy
// po restarcie programowym ani po wgraniu programu, dopiero po odłączeniu zasilania. arduino-pico przy inicjalizacji
// (initVariant -> init_cyw43_wifi -> cyw43_spi_reset) trzyma WL_REG_ON w stanie niskim tylko 20 ms.
// Ten konstruktor działa wcześniej (przed main/initVariant) i wyłącza regulator CYW43 na WIFI_COMPAT_REG_OFF_MS.
// arduino-pico od 6.3.0 (PR #3551) ma działającą blokadę CYW43 pod FreeRTOS – przyczyna zawieszania usunięta,
// więc domyślnie wyłączone (ręcznie: WiFi.powerOff()/powerOn() w 6.4). Na starszych wersjach zostaje 200 ms.
#ifndef WIFI_COMPAT_REG_OFF_MS
#if defined(ARDUINO_PICO_MAJOR) && (ARDUINO_PICO_MAJOR > 6 || (ARDUINO_PICO_MAJOR == 6 && ARDUINO_PICO_MINOR >= 3))
#define WIFI_COMPAT_REG_OFF_MS 0
#else
#define WIFI_COMPAT_REG_OFF_MS 200
#endif
#endif
#if WIFI_COMPAT_REG_OFF_MS > 0
__attribute__((constructor)) static void wifiCompatPowerCycleCyw43() {
    gpio_init(CYW43_PIN_WL_REG_ON);
    gpio_set_dir(CYW43_PIN_WL_REG_ON, GPIO_OUT);
    gpio_put(CYW43_PIN_WL_REG_ON, false);
    busy_wait_ms(WIFI_COMPAT_REG_OFF_MS);
}
#endif

// Ślad wywołań sterownika (diagnostyka etapu 06): -DWIFI_COMPAT_TRACE=1 w build_flags.
#if defined(WIFI_COMPAT_TRACE) && WIFI_COMPAT_TRACE
#define WTRACE(fmt, ...) picoSerial.printf("  [wifi %lu ms, rdzeń %u] " fmt "\n", (unsigned long)millis(), get_core_num(), ##__VA_ARGS__)
#else
#define WTRACE(fmt, ...) \
    do { \
    } while (0)
#endif

void picoHangMonitorStart(); // hang_monitor.cpp

namespace {

struct EventHandler {
    wifi_event_id_t id;
    WiFiEvent_t event; // ARDUINO_EVENT_MAX = wszystkie
    WiFiEventCb cb;
    WiFiEventFuncCb fcb;
};

SemaphoreHandle_t g_mux = nullptr;     // lista handlerów
SemaphoreHandle_t g_wifiMux = nullptr; // wywołania ::WiFi z warstwy zgodności (begin/reconnect/disconnect/odpytywanie)
std::vector<EventHandler> g_handlers;
wifi_event_id_t g_nextId = 1;
TaskHandle_t g_task = nullptr;

// Zapamiętane dane do reconnect()
String g_ssid, g_pass;
volatile bool g_wantConnected = false; // begin() bez późniejszego disconnect()
volatile uint32_t g_lastAttemptMs = 0;  // koniec ostatniego begin()/reconnect(): od niego liczymy czas na DHCP

// Serwery NTP czekające na połączenie
String g_ntp1, g_ntp2;
volatile bool g_ntpPending = false;
uint32_t g_ntpStartMs = 0; // diagnostyka: kiedy uruchomiono NTP (0 = nie uruchomiono albo już zgłoszono wynik)

volatile uint32_t g_eventCount[ARDUINO_EVENT_MAX] = {};

const uint32_t POLL_MS = 250; // odpytywanie stanu (ustalenie: ok. 500 ms; 250 ms = krótsze opóźnienie GOT_IP)
// Jak ESP32: kolejne DISCONNECTED, dopóki nie ma połączenia. Liczone od końca ostatniej próby (begin/reconnect),
// bo begin() w arduino-pico wraca po dołączeniu do sieci, ale przed przydzieleniem adresu przez DHCP (test 06:
// ponowienie po 1 s od begin przerywało DHCP pierwszej, udanej próby).
const uint32_t DISCONNECTED_REPEAT_MS = 15000;

void lockInit() {
    if (!g_mux) {
        g_mux = xSemaphoreCreateMutex();
        g_wifiMux = xSemaphoreCreateRecursiveMutex();
    }
}

typedef WiFiCompatLock WiFiLock;

void startNtp() {
    if (g_ntp1.length() == 0) { return; }
    WTRACE("NTP.begin(%s%s%s)", g_ntp1.c_str(), g_ntp2.length() ? ", " : "", g_ntp2.c_str());
    {
        // Diagnostyka (yoRadio test 11b: czas niezsynchronizowany) – czy nazwa serwera NTP się rozwiązuje
        IPAddress a;
        bool ok = picoWiFi().hostByName(g_ntp1.c_str(), a) == 1;
        picoSerial.printf("[pico_compat] NTP: %s -> %s, strefa TZ=%s\n", g_ntp1.c_str(), ok ? a.toString().c_str() : "BŁĄD DNS",
                      getenv("TZ") ? getenv("TZ") : "-");
    }
    if (g_ntp2.length()) {
        NTP.begin(g_ntp1.c_str(), g_ntp2.c_str());
    } else {
        NTP.begin(g_ntp1.c_str());
    }
    g_ntpPending = false;
    g_ntpStartMs = millis();
}

// Diagnostyka (yoRadio test 11b: czas 1900): jednorazowy komunikat o wyniku synchronizacji NTP
void checkNtpResult() {
    if (!g_ntpStartMs) { return; }
    time_t now = time(nullptr);
    if (now > 1640995200) { // po 2022-01-01
        struct tm t;
        localtime_r(&now, &t);
        picoSerial.printf("[pico_compat] NTP: czas ustawiony po %lu ms: %04d-%02d-%02d %02d:%02d:%02d (TZ=%s)\n",
                      (unsigned long)(millis() - g_ntpStartMs), t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec,
                      getenv("TZ") ? getenv("TZ") : "-");
        g_ntpStartMs = 0;
    } else if (millis() - g_ntpStartMs > 30000) {
        picoSerial.println("[pico_compat] NTP: brak odpowiedzi serwera czasu po 30 s");
        g_ntpStartMs = 0;
    }
}

// WORKAROUND(W1): patrz projekt.md, „WAŻNE: obejścia do usunięcia”.
// Interfejs STA jako domyślny w lwIP (w zadaniu lwIP). arduino-pico ustawia domyślny interfejs tylko wtedy, gdy
// żadnego nie ma, więc po zamknięciu AP przy działającym STA trasa domyślna mogła zostać pusta.
void ensureStaDefault() {
    IPAddress sta = picoWiFi().localIP();
    if (sta == IPAddress((uint32_t)0)) { return; }
    uint32_t a = (uint32_t)sta;
    bool changed = false;
    lwip_callback([a, &changed]() {
        for (struct netif* n = netif_list; n; n = n->next) {
            if (ip4_addr_get_u32(netif_ip4_addr(n)) == a) {
                if (netif_default != n) {
                    netif_set_default(n);
                    changed = true;
                }
                return;
            }
        }
    });
    if (changed) { WTRACE("trasa domyślna ustawiona na interfejs STA %s", sta.toString().c_str()); }
}

// WORKAROUND(W1): zamknięcie AP (z jego interfejsem lwIP i serwerem DHCP), bez ruszania STA
void stopAp() {
    WiFiMode_t m = picoWiFi().getMode();
    if (m == WIFI_AP || m == WIFI_AP_STA) {
        WTRACE("zamykam AP (disconnectAP)");
        picoWiFi().disconnectAP();
        ensureStaDefault();
    }
}

void dispatch(WiFiEvent_t e, uint8_t reason) {
    if (e < ARDUINO_EVENT_MAX) { g_eventCount[e]++; }
    WiFiEventInfo_t info = {};
    info.wifi_sta_disconnected.reason = reason;
    // Kopia listy: handler może rejestrować/usuwać handlery albo wywołać WiFi.reconnect()
    xSemaphoreTake(g_mux, portMAX_DELAY);
    std::vector<EventHandler> list = g_handlers;
    xSemaphoreGive(g_mux);
    for (auto& h : list) {
        if (h.event != ARDUINO_EVENT_MAX && h.event != e) { continue; }
        if (h.cb) { h.cb(e); }
        if (h.fcb) { h.fcb(e, info); }
    }
}

// WORKAROUND(W4): patrz projekt.md.
// Kody powodu rozłączenia jak w ESP-IDF (wifi_err_reason_t); arduino-pico reasonCode() zwraca zawsze 255.
const uint8_t REASON_ASSOC_LEAVE = 8;      // rozłączenie zlecone przez aplikację
const uint8_t REASON_BEACON_TIMEOUT = 200; // utrata sieci

uint8_t disconnectReason() {
    return g_wantConnected ? REASON_BEACON_TIMEOUT : REASON_ASSOC_LEAVE;
}

// Zadanie zdarzeń: wykrywa przejścia stanu STA i wywołuje handlery (jak zadanie zdarzeń Wi-Fi na ESP32).
void eventTask(void*) {
    bool wasUp = false;
    uint32_t lastDisc = 0, lastPoll = millis(), maxPollGap = 0;
    for (;;) {
        // Co POLL_MS albo od razu po sygnale z WiFi.status() (aplikacja zobaczyła zmianę stanu)
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(POLL_MS));
        // WORKAROUND(W6): patrz projekt.md.
        // Odpytywanie tylko, gdy warstwa zgodności nie jest w trakcie begin/reconnect/disconnect
        // (begin w arduino-pico trwa do kilku sekund: inicjalizacja CYW43 i dołączanie do sieci).
        checkNtpResult();
        if (xSemaphoreTakeRecursive(g_wifiMux, 0) != pdTRUE) {
            lastPoll = millis(); // czas blokady przez begin/reconnect nie liczy się do odstępu odpytywania
            continue;
        }
        uint32_t gap = millis() - lastPoll; // diagnostyka: odstęp między odczytami stanu (opóźnienie zadania)
        lastPoll = millis();
        if (gap > maxPollGap) { maxPollGap = gap; }
        WiFiMode_t m = picoWiFi().getMode();
        bool sta = (m == WIFI_STA || m == WIFI_AP_STA);
        bool up = sta && picoWiFi().status() == WL_CONNECTED && picoWiFi().localIP() != IPAddress((uint32_t)0);
        xSemaphoreGiveRecursive(g_wifiMux);
        uint32_t now = millis();
        if (up && !wasUp) {
            wasUp = true;
            if (g_ntpPending) { startNtp(); }
            ensureStaDefault(); // trasa domyślna przez STA (np. gdy działa też AP)
            WTRACE("zdarzenie GOT_IP (najdłuższy odstęp odpytywania %lu ms)", (unsigned long)maxPollGap);
            maxPollGap = 0;
            dispatch(ARDUINO_EVENT_WIFI_STA_GOT_IP, 0);
        } else if (!up && wasUp) {
            wasUp = false;
            lastDisc = now;
            WTRACE("zdarzenie DISCONNECTED");
            dispatch(ARDUINO_EVENT_WIFI_STA_DISCONNECTED, disconnectReason());
        } else if (!up && g_wantConnected && now - lastDisc >= DISCONNECTED_REPEAT_MS &&
                   now - g_lastAttemptMs >= DISCONNECTED_REPEAT_MS) {
            // Brak połączenia mimo begin()/reconnect(): ESP32 zgłasza DISCONNECTED po każdej nieudanej próbie,
            // a yoRadio w handlerze woła WiFi.reconnect(). Bez handlerów – automatyczne ponowienie (setAutoReconnect).
            lastDisc = now;
            bool any;
            xSemaphoreTake(g_mux, portMAX_DELAY);
            any = !g_handlers.empty();
            xSemaphoreGive(g_mux);
            WTRACE("brak połączenia %lu ms od ostatniej próby (tryb %d, status %d) -> %s", (unsigned long)(now - g_lastAttemptMs), (int)m,
                   (int)picoWiFi().status(), any ? "DISCONNECTED" : "automatyczne ponowienie");
            if (any) {
                dispatch(ARDUINO_EVENT_WIFI_STA_DISCONNECTED, disconnectReason());
            } else if (WiFiCompat.getAutoReconnect()) {
                WiFiCompat.reconnect();
            }
        }
    }
}

void ensureTask() {
    lockInit();
    if (g_task) { return; }
    // Rdzeń 0 (ten sam co zadanie lwIP arduino-pico), priorytet 2 (poniżej loop() = 4); stos 2048 słów = 8 KB
    // (handlery yoRadio: printf, kolejki, reconnect). Pierwotne ustalenie mówiło o rdzeniu 1 – zmiana po zawieszeniu
    // w teście 06 (projekt.md, etap 06).
    xTaskCreateAffinitySet(eventTask, "wifiev", 2048, nullptr, 2, 1 << 0, &g_task);
    picoHangMonitorStart(); // diagnostyka zawieszeń (hang_monitor.cpp, tylko z -DPICO_HANG_MONITOR=1)
}

} // namespace

void wifiCompatTrace(const char* what) {
    WTRACE("%s", what);
    (void)what;
}

// Wołane z WiFiCompat::status(): przy zmianie stanu (np. pojawił się adres IP) budzi zadanie zdarzeń od razu,
// więc GOT_IP / DISCONNECTED nie czekają na kolejny cykl odpytywania.
void wifiCompatStatusSeen(int st) {
    static int last = -1;
    if (st != last) {
        last = st;
        if (g_task) { xTaskNotifyGive(g_task); }
    }
}

WiFiCompatLock::WiFiCompatLock() {
    lockInit();
    xSemaphoreTakeRecursive(g_wifiMux, portMAX_DELAY);
}

WiFiCompatLock::~WiFiCompatLock() {
    xSemaphoreGiveRecursive(g_wifiMux);
}

wl_status_t WiFiCompatClass::begin(const char* ssid, const char* passphrase, int32_t channel, const uint8_t* bssid, bool connect) {
    (void)channel;
    ensureTask();
    WiFiLock l;
    g_ssid = ssid ? ssid : "";
    g_pass = passphrase ? passphrase : "";
    if (!connect) { return status(); }
    g_wantConnected = true;
    WTRACE("begin: beginNoBlock(\"%s\", hasło %s) ...", g_ssid.c_str(), g_pass.length() ? "tak" : "nie");
    int r;
    if (g_pass.length()) {
        r = picoWiFi().beginNoBlock(g_ssid.c_str(), g_pass.c_str(), bssid);
    } else {
        r = picoWiFi().beginNoBlock(g_ssid.c_str());
    }
    g_lastAttemptMs = millis();
    WTRACE("begin: beginNoBlock zwrócił %d, status %d (status 6 = jeszcze bez adresu IP, DHCP trwa)", r, (int)picoWiFi().status());
    return status();
}

// WORKAROUND(W1): patrz projekt.md.
bool WiFiCompatClass::softAPdisconnect(bool wifioff) {
    WiFiLock l;
    (void)wifioff;
    stopAp();
    return true;
}

bool WiFiCompatClass::mode(WiFiMode_t m) {
    WiFiLock l;
    if (m == WIFI_AP || m == WIFI_OFF) { g_wantConnected = false; }
    // ESP32: tryb STA albo OFF wyłącza AP. arduino-pico mode() zmienia tylko pole _mode, a end()/disconnect()
    // zamykają tylko STA – AP zamykamy tu jawnie.
    if (m == WIFI_STA || m == WIFI_OFF) { stopAp(); } // WORKAROUND(W1)
    WTRACE("mode(%d)", (int)m);
    picoWiFi().mode(m);
    return true;
}

bool WiFiCompatClass::reconnect() {
    WiFiLock l;
    if (g_ssid.length() == 0) { return false; }
    // WORKAROUND(W2): patrz projekt.md.
    // Tryb AP wybrany przez aplikację: STA nie działa, nie ruszamy AP. W arduino-pico beginNoBlock w trybie AP
    // uruchamia AP o nazwie i haśle sieci STA (zgodność z ESP8266) – test 06: reconnect z handlera niszczył AP.
    if (picoWiFi().getMode() == WIFI_AP) {
        WTRACE("reconnect: pominięty (tryb AP)");
        return false;
    }
    // Rozłączenie albo zmiana trybu zlecone przez aplikację (disconnect(), mode(OFF/AP)): handler DISCONNECTED
    // (yoRadio woła w nim reconnect()) nie może wznowić połączenia równolegle z dalszymi krokami aplikacji.
    // Różnica wobec ESP32: tam reconnect() po jawnym disconnect() łączy ponownie; yoRadio tego nie używa.
    if (!g_wantConnected) {
        WTRACE("reconnect: pominięty (rozłączenie zlecone przez aplikację)");
        return false;
    }
    WTRACE("reconnect: disconnect ...");
    picoWiFi().disconnect(false);
    g_wantConnected = true;
    WTRACE("reconnect: beginNoBlock ...");
    int r;
    if (g_pass.length()) {
        r = picoWiFi().beginNoBlock(g_ssid.c_str(), g_pass.c_str());
    } else {
        r = picoWiFi().beginNoBlock(g_ssid.c_str());
    }
    g_lastAttemptMs = millis();
    WTRACE("reconnect: beginNoBlock zwrócił %d", r);
    return true;
}

bool WiFiCompatClass::disconnect(bool wifioff, bool eraseap) {
    WiFiLock l;
    g_wantConnected = false;
    if (eraseap) {
        g_ssid = "";
        g_pass = "";
    }
    WTRACE("disconnect(%d) ...", wifioff);
    picoWiFi().disconnect(wifioff);
    WTRACE("disconnect: gotowe");
    return true;
}

bool WiFiCompatClass::setSleep(bool enabled) {
    WiFiLock l;
    WTRACE("setSleep(%d)", enabled);
    if (enabled) {
        picoWiFi().defaultLowPowerMode();
    } else {
        picoWiFi().noLowPowerMode();
    }
    return true;
}

wifi_event_id_t WiFiCompatClass::onEvent(WiFiEventCb cb, WiFiEvent_t event) {
    ensureTask();
    xSemaphoreTake(g_mux, portMAX_DELAY);
    wifi_event_id_t id = g_nextId++;
    g_handlers.push_back({id, event, cb, nullptr});
    xSemaphoreGive(g_mux);
    return id;
}

wifi_event_id_t WiFiCompatClass::onEvent(WiFiEventFuncCb cb, WiFiEvent_t event) {
    ensureTask();
    xSemaphoreTake(g_mux, portMAX_DELAY);
    wifi_event_id_t id = g_nextId++;
    g_handlers.push_back({id, event, nullptr, cb});
    xSemaphoreGive(g_mux);
    return id;
}

void WiFiCompatClass::removeEvent(wifi_event_id_t id) {
    lockInit();
    xSemaphoreTake(g_mux, portMAX_DELAY);
    for (size_t i = 0; i < g_handlers.size(); i++) {
        if (g_handlers[i].id == id) {
            g_handlers.erase(g_handlers.begin() + i);
            break;
        }
    }
    xSemaphoreGive(g_mux);
}

// WORKAROUND(W3): patrz projekt.md.
int32_t WiFiCompatClass::channel() {
    WiFiCompatLock l;
    if (!picoWiFi().connected()) { return -1; }
    // iovar „chanspec”: bity 0–7 = numer kanału (Broadcom chanspec_t)
    uint8_t buf[16] = "chanspec";
    int r = -1;
    lwip_callback([&]() { r = cyw43_ioctl(&cyw43_state, CYW43_IOCTL_GET_VAR, sizeof(buf), buf, CYW43_ITF_STA); }); // w zadaniu lwIP
    if (r == 0) {
        uint16_t chanspec = (uint16_t)(buf[0] | (buf[1] << 8));
        int ch = chanspec & 0xff;
        if (ch >= 1 && ch <= 165) { return ch; }
    }
    return picoWiFi().channel();
}

uint32_t WiFiCompatClass::eventCount(WiFiEvent_t e) {
    return e < ARDUINO_EVENT_MAX ? g_eventCount[e] : 0;
}

// ----- czas -----

static void setNtpServers(const char* s1, const char* s2) {
    g_ntp1 = s1 ? s1 : "";
    g_ntp2 = s2 ? s2 : "";
    if (WiFiCompat.isConnected() && WiFiCompat.localIP() != IPAddress((uint32_t)0)) {
        startNtp();
    } else {
        g_ntpPending = true; // NTP.begin po zdarzeniu GOT_IP
        ensureTask();
        picoSerial.printf("[pico_compat] NTP: %s – start po połączeniu z Wi-Fi\n", g_ntp1.c_str());
    }
}

// Jak setTimeZone() w arduino-esp32 (esp32-hal-time.c), wołane z (-gmtOffset, daylightOffset)
static void setTimeZone(long offset, int daylight) {
    char cst[17] = {0};
    char cdt[17] = "DST";
    char tz[40] = {0};
    if (offset % 3600) {
        snprintf(cst, sizeof(cst), "UTC%ld:%02u:%02u", offset / 3600, (unsigned)abs((int)((offset % 3600) / 60)),
                 (unsigned)abs((int)(offset % 60)));
    } else {
        snprintf(cst, sizeof(cst), "UTC%ld", offset / 3600);
    }
    if (daylight != 3600) {
        long tz_dst = offset - daylight;
        if (tz_dst % 3600) {
            snprintf(cdt, sizeof(cdt), "DST%ld:%02u:%02u", tz_dst / 3600, (unsigned)abs((int)((tz_dst % 3600) / 60)),
                     (unsigned)abs((int)(tz_dst % 60)));
        } else {
            snprintf(cdt, sizeof(cdt), "DST%ld", tz_dst / 3600);
        }
    }
    snprintf(tz, sizeof(tz), "%s%s", cst, cdt);
    setenv("TZ", tz, 1);
    tzset();
}

void configTime(long gmtOffset_sec, int daylightOffset_sec, const char* server1, const char* server2, const char* server3) {
    (void)server3; // arduino-pico NTP przyjmuje do 2 serwerów
    setTimeZone(-gmtOffset_sec, daylightOffset_sec);
    setNtpServers(server1, server2);
}

void configTzTime(const char* tz, const char* server1, const char* server2, const char* server3) {
    (void)server3;
    setenv("TZ", tz, 1);
    tzset();
    setNtpServers(server1, server2);
}

bool getLocalTime(struct tm* info, uint32_t ms) {
    uint32_t start = millis();
    for (;;) {
        time_t now = time(nullptr);
        localtime_r(&now, info);
        if (info->tm_year > (2021 - 1900)) { return true; } // czas zsynchronizowany (jak ESP32: rok > 2016)
        if (millis() - start >= ms) { return false; }
        delay(10);
    }
}

#endif // PICO_CYW43_SUPPORTED
