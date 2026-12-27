// Audio.cpp – potok audio na arduino-audio-tools (opis w Audio.h).
//
// Plik -> copyOnce() (odczyt blokowy) -> EncodedAudioStream(dekoder Helix MP3/AAC) -> VolumeStream -> Equalizer3Bands
//      -> StereoTool (mono, balans, wyciszenie, VU, pomiar) -> I2S arduino-pico (PIO + DMA), zapis bez blokowania
#include "Audio.h"

#include <I2S.h>

// Metadane ICY w UTF-8 (polskie i inne znaki w tytułach). Domyślnie audio-tools przyjmuje tylko ASCII i odrzuca
// cały blok („corrupted metadata block rejected”) – test 07b: brak tytułów Radio Paradise.
#ifndef AUDIOTOOLS_METADATA_ICY_ASCII_ONLY
#define AUDIOTOOLS_METADATA_ICY_ASCII_ONLY false
#endif

#include "AudioTools.h"
#include "AudioTools/AudioCodecs/CodecAACHelix.h"
#include "AudioTools/AudioCodecs/CodecMP3Helix.h"
#include "freertos_compat.h"
#include "serial_compat.h" // konsola bez blokowania

// Strumienie (connecttohost) tylko na płytkach z Wi-Fi (CYW43). Na Featherze connecttohost zwraca false.
#if defined(PICO_CYW43_SUPPORTED)
#include "AudioTools/Communication/HTTP/ICYStream.h"
#include <lwip/priv/tcp_priv.h>
#include <lwip/tcp.h>
#define PICO_AUDIO_STREAMS 1
#else
#define PICO_AUDIO_STREAMS 0
#endif

// Bufor strumienia (SRAM; Pico 2 W nie ma PSRAM). Domyślnie 64 KB = ok. 4 s przy 128 kbps, 1,6 s przy 320 kbps.
// Rozmiar zaokrąglany w dół do potęgi 2. Ustalenie i budżet RAM: projekt.md, etap 07b.
#ifndef AUDIO_STREAM_BUFFER
#define AUDIO_STREAM_BUFFER (64 * 1024)
#endif
// Ile danych zebrać przed startem dekodowania (i po opróżnieniu bufora)
#ifndef AUDIO_STREAM_PREBUFFER
#define AUDIO_STREAM_PREBUFFER (AUDIO_STREAM_BUFFER / 4)
#endif
// Rdzeń Pico dla zadania sieci „audionet” (odczyt strumienia, TLS). Domyślnie 0 – razem z zadaniem lwIP
// (test 07b: na rdzeniu 1 HTTPS z SomaFM nie nadążał). Priorytet: powyżej loop() (configMAX_PRIORITIES/2).
#ifndef AUDIO_NET_CORE
#define AUDIO_NET_CORE 0
#endif
// TLS: negocjacja Max Fragment Length (rekordy mniejsze niż 16 KB, gdy serwer to obsługuje). 0 = wyłączone.
// Test 07b: HTTPS z SomaFM tylko ok. 28 kbit/s przy pełnych rekordach 16 KB (okno TCP lwIP 11,7 KB).
// Domyślnie wyłączone: test 07b – po udanej próbie MFL 4096 (Radio Paradise) i buforze wejściowym 4096 B Pico
// zawieszało się przy łączeniu; SomaFM i tak MFL nie obsługuje.
#ifndef AUDIO_TLS_MFL
#define AUDIO_TLS_MFL 0
#endif
// Natychmiastowe ACK TCP dla danych strumienia (jak TCP_QUICKACK w Linuksie). WORKAROUND(W11): patrz projekt.md.
// Test 07b: SomaFM po HTTPS wysyła małe rekordy TLS (ok. 400 B) z algorytmem Nagle'a, a lwIP w arduino-pico
// opóźnia ACK do zegara 250 ms (biblioteka skompilowana, TCP_TMR_INTERVAL nie do zmiany) – ok. 28 kbit/s.
// 1 = przy odczycie strumienia wysyłamy od razu zaległe opóźnione ACK. 0 = wyłączone.
// Test 07b: nie pomogło (SomaFM HTTPS dalej ok. 28 kbit/s), a po jego dodaniu raz zawiesił się cały układ –
// domyślnie wyłączone.
#ifndef AUDIO_TCP_QUICKACK
#define AUDIO_TCP_QUICKACK 0
#endif
// Brak danych dłużej niż tyle = zerwane połączenie -> ponowne łączenie
#ifndef AUDIO_STREAM_STALL_MS
#define AUDIO_STREAM_STALL_MS 8000
#endif

using namespace audio_tools;

namespace pico_audio {

// Faza zadania audio (diagnostyka „gdzie utknęło”): ustawiana przed każdym potencjalnie blokującym krokiem.
enum Phase : uint8_t {
    PH_START = 0,
    PH_LOCK,      // czeka na muteks potoku
    PH_COPY,      // w copyOnce(): dekodowanie (poza krokami niżej)
    PH_FS_READ,   // odczyt z pliku (LittleFS)
    PH_DSP,       // StereoTool: obróbka próbek
    PH_I2S_WAIT,  // czeka na miejsce w I2S (vTaskDelay)
    PH_I2S_WRITE, // zapis do I2S
    PH_INFO,      // checkInfo / zdarzenia
    PH_IDLE,      // pauza / brak danych (vTaskDelay)
};
static volatile uint8_t g_phase = PH_START;
static volatile uint32_t g_phaseSinceMs = 0;
static inline void setPhase(uint8_t ph) {
    g_phase = ph;
    g_phaseSinceMs = millis();
}

// WORKAROUND(W10): patrz projekt.md, „WAŻNE: obejścia do usunięcia”.
// Bufory I2S arduino-pico: liczba x rozmiar w SŁOWACH 32-bit (1 słowo = 1 ramka stereo 16 bit).
// Domyślnie 3 x 4096 ramek = 48 KB (+16 KB bufor ciszy AudioBufferManager) = ok. 279 ms przy 44,1 kHz.
// Rozmiar JEDNEGO bufora (92 ms) jest ważniejszy niż liczba: w czasie kasowania/programowania flash przerwania są
// wyłączone na obu rdzeniach (zmierzone 56–59 ms przy EEPROM.commit), a przerwanie DMA, które przestawia bufory,
// może się spóźnić najwyżej o jeden bufor – dłużej = odtwarzanie pamięci za buforem (trzask).
// Do dostrojenia w gotowej wersji: projekt.md, sekcja „Do dostrojenia w gotowej wersji” (warianty, RAM, opóźnienie).
// Zmiana przy kompilacji: -DAUDIO_I2S_BUF_FRAMES=... -DAUDIO_I2S_BUF_COUNT=...
#ifndef AUDIO_I2S_BUF_FRAMES
#define AUDIO_I2S_BUF_FRAMES 4096
#endif
#ifndef AUDIO_I2S_BUF_COUNT
#define AUDIO_I2S_BUF_COUNT 3
#endif
static const int I2S_BUFFER_COUNT_CFG = AUDIO_I2S_BUF_COUNT;
static const int I2S_BUFFER_WORDS_CFG = AUDIO_I2S_BUF_FRAMES;
static const int COPY_BUFFER = 2048;

// Ostatni stopień przed I2S: mono, balans, wyciszenie, poziomy VU i pomiar przerw w podawaniu danych.
class StereoTool : public AudioOutput {
  public:
    void setOutput(I2S& out) { _out = &out; }

    int availableForWrite() override { return _out ? _out->availableForWrite() : 0; }

    size_t write(const uint8_t* data, size_t len) override {
        if (!_out) { return 0; }
        setPhase(PH_DSP);
        uint32_t now = micros();
        if (_lastWriteUs) {
            uint32_t gap = now - _lastWriteUs;
            if (gap > maxGapUs) { maxGapUs = gap; }
            if (bufferedUs && gap > bufferedUs) { gaps++; }
        }
        const int16_t* in = (const int16_t*)data;
        size_t samples = len / 2;
        int ch = cfg.channels ? cfg.channels : 2;
        while (samples > 0) {
            size_t frames = min(samples / ch, (size_t)TMP_FRAMES);
            if (frames == 0) { break; }
            for (size_t f = 0; f < frames; f++) {
                int32_t l = in[f * ch], r = (ch > 1) ? in[f * ch + 1] : l; // mono: ten sam sygnał na oba kanały
                if (mono && ch > 1) { l = r = (l + r) / 2; }
                if (mute) {
                    l = r = 0;
                } else {
                    l = (int32_t)(l * gainL);
                    r = (int32_t)(r * gainR);
                }
                if (l >= 32767 || l <= -32767 || r >= 32767 || r <= -32767) { clipped++; } // pełna skala = możliwe przesterowanie
                uint8_t pl = (uint8_t)min(255, abs(l) >> 7), pr = (uint8_t)min(255, abs(r) >> 7);
                if (pl > peakL) { peakL = pl; }
                if (pr > peakR) { peakR = pr; }
                _tmp[2 * f] = (int16_t)constrain(l, -32768, 32767);
                _tmp[2 * f + 1] = (int16_t)constrain(r, -32768, 32767);
            }
            // Zapis tylko tyle, ile mieści bufor I2S (I2S::write nie blokuje i zwraca zapisane bajty).
            // Gdy brak miejsca – oddajemy czas FreeRTOS (vTaskDelay), zamiast czekać w pętli aktywnej.
            const uint8_t* src = (const uint8_t*)_tmp;
            size_t left = frames * 4;
            while (left > 0) {
                pendingBytes = left;
                int avail = _out->availableForWrite() & ~3;
                if (avail <= 0) {
                    setPhase(PH_I2S_WAIT);
                    uint32_t w0 = micros();
                    vTaskDelay(1);
                    waitUs += micros() - w0;
                    if (abortWrite) { return len; }
                    continue;
                }
                setPhase(PH_I2S_WRITE);
                uint32_t t0 = micros();
                size_t w = _out->write(src, min((size_t)avail, left));
                writeUs += micros() - t0;
                src += w;
                left -= w;
                bytesToI2S += w;
            }
            pendingBytes = 0;
            in += frames * ch;
            samples -= frames * ch;
            samplesOut += frames;
        }
        _lastWriteUs = micros();
        setPhase(PH_COPY);
        return len;
    }

    void resetGapTimer() { _lastWriteUs = 0; }

