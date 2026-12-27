// Diagnostyka zawieszeń (yoRadio test 11b: Pico przestaje odpowiadać przy szybkim przełączaniu stacji).
// Włączana flagą -DPICO_HANG_MONITOR=1 (YORADIO_PICO2W/platformio.ini); bez niej plik jest pusty.
//
// Zadanie „hangmon” na rdzeniu 1 co 500 ms:
//   1. zapisuje stan do rejestrów scratch watchdoga (przetrwają reset watchdoga),
//   2. karmi sprzętowy watchdog (8 s),
//   3. gdy zadanie loop() („CORE0”) nie dostało procesora od 5 s – wypisuje raport: stan, priorytet, czas CPU
//      i wolny stos wszystkich zadań oraz stan pico_audio (picoHangReport()).
// Gdy samo hangmon stanie (rdzeń 1 zablokowany, wyłączone przerwania albo zablokowany Serial w czasie raportu),
// watchdog restartuje Pico, a po starcie wypisywany jest zapisany stan sprzed restartu.
// Test 11b: po zawieszeniu nie było ani raportu, ani restartu – rdzeń 1 działał (watchdog karmiony), ale USB nie
// wysyłało (prawdopodobnie rdzeń 0 stoi z wyłączonymi przerwaniami). Dlatego raport jest najpierw zapisywany w RAM,
// który przetrwa restart (__uninitialized_ram), a gdy loop() stoi 20 s, hangmon sam restartuje Pico
// (watchdog_reboot) i po starcie wypisuje zapisany raport.
//
// Flaga -DSHOW_LOG_USAGE (platformio.ini, 2026-12-23): to samo zadanie co 5 s wypisuje obciążenie rdzeni i wolną pamięć.
#if defined(SHOW_LOG_USAGE) && !(defined(PICO_HANG_MONITOR) && PICO_HANG_MONITOR)
#warning "SHOW_LOG_USAGE wymaga -DPICO_HANG_MONITOR=1 - log obciazenia nie bedzie wypisywany"
#endif

#if defined(PICO_HANG_MONITOR) && PICO_HANG_MONITOR

#include <Arduino.h>
#include <FreeRTOS.h>
#include <hardware/watchdog.h>
#include <task.h>
#include <pico/platform.h>
#include <stdarg.h>
#include "serial_compat.h" // konsola bez blokowania

// pico_audio podaje własne wersje (słabe domyślne tutaj)
extern "C" __attribute__((weak)) const char* picoHangNetPhase() { return nullptr; }
extern "C" char __etext; // koniec kodu we flash (skrypt linkera)
typedef void (*PicoHangPrintf)(const char* fmt, ...);
extern "C" __attribute__((weak)) void picoHangReport(PicoHangPrintf) {}
// Stan strumienia do linii [usage] (pico_audio); pusty napis, gdy nie gra strumień
extern "C" __attribute__((weak)) void picoUsageStream(char* buf, size_t len) { if (len) { buf[0] = 0; } }

