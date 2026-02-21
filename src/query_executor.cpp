#include "query_executor.h"
#include "query_parser.h"
#include <algorithm>
#include <chrono>
#include <sstream>
#include <iomanip>

namespace lsm {

// ===================================================================
//  QueryResult formatting
// ===================================================================

std::string QueryResult::format() const {
    std::ostringstream os;

    if (!success) {
        os << "ERROR: " << error << "\n";
        return os.str();
    }

    if (!plan_text.empty()) {
        os << plan_text;
        return os.str();
    }

    // Single value result (GET / EXISTS / PUT)
    if (!single_value.empty() && rows.empty() && keys.empty() && info.empty()) {
        if (found)
            os << "\"" << single_value << "\"\n";
        else
            os << single_value << "\n";
    } else if (!rows.empty()) {
        // Table display for scan results
        size_t max_key = 3, max_val = 5;
        for (size_t i = 0; i < rows.size(); ++i) {
            max_key = std::max(max_key, rows[i].first.size());
            max_val = std::max(max_val, rows[i].second.size());
        }
        max_key = std::min(max_key, static_cast<size_t>(40));
        max_val = std::min(max_val, static_cast<size_t>(60));

        std::string sep = "+-" + std::string(max_key, '-') + "-+-" +
                          std::string(max_val, '-') + "-+\n";

        os << sep;
        os << "| " << std::left << std::setw(static_cast<int>(max_key)) << "Key"
           << " | " << std::setw(static_cast<int>(max_val)) << "Value" << " |\n";
        os << sep;
        for (size_t i = 0; i < rows.size(); ++i) {
            std::string k = rows[i].first;
            std::string v = rows[i].second;
            if (k.size() > max_key) k = k.substr(0, max_key - 3) + "...";
            if (v.size() > max_val) v = v.substr(0, max_val - 3) + "...";
            os << "| " << std::left << std::setw(static_cast<int>(max_key)) << k
               << " | " << std::setw(static_cast<int>(max_val)) << v << " |\n";
        }
        os << sep;
        os << "(" << rows.size() << " row" << (rows.size() != 1 ? "s" : "") << ")";
    } else if (!keys.empty()) {
        for (size_t i = 0; i < keys.size(); ++i)
            os << "  " << keys[i] << "\n";
        os << "(" << keys.size() << " key" << (keys.size() != 1 ? "s" : "") << ")";
    } else if (!info.empty()) {
        size_t max_label = 0;
        for (size_t i = 0; i < info.size(); ++i)
            max_label = std::max(max_label, info[i].first.size());

        std::string sep = "+-" + std::string(max_label, '-') + "-+-" +
                          std::string(20, '-') + "-+\n";
        os << sep;
        for (size_t i = 0; i < info.size(); ++i) {
            os << "| " << std::left << std::setw(static_cast<int>(max_label))
               << info[i].first << " | " << std::setw(20) << info[i].second << " |\n";
        }
        os << sep;
    } else if (count > 0 || found) {
        // count result displayed elsewhere
    }

    return os.str();
}

// ===================================================================
//  QueryExecutor
// ===================================================================

QueryExecutor::QueryExecutor(LSMEngine& engine, QueryOptimizer& optimizer)
    : engine_(engine), optimizer_(optimizer) {}

QueryResult QueryExecutor::execute(const std::string& input) {
    std::string error;
    QueryNode query = QueryParser::parse(input, error);

    if (!error.empty()) {
        QueryResult r;
        r.success = false;
        r.error = error;
        return r;
    }

    if (query.type == QueryType::UNKNOWN && query.key.empty()) {
        QueryResult r;
        return r;
    }

    return execute(query);
}

QueryResult QueryExecutor::execute(const QueryNode& query) {
    auto start = std::chrono::high_resolution_clock::now();

    QueryResult result;

    if (batch_mode_ && query.type != QueryType::COMMIT_BATCH &&
        query.type != QueryType::EXIT_CMD && query.type != QueryType::HELP) {
        if (query.type == QueryType::PUT || query.type == QueryType::DELETE_OP) {
            add_to_batch(query);
            result.success = true;
            result.found = true;
            result.single_value = "Queued (" +
                std::to_string(batch_ops_.size()) + " ops in batch)";
            return result;
        }
    }

    switch (query.type) {
        case QueryType::PUT:           result = exec_put(query); break;
        case QueryType::GET:           result = exec_get(query); break;
        case QueryType::DELETE_OP:     result = exec_delete(query); break;
        case QueryType::EXISTS:        result = exec_exists(query); break;
        case QueryType::SCAN_ALL:      result = exec_scan_all(query); break;
        case QueryType::SCAN_PREFIX:   result = exec_scan_prefix(query); break;
        case QueryType::SCAN_RANGE:    result = exec_scan_range(query); break;
        case QueryType::KEYS_ALL:
        case QueryType::KEYS_PREFIX:
        case QueryType::KEYS_RANGE:    result = exec_keys(query); break;
        case QueryType::COUNT_ALL:
        case QueryType::COUNT_PREFIX:  result = exec_count(query); break;
        case QueryType::SHOW_STATS:    result = exec_show_stats(); break;
        case QueryType::SHOW_TABLES:   result = exec_show_tables(); break;
        case QueryType::SHOW_CONFIG:   result = exec_show_config(); break;
        case QueryType::EXPLAIN:       result = exec_explain(query); break;
        case QueryType::BEGIN_BATCH: {
            begin_batch();
            result.success = true;
            result.found = true;
            result.single_value = "Batch mode started. Use PUT/DELETE, then COMMIT.";
            break;
        }
        case QueryType::COMMIT_BATCH:  result = commit_batch(); break;
        case QueryType::HELP:          result = exec_help(); break;
        case QueryType::CLEAR:
        case QueryType::EXIT_CMD: {
            result.success = true;
            break;
        }
        default: {
            result.success = false;
            result.error = "Unknown query type";
            break;
        }
    }

    auto end = std::chrono::high_resolution_clock::now();
    result.elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();
    return result;
}

void QueryExecutor::begin_batch() {
    batch_mode_ = true;
    batch_ops_.clear();
}

void QueryExecutor::add_to_batch(const QueryNode& query) {
    batch_ops_.push_back(query);
}

QueryResult QueryExecutor::commit_batch() {
    QueryResult result;

    if (!batch_mode_) {
        result.success = false;
        result.error = "Not in batch mode. Use BEGIN first.";
        return result;
    }

    // Coalesce: keep only the latest operation per key
    std::vector<QueryNode> coalesced;
    std::vector<std::string> seen_keys;
    for (int i = static_cast<int>(batch_ops_.size()) - 1; i >= 0; --i) {
        bool found = false;
        for (size_t j = 0; j < seen_keys.size(); ++j) {
            if (seen_keys[j] == batch_ops_[i].key) {
                found = true;
                break;
            }
        }
        if (!found) {
            coalesced.push_back(batch_ops_[i]);
            seen_keys.push_back(batch_ops_[i].key);
        }
    }
    std::reverse(coalesced.begin(), coalesced.end());

    // Sort by key for cache locality
    std::sort(coalesced.begin(), coalesced.end(),
              [](const QueryNode& a, const QueryNode& b) {
                  return a.key < b.key;
              });

    size_t executed = 0;
    for (size_t i = 0; i < coalesced.size(); ++i) {
        if (coalesced[i].type == QueryType::PUT)
            engine_.put(coalesced[i].key, coalesced[i].value);
        else if (coalesced[i].type == QueryType::DELETE_OP)
            engine_.del(coalesced[i].key);
        ++executed;
    }

    batch_mode_ = false;
    result.success = true;
    result.found = true;

    std::ostringstream os;
    os << "Batch committed: " << executed << " operations executed";
    if (executed < batch_ops_.size())
        os << " (" << (batch_ops_.size() - executed) << " coalesced)";
    result.single_value = os.str();

    batch_ops_.clear();
    return result;
}

// ===================================================================
//  Individual command execution
// ===================================================================

QueryResult QueryExecutor::exec_put(const QueryNode& q) {
    QueryResult r;
    try {
        engine_.put(q.key, q.value);
        r.success = true;
        r.found = true;
        r.single_value = "OK";
    } catch (const std::exception& e) {
        r.success = false;
        r.error = e.what();
    }
    return r;
}

QueryResult QueryExecutor::exec_get(const QueryNode& q) {
    QueryResult r;
    try {
        Optional<std::string> val = engine_.get(q.key);
        r.success = true;
        if (val.has_value()) {
            r.found = true;
            r.single_value = *val;
        } else {
            r.found = false;
            r.single_value = "(not found)";
        }
    } catch (const std::exception& e) {
        r.success = false;
        r.error = e.what();
    }
    return r;
}

QueryResult QueryExecutor::exec_delete(const QueryNode& q) {
    QueryResult r;
    try {
        engine_.del(q.key);
        r.success = true;
        r.found = true;
        r.single_value = "OK";
    } catch (const std::exception& e) {
        r.success = false;
        r.error = e.what();
    }
    return r;
}

QueryResult QueryExecutor::exec_exists(const QueryNode& q) {
    QueryResult r;
    try {
        r.success = true;
        r.found = engine_.exists(q.key);
        r.single_value = r.found ? "true" : "false";
    } catch (const std::exception& e) {
        r.success = false;
        r.error = e.what();
    }
    return r;
}

QueryResult QueryExecutor::exec_scan_all(const QueryNode& q) {
    QueryResult r;
    try {
        r.rows = engine_.scan("", "\xff\xff\xff\xff", q.limit);
        r.success = true;
        r.count = r.rows.size();
    } catch (const std::exception& e) {
        r.success = false;
        r.error = e.what();
    }
    return r;
}

QueryResult QueryExecutor::exec_scan_prefix(const QueryNode& q) {
    QueryResult r;
    try {
        r.rows = engine_.prefix_scan(q.prefix, q.limit);
        r.success = true;
        r.count = r.rows.size();
    } catch (const std::exception& e) {
        r.success = false;
        r.error = e.what();
    }
    return r;
}

QueryResult QueryExecutor::exec_scan_range(const QueryNode& q) {
    QueryResult r;
    try {
        r.rows = engine_.scan(q.start_key, q.end_key, q.limit);
        r.success = true;
        r.count = r.rows.size();
    } catch (const std::exception& e) {
        r.success = false;
        r.error = e.what();
    }
    return r;
}

QueryResult QueryExecutor::exec_keys(const QueryNode& q) {
    QueryResult r;
    try {
        if (q.type == QueryType::KEYS_PREFIX) {
            auto rows = engine_.prefix_scan(q.prefix, q.limit);
            for (size_t i = 0; i < rows.size(); ++i)
                r.keys.push_back(rows[i].first);
        } else if (q.type == QueryType::KEYS_RANGE) {
            r.keys = engine_.list_keys(q.start_key, q.end_key, q.limit);
        } else {
            r.keys = engine_.list_keys("", "\xff\xff\xff\xff", q.limit);
        }
        r.success = true;
        r.count = r.keys.size();
    } catch (const std::exception& e) {
        r.success = false;
        r.error = e.what();
    }
    return r;
}

QueryResult QueryExecutor::exec_count(const QueryNode& q) {
    QueryResult r;
    try {
        if (q.type == QueryType::COUNT_PREFIX)
            r.count = engine_.count_keys(q.prefix);
        else
            r.count = engine_.count_keys("");
        r.success = true;
        r.found = true;
        r.single_value = std::to_string(r.count);
    } catch (const std::exception& e) {
        r.success = false;
        r.error = e.what();
    }
    return r;
}

QueryResult QueryExecutor::exec_show_stats() {
    QueryResult r;
    r.success = true;
    r.info.push_back(std::make_pair("SSTables on disk",
                     std::to_string(engine_.sstable_count())));
    r.info.push_back(std::make_pair("Sequence number",
                     std::to_string(engine_.sequence_number())));
    r.info.push_back(std::make_pair("Total keys (approx)",
                     std::to_string(engine_.count_keys(""))));
    return r;
}

QueryResult QueryExecutor::exec_show_tables() {
    QueryResult r;
    r.success = true;
    size_t count = engine_.sstable_count();
    r.info.push_back(std::make_pair("SSTable count", std::to_string(count)));
    r.info.push_back(std::make_pair("Data directory", engine_.options().data_dir));
    return r;
}

QueryResult QueryExecutor::exec_show_config() {
    QueryResult r;
    r.success = true;
    const EngineOptions& opts = engine_.options();
    r.info.push_back(std::make_pair("Data directory", opts.data_dir));
    r.info.push_back(std::make_pair("MemTable size",
                     std::to_string(opts.memtable_size_bytes / 1024 / 1024) + " MB"));
    r.info.push_back(std::make_pair("Bloom bits/key",
                     std::to_string(opts.bloom_bits_per_key)));
    r.info.push_back(std::make_pair("Sparse index interval",
                     std::to_string(opts.sparse_index_interval)));
    r.info.push_back(std::make_pair("Compaction threshold",
                     std::to_string(opts.compaction_threshold)));
    return r;
}

QueryResult QueryExecutor::exec_explain(const QueryNode& q) {
    QueryResult r;
    r.success = true;
    if (q.inner) {
        QueryPlan plan = optimizer_.optimize(*q.inner);
        r.plan_text = plan.format();
    } else {
        r.plan_text = "No query to explain.\n";
    }
    return r;
}

QueryResult QueryExecutor::exec_help() {
    QueryResult r;
    r.success = true;
    std::ostringstream os;
    os << "=================================================================\n"
       << "                    LSMQL - Query Language                        \n"
       << "=================================================================\n"
       << "\n"
       << "  WRITE OPERATIONS:\n"
       << "    PUT <key> <value>           Insert or update a key-value pair\n"
       << "    DELETE <key>                Delete a key (writes tombstone)\n"
       << "\n"
       << "  READ OPERATIONS:\n"
       << "    GET <key>                   Retrieve value by key\n"
       << "    EXISTS <key>                Check if a key exists\n"
       << "\n"
       << "  SCAN OPERATIONS:\n"
       << "    SCAN ALL [LIMIT n]          Scan all key-value pairs\n"
       << "    SCAN PREFIX <pfx> [LIMIT n] Scan by key prefix\n"
       << "    SCAN RANGE <s> <e> [LIMIT n] Range scan [start, end]\n"
       << "\n"
       << "  KEY LISTING:\n"
       << "    KEYS [LIMIT n]              List all keys\n"
       << "    KEYS PREFIX <pfx> [LIMIT n] Keys matching prefix\n"
       << "    KEYS RANGE <s> <e> [LIMIT n] Keys in range\n"
       << "\n"
       << "  AGGREGATION:\n"
       << "    COUNT ALL                   Count all entries\n"
       << "    COUNT PREFIX <prefix>       Count entries by prefix\n"
       << "\n"
       << "  BATCH OPERATIONS:\n"
       << "    BEGIN                       Start a batch\n"
       << "    COMMIT                      Execute all batched operations\n"
       << "\n"
       << "  METADATA:\n"
       << "    SHOW STATS                  Engine statistics\n"
       << "    SHOW TABLES                 SSTable information\n"
       << "    SHOW CONFIG                 Engine configuration\n"
       << "\n"
       << "  OPTIMIZER:\n"
       << "    EXPLAIN <query>             Show query execution plan\n"
       << "\n"
       << "  SYSTEM:\n"
       << "    HELP                        Show this help\n"
       << "    CLEAR                       Clear screen\n"
       << "    EXIT / QUIT                 Exit the shell\n"
       << "\n"
       << "  NOTES:\n"
       << "    - Keys and values can be quoted: PUT \"my key\" \"my value\"\n"
       << "    - Or unquoted if no spaces:      PUT user:1001 Alice\n"
       << "    - Aliases: SET/INSERT=PUT, SELECT/READ=GET, DEL/REMOVE=DELETE\n"
       << "=================================================================\n";
    r.plan_text = os.str();
    return r;
}

} // namespace lsm