    volatile bool mono = false, mute = false, abortWrite = false;
    volatile float gainL = 1.0f, gainR = 1.0f;
    volatile uint8_t peakL = 0, peakR = 0;
    volatile uint32_t gaps = 0, maxGapUs = 0, bufferedUs = 0, clipped = 0, underruns = 0;
    volatile uint64_t samplesOut = 0;
    volatile uint32_t waitUs = 0, writeUs = 0; // pomiar: czekanie na miejsce w I2S i kopiowanie do bufora I2S
    volatile uint32_t bytesToI2S = 0;          // bajty faktycznie przekazane do I2S (test po wznowieniu)
    volatile uint32_t pendingBytes = 0;        // reszta porcji czekająca na miejsce w I2S

  private:
    static const size_t TMP_FRAMES = 256;
    int16_t _tmp[TMP_FRAMES * 2];
    I2S* _out = nullptr;
    uint32_t _lastWriteUs = 0;
};

// Bufor pierścieniowy jeden zapisujący (zadanie sieci) / jeden czytający (zadanie audio), bez blokad.
// head/tail to liczniki narastające (uint32), rozmiar to potęga 2.
class ByteRing {
  public:
    bool alloc(size_t want) {
        size_t n = 1;
        while (n * 2 <= want) { n *= 2; }
        buf = (uint8_t*)malloc(n);
        size = buf ? n : 0;
        reset();
        return buf != nullptr;
    }
    void reset() { head = tail = 0; }
    size_t filled() const { return (size_t)(head - tail); }
    size_t freeSpace() const { return size - filled(); }
    size_t writeSpan(uint8_t*& ptr) const { // ciągły wolny obszar
        size_t idx = head & (size - 1);
        ptr = buf + idx;
        return min(freeSpace(), size - idx);
    }
    void commitWrite(size_t n) {
        __dmb();
        head += n;
    }
    size_t readSpan(uint8_t*& ptr) const { // ciągły obszar z danymi
        size_t idx = tail & (size - 1);
        ptr = buf + idx;
        return min(filled(), size - idx);
    }
    void commitRead(size_t n) {
        __dmb();
        tail += n;
    }
    uint8_t peek(size_t i) const { return buf[(tail + i) & (size - 1)]; }
    uint8_t* buf = nullptr;
    size_t size = 0;
    volatile uint32_t head = 0, tail = 0;
};

#if PICO_AUDIO_STREAMS
// ICYStream z dostępem do limitu czasu (ICYStream go nie przekazuje; domyślnie 60 s)
class PicoICYStream : public ICYStream {
  public:
    PicoICYStream() : ICYStream(2048) {}
    void setTimeout(int ms) { url.setTimeout(ms); }
    bool connected() { return url.httpRequest().connected(); }
};
#endif

// PICO: WORKAROUND(W13), patrz projekt.md.
// 1. Pamięć dekoderów. AAC (Helix z SBR) potrzebuje ok. 80 KB, w tym jednego bloku 51 KB, przydzielanego przy każdej
//    zmianie stacji już po zestawieniu połączenia. Po przełączeniach takiego bloku nie było mimo ponad 100 KB wolnych:
//    dekoder nie startował, biblioteka tego nie zgłaszała i odrzucała wszystkie dane (2026-12-23: cisza, wcześniej pętla
//    bez końca w CodecAACHelix::write() i zawieszenie). Dlatego jedna stała pamięć, wspólna dla AAC i MP3 (nigdy naraz).
// 2. Złe dane (MP3: patrz ArenaMp3::decode()). Helix AAC przy niepełnej lub przypadkowej „ramce” potrafi się zapętlić albo czytać poza buforem. Do
//    AACDecode() trafiają tylko całe ramki ADTS: poprawny nagłówek i zaraz za ramką nagłówek tego samego strumienia.
// AAC-GUARD-BEGIN (ten fragment jest też testowany na komputerze)
class DecoderArena {
  public:
    static const size_t SIZE = 80 * 1024; // AAC: 96 + 28752 + 50788 B; MP3 potrzebuje mniej
    static bool take(const void* who) {   // zaczyna od pustej pamięci; false = używa jej drugi dekoder
        if (owner && owner != who) { return false; }
        owner = who;
        used = 0;
        return true;
    }
    static void release(const void* who) {
        if (owner == who) { owner = nullptr; }
    }
    static bool contains(const void* ptr) { return ptr >= mem && ptr < mem + SIZE; }
    static void* alloc(size_t n) {
        n = (n + 7) & ~(size_t)7;
        if (!owner || n > SIZE - used) { return nullptr; }
        void* ptr = mem + used;
        used += n;
        return ptr;
    }

  private:
    alignas(8) static inline uint8_t mem[SIZE];
    static inline size_t used = 0;
    static inline const void* owner = nullptr;
};

class GuardedAac : public libhelix::AACDecoderHelix {
  public:
    // Dekoder leży w DecoderArena: bez AACFreeDecoder() (zwalniałby pamięć, która nie pochodzi ze sterty)
    void end() override {
        if (decoder) {
            flush();
            decoder = nullptr;
        }
        libhelix::AACDecoderHelix::end();
        DecoderArena::release(this);
    }
    ~GuardedAac() { end(); } // tutaj, bo w destruktorze klasy bazowej działałoby już jej decode() bez sprawdzania
    uint32_t skipped = 0, badFrames = 0, goodFrames = 0; // pominięte bajty, ramki odrzucone przez dekoder, zdekodowane
    void clearInput() {
        frame_buffer.reset();
        if (decoder) { AACFlushCodec(decoder); }
    }

  protected:
    bool allocateDecoder() override {
        memset(&aacFrameInfo, 0, sizeof(aacFrameInfo));
        decoder = nullptr;
        if (!DecoderArena::take(this)) { return false; }
        void* ptr = DecoderArena::alloc(DecoderArena::SIZE);
        if (ptr) { decoder = AACInitDecoderPre(ptr, (int)DecoderArena::SIZE); }
        if (!decoder) { DecoderArena::release(this); }
        return decoder != nullptr;
    }
    static const int HDR = 7;       // nagłówek ADTS bez CRC
    static const int MAX_LEN = 2048; // ramka + następny nagłówek muszą zmieścić się w buforze (2100 B); AAC stereo <= 1536 B
    static bool header(const uint8_t* h) { // ADTS, AAC-LC, znana częstotliwość, do 2 kanałów (0 = opis w ramce), sensowna długość
        int ch = ((h[2] & 1) << 2) | (h[3] >> 6);
        return h[0] == 0xFF && (h[1] & 0xF6) == 0xF0 && (h[2] >> 6) == 1 && ((h[2] >> 2) & 15) < 12 && ch <= 2 &&
               length(h) > HDR && length(h) <= MAX_LEN;
    }
    static int length(const uint8_t* h) { return ((h[3] & 3) << 11) | (h[4] << 3) | (h[5] >> 5); }
    static bool sameStream(const uint8_t* a, const uint8_t* b) {
        return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && (a[3] & 0xC0) == (b[3] & 0xC0);
    }
    // Ustawia początek bufora na sprawdzonej ramce. Zwraca jej długość albo 0, gdy trzeba więcej danych.
    int align() {
        const uint8_t* d = frame_buffer.data();
        int n = frame_buffer.available(), i = 0, len = 0;
        for (; n - i >= HDR; i++) {
            if (!header(d + i)) { continue; }
            int l = length(d + i);
            if (n - i < l + HDR) { break; } // nie widać jeszcze następnego nagłówka: czekamy na dane
            if (header(d + i + l) && sameStream(d + i, d + i + l)) {
                len = l;
                break;
            }
        }
        if (i > 0) {
            skipped += i;
            frame_buffer.clearArray(i);
        }
        return len;
    }
    // Pętla biblioteki (writeChunk) dekoduje, dopóki available() >= ta wartość
    int minFrameBufferSize() override {
        int len = align();
        return len ? len : frame_buffer.available() + 1;
    }
    // Dekoduje dokładnie jedną ramkę ADTS i zawsze ją zużywa. -1 = za mało danych (także przy flush() w end()).
    int decode() override {
        int len = align();
        if (!len) { return -1; }
        uint8_t* data = frame_buffer.data();
        int blocks = (data[6] & 3) + 1, left = len;
        for (int b = 0; b < blocks; b++) {
            if (left <= 0 || AACDecode(decoder, &data, &left, (short*)pcm_buffer.data()) != 0) {
                badFrames++;
                AACFlushCodec(decoder); // stan po błędzie nie przechodzi na następną ramkę
                return len;
            }
            _AACFrameInfo fi;
            AACGetLastFrameInfo(decoder, &fi);
            provideResult(fi);
        }
        goodFrames++;
        return len;
    }
};
class ArenaMp3 : public libhelix::MP3DecoderHelix {
  public:
    void end() override {
        libhelix::MP3DecoderHelix::end();
        DecoderArena::release(this);
    }
    ~ArenaMp3() { end(); }

  protected:
    // Ramki „free format” (bez podanej przepływności, indeks 0) pomijamy: w radiu praktycznie nie występują, a przypadkowe
    // bajty wzięte za taki nagłówek (odbiór od środka ramki) dawały w MP3Decode() rozmiar -1 i memcpy() poza pamięć.
    int decode() override {
        if (frame_buffer.available() >= 4 && (frame_buffer.data()[2] >> 4) == 0) { return -2; } // szukaj następnego nagłówka
        return libhelix::MP3DecoderHelix::decode();
    }
    bool allocateDecoder() override { // MP3InitDecoder() bierze pamięć przez helix_malloc() -> __wrap_helix_malloc()
        if (!decoder && !DecoderArena::take(this)) { return false; }
        if (libhelix::MP3DecoderHelix::allocateDecoder()) { return true; }
        DecoderArena::release(this);
        return false;
    }
};
// AAC-GUARD-END

class SafeMP3Decoder : public MP3DecoderHelix {
  public:
    SafeMP3Decoder() {
        delete mp3;
        mp3 = new ArenaMp3();
        mp3->setReference(this);
    }
    bool begin() override { return MP3DecoderHelix::begin() && (bool)*mp3; } // oryginał nie zgłasza braku pamięci
};

class SafeAACDecoder : public AACDecoderHelix {
  public:
    SafeAACDecoder() {
        delete aac;
        aac = g = new GuardedAac();
        aac->setReference(this);
    }
    size_t write(const uint8_t* data, size_t len) override {
        size_t done = 0;
        uint32_t skip0 = g->skipped, bad0 = g->badFrames;
        while (done < len) {
            size_t w = g->write(data + done, len - done);
            done += w;
            if (w == 0) { // nie powinno się zdarzyć; bez tego pętla nie miałaby końca
                g->clearInput();
                picoSerial.printf("[pico_audio] AAC: dekoder zablokowany, reset nr %lu\n", (unsigned long)++resets);
                break;
            }
        }
        // Pominięte bajty przed pierwszą ramką są normalne (wejście w środek strumienia); później oznaczają uszkodzone dane.
        if (g->goodFrames && (g->skipped != skip0 || g->badFrames != bad0) && millis() - logMs > 1000) {
            logMs = millis();
            picoSerial.printf("[pico_audio] AAC: uszkodzone dane, pominięto %lu B, złe ramki %lu\n",
                              (unsigned long)(g->skipped - skip0), (unsigned long)(g->badFrames - bad0));
        }
        return len;
    }
    bool begin() override {
        g->skipped = g->badFrames = g->goodFrames = 0;
        AACDecoderHelix::begin();
        return (bool)*aac; // oryginał zwraca true także wtedy, gdy dekoder nie dostał pamięci
    }

