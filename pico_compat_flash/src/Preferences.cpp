// Preferences.cpp – implementacja API Preferences (arduino-esp32) na LittleFS. Opis w Preferences.h.
#include "Preferences.h"

#include <LittleFS.h>

#include <map>
#include <string>
#include <vector>

#include "esp_compat.h"
#include "fs_lock.h"

namespace pico_compat {

static const size_t PREF_NAME_MAX = 15; // jak NVS_KEY_NAME_MAX_SIZE - 1
static const size_t PREF_STR_MAX = 4000; // jak NVS (maks. długość napisu)
static const uint32_t PREF_FILE_MAGIC = 0x314E5059; // "YPN1"
static const char* PREF_DIR = "/nvs";

struct PrefEntry {
    uint8_t type = PT_INVALID;
    std::vector<uint8_t> data;
};

struct PrefNamespace {
    std::string name;
    std::map<std::string, PrefEntry> entries;
    int refs = 0;
};

// Rejestr przestrzeni otwartych przez dowolny obiekt Preferences (współdzielone dane, jak NVS).
static std::map<std::string, PrefNamespace*> s_open;

static std::string nsPath(const std::string& ns, const char* ext) {
    return std::string(PREF_DIR) + "/" + ns + ext;
}

// Format pliku: magic(4) | n(4) | n x [type(1) keyLen(1) key dataLen(4) data]
static bool loadNamespace(PrefNamespace* ns) {
    ns->entries.clear();
    std::string path = nsPath(ns->name, ".kv");
    LittleFS.remove(nsPath(ns->name, ".tmp").c_str()); // pozostałość po przerwanym zapisie
    if (!LittleFS.exists(path.c_str())) { return true; }
    File f = LittleFS.open(path.c_str(), "r");
    if (!f) { return false; }
    uint32_t magic = 0, count = 0;
    bool ok = f.read((uint8_t*)&magic, 4) == 4 && magic == PREF_FILE_MAGIC && f.read((uint8_t*)&count, 4) == 4;
    for (uint32_t i = 0; ok && i < count; i++) {
        uint8_t type = 0, keyLen = 0;
        uint32_t dataLen = 0;
        char key[PREF_NAME_MAX + 1];
        ok = f.read(&type, 1) == 1 && f.read(&keyLen, 1) == 1 && keyLen <= PREF_NAME_MAX;
        ok = ok && f.read((uint8_t*)key, keyLen) == keyLen && f.read((uint8_t*)&dataLen, 4) == 4 && dataLen <= 512 * 1024;
        if (!ok) { break; }
        key[keyLen] = 0;
        PrefEntry e;
        e.type = type;
        e.data.resize(dataLen);
        if (dataLen && f.read(e.data.data(), dataLen) != dataLen) {
            ok = false;
            break;
        }
        ns->entries[key] = std::move(e);
    }
    f.close();
    if (!ok) {
        log_e("Preferences: uszkodzony plik %s, przestrzeń '%s' zaczyna od zera", path.c_str(), ns->name.c_str());
        ns->entries.clear();
    }
    return ok;
}

static bool saveNamespace(PrefNamespace* ns) {
    std::string tmp = nsPath(ns->name, ".tmp");
    std::string path = nsPath(ns->name, ".kv");
    File f = LittleFS.open(tmp.c_str(), "w");
    if (!f) {
        log_e("Preferences: nie można utworzyć %s", tmp.c_str());
        return false;
    }
    uint32_t magic = PREF_FILE_MAGIC, count = (uint32_t)ns->entries.size();
    bool ok = f.write((const uint8_t*)&magic, 4) == 4 && f.write((const uint8_t*)&count, 4) == 4;
    for (auto& kv : ns->entries) {
        if (!ok) { break; }
        uint8_t type = kv.second.type, keyLen = (uint8_t)kv.first.size();
        uint32_t dataLen = (uint32_t)kv.second.data.size();
        ok = f.write(&type, 1) == 1 && f.write(&keyLen, 1) == 1 && f.write((const uint8_t*)kv.first.data(), keyLen) == keyLen &&
             f.write((const uint8_t*)&dataLen, 4) == 4 && (dataLen == 0 || f.write(kv.second.data.data(), dataLen) == dataLen);
    }
    f.close();
    if (!ok) {
        LittleFS.remove(tmp.c_str());
        log_e("Preferences: błąd zapisu %s (brak miejsca?)", tmp.c_str());
        return false;
    }
    // rename w LittleFS zastępuje istniejący plik atomowo: po przerwie zasilania zostaje stara albo nowa wersja.
    if (!LittleFS.rename(tmp.c_str(), path.c_str())) {
        LittleFS.remove(tmp.c_str());
        log_e("Preferences: rename %s -> %s nie powiódł się", tmp.c_str(), path.c_str());
        return false;
    }
    return true;
}

static bool validName(const char* s) {
    return s && s[0] && strlen(s) <= PREF_NAME_MAX;
}

} // namespace pico_compat

