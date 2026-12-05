// Etap 01: test warstwy freertos_compat (pico_compat) na Raspberry Pi Pico 2 W.
//
// Kod używa API FreeRTOS w wersji ESP-IDF (tak jak rdzeń yoRadio) i sprawdza, czy na arduino-pico
// zachowuje się zgodnie z ustaleniami: mapowanie rdzeni, stos, kolejki, mutexy, timer, sekcje krytyczne.
// Wynik: raport w monitorze portu szeregowego (115200).
#include <Arduino.h>

// Pin do testu przerwania. Pin jest wyjściem i jednocześnie źródłem przerwania (bez kabla).
#ifndef TEST_ISR_PIN
#define TEST_ISR_PIN 15
#endif
#ifndef TEST_ISR_ATTACH_CORE1
#define TEST_ISR_ATTACH_CORE1 0
#endif

#if defined(ARDUINO_ADAFRUIT_FEATHER_RP2350_HSTX)
#define TEST_BOARD_NAME "Adafruit Feather RP2350 HSTX (bez Wi-Fi)"
#elif defined(ARDUINO_RASPBERRY_PI_PICO_2W)
#define TEST_BOARD_NAME "Raspberry Pi Pico 2 W"
#else
#define TEST_BOARD_NAME "inna plytka RP2350"
#endif

static SemaphoreHandle_t printMux;

#define PRINTF(...)                                  \
    do {                                             \
        xSemaphoreTake(printMux, portMAX_DELAY);     \
        Serial.printf(__VA_ARGS__);                  \
        xSemaphoreGive(printMux);                    \
    } while (0)

// ---------------------------------------------------------------------------
// Test 1: zadania przypięte do rdzeni ESP (mapowanie YO_CORE_MAP, stos w bajtach)
// ---------------------------------------------------------------------------
struct CoreTaskInfo {
    const char* name;
    BaseType_t espCore;
    volatile uint32_t runs;
    volatile uint32_t wrongCore;
    volatile uint32_t lastCore;
    volatile uint32_t highWaterBytes;
};

static CoreTaskInfo dspInfo = {"DspTask", 0, 0, 0, 0, 0};    // jak display.cpp: ESP core 0, prio 2
static CoreTaskInfo hiInfo = {"EspCore1", 1, 0, 0, 0, 0};    // ESP core 1, prio 5 (powyżej loop())

