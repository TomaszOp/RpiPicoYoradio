// esp_compat.cpp – implementacja ESP.*, esp_*, heap_caps_* i ps_malloc na RP2350 (arduino-pico).
#include "esp_compat.h"
#include "serial_compat.h" // konsola bez blokowania

#include <malloc.h>

// Płytki z Wi-Fi (CYW43, np. Pico 2 W) mają PICO_CYW43_SUPPORTED. Tylko wtedy dołączamy WiFi;
// na płytkach bez Wi-Fi (np. Pico 2 z PSRAM) identyfikator pochodzi z unikalnego ID pamięci flash.
#if defined(PICO_CYW43_SUPPORTED)
#include <WiFi.h>
#else
#include "pico/unique_id.h"
#endif

#include "pico/rand.h"
#include "pico/time.h"

EspClass ESP;

// ---------------------------------------------------------------------------
// PSRAM
// ---------------------------------------------------------------------------
extern "C" bool psramFound(void) {
    return rp2040.getTotalPSRAMHeap() > 0;
}

extern "C" void* ps_malloc(size_t size) {
#ifdef RP2350_PSRAM_CS
    void* p = pmalloc(size);
    if (p) { return p; }
#endif
    return malloc(size);
}

extern "C" void* ps_calloc(size_t count, size_t size) {
#ifdef RP2350_PSRAM_CS
    void* p = pcalloc(count, size);
    if (p) { return p; }
#endif
    return calloc(count, size);
}

// arduino-pico nie ma realloc dla sterty PSRAM (tak samo robi arduino-audio-tools: ps_realloc -> realloc).
// Nowy blok (ptr == nullptr) trafia do PSRAM; zmiana rozmiaru istniejącego bloku idzie przez realloc
// i jest poprawna tylko dla bloków ze sterty SRAM. Rdzeń yoRadio ps_realloc nie używa.
extern "C" void* ps_realloc(void* ptr, size_t size) {
    if (!ptr) { return ps_malloc(size); }
    return realloc(ptr, size);
}

// ---------------------------------------------------------------------------
// heap_caps_*
// ---------------------------------------------------------------------------
extern "C" void* heap_caps_malloc(size_t size, uint32_t caps) {
    return (caps & MALLOC_CAP_SPIRAM) ? ps_malloc(size) : malloc(size);
}

extern "C" void* heap_caps_calloc(size_t count, size_t size, uint32_t caps) {
    return (caps & MALLOC_CAP_SPIRAM) ? ps_calloc(count, size) : calloc(count, size);
}

extern "C" void heap_caps_free(void* ptr) {
    free(ptr); // arduino-pico rozpoznaje wskaźniki z PSRAM w free()
}

extern "C" size_t heap_caps_get_free_size(uint32_t caps) {
    if (caps & MALLOC_CAP_SPIRAM) { return (size_t)rp2040.getFreePSRAMHeap(); }
    return (size_t)rp2040.getFreeHeap();
}

// newlib nie podaje największego wolnego bloku. Zwracamy wolną pamięć w obszarze sterty (fordblks),
// co jest górnym ograniczeniem. W yoRadio wartość służy tylko do diagnostyki (telnet, timekeeper).
extern "C" size_t heap_caps_get_largest_free_block(uint32_t caps) {
    if (caps & MALLOC_CAP_SPIRAM) { return (size_t)rp2040.getFreePSRAMHeap(); }
    struct mallinfo mi = mallinfo();
    size_t untouched = (size_t)rp2040.getTotalHeap() - (size_t)mi.arena; // jeszcze nieprzydzielona część sterty
    size_t inArena = (size_t)mi.fordblks;
    return untouched > inArena ? untouched : inArena;
}

extern "C" size_t heap_caps_get_total_size(uint32_t caps) {
    if (caps & MALLOC_CAP_SPIRAM) { return (size_t)rp2040.getTotalPSRAMHeap(); }
    return (size_t)rp2040.getTotalHeap();
}

extern "C" bool heap_caps_check_integrity_all(bool print_errors) {
    (void)print_errors;
    return true;
}

// ---------------------------------------------------------------------------
// esp_*
// ---------------------------------------------------------------------------
extern "C" uint32_t esp_random(void) {
    return get_rand_32();
}

extern "C" int64_t esp_timer_get_time(void) {
    return (int64_t)time_us_64();
}

extern "C" void esp_restart(void) {
    rp2040.reboot();
}