  private:
    GuardedAac* g = nullptr;
    uint32_t resets = 0, logMs = 0;
};

} // namespace pico_audio

// PICO: W13 – flagi -Wl,--wrap=helix_malloc,--wrap=helix_free (platformio.ini) kierują przydziały dekodera MP3 do DecoderArena.
// Bez flag MP3 bierze pamięć ze sterty jak dotąd.
extern "C" void* __wrap_helix_malloc(int size) {
    return pico_audio::DecoderArena::alloc((size_t)size);
}
extern "C" void __wrap_helix_free(void* ptr) {
    if (ptr && !pico_audio::DecoderArena::contains(ptr)) { free(ptr); }
}

namespace pico_audio {

struct Pipeline {
    Audio* owner;
    SemaphoreHandle_t mux;
    TaskHandle_t task = nullptr;
    int espCore = 0; // ESP core 0 -> Pico rdzeń 1 (YO_CORE_MAP)

    I2S i2s{OUTPUT}; // bezpośrednio I2S z arduino-pico (zapis blokowy, flaga niedopełnienia)
    StereoTool tool;
    Equalizer3Bands eq{tool};
    ConfigEqualizer3Bands eqCfg;
    VolumeStream vol{eq};
    SafeMP3Decoder mp3; // PICO: W13
    SafeAACDecoder aac; // PICO: W13
    EncodedAudioStream enc{&vol, &mp3};
    File file;
    // WORKAROUND(W9): patrz projekt.md, „WAŻNE: obejścia do usunięcia”.
    // Własne kopiowanie zamiast StreamCopy: StreamCopy czyta przez Stream* i na tej platformie (bez
    // USE_STREAM_READ_OVERRIDE) Stream::readBytes nie jest wirtualne – plik był czytany bajt po bajcie przez File::read().
    uint8_t copyBuf[COPY_BUFFER];

    // Jedna porcja: blokowy odczyt z pliku -> dekoder -> ... -> I2S. Zwraca liczbę przeczytanych bajtów.
    size_t copyOnce() {
        int avail = file.available();
        if (avail <= 0) { return 0; }
        setPhase(PH_FS_READ);
        size_t r = file.read(copyBuf, min((size_t)avail, sizeof(copyBuf)));
        setPhase(PH_COPY);
        if (r > 0) { enc.write(copyBuf, r); }
        return r;
    }

    // ----- strumień (connecttohost) -----
    bool isStream = false;
    ByteRing ring;
    volatile bool prebuffering = true;
    volatile uint32_t streamUnderflows = 0, reconnects = 0, netBytes = 0;
    volatile uint32_t netBusyUs = 0; // czas w available()/readBytes() strumienia (TCP + TLS), narastająco
    volatile uint64_t inBytes = 0; // bajty podane do dekodera (bitrate AAC)
#if PICO_AUDIO_STREAMS
    PicoICYStream icy;
#endif
    TaskHandle_t netTask = nullptr;
#if PICO_AUDIO_STREAMS && AUDIO_TLS_MFL > 0
    // Własne klienty (zamiast tworzonych w URLStream) tylko dla eksperymentu MFL. Test 07b: z własnym
    // WiFiClientSecure (obiekt tworzony już przy konstrukcji Audio, przed startem systemu) Radio Paradise po HTTPS
    // nie działało; klienty tworzone przez URLStream działają.
    WiFiClient plainClient;
    WiFiClientSecure secClient;
#endif
    volatile const char* netPhase = "start"; // co robi zadanie sieci (diagnostyka zawieszeń)
    volatile uint32_t netPhaseMs = 0;
    void setNetPhase(const char* ph) {
        netPhase = ph;
        netPhaseMs = millis();
    }
    volatile int tlsMfl = -1;
    int lastHttpStatus = 0; // ostatni kod HTTP (<= 0: błąd połączenia / DNS)    // -1 nie HTTPS, 0 serwer bez MFL, >0 wynegocjowany rozmiar rekordu
    volatile uint32_t netReadCalls = 0, netAvailCalls = 0, netMaxCallUs = 0;
    volatile uint32_t quickAcks = 0; // wymuszone natychmiastowe ACK (AUDIO_TCP_QUICKACK)
    // diagnostyka odstępów między porcjami danych i stanu TCP/Wi-Fi (od poprzedniego odczytu statystyk)
    volatile uint32_t gapSumUs = 0, gapCnt = 0, gapMaxUs = 0, lastDataUs = 0;
    volatile uint32_t tcpMinWnd = 0xFFFFFFFF, tcpSa = 0;
    volatile int wifiPm = -1;
    uint32_t lastQuickAckUs = 0;
    enum NetCmd : uint8_t { NC_NONE, NC_CONNECT, NC_STOP };
    volatile NetCmd netCmd = NC_NONE;
    // Numery poleceń: odpowiedź zadania sieci dotyczy dokładnie tego polecenia, na które czeka wywołujący.
    // Test 11b: connecttohost czekał 34 s, po przekroczeniu czasu zadanie sieci łączyło dalej w tle, a następne
    // polecenie (nadpisane netCmd) mogło zginąć.
    volatile uint32_t cmdSeq = 0, doneSeq = 0, cancelSeq = 0;
    bool superseded(uint32_t seq) { return cmdSeq != seq || cancelSeq == seq; } // nowsze polecenie albo anulowanie
    SemaphoreHandle_t netDone = nullptr;
    volatile bool netResult = false;
    volatile bool streamOn = false; // zadanie sieci czyta strumień
    String reqUrl, reqUser, reqPwd, streamUrl;
    uint16_t timeoutMs = 5000, timeoutSslMs = 8000;
    uint32_t lastDataMs = 0;

    // Jedna porcja strumienia: bufor pierścieniowy -> dekoder -> ... -> I2S
    size_t copyOnceStream() {
        size_t f = ring.filled();
        if (prebuffering) {
            if (f < (size_t)AUDIO_STREAM_PREBUFFER && f < ring.size / 2) { return 0; }
            prebuffering = false;
            underflowIgnoreUntil = millis() + 500;
        }
        if (f == 0) {
            prebuffering = true; // bufor pusty: zbieramy dane od nowa (przerwa w dźwięku)
            streamUnderflows++;
            return 0;
        }
        uint8_t* src;
        size_t n = min(ring.readSpan(src), (size_t)COPY_BUFFER);
        setPhase(PH_COPY);
        enc.write(src, n);
        ring.commitRead(n);
        inBytes += n;
        return n;
    }

    int pinBck = -1, pinWs = -1, pinData = -1, pinMck = -1;
    bool i2sStarted = false, eqActive = false;
    uint32_t i2sRate = 0;
    volatile uint32_t copyUs = 0; // czas w copy(): odczyt pliku + dekodowanie + DSP + zapis I2S + czekanie
    volatile uint32_t copyCalls = 0;
    volatile uint32_t underflowIgnoreUntil = 0; // millis(): koniec okna bez liczenia niedopełnień (start, wznowienie)
    volatile bool running = false, paused = false;
    uint8_t volumeSteps = 21, volume = 0;
    float balance = 0;
    AudioInfo lastInfo;
    bool infoApplied = false; // PICO: parametry bieżącej stacji / pliku już przekazane do potoku i I2S (checkInfo)
    uint32_t bitRate = 0, fileSize = 0;
    uint64_t bytesAtStart = 0;
    bool bitrateReported = false;
    uint32_t lastBitrateUpdate = 0;
    const char* codecName = "NONE";
    String path;

    // Zdarzenia dla yoRadio (audio_info_callback) z zadań audio i sieci idą do kolejki i są wywoływane w zadaniu,
    // które woła API (Audio::loop() z Player::loop(), czekanie w connecttohost/stopSong) – jak w ESP32-audioI2S,
    // gdzie callbacki idą z audio.loop() w zadaniu loop(). Test 11b: callback z zadania sieci -> config.setTitle()
    // -> netserver.loop() równolegle z loop(); ESPAsyncWebServer na RP2040 nie ma muteksów -> zawieszenie Pico.
    struct InfoEvt {
        uint8_t e;
        char msg[256];
    };
    static const uint32_t INFO_QLEN = 16;
    InfoEvt infoQ[INFO_QLEN];
    volatile uint32_t infoHead = 0, infoTail = 0, infoDropped = 0;
    volatile bool infoDispatching = false;

    void pushInfo(uint8_t e, const char* msg) {
        taskENTER_CRITICAL();
        if (infoHead - infoTail >= INFO_QLEN) {
            infoDropped++;
        } else {
            InfoEvt& ev = infoQ[infoHead % INFO_QLEN];
            ev.e = e;
            strlcpy(ev.msg, msg ? msg : "", sizeof(ev.msg));
            infoHead++;
        }
        taskEXIT_CRITICAL();
    }

    bool popInfo(InfoEvt& out) {
        bool got = false;
        taskENTER_CRITICAL();
        if (infoTail != infoHead) {
            out = infoQ[infoTail % INFO_QLEN];
            infoTail++;
            got = true;
        }
        taskEXIT_CRITICAL();
        return got;
    }

    explicit Pipeline(Audio* a) : owner(a) {
        mux = xSemaphoreCreateRecursiveMutex();
        tool.setOutput(i2s);
        eqCfg.channels = 2;
        eqCfg.sample_rate = 44100;
        eqCfg.bits_per_sample = 16;
    }

    void lock() { xSemaphoreTakeRecursive(mux, portMAX_DELAY); }
    void unlock() { xSemaphoreGiveRecursive(mux); }

    void applyVolume() {
        float f = volumeSteps ? (float)volume / volumeSteps : 0.0f;
        vol.setVolume(f * f); // krzywa kwadratowa (głośność odczuwana w przybliżeniu liniowo)
    }

