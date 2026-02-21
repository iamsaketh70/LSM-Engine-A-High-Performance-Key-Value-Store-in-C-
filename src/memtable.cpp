#include "memtable.h"

namespace lsm {

MemTable::MemTable(size_t max_bytes) : max_bytes_(max_bytes) {}

void MemTable::put(const std::string& key, const std::string& value,
                   uint64_t seq) {
    skiplist_.insert(key, value, OpType::PUT, seq);
}

void MemTable::remove(const std::string& key, uint64_t seq) {
    skiplist_.insert(key, "", OpType::DEL, seq);
}

Optional<Entry> MemTable::get(const std::string& key) const {
    return skiplist_.find(key);
}

std::vector<Entry> MemTable::range_scan(const std::string& start_key,
                                        const std::string& end_key) const {
    return skiplist_.range_scan(start_key, end_key);
}

std::vector<Entry> MemTable::prefix_scan(const std::string& prefix) const {
    return skiplist_.prefix_scan(prefix);
}

bool MemTable::is_full() const {
    return skiplist_.approximate_memory() >= max_bytes_;
}

size_t MemTable::approximate_size() const {
    return skiplist_.approximate_memory();
}

size_t MemTable::entry_count() const {
    return skiplist_.count();
}

std::vector<Entry> MemTable::drain() const {
    return skiplist_.get_all_entries();
}

} // namespace lsm