static void coreTask(void* arg) {
    CoreTaskInfo* info = (CoreTaskInfo*)arg;
    const uint32_t expected = YO_CORE_MAP(info->espCore);
    for (;;) {
        uint32_t core = get_core_num();
        info->lastCore = core;
        if (core != expected) { info->wrongCore++; }
        info->runs++;
        info->highWaterBytes = uxTaskGetStackHighWaterMark(nullptr) * sizeof(StackType_t);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

// ---------------------------------------------------------------------------
// Test 2: kolejka (jak playerQueue / displayQueue w yoRadio)
// ---------------------------------------------------------------------------
struct Msg {
    uint32_t seq;
    uint32_t payload;
};

static QueueHandle_t testQueue;
static const uint32_t QUEUE_MSGS = 2000;
static volatile uint32_t qReceived = 0, qErrors = 0, qPeekOk = 0;
static volatile bool qDone = false;

static void producerTask(void*) {
    for (uint32_t i = 1; i <= QUEUE_MSGS; i++) {
        Msg m = {i, i * 3u};
        if (xQueueSend(testQueue, &m, pdMS_TO_TICKS(500)) != pdTRUE) { qErrors++; }
        if ((i % 50) == 0) { vTaskDelay(1); }
    }
    vTaskDelete(NULL);
}

static void consumerTask(void*) {
    uint32_t expected = 1;
    while (expected <= QUEUE_MSGS) {
        Msg peeked, m;
        if (xQueuePeek(testQueue, &peeked, pdMS_TO_TICKS(1000)) == pdTRUE) {
            if (uxQueueMessagesWaiting(testQueue) > 0 && xQueueReceive(testQueue, &m, 0) == pdTRUE) {
                if (m.seq == peeked.seq) { qPeekOk++; }
                if (m.seq != expected || m.payload != m.seq * 3u) { qErrors++; }
                expected = m.seq + 1;
                qReceived++;
            }
        } else {
            qErrors++;
            break;
        }
    }
    qDone = true;
    vTaskDelete(NULL);
}

// ---------------------------------------------------------------------------
// Test 3: wspólny licznik pod mutexem, zadania na dwóch różnych rdzeniach
// ---------------------------------------------------------------------------
static SemaphoreHandle_t counterMux;
static volatile uint32_t sharedCounter = 0;
static volatile uint8_t mutexTasksDone = 0;
static const uint32_t MUTEX_ITER = 20000;

static void mutexTask(void*) {
    for (uint32_t i = 0; i < MUTEX_ITER; i++) {
        xSemaphoreTake(counterMux, portMAX_DELAY);
        uint32_t v = sharedCounter;
        if ((i & 0x3F) == 0) { taskYIELD(); } // zwiększa szansę wyścigu, gdyby mutex nie działał
        sharedCounter = v + 1;
        xSemaphoreGive(counterMux);
    }
    xSemaphoreTake(counterMux, portMAX_DELAY);
    mutexTasksDone++;
    xSemaphoreGive(counterMux);
    vTaskDelete(NULL);
}

// ---------------------------------------------------------------------------
// Test 4: timer programowy (jak mqttReconnectTimer: jednorazowy, 2000 ms)
// ---------------------------------------------------------------------------
static TimerHandle_t testTimer;
static volatile uint32_t timerStartMs = 0, timerFiredMs = 0;

static void timerCallback(TimerHandle_t) {
    timerFiredMs = millis();
}

// ---------------------------------------------------------------------------
// Test 5: przerwanie GPIO (jak yoEncoder)
//
// Jak w yoRadio: attachInterrupt() wołane z setup(), czyli na rdzeniu loop() (Pico 0); przerwanie obsługuje Pico 0.
// Zbocza generuje zadanie (pin jest wyjściem z włączonym buforem wejściowym, bez kabla).
//  faza A: ISR bez sekcji krytycznej (sprawdza samą obsługę przerwań),
//  faza B: ISR z portENTER_CRITICAL_ISR(&mux) (warstwa zgodności).
// Opcjonalnie (-DTEST_ISR_ATTACH_CORE1=1) faza C: attachInterrupt z zadania na Pico 1 (przypadek z pierwszego
// testu sprzętowego, po którym rdzeń 1 przestawał działać). Domyślnie wyłączona.
// ---------------------------------------------------------------------------
static portMUX_TYPE isrMux = portMUX_INITIALIZER_UNLOCKED;
static volatile uint8_t isrMode = 0; // 0 = bez sekcji krytycznej, 1 = z portENTER_CRITICAL_ISR
static volatile uint32_t isrCountA = 0, isrCountB = 0, isrCountC = 0;
static const uint32_t ISR_EDGES = 500;
static volatile uint32_t edgesSent = 0;
static volatile uint32_t isrSeenA = 0, isrSeenB = 0, isrSeenC = 0;
static volatile bool isrDone = false;
static volatile bool isrStarted = false;
static volatile char isrPhase = '-';

static void IRAM_ATTR testIsr() {
    if (isrMode == 0) {
        isrCountA++;
    } else {
        portENTER_CRITICAL_ISR(&isrMux);
        isrCountB++;
        portEXIT_CRITICAL_ISR(&isrMux);
    }
}

#if TEST_ISR_ATTACH_CORE1
static void IRAM_ATTR testIsrC() {
    portENTER_CRITICAL_ISR(&isrMux);
    isrCountC++;
    portEXIT_CRITICAL_ISR(&isrMux);
}
#endif

static void sendEdges(uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        digitalWrite(TEST_ISR_PIN, HIGH);
        delayMicroseconds(20);
        digitalWrite(TEST_ISR_PIN, LOW);
        delayMicroseconds(20);
        edgesSent++;
        if ((i & 63) == 63) { vTaskDelay(1); } // nie blokujemy rdzenia na długo
    }
    vTaskDelay(pdMS_TO_TICKS(10));
}

static bool otherTestsDone();

// Generator zboczy: ESP core 1 -> Pico 0, prio 5 (powyżej loop()).
static void isrDriverTask(void*) {
    // Test przerwania uruchamiamy na końcu, żeby ewentualny problem nie zafałszował pozostałych wyników.
    uint32_t t0 = millis();
    while (!otherTestsDone() && millis() - t0 < 15000) { vTaskDelay(pdMS_TO_TICKS(50)); }
    isrStarted = true;

    isrPhase = 'A';
    isrMode = 0;
    sendEdges(ISR_EDGES);
    isrSeenA = isrCountA;

    isrPhase = 'B';
    isrMode = 1;
    sendEdges(ISR_EDGES);
    portENTER_CRITICAL(&isrMux); // wersja zadaniowa z argumentem, jak w kodzie ESP
    isrSeenB = isrCountB;
    portEXIT_CRITICAL(&isrMux);
    detachInterrupt(digitalPinToInterrupt(TEST_ISR_PIN));

#if TEST_ISR_ATTACH_CORE1
    isrPhase = 'C';
    isrDone = true; // wynik A/B już znany; C tylko informacyjnie
    // attachInterrupt wykonujemy na Pico 1 (osobne zadanie), zbocza generuje to zadanie
    xTaskCreatePinnedToCore(
        [](void*) {
            attachInterrupt(digitalPinToInterrupt(TEST_ISR_PIN), testIsrC, RISING);
            vTaskDelete(NULL);
        },
        "attachC1", 1024 * 4, NULL, 4, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(50));
    sendEdges(ISR_EDGES);
    isrSeenC = isrCountC;
#endif
    isrPhase = 'K';
    isrDone = true;
    vTaskDelete(NULL);
}

// Puls rdzenia 1: zadanie o wysokim priorytecie przypięte do Pico 1. Jeśli licznik stoi, rdzeń 1 nie działa
// w ogóle (np. panika/HardFault), a nie tylko blokują się zadania o niższym priorytecie.
static volatile uint32_t core1Heartbeat = 0;
static void core1HeartbeatTask(void*) {
    for (;;) {
        core1Heartbeat++;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

// ---------------------------------------------------------------------------
// Test 6: zagłodzenie przez loop() (loop() kręci się bez delay, jak w yoRadio)
// ---------------------------------------------------------------------------
static volatile uint32_t lowPrioPico1Runs = 0; // ESP core 0 -> Pico 1, prio 2: powinno działać
static volatile uint32_t lowPrioPico0Runs = 0; // jawnie Pico 0, prio 2: oczekiwane zagłodzenie

static void lowPrioCountTask(void* arg) {
    volatile uint32_t* cnt = (volatile uint32_t*)arg;
    for (;;) {
        (*cnt)++;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

// ---------------------------------------------------------------------------
static bool otherTestsDone() {
    return qDone && mutexTasksDone == 2 && timerFiredMs != 0;
}

static uint32_t startMs;
static bool summaryPrinted = false;
static uint32_t lastStatusMs = 0;

static const char* passFail(bool ok) {
    return ok ? "OK  " : "BLAD";
}

static void printSummary() {
    bool t1 = dspInfo.runs > 0 && hiInfo.runs > 0 && dspInfo.wrongCore == 0 && hiInfo.wrongCore == 0;
    bool t2 = qDone && qReceived == QUEUE_MSGS && qErrors == 0 && qPeekOk == QUEUE_MSGS;
    bool t3 = mutexTasksDone == 2 && sharedCounter == 2 * MUTEX_ITER;
    uint32_t dt = timerFiredMs ? timerFiredMs - timerStartMs : 0;
    bool t4 = timerFiredMs != 0 && dt >= 1990 && dt <= 2050;
    bool t5 = isrDone && isrSeenA == ISR_EDGES && isrSeenB == ISR_EDGES;
    bool t6 = lowPrioPico1Runs > 0;

    PRINTF("\n========== PODSUMOWANIE ETAPU 01 (po %lu s) ==========\n", (unsigned long)((millis() - startMs) / 1000));
    PRINTF("[%s] 1. Mapowanie rdzeni: %s ESP%ld->Pico%lu (biegi %lu, zly rdzen %lu, zapas stosu %lu B z 4096)\n", passFail(t1), dspInfo.name,
           (long)dspInfo.espCore, (unsigned long)dspInfo.lastCore, (unsigned long)dspInfo.runs, (unsigned long)dspInfo.wrongCore,
           (unsigned long)dspInfo.highWaterBytes);
    PRINTF("       %s ESP%ld->Pico%lu (biegi %lu, zly rdzen %lu, zapas stosu %lu B z 4096)\n", hiInfo.name, (long)hiInfo.espCore,
           (unsigned long)hiInfo.lastCore, (unsigned long)hiInfo.runs, (unsigned long)hiInfo.wrongCore, (unsigned long)hiInfo.highWaterBytes);
    PRINTF("[%s] 2. Kolejka: odebrano %lu/%lu, peek zgodny %lu, bledy %lu\n", passFail(t2), (unsigned long)qReceived, (unsigned long)QUEUE_MSGS,
           (unsigned long)qPeekOk, (unsigned long)qErrors);
    PRINTF("[%s] 3. Mutex miedzy rdzeniami: licznik %lu (oczekiwane %lu)\n", passFail(t3), (unsigned long)sharedCounter,
           (unsigned long)(2 * MUTEX_ITER));
    if (timerFiredMs) {
        PRINTF("[%s] 4. Timer programowy: wywolany po %lu ms (oczekiwane ok. 2000)\n", passFail(t4), (unsigned long)dt);
    } else {
        PRINTF("[%s] 4. Timer programowy: NIE wywolany\n", passFail(t4));
    }
    PRINTF("[%s] 5. Przerwanie GPIO%d (attach w setup, Pico 0): A bez sekcji %lu/%lu, B z portENTER_CRITICAL_ISR %lu/%lu%s\n",
           passFail(t5), TEST_ISR_PIN, (unsigned long)isrSeenA, (unsigned long)ISR_EDGES, (unsigned long)isrSeenB, (unsigned long)ISR_EDGES,
           isrStarted ? (isrDone ? "" : " (test nie skonczyl sie)") : " (test nie wystartowal)");
    PRINTF("       wyslane zbocza %lu, faza %c, liczniki ISR A=%lu B=%lu\n", (unsigned long)edgesSent, isrPhase, (unsigned long)isrCountA,
           (unsigned long)isrCountB);
#if TEST_ISR_ATTACH_CORE1
    PRINTF("       Info: faza C (attachInterrupt z zadania na Pico 1): %lu/%lu\n", (unsigned long)isrCountC, (unsigned long)ISR_EDGES);
#endif
    PRINTF("[%s] 6. Zadanie prio 2 z ESP core 0 (Pico 1) mimo pracujacej loop(): %lu biegow\n", passFail(t6), (unsigned long)lowPrioPico1Runs);
    PRINTF("       Info: zadanie prio 2 jawnie na Pico 0 (obok loop() prio %d): %lu biegow %s\n", (int)(configMAX_PRIORITIES / 2),
           (unsigned long)lowPrioPico0Runs, lowPrioPico0Runs == 0 ? "-> zaglodzone, potwierdza potrzebe mapowania" : "");
    PRINTF("       Puls rdzenia 1 (prio 6): %lu\n", (unsigned long)core1Heartbeat);
    PRINTF("Plytka: %s, pin testu ISR: GPIO%d\n", TEST_BOARD_NAME, TEST_ISR_PIN);
    PRINTF("WYNIK ETAPU 01: %s\n", (t1 && t2 && t3 && t4 && t5 && t6) ? "ZALICZONY (teraz test stabilnosci ok. 10 min)" : "NIEZALICZONY");
    PRINTF("=======================================================\n\n");
}

void setup() {
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 5000) { delay(10); }
    printMux = xSemaphoreCreateMutex();
    startMs = millis();

    PRINTF("\n=== Etap 01: freertos_compat (yoRadio -> RP2350) ===\n");
    PRINTF("Plytka (wg kompilacji): %s, PSRAM: %s\n", TEST_BOARD_NAME,
#ifdef RP2350_PSRAM_CS
           "obslugiwana"
#else
           "brak w konfiguracji"
#endif
    );
    PRINTF("configMAX_PRIORITIES=%d, tick=%d Hz, sizeof(StackType_t)=%u, setup() na rdzeniu %lu\n", (int)configMAX_PRIORITIES,
           (int)configTICK_RATE_HZ, (unsigned)sizeof(StackType_t), (unsigned long)xPortGetCoreID());
    PRINTF("YO_CORE_MAP: ESP0->Pico%d, ESP1->Pico%d, pin testu ISR: GPIO%d\n\n", YO_CORE_MAP(0), YO_CORE_MAP(1), TEST_ISR_PIN);

    // 1. zadania jak w yoRadio (stos 4096 B w konwencji ESP)
    xTaskCreatePinnedToCore(coreTask, "DspTask", 1024 * 4, &dspInfo, 2, NULL, 0);
    xTaskCreatePinnedToCore(coreTask, "EspCore1", 1024 * 4, &hiInfo, 5, NULL, 1);

    // 2. kolejka
    testQueue = xQueueCreate(5, sizeof(Msg));
    xTaskCreatePinnedToCore(consumerTask, "qCons", 1024 * 4, NULL, 3, NULL, 0);
    xTaskCreatePinnedToCore(producerTask, "qProd", 1024 * 4, NULL, 3, NULL, 0);

    // 3. mutex: jedno zadanie na Pico 1 (ESP0), drugie na dowolnym rdzeniu z prio powyżej loop()
    counterMux = xSemaphoreCreateMutex();
    xTaskCreatePinnedToCore(mutexTask, "mtxA", 1024 * 4, NULL, 2, NULL, 0);
    xTaskCreatePinnedToCore(mutexTask, "mtxB", 1024 * 4, NULL, 5, NULL, 1);

    // 4. timer jednorazowy 2 s (rzutowanie callbacku jak w mqtt.cpp)
    testTimer = xTimerCreate("tmr", pdMS_TO_TICKS(2000), pdFALSE, (void*)0, reinterpret_cast<TimerCallbackFunction_t>(timerCallback));
    timerStartMs = millis();
    xTimerStart(testTimer, 0);

    // 5. przerwanie GPIO: attachInterrupt z setup() (rdzeń loop(), jak yoEncoder w yoRadio), generator jako zadanie
    pinMode(TEST_ISR_PIN, OUTPUT);
    gpio_set_input_enabled(TEST_ISR_PIN, true); // przerwanie z pinu, który sami sterujemy (bez kabla)
    digitalWrite(TEST_ISR_PIN, LOW);
    attachInterrupt(digitalPinToInterrupt(TEST_ISR_PIN), testIsr, RISING);
    xTaskCreatePinnedToCore(isrDriverTask, "isrDrv", 1024 * 4, NULL, 5, NULL, 1);
    xTaskCreateAffinitySet(core1HeartbeatTask, "hb1", 512, NULL, 6, (1u << 1), NULL);

    // 6. zagłodzenie: zadanie przez mapowanie (Pico 1) i zadanie wymuszone na Pico 0
    xTaskCreatePinnedToCore(lowPrioCountTask, "lowP1", 1024 * 2, (void*)&lowPrioPico1Runs, 2, NULL, 0);
    xTaskCreateAffinitySet(lowPrioCountTask, "lowP0", 512, (void*)&lowPrioPico0Runs, 2, (1u << 0), NULL);
}

void loop() {
    // Celowo bez delay(), jak pętla yoRadio. Wydruki co pewien czas.
    uint32_t now = millis();
    bool allDone = otherTestsDone() && isrDone && lowPrioPico1Runs > 10;
    if (!summaryPrinted && ((allDone && now - startMs > 3000) || now - startMs > 30000)) {
        summaryPrinted = true;
        printSummary();
        lastStatusMs = now;
    }
    static uint32_t lastIsrPrint = 0;
    if (isrStarted && !isrDone && now - lastIsrPrint > 1000) {
        lastIsrPrint = now;
        PRINTF("[ISR] faza %c, wyslane %lu, A=%lu, B=%lu, puls rdz.1 %lu\n", isrPhase, (unsigned long)edgesSent, (unsigned long)isrCountA,
               (unsigned long)isrCountB, (unsigned long)core1Heartbeat);
    }
    if (summaryPrinted && now - lastStatusMs > 30000) {
        lastStatusMs = now;
        PRINTF("[%lu s] stabilnosc: DspTask biegi %lu (Pico%lu, zly rdzen %lu), EspCore1 biegi %lu, lowP1 %lu, puls rdz.1 %lu, ISR A/B %lu/%lu, wolny heap %d B\n",
               (unsigned long)((now - startMs) / 1000), (unsigned long)dspInfo.runs, (unsigned long)dspInfo.lastCore,
               (unsigned long)dspInfo.wrongCore, (unsigned long)hiInfo.runs, (unsigned long)lowPrioPico1Runs, (unsigned long)core1Heartbeat, (unsigned long)isrCountA,
               (unsigned long)isrCountB, rp2040.getFreeHeap());
    }
}
