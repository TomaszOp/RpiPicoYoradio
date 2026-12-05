// Etap 06: Wi-Fi + czas na Raspberry Pi Pico 2 W – warstwa zgodności wifi_compat (pico_compat) w interfejsie ESP32,
// tak jak używa jej yoRadio (core/network.cpp, config.cpp, timekeeper.cpp, telnet.cpp).
//
// Komendy (monitor portu, 115200):
//   s – podaj SSID i hasło ręcznie (zapis w Preferences, przestrzeń „t06wifi”; zastępuje src/secrets.h,
//       puste SSID usuwa zapis i przywraca dane z secrets.h)
//   c – połącz (jak MyNetwork::wifiBegin: disconnect, mode OFF/STA, begin, czekanie na WL_CONNECTED do 20 s)
//   i – informacje: stan, SSID, IP, maska, brama, DNS, RSSI, MAC, kanał, nazwa hosta
//   x – zerwij połączenie jak przy utracie sieci (sterownik CYW43, z pominięciem warstwy zgodności);
//       handler DISCONNECTED (jak w yoRadio) woła WiFi.reconnect()
//   n – skanowanie sieci
//   t – czas jak yoRadio: configTime(gmt 3600, dst 0, "pool.ntp.org", "time.google.com") + getLocalTime
//   z – czas ze strefą POSIX dla Polski (CET-1CEST,M3.5.0,M10.5.0/3) przez configTzTime
//   a – tryb AP (jak MyNetwork::raiseSoftAP: WIFI_AP + softAP); ponownie a = powrót do STA
//   h – HTTP GET do example.com z zadań na rdzeniu 0 i na rdzeniu 1 (lwIP z zadań FreeRTOS na obu rdzeniach)
//   m – pamięć (heap)
//   d – samo ::WiFi.disconnect() arduino-pico (bez warstwy zgodności) – reprodukcja zawieszenia
//   g – diagnostyka sieci: interfejsy lwIP, domyślny interfejs, DNS, ping bramy, rozwiązanie nazwy example.com
//   k – skasuj zapisaną sieć (Preferences „t06wifi”), potem dane z secrets.h
//   r – restart
// Po starcie przez 3 s: k = skasuj zapis, p = nie łącz automatycznie (np. gdy połączenie się zawiesza).
#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <lwip/dns.h>
#include <lwip/netif.h>

// Dane sieci: podstawowo src/secrets.h (w .gitignore, wzór: secrets.h.example) z WIFI_SSID / WIFI_PASS.
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#if !defined(WIFI_SSID) && defined(TEST_WIFI_SSID) // starsze nazwy z pierwszej wersji wzoru
#define WIFI_SSID TEST_WIFI_SSID
#define WIFI_PASS TEST_WIFI_PASS
#endif
#if defined(WIFI_SSID) && !defined(WIFI_PASS)
#define WIFI_PASS ""
#endif

static const char* NTP1 = "pool.ntp.org";
static const char* NTP2 = "time.google.com";
static const char* AP_SSID = "yoRadioAP-test";
static const char* AP_PASS = "12345987"; // jak domyślne hasło AP w yoRadio
static const char* HTTP_HOST = "example.com";

static String ssid, pass;

// Diagnostyka zawieszeń: faza pętli głównej i puls z rdzenia 1 (wypisywany, gdy loop() stoi dłużej niż 3 s).
// Jeśli puls się pojawia – rdzeń 1 i USB działają, a stoi tylko zadanie loop() na rdzeniu 0 (blokada).
// Jeśli po zawieszeniu nie ma żadnego pulsu – stoi cały układ (błąd sprzętowy / przerwania).
static volatile const char* phase = "start";
static volatile uint32_t phaseMs = 0, loopAliveMs = 0;
static void setPhase(const char* p) {
    phase = p;
    phaseMs = millis();
    Serial.printf("    [%lu ms] %s\n", (unsigned long)phaseMs, p);
}
static void heartbeatTask(void*) {
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        uint32_t now = millis();
        if (now - loopAliveMs > 3000) {
            Serial.printf("[puls rdzeń %u] %lu ms: loop() nie odpowiada od %lu ms, faza „%s” od %lu ms, heap %lu B\n", get_core_num(),
                          (unsigned long)now, (unsigned long)(now - loopAliveMs), (const char*)phase, (unsigned long)(now - phaseMs),
                          (unsigned long)rp2040.getFreeHeap());
        }
    }
}
static uint32_t heapBoot = 0, heapAfterWifi = 0;
static bool handlersSet = false;

