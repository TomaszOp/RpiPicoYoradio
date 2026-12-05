// Etap 02: test warstwy esp_compat (pico_compat) na Raspberry Pi Pico 2 W.
//
// Kod używa funkcji systemowych ESP32 tak jak rdzeń yoRadio (ESP.*, esp_random, ps_malloc, heap_caps_*, log_*)
// i sprawdza wyniki na RP2350. Komenda 'r' w monitorze portu szeregowego wywołuje ESP.restart().
#include <Arduino.h>

// Nagłówki ESP-IDF dołączane przez rdzeń yoRadio: muszą się kompilować (atrapy z pico_compat).
#include "driver/rtc_io.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_task_wdt.h"

// Ten sam warunek co w yoRadio main.cpp (USE_OTA): przy wersji >= 3.0.0 dołączany jest NetworkUdp.h.
// Tylko na płytce z Wi-Fi (na płytce bez Wi-Fi sieć nie istnieje).
#if defined(PICO_CYW43_SUPPORTED)
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
#include <NetworkUdp.h>
#else
#include <WiFiUdp.h>
#endif
#endif

// Rozmiar bufora strumienia audio w yoRadio (audioI2S: UINT16_MAX * 10)
static const size_t STREAM_BUF = 65535u * 10u;

static bool allOk = true;

#if defined(ARDUINO_ADAFRUIT_FEATHER_RP2350_HSTX)
#define TEST_BOARD_NAME "Adafruit Feather RP2350 HSTX (bez Wi-Fi)"
#elif defined(ARDUINO_RASPBERRY_PI_PICO_2W)
#define TEST_BOARD_NAME "Raspberry Pi Pico 2 W"
#else
#define TEST_BOARD_NAME "inna plytka RP2350"
#endif

// Licznik restartów programowych w rejestrach scratch watchdoga (przetrwają restart programowy,
// zerują się po odłączeniu zasilania). scratch[0..3] są wolne dla aplikacji (4..7 używa bootrom).
#include "hardware/watchdog.h"
// scratch[0] = licznik, scratch[1] = znacznik ważności licznika, scratch[2] = "restart zlecony przez ESP.restart()".
static const uint32_t RESTART_MAGIC = 0x52535452;   // "RSTR"
static const uint32_t RESTART_PENDING = 0x50454E44; // "PEND"

static void markRestartRequested() {
    uint32_t n = (watchdog_hw->scratch[1] == RESTART_MAGIC) ? watchdog_hw->scratch[0] : 0;
    watchdog_hw->scratch[0] = n + 1;
    watchdog_hw->scratch[1] = RESTART_MAGIC;
    watchdog_hw->scratch[2] = RESTART_PENDING;
}

// Miganie diodą jako puls: widać, że program działa także wtedy, gdy monitor portu nie jest połączony.
static void ledTask(void*) {
#ifdef LED_BUILTIN
    pinMode(LED_BUILTIN, OUTPUT);
    for (;;) {
        digitalWrite(LED_BUILTIN, HIGH);
        vTaskDelay(pdMS_TO_TICKS(100));
        digitalWrite(LED_BUILTIN, LOW);
        vTaskDelay(pdMS_TO_TICKS(900));
    }
#else
    vTaskDelete(NULL);
#endif
}

static void check(const char* name, bool ok, const char* detail = "") {
    if (!ok) { allOk = false; }
    Serial.printf("[%s] %s %s\n", ok ? "OK  " : "BLAD", name, detail);
}

// Fragment z yoRadio core/config.h: getChipId()
static uint32_t yoradioGetChipId() {
    uint32_t chipId = 0;
    for (int i = 0; i < 17; i = i + 8) { chipId |= ((ESP.getEfuseMac() >> (40 - i)) & 0xff) << i; }
    return chipId;
}

static const char* resetReasonStr(RP2040::resetReason_t r) {
    switch (r) {
        case RP2040::PWRON_RESET: return "zasilanie";
        case RP2040::RUN_PIN_RESET: return "pin RUN";
        case RP2040::SOFT_RESET: return "programowy (ESP.restart)";
        case RP2040::WDT_RESET: return "watchdog";
        case RP2040::DEBUG_RESET: return "debug";
        case RP2040::GLITCH_RESET: return "glitch";
        case RP2040::BROWNOUT_RESET: return "brownout";
        default: return "nieznany";
    }
}

