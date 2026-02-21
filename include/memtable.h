#pragma once

#include "skiplist.h"
#include <string>
#include <vector>
#include <mutex>

namespace lsm {

// ---------------------------------------------------------------------------
// MemTable – in-memory sorted buffer backed by a SkipList.
//
// Accepts put / delete operations and flushes to an SSTable when the
// approximate memory usage exceeds the configured threshold.
// Thread safety is managed by a mutex held by the engine.
// ---------------------------------------------------------------------------
class MemTable {
public:
    explicit MemTable(size_t max_bytes = DEFAULT_MEMTABLE_SIZE_BYTES);

    void put(const std::string& key, const std::string& value, uint64_t seq);
    void remove(const std::string& key, uint64_t seq);

    Optional<Entry> get(const std::string& key) const;

    std::vector<Entry> range_scan(const std::string& start_key,
                                  const std::string& end_key) const;
    std::vector<Entry> prefix_scan(const std::string& prefix) const;

    bool   is_full()          const;
    size_t approximate_size() const;
    size_t entry_count()      const;

    std::vector<Entry> drain() const;

private:
    SkipList skiplist_;
    size_t   max_bytes_;
};

} // namespace lsm