    void applyBalance() {
        float b = constrain(balance, -16.0f, 16.0f);
        tool.gainL = b > 0 ? powf(10.0f, -b / 20.0f) : 1.0f;
        tool.gainR = b < 0 ? powf(10.0f, b / 20.0f) : 1.0f;
    }

    bool startI2S(AudioInfo info) {
        if (pinBck < 0 || pinData < 0) { return false; }
        if (i2sStarted) {
            i2s.end();
            i2sStarted = false;
        }
        // arduino-pico: LRCLK = BCLK + 1 (setBCLK ustawia niższy pin pary). Odwrotna kolejność: setSwapClocks().
        bool ok = true;
        if (pinWs == pinBck + 1) {
            ok &= i2s.setBCLK(pinBck);
        } else if (pinWs == pinBck - 1) {
            ok &= i2s.setBCLK(pinWs) && i2s.swapClocks();
        } else {
            ok = false;
        }
        ok &= i2s.setDATA(pinData);
        ok &= i2s.setBitsPerSample(16);
        ok &= i2s.setBuffers(I2S_BUFFER_COUNT_CFG, I2S_BUFFER_WORDS_CFG);
        if (!ok) { return false; }
        i2sStarted = i2s.begin(info.sample_rate ? info.sample_rate : 44100);
        i2sRate = info.sample_rate;
        uint32_t framesPerSec = info.sample_rate ? info.sample_rate : 44100;
        tool.bufferedUs = (uint32_t)((uint64_t)I2S_BUFFER_COUNT_CFG * I2S_BUFFER_WORDS_CFG * 1000000ULL / framesPerSec);
        return i2sStarted;
    }

    // PICO: zmiana częstotliwości (44,1 <-> 48 kHz) samym dzielnikiem zegara. i2s.end()/begin() zwalniało i przydzielało
    // od nowa 4 bufory po 16 KB, co dzieliło stertę na kawałki.
    void setI2SRate(uint32_t rate) {
        i2s.setFrequency((int)rate);
        i2sRate = rate;
        tool.bufferedUs = (uint32_t)((uint64_t)I2S_BUFFER_COUNT_CFG * I2S_BUFFER_WORDS_CFG * 1000000ULL / rate);
    }

    // Korektor pomijany, gdy barwa jest płaska (oszczędność CPU)
    void routeEq() {
        bool flat = fabsf(eqCfg.gain_low - 1.0f) < 0.01f && fabsf(eqCfg.gain_medium - 1.0f) < 0.01f && fabsf(eqCfg.gain_high - 1.0f) < 0.01f;
        if (flat) {
            vol.setOutput(tool);
        } else {
            vol.setOutput(eq);
        }
        eqActive = !flat;
    }

    // Zmiana parametrów strumienia (częstotliwość, kanały) wykryta po pierwszej ramce dekodera.
    void checkInfo() {
        AudioInfo info = enc.decoder().audioInfo();
        if (info.sample_rate == 0 || info.channels == 0) { return; }
        // PICO (2026-12-23): pierwsza zdekodowana ramka stacji zawsze ustawia potok i I2S. AudioInfo() to domyślnie 44100/2/16,
        // więc samo porównanie z lastInfo pomijało stację 44,1 kHz stereo i po stacji 48 kHz I2S zostawało na 48 kHz.
        if ((!infoApplied && tool.samplesOut > 0) || !(info == lastInfo)) {
            infoApplied = tool.samplesOut > 0;
            lastInfo = info;
            vol.setAudioInfo(info);
            eqCfg.copyFrom(info);
            eq.begin(eqCfg);
            tool.setAudioInfo(info);
            if (!i2sStarted) {
                startI2S(info);
            } else if (i2sRate != info.sample_rate) {
                setI2SRate(info.sample_rate);
            } // kanały: StereoTool zawsze daje stereo
            char m[64];
            snprintf(m, sizeof(m), "SampleRate=%lu Channels=%u BitsPerSample=%u", (unsigned long)info.sample_rate, info.channels,
                     info.bits_per_sample);
            owner->sendInfo(Audio::evt_info, m);
        }
        if (bitrateReported && !isStream && &enc.decoder() == &aac && tool.samplesOut > 0 && info.sample_rate &&
            millis() - lastBitrateUpdate > 2000) {
            // AAC ADTS: średni bitrate z dotychczasowego przepływu (dokładniejsza długość pliku)
            lastBitrateUpdate = millis();
            uint64_t bytes = isStream ? inBytes : (uint64_t)file.position() - bytesAtStart;
            uint32_t br = (uint32_t)(bytes * 8ULL * info.sample_rate / tool.samplesOut);
            if (br) { bitRate = br; }
        }
        if (!bitrateReported) {
            uint32_t br = 0;
            if (&enc.decoder() == &mp3) {
                br = (uint32_t)mp3.audioInfoEx().bitrate;
            } else {
                br = (uint32_t)aac.audioInfoEx().bitRate;
            }
            if (br == 0 && tool.samplesOut > 44100 && info.sample_rate) { // AAC ADTS: bitrate z przepływu danych
                uint64_t bytes = isStream ? inBytes : (uint64_t)file.position() - bytesAtStart;
                br = (uint32_t)(bytes * 8ULL * info.sample_rate / tool.samplesOut);
            }
            if (br) {
                bitRate = br;
                bitrateReported = true;
                char m[16];
                snprintf(m, sizeof(m), "%lu", (unsigned long)br);
                owner->sendInfo(Audio::evt_bitrate, m);
            }
        }
    }

    bool startDecoder() {
        enc.begin();
        if (enc.decoder()) { return true; }
        enc.end();
        picoSerial.printf("[pico_audio] dekoder %s nie wystartował – stacja zatrzymana\n", codecName);
        owner->sendInfo(Audio::evt_log, "dekoder nie wystartował");
        return false;
    }

    void finish(bool eof) {
        running = false;
        paused = false;
        enc.end();
        if (file) { file.close(); }
        tool.peakL = tool.peakR = 0;
        if (eof) { owner->sendInfo(Audio::evt_eof, path.c_str()); }
    }

    static void taskFn(void* arg) {
        Pipeline* p = (Pipeline*)arg;
        for (;;) {
            if (!p->running || p->paused) { // pauza / stop: tylko czekanie, bez żadnej innej synchronizacji
                setPhase(PH_IDLE);
                p->tool.resetGapTimer();
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }
            bool worked = false;
            setPhase(PH_LOCK);
            p->lock();
            if (p->running && !p->paused) {
                p->tool.abortWrite = false;
                setPhase(PH_COPY);
                uint32_t t0 = micros();
                size_t n = p->isStream ? p->copyOnceStream() : p->copyOnce();
                p->copyUs += micros() - t0;
                p->copyCalls++;
                // flaga z arduino-pico (kasowana przy odczycie); po wznowieniu/starcie bufor I2S jest pusty z założenia,
                // więc przez pierwsze 500 ms niedopełnień nie liczymy
                if (p->i2s.getUnderflow() && (int32_t)(millis() - p->underflowIgnoreUntil) >= 0) { p->tool.underruns++; }
                setPhase(PH_INFO);
                if (n > 0) {
                    worked = true;
                    p->checkInfo();
                } else if (!p->isStream && !p->file.available()) {
                    p->finish(true);
                }
            }
            p->unlock();
            if (!worked) {
                setPhase(PH_IDLE);
                p->tool.resetGapTimer();
                vTaskDelay(pdMS_TO_TICKS(5));
            }
        }
    }

    void ensureTask() {
        if (task) { return; }
        // ESP core 0 -> Pico rdzeń 1 (YO_CORE_MAP), priorytet najwyższy wśród zadań yoRadio
        xTaskCreatePinnedToCore(taskFn, "audio", 16 * 1024, this, 5, &task, espCore);
    }

#if PICO_AUDIO_STREAMS
    // ===================== strumienie =====================
    // Zadanie sieci „audionet”: łączenie (HTTP/HTTPS, przekierowania, playlisty), odczyt strumienia z metadanymi ICY
    // do bufora pierścieniowego, ponowne łączenie po zerwaniu. Wszystkie wywołania ICYStream/TLS w jednym zadaniu
    // (duży stos dla BearSSL). Rdzeń jak zadanie audio, priorytet o 1 niższy.
    static Pipeline* icyOwner;

    static void icyCallback(MetaDataType type, const char* str, int len) {
        Pipeline* p = icyOwner;
        if (!p || !str) { return; }
        char buf[256];
        int n = min(len, (int)sizeof(buf) - 1);
        if (n < 0) { n = 0; }
        memcpy(buf, str, n);
        buf[n] = 0;
        switch (type) {
            case Title: p->owner->sendInfo(Audio::evt_streamtitle, buf); break;
            case Name: p->owner->sendInfo(Audio::evt_name, buf); break;
            case Description: p->owner->sendInfo(Audio::evt_icydescription, buf); break;
            default: break;
        }
    }

    static bool endsWithI(const String& s, const char* suffix) {
        String l = s;
        l.toLowerCase();
        int q = l.indexOf('?');
        if (q >= 0) { l = l.substring(0, q); }
        return l.endsWith(suffix);
    }

    static bool isPlaylist(const String& url, const char* ctype) {
        String c = ctype ? ctype : "";
        c.toLowerCase();
        return endsWithI(url, ".m3u") || endsWithI(url, ".pls") || endsWithI(url, ".asx") || c.indexOf("mpegurl") >= 0 ||
               c.indexOf("scpls") >= 0 || c.indexOf("x-ms-asf") >= 0 || c.indexOf("x-ms-asx") >= 0 || c.indexOf("pls+xml") >= 0;
    }

    // Pierwszy adres strumienia z treści playlisty (.m3u / .pls / .asx). Pusty = brak.
    static String parsePlaylist(const String& body) {
        String lower = body;
        lower.toLowerCase();
        int a = lower.indexOf("href=\""); // .asx
        if (a >= 0) {
            int b = body.indexOf('"', a + 6);
            if (b > a) { return body.substring(a + 6, b); }
        }
        int pos = 0;
        while (pos < (int)body.length()) {
            int e = body.indexOf('\n', pos);
            if (e < 0) { e = body.length(); }
            String line = body.substring(pos, e);
            line.trim();
            pos = e + 1;
            String l = line;
            l.toLowerCase();
            if (l.startsWith("file") && l.indexOf('=') > 0) { // .pls: File1=http://...
                String u = line.substring(line.indexOf('=') + 1);
                u.trim();
                if (u.startsWith("http")) { return u; }
            } else if (l.startsWith("http://") || l.startsWith("https://")) { // .m3u
                return line;
            }
        }
        return String();
    }

