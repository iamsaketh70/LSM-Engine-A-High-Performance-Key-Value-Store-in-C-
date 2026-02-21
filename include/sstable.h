#pragma once

#include "bloom_filter.h"
#include "common.h"
#include <string>
#include <vector>
#include <cstdint>

namespace lsm {

// ---------------------------------------------------------------------------
// SSTable file format (binary, little-endian):
//
//  ┌───────────────────────────┐  offset 0
//  │  Data Block               │  sorted Entry records
//  │   [key_len:4][val_len:4]  │
//  │   [op:1][seq:8]           │
//  │   [key][value]            │
//  │   … repeated …            │
//  ├───────────────────────────┤  bloom_offset
//  │  Bloom Filter Block       │
//  ├───────────────────────────┤  index_offset
//  │  Sparse Index Block       │
//  │   [key_len:4][key]        │
//  │   [data_offset:8]         │
//  │   … repeated …            │
//  ├───────────────────────────┤  footer_offset
//  │  Footer  (40 bytes)       │
//  │   [data_offset    : 8]    │
//  │   [bloom_offset   : 8]    │
//  │   [index_offset   : 8]    │
//  │   [entry_count    : 8]    │
//  │   [magic          : 4]    │
//  │   [version        : 4]    │
//  └───────────────────────────┘
// ---------------------------------------------------------------------------

struct SparseIndexEntry {
    std::string key;
    uint64_t    data_offset;
};

struct SSTableMeta {
    std::string                     filepath;
    uint64_t                        id;
    uint64_t                        entry_count;
    uint64_t                        data_offset;
    uint64_t                        bloom_offset;
    uint64_t                        index_offset;
    BloomFilter                     bloom;
    std::vector<SparseIndexEntry>   sparse_index;
    std::string                     min_key;
    std::string                     max_key;
};

class SSTableWriter {
public:
    static SSTableMeta write(const std::string& filepath,
                             uint64_t id,
                             const std::vector<Entry>& entries,
                             int bloom_bits_per_key  = DEFAULT_BLOOM_BITS_PER_KEY,
                             int sparse_interval     = DEFAULT_SPARSE_INDEX_INTERVAL);
};

class SSTableReader {
public:
    static SSTableMeta     open(const std::string& filepath, uint64_t id);
    static Optional<Entry> get(const SSTableMeta& meta, const std::string& key);
    static std::vector<Entry> scan(const std::string& filepath);
    static std::vector<Entry> range_scan(const SSTableMeta& meta,
                                         const std::string& start_key,
                                         const std::string& end_key);
};

} // namespace lsm
