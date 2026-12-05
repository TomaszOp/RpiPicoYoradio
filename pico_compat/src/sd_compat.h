// sd_compat.h – karta SD w stylu arduino-esp32 (fs::SDFS, VFSImpl) na arduino-pico (SDFS/SdFat), dla sdmanager yoRadio.
//
// Aktywne tylko z -DPICO_COMPAT_SD (wtedy dołącza je pico_compat.h). Bez tej flagi plik jest pusty – projekty bez karty
// (np. YORADIO_PICO2W przed włączeniem SD) nie linkują SdFat.
//
// Co daje (to, czego używa core/sdmanager.cpp yoRadio):
//   - VFSImpl: implementacja systemu plików (SdFat) z blokadą – „SDManager sdman(FSImplPtr(new VFSImpl()))”,
//   - fs::SDFS: begin(cs, spi, freq), end(), cardType(), cardSize(), sectorSize(), numSectors(), readRAW(),
//     open(path, mode, create) jak w arduino-esp32 (create = utworzenie brakujących folderów),
//   - pliki i foldery z blokadą: każda operacja na karcie (odczyt pliku w zadaniu audio, lista folderu, sprawdzanie
//     obecności karty odczytem sektora w loop()) trzyma jeden rekurencyjny muteks – SdFat nie jest bezpieczny dla
//     dwóch zadań naraz,
//   - picoGetNextFileName(dir, &isDir): odpowiednik File::getNextFileName() z arduino-esp32 3.x (tej metody nie ma
//     w File arduino-pico) – w sdmanager.cpp wymaga zmiany jednej linii (oznaczonej PICO).
//   - nagłówki ESP32 sd_diskio.h, vfs_api.h, diskio_impl.h (sdmanager.cpp je dołącza) – tylko dołączają ten plik.
//
// Magistrala: z -DPICO_SD_SPI1 begin() używa SPI1 na pinach PICO_SD_SCK/MOSI/MISO (domyślnie GP10/11/12)
// niezależnie od obiektu SPI podanego przez yoRadio (sdmanager podaje SPI = SPI0 ekranu).
// Wyjęcie karty: end() zamyka SdFat; ponowne begin() inicjuje kartę od nowa (test 13: bez end() pętla
// „wyjęta/włożona”).
#pragma once

#if defined(PICO_COMPAT_SD) && PICO_COMPAT_SD

#include <Arduino.h>
#include <FS.h>
#include <FSImpl.h>
#include <SDFS.h>
#include <SPI.h>
// SD.h z arduino-pico odwołuje się do globalnego obiektu SDFS bez kwalifikacji; po zadeklarowaniu klasy fs::SDFS
// (niżej) byłoby to niejednoznaczne. Dołączamy go więc tutaj, PRZED fs::SDFS – późniejsze #include <SD.h>
// (np. w sdmanager.h yoRadio) nic już nie robi.
#include <SD.h>

#ifndef PICO_SD_SCK
#define PICO_SD_SCK 10
#endif
#ifndef PICO_SD_MOSI
#define PICO_SD_MOSI 11
#endif
#ifndef PICO_SD_MISO
#define PICO_SD_MISO 12
#endif

// Typy karty jak w arduino-esp32 (sd_defines.h)
typedef enum { CARD_NONE, CARD_MMC, CARD_SD, CARD_SDHC, CARD_UNKNOWN } sdcard_type_t;

namespace pico_compat {
void sdLock();
void sdUnlock();
struct SdLockGuard {
    SdLockGuard() { sdLock(); }
    ~SdLockGuard() { sdUnlock(); }
};
} // namespace pico_compat

// SdFat (sdfs::SDFSImpl) z blokadą na każdej operacji; pliki i foldery też z blokadą
class VFSImpl : public sdfs::SDFSImpl {
  public:
    bool setConfig(const fs::FSConfig& cfg) override;
    bool begin() override;
    void end() override;
    bool format() override;
    bool info(fs::FSInfo& info) override;
    fs::FileImplPtr open(const char* path, fs::OpenMode openMode, fs::AccessMode accessMode) override;
    bool exists(const char* path) override;
    fs::DirImplPtr openDir(const char* path) override;
    bool rename(const char* pathFrom, const char* pathTo) override;
    bool remove(const char* path) override;
    bool mkdir(const char* path) override;
    bool rmdir(const char* path) override;
    bool stat(const char* path, fs::FSStat* st) override;

    bool mounted();
    uint8_t cardType();
    uint64_t cardSize();
    uint64_t volumeBytes();
    bool readSector(uint32_t sector, uint8_t* buf);
};

namespace fs {

class SDFS : public FS {
  public:
    explicit SDFS(FSImplPtr impl) : FS(impl), _sd(static_cast<VFSImpl*>(impl.get())) {}

    bool begin(uint8_t ssPin = SS, HardwareSPI& spi = SPI, uint32_t frequency = 20000000, const char* mountpoint = "/sd",
               uint8_t max_files = 5, bool format_if_empty = false);
    void end();
    sdcard_type_t cardType();
    uint64_t cardSize();
    size_t numSectors();
    size_t sectorSize();
    uint64_t totalBytes();
    uint64_t usedBytes(); // wolno: czyta całą tablicę FAT
    bool readRAW(uint8_t* buffer, uint32_t sector);

    // arduino-esp32: open(path, mode, create) – create tworzy brakujące foldery na ścieżce
    File open(const char* path, const char* mode = "r", const bool create = false);
    File open(const String& path, const char* mode = "r", const bool create = false) { return open(path.c_str(), mode, create); }

  private:
    VFSImpl* _sd;
};

} // namespace fs

// Odpowiednik File::getNextFileName(bool* isDirectory) z arduino-esp32 3.x: pełna ścieżka następnej pozycji folderu
// albo "" na końcu.
String picoGetNextFileName(fs::File& dir, bool* isDirectory);

#endif // PICO_COMPAT_SD