// ---------------------------------------------------------------------------
// Pomocnicze
// ---------------------------------------------------------------------------
static String readLine(const char* prompt, bool secret) {
    Serial.print(prompt);
    String s;
    uint32_t t0 = millis();
    while (millis() - t0 < 120000) {
        if (!Serial.available()) {
            delay(10);
            continue;
        }
        char ch = Serial.read();
        if (ch == '\r' || ch == '\n') {
            if (s.length() == 0) { continue; } // koniec poprzedniej linii
            break;
        }
        if ((ch == 8 || ch == 127) && s.length()) {
            s.remove(s.length() - 1);
            Serial.print("\b \b");
            continue;
        }
        s += ch;
        Serial.print(secret ? '*' : ch);
    }
    Serial.println();
    return s;
}

static const char* statusName(int st) {
    switch (st) {
        case WL_IDLE_STATUS: return "WL_IDLE_STATUS";
        case WL_NO_SSID_AVAIL: return "WL_NO_SSID_AVAIL";
        case WL_SCAN_COMPLETED: return "WL_SCAN_COMPLETED";
        case WL_CONNECTED: return "WL_CONNECTED";
        case WL_CONNECT_FAILED: return "WL_CONNECT_FAILED";
        case WL_CONNECTION_LOST: return "WL_CONNECTION_LOST";
        case WL_DISCONNECTED: return "WL_DISCONNECTED";
        default: return "?";
    }
}

static const char* modeName(WiFiMode_t m) {
    switch (m) {
        case WIFI_OFF: return "WIFI_OFF";
        case WIFI_STA: return "WIFI_STA";
        case WIFI_AP: return "WIFI_AP";
        case WIFI_AP_STA: return "WIFI_AP_STA";
        default: return "?";
    }
}

static void printTime(const char* label) {
    struct tm tmv;
    if (!getLocalTime(&tmv, 100)) {
        Serial.printf("%s: czas niezsynchronizowany\n", label);
        return;
    }
    char buf[64];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S (UTC%z)", &tmv); // %Z dla strefy stałej ESP32 to „UTC”
    time_t now = time(nullptr);
    struct tm utc;
    gmtime_r(&now, &utc);
    char ubuf[32];
    strftime(ubuf, sizeof(ubuf), "%H:%M:%S", &utc);
    Serial.printf("%s: %s (UTC %s, isdst %d, TZ=%s)\n", label, buf, ubuf, tmv.tm_isdst, getenv("TZ") ? getenv("TZ") : "-");
}

// ---------------------------------------------------------------------------
// Handlery zdarzeń – jak MyNetwork::WiFiReconnected / WiFiLostConnection w yoRadio
// ---------------------------------------------------------------------------
static volatile bool beginReconnect = false;
static uint32_t lostAtMs = 0;

static void onGotIP(WiFiEvent_t event, WiFiEventInfo_t info) {
    (void)event;
    (void)info;
    beginReconnect = false;
    uint32_t dt = lostAtMs ? millis() - lostAtMs : 0;
    Serial.printf("[zdarzenie GOT_IP] IP %s, RSSI %ld dBm, rdzeń %u%s", WiFi.localIP().toString().c_str(), (long)WiFi.RSSI(),
                  get_core_num(), dt ? "" : "\n");
    if (dt) { Serial.printf(", ponowne połączenie po %lu ms\n", (unsigned long)dt); }
    lostAtMs = 0;
}

