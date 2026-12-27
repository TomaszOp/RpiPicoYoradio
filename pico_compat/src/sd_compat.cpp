// sd_compat.cpp – karta SD w stylu arduino-esp32 (opis w sd_compat.h)
#include "sd_compat.h"

#if defined(PICO_COMPAT_SD) && PICO_COMPAT_SD

#include <FreeRTOS.h>
#include <semphr.h>

#include "pin_config.h"
#include "spi_wire_compat.h"

// PICO (2026-12-27): piny domyślne; program może podać własną wersję sdPins() (pin_config.h)
#ifndef PICO_SD_SCK
#define PICO_SD_SCK 10
#endif
#ifndef PICO_SD_MOSI
#define PICO_SD_MOSI 11
#endif
#ifndef PICO_SD_MISO
#define PICO_SD_MISO 12
#endif

using namespace fs;

namespace pico_compat {

__attribute__((weak)) SdPins sdPins() {
    return {PICO_SD_SCK, PICO_SD_MOSI, PICO_SD_MISO};
}

static SemaphoreHandle_t g_sdMux = nullptr;

void sdLock() {
    if (!g_sdMux) {
        taskENTER_CRITICAL();
        if (!g_sdMux) { g_sdMux = xSemaphoreCreateRecursiveMutex(); }
        taskEXIT_CRITICAL();
    }
    xSemaphoreTakeRecursive(g_sdMux, portMAX_DELAY);
}

void sdUnlock() {
    xSemaphoreGiveRecursive(g_sdMux);
}

} // namespace pico_compat

using pico_compat::SdLockGuard;

namespace {

// Plik z blokadą: każda operacja na karcie pod wspólnym muteksem
class LockedFileImpl : public FileImpl {
  public:
    explicit LockedFileImpl(FileImplPtr inner) : _in(inner) {}
    ~LockedFileImpl() override {
        SdLockGuard g;
        _in.reset(); // zamknięcie pliku SdFat też pod blokadą
    }
    size_t write(const uint8_t* buf, size_t size) override {
        SdLockGuard g;
        return _in->write(buf, size);
    }
    int read(uint8_t* buf, size_t size) override {
        SdLockGuard g;
        return _in->read(buf, size);
    }
    void flush() override {
        SdLockGuard g;
        _in->flush();
    }
    bool seek(uint32_t pos, SeekMode mode) override {
        SdLockGuard g;
        return _in->seek(pos, mode);
    }
    size_t position() const override {
        SdLockGuard g;
        return _in->position();
    }
    size_t size() const override {
        SdLockGuard g;
        return _in->size();
    }
    int availableForWrite() override {
        SdLockGuard g;
        return _in->availableForWrite();
    }
    bool truncate(uint32_t size) override {
        SdLockGuard g;
        return _in->truncate(size);
    }
    void close() override {
        SdLockGuard g;
        _in->close();
    }
    const char* name() const override { return _in->name(); }
    const char* fullName() const override { return _in->fullName(); }
    bool isFile() const override { return _in->isFile(); }
    bool isDirectory() const override { return _in->isDirectory(); }
    time_t getLastWrite() override {
        SdLockGuard g;
        return _in->getLastWrite();
    }
    time_t getCreationTime() override {
        SdLockGuard g;
        return _in->getCreationTime();
    }

  private:
    FileImplPtr _in;
};

// Folder z blokadą (File::openNextFile() w arduino-pico przegląda folder przez Dir)
class LockedDirImpl : public DirImpl {
  public:
    explicit LockedDirImpl(DirImplPtr inner) : _in(inner) {}
    ~LockedDirImpl() override {
        SdLockGuard g;
        _in.reset();
    }
    FileImplPtr openFile(OpenMode openMode, AccessMode accessMode) override {
        SdLockGuard g;
        FileImplPtr f = _in->openFile(openMode, accessMode);
        return f ? std::make_shared<LockedFileImpl>(f) : f;
    }
    const char* fileName() override {
        SdLockGuard g;
        return _in->fileName();
    }
    size_t fileSize() override {
        SdLockGuard g;
        return _in->fileSize();
    }
    time_t fileTime() override {
        SdLockGuard g;
        return _in->fileTime();
    }
    time_t fileCreationTime() override {
        SdLockGuard g;
        return _in->fileCreationTime();
    }
    bool isFile() const override {
        SdLockGuard g;
        return _in->isFile();
    }
    bool isDirectory() const override {
        SdLockGuard g;
        return _in->isDirectory();
    }
    bool next() override {
        SdLockGuard g;
        return _in->next();
    }
    bool rewind() override {
        SdLockGuard g;
        return _in->rewind();
    }

  private:
    DirImplPtr _in;
};

} // namespace

