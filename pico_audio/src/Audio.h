// Audio.h – klasa Audio z interfejsem, którego używa yoRadio (Player : public Audio, core/audiohandlers.h),
// zrealizowana na arduino-audio-tools 1.2.6 + arduino-libhelix (ustalenia: projekt.md, analiza_audio_tools.md).
//
// Biblioteka arduino-audio-tools jest ukryta w Audio.cpp (wzorzec pimpl), żeby jej nagłówki i makra
// (np. ps_malloc, LOG*) nie mieszały się z kodem yoRadio.
//
// Etap 07a: odtwarzanie plików (connecttoFS) – MP3 (Helix) i AAC-LC ADTS (Helix), wybór dekodera po rozszerzeniu.
// Etap 07b: strumienie (connecttohost): HTTP/HTTPS, przekierowania, playlisty .m3u/.pls/.asx, metadane ICY,
// bufor pierścieniowy w SRAM (AUDIO_STREAM_BUFFER), ponowne łączenie. Tylko płytki z Wi-Fi (CYW43).
//
// Wątki: dekodowanie w osobnym zadaniu FreeRTOS na Pico rdzeniu 1 (ustalenie z etapu 07: najwyższy priorytet
// wśród zadań yoRadio). Metody publiczne są bezpieczne z innych zadań (muteks).
#pragma once

#include <Arduino.h>
#include <FS.h>

#include <functional>
#include <vector>

namespace pico_audio {
struct Pipeline;
}

class Audio {
  public:
    explicit Audio(uint8_t i2sPort = 0);
    ~Audio();

    // ----- zdarzenia (jak ESP32-audioI2S 3.x) -----
    typedef enum {
        evt_info = 0,
        evt_id3data,
        evt_eof,
        evt_name,
        evt_icydescription,
        evt_streamtitle,
        evt_bitrate,
        evt_icyurl,
        evt_icylogo,
        evt_lasthost,
        evt_image,
        evt_lyrics,
        evt_log
    } event_t;
    typedef struct _msg {
        const char* msg = nullptr;
        const char* s = nullptr;
        event_t e = (event_t)0;
        uint8_t i2s_num = 0;
        int32_t arg1 = 0;
        int32_t arg2 = 0;
        std::vector<uint32_t> vec = {};
    } msg_t;
    inline static std::function<void(msg_t i)> audio_info_callback;

    // ----- konfiguracja -----
    bool setPinout(uint8_t BCLK, uint8_t LRC, uint8_t DOUT, int8_t MCLK = -1);
    void setConnectionTimeout(uint16_t timeout_ms, uint16_t timeout_ms_ssl);
    void setAudioTaskCore(uint8_t coreID); // numer rdzenia w konwencji ESP (mapowany przez YO_CORE_MAP)

    // ----- odtwarzanie -----
    bool connecttohost(const char* host, const char* user = "", const char* pwd = ""); // etap 07b
    bool connecttoFS(fs::FS& fs, const char* path, int32_t fileStartTime = -1);
    // Google TTS (yoRadio clock_tts, CLOCK_TTS_ENABLED) – na razie nieobsługiwane, zwraca false
    bool connecttospeech(const char* speech, const char* lang);
    uint32_t stopSong();
    bool pauseResume();
    bool isRunning();
    void loop(); // dekodowanie działa we własnym zadaniu; loop() przekazuje zdarzenia (audio_info_callback)

    // ----- dźwięk -----
    void setVolumeSteps(uint8_t steps);
    uint8_t getVolumeSteps();
    void setVolume(uint8_t vol, uint8_t curve = 0);
    uint8_t getVolume();
    void setBalance(float balance = 0.0f); // -16..16 dB: < 0 ścisza prawy kanał, > 0 lewy (jak audioI2S)
    void forceMono(bool m);
    void setTone(float gainLowPass, float gainBandPass, float gainHighPass); // dB, ok. -40..+6
    void setMute(bool mute);
    bool getMute();

    // ----- stan -----
    uint16_t getVUlevel(); // (prawy << 8) | lewy, 0..255 – jak audioI2S
    uint32_t inBufferFilled();
    uint32_t inBufferFree();
    uint32_t getInBufferSize();
    uint32_t getFileSize();
    uint32_t getSampleRate();
    uint8_t getBitsPerSample();
    uint8_t getChannels();
    uint32_t getBitRate();
    uint32_t getAudioFileDuration(); // s (MP3/AAC CBR: rozmiar / bitrate)
    uint32_t getAudioCurrentTime();  // s
    uint32_t getAudioFilePosition(); // bajt w pliku
    bool setAudioFilePosition(uint32_t pos);
    bool setAudioPlayTime(uint16_t sec);
    const char* getCodecname();