extern "C" size_t esp_get_free_heap_size(void) {
    return (size_t)rp2040.getFreeHeap();
}

// ---------------------------------------------------------------------------
// EspClass
// ---------------------------------------------------------------------------
// Restart przez watchdog (rp2040.reboot() = watchdog_reboot(0, 0, 10)), jak "esp_restart" na ESP32.
// Krótka pauza pozwala wysłać przez USB ostatnie znaki przed odłączeniem portu.
void EspClass::restart() {
    // Najpierw rozłączenie z Wi-Fi (deauth do routera). Test 11b: po restarcie ze strony bez rozłączenia router
    // jeszcze „pamiętał” stare połączenie, a ponowne łączenie trwało dłużej niż limit yoRadio -> tryb AP.
    if (::WiFi.status() == WL_CONNECTED) {
        ::WiFi.disconnect();
        delay(200);
    }
    picoSerial.flush();
    delay(20);
    rp2040.reboot();
}

uint32_t EspClass::getHeapSize() {
    return (uint32_t)rp2040.getTotalHeap();
}

uint32_t EspClass::getFreeHeap() {
    uint32_t f = (uint32_t)rp2040.getFreeHeap();
    if (f < _minFreeHeap) { _minFreeHeap = f; }
    return f;
}

uint32_t EspClass::getMinFreeHeap() {
    getFreeHeap();
    return _minFreeHeap;
}

uint32_t EspClass::getMaxAllocHeap() {
    return (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT);
}

uint32_t EspClass::getPsramSize() {
    return (uint32_t)rp2040.getTotalPSRAMHeap();
}

uint32_t EspClass::getFreePsram() {
    uint32_t f = (uint32_t)rp2040.getFreePSRAMHeap();
    if (f < _minFreePsram) { _minFreePsram = f; }
    return f;
}

uint32_t EspClass::getMinFreePsram() {
    getFreePsram();
    return _minFreePsram;
}

uint32_t EspClass::getMaxAllocPsram() {
    return getFreePsram();
}

const char* EspClass::getChipModel() {
#if defined(PICO_RP2350)
    return "RP2350";
#else
    return "RP2040";
#endif
}

uint8_t EspClass::getChipRevision() {
#if defined(PICO_RP2350)
    return rp2350_chip_version();
#else
    return rp2040_chip_version();
#endif
}

uint8_t EspClass::getChipCores() {
    return 2;
}

uint32_t EspClass::getCpuFreqMHz() {
    return (uint32_t)(rp2040.f_cpu() / 1000000);
}

const char* EspClass::getSdkVersion() {
    return "arduino-pico " ARDUINO_PICO_VERSION_STR;
}

uint32_t EspClass::getFlashChipSize() {
#ifdef PICO_FLASH_SIZE_BYTES
    return (uint32_t)PICO_FLASH_SIZE_BYTES;
#else
    return 0;
#endif
}

uint64_t EspClass::getEfuseMac() {
    uint8_t mac[6] = {0};
#if defined(PICO_CYW43_SUPPORTED)
    WiFi.macAddress(mac);
#else
    // Brak Wi-Fi: 48 bitów z 64-bitowego unikalnego ID flash (ostatnie 6 bajtów, najbardziej zmienne).
    pico_unique_board_id_t id;
    pico_get_unique_board_id(&id);
    for (int i = 0; i < 6; i++) { mac[i] = id.id[PICO_UNIQUE_BOARD_ID_SIZE_BYTES - 6 + i]; }
#endif
    uint64_t v = 0;
    for (int i = 0; i < 6; i++) { v |= (uint64_t)mac[i] << (8 * i); }
    return v;
}

// Czas kompilacji warstwy zgodności (linia „Kompilacja:” w programach testowych)
const char* picoCompatBuildStamp() {
    return __DATE__ " " __TIME__;
}

#include "Update.h"
UpdateClassStub UpdateStub; // zaślepka OTA (Update.h; w kodzie yoRadio nazwa Update)

// Zaślepka głębokiego uśpienia ESP32: na Pico brak wybudzania pinem – komunikat i zatrzymanie (reset przyciskiem/USB).
void esp_deep_sleep_start() {
    picoSerial.println("[pico_compat] esp_deep_sleep_start: uśpienie niedostępne na Pico – program zatrzymany (reset, aby wznowić)");
    picoSerial.flush();
    for (;;) { delay(1000); }
}