using namespace pico_compat;

Preferences::Preferences() {}

Preferences::~Preferences() {
    end();
}

bool Preferences::begin(const char* name, bool readOnly, const char* partition_label) {
    (void)partition_label;
    if (_ns) {
        log_w("Preferences: begin() na już otwartym obiekcie");
        return false;
    }
    if (!validName(name)) {
        log_e("Preferences: nieprawidłowa nazwa przestrzeni (1..15 znaków)");
        return false;
    }
    if (!fsEnsureMounted()) {
        log_e("Preferences: LittleFS niedostępny (sprawdź board_build.filesystem_size)");
        return false;
    }
    FsLock lock;
    auto it = s_open.find(name);
    PrefNamespace* ns;
    if (it != s_open.end()) {
        ns = it->second;
    } else {
        ns = new PrefNamespace();
        ns->name = name;
        loadNamespace(ns);
        s_open[name] = ns;
    }
    ns->refs++;
    _ns = ns;
    _readOnly = readOnly;
    return true;
}

void Preferences::end() {
    if (!_ns) { return; }
    FsLock lock;
    if (--_ns->refs == 0) {
        s_open.erase(_ns->name);
        delete _ns;
    }
    _ns = nullptr;
}

bool Preferences::clear() {
    if (!_ns || _readOnly) { return false; }
    FsLock lock;
    _ns->entries.clear();
    return saveNamespace(_ns);
}

bool Preferences::remove(const char* key) {
    if (!_ns || _readOnly || !validName(key)) { return false; }
    FsLock lock;
    auto it = _ns->entries.find(key);
    if (it == _ns->entries.end()) { return false; } // jak NVS: ESP_ERR_NVS_NOT_FOUND
    _ns->entries.erase(it);
    return saveNamespace(_ns);
}

size_t Preferences::putRaw(const char* key, uint8_t type, const void* data, size_t len) {
    if (!_ns || _readOnly || !validName(key)) { return 0; }
    FsLock lock;
    PrefEntry fresh;
    fresh.type = type;
    fresh.data.assign((const uint8_t*)data, (const uint8_t*)data + len);
    auto it = _ns->entries.find(key);
    bool existed = it != _ns->entries.end();
    if (existed && it->second.type == type && it->second.data == fresh.data) { return len; } // bez zmian: bez zapisu do flash
    PrefEntry old;
    if (existed) { old = it->second; }
    _ns->entries[key] = std::move(fresh);
    if (!saveNamespace(_ns)) { // przywracamy stan sprzed zmiany
        if (existed) {
            _ns->entries[key] = std::move(old);
        } else {
            _ns->entries.erase(key);
        }
        return 0;
    }
    return len;
}

bool Preferences::getRaw(const char* key, uint8_t type, void* out, size_t len) {
    if (!_ns || !validName(key)) { return false; }
    FsLock lock;
    auto it = _ns->entries.find(key);
    if (it == _ns->entries.end() || it->second.type != type || it->second.data.size() != len) { return false; }
    memcpy(out, it->second.data.data(), len);
    return true;
}

size_t Preferences::putChar(const char* key, int8_t value) {
    return putRaw(key, PT_I8, &value, sizeof(value));
}
size_t Preferences::putUChar(const char* key, uint8_t value) {
    return putRaw(key, PT_U8, &value, sizeof(value));
}
size_t Preferences::putShort(const char* key, int16_t value) {
    return putRaw(key, PT_I16, &value, sizeof(value));
}
size_t Preferences::putUShort(const char* key, uint16_t value) {
    return putRaw(key, PT_U16, &value, sizeof(value));
}
size_t Preferences::putInt(const char* key, int32_t value) {
    return putRaw(key, PT_I32, &value, sizeof(value));
}
size_t Preferences::putUInt(const char* key, uint32_t value) {
    return putRaw(key, PT_U32, &value, sizeof(value));
}
size_t Preferences::putLong(const char* key, int32_t value) {
    return putInt(key, value);
}
size_t Preferences::putULong(const char* key, uint32_t value) {
    return putUInt(key, value);
}
size_t Preferences::putLong64(const char* key, int64_t value) {
    return putRaw(key, PT_I64, &value, sizeof(value));
}
size_t Preferences::putULong64(const char* key, uint64_t value) {
    return putRaw(key, PT_U64, &value, sizeof(value));
}
// Jak na ESP32: float/double zapisywane jako blob (NVS nie ma typu zmiennoprzecinkowego).
size_t Preferences::putFloat(const char* key, float value) {
    return putRaw(key, PT_BLOB, &value, sizeof(value));
}
size_t Preferences::putDouble(const char* key, double value) {
    return putRaw(key, PT_BLOB, &value, sizeof(value));
}
size_t Preferences::putBool(const char* key, bool value) {
    return putUChar(key, value ? 1 : 0);
}
size_t Preferences::putString(const char* key, const char* value) {
    if (!value) { return 0; }
    size_t len = strlen(value);
    if (len > PREF_STR_MAX) {
        log_e("Preferences: napis dla '%s' za długi (%u > %u)", key, (unsigned)len, (unsigned)PREF_STR_MAX);
        return 0;
    }
    return putRaw(key, PT_STR, value, len);
}
size_t Preferences::putString(const char* key, String value) {
    return putString(key, value.c_str());
}
size_t Preferences::putBytes(const char* key, const void* value, size_t len) {
    if (!value || !len) { return 0; }
    return putRaw(key, PT_BLOB, value, len);
}

