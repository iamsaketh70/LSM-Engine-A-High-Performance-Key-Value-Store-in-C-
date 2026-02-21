#pragma once

#include <string>
#include <vector>
#include <utility>
#include <chrono>

namespace lsm {

// ---------------------------------------------------------------------------
// LSMQL – LSM Query Language
//
// A purpose-built query language for the LSM key-value store.
// Supports writes, reads, scans, aggregation, batch ops, and metadata.
// ---------------------------------------------------------------------------

enum class QueryType {
    // Write operations
    PUT,
    DELETE_OP,

    // Read operations
    GET,
    EXISTS,

    // Scan operations
    SCAN_ALL,
    SCAN_PREFIX,
    SCAN_RANGE,

    // Key listing
    KEYS_ALL,
    KEYS_PREFIX,
    KEYS_RANGE,

    // Aggregation
    COUNT_ALL,
    COUNT_PREFIX,

    // Batch
    BEGIN_BATCH,
    COMMIT_BATCH,

    // Metadata
    SHOW_STATS,
    SHOW_TABLES,
    SHOW_CONFIG,

    // Explain (optimizer analysis)
    EXPLAIN,

    // System
    HELP,
    CLEAR,
    EXIT_CMD,

    UNKNOWN
};

struct QueryNode {
    QueryType   type       = QueryType::UNKNOWN;
    std::string key;
    std::string value;
    std::string start_key;
    std::string end_key;
    std::string prefix;
    int         limit      = -1;

    // For EXPLAIN, wraps the inner query
    QueryNode*  inner      = nullptr;

    // For batch operations
    std::vector<QueryNode> batch_ops;

    ~QueryNode() { delete inner; }
    QueryNode() = default;
    QueryNode(const QueryNode& o)
        : type(o.type), key(o.key), value(o.value),
          start_key(o.start_key), end_key(o.end_key), prefix(o.prefix),
          limit(o.limit), inner(o.inner ? new QueryNode(*o.inner) : nullptr),
          batch_ops(o.batch_ops) {}
    QueryNode& operator=(const QueryNode& o) {
        if (this != &o) {
            type = o.type; key = o.key; value = o.value;
            start_key = o.start_key; end_key = o.end_key;
            prefix = o.prefix; limit = o.limit;
            delete inner;
            inner = o.inner ? new QueryNode(*o.inner) : nullptr;
            batch_ops = o.batch_ops;
        }
        return *this;
    }
};

// ---------------------------------------------------------------------------
// Query optimizer output
// ---------------------------------------------------------------------------

struct QueryPlan {
    QueryNode                query;
    std::vector<std::string> strategies;
    double                   estimated_cost    = 0.0;
    bool                     uses_bloom_filter = false;
    bool                     uses_sparse_index = false;
    bool                     uses_key_range_pruning = false;
    bool                     uses_batch_coalescing  = false;
    int                      sstables_to_scan  = 0;
    int                      sstables_pruned   = 0;

    std::string format() const;
};

// ---------------------------------------------------------------------------
// Query execution result
// ---------------------------------------------------------------------------

struct QueryResult {
    bool        success = true;
    std::string error;

    // For GET / EXISTS
    std::string single_value;
    bool        found = false;

    // For SCAN / KEYS
    std::vector<std::pair<std::string, std::string>> rows;
    std::vector<std::string> keys;

    // For COUNT
    size_t count = 0;

    // For SHOW commands
    std::vector<std::pair<std::string, std::string>> info;

    // For EXPLAIN
    std::string plan_text;

    // Timing
    double elapsed_ms = 0.0;

    // Human-readable display of the result
    std::string format() const;
};

const char* query_type_name(QueryType t);

} // namespace lsm