static void onLost(WiFiEvent_t event, WiFiEventInfo_t info) {
    (void)event;
    if (!beginReconnect) {
        Serial.printf("[zdarzenie DISCONNECTED] utrata połączenia (powód %u), łączę ponownie z %s...\n",
                      info.wifi_sta_disconnected.reason, ssid.c_str());
        lostAtMs = millis();
    } else {
        Serial.printf("[zdarzenie DISCONNECTED] nadal brak połączenia (powód %u), kolejna próba\n", info.wifi_sta_disconnected.reason);
    }
    beginReconnect = true;
    WiFi.reconnect();
}

// Jak MyNetwork::setWifiParams()
static void setWifiParams() {
    WiFi.setSleep(false);
    if (handlersSet) { return; }
    WiFi.onEvent(onGotIP, WiFiEvent_t::ARDUINO_EVENT_WIFI_STA_GOT_IP);
    WiFi.onEvent(onLost, WiFiEvent_t::ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
    handlersSet = true;
}

// ---------------------------------------------------------------------------
// Polecenia
// ---------------------------------------------------------------------------
// Dane z secrets.h (jeśli jest)
static void loadSecrets() {
#ifdef WIFI_SSID
    ssid = WIFI_SSID;
    pass = WIFI_PASS;
#else
    ssid = "";
    pass = "";
#endif
}

static void setCredentials() {
    String s = readLine("SSID (puste = usuń zapis, wróć do secrets.h): ", false);
    Preferences prefs;
    prefs.begin("t06wifi");
    if (s.length() == 0) {
        prefs.remove("ssid");
        prefs.remove("pass");
        prefs.end();
        loadSecrets();
        Serial.printf("Usunięto zapis. Sieć z secrets.h: %s\n", ssid.length() ? ssid.c_str() : "(brak pliku)");
        return;
    }
    String p = readLine("Hasło (puste = sieć otwarta): ", true);
    prefs.putString("ssid", s);
    prefs.putString("pass", p);
    prefs.end();
    ssid = s;
    pass = p;
    Serial.printf("Zapisano sieć „%s” (hasło %s). Połącz: c\n", ssid.c_str(), pass.length() ? "ustawione" : "brak");
}

// Jak MyNetwork::wifiBegin() (jedna sieć, WIFI_ATTEMPTS ~ 40 x 500 ms)
static bool connectSta() {
    if (ssid.length() == 0) {
        Serial.println("Brak danych sieci – najpierw komenda s.");
        return false;
    }
    Serial.printf("Łączenie z „%s”...\n", ssid.c_str());
    uint32_t h0 = rp2040.getFreeHeap();
    setPhase("WiFi.disconnect(true)");
    WiFi.disconnect(true);
    setPhase("WiFi.mode(WIFI_OFF)");
    WiFi.mode(WIFI_OFF);
    delay(1000);
    setPhase("WiFi.mode(WIFI_STA)");
    WiFi.mode(WIFI_STA);
    delay(500);
    setPhase("WiFi.status()");
    Serial.printf("  stan po mode(STA): %s\n", statusName(WiFi.status()));
    uint32_t t0 = millis();
    setPhase("WiFi.begin() – inicjalizacja CYW43 i dołączanie do sieci");
    WiFi.begin(ssid.c_str(), pass.c_str());
    setPhase("po WiFi.begin()");
    Serial.printf("  begin() wrócił po %lu ms, stan %s\n  ", (unsigned long)(millis() - t0), statusName(WiFi.status()));
    int n = 0;
    while (WiFi.status() != WL_CONNECTED) {
        Serial.print(".");
        delay(500);
        loopAliveMs = millis();
        if (++n > 40) {
            Serial.printf("\n[BLAD] brak połączenia po 20 s, stan %s\n", statusName(WiFi.status()));
            return false;
        }
    }
    setPhase("połączono");
    heapAfterWifi = rp2040.getFreeHeap();
    Serial.printf("\n[OK] połączono po %lu ms. Heap: przed Wi-Fi %lu B, przed tym połączeniem %lu B, teraz %lu B\n",
                  (unsigned long)(millis() - t0), (unsigned long)heapBoot, (unsigned long)h0, (unsigned long)heapAfterWifi);
    setWifiParams();
    return true;
}

static void printInfo() {
    uint8_t mac[6];
    WiFi.macAddress(mac);
    Serial.printf("Tryb %s, stan %s, isConnected %d\n", modeName(WiFi.getMode()), statusName(WiFi.status()), WiFi.isConnected());
    long chArduino;
    {
        WiFiCompatLock l;
        chArduino = picoWiFi().channel();
    }
    Serial.printf("SSID %s, RSSI %ld dBm, kanał %ld (arduino-pico channel(): %ld)\n", WiFi.SSID().c_str(), (long)WiFi.RSSI(),
                  (long)WiFi.channel(), chArduino);
    Serial.printf("IP %s, maska %s, brama %s, DNS %s\n", WiFi.localIP().toString().c_str(), WiFi.subnetMask().toString().c_str(),
                  WiFi.gatewayIP().toString().c_str(), WiFi.dnsIP().toString().c_str());
    Serial.printf("MAC %s (bajty %02X:%02X:%02X:%02X:%02X:%02X), host %s\n", WiFi.macAddress().c_str(), mac[0], mac[1], mac[2], mac[3],
                  mac[4], mac[5], WiFi.getHostname() ? WiFi.getHostname() : "-");
    if (WiFi.getMode() == WIFI_AP || WiFi.getMode() == WIFI_AP_STA) {
        Serial.printf("AP: IP %s, stacji %u\n", WiFi.softAPIP().toString().c_str(), WiFi.softAPgetStationNum());
    }
    Serial.printf("Zdarzenia: GOT_IP %lu, DISCONNECTED %lu\n", (unsigned long)WiFi.eventCount(ARDUINO_EVENT_WIFI_STA_GOT_IP),
                  (unsigned long)WiFi.eventCount(ARDUINO_EVENT_WIFI_STA_DISCONNECTED));
}

// Jak telnet.cpp (komenda wifi scan)
static void scan() {
    Serial.println("Skanowanie...");
    uint32_t t0 = millis();
    int n = WiFi.scanNetworks();
    Serial.printf("Znaleziono %d sieci w %lu ms\n", n, (unsigned long)(millis() - t0));
    for (int i = 0; i < n; i++) {
        Serial.printf("  %2d %s %-32s %4ld dBm  kanał %ld\n", i + 1, (WiFi.encryptionType(i) == WIFI_AUTH_OPEN) ? " " : "*", WiFi.SSID(i),
                      (long)WiFi.RSSI(i), (long)WiFi.channel(i));
    }
    WiFi.scanDelete();
}

static bool needConnection() {
    if (WiFi.isConnected()) { return true; }
    Serial.println("Brak połączenia – najpierw połącz (c). Po „p” przy starcie program nie łączy się sam.");
    return false;
}

static void timeEsp() {
    if (!needConnection()) { return; }
    // yoRadio: configTime(tzHour*3600 + tzMin*60, getTimezoneOffset() (= 0), sntp1, sntp2)
    configTime(3600, 0, NTP1, NTP2);
    Serial.printf("configTime(3600, 0, %s, %s) -> TZ=%s; czekam na NTP (do 15 s)...\n", NTP1, NTP2, getenv("TZ"));
    struct tm tmv;
    uint32_t t0 = millis();
    phase = "czekanie na NTP (t)";
    phaseMs = millis();
    bool ok = getLocalTime(&tmv, 15000);
    Serial.printf("%s getLocalTime po %lu ms\n", ok ? "[OK]  " : "[BLAD]", (unsigned long)(millis() - t0));
    printTime("Czas lokalny (strefa stała UTC+1, jak ESP32 z dst=0)");
}

static void timePoland() {
    if (!needConnection()) { return; }
    configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", NTP1, NTP2);
    struct tm tmv;
    phase = "czekanie na NTP (z)";
    phaseMs = millis();
    bool ok = getLocalTime(&tmv, 15000);
    Serial.printf("%s configTzTime(Polska)\n", ok ? "[OK]  " : "[BLAD]");
    printTime("Czas lokalny (Polska, z czasem letnim)");
}

static void toggleAp() {
    if (WiFi.getMode() == WIFI_AP) {
        Serial.println("Wyłączam AP, wracam do STA.");
        WiFi.softAPdisconnect(true);
        connectSta();
        return;
    }
    // Jak MyNetwork::raiseSoftAP()
    uint32_t h0 = rp2040.getFreeHeap();
    WiFi.mode(WIFI_AP);
    bool ok = WiFi.softAP(AP_SSID, AP_PASS);
    Serial.printf("%s AP „%s” hasło %s, IP %s (yoRadio: http://192.168.4.1/), heap %lu -> %lu B\n", ok ? "[OK]  " : "[BLAD]", AP_SSID,
                  AP_PASS, WiFi.softAPIP().toString().c_str(), (unsigned long)h0, (unsigned long)rp2040.getFreeHeap());
    Serial.println("Połącz telefon z tą siecią i sprawdź 'i' (liczba stacji). Powrót do STA: a");
}

// HTTP GET z zadania FreeRTOS przypiętego do danego rdzenia
struct HttpJob {
    int core;
    TaskHandle_t caller;
    bool ok;
    int status;
    size_t bytes;
    uint32_t ms;
    uint32_t runCore;
};

static void httpTask(void* arg) {
    HttpJob* j = (HttpJob*)arg;
    j->runCore = get_core_num();
    uint32_t t0 = millis();
    WiFiClient c;
    c.setTimeout(5000);
    if (c.connect(HTTP_HOST, 80)) {
        c.printf("GET / HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n", HTTP_HOST);
        String line = c.readStringUntil('\n');
        int sp = line.indexOf(' ');
        j->status = sp > 0 ? line.substring(sp + 1, sp + 4).toInt() : 0;
        j->bytes = line.length() + 1;
        uint8_t buf[256];
        uint32_t tl = millis();
        while ((c.connected() || c.available()) && millis() - tl < 5000) {
            int n = c.read(buf, sizeof(buf));
            if (n > 0) {
                j->bytes += n;
                tl = millis();
            } else {
                vTaskDelay(1);
            }
        }
        c.stop();
        j->ok = j->status == 200;
    }
    j->ms = millis() - t0;
    xTaskNotifyGive(j->caller);
    vTaskDelete(nullptr);
}

static void httpTest() {
    if (!WiFi.isConnected()) {
        Serial.println("Brak połączenia – najpierw połącz (c).");
        return;
    }
    for (int core = 0; core < 2; core++) {
        HttpJob j = {core, xTaskGetCurrentTaskHandle(), false, 0, 0, 0, 0};
        uint32_t h0 = rp2040.getFreeHeap();
        TaskHandle_t t;
        xTaskCreateAffinitySet(httpTask, "http", 2048, &j, 2, 1 << core, &t);
        if (!ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20000))) {
            Serial.printf("[BLAD] rdzeń %d: zadanie HTTP nie skończyło się w 20 s\n", core);
            continue;
        }
        Serial.printf("%s HTTP GET http://%s/ z zadania na rdzeniu %d (działało na %lu): status %d, %u B, %lu ms, heap %lu -> %lu B\n",
                      j.ok ? "[OK]  " : "[BLAD]", HTTP_HOST, core, (unsigned long)j.runCore, j.status, (unsigned)j.bytes, (unsigned long)j.ms,
                      (unsigned long)h0, (unsigned long)rp2040.getFreeHeap());
    }
}