bool Preferences::isKey(const char* key) {
    return getType(key) != PT_INVALID;
}

PreferenceType Preferences::getType(const char* key) {
    if (!_ns || !validName(key)) { return PT_INVALID; }
    FsLock lock;
    auto it = _ns->entries.find(key);
    return it == _ns->entries.end() ? PT_INVALID : (PreferenceType)it->second.type;
}

#define PREF_GET(Type, Pt, name)                                       \
    Type Preferences::name(const char* key, Type defaultValue) {        \
        Type v;                                                         \
        return getRaw(key, Pt, &v, sizeof(v)) ? v : defaultValue;       \
    }

PREF_GET(int8_t, PT_I8, getChar)
PREF_GET(uint8_t, PT_U8, getUChar)
PREF_GET(int16_t, PT_I16, getShort)
PREF_GET(uint16_t, PT_U16, getUShort)
PREF_GET(int32_t, PT_I32, getInt)
PREF_GET(uint32_t, PT_U32, getUInt)
PREF_GET(int64_t, PT_I64, getLong64)
PREF_GET(uint64_t, PT_U64, getULong64)
PREF_GET(float, PT_BLOB, getFloat)
PREF_GET(double, PT_BLOB, getDouble)
#undef PREF_GET

int32_t Preferences::getLong(const char* key, int32_t defaultValue) {
    return getInt(key, defaultValue);
}
uint32_t Preferences::getULong(const char* key, uint32_t defaultValue) {
    return getUInt(key, defaultValue);
}
bool Preferences::getBool(const char* key, bool defaultValue) {
    return getUChar(key, defaultValue ? 1 : 0) == 1;
}

size_t Preferences::getString(const char* key, char* value, size_t maxLen) {
    if (!_ns || !value || !maxLen || !validName(key)) { return 0; }
    FsLock lock;
    auto it = _ns->entries.find(key);
    if (it == _ns->entries.end() || it->second.type != PT_STR) { return 0; }
    size_t len = it->second.data.size();
    if (len + 1 > maxLen) {
        log_e("Preferences: bufor za mały dla '%s' (%u > %u)", key, (unsigned)(len + 1), (unsigned)maxLen);
        return 0;
    }
    memcpy(value, it->second.data.data(), len);
    value[len] = 0;
    return len + 1;
}

String Preferences::getString(const char* key, String defaultValue) {
    if (!_ns || !validName(key)) { return defaultValue; }
    FsLock lock;
    auto it = _ns->entries.find(key);
    if (it == _ns->entries.end() || it->second.type != PT_STR) { return defaultValue; }
    String s;
    s.reserve(it->second.data.size());
    s.concat((const char*)it->second.data.data(), it->second.data.size());
    return s;
}

size_t Preferences::getBytesLength(const char* key) {
    if (!_ns || !validName(key)) { return 0; }
    FsLock lock;
    auto it = _ns->entries.find(key);
    if (it == _ns->entries.end() || it->second.type != PT_BLOB) { return 0; }
    return it->second.data.size();
}

size_t Preferences::getBytes(const char* key, void* buf, size_t maxLen) {
    if (!_ns || !buf || !validName(key)) { return 0; }
    FsLock lock;
    auto it = _ns->entries.find(key);
    if (it == _ns->entries.end() || it->second.type != PT_BLOB) { return 0; }
    size_t len = it->second.data.size();
    if (len > maxLen) {
        log_e("Preferences: bufor za mały dla '%s' (%u > %u)", key, (unsigned)len, (unsigned)maxLen);
        return 0;
    }
    memcpy(buf, it->second.data.data(), len);
    return len;
}

size_t Preferences::freeEntries() {
    if (!_ns) { return 0; }
    FsLock lock;
    FSInfo info;
    if (!LittleFS.info(info)) { return 0; }
    return (size_t)((info.totalBytes - info.usedBytes) / 32);
}
