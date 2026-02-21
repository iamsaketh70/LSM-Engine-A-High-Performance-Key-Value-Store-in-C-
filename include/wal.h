#pragma once

#include "common.h"
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

namespace lsm {

// ---------------------------------------------------------------------------
// Write-Ahead Log (WAL)
//
// Every mutation is appended *before* updating the MemTable so that the
// data can be recovered after a crash.
//
// Record layout (per entry):
//   [crc32     : 4 bytes]
//   [key_len   : 4 bytes]
//   [value_len : 4 bytes]
//   [op_type   : 1 byte ]
//   [sequence  : 8 bytes]
//   [key       : key_len bytes]
//   [value     : value_len bytes]
// ---------------------------------------------------------------------------
class WAL {
public:
    explicit WAL(const std::string& filepath);
    ~WAL();

    void append(const Entry& entry);
    void sync();
    void close();
    void discard();

    static std::vector<Entry> replay(const std::string& filepath);

    const std::string& path() const { return filepath_; }

private:
    std::string   filepath_;
    std::ofstream file_;
    std::mutex    mutex_;

    void write_raw(const void* data, size_t size);
};

} // namespace lsm