namespace {

const uint32_t MAGIC = 0x484E4731; // "HNG1"
const uint32_t TICK_MS = 500;
const uint32_t STALL_MS = 5000;
const uint32_t REPORT_EVERY_MS = 30000;
const uint32_t REBOOT_AFTER_MS = 20000; // loop() bez procesora tak długo -> restart z raportem
const uint32_t REPORT_MAGIC = 0x52505431; // "RPT1"
const int MAX_TASKS = 32;

TaskHandle_t g_hangTask = nullptr;
// Raport w RAM, którego start programu nie zeruje (przetrwa restart przez watchdog)
static uint32_t __uninitialized_ram(g_rptMagic);
static char __uninitialized_ram(g_rpt)[4096];
size_t g_rptLen = 0;
char g_lwipPos[640] = ""; // próbki położenia zadania LWIP (sampleLwip)

void rptAdd(const char* fmt, ...) {
    if (g_rptLen >= sizeof(g_rpt) - 1) { return; }
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(g_rpt + g_rptLen, sizeof(g_rpt) - g_rptLen, fmt, ap);
    va_end(ap);
    if (n > 0) { g_rptLen = min(g_rptLen + (size_t)n, sizeof(g_rpt) - 1); }
}
TaskStatus_t g_st[MAX_TASKS];
uint32_t g_prevNum[MAX_TASKS];
configRUN_TIME_COUNTER_TYPE g_prevRun[MAX_TASKS];
int g_prevCount = 0;

char stateChar(eTaskState s) {
    switch (s) {
        case eRunning: return 'R';
        case eReady: return 'G'; // gotowe, czeka na procesor
        case eBlocked: return 'B';
        case eSuspended: return 'S';
        case eDeleted: return 'D';
        default: return '?';
    }
}

// Błąd procesora (HardFault): miejsce błędu zapisane w RAM przetrwającym restart, potem restart.
// Adresy PC/LR -> linia kodu: arm-none-eabi-addr2line -e .pio/build/<env>/firmware.elf -f -C <adres>
struct FaultInfo {
    uint32_t magic, core, pc, lr, psr, cfsr, hfsr, bfar, mmfar, sp;
    char task[16];
};
const uint32_t FAULT_MAGIC = 0x46414C54; // "FALT"
static FaultInfo __uninitialized_ram(g_fault);

void printPrevious() {
    if (!watchdog_caused_reboot()) {
        g_rptMagic = 0;
        g_fault.magic = 0;
        return;
    }
    if (g_fault.magic == FAULT_MAGIC) {
        g_fault.task[sizeof(g_fault.task) - 1] = 0;
        picoSerial.printf("\n[hangmon] RESTART PO BŁĘDZIE PROCESORA (HardFault) na rdzeniu %lu, zadanie „%s”:\n"
                      "  PC=0x%08lx LR=0x%08lx PSR=0x%08lx SP=0x%08lx\n  CFSR=0x%08lx HFSR=0x%08lx BFAR=0x%08lx MMFAR=0x%08lx\n",
                      (unsigned long)g_fault.core, g_fault.task, (unsigned long)g_fault.pc, (unsigned long)g_fault.lr,
                      (unsigned long)g_fault.psr, (unsigned long)g_fault.sp, (unsigned long)g_fault.cfsr, (unsigned long)g_fault.hfsr,
                      (unsigned long)g_fault.bfar, (unsigned long)g_fault.mmfar);
        g_fault.magic = 0;
    }
    // Linia „RESTART PRZEZ WATCHDOG” tylko po prawdziwym upływie czasu watchdoga. Zwykły restart (ESP.restart() ->
    // rp2040.reboot() = watchdog_reboot) też jest „przez watchdog”, ale nie jest zawieszeniem (test 11b: restart ze strony).
    if (watchdog_hw->scratch[0] == MAGIC && watchdog_enable_caused_reboot()) {
        const char* ph = (const char*)watchdog_hw->scratch[1]; // literał w pamięci flash, ten sam program
        uint32_t up = watchdog_hw->scratch[2];
        uint32_t stall = watchdog_hw->scratch[3] & 0x0FFFFFFF;
        char st = "RGBSD???"[(watchdog_hw->scratch[3] >> 28) & 7];
        picoSerial.printf("\n[hangmon] RESTART PRZEZ WATCHDOG: poprzedni start zawiesił się po %lu s; loop() bez procesora od %lu ms "
                      "(stan %c); zadanie sieci audio: „%s”\n",
                      (unsigned long)(up / 1000), (unsigned long)stall, st, ph ? ph : "-");
        watchdog_hw->scratch[0] = 0;
    }
    if (g_rptMagic == REPORT_MAGIC) {
        g_rpt[sizeof(g_rpt) - 1] = 0;
        picoSerial.print("[hangmon] RAPORT SPRZED RESTARTU:\n");
        picoSerial.print(g_rpt);
        picoSerial.print("[hangmon] koniec raportu\n");
        g_rptMagic = 0;
    }
}

// Raport do bufora g_rpt (bez Serial – USB może nie działać)
void buildReport(uint32_t stallMs, UBaseType_t n, configRUN_TIME_COUNTER_TYPE totalDelta) {
    g_rptMagic = 0;
    g_rptLen = 0;
    g_rpt[0] = 0;
    rptAdd("[hangmon] loop() nie dostaje procesora od %lu ms (czas od startu %lu s). Zadania (stan: R pracuje TERAZ na "
           "rdzeniu, G gotowe/czeka na CPU, B zablokowane; CPU w ostatnich %lu ms):\n",
           (unsigned long)stallMs, (unsigned long)(millis() / 1000), (unsigned long)TICK_MS);
    for (UBaseType_t i = 0; i < n; i++) {
        configRUN_TIME_COUNTER_TYPE d = g_st[i].ulRunTimeCounter;
        for (int j = 0; j < g_prevCount; j++) {
            if (g_prevNum[j] == g_st[i].xTaskNumber) {
                d -= g_prevRun[j];
                break;
            }
        }
        unsigned pct = totalDelta ? (unsigned)((uint64_t)d * 100 / totalDelta) : 0;
        rptAdd("  %-12s %c prio %2lu rdzenie %lx CPU %3u%% stos wolny %5lu B\n", g_st[i].pcTaskName, stateChar(g_st[i].eCurrentState),
               (unsigned long)g_st[i].uxCurrentPriority, (unsigned long)g_st[i].uxCoreAffinityMask, pct,
               (unsigned long)g_st[i].usStackHighWaterMark * 4);
    }
    rptAdd("  zapis flash (idle drugiego rdzenia): %d\n", (int)__otherCoreIdled);
    picoHangReport(rptAdd);
    if (g_lwipPos[0]) { rptAdd("%s", g_lwipPos); }
    g_rptMagic = REPORT_MAGIC;
}

// Gdzie stoi zadanie LWIP (2026-12-23: zawieszenie przy zmianie stacji, LWIP 97 % rdzenia 0). Zadanie jest na chwilę
// wstrzymywane (vTaskSuspend), wtedy FreeRTOS zapisuje jego rejestry na stosie: 3 próbki PC/LR i adresy powrotu.
// Tylko w raporcie o zawieszeniu i tylko, gdy LWIP zajmuje ponad połowę rdzenia. Adresy -> kod:
//   arm-none-eabi-addr2line -e .pio/build/<env>/firmware.elf -f -C -p <adresy>   (ten sam build, co na Pico!)
#if defined(PICO_RP2350) && !defined(__riscv)
void sampleLwip(UBaseType_t n, configRUN_TIME_COUNTER_TYPE totalDelta) {
    TaskHandle_t h = xTaskGetHandle("LWIP");
    if (!h || !totalDelta) { return; }
    configRUN_TIME_COUNTER_TYPE d = 0;
    for (UBaseType_t i = 0; i < n; i++) {
        if (g_st[i].xHandle != h) { continue; }
        d = g_st[i].ulRunTimeCounter;
        for (int j = 0; j < g_prevCount; j++) {
            if (g_prevNum[j] == g_st[i].xTaskNumber) { d -= g_prevRun[j]; }
        }
    }
    if ((uint64_t)d * 2 < totalDelta) { return; }
    size_t len = 0;
    for (int s = 0; s < 3; s++) {
        uint32_t w[5] = {0, 0, 0, 0, 0}; // PC, LR, adresy powrotu ze stosu
        vTaskSuspend(h);
        uint32_t t0 = micros();
        while (eTaskGetState(h) == eRunning && micros() - t0 < 1000) {}
        busy_wait_us(20); // rdzeń 0 kończy zapis rejestrów
        const uint32_t* sp = *(uint32_t* volatile*)h; // pierwszy element TCB: szczyt stosu
        if ((uint32_t)sp >= SRAM_BASE && (uint32_t)sp < SRAM_END - 512) {
            // układ RP2350_ARM_NTZ/portasm.c: PSPLIM, EXC_RETURN, r4–r11, [s16–s31], r0–r3, r12, LR, PC, xPSR, [s0–s15, FPSCR, -]
            bool fp = !(sp[1] & 0x10);
            const uint32_t* hw = sp + 10 + (fp ? 16 : 0);
            w[0] = hw[6];
            w[1] = hw[5];
            const uint32_t* p = hw + 8 + (fp ? 18 : 0);
            const uint32_t* end = (const uint32_t*)min(sp[0] + 4096, (uint32_t)SRAM_END); // stos LWIP: 1024 słowa
            for (int k = 2; p < end && k < 5; p++) {
                if ((*p & 1) && *p > XIP_BASE && *p < (uint32_t)&__etext) { w[k++] = *p; }
            }
        }
        vTaskResume(h);
        int c = snprintf(g_lwipPos + len, sizeof(g_lwipPos) - len, "  LWIP PC=0x%08lx LR=0x%08lx stos: 0x%08lx 0x%08lx 0x%08lx\n",
                         (unsigned long)w[0], (unsigned long)w[1], (unsigned long)w[2], (unsigned long)w[3], (unsigned long)w[4]);
        if (c > 0) { len = min(len + (size_t)c, sizeof(g_lwipPos) - 1); }
        vTaskDelay(pdMS_TO_TICKS(3));
    }
}
#else
void sampleLwip(UBaseType_t, configRUN_TIME_COUNTER_TYPE) {}
#endif

#ifdef SHOW_LOG_USAGE
const uint32_t USAGE_EVERY_MS = 5000;

// PICO (2026-12-23): największy blok, jaki da się teraz przydzielić (z dokładnością do 1 KB). Dużo wolnej pamięci w małych
// kawałkach nie wystarcza np. na bufor TLS 16 KB. Newlib tego nie podaje, więc krótkie próby malloc()/free() (ok. 9).
// Każda para malloc()+free() w sekcji krytycznej: drugi rdzeń nigdy nie widzi zajętej na próbę pamięci.
uint32_t largestBlockKB(uint32_t freeKB) {
    uint32_t lo = 0, hi = freeKB;
    while (lo < hi) {
        uint32_t mid = (lo + hi + 1) / 2;
        noInterrupts();
        void* volatile p = malloc(mid * 1024);
        if (p) { free(p); }
        interrupts();
        if (p) {
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }
    return lo;
}

// Suma czasu CPU zadań przypisanych do rdzenia (maska 1 = rdzeń 0, 2 = rdzeń 1). Liczymy zadania, a nie zadania IDLE:
// te nie są przypisane do rdzeni i mogą się zamieniać. loop() („CORE0”) osobno – gdy radio gra, kręci się bez przerwy
// (PL_QUEUE_TICKS = 0 w player.cpp) i zabiera cały wolny czas rdzenia 0; to nie jest przeciążenie.
// Wołane co TICK_MS, przed zapisaniem g_prevRun (korzysta z tych samych poprzednich liczników).
void usageTick(UBaseType_t n, uint32_t totalDelta, TaskHandle_t loopTask, bool loopAlive) {
    static uint32_t total, core0, core1, loopRun, audio, dsp, other;
    static uint32_t minFree = UINT32_MAX;
    if (g_prevCount == 0) { return; } // pierwszy pomiar – brak poprzednich liczników
    const TaskHandle_t idle0 = xTaskGetIdleTaskHandleForCore(0), idle1 = xTaskGetIdleTaskHandleForCore(1);
    for (UBaseType_t i = 0; i < n; i++) {
        const TaskStatus_t& t = g_st[i];
        if (t.xHandle == idle0 || t.xHandle == idle1) { continue; }
        uint32_t d = t.ulRunTimeCounter;
        for (int j = 0; j < g_prevCount; j++) {
            if (g_prevNum[j] == t.xTaskNumber) {
                d -= g_prevRun[j];
                break;
            }
        }
        if (t.xHandle == loopTask) {
            loopRun += d;
        } else if (t.uxCoreAffinityMask == 1u) {
            core0 += d;
        } else if (t.uxCoreAffinityMask == 2u) {
            core1 += d;
            if (strcmp(t.pcTaskName, "audio") == 0) { audio += d; }
            if (strcmp(t.pcTaskName, "DspTask") == 0) { dsp += d; }
        } else {
            other += d; // zadania bez przypisanego rdzenia (np. timery FreeRTOS)
        }
    }
    total += totalDelta;
    if (total < USAGE_EVERY_MS * 1000u) { return; } // liczniki czasu w us
    auto pct = [](uint32_t v) { return (unsigned)(((uint64_t)v * 100 + total / 2) / total); };
    char oth[24] = "";
    if (pct(other)) { snprintf(oth, sizeof(oth), " | inne %u%%", pct(other)); }
    // Gdy loop() stoi, nie pytamy o pamięć (blokada sterty mogłaby zatrzymać też strażnika)
    char mem[96] = "RAM: loop() stoi";
    if (loopAlive) {
        uint32_t f = (uint32_t)rp2040.getFreeHeap();
        if (f < minFree) { minFree = f; }
        snprintf(mem, sizeof(mem), "RAM wolne %lu KB, największy blok %lu KB, min %lu KB", (unsigned long)(f / 1024),
                 (unsigned long)largestBlockKB(f / 1024), (unsigned long)(minFree / 1024));
    }
    char str[128] = "";
    picoUsageStream(str, sizeof(str));
    picoSerial.printf("[usage] rdzeń0: %u%% + loop %u%% | rdzeń1: %u%% (audio %u%%, ekran %u%%)%s | %s%s\n", pct(core0), pct(loopRun),
                      pct(core1), pct(audio), pct(dsp), oth, mem, str);
    total = core0 = core1 = loopRun = audio = dsp = other = 0;
}
#endif

void hangTask(void*) {
    vTaskDelay(pdMS_TO_TICKS(1000));
    // Po restarcie port USB (ttyACM) znika i monitor podłącza się ponownie dopiero po chwili (inaczej niż na ESP32
    // z mostkiem USB-UART) – raport sprzed restartu wypisujemy, gdy terminal jest podłączony (czekanie do 20 s).
    if (watchdog_caused_reboot()) {
        for (int i = 0; i < 200 && !picoSerial; i++) { vTaskDelay(pdMS_TO_TICKS(100)); }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    printPrevious();
    // pause_on_debug = false: test 11b – po zawieszeniu przy Radio ZET nie było restartu; zablokowany rdzeń
    // (lockup po błędzie) może liczyć się jako stan debug i wstrzymywać watchdog
    watchdog_enable(8000, false);
    TaskHandle_t loopTask = xTaskGetHandle("CORE0");
    configRUN_TIME_COUNTER_TYPE lastLoopRun = 0, lastTotal = 0;
    uint32_t loopIdleMs = 0, lastReport = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(TICK_MS));
        configRUN_TIME_COUNTER_TYPE total = 0;
        UBaseType_t n = uxTaskGetSystemState(g_st, MAX_TASKS, &total);
        eTaskState loopState = eInvalid;
        for (UBaseType_t i = 0; i < n; i++) {
            if (g_st[i].xHandle != loopTask) { continue; }
            loopState = g_st[i].eCurrentState;
            if (g_st[i].ulRunTimeCounter == lastLoopRun) {
                loopIdleMs += TICK_MS;
            } else {
                loopIdleMs = 0;
                lastReport = 0;
            }
            lastLoopRun = g_st[i].ulRunTimeCounter;
        }
        // 1. stan do scratch (przed wypisywaniem – Serial może się zablokować)
        watchdog_hw->scratch[1] = (uint32_t)picoHangNetPhase();
        watchdog_hw->scratch[2] = millis();
        watchdog_hw->scratch[3] = (min(loopIdleMs, (uint32_t)0x0FFFFFFF)) | ((uint32_t)(loopState & 7) << 28);
        watchdog_hw->scratch[0] = MAGIC;
        // 2. watchdog
        watchdog_update();
        // 3. raport
        if (loopIdleMs >= STALL_MS && (lastReport == 0 || millis() - lastReport >= REPORT_EVERY_MS)) {
            bool first = lastReport == 0;
            lastReport = millis();
            if (first) { g_lwipPos[0] = 0; }
            buildReport(loopIdleMs, n, total - lastTotal); // najpierw raport w RAM, potem próbki LWIP
            if (first) {
                sampleLwip(n, total - lastTotal);
                // w czasie próbek loop() mogło dostać kilka mikrosekund – to nie jest koniec zawieszenia
                if (g_lwipPos[0]) {
                    lastLoopRun = ulTaskGetRunTimeCounter(loopTask);
                    rptAdd("%s", g_lwipPos);
                }
            }
            picoSerial.print(g_rpt); // może nie dojść (USB) albo zablokować – raport i tak jest w RAM
        }
        if (loopIdleMs >= REBOOT_AFTER_MS) {
            buildReport(loopIdleMs, n, total - lastTotal); // stan z ostatnich 500 ms
            watchdog_reboot(0, 0, 10); // po starcie printPrevious() wypisze raport z RAM
            for (;;) {}
        }
#ifdef SHOW_LOG_USAGE
        usageTick(n, total - lastTotal, loopTask, loopIdleMs == 0);
#endif
        for (UBaseType_t i = 0; i < n && i < (UBaseType_t)MAX_TASKS; i++) {
            g_prevNum[i] = g_st[i].xTaskNumber;
            g_prevRun[i] = g_st[i].ulRunTimeCounter;
        }
        g_prevCount = (int)n;
        lastTotal = total;
    }
}

} // namespace