    static String base64(const String& in) {
        static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        String out;
        int i = 0, n = in.length();
        while (i < n) {
            uint32_t v = (uint8_t)in[i] << 16;
            if (i + 1 < n) { v |= (uint8_t)in[i + 1] << 8; }
            if (i + 2 < n) { v |= (uint8_t)in[i + 2]; }
            out += tbl[(v >> 18) & 63];
            out += tbl[(v >> 12) & 63];
            out += (i + 1 < n) ? tbl[(v >> 6) & 63] : '=';
            out += (i + 2 < n) ? tbl[v & 63] : '=';
            i += 3;
        }
        return out;
    }

    bool beginHttp(const String& url) {
        icy.end();
        // URLStream::end() zamyka klienta tylko po udanym żądaniu (active). Po błędzie (np. Radio ZET: HTTPS 503)
        // połączenie TLS zostawało otwarte, a następne żądanie do tego hosta szło przez nie („already connected”).
        // Test 11b: trzeci wybór Radio ZET -> zawieszenie Pico. Zamykamy klienta zawsze.
        icy.httpRequest().stop();
        bool secure = url.startsWith("https");
        icy.setTimeout(secure ? timeoutSslMs : timeoutMs);
#if AUDIO_TLS_MFL > 0
        if (secure) {
            setNetPhase("TLS: stop poprzedniego");
            secClient.stop();
            secClient.setInsecure(); // jak ESP32-audioI2S / URLStream: bez weryfikacji certyfikatu
            secClient.setTimeout(timeoutSslMs);
            int bufIn = 16384;
            tlsMfl = 0;
            Url u(url.c_str());
            uint32_t t0 = millis();
            setNetPhase("TLS: próba MFL");
            bool mfl = WiFiClientSecure::probeMaxFragmentLength(u.host(), (uint16_t)u.port(), AUDIO_TLS_MFL);
            char m[96];
            snprintf(m, sizeof(m), "TLS MFL %d: %s (%lu ms)", AUDIO_TLS_MFL, mfl ? "serwer obsługuje" : "brak", (unsigned long)(millis() - t0));
            owner->sendInfo(Audio::evt_log, m);
            if (mfl) { bufIn = AUDIO_TLS_MFL; }
            secClient.setBufferSizes(bufIn, 512);
            icy.setClient(secClient);
        } else {
            tlsMfl = -1;
            icy.setClient(plainClient);
        }
#else
        tlsMfl = secure ? 0 : -1; // klienty tworzy URLStream (HTTPS: setInsecure, rekordy 16 KB)
#endif
        if (reqUser.length()) {
            String auth = "Basic " + base64(reqUser + ":" + reqPwd);
            icy.addRequestHeader("Authorization", auth.c_str());
        }
        // Bez User-Agent część serwerów (np. SomaFM) odpowiada 403
        icy.httpRequest().setAgent("yoRadio-Pico/1.0");
        icyOwner = this;
        icy.setMetadataCallback(icyCallback);
        setNetPhase(secure ? "HTTPS: łączenie (TLS + żądanie)" : "HTTP: łączenie");
        bool ok = icy.begin(url.c_str());
        setNetPhase("po łączeniu");
#if AUDIO_TLS_MFL > 0
        if (ok && secure) { tlsMfl = secClient.getMFLNStatus() ? AUDIO_TLS_MFL : 0; }
#endif
        lastHttpStatus = ok ? 200 : icy.httpRequest().reply().statusCode();
        if (!ok) {
            icy.httpRequest().stop(); // jak wyżej: nie zostawiamy otwartego połączenia po błędzie
            char m[96];
            snprintf(m, sizeof(m), "HTTP error %d: %.60s", lastHttpStatus, url.c_str());
            owner->sendInfo(Audio::evt_log, m);
        }
        return ok;
    }

    // Treść playlisty (do 4 KB, czekanie do 3 s)
    // Koniec: Content-Length, zamknięcie połączenia albo 1 s bez danych (serwery z keep-alive nie zamykają połączenia;
    // test 07b: czekanie 3 s wydłużało łączenie przez playlistę).
    String readBody() {
        String body;
        uint8_t tmp[256];
        int len = icy.contentLength();
        uint32_t t0 = millis();
        uint32_t idle = 3000; // do pierwszych danych
        while (body.length() < 4096 && millis() - t0 < idle) {
            if (len > 0 && (int)body.length() >= len) { break; }
            int av = icy.available();
            if (av > 0) {
                size_t r = icy.readBytes(tmp, min((size_t)av, sizeof(tmp)));
                for (size_t i = 0; i < r; i++) { body += (char)tmp[i]; }
                t0 = millis();
                idle = 1000;
            } else if (!icy.connected()) {
                break;
            } else {
                vTaskDelay(pdMS_TO_TICKS(10));
            }
        }
        return body;
    }

    // Pierwsze bajty strumienia do bufora (do rozpoznania formatu, gdy Content-Type nic nie mówi)
    void prefill(size_t want) {
        uint32_t t0 = millis();
        while (ring.filled() < want && millis() - t0 < (uint32_t)timeoutSslMs) {
            uint8_t* dst;
            size_t n = min(ring.writeSpan(dst), want - ring.filled());
            int av = icy.available();
            if (av > 0 && n > 0) {
                size_t r = icy.readBytes(dst, min(n, (size_t)av));
                ring.commitWrite(r);
                netBytes += r;
            } else {
                vTaskDelay(pdMS_TO_TICKS(5));
            }
        }
    }

    // Rozpoznanie po synchronizacji ramki: ADTS (AAC) albo MPEG audio / ID3 (MP3)
    bool sniffAac() {
        size_t f = ring.filled();
        if (f >= 3 && ring.peek(0) == 'I' && ring.peek(1) == 'D' && ring.peek(2) == '3') { return false; }
        for (size_t i = 0; i + 1 < f; i++) {
            if (ring.peek(i) != 0xFF) { continue; }
            uint8_t b1 = ring.peek(i + 1);
            if ((b1 & 0xF6) == 0xF0) { return true; }                           // ADTS: warstwa 00
            if ((b1 & 0xE0) == 0xE0 && ((b1 >> 1) & 3) != 0) { return false; } // MPEG warstwa I–III
        }
        return false;
    }

    bool doConnect(uint32_t seq) {
        icy.end();
        streamOn = false;
        String url = reqUrl;
        url.trim();
        String ctype;
        for (int depth = 0;; depth++) {
            if (superseded(seq)) {
                icy.end();
                return false;
            }
            if (depth > 3) {
                owner->sendInfo(Audio::evt_log, "playlista: za dużo poziomów");
                return false;
            }
            if (endsWithI(url, ".m3u8")) {
                owner->sendInfo(Audio::evt_log, "HLS (.m3u8) nieobsługiwany w tej wersji");
                return false;
            }
            setNetPhase("łączenie: żądanie HTTP");
            if (!beginHttp(url)) {
                // Błąd połączenia (nie odpowiedź serwera), np. pierwsze łączenie zaraz po starcie Wi-Fi (test 08:
                // „HTTP error -1” przy pierwszej stacji): jedna ponowna próba po 500 ms.
                if (lastHttpStatus > 0) { return false; }
                vTaskDelay(pdMS_TO_TICKS(500));
                owner->sendInfo(Audio::evt_log, "ponowna próba połączenia");
                if (!beginHttp(url)) { return false; }
            }
            setNetPhase("łączenie: nagłówki odpowiedzi");
            const char* ct = icy.getReplyHeader("Content-Type");
            ctype = ct ? ct : "";
            if (!isPlaylist(url, ctype.c_str())) { break; }
            setNetPhase("łączenie: treść playlisty");
            String body = readBody();
            icy.end();
            if (body.indexOf("#EXT-X-") >= 0) {
                owner->sendInfo(Audio::evt_log, "HLS (.m3u8) nieobsługiwany w tej wersji");
                return false;
            }
            String next = parsePlaylist(body);
            if (next.length() == 0) {
                owner->sendInfo(Audio::evt_log, "playlista: brak adresu strumienia");
                return false;
            }
            char m[96];
            snprintf(m, sizeof(m), "playlist -> %.80s", next.c_str());
            owner->sendInfo(Audio::evt_info, m);
            url = next;
        }
        streamUrl = url;
        setNetPhase("łączenie: odczyt trybu Wi-Fi");
        uint32_t pm = 0;
        // diagnostyka: oszczędzanie energii CYW43. Wywołanie sterownika CYW43 tylko w zadaniu lwIP (lwip_callback):
        // 2026-12-01 bezpośrednie wywołanie z zadania sieci audio zawiesiło sterownik Wi-Fi (hangmon: „odczyt trybu Wi-Fi”).
        int pmr = -1;
        lwip_callback([&]() { pmr = cyw43_wifi_get_pm(&cyw43_state, &pm); });
        wifiPm = pmr == 0 ? (int32_t)pm : -1;

        // Wybór dekodera: Content-Type, potem rozszerzenie, potem pierwsze bajty
        ring.reset();
        String c = ctype;
        c.toLowerCase();
        bool aacStream;
        if (c.indexOf("aac") >= 0 || c.indexOf("mp4a") >= 0) {
            aacStream = true;
        } else if (c.indexOf("mpeg") >= 0 || c.indexOf("mp3") >= 0) {
            aacStream = false;
        } else if (endsWithI(url, ".aac")) {
            aacStream = true;
        } else {
            setNetPhase("łączenie: pierwsze bajty (rozpoznanie formatu)");
            prefill(1024);
            aacStream = sniffAac();
        }

        if (superseded(seq)) { // wywołujący już nie czeka (limit czasu) albo przyszło nowe polecenie
            icy.end();
            owner->sendInfo(Audio::evt_log, "connecttohost: przerwane (limit czasu albo nowe polecenie)");
            return false;
        }
        setNetPhase("łączenie: muteks potoku");
        lock();
        setNetPhase("łączenie: start dekodera");
        isStream = true;
        path = url;
        codecName = aacStream ? "AAC" : "MPEG-1 Layer III";
        fileSize = 0;
        bitRate = 0;
        bitrateReported = false;
        inBytes = 0;
        lastInfo = AudioInfo();
        infoApplied = false;
        tool.samplesOut = 0;
        tool.peakL = tool.peakR = 0;
        enc.setDecoder(aacStream ? (AudioDecoder*)&aac : (AudioDecoder*)&mp3);
        if (!startDecoder()) { // PICO: W13
            unlock();
            icy.end();
            return false;
        }
        applyVolume();
        applyBalance();
        prebuffering = true;
        i2s.getUnderflow();
        underflowIgnoreUntil = millis() + 500;
        paused = false;
        running = true;
        tool.resetGapTimer();
        ensureTask();
        unlock();

        owner->sendInfo(Audio::evt_info, codecName); // yoRadio rozpoznaje format po "MPEG-1 Layer III" / "AAC"
        const char* br = icy.getReplyHeader("icy-br");
        if (br && atoi(br) > 0) {
            int kbps = atoi(br);
            bitRate = (uint32_t)kbps * 1000;
            bitrateReported = true;
            char m[16];
            snprintf(m, sizeof(m), "%lu", (unsigned long)bitRate);
            owner->sendInfo(Audio::evt_bitrate, m);
        }
        const char* iu = icy.getReplyHeader("icy-url");
        if (iu && *iu) { owner->sendInfo(Audio::evt_icyurl, iu); }
        if (!icy.metaDataICY().hasMetaData()) { owner->sendInfo(Audio::evt_info, "skip metadata"); }
        owner->sendInfo(Audio::evt_info, "stream ready");
        owner->sendInfo(Audio::evt_lasthost, url.c_str());
        lastDataMs = millis();
        streamOn = true;
        return true;
    }