static void dropLink() {
    if (!needConnection()) { return; }
    // Utrata sieci bez wiedzy warstwy zgodności (jak wyłączenie routera): prawdziwy obiekt arduino-pico
    Serial.println("Zrywam połączenie (sterownik CYW43). Oczekiwane: DISCONNECTED, reconnect, GOT_IP.");
    lostAtMs = millis();
    WiFiCompatLock l; // jak każde wywołanie sterownika: nie równolegle z reconnect/odpytywaniem
    picoWiFi().disconnect(false);
}

static void clearSaved() {
    Preferences prefs;
    prefs.begin("t06wifi");
    prefs.clear();
    prefs.end();
    loadSecrets();
    Serial.printf("Skasowano zapis sieci. Dane: %s%s\n", ssid.length() ? "src/secrets.h, SSID " : "brak", ssid.c_str());
}

// Minimalna reprodukcja: samo ::WiFi.disconnect() arduino-pico, bez warstwy zgodności i bez blokady
static void rawDisconnect() {
    Serial.printf("[%lu ms] ::WiFi.disconnect() (bez wifi_compat) ...\n", (unsigned long)millis());
    phase = "::WiFi.disconnect() (d)";
    phaseMs = millis();
    picoWiFi().disconnect();
    Serial.printf("[%lu ms] ::WiFi.disconnect() wrócił, stan %s\n", (unsigned long)millis(), statusName(picoWiFi().status()));
}

