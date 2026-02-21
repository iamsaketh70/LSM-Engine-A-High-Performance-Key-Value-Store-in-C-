#include "sstable.h"
#include <fstream>
#include <cstring>
#include <stdexcept>
#include <algorithm>

namespace lsm {

// ===================================================================
//  Helper: read one data entry from the current stream position.
// ===================================================================
static bool read_entry(std::ifstream& in, Entry& entry) {
    uint32_t key_len = 0, val_len = 0;
    uint8_t  op = 0;
    uint64_t seq = 0;

    if (!in.read(reinterpret_cast<char*>(&key_len), 4)) return false;
    if (!in.read(reinterpret_cast<char*>(&val_len), 4)) return false;
    if (!in.read(reinterpret_cast<char*>(&op),      1)) return false;
    if (!in.read(reinterpret_cast<char*>(&seq),     8)) return false;

    entry.key.resize(key_len);
    entry.value.resize(val_len);
    if (!in.read(&entry.key[0],   key_len)) return false;
    if (!in.read(&entry.value[0], val_len)) return false;

    entry.op       = static_cast<OpType>(op);
    entry.sequence = seq;
    return true;
}

// ===================================================================
//  SSTableWriter
// ===================================================================

SSTableMeta SSTableWriter::write(const std::string& filepath,
                                 uint64_t id,
                                 const std::vector<Entry>& entries,
                                 int bloom_bits_per_key,
                                 int sparse_interval) {
    std::ofstream out(filepath, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        throw std::runtime_error("SSTableWriter: cannot open " + filepath);

    SSTableMeta meta;
    meta.filepath    = filepath;
    meta.id          = id;
    meta.entry_count = entries.size();

    // Build bloom filter
    BloomFilter bloom(entries.size(), bloom_bits_per_key);
    for (size_t i = 0; i < entries.size(); ++i)
        bloom.add(entries[i].key);
    meta.bloom = bloom;

    // Write data block
    meta.data_offset = 0;
    std::vector<SparseIndexEntry> index;

    for (size_t i = 0; i < entries.size(); ++i) {
        uint64_t offset = static_cast<uint64_t>(out.tellp());

        if (static_cast<int>(i % sparse_interval) == 0) {
            SparseIndexEntry ie;
            ie.key         = entries[i].key;
            ie.data_offset = offset;
            index.push_back(ie);
        }

        uint32_t key_len = static_cast<uint32_t>(entries[i].key.size());
        uint32_t val_len = static_cast<uint32_t>(entries[i].value.size());
        uint8_t  op      = static_cast<uint8_t>(entries[i].op);
        uint64_t seq     = entries[i].sequence;

        out.write(reinterpret_cast<const char*>(&key_len), 4);
        out.write(reinterpret_cast<const char*>(&val_len), 4);
        out.write(reinterpret_cast<const char*>(&op),      1);
        out.write(reinterpret_cast<const char*>(&seq),     8);
        out.write(entries[i].key.data(),   key_len);
        out.write(entries[i].value.data(), val_len);
    }

    meta.sparse_index = index;
    if (!entries.empty()) {
        meta.min_key = entries.front().key;
        meta.max_key = entries.back().key;
    }

    // Write bloom filter block
    meta.bloom_offset = static_cast<uint64_t>(out.tellp());
    std::vector<uint8_t> bloom_data = bloom.serialize();
    out.write(reinterpret_cast<const char*>(bloom_data.data()),
              static_cast<std::streamsize>(bloom_data.size()));

    // Write sparse index block
    meta.index_offset = static_cast<uint64_t>(out.tellp());
    for (size_t i = 0; i < index.size(); ++i) {
        uint32_t kl = static_cast<uint32_t>(index[i].key.size());
        out.write(reinterpret_cast<const char*>(&kl),                     4);
        out.write(index[i].key.data(),                                    kl);
        out.write(reinterpret_cast<const char*>(&index[i].data_offset),   8);
    }

    // Write footer (40 bytes)
    uint64_t data_off  = meta.data_offset;
    uint64_t bloom_off = meta.bloom_offset;
    uint64_t idx_off   = meta.index_offset;
    uint64_t count     = meta.entry_count;
    uint32_t magic     = SSTABLE_MAGIC;
    uint32_t version   = SSTABLE_VERSION;

    out.write(reinterpret_cast<const char*>(&data_off),  8);
    out.write(reinterpret_cast<const char*>(&bloom_off), 8);
    out.write(reinterpret_cast<const char*>(&idx_off),   8);
    out.write(reinterpret_cast<const char*>(&count),     8);
    out.write(reinterpret_cast<const char*>(&magic),     4);
    out.write(reinterpret_cast<const char*>(&version),   4);

    out.close();
    return meta;
}

// ===================================================================
//  SSTableReader::open – loads footer + bloom + sparse index into RAM.
// ===================================================================

SSTableMeta SSTableReader::open(const std::string& filepath, uint64_t id) {
    std::ifstream in(filepath, std::ios::binary);
    if (!in.is_open())
        throw std::runtime_error("SSTableReader: cannot open " + filepath);

    // Read footer (last 40 bytes)
    in.seekg(-40, std::ios::end);
    SSTableMeta meta;
    meta.filepath = filepath;
    meta.id       = id;

    in.read(reinterpret_cast<char*>(&meta.data_offset),  8);
    in.read(reinterpret_cast<char*>(&meta.bloom_offset), 8);
    in.read(reinterpret_cast<char*>(&meta.index_offset), 8);
    in.read(reinterpret_cast<char*>(&meta.entry_count),  8);

    uint32_t magic = 0, version = 0;
    in.read(reinterpret_cast<char*>(&magic),   4);
    in.read(reinterpret_cast<char*>(&version), 4);

    if (magic != SSTABLE_MAGIC)
        throw std::runtime_error("SSTableReader: bad magic in " + filepath);

    // Read bloom filter
    size_t bloom_len = static_cast<size_t>(meta.index_offset - meta.bloom_offset);
    std::vector<uint8_t> bloom_data(bloom_len);
    in.seekg(static_cast<std::streamoff>(meta.bloom_offset));
    in.read(reinterpret_cast<char*>(bloom_data.data()),
            static_cast<std::streamsize>(bloom_len));
    meta.bloom = BloomFilter::deserialize(bloom_data.data(), bloom_len);

    // Read sparse index
    in.seekg(0, std::ios::end);
    uint64_t file_size  = static_cast<uint64_t>(in.tellg());
    uint64_t footer_off = file_size - 40;
    uint64_t index_bytes = footer_off - meta.index_offset;

    in.seekg(static_cast<std::streamoff>(meta.index_offset));
    uint64_t bytes_read = 0;
    while (bytes_read < index_bytes) {
        uint32_t kl = 0;
        if (!in.read(reinterpret_cast<char*>(&kl), 4)) break;
        std::string key(kl, '\0');
        if (!in.read(&key[0], kl)) break;
        uint64_t off = 0;
        if (!in.read(reinterpret_cast<char*>(&off), 8)) break;
        SparseIndexEntry ie;
        ie.key         = std::move(key);
        ie.data_offset = off;
        meta.sparse_index.push_back(std::move(ie));
        bytes_read += 4 + kl + 8;
    }

    if (!meta.sparse_index.empty()) {
        meta.min_key = meta.sparse_index.front().key;
        meta.max_key = meta.sparse_index.back().key;
    }

    return meta;
}

// ===================================================================
//  Point lookup: bloom → sparse index binary search → sequential scan
// ===================================================================
Optional<Entry> SSTableReader::get(const SSTableMeta& meta,
                                   const std::string& key) {
    if (!meta.bloom.may_contain(key))
        return Optional<Entry>::none();

    uint64_t scan_start = meta.data_offset;
    uint64_t scan_end   = meta.bloom_offset;

    if (!meta.sparse_index.empty()) {
        // Binary search: find largest index entry with key <= search key
        size_t lo = 0, hi = meta.sparse_index.size();
        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2;
            if (meta.sparse_index[mid].key <= key)
                lo = mid + 1;
            else
                hi = mid;
        }
        // lo is now the first entry with key > search key
        if (lo > 0) {
            scan_start = meta.sparse_index[lo - 1].data_offset;
            if (lo < meta.sparse_index.size())
                scan_end = meta.sparse_index[lo].data_offset;
        }
    }

    std::ifstream in(meta.filepath, std::ios::binary);
    if (!in.is_open()) return Optional<Entry>::none();

    in.seekg(static_cast<std::streamoff>(scan_start));
    while (static_cast<uint64_t>(in.tellg()) < scan_end) {
        Entry entry;
        if (!read_entry(in, entry)) break;
        if (entry.key == key)
            return Optional<Entry>(entry);
        if (entry.key > key)
            break;
    }
    return Optional<Entry>::none();
}

// ===================================================================
//  Range scan: uses sparse index to seek, scans within [start, end].
// ===================================================================
std::vector<Entry> SSTableReader::range_scan(const SSTableMeta& meta,
                                             const std::string& start_key,
                                             const std::string& end_key) {
    if (!meta.sparse_index.empty()) {
        if (meta.min_key > end_key || meta.max_key < start_key)
            return {};
    }

    uint64_t scan_start = meta.data_offset;
    uint64_t scan_end   = meta.bloom_offset;

    if (!meta.sparse_index.empty()) {
        size_t lo = 0, hi = meta.sparse_index.size();
        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2;
            if (meta.sparse_index[mid].key <= start_key)
                lo = mid + 1;
            else
                hi = mid;
        }
        if (lo > 0)
            scan_start = meta.sparse_index[lo - 1].data_offset;
    }

