#pragma once

#include "common.h"
#include <vector>
#include <random>
#include <mutex>

namespace lsm {

// ---------------------------------------------------------------------------
// Skip List – O(log n) expected insert / lookup / scan.
//
// Thread safety is provided by an external mutex owned by the caller
// (typically the MemTable or the engine).
// ---------------------------------------------------------------------------
class SkipList {
public:
    SkipList();
    ~SkipList();

    SkipList(const SkipList&) = delete;
    SkipList& operator=(const SkipList&) = delete;

    void insert(const std::string& key, const std::string& value,
                OpType op, uint64_t sequence);

    Optional<Entry> find(const std::string& key) const;

    std::vector<Entry> get_all_entries() const;
    std::vector<Entry> range_scan(const std::string& start_key,
                                  const std::string& end_key) const;
    std::vector<Entry> prefix_scan(const std::string& prefix) const;

    size_t approximate_memory() const { return mem_usage_; }
    size_t count()              const { return count_; }

    void clear();

private:
    struct Node {
        Entry                entry;
        std::vector<Node*>   forward;

        explicit Node(int level)
            : forward(static_cast<size_t>(level + 1), nullptr) {}

        Node(const std::string& k, const std::string& v,
             OpType op, uint64_t seq, int level)
            : forward(static_cast<size_t>(level + 1), nullptr)
        {
            entry.key      = k;
            entry.value    = v;
            entry.op       = op;
            entry.sequence = seq;
        }
    };

    Node*               header_;
    int                 current_level_;
    size_t              count_;
    size_t              mem_usage_;
    mutable std::mt19937 rng_;

    int  random_level();
    void free_list();
};

} // namespace lsm
