// SPIFFS.cpp – obiekt SPIFFS na LittleFS (arduino-pico) z blokadą fs_lock dla każdej operacji.
//
// SpiffsCompat używa tej samej implementacji LittleFS co obiekt LittleFS (ten sam obszar flash),
// opakowanej w warstwę, która każde wywołanie wykonuje pod wspólnym muteksem (fs_lock.h).
// Dzięki temu dostęp przez SPIFFS (rdzeń yoRadio) i przez Preferences nie nakłada się, także z dwóch rdzeni.
#include "SPIFFS.h"

#include <FSImpl.h>

#include "fs_lock.h"

using namespace fs;
using pico_compat::FsLock;

namespace {

// Dostęp do implementacji obiektu LittleFS (pole chronione fs::FS::_impl) przez wskaźnik na składową.
struct FsImplAccess : fs::FS {
    static FSImplPtr implOf(fs::FS& f) { return f.*(&FsImplAccess::_impl); }
};

class LockedFileImpl : public FileImpl {
  public:
    explicit LockedFileImpl(FileImplPtr inner) : _f(inner) {}
    ~LockedFileImpl() override {
        FsLock l;
        _f.reset(); // zamknięcie pliku też pod blokadą
    }
    size_t write(const uint8_t* buf, size_t size) override {
        FsLock l;
        return _f->write(buf, size);
    }
    int read(uint8_t* buf, size_t size) override {
        FsLock l;
        return _f->read(buf, size);
    }
    void flush() override {
        FsLock l;
        _f->flush();
    }
    bool seek(uint32_t pos, SeekMode mode) override {
        FsLock l;
        return _f->seek(pos, mode);
    }
    size_t position() const override {
        FsLock l;
        return _f->position();
    }
    size_t size() const override {
        FsLock l;
        return _f->size();
    }
    int availableForWrite() override {
        FsLock l;
        return _f->availableForWrite();
    }
    bool truncate(uint32_t size) override {
        FsLock l;
        return _f->truncate(size);
    }
    void close() override {
        FsLock l;
        _f->close();
    }
    const char* name() const override { return _f->name(); }
    const char* fullName() const override { return _f->fullName(); }
    bool isFile() const override { return _f->isFile(); }
    bool isDirectory() const override { return _f->isDirectory(); }
    void setTimeCallback(time_t (*cb)(void)) override { _f->setTimeCallback(cb); }
    time_t getLastWrite() override {
        FsLock l;
        return _f->getLastWrite();
    }
    time_t getCreationTime() override {
        FsLock l;
        return _f->getCreationTime();
    }

  private:
    FileImplPtr _f;
};

static FileImplPtr wrapFile(FileImplPtr f) {
    return f ? FileImplPtr(new LockedFileImpl(f)) : f;
}

class LockedDirImpl : public DirImpl {
  public:
    explicit LockedDirImpl(DirImplPtr inner) : _d(inner) {}
    ~LockedDirImpl() override {
        FsLock l;
        _d.reset();
    }
    FileImplPtr openFile(OpenMode openMode, AccessMode accessMode) override {
        FsLock l;
        return wrapFile(_d->openFile(openMode, accessMode));
    }
    const char* fileName() override {
        FsLock l;
        return _d->fileName();
    }
    size_t fileSize() override {
        FsLock l;
        return _d->fileSize();
    }
    time_t fileTime() override {
        FsLock l;
        return _d->fileTime();
    }
    time_t fileCreationTime() override {
        FsLock l;
        return _d->fileCreationTime();
    }
    bool isFile() const override { return _d->isFile(); }
    bool isDirectory() const override { return _d->isDirectory(); }
    bool next() override {
        FsLock l;
        return _d->next();
    }
    bool rewind() override {
        FsLock l;
        return _d->rewind();
    }
    void setTimeCallback(time_t (*cb)(void)) override { _d->setTimeCallback(cb); }

  private:
    DirImplPtr _d;
};

// Implementacja systemu plików: deleguje do LittleFS pod blokadą. Implementację LittleFS pobieramy
// przy pierwszym użyciu (kolejność konstrukcji obiektów globalnych między plikami nie jest określona).
class LockedFSImpl : public FSImpl {
  public:
    bool setConfig(const FSConfig& cfg) override {
        FsLock l;
        return inner()->setConfig(cfg);
    }
    bool begin() override {
        FsLock l;
        return inner()->begin();
    }
    void end() override {
        FsLock l;
        inner()->end();
    }
    bool format() override {
        FsLock l;
        return inner()->format();
    }
    bool info(FSInfo& info) override {
        FsLock l;
        return inner()->info(info);
    }
    FileImplPtr open(const char* path, OpenMode openMode, AccessMode accessMode) override {
        FsLock l;
        return wrapFile(inner()->open(path, openMode, accessMode));
    }
    bool exists(const char* path) override {
        FsLock l;
        return inner()->exists(path);
    }
    DirImplPtr openDir(const char* path) override {
        FsLock l;
        DirImplPtr d = inner()->openDir(path);
        return d ? DirImplPtr(new LockedDirImpl(d)) : d;
    }
    bool rename(const char* pathFrom, const char* pathTo) override {
        FsLock l;
        return inner()->rename(pathFrom, pathTo);
    }
    bool remove(const char* path) override {
        FsLock l;
        return inner()->remove(path);
    }
    bool mkdir(const char* path) override {
        FsLock l;
        return inner()->mkdir(path);
    }
    bool rmdir(const char* path) override {
        FsLock l;
        return inner()->rmdir(path);
    }
    bool stat(const char* path, FSStat* st) override {
        FsLock l;
        return inner()->stat(path, st);
    }
    bool gc() override {
        FsLock l;
        return inner()->gc();
    }
    bool check() override {
        FsLock l;
        return inner()->check();
    }
    time_t getCreationTime() override {
        FsLock l;
        return inner()->getCreationTime();
    }
    void setTimeCallback(time_t (*cb)(void)) override { inner()->setTimeCallback(cb); }

  private:
    FSImplPtr _inner;
    FSImplPtr& inner() {
        if (!_inner) { _inner = FsImplAccess::implOf(LittleFS); }
        return _inner;
    }
};

} // namespace

SpiffsCompat::SpiffsCompat() : fs::FS(FSImplPtr(new LockedFSImpl())) {}

bool SpiffsCompat::begin(bool formatOnFail, const char* basePath, uint8_t maxOpenFiles, const char* partitionLabel) {
    (void)formatOnFail;
    (void)basePath;
    (void)maxOpenFiles;
    (void)partitionLabel;
    return pico_compat::fsEnsureMounted();
}

bool SpiffsCompat::format() {
    return fs::FS::format();
}

void SpiffsCompat::end() {
    fs::FS::end();
}

size_t SpiffsCompat::totalBytes() {
    FSInfo info;
    return fs::FS::info(info) ? (size_t)info.totalBytes : 0;
}

size_t SpiffsCompat::usedBytes() {
    FSInfo info;
    return fs::FS::info(info) ? (size_t)info.usedBytes : 0;
}

SpiffsCompat SPIFFS;
