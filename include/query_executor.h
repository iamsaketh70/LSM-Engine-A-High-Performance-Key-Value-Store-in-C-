#pragma once

#include "query_lang.h"
#include "query_optimizer.h"
#include "lsm_engine.h"
#include <vector>
#include <string>

namespace lsm {

// ---------------------------------------------------------------------------
// QueryExecutor – executes an optimized QueryPlan against the LSMEngine.
//
// Bridges the parsed/optimized query to the underlying engine API.
// Handles timing, formatting, and batch execution.
// ---------------------------------------------------------------------------

class QueryExecutor {
public:
    explicit QueryExecutor(LSMEngine& engine, QueryOptimizer& optimizer);

    QueryResult execute(const std::string& input);
    QueryResult execute(const QueryNode& query);

    // Batch mode: accumulate operations between BEGIN and COMMIT
    bool is_batch_mode() const { return batch_mode_; }
    void begin_batch();
    QueryResult commit_batch();
    void add_to_batch(const QueryNode& query);

private:
    LSMEngine&      engine_;
    QueryOptimizer& optimizer_;
    bool            batch_mode_ = false;
    std::vector<QueryNode> batch_ops_;

    QueryResult exec_put(const QueryNode& q);
    QueryResult exec_get(const QueryNode& q);
    QueryResult exec_delete(const QueryNode& q);
    QueryResult exec_exists(const QueryNode& q);
    QueryResult exec_scan_all(const QueryNode& q);
    QueryResult exec_scan_prefix(const QueryNode& q);
    QueryResult exec_scan_range(const QueryNode& q);
    QueryResult exec_keys(const QueryNode& q);
    QueryResult exec_count(const QueryNode& q);
    QueryResult exec_show_stats();
    QueryResult exec_show_tables();
    QueryResult exec_show_config();
    QueryResult exec_explain(const QueryNode& q);
    QueryResult exec_help();
};

} // namespace lsm