static void testChipInfo() {
    Serial.println("\n--- 1. Informacje jak w logu startowym yoRadio ---");
    uint32_t chipId = yoradioGetChipId();
    Serial.printf("chip:\t\tmodel: %s | rev: %d | id: %lu | cores: %d | psram: %lu\n", ESP.getChipModel(), ESP.getChipRevision(),
                  (unsigned long)chipId, ESP.getChipCores(), (unsigned long)ESP.getPsramSize());
    Serial.printf("esp32core:\t%d.%d.%d (emulowane), SDK: %s\n", ESP_ARDUINO_VERSION_MAJOR, ESP_ARDUINO_VERSION_MINOR,
                  ESP_ARDUINO_VERSION_PATCH, ESP.getSdkVersion());
    Serial.printf("CPU: %lu MHz, flash: %lu B\n", (unsigned long)ESP.getCpuFreqMHz(), (unsigned long)ESP.getFlashChipSize());
    Serial.printf("Total heap : %10lu byte\n", (unsigned long)ESP.getHeapSize());
    Serial.printf("Free heap  : %10lu byte (min %lu, max blok ok. %lu)\n", (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMinFreeHeap(),
                  (unsigned long)ESP.getMaxAllocHeap());
    Serial.println(psramFound() ? "PSRAM found!" : "PSRAM not found!");
    Serial.printf("Total PSRAM: %10lu byte\n", (unsigned long)ESP.getPsramSize());
    Serial.printf("Free PSRAM : %10lu byte\n", (unsigned long)ESP.getFreePsram());

    uint64_t mac = ESP.getEfuseMac();
    char macStr[24];
    snprintf(macStr, sizeof(macStr), "%02X:%02X:%02X:%02X:%02X:%02X", (unsigned)(mac & 0xff), (unsigned)((mac >> 8) & 0xff),
             (unsigned)((mac >> 16) & 0xff), (unsigned)((mac >> 24) & 0xff), (unsigned)((mac >> 32) & 0xff), (unsigned)((mac >> 40) & 0xff));
    char mdns[32];
    snprintf(mdns, sizeof(mdns), "yoradio-%x", (unsigned int)chipId);
    Serial.printf("MAC/ID (z getEfuseMac, %s): %s, nazwa mDNS jak w yoRadio: %s\n",
#if defined(PICO_CYW43_SUPPORTED)
                  "MAC Wi-Fi",
#else
                  "unikalne ID flash, brak Wi-Fi",
#endif
                  macStr, mdns);

    check("ESP.getChipModel() == RP2350", strcmp(ESP.getChipModel(), "RP2350") == 0);
    check("ESP.getChipCores() == 2", ESP.getChipCores() == 2);
    check("ESP.getHeapSize() > 0 i getFreeHeap() <= getHeapSize()", ESP.getHeapSize() > 0 && ESP.getFreeHeap() <= ESP.getHeapSize());
#if defined(PICO_CYW43_SUPPORTED)
    check("getEfuseMac() != 0 (MAC Wi-Fi odczytany)", mac != 0);
#else
    check("getEfuseMac() != 0 (bez Wi-Fi: ID z unikalnego ID flash)", mac != 0);
#endif
    check("chip ID stały przy dwóch odczytach", yoradioGetChipId() == chipId);
}

static void testPsram() {
    Serial.println("\n--- 2. Alokacja bufora strumienia przez ps_malloc ---");
    size_t size = psramFound() ? STREAM_BUF : 64 * 1024; // bez PSRAM sprawdzamy tylko fallback do SRAM
    uint32_t freePsBefore = ESP.getFreePsram();
    uint32_t t0 = micros();
    uint8_t* buf = (uint8_t*)ps_malloc(size);
    if (!buf) {
        check("ps_malloc", false, psramFound() ? "(brak pamięci w PSRAM)" : "(fallback do SRAM nie zadziałał)");
        return;
    }
    for (size_t i = 0; i < size; i++) { buf[i] = (uint8_t)(i * 7u + (i >> 11)); }
    uint32_t errors = 0;
    for (size_t i = 0; i < size; i++) {
        if (buf[i] != (uint8_t)(i * 7u + (i >> 11))) { errors++; }
    }
    uint32_t us = micros() - t0;
    char d[96];
    snprintf(d, sizeof(d), "(%lu KB, %s, zapis+odczyt %lu ms, bledy %lu)", (unsigned long)(size / 1024), psramFound() ? "PSRAM" : "SRAM - brak PSRAM",
             (unsigned long)(us / 1000), (unsigned long)errors);
    check("ps_malloc + wzór zapis/odczyt", errors == 0, d);
    if (psramFound()) {
        check("bufor zajął PSRAM (spadek wolnej PSRAM)", ESP.getFreePsram() + size / 2 < freePsBefore + 1);
    }
    free(buf);

    void* small = heap_caps_malloc(4096, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    check("heap_caps_malloc(4096, INTERNAL)", small != nullptr);
    heap_caps_free(small);
    size_t freeDef = heap_caps_get_free_size(MALLOC_CAP_DEFAULT);
    size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT);
    snprintf(d, sizeof(d), "(free %lu, largest ok. %lu)", (unsigned long)freeDef, (unsigned long)largest);
    check("heap_caps_get_free_size / largest_free_block > 0", freeDef > 0 && largest > 0, d);
}

static void testRandomAndTimer() {
    Serial.println("\n--- 3. esp_random() i esp_timer_get_time() ---");
    uint32_t a = esp_random(), b = esp_random(), c = esp_random();
    Serial.printf("esp_random: %08lx %08lx %08lx\n", (unsigned long)a, (unsigned long)b, (unsigned long)c);
    check("esp_random zwraca różne wartości", !(a == b && b == c));

    int64_t t1 = esp_timer_get_time();
    delay(100);
    int64_t t2 = esp_timer_get_time();
    char d[48];
    snprintf(d, sizeof(d), "(delay(100) = %ld us)", (long)(t2 - t1));
    check("esp_timer_get_time mierzy czas w us", (t2 - t1) >= 99000 && (t2 - t1) <= 102000, d);

    randomSeed(esp_random() ^ millis()); // jak Config::_randomStation()
    Serial.printf("random(1, 100) po randomSeed(esp_random()): %ld\n", random(1, 100));
}

static void testStubsAndLogs() {
    Serial.println("\n--- 4. Atrapy nagłówków ESP-IDF i logi ---");
    check("esp_task_wdt_add/reset == ESP_OK", esp_task_wdt_add(nullptr) == ESP_OK && esp_task_wdt_reset() == ESP_OK);
    check("rtc_gpio_is_valid_gpio() == false (brak pinów RTC)", !rtc_gpio_is_valid_gpio(2));
    check("heap_caps_check_integrity_all()", heap_caps_check_integrity_all(true));
#if defined(PICO_CYW43_SUPPORTED)
    NetworkUDP udp; // typ z NetworkUdp.h -> WiFiUDP
    (void)udp;
    check("NetworkUDP (NetworkUdp.h -> WiFiUdp.h) kompiluje się", true);
#else
    Serial.println("[----] NetworkUDP: pominięte (płytka bez Wi-Fi)");
#endif

    Serial.printf("CORE_DEBUG_LEVEL = %d (pokazane powinny być poziomy <= %d)\n", CORE_DEBUG_LEVEL, CORE_DEBUG_LEVEL);
    log_e("log_e: blad, wartosc=%d", 1);
    log_w("log_w: ostrzezenie");
    log_i("log_i: informacja, %s", "tekst");
    log_d("log_d: debug (niewidoczne przy poziomie 3)");
    log_v("log_v: verbose (niewidoczne przy poziomie 3)");
}

void setup() {
    xTaskCreatePinnedToCore(ledTask, "led", 1024 * 2, NULL, 1, NULL, 0); // miganie od samego startu
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 15000) { delay(10); }

    Serial.println("\n=== Etap 02: esp_compat (yoRadio -> RP2350) ===");
    Serial.printf("Plytka (wg kompilacji): %s\n", TEST_BOARD_NAME);
    Serial.printf("Przyczyna ostatniego resetu: %s\n", resetReasonStr(rp2040.getResetReason()));
    if (watchdog_hw->scratch[2] == RESTART_PENDING && watchdog_hw->scratch[1] == RESTART_MAGIC) {
        Serial.printf("[OK  ] Start po ESP.restart() - restart programowy nr %lu (licznik w scratch watchdoga)\n",
                      (unsigned long)watchdog_hw->scratch[0]);
        watchdog_hw->scratch[2] = 0; // kasujemy tylko znacznik zlecenia, licznik rośnie przy kolejnych restartach
    }

    testChipInfo();
    testPsram();
    testRandomAndTimer();
    testStubsAndLogs();

    Serial.printf("\nWYNIK ETAPU 02: %s\n", allOk ? "ZALICZONY" : "NIEZALICZONY");
    Serial.println("Wpisz 'r' i Enter, aby sprawdzić ESP.restart().");
    Serial.println("Po restarcie port USB znika na chwilę: zamknij monitor (Ctrl+C) i uruchom 'pio device monitor' ponownie");
    Serial.println("w ciągu 15 s (program czeka na monitor). Dioda miga co 1 s, gdy program działa.");
}

void loop() {
    if (Serial.available()) {
        int ch = Serial.read();
        if (ch == 'r' || ch == 'R') {
            Serial.println("ESP.restart() ... (zamknij i otwórz monitor ponownie)");
            markRestartRequested();
            delay(100);
            ESP.restart();
        }
    }
    static uint32_t lastAlive = 0;
    if (millis() - lastAlive > 10000) {
        lastAlive = millis();
        Serial.printf("[%lu s] program dziala\n", (unsigned long)(millis() / 1000));
    }
    delay(10);
}