extern "C" void __attribute__((used)) picoHardFaultC(uint32_t* sp, uint32_t excReturn) {
    (void)excReturn;
    g_fault.core = get_core_num();
    g_fault.sp = (uint32_t)sp;
    g_fault.lr = sp[5];
    g_fault.pc = sp[6];
    g_fault.psr = sp[7];
    g_fault.cfsr = *(volatile uint32_t*)0xE000ED28;
    g_fault.hfsr = *(volatile uint32_t*)0xE000ED2C;
    g_fault.mmfar = *(volatile uint32_t*)0xE000ED34;
    g_fault.bfar = *(volatile uint32_t*)0xE000ED38;
    const char* tn = pcTaskGetName(nullptr);
    for (unsigned i = 0; i < sizeof(g_fault.task); i++) {
        g_fault.task[i] = tn ? tn[i] : 0;
        if (!g_fault.task[i]) { break; }
    }
    g_fault.magic = FAULT_MAGIC;
    watchdog_reboot(0, 0, 10);
    for (;;) {}
}

// Zastępuje domyślny isr_hardfault z pico-sdk (bkpt + pętla – bez debuggera Pico po prostu stoi)
extern "C" void __attribute__((naked)) isr_hardfault(void) {
    __asm volatile(
        "tst lr, #4      \n"
        "ite eq          \n"
        "mrseq r0, msp   \n"
        "mrsne r0, psp   \n"
        "mov r1, lr      \n"
        "b picoHardFaultC\n");
}

void picoHangMonitorStart() {
    if (g_hangTask) { return; }
    // Rdzeń 1, priorytet poniżej USB i lwIP (configMAX-2), powyżej loop() i zadań audio
    xTaskCreateAffinitySet(hangTask, "hangmon", 1024, nullptr, configMAX_PRIORITIES - 3, 1u << 1, &g_hangTask);
}

#else

void picoHangMonitorStart() {}

#endif