    void doStop() {
        streamOn = false;
        icy.end();
    }

    // Ponowne łączenie po zerwaniu (zadanie sieci). Dekoder i bufor zostają; odtwarzanie wznawia się po zebraniu danych.
    void doReconnect() {
        reconnects++;
        owner->sendInfo(Audio::evt_log, "stream: brak danych, ponowne łączenie");
        uint32_t backoff = 1000;
        while (streamOn && netCmd == NC_NONE) {
            icy.end();
            if (WiFi.status() == WL_CONNECTED && beginHttp(streamUrl)) {
                owner->sendInfo(Audio::evt_info, "stream: połączono ponownie");
                lastDataMs = millis();
                return;
            }
            // Odmowa serwera (np. Radio Paradise „403 Too many clients connected” przy szybkim przełączaniu stacji):
            // dłuższe odstępy, żeby nie dokładać kolejnych połączeń.
            uint32_t wait = (lastHttpStatus >= 400) ? max(backoff, (uint32_t)10000) : backoff;
            for (uint32_t t = 0; t < wait && streamOn && netCmd == NC_NONE; t += 50) { vTaskDelay(pdMS_TO_TICKS(50)); }
            backoff = min(backoff * 2, (uint32_t)(lastHttpStatus >= 400 ? 30000 : 10000));
        }
    }

    // WORKAROUND(W11): zaległe opóźnione ACK wszystkich połączeń TCP wysyłane od razu (w zadaniu lwIP).
    // Nadawca z algorytmem Nagle'a czeka na ACK przed wysłaniem kolejnego małego segmentu.
    void quickAck() {
        uint32_t now = micros();
#if AUDIO_TCP_QUICKACK
        if (now - lastQuickAckUs < 2000) { return; } // najwyżej co 2 ms
#else
        if (now - lastQuickAckUs < 100000) { return; } // sama diagnostyka TCP: co 100 ms
#endif
        lastQuickAckUs = now;
        uint32_t sent = 0;
        uint32_t minWnd = 0xFFFFFFFF, sa = 0;
        lwip_callback([&sent, &minWnd, &sa]() {
            for (struct tcp_pcb* pcb = tcp_active_pcbs; pcb; pcb = pcb->next) {
                if (pcb->state != ESTABLISHED) { continue; }
                if (pcb->remote_port == 80 || pcb->remote_port == 443) { // diagnostyka połączenia strumienia
                    if (pcb->rcv_ann_wnd < minWnd) { minWnd = pcb->rcv_ann_wnd; }
                    sa = (uint32_t)(pcb->sa > 0 ? pcb->sa : 0);
                }
#if AUDIO_TCP_QUICKACK
                if (pcb->flags & TF_ACK_DELAY) {
                    tcp_ack_now(pcb);
                    tcp_output(pcb);
                    sent++;
                }
#endif
            }
        });
        quickAcks += sent;
        if (minWnd < tcpMinWnd) { tcpMinWnd = minWnd; }
        if (sa) { tcpSa = sa; }
    }

    // Odczyt strumienia do bufora: wszystko, co jest dostępne (do zapełnienia bufora), potem krótka przerwa
    void pump() {
        bool got = false;
        // Najwyżej 16 odczytów, potem vTaskDelay: zadanie sieci ma priorytet wyższy niż loop() na tym samym rdzeniu
        // i nie może go zagłodzić (test 11b: zawieszenie przy szybkim przełączaniu stacji – jedna z hipotez).
        for (int reads = 0; reads < 16; reads++) {
            uint8_t* dst;
            size_t n = ring.writeSpan(dst);
            if (n == 0) { // bufor pełny (np. pauza): to nie jest zerwanie połączenia
                lastDataMs = millis();
                vTaskDelay(pdMS_TO_TICKS(5));
                return;
            }
            uint32_t t0 = micros();
            setNetPhase("odczyt: available()");
            int av = icy.available();
            netAvailCalls++;
            size_t r = 0;
            if (av > 0) {
                setNetPhase("odczyt: readBytes()");
                r = icy.readBytes(dst, min(n, min((size_t)av, (size_t)4096)));
                netReadCalls++;
            }
            uint32_t dt = micros() - t0;
            netBusyUs += dt;
            if (dt > netMaxCallUs) { netMaxCallUs = dt; }
            if (av <= 0) { break; }
            if (r > 0) {
                ring.commitWrite(r);
                netBytes += r;
            } else if (!got) {
                break; // available() > 0, ale nic nie przeczytano (np. same metadane / koniec połączenia): bez kręcenia się
            }
            if (!got) { // pierwsza porcja po przerwie: odstęp od poprzedniej
                uint32_t nowUs = micros();
                if (lastDataUs) {
                    uint32_t g = nowUs - lastDataUs;
                    gapSumUs += g;
                    gapCnt++;
                    if (g > gapMaxUs) { gapMaxUs = g; }
                }
                lastDataUs = nowUs;
            }
            lastDataMs = millis(); // dane przyszły (same metadane ICY też)
            got = true;
            if (netCmd != NC_NONE) { return; }
        }
        quickAck(); // także gdy rekord TLS jeszcze niekompletny (dane czekają w lwIP / BearSSL); + diagnostyka TCP
        if (!got && (millis() - lastDataMs > AUDIO_STREAM_STALL_MS || (!icy.connected() && millis() - lastDataMs > 1000))) {
            doReconnect();
            return;
        }
        setNetPhase("odczyt: czekanie");
        vTaskDelay(1); // 1 ms: silnik TLS pompowany często (available() przetwarza kolejne rekordy)
    }

    static void netTaskFn(void* arg) {
        Pipeline* p = (Pipeline*)arg;
        for (;;) {
            NetCmd cmd = p->netCmd;
            uint32_t seq = p->cmdSeq;
            if (cmd == NC_CONNECT || cmd == NC_STOP) {
                bool result = true;
                if (cmd == NC_CONNECT) {
                    p->setNetPhase("łączenie");
                    result = p->doConnect(seq);
                } else {
                    p->setNetPhase("stop");
                    p->doStop();
                }
                if (p->cmdSeq == seq) { p->netCmd = NC_NONE; } // nie kasujemy nowszego polecenia
                p->netResult = result;
                p->doneSeq = seq;
                xSemaphoreGive(p->netDone);
            } else if (p->streamOn) {
                p->pump();
            } else {
                p->setNetPhase("bezczynność");
                vTaskDelay(pdMS_TO_TICKS(10));
            }
        }
    }

    bool ensureNet() {
        if (!ring.buf && !ring.alloc(AUDIO_STREAM_BUFFER)) { return false; }
        if (!netDone) { netDone = xSemaphoreCreateBinary(); }
        if (!netTask) {
            // stos 4096 słów = 16 KB (TLS/BearSSL potrzebuje dużo stosu)
            xTaskCreateAffinitySet(netTaskFn, "audionet", 4096, this, configMAX_PRIORITIES / 2 + 1, 1u << AUDIO_NET_CORE, &netTask);
        }
        return netTask != nullptr;
    }

    // Polecenie dla zadania sieci i czekanie na wynik
    bool netCommand(NetCmd c, uint32_t timeoutMs) {
        if (!netTask) { return false; }
        uint32_t seq = cmdSeq + 1;
        netCmd = c;
        __dmb();
        cmdSeq = seq;
        uint32_t t0 = millis();
        for (;;) {
            if (doneSeq == seq) {
                owner->flushInfo();
                return c == NC_CONNECT ? netResult : true;
            }
            uint32_t el = millis() - t0;
            if (el >= timeoutMs) { break; }
            xSemaphoreTake(netDone, pdMS_TO_TICKS(min((uint32_t)50, timeoutMs - el)));
            owner->flushInfo(); // zdarzenia z łączenia (nazwa stacji, kodek...) w zadaniu wywołującym
        }
        cancelSeq = seq; // zadanie sieci porzuci to połączenie, zamiast uruchomić je po czasie
        picoSerial.printf("[pico_audio] polecenie %s: przekroczony limit %lu ms, zadanie sieci: „%s” od %lu ms\n",
                      c == NC_CONNECT ? "connecttohost" : "stop", (unsigned long)timeoutMs, (const char*)netPhase,
                      (unsigned long)(millis() - netPhaseMs));
        return false;
    }
#endif
};

#if PICO_AUDIO_STREAMS
Pipeline* Pipeline::icyOwner = nullptr;
#endif
static Pipeline* g_lastPipeline = nullptr; // dla diagnostyki zawieszeń (pico_compat hang_monitor)

} // namespace pico_audio

// Diagnostyka zawieszeń: pico_compat/src/hang_monitor.cpp (-DPICO_HANG_MONITOR=1)
extern "C" const char* picoHangNetPhase() {
    return pico_audio::g_lastPipeline ? (const char*)pico_audio::g_lastPipeline->netPhase : nullptr;
}

