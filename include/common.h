#pragma once

#include <string>
#include <cstdint>
#include <vector>
#include <functional>
#include <utility>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#include <dirent.h>
#include <unistd.h>
#endif

namespace lsm {

// ---------------------------------------------------------------------------
// Lightweight Optional<T> (C++14 compatible, replaces std::optional).
// ---------------------------------------------------------------------------
template <typename T>
class Optional {
public:
    Optional() : has_(false) {}
    Optional(const T& val) : has_(true), val_(val) {}
    Optional(T&& val) : has_(true), val_(std::move(val)) {}

    bool has_value() const { return has_; }
    explicit operator bool() const { return has_; }

    T&       value()       { if (!has_) throw std::runtime_error("empty optional"); return val_; }
    const T& value() const { if (!has_) throw std::runtime_error("empty optional"); return val_; }

    T&       operator*()       { return val_; }
    const T& operator*() const { return val_; }

    T*       operator->()       { return &val_; }
    const T* operator->() const { return &val_; }

    static Optional none() { return Optional(); }

private:
    bool has_;
    T    val_{};
};

// ---------------------------------------------------------------------------
// Operation types
// ---------------------------------------------------------------------------
enum class OpType : uint8_t {
    PUT    = 0,
    DEL    = 1
};

// ---------------------------------------------------------------------------
// A single log / memtable entry
// ---------------------------------------------------------------------------
struct Entry {
    std::string key;
    std::string value;
    OpType      op;
    uint64_t    sequence;

    size_t memory_size() const {
        return key.size() + value.size() + sizeof(OpType) + sizeof(uint64_t) + 64;
    }
};

// ---------------------------------------------------------------------------
// Tunable constants
// ---------------------------------------------------------------------------
constexpr size_t   DEFAULT_MEMTABLE_SIZE_BYTES   = 4 * 1024 * 1024;   // 4 MB
constexpr int      DEFAULT_BLOOM_BITS_PER_KEY    = 10;
constexpr int      DEFAULT_SPARSE_INDEX_INTERVAL = 100;
constexpr int      DEFAULT_COMPACTION_THRESHOLD  = 4;
constexpr size_t   MAX_SKIPLIST_LEVEL            = 12;

// ---------------------------------------------------------------------------
// SSTable file magic & version
// ---------------------------------------------------------------------------
const uint32_t SSTABLE_MAGIC   = 0x53535454;  // "SSTT"
const uint32_t SSTABLE_VERSION = 1;

// ---------------------------------------------------------------------------
// CRC-32 (ISO 3309 / ITU-T V.42)
// ---------------------------------------------------------------------------
class CRC32 {
public:
    static uint32_t compute(const uint8_t* data, size_t length) {
        static const uint32_t* tbl = build_table();
        uint32_t crc = 0xFFFFFFFF;
        for (size_t i = 0; i < length; ++i)
            crc = (crc >> 8) ^ tbl[(crc ^ data[i]) & 0xFF];
        return crc ^ 0xFFFFFFFF;
    }

    static uint32_t compute(const std::string& s) {
        return compute(reinterpret_cast<const uint8_t*>(s.data()), s.size());
    }

private:
    static const uint32_t* build_table() {
        static uint32_t table[256];
        static bool built = false;
        if (!built) {
            for (uint32_t i = 0; i < 256; ++i) {
                uint32_t crc = i;
                for (int j = 0; j < 8; ++j)
                    crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
                table[i] = crc;
            }
            built = true;
        }
        return table;
    }
};

// ---------------------------------------------------------------------------
// Cross-platform filesystem helpers
// ---------------------------------------------------------------------------
inline void ensure_directory(const std::string& path) {
#ifdef _WIN32
    _mkdir(path.c_str());
#else
    mkdir(path.c_str(), 0755);
#endif
}

inline bool file_exists(const std::string& path) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES;
#else
    struct stat st;
    return stat(path.c_str(), &st) == 0;
#endif
}

inline bool remove_file(const std::string& path) {
    return std::remove(path.c_str()) == 0;
}

inline std::vector<std::string> list_directory(const std::string& dir) {
    std::vector<std::string> files;
#ifdef _WIN32
    std::string pattern = dir + "\\*";
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return files;
    do {
        std::string name = fd.cFileName;
        if (name != "." && name != "..")
            files.push_back(name);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR* d = opendir(dir.c_str());
    if (!d) return files;
    struct dirent* ent;
    while ((ent = readdir(d)) != nullptr) {
        std::string name = ent->d_name;
        if (name != "." && name != "..")
            files.push_back(name);
    }
    closedir(d);
#endif
    return files;
}

// Path separator
#ifdef _WIN32
const char PATH_SEP = '\\';
#else
const char PATH_SEP = '/';
#endif

inline std::string join_path(const std::string& dir, const std::string& file) {
    if (dir.empty()) return file;
    char last = dir.back();
    if (last == '/' || last == '\\') return dir + file;
    return dir + PATH_SEP + file;
}

} // namespace lsm