    // ----- diagnostyka (nie ma w audioI2S; do testów etapu 07) -----
    uint32_t diagGaps();       // liczba przerw w podawaniu danych do I2S dłuższych niż bufor I2S (słyszalne trzaski)
    uint32_t diagMaxGapUs();   // najdłuższa przerwa między zapisami do I2S (us)
    uint32_t diagBufferedUs(); // ile audio mieści bufor I2S (us)
    void diagI2SBuffers(uint32_t& count, uint32_t& frames); // konfiguracja buforów DMA I2S (AUDIO_I2S_BUF_COUNT/FRAMES)
    uint32_t diagClipped();    // próbki na granicy pełnej skali (przesterowanie po głośności/korektorze)
    uint32_t diagUnderruns();  // niedopełnienia bufora I2S zgłoszone przez sterownik arduino-pico
    // Liczniki narastające (us): czas w copy() (całość), czekanie na miejsce w I2S, kopiowanie do bufora I2S.
    // Praca CPU zadania audio = copy - czekanie. Różnice między odczytami / czas = obciążenie rdzenia.
    void diagTiming(uint32_t& copyUs, uint32_t& waitUs, uint32_t& i2sWriteUs, bool& eqActive);
    uint32_t diagI2SBytes(); // bajty przekazane do I2S od startu
    struct DiagState {
        int availableForWrite;  // wolne miejsce w buforach I2S (B)
        uint32_t pendingBytes;  // reszta bieżącej porcji czekająca na miejsce w I2S
        bool paused, running;
        uint32_t fileBytesRead; // pozycja w pliku
        uint32_t bytesToI2S;    // bajty przekazane do I2S od startu
        uint32_t waitUs, copyUs; // liczniki narastające
        int taskState;          // eTaskState zadania audio (0 running, 1 ready, 2 blocked, 3 suspended, 4 deleted)
        uint8_t phase;          // 0 start 1 muteks 2 copy 3 odczyt pliku 4 DSP 5 czekanie I2S 6 zapis I2S 7 info 8 bezczynność
        uint32_t phaseMs;       // jak długo zadanie jest w tej fazie
        uint32_t copyCalls;     // liczba wywołań copy()
    };
    void diagState(DiagState& d);
    struct StreamStats {
        size_t bufferSize, bufferFilled; // bufor strumienia (B)
        bool prebuffering;               // zbieranie danych przed startem / po opróżnieniu
        uint32_t underflows;             // opróżnienia bufora strumienia (przerwy w dźwięku)
        uint32_t reconnects;             // ponowne łączenia po zerwaniu
        uint32_t netBytes;               // bajty odebrane z sieci (bez metadanych ICY)
        const char* url;                 // bieżący adres strumienia (po playlistach)
        bool secure;                     // HTTPS
        uint32_t netBusyUs;              // czas odczytu strumienia (TCP + TLS), narastająco
        uint32_t netReadCalls;           // wywołania readBytes z danymi, narastająco
        uint32_t netAvailCalls;          // wywołania available(), narastająco
        uint32_t netMaxCallUs;           // najdłuższe pojedyncze available()+readBytes od poprzedniego odczytu statystyk
        int tlsMfl;                      // -1 HTTP, 0 TLS z rekordami 16 KB, >0 wynegocjowany MFL
        uint32_t quickAcks;              // wymuszone natychmiastowe ACK TCP, narastająco
        uint32_t gapAvgMs, gapMaxMs, gapCount; // odstępy między porcjami danych z sieci (od poprzedniego odczytu)
        uint32_t tcpMinWnd;              // najmniejsze ogłaszane okno TCP połączenia strumienia (B)
        uint32_t tcpRttMs;               // RTT wg lwIP (zgrubnie, kroki 500 ms)
        int32_t wifiPm;                  // tryb oszczędzania energii CYW43 (cyw43_wifi_get_pm; 0xa11140 = brak oszczędzania)
        const char* netPhase;            // co robi zadanie sieci
        uint32_t netPhaseMs;             // od ilu ms
        uint32_t netStackFree, audioStackFree; // najmniejszy wolny stos zadań (B)
    };
    void diagStream(StreamStats& st);
    static const char* buildStamp(); // czas kompilacji Audio.cpp
    void diagReset();

  private:
    pico_audio::Pipeline* _p;
    void sendInfo(event_t e, const char* msg);
    void flushInfo(); // zdarzenia z kolejki do audio_info_callback (w zadaniu wywołującym)
    friend struct pico_audio::Pipeline;
};
