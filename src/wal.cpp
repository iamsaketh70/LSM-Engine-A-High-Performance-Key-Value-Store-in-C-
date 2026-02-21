#include "wal.h"
#include <cstring>
#include <stdexcept>

namespace lsm {

WAL::WAL(const std::string& filepath) : filepath_(filepath) {
    file_.open(filepath_, std::ios::binary | std::ios::app);
    if (!file_.is_open())
        throw std::runtime_error("WAL: cannot open " + filepath_);
}

WAL::~WAL() {
    if (file_.is_open())
        file_.close();
}

// Append one entry with CRC integrity check.
void WAL::append(const Entry& entry) {
    std::lock_guard<std::mutex> lock(mutex_);

    uint32_t key_len   = static_cast<uint32_t>(entry.key.size());
    uint32_t value_len = static_cast<uint32_t>(entry.value.size());
    uint8_t  op        = static_cast<uint8_t>(entry.op);
    uint64_t seq       = entry.sequence;

    size_t payload_size = 4 + 4 + 1 + 8 + key_len + value_len;
    std::vector<uint8_t> payload(payload_size);
    size_t off = 0;

    std::memcpy(payload.data() + off, &key_len,   4); off += 4;
    std::memcpy(payload.data() + off, &value_len,  4); off += 4;
    std::memcpy(payload.data() + off, &op,         1); off += 1;
    std::memcpy(payload.data() + off, &seq,        8); off += 8;
    std::memcpy(payload.data() + off, entry.key.data(),   key_len);   off += key_len;
    std::memcpy(payload.data() + off, entry.value.data(), value_len);

    uint32_t crc = CRC32::compute(payload.data(), payload.size());

    write_raw(&crc, 4);
    write_raw(payload.data(), payload.size());
    file_.flush();
}

void WAL::sync() {
    std::lock_guard<std::mutex> lock(mutex_);
    file_.flush();
}

void WAL::close() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (file_.is_open())
        file_.close();
}

void WAL::discard() {
    close();
    remove_file(filepath_);
}

// Replay – reads all valid entries; stops on any corruption.
std::vector<Entry> WAL::replay(const std::string& filepath) {
    std::vector<Entry> entries;
    std::ifstream in(filepath, std::ios::binary);
    if (!in.is_open())
        return entries;

    while (in.peek() != EOF) {
        uint32_t crc = 0;
        if (!in.read(reinterpret_cast<char*>(&crc), 4)) break;

        uint32_t key_len = 0, value_len = 0;
        uint8_t  op = 0;
        uint64_t seq = 0;

        if (!in.read(reinterpret_cast<char*>(&key_len),   4)) break;
        if (!in.read(reinterpret_cast<char*>(&value_len),  4)) break;
        if (!in.read(reinterpret_cast<char*>(&op),         1)) break;
        if (!in.read(reinterpret_cast<char*>(&seq),        8)) break;

        std::string key(key_len, '\0');
        std::string value(value_len, '\0');
        if (!in.read(&key[0],   key_len))   break;
        if (!in.read(&value[0], value_len)) break;

        // Rebuild payload to verify CRC
        size_t payload_size = 4 + 4 + 1 + 8 + key_len + value_len;
        std::vector<uint8_t> payload(payload_size);
        size_t off = 0;
        std::memcpy(payload.data() + off, &key_len,   4); off += 4;
        std::memcpy(payload.data() + off, &value_len,  4); off += 4;
        std::memcpy(payload.data() + off, &op,         1); off += 1;
        std::memcpy(payload.data() + off, &seq,        8); off += 8;
        std::memcpy(payload.data() + off, key.data(),   key_len);   off += key_len;
        std::memcpy(payload.data() + off, value.data(), value_len);

        if (CRC32::compute(payload.data(), payload.size()) != crc)
            break;

        Entry e;
        e.key      = std::move(key);
        e.value    = std::move(value);
        e.op       = static_cast<OpType>(op);
        e.sequence = seq;
        entries.push_back(std::move(e));
    }
    return entries;
}

void WAL::write_raw(const void* data, size_t size) {
    file_.write(reinterpret_cast<const char*>(data),
                static_cast<std::streamsize>(size));
}

} // namespace lsm