// Diagnostyka stosu sieciowego: interfejsy lwIP, domyślny interfejs, DNS, ping bramy, rozwiązywanie nazwy.
// Odczyt struktur lwIP w zadaniu lwIP (lwip_callback), bo arduino-pico 6.4 sprawdza, z którego zadania woła się lwIP.
static void netDiag() {
    String out;
    lwip_callback([&out]() {
        char line[128];
        for (struct netif* n = netif_list; n; n = n->next) {
            snprintf(line, sizeof(line), "  %c %c%c%u  IP %s", n == netif_default ? '*' : ' ', n->name[0], n->name[1], n->num,
                     ip4addr_ntoa(netif_ip4_addr(n)));
            out += line;
            snprintf(line, sizeof(line), "  maska %s", ip4addr_ntoa(netif_ip4_netmask(n)));
            out += line;
            snprintf(line, sizeof(line), "  brama %s  up %d link %d\n", ip4addr_ntoa(netif_ip4_gw(n)), netif_is_up(n) ? 1 : 0,
                     netif_is_link_up(n) ? 1 : 0);
            out += line;
        }
        if (!netif_default) { out += "  [BLAD] brak domyślnego interfejsu (netif_default = NULL)\n"; }
        for (int i = 0; i < 2; i++) {
            snprintf(line, sizeof(line), "DNS %d: %s\n", i, ipaddr_ntoa(dns_getserver(i)));
            out += line;
        }
    });
    Serial.println("Interfejsy lwIP (* = domyślny):");
    Serial.print(out);
    IPAddress gw = WiFi.gatewayIP();
    uint32_t t0 = millis();
    int ttl = picoWiFi().ping(gw);
    Serial.printf("ping bramy %s: %s (%lu ms)\n", gw.toString().c_str(), ttl >= 0 ? "OK" : "BLAD", (unsigned long)(millis() - t0));
    IPAddress ip;
    t0 = millis();
    int ok = WiFi.hostByName(HTTP_HOST, ip);
    Serial.printf("DNS %s: %s %s (%lu ms)\n", HTTP_HOST, ok == 1 ? "OK" : "BLAD", ok == 1 ? ip.toString().c_str() : "", (unsigned long)(millis() - t0));
}