// ---------------------------------------------------------------------------
// VFSImpl
// ---------------------------------------------------------------------------
bool VFSImpl::setConfig(const FSConfig& cfg) {
    SdLockGuard g;
    return sdfs::SDFSImpl::setConfig(cfg);
}
bool VFSImpl::begin() {
    SdLockGuard g;
    return sdfs::SDFSImpl::begin();
}
void VFSImpl::end() {
    SdLockGuard g;
    sdfs::SDFSImpl::end();
}
bool VFSImpl::format() {
    SdLockGuard g;
    return sdfs::SDFSImpl::format();
}
bool VFSImpl::info(FSInfo& info) {
    SdLockGuard g;
    return sdfs::SDFSImpl::info(info);
}
FileImplPtr VFSImpl::open(const char* path, OpenMode openMode, AccessMode accessMode) {
    SdLockGuard g;
    FileImplPtr f = sdfs::SDFSImpl::open(path, openMode, accessMode);
    return f ? std::make_shared<LockedFileImpl>(f) : f;
}
bool VFSImpl::exists(const char* path) {
    SdLockGuard g;
    return sdfs::SDFSImpl::exists(path);
}
DirImplPtr VFSImpl::openDir(const char* path) {
    SdLockGuard g;
    DirImplPtr d = sdfs::SDFSImpl::openDir(path);
    return d ? std::make_shared<LockedDirImpl>(d) : d;
}
bool VFSImpl::rename(const char* pathFrom, const char* pathTo) {
    SdLockGuard g;
    return sdfs::SDFSImpl::rename(pathFrom, pathTo);
}
bool VFSImpl::remove(const char* path) {
    SdLockGuard g;
    return sdfs::SDFSImpl::remove(path);
}
bool VFSImpl::mkdir(const char* path) {
    SdLockGuard g;
    return sdfs::SDFSImpl::mkdir(path);
}
bool VFSImpl::rmdir(const char* path) {
    SdLockGuard g;
    return sdfs::SDFSImpl::rmdir(path);
}
bool VFSImpl::stat(const char* path, FSStat* st) {
    SdLockGuard g;
    return sdfs::SDFSImpl::stat(path, st);
}
bool VFSImpl::mounted() {
    SdLockGuard g;
    // Szybko: typ FAT = 0, gdy wolumin nie zamontowany. NIE info() – liczy wolne klastry, czyli czyta całą tablicę FAT
    // (test 13b: karta 32 GB – kilkanaście sekund na każde wywołanie, program „stał” po starcie).
    return getFs()->fatType() != 0;
}
uint8_t VFSImpl::cardType() {
    SdLockGuard g;
    return type(); // SdFat: 0 brak/nieznany, 1 SD1, 2 SD2, 3 SDHC/SDXC
}
uint64_t VFSImpl::cardSize() {
    SdLockGuard g;
    return (uint64_t)getFs()->card()->sectorCount() * 512ULL;
}
uint64_t VFSImpl::volumeBytes() {
    SdLockGuard g;
    return (uint64_t)getFs()->vol()->clusterCount() * (uint64_t)getFs()->vol()->bytesPerCluster();
}
bool VFSImpl::readSector(uint32_t sector, uint8_t* buf) {
    SdLockGuard g;
    return getFs()->card()->readSector(sector, buf);
}

// ---------------------------------------------------------------------------
// fs::SDFS
// ---------------------------------------------------------------------------
namespace fs {

bool SDFS::begin(uint8_t ssPin, HardwareSPI& spi, uint32_t frequency, const char* mountpoint, uint8_t max_files, bool format_if_empty) {
    (void)mountpoint;
    (void)max_files;
    (void)format_if_empty;
    SdLockGuard g;
    _sd->end(); // ponowne begin() po wyjęciu karty musi zainicjować kartę od nowa
#if defined(PICO_SD_SPI1)
    (void)spi;
    const pico_compat::SdPins pins = pico_compat::sdPins();
    pico_compat::spiSetPins(SPI1, pins.sck, pins.miso, pins.mosi);
    HardwareSPI& bus = SPI1;
#else
    HardwareSPI& bus = spi;
#endif
    if (!_sd->setConfig(SDFSConfig(ssPin, SD_SCK_HZ(frequency), bus))) { return false; }
    return _sd->begin();
}

void SDFS::end() {
    _sd->end();
}

sdcard_type_t SDFS::cardType() {
    if (!_sd->mounted()) { return CARD_NONE; }
    switch (_sd->cardType()) {
        case 1:
        case 2: return CARD_SD;
        case 3: return CARD_SDHC;
        default: return CARD_UNKNOWN;
    }
}

uint64_t SDFS::cardSize() {
    return _sd->mounted() ? _sd->cardSize() : 0;
}

size_t SDFS::numSectors() {
    return (size_t)(cardSize() / 512);
}

size_t SDFS::sectorSize() {
    return _sd->mounted() ? 512 : 0;
}

uint64_t SDFS::totalBytes() {
    if (!_sd->mounted()) { return 0; }
    SdLockGuard g;
    return _sd->volumeBytes(); // bez liczenia wolnego miejsca (szybko)
}

// Uwaga: liczy wolne klastry – czyta całą tablicę FAT (duża karta: kilka–kilkanaście sekund)
uint64_t SDFS::usedBytes() {
    FSInfo i;
    return info(i) ? (uint64_t)i.usedBytes : 0;
}

bool SDFS::readRAW(uint8_t* buffer, uint32_t sector) {
    return _sd->mounted() && _sd->readSector(sector, buffer);
}

File SDFS::open(const char* path, const char* mode, const bool create) {
    if (create && path && path[0] == '/' && strchr(mode, 'r') == nullptr) {
        // jak arduino-esp32: utworzenie brakujących folderów na ścieżce
        String p = path;
        for (int i = p.indexOf('/', 1); i > 0; i = p.indexOf('/', i + 1)) {
            String dir = p.substring(0, i);
            if (!exists(dir.c_str())) { mkdir(dir.c_str()); }
        }
    }
    return FS::open(path, mode);
}

} // namespace fs

String picoGetNextFileName(fs::File& dir, bool* isDirectory) {
    fs::File f = dir.openNextFile();
    if (!f) {
        if (isDirectory) { *isDirectory = false; }
        return String();
    }
    if (isDirectory) { *isDirectory = f.isDirectory(); }
    String base = dir.fullName();
    if (!base.startsWith("/")) { base = "/" + base; }
    if (!base.endsWith("/")) { base += "/"; }
    String path = base + f.name();
    f.close();
    return path;
}

#endif // PICO_COMPAT_SD
