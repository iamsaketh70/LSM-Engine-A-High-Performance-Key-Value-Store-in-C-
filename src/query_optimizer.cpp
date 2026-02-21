#include "query_optimizer.h"
#include <sstream>
#include <algorithm>

namespace lsm {

// ===================================================================
//  QueryPlan formatting
// ===================================================================

std::string QueryPlan::format() const {
    std::ostringstream os;
    os << "Query Plan:\n";
    os << "  Type: " << query_type_name(query.type) << "\n";

    if (!query.key.empty())
        os << "  Key: \"" << query.key << "\"\n";
    if (!query.prefix.empty())
        os << "  Prefix: \"" << query.prefix << "\"\n";
    if (!query.start_key.empty())
        os << "  Range: [\"" << query.start_key << "\", \"" << query.end_key << "\"]\n";
    if (query.limit > 0)
        os << "  Limit: " << query.limit << "\n";

    os << "  Strategies:\n";
    for (size_t i = 0; i < strategies.size(); ++i)
        os << "    " << (i + 1) << ". " << strategies[i] << "\n";

    os << "  Optimizations:\n";
    if (uses_bloom_filter)
        os << "    [x] Bloom filter pre-check\n";
    if (uses_sparse_index)
        os << "    [x] Sparse index seek\n";
    if (uses_key_range_pruning)
        os << "    [x] Key range pruning (skip " << sstables_pruned << " SSTables)\n";
    if (uses_batch_coalescing)
        os << "    [x] Batch write coalescing\n";

    os << "  SSTables to scan: " << sstables_to_scan;
    if (sstables_pruned > 0)
        os << " (pruned " << sstables_pruned << " out of "
           << (sstables_to_scan + sstables_pruned) << ")";
    os << "\n";

    std::string cost_label = "TRIVIAL";
    if (estimated_cost > 100.0)      cost_label = "VERY HIGH";
    else if (estimated_cost > 50.0)  cost_label = "HIGH";
    else if (estimated_cost > 20.0)  cost_label = "MEDIUM";
    else if (estimated_cost > 5.0)   cost_label = "LOW";

    os << "  Estimated Cost: " << cost_label
       << " (" << static_cast<int>(estimated_cost) << ")\n";

    return os.str();
}

const char* query_type_name(QueryType t) {
    switch (t) {
        case QueryType::PUT:           return "PUT (Write)";
        case QueryType::DELETE_OP:     return "DELETE (Write Tombstone)";
        case QueryType::GET:           return "GET (Point Lookup)";
        case QueryType::EXISTS:        return "EXISTS (Point Lookup)";
        case QueryType::SCAN_ALL:      return "SCAN ALL (Full Scan)";
        case QueryType::SCAN_PREFIX:   return "SCAN PREFIX (Prefix Scan)";
        case QueryType::SCAN_RANGE:    return "SCAN RANGE (Range Scan)";
        case QueryType::KEYS_ALL:      return "KEYS ALL (Full Key Listing)";
        case QueryType::KEYS_PREFIX:   return "KEYS PREFIX (Prefix Key Listing)";
        case QueryType::KEYS_RANGE:    return "KEYS RANGE (Range Key Listing)";
        case QueryType::COUNT_ALL:     return "COUNT ALL (Full Count)";
        case QueryType::COUNT_PREFIX:  return "COUNT PREFIX (Prefix Count)";
        case QueryType::BEGIN_BATCH:   return "BEGIN (Batch Start)";
        case QueryType::COMMIT_BATCH:  return "COMMIT (Batch Execute)";
        case QueryType::SHOW_STATS:    return "SHOW STATS";
        case QueryType::SHOW_TABLES:   return "SHOW TABLES";
        case QueryType::SHOW_CONFIG:   return "SHOW CONFIG";
        case QueryType::EXPLAIN:       return "EXPLAIN";
        case QueryType::HELP:          return "HELP";
        case QueryType::CLEAR:         return "CLEAR";
        case QueryType::EXIT_CMD:      return "EXIT";
        default:                       return "UNKNOWN";
    }
}

// ===================================================================
//  QueryOptimizer
// ===================================================================

QueryOptimizer::QueryOptimizer(LSMEngine& engine) : engine_(engine) {}

int QueryOptimizer::total_sstable_count() const {
    return static_cast<int>(engine_.sstable_count());
}

int QueryOptimizer::estimate_sstables_in_range(const std::string& /*start*/,
                                                const std::string& /*end*/) const {
    // Without direct access to SSTable metadata from outside the engine,
    // we estimate conservatively. In a production system, the optimizer
    // would have access to the SSTable manifest.
    int total = total_sstable_count();
    // Assume ~60% of SSTables might overlap with any given range
    return std::max(1, static_cast<int>(total * 0.6));
}

QueryPlan QueryOptimizer::optimize(const QueryNode& query) {
    switch (query.type) {
        case QueryType::GET:
        case QueryType::EXISTS:
            return optimize_point_lookup(query);

        case QueryType::SCAN_RANGE:
        case QueryType::KEYS_RANGE:
            return optimize_range_scan(query);

        case QueryType::SCAN_PREFIX:
        case QueryType::KEYS_PREFIX:
        case QueryType::COUNT_PREFIX:
            return optimize_prefix_scan(query);

        case QueryType::SCAN_ALL:
        case QueryType::KEYS_ALL:
        case QueryType::COUNT_ALL:
            return optimize_full_scan(query);

        case QueryType::PUT:
        case QueryType::DELETE_OP:
            return optimize_write(query);

        case QueryType::BEGIN_BATCH:
        case QueryType::COMMIT_BATCH:
            return optimize_batch(query);

        default: {
            QueryPlan plan;
            plan.query = query;
            plan.estimated_cost = 0;
            plan.strategies.push_back("Direct execution (no optimization needed)");
            return plan;
        }
    }
}

QueryPlan QueryOptimizer::optimize_point_lookup(const QueryNode& query) {
    QueryPlan plan;
    plan.query = query;

    int sst_count = total_sstable_count();

    plan.strategies.push_back("Check active MemTable (O(log n) skip list lookup)");
    plan.strategies.push_back("Check immutable MemTables awaiting flush");

    plan.uses_bloom_filter = true;
    plan.strategies.push_back(
        "Bloom filter pre-check on " + std::to_string(sst_count) +
        " SSTables (~1% false positive rate)");

    plan.uses_sparse_index = true;
    plan.strategies.push_back(
        "Sparse index binary search to narrow disk scan range");

    plan.strategies.push_back("Early termination on first match (newest-first order)");

    plan.sstables_to_scan = sst_count;
    plan.sstables_pruned = 0;

    // Cost: memtable check is ~1, each SSTable with bloom is ~0.1 (bloom reject), ~3 if read
    plan.estimated_cost = 1.0 + sst_count * 0.5;

    return plan;
}

QueryPlan QueryOptimizer::optimize_range_scan(const QueryNode& query) {
    QueryPlan plan;
    plan.query = query;

    int sst_count = total_sstable_count();
    int estimated_in_range = estimate_sstables_in_range(query.start_key, query.end_key);
    int pruned = sst_count - estimated_in_range;

    plan.strategies.push_back("Range scan active MemTable [" +
                              query.start_key + ", " + query.end_key + "]");
    plan.strategies.push_back("Range scan immutable MemTables");

    plan.uses_key_range_pruning = true;
    plan.sstables_pruned = std::max(0, pruned);
    plan.strategies.push_back(
        "Key range pruning: skip SSTables outside [\"" +
        query.start_key + "\", \"" + query.end_key + "\"]");

    plan.uses_sparse_index = true;
    plan.strategies.push_back("Sparse index seek to starting position in each SSTable");

    plan.strategies.push_back("Multi-source merge: deduplicate by key, keep newest version");

    if (query.limit > 0) {
        plan.strategies.push_back("Apply LIMIT " + std::to_string(query.limit) +
                                  " (early termination)");
    }

    plan.sstables_to_scan = estimated_in_range;
    plan.estimated_cost = 2.0 + estimated_in_range * 5.0;
    if (query.limit > 0)
        plan.estimated_cost *= 0.5;

    return plan;
}

QueryPlan QueryOptimizer::optimize_prefix_scan(const QueryNode& query) {
    QueryPlan plan;
    plan.query = query;

    std::string start = query.prefix;
    std::string end = query.prefix + "\xff";

    int sst_count = total_sstable_count();
    int estimated_in_range = estimate_sstables_in_range(start, end);
    int pruned = sst_count - estimated_in_range;

    plan.strategies.push_back("Convert prefix \"" + query.prefix +
                              "\" to range [\"" + start + "\", \"" + start + "\\xff\"]");

    plan.strategies.push_back("Prefix scan active MemTable");
    plan.strategies.push_back("Prefix scan immutable MemTables");

    plan.uses_key_range_pruning = true;
    plan.sstables_pruned = std::max(0, pruned);
    plan.strategies.push_back("Key range pruning on SSTables");

    plan.uses_sparse_index = true;
    plan.strategies.push_back("Sparse index seek to prefix start in each SSTable");

    plan.strategies.push_back("Multi-source merge with deduplication");

    if (query.limit > 0) {
        plan.strategies.push_back("Apply LIMIT " + std::to_string(query.limit));
    }

    plan.sstables_to_scan = estimated_in_range;
    plan.estimated_cost = 2.0 + estimated_in_range * 4.0;

    return plan;
}

QueryPlan QueryOptimizer::optimize_full_scan(const QueryNode& query) {
    QueryPlan plan;
    plan.query = query;

    int sst_count = total_sstable_count();

    plan.strategies.push_back("Full scan active MemTable");
    plan.strategies.push_back("Full scan immutable MemTables");
    plan.strategies.push_back("Sequential read of all " + std::to_string(sst_count) +
                              " SSTables");
    plan.strategies.push_back("Multi-source merge with deduplication");

    if (query.limit > 0)
        plan.strategies.push_back("Apply LIMIT " + std::to_string(query.limit) +
                                  " (early termination)");

    plan.sstables_to_scan = sst_count;
    plan.estimated_cost = 5.0 + sst_count * 10.0;

    return plan;
}

QueryPlan QueryOptimizer::optimize_write(const QueryNode& query) {
    QueryPlan plan;
    plan.query = query;

    plan.strategies.push_back("Append to Write-Ahead Log (durability)");
    plan.strategies.push_back("Insert into active MemTable (O(log n) skip list)");
    plan.strategies.push_back("Auto-flush if MemTable exceeds threshold");

    plan.estimated_cost = 1.0;
    return plan;
}

QueryPlan QueryOptimizer::optimize_batch(const QueryNode& query) {
    QueryPlan plan;
    plan.query = query;

    if (query.type == QueryType::COMMIT_BATCH) {
        plan.uses_batch_coalescing = true;
        plan.strategies.push_back("Sort batch operations by key for cache locality");
        plan.strategies.push_back("Coalesce duplicate key operations (keep latest)");
        plan.strategies.push_back("Sequential WAL writes for entire batch");
        plan.strategies.push_back("Single flush check after batch completes");
        plan.estimated_cost = 2.0;
    } else {
        plan.strategies.push_back("Enter batch mode (operations buffered)");
        plan.estimated_cost = 0.0;
    }

    return plan;
}

} // namespace lsm