static void printMem() {
    Serial.printf("Heap: wolne %lu B, używane %lu B, całość %lu B; przy starcie (przed Wi-Fi) %lu B, po połączeniu %lu B\n",
                  (unsigned long)rp2040.getFreeHeap(), (unsigned long)rp2040.getUsedHeap(), (unsigned long)rp2040.getTotalHeap(),
                  (unsigned long)heapBoot, (unsigned long)heapAfterWifi);
}

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 15000) { delay(10); }
    heapBoot = rp2040.getFreeHeap();
    loopAliveMs = millis();
    xTaskCreateAffinitySet(heartbeatTask, "puls", 1024, nullptr, 1, 1 << 1, nullptr); // rdzeń 1
    Serial.println("\n=== Etap 06: Wi-Fi + czas (wifi_compat) na Raspberry Pi Pico 2 W ===");
    Serial.printf("Kompilacja: program %s %s | pico_compat %s | arduino-pico %s\n", __DATE__, __TIME__, picoCompatBuildStamp(),
                  ARDUINO_PICO_VERSION_STR);
    Serial.printf("Heap przed Wi-Fi: %lu B (całość %lu B)\n", (unsigned long)heapBoot, (unsigned long)rp2040.getTotalHeap());

    loadSecrets();
    const char* src = ssid.length() ? "src/secrets.h" : "brak";
    Preferences prefs;
    prefs.begin("t06wifi", true);
    String ps = prefs.getString("ssid", "");
    if (ps.length()) { // ręczny zapis komendą s zastępuje secrets.h
        ssid = ps;
        pass = prefs.getString("pass", "");
        src = "zapis z komendy s (Preferences)";
    }
    prefs.end();
    Serial.printf("Dane sieci: %s%s%s\n", src, ssid.length() ? ", SSID " : "", ssid.c_str()); // hasła nigdy nie wypisujemy
    Serial.println("Komendy: s c i x n t z a h m k r (opis na początku main.cpp i w README)");
    Serial.println("Przez 3 s: k = skasuj zapisaną sieć, p = bez automatycznego łączenia (inne znaki są pomijane)");
    bool skip = false;
    uint32_t w0 = millis();
    while (millis() - w0 < 3000) {
        loopAliveMs = millis();
        while (Serial.available()) {
            int ch = Serial.read();
            if (ch == 'k' || ch == 'K') {
                Serial.println("Okno startowe: odebrano 'k'");
                clearSaved();
            } else if (ch == 'p' || ch == 'P') {
                Serial.println("Okno startowe: odebrano 'p' – bez automatycznego łączenia.");
                skip = true;
            } else if (ch >= ' ') {
                Serial.printf("Okno startowe: pominięto znak '%c' (0x%02X)\n", ch, ch);
            }
        }
        delay(10);
    }
    while (Serial.available()) { Serial.read(); } // znaki z okna startowego nie są komendami
    if (ssid.length() && !skip) {
        connectSta();
    } else if (!ssid.length()) {
        Serial.println("Brak danych sieci: utwórz src/secrets.h (wzór secrets.h.example) albo podaj sieć komendą s, potem c.");
    }
    Serial.println("Gotowe – czekam na komendy (c = połącz, i = informacje; linia [stan] co 10 s).");
}