extern "C" void picoHangReport(void (*out)(const char* fmt, ...)) {
    pico_audio::Pipeline* p = pico_audio::g_lastPipeline;
    if (!p) { return; }
    static const char* const PHASES[] = {"start", "czeka na muteks", "dekodowanie", "odczyt pliku", "obróbka DSP",
                                         "czeka na I2S", "zapis I2S", "zdarzenia", "bezczynność"};
    uint8_t ph = pico_audio::g_phase;
    out("  pico_audio: zadanie audio „%s” od %lu ms\n", ph < sizeof(PHASES) / sizeof(PHASES[0]) ? PHASES[ph] : "?",
                  (unsigned long)(millis() - pico_audio::g_phaseSinceMs));
#if PICO_AUDIO_STREAMS
    out("  pico_audio: sieć „%s” od %lu ms; polecenie %u nr %lu, wykonane %lu, anulowane %lu; strumień %d, gra %d, "
                  "bufor %u/%u B, kolejka zdarzeń %lu/%lu, w callbacku %d\n",
                  (const char*)p->netPhase, (unsigned long)(millis() - p->netPhaseMs), (unsigned)p->netCmd, (unsigned long)p->cmdSeq,
                  (unsigned long)p->doneSeq, (unsigned long)p->cancelSeq, (int)p->streamOn, (int)p->running, (unsigned)p->ring.filled(),
                  (unsigned)AUDIO_STREAM_BUFFER, (unsigned long)(p->infoHead - p->infoTail), (unsigned long)pico_audio::Pipeline::INFO_QLEN,
                  (int)p->infoDispatching);
#endif
}

// Log obciążenia [usage] (pico_compat, -DSHOW_LOG_USAGE): bufor strumienia, szybkość sieci i przerwy od poprzedniej linii.
// Tylko odczyt liczników – nie wpływa na odtwarzanie.
extern "C" void picoUsageStream(char* buf, size_t len) {
    if (!len) { return; }
    buf[0] = 0;
#if PICO_AUDIO_STREAMS
    pico_audio::Pipeline* p = pico_audio::g_lastPipeline;
    if (!p || !p->isStream || !p->running || !p->ring.size) { return; }
    static uint32_t lastMs = 0, lastBytes = 0, lastEmpty = 0, lastI2s = 0;
    uint32_t now = millis(), bytes = p->netBytes, empty = p->streamUnderflows, i2s = p->tool.underruns;
    uint32_t dt = now - lastMs;
    uint32_t kbps = dt ? (uint32_t)((uint64_t)(bytes - lastBytes) * 8 / dt) : 0;
    snprintf(buf, len, " | bufor %u%%, sieć %lu kb/s, pusty bufor %lux, przerwy I2S %lu, wznowienia %lu",
             (unsigned)(p->ring.filled() * 100 / p->ring.size), (unsigned long)kbps, (unsigned long)(empty - lastEmpty),
             (unsigned long)(i2s - lastI2s), (unsigned long)p->reconnects);
    lastMs = now;
    lastBytes = bytes;
    lastEmpty = empty;
    lastI2s = i2s;
#endif
}

Audio::Audio(uint8_t i2sPort) : _p(new pico_audio::Pipeline(this)) {
    (void)i2sPort;
    pico_audio::g_lastPipeline = _p;
    // Log arduino-audio-tools (LOGW/LOGE z zadania sieci) przez konsolę bez blokowania (serial_compat.h)
    AudioLogger::instance().begin(picoSerial, AudioLogger::instance().level());
}

Audio::~Audio() {
    stopSong();
    if (_p->task) { vTaskDelete(_p->task); }
    delete _p;
}

void Audio::sendInfo(event_t e, const char* msg) {
    if (!audio_info_callback) { return; }
    TaskHandle_t cur = xTaskGetCurrentTaskHandle();
    if (cur && (cur == _p->task || cur == _p->netTask)) { // zadania audio i sieci: przez kolejkę
        _p->pushInfo((uint8_t)e, msg);
        return;
    }
    flushInfo(); // najpierw starsze zdarzenia z kolejki (kolejność)
    msg_t m;
    m.e = e;
    m.msg = msg;
    m.s = msg;
    audio_info_callback(m);
}

void Audio::flushInfo() {
    if (!audio_info_callback || _p->infoDispatching) { return; } // bez zagnieżdżania (callback -> stopSong -> ...)
    _p->infoDispatching = true;
    static pico_audio::Pipeline::InfoEvt ev; // 257 B poza stosem; wywołania tylko z jednego zadania naraz (flaga)
    while (_p->popInfo(ev)) {
        msg_t m;
        m.e = (event_t)ev.e;
        m.msg = ev.msg;
        m.s = ev.msg;
        audio_info_callback(m);
    }
    if (_p->infoDropped) {
        picoSerial.printf("[pico_audio] pominięte zdarzenia (pełna kolejka): %lu\n", (unsigned long)_p->infoDropped);
        _p->infoDropped = 0;
    }
    _p->infoDispatching = false;
}

bool Audio::setPinout(uint8_t BCLK, uint8_t LRC, uint8_t DOUT, int8_t MCLK) {
    _p->lock();
    _p->pinBck = BCLK;
    _p->pinWs = LRC;
    _p->pinData = DOUT;
    _p->pinMck = MCLK; // MCLK nie jest potrzebny dla MAX98357A/PCM5102; arduino-pico I2S obsługuje go osobno
    AudioInfo info(44100, 2, 16);
    bool ok = _p->startI2S(info);
    // Inicjalizacja stopni potoku (wartości zmieniane potem przez setVolume/setTone/…)
    VolumeStreamConfig vc;
    vc.copyFrom(info);
    vc.allow_boost = true; // liniowe sterowanie – krzywa głośności liczona w applyVolume()
    vc.volume = 0;
    _p->vol.begin(vc);
    _p->eqCfg.copyFrom(info);
    _p->eq.begin(_p->eqCfg);
    _p->tool.setAudioInfo(info);
    _p->routeEq();
    _p->applyVolume();
    _p->unlock();
    if (!ok) { sendInfo(evt_log, "I2S: nie można ustawić pinów (wymagane LRC = BCLK+1 albo BCLK-1)"); }
    return ok;
}

void Audio::setConnectionTimeout(uint16_t timeout_ms, uint16_t timeout_ms_ssl) {
    if (timeout_ms) { _p->timeoutMs = timeout_ms; }
    if (timeout_ms_ssl) { _p->timeoutSslMs = timeout_ms_ssl; }
}

void Audio::setAudioTaskCore(uint8_t coreID) {
    _p->espCore = coreID;
}

bool Audio::connecttohost(const char* host, const char* user, const char* pwd) {
#if PICO_AUDIO_STREAMS
    stopSong();
    if (!host || !*host) { return false; }
    if (!_p->ensureNet()) {
        sendInfo(evt_log, "connecttohost: brak pamięci na bufor strumienia");
        return false;
    }
    _p->reqUrl = host;
    if (!_p->reqUrl.startsWith("http")) { _p->reqUrl = "http://" + _p->reqUrl; } // yoRadio podaje też adresy bez schematu
    _p->reqUser = user ? user : "";
    _p->reqPwd = pwd ? pwd : "";
    // limit: łączenie + do 3 poziomów playlist + rozpoznanie formatu
    // Limit całego łączenia (z przekierowaniami i playlistą): 2 x limit SSL + 3 s. Test 11b: 5 x 5,7 s + 5 s = 34 s
    // blokowało zadanie odtwarzacza yoRadio (głośność i inne polecenia czekały).
    return _p->netCommand(pico_audio::Pipeline::NC_CONNECT, 2UL * _p->timeoutSslMs + 3000);
#else
    (void)host;
    (void)user;
    (void)pwd;
    sendInfo(evt_log, "connecttohost: płytka bez Wi-Fi");
    return false;
#endif
}

bool Audio::connecttospeech(const char* speech, const char* lang) {
    (void)speech;
    (void)lang;
    sendInfo(evt_log, "connecttospeech: mowa (Google TTS) nieobsługiwana na Pico");
    return false;
}

bool Audio::connecttoFS(fs::FS& fs, const char* path, int32_t fileStartTime) {
    stopSong();
    String p(path);
    String lower = p;
    lower.toLowerCase();
    AudioDecoder* dec = nullptr;
    const char* codec = nullptr;
    if (lower.endsWith(".mp3")) {
        dec = &_p->mp3;
        codec = "MPEG-1 Layer III";
    } else if (lower.endsWith(".aac")) {
        dec = &_p->aac;
        codec = "AAC";
    } else {
        sendInfo(evt_log, "connecttoFS: nieobsługiwany format (na razie .mp3 i .aac ADTS)");
        return false;
    }
    _p->lock();
    _p->file = fs.open(path, "r");
    if (!_p->file) {
        _p->unlock();
        sendInfo(evt_log, "connecttoFS: nie można otworzyć pliku");
        return false;
    }
    _p->path = p;
    _p->codecName = codec;
    _p->fileSize = _p->file.size();
    _p->bitRate = 0;
    _p->bitrateReported = false;
    _p->bytesAtStart = 0;
    _p->lastInfo = AudioInfo();
    _p->infoApplied = false;
    _p->tool.samplesOut = 0;
    _p->tool.peakL = _p->tool.peakR = 0;
    _p->enc.setDecoder(dec);
    if (!_p->startDecoder()) { // PICO: W13
        if (_p->file) { _p->file.close(); }
        _p->unlock();
        return false;
    }
    _p->applyVolume();
    _p->applyBalance();
    _p->i2s.getUnderflow(); // skasuj flagę z czasu ciszy przed plikiem
    _p->underflowIgnoreUntil = millis() + 500;
    _p->running = true;
    _p->paused = false;
    _p->tool.resetGapTimer();
    _p->ensureTask();
    _p->unlock();

    char m[48];
    sendInfo(evt_info, codec); // yoRadio rozpoznaje format po "MPEG-1 Layer III" / "AAC"
    sendInfo(evt_info, "Audio-Data-Start: 0");
    snprintf(m, sizeof(m), "Audio-Length: %lu", (unsigned long)_p->fileSize);
    sendInfo(evt_info, m);
    sendInfo(evt_info, "stream ready");
    if (fileStartTime > 0) { setAudioPlayTime((uint16_t)fileStartTime); }
    return true;
}

uint32_t Audio::stopSong() {
    _p->tool.abortWrite = true;
#if PICO_AUDIO_STREAMS
    if (_p->isStream) {
        _p->running = false; // zadanie audio przestaje czytać bufor
        // Gdy zadanie sieci jeszcze łączy (np. porzucone połączenie), nie czekamy długo: następne polecenie i tak
        // zaczyna od zamknięcia połączenia (doConnect -> icy.end()).
        _p->netCommand(pico_audio::Pipeline::NC_STOP, (uint32_t)_p->timeoutSslMs + 2000);
    }
#endif
    _p->lock();
    uint32_t pos = _p->file ? _p->file.position() : 0;
    if (_p->running || _p->isStream) { _p->finish(false); }
    _p->isStream = false;
    _p->ring.reset();
    _p->unlock();
    return pos;
}

