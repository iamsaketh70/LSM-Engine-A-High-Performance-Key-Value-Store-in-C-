#pragma once

#include "query_lang.h"
#include "lsm_engine.h"

namespace lsm {

// ---------------------------------------------------------------------------
// QueryOptimizer – analyzes a QueryNode against current engine state
// and produces an optimized QueryPlan with strategy annotations.
//
// Optimization strategies applied:
//   • Bloom filter pre-check for point lookups (GET, EXISTS)
//   • Key range pruning: skip SSTables whose [min,max] doesn't overlap
//   • Sparse index seek: jump to approximate offset within SSTables
//   • Prefix-to-range conversion: prefix "abc" → range ["abc", "abc\xff"]
//   • Batch coalescing: sort + dedup batch writes by key
//   • Limit push-down: stop scanning after LIMIT rows collected
//   • Cost estimation based on memtable + SSTable count
// ---------------------------------------------------------------------------

class QueryOptimizer {
public:
    explicit QueryOptimizer(LSMEngine& engine);

    QueryPlan optimize(const QueryNode& query);

private:
    LSMEngine& engine_;

    QueryPlan optimize_point_lookup(const QueryNode& query);
    QueryPlan optimize_range_scan(const QueryNode& query);
    QueryPlan optimize_prefix_scan(const QueryNode& query);
    QueryPlan optimize_full_scan(const QueryNode& query);
    QueryPlan optimize_count(const QueryNode& query);
    QueryPlan optimize_batch(const QueryNode& query);
    QueryPlan optimize_write(const QueryNode& query);

    int  estimate_sstables_in_range(const std::string& start, const std::string& end) const;
    int  total_sstable_count() const;
};

} // namespace lsm