    std::ifstream in(meta.filepath, std::ios::binary);
    if (!in.is_open()) return {};

    in.seekg(static_cast<std::streamoff>(scan_start));
    std::vector<Entry> results;
    while (static_cast<uint64_t>(in.tellg()) < scan_end) {
        Entry e;
        if (!read_entry(in, e)) break;
        if (e.key > end_key) break;
        if (e.key >= start_key)
            results.push_back(std::move(e));
    }
    return results;
}

// ===================================================================
//  Full sequential scan (for compaction).
// ===================================================================
std::vector<Entry> SSTableReader::scan(const std::string& filepath) {
    std::ifstream in(filepath, std::ios::binary);
    if (!in.is_open())
        throw std::runtime_error("SSTableReader::scan: cannot open " + filepath);

    in.seekg(-40, std::ios::end);
    uint64_t data_off = 0, bloom_off = 0;
    in.read(reinterpret_cast<char*>(&data_off),  8);
    in.read(reinterpret_cast<char*>(&bloom_off), 8);

    in.seekg(static_cast<std::streamoff>(data_off));
    std::vector<Entry> entries;
    while (static_cast<uint64_t>(in.tellg()) < bloom_off) {
        Entry e;
        if (!read_entry(in, e)) break;
        entries.push_back(std::move(e));
    }
    return entries;
}

} // namespace lsm