void loop() {
    static uint32_t lastPrint = 0;
    loopAliveMs = millis();
    if (millis() - lastPrint > 10000) {
        lastPrint = millis();
        struct tm tmv;
        char tbuf[24] = "brak";
        if (getLocalTime(&tmv, 0)) { strftime(tbuf, sizeof(tbuf), "%H:%M:%S", &tmv); }
        Serial.printf("[stan] %s %s | IP %s | RSSI %ld | GOT_IP %lu DISC %lu | heap %lu B | czas %s\n", modeName(WiFi.getMode()),
                      statusName(WiFi.status()), WiFi.localIP().toString().c_str(), (long)WiFi.RSSI(),
                      (unsigned long)WiFi.eventCount(ARDUINO_EVENT_WIFI_STA_GOT_IP),
                      (unsigned long)WiFi.eventCount(ARDUINO_EVENT_WIFI_STA_DISCONNECTED), (unsigned long)rp2040.getFreeHeap(), tbuf);
    }
    if (Serial.available()) {
        int ch = Serial.read();
        static char cmdPhase[] = "komenda ?";
        if (ch > ' ') {
            cmdPhase[8] = (char)ch;
            phase = cmdPhase; // dla pulsu z rdzenia 1 (bez wypisywania)
            phaseMs = millis();
        }
        switch (ch) {
            case 's': setCredentials(); break;
            case 'c': connectSta(); break;
            case 'i': printInfo(); break;
            case 'x': dropLink(); break;
            case 'n': scan(); break;
            case 't': timeEsp(); break;
            case 'z': timePoland(); break;
            case 'a': toggleAp(); break;
            case 'h': httpTest(); break;
            case 'm': printMem(); break;
            case 'k': clearSaved(); break;
            case 'd': rawDisconnect(); break;
            case 'g': netDiag(); break;
            case 'r': Serial.println("ESP.restart() ..."); delay(100); ESP.restart(); break;
            default: break;
        }
    }
    delay(10);
}