bool Audio::pauseResume() {
    // Bez muteksu: zadanie audio może właśnie czekać na miejsce w I2S; flaga zatrzymuje podawanie danych.
    // (Błąd etapu 07a: było tu lock() bez unlock() – zadanie audio blokowało się na muteksie na zawsze.)
    bool ok = _p->running;
    if (ok) {
        _p->paused = !_p->paused;
        // Pauza = zadanie audio przestaje wywoływać copy() (bieżąca porcja, maks. kilkadziesiąt ms, dogrywa się do końca).
        // I2S działa dalej i gra ciszę. Przy wznowieniu kasujemy flagę niedopełnienia z czasu pauzy.
        if (!_p->paused) {
            _p->underflowIgnoreUntil = millis() + 500;
            _p->i2s.getUnderflow();
        }
        _p->tool.resetGapTimer();
    }
    return ok;
}

bool Audio::isRunning() {
    return _p->running && !_p->paused;
}

void Audio::loop() {
    flushInfo(); // zdarzenia z zadań audio i sieci -> callback yoRadio w zadaniu loop()
}

void Audio::setVolumeSteps(uint8_t steps) {
    _p->lock();
    _p->volumeSteps = steps ? steps : 1;
    if (_p->volume > _p->volumeSteps) { _p->volume = _p->volumeSteps; }
    _p->applyVolume();
    _p->unlock();
}

uint8_t Audio::getVolumeSteps() {
    return _p->volumeSteps;
}

void Audio::setVolume(uint8_t vol, uint8_t curve) {
    (void)curve; // jak w audioI2S 3.x: parametr nieużywany
    _p->lock();
    uint8_t v = min(vol, _p->volumeSteps);
    if (v != _p->volume) { // diagnostyka (test 11b: „głośność zmienia się sama”): każda zmiana z nazwą zadania
        picoSerial.printf("[pico_audio] głośność %u -> %u / %u (zadanie %s)\n", _p->volume, v, _p->volumeSteps, pcTaskGetName(nullptr));
    }
    _p->volume = v;
    _p->applyVolume();
    _p->unlock();
}

uint8_t Audio::getVolume() {
    return _p->volume;
}

void Audio::setBalance(float balance) {
    picoSerial.printf("[pico_audio] balans %.1f dB (zadanie %s)\n", balance, pcTaskGetName(nullptr));
    _p->balance = balance;
    _p->applyBalance();
}

void Audio::forceMono(bool m) {
    _p->tool.mono = m;
}

void Audio::setTone(float gainLowPass, float gainBandPass, float gainHighPass) {
    picoSerial.printf("[pico_audio] barwa: niskie %.1f, środek %.1f, wysokie %.1f dB (zadanie %s)\n", gainLowPass, gainBandPass, gainHighPass,
                  pcTaskGetName(nullptr));
    _p->lock();
    _p->eqCfg.gain_low = powf(10.0f, gainLowPass / 20.0f);
    _p->eqCfg.gain_medium = powf(10.0f, gainBandPass / 20.0f);
    _p->eqCfg.gain_high = powf(10.0f, gainHighPass / 20.0f);
    _p->routeEq();
    _p->unlock(); // Equalizer3Bands czyta wzmocnienia z konfiguracji na bieżąco
}

void Audio::setMute(bool mute) {
    _p->tool.mute = mute;
}

bool Audio::getMute() {
    return _p->tool.mute;
}

uint16_t Audio::getVUlevel() {
    if (!isRunning()) { return 0; }
    uint8_t l = _p->tool.peakL, r = _p->tool.peakR;
    _p->tool.peakL = (uint8_t)(l * 3 / 4); // opadanie wskazania między odczytami
    _p->tool.peakR = (uint8_t)(r * 3 / 4);
    return ((uint16_t)r << 8) | l;
}

uint32_t Audio::inBufferFilled() {
    if (_p->isStream) { return _p->running ? (uint32_t)_p->ring.filled() : 0; }
    _p->lock();
    uint32_t v = (_p->running && _p->file) ? (uint32_t)min((size_t)_p->file.available(), (size_t)UINT16_MAX * 10) : 0;
    _p->unlock();
    return v;
}

uint32_t Audio::inBufferFree() {
    return getInBufferSize() - inBufferFilled();
}

uint32_t Audio::getInBufferSize() {
    if (_p->isStream) { return (uint32_t)_p->ring.size; }
    return (uint32_t)UINT16_MAX * 10; // jak audioI2S (dla wskaźnika bufora w yoRadio)
}

uint32_t Audio::getFileSize() {
    return _p->fileSize;
}

uint32_t Audio::getSampleRate() {
    return _p->lastInfo.sample_rate;
}

uint8_t Audio::getBitsPerSample() {
    return _p->lastInfo.bits_per_sample;
}

uint8_t Audio::getChannels() {
    return _p->lastInfo.channels;
}

uint32_t Audio::getBitRate() {
    return _p->bitRate;
}

uint32_t Audio::getAudioFileDuration() {
    return _p->bitRate ? (uint32_t)((uint64_t)_p->fileSize * 8 / _p->bitRate) : 0;
}

uint32_t Audio::getAudioCurrentTime() {
    return _p->lastInfo.sample_rate ? (uint32_t)(_p->tool.samplesOut / _p->lastInfo.sample_rate) : 0;
}

uint32_t Audio::getAudioFilePosition() {
    _p->lock();
    uint32_t v = _p->file ? _p->file.position() : 0;
    _p->unlock();
    return v;
}

bool Audio::setAudioFilePosition(uint32_t pos) {
    _p->lock();
    bool ok = _p->running && _p->file && _p->file.seek(pos);
    if (ok && _p->bitRate && _p->lastInfo.sample_rate) { // czas odtwarzania liczony od nowej pozycji
        _p->tool.samplesOut = (uint64_t)pos * 8 * _p->lastInfo.sample_rate / _p->bitRate;
    }
    _p->unlock();
    return ok; // dekoder Helix sam odnajduje następną ramkę
}

bool Audio::setAudioPlayTime(uint16_t sec) {
    if (!_p->bitRate) { return false; }
    return setAudioFilePosition((uint32_t)((uint64_t)sec * _p->bitRate / 8));
}

const char* Audio::getCodecname() {
    return _p->codecName;
}

uint32_t Audio::diagGaps() {
    return _p->tool.gaps;
}
uint32_t Audio::diagMaxGapUs() {
    return _p->tool.maxGapUs;
}
void Audio::diagI2SBuffers(uint32_t& count, uint32_t& frames) {
    count = pico_audio::I2S_BUFFER_COUNT_CFG;
    frames = pico_audio::I2S_BUFFER_WORDS_CFG;
}
uint32_t Audio::diagBufferedUs() {
    return _p->tool.bufferedUs;
}
void Audio::diagState(DiagState& d) {
    d.availableForWrite = _p->i2s.availableForWrite();
    d.pendingBytes = _p->tool.pendingBytes;
    d.paused = _p->paused;
    d.running = _p->running;
    d.fileBytesRead = _p->file ? _p->file.position() : 0;
    d.bytesToI2S = _p->tool.bytesToI2S;
    d.waitUs = _p->tool.waitUs;
    d.copyUs = _p->copyUs;
    d.taskState = _p->task ? (int)eTaskGetState(_p->task) : -1;
    d.phase = pico_audio::g_phase;
    d.phaseMs = millis() - pico_audio::g_phaseSinceMs;
    d.copyCalls = _p->copyCalls;
}
uint32_t Audio::diagI2SBytes() {
    return _p->tool.bytesToI2S;
}
void Audio::diagTiming(uint32_t& copyUs, uint32_t& waitUs, uint32_t& i2sWriteUs, bool& eqActive) {
    copyUs = _p->copyUs;
    waitUs = _p->tool.waitUs;
    i2sWriteUs = _p->tool.writeUs;
    eqActive = _p->eqActive;
}
uint32_t Audio::diagClipped() {
    return _p->tool.clipped;
}
uint32_t Audio::diagUnderruns() {
    return _p->tool.underruns;
}
const char* Audio::buildStamp() {
    return __DATE__ " " __TIME__; // czas kompilacji tego pliku (sprawdzenie, czy wgrana jest bieżąca wersja biblioteki)
}
void Audio::diagStream(StreamStats& st) {
    st.bufferSize = _p->ring.size;
    st.bufferFilled = _p->ring.filled();
    st.prebuffering = _p->prebuffering;
    st.underflows = _p->streamUnderflows;
    st.reconnects = _p->reconnects;
    st.netBytes = _p->netBytes;
    st.url = _p->isStream ? _p->path.c_str() : "";
    st.secure = _p->isStream && _p->path.startsWith("https");
    st.netBusyUs = _p->netBusyUs;
    st.netReadCalls = _p->netReadCalls;
    st.netAvailCalls = _p->netAvailCalls;
    st.netMaxCallUs = _p->netMaxCallUs;
    _p->netMaxCallUs = 0;
    st.tlsMfl = _p->tlsMfl;
    st.quickAcks = _p->quickAcks;
    st.gapAvgMs = _p->gapCnt ? (_p->gapSumUs / _p->gapCnt) / 1000 : 0;
    st.gapMaxMs = _p->gapMaxUs / 1000;
    st.gapCount = _p->gapCnt;
    _p->gapSumUs = _p->gapCnt = _p->gapMaxUs = 0;
    st.tcpMinWnd = _p->tcpMinWnd == 0xFFFFFFFF ? 0 : _p->tcpMinWnd;
    _p->tcpMinWnd = 0xFFFFFFFF;
    st.tcpRttMs = (_p->tcpSa >> 3) * 500; // sa = 8 x RTT w tikach 500 ms (lwIP) – zgrubnie
    st.wifiPm = _p->wifiPm; // odczytane w zadaniu sieci po połączeniu
    st.netPhase = (const char*)_p->netPhase;
    st.netPhaseMs = millis() - _p->netPhaseMs;
    st.netStackFree = _p->netTask ? uxTaskGetStackHighWaterMark(_p->netTask) * sizeof(StackType_t) : 0;
    st.audioStackFree = _p->task ? uxTaskGetStackHighWaterMark(_p->task) * sizeof(StackType_t) : 0;
}
void Audio::diagReset() {
    _p->tool.gaps = 0;
    _p->tool.maxGapUs = 0;
    _p->tool.clipped = 0;
    _p->tool.underruns = 0;
}
