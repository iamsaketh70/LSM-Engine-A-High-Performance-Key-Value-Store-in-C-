#include "lsm_engine.h"
#include <algorithm>
#include <iostream>
#include <map>
#include <regex>

namespace lsm {

// ===================================================================
//  Construction / lifecycle
// ===================================================================

LSMEngine::LSMEngine(const EngineOptions& opts)
    : opts_(opts), sequence_(0), next_sstable_id_(1), running_(false) {}

LSMEngine::~LSMEngine() { close(); }

void LSMEngine::open() {
    if (running_) return;

    ensure_directory(opts_.data_dir);
    recover();

    running_ = true;

    flush_thread_ = std::thread(&LSMEngine::flush_worker, this);

    compactor_ = std::unique_ptr<Compactor>(
        new Compactor(opts_.data_dir, opts_.compaction_threshold));
    compactor_->set_next_id_source([this]() -> uint64_t {
        return next_sstable_id_++;
    });
    compactor_->start([this](const std::vector<uint64_t>& removed,
                             SSTableMeta added) {
        on_compaction(removed, std::move(added));
    });
}

void LSMEngine::close() {
    if (!running_) return;
    running_ = false;

    flush_cv_.notify_all();
    if (flush_thread_.joinable())
        flush_thread_.join();

    if (compactor_) {
        compactor_->stop();
        compactor_.reset();
    }

    // Flush remaining data
    if (active_memtable_ && active_memtable_->entry_count() > 0) {
        std::vector<Entry> entries = active_memtable_->drain();
        std::string sst_path = new_sstable_path();
        uint64_t id = next_sstable_id_++;
        SSTableMeta meta = SSTableWriter::write(sst_path, id, entries,
                                                opts_.bloom_bits_per_key,
                                                opts_.sparse_index_interval);
        sstables_.insert(sstables_.begin(), meta);
    }

    if (active_wal_) {
        active_wal_->discard();
        active_wal_.reset();
    }

    active_memtable_.reset();
}

// ===================================================================
//  Core API
// ===================================================================

void LSMEngine::put(const std::string& key, const std::string& value) {
    uint64_t seq = sequence_++;
    Entry entry;
    entry.key      = key;
    entry.value    = value;
    entry.op       = OpType::PUT;
    entry.sequence = seq;

    std::lock_guard<std::mutex> lock(memtable_mu_);
    active_wal_->append(entry);
    active_memtable_->put(key, value, seq);

    if (active_memtable_->is_full())
        maybe_freeze_memtable();
}

Optional<std::string> LSMEngine::get(const std::string& key) {
    // 1. Check active memtable
    {
        std::lock_guard<std::mutex> lock(memtable_mu_);
        Optional<Entry> result = active_memtable_->get(key);
        if (result.has_value()) {
            if (result->op == OpType::DEL)
                return Optional<std::string>::none();
            return Optional<std::string>(result->value);
        }
    }

    // 2. Check immutable memtables (newest first)
    {
        std::lock_guard<std::mutex> lock(immutable_mu_);
        for (size_t i = 0; i < immutable_memtables_.size(); ++i) {
            Optional<Entry> result = immutable_memtables_[i].table->get(key);
            if (result.has_value()) {
                if (result->op == OpType::DEL)
                    return Optional<std::string>::none();
                return Optional<std::string>(result->value);
            }
        }
    }

    // 3. Check SSTables (newest first, by descending id)
    {
        std::lock_guard<std::mutex> lock(sstable_mu_);
        for (size_t i = 0; i < sstables_.size(); ++i) {
            Optional<Entry> result = SSTableReader::get(sstables_[i], key);
            if (result.has_value()) {
                if (result->op == OpType::DEL)
                    return Optional<std::string>::none();
                return Optional<std::string>(result->value);
            }
        }
    }

    return Optional<std::string>::none();
}

void LSMEngine::del(const std::string& key) {
    uint64_t seq = sequence_++;
    Entry entry;
    entry.key      = key;
    entry.value    = "";
    entry.op       = OpType::DEL;
    entry.sequence = seq;

    std::lock_guard<std::mutex> lock(memtable_mu_);
    active_wal_->append(entry);
    active_memtable_->remove(key, seq);

    if (active_memtable_->is_full())
        maybe_freeze_memtable();
}

size_t LSMEngine::sstable_count() const {
    std::lock_guard<std::mutex> lock(sstable_mu_);
    return sstables_.size();
}

// ===================================================================
//  Range / prefix / utility queries
// ===================================================================

std::vector<std::pair<std::string, std::string>>
LSMEngine::scan(const std::string& start_key, const std::string& end_key, int limit) {
    std::map<std::string, Entry> merged;

    auto merge_entries = [&](const std::vector<Entry>& entries) {
        for (size_t i = 0; i < entries.size(); ++i) {
            auto it = merged.find(entries[i].key);
            if (it == merged.end() || entries[i].sequence > it->second.sequence)
                merged[entries[i].key] = entries[i];
        }
    };

    {
        std::lock_guard<std::mutex> lock(memtable_mu_);
        merge_entries(active_memtable_->range_scan(start_key, end_key));
    }
    {
        std::lock_guard<std::mutex> lock(immutable_mu_);
        for (size_t i = 0; i < immutable_memtables_.size(); ++i)
            merge_entries(immutable_memtables_[i].table->range_scan(start_key, end_key));
    }
    {
        std::lock_guard<std::mutex> lock(sstable_mu_);
        for (size_t i = 0; i < sstables_.size(); ++i)
            merge_entries(SSTableReader::range_scan(sstables_[i], start_key, end_key));
    }

    std::vector<std::pair<std::string, std::string>> results;
    for (auto it = merged.begin(); it != merged.end(); ++it) {
        if (it->second.op == OpType::PUT) {
            results.push_back(std::make_pair(it->first, it->second.value));
            if (limit > 0 && static_cast<int>(results.size()) >= limit)
                break;
        }
    }
    return results;
}

std::vector<std::pair<std::string, std::string>>
LSMEngine::prefix_scan(const std::string& prefix, int limit) {
    if (prefix.empty())
        return scan("", "\xff\xff\xff\xff", limit);

    std::string end_key = prefix;
    end_key.push_back('\xff');

    std::map<std::string, Entry> merged;

    auto merge_entries = [&](const std::vector<Entry>& entries) {
        for (size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].key.compare(0, prefix.size(), prefix) != 0)
                continue;
            auto it = merged.find(entries[i].key);
            if (it == merged.end() || entries[i].sequence > it->second.sequence)
                merged[entries[i].key] = entries[i];
        }
    };

    {
        std::lock_guard<std::mutex> lock(memtable_mu_);
        merge_entries(active_memtable_->prefix_scan(prefix));
    }
    {
        std::lock_guard<std::mutex> lock(immutable_mu_);
        for (size_t i = 0; i < immutable_memtables_.size(); ++i)
            merge_entries(immutable_memtables_[i].table->prefix_scan(prefix));
    }
    {
        std::lock_guard<std::mutex> lock(sstable_mu_);
        for (size_t i = 0; i < sstables_.size(); ++i)
            merge_entries(SSTableReader::range_scan(sstables_[i], prefix, end_key));
    }

    std::vector<std::pair<std::string, std::string>> results;
    for (auto it = merged.begin(); it != merged.end(); ++it) {
        if (it->second.op == OpType::PUT) {
            results.push_back(std::make_pair(it->first, it->second.value));
            if (limit > 0 && static_cast<int>(results.size()) >= limit)
                break;
        }
    }
    return results;
}

bool LSMEngine::exists(const std::string& key) {
    Optional<std::string> result = get(key);
    return result.has_value();
}

size_t LSMEngine::count_keys(const std::string& prefix) {
    if (prefix.empty()) {
        auto all = scan("", "\xff\xff\xff\xff", -1);
        return all.size();
    }
    auto rows = prefix_scan(prefix, -1);
    return rows.size();
}

std::vector<std::string> LSMEngine::list_keys(const std::string& start_key,
                                               const std::string& end_key,
                                               int limit) {
    auto rows = scan(start_key, end_key, limit);
    std::vector<std::string> keys;
    keys.reserve(rows.size());
    for (size_t i = 0; i < rows.size(); ++i)
        keys.push_back(rows[i].first);
    return keys;
}

// ===================================================================
//  Crash recovery
// ===================================================================

void LSMEngine::recover() {
    uint64_t max_seq        = 0;
    uint64_t max_sstable_id = 0;

    // 1. Discover and load existing SSTables
    std::vector<std::string> files = list_directory(opts_.data_dir);
    std::regex sst_regex("sstable_(\\d+)\\.sst");

    for (size_t i = 0; i < files.size(); ++i) {
        std::smatch match;
        if (std::regex_match(files[i], match, sst_regex)) {
            uint64_t id = std::stoull(match[1].str());
            if (id > max_sstable_id) max_sstable_id = id;
            std::string full = join_path(opts_.data_dir, files[i]);
            SSTableMeta meta = SSTableReader::open(full, id);
            sstables_.push_back(std::move(meta));
        }
    }

    // Sort SSTables newest-first
    std::sort(sstables_.begin(), sstables_.end(),
              [](const SSTableMeta& a, const SSTableMeta& b) {
                  return a.id > b.id;
              });

    // Scan for max sequence number
    for (size_t i = 0; i < sstables_.size(); ++i) {
        std::vector<Entry> entries = SSTableReader::scan(sstables_[i].filepath);
        for (size_t j = 0; j < entries.size(); ++j)
            if (entries[j].sequence > max_seq)
                max_seq = entries[j].sequence;
    }

    next_sstable_id_ = max_sstable_id + 1;

    // 2. Replay any WAL files
    active_memtable_ = std::unique_ptr<MemTable>(
        new MemTable(opts_.memtable_size_bytes));

    std::regex wal_regex("wal_(\\d+)\\.log");
    std::string wal_to_replay;

    for (size_t i = 0; i < files.size(); ++i) {
        if (std::regex_match(files[i], wal_regex))
            wal_to_replay = join_path(opts_.data_dir, files[i]);
    }

    if (!wal_to_replay.empty()) {
        std::cout << "[Recovery] Replaying WAL: " << wal_to_replay << "\n";
        std::vector<Entry> wal_entries = WAL::replay(wal_to_replay);
        for (size_t i = 0; i < wal_entries.size(); ++i) {
            if (wal_entries[i].sequence > max_seq)
                max_seq = wal_entries[i].sequence;
            if (wal_entries[i].op == OpType::PUT)
                active_memtable_->put(wal_entries[i].key,
                                      wal_entries[i].value,
                                      wal_entries[i].sequence);
            else
                active_memtable_->remove(wal_entries[i].key,
                                         wal_entries[i].sequence);
        }
        std::cout << "[Recovery] Replayed " << wal_entries.size()
                  << " entries from WAL\n";
        remove_file(wal_to_replay);
    }

    sequence_ = max_seq + 1;

    // 3. Create fresh WAL
    active_wal_ = std::unique_ptr<WAL>(new WAL(new_wal_path()));
}

// ===================================================================
//  Background flush
// ===================================================================

void LSMEngine::flush_worker() {
    while (running_) {
        {
            std::unique_lock<std::mutex> lock(flush_mu_);
            flush_cv_.wait_for(lock, std::chrono::milliseconds(200));
        }

        // Process all pending frozen memtables
        while (true) {
            FrozenMemTable frozen;
            {
                std::lock_guard<std::mutex> il(immutable_mu_);
                if (immutable_memtables_.empty()) break;
                frozen = std::move(immutable_memtables_.back());
                immutable_memtables_.pop_back();
            }
            std::vector<Entry> entries = frozen.table->drain();
            do_flush(entries, frozen.wal_path);
        }
    }

    // Final drain after shutdown
    while (true) {
        FrozenMemTable frozen;
        {
            std::lock_guard<std::mutex> il(immutable_mu_);
            if (immutable_memtables_.empty()) break;
            frozen = std::move(immutable_memtables_.back());
            immutable_memtables_.pop_back();
        }
        std::vector<Entry> entries = frozen.table->drain();
        do_flush(entries, frozen.wal_path);
    }
}

void LSMEngine::maybe_freeze_memtable() {
    // Called under memtable_mu_ lock
    std::string old_wal_path = active_wal_->path();
    active_wal_->close();

    {
        std::lock_guard<std::mutex> lock(immutable_mu_);
        FrozenMemTable fm;
        fm.table    = std::move(active_memtable_);
        fm.wal_path = old_wal_path;
        immutable_memtables_.insert(immutable_memtables_.begin(), std::move(fm));
    }

    active_memtable_ = std::unique_ptr<MemTable>(
        new MemTable(opts_.memtable_size_bytes));
    active_wal_ = std::unique_ptr<WAL>(new WAL(new_wal_path()));

    flush_cv_.notify_one();
}

void LSMEngine::do_flush(const std::vector<Entry>& entries,
                         const std::string& wal_path) {
    if (entries.empty()) {
        remove_file(wal_path);
        return;
    }

    std::string sst_path = new_sstable_path();
    uint64_t    id       = next_sstable_id_++;

    SSTableMeta meta = SSTableWriter::write(sst_path, id, entries,
                                            opts_.bloom_bits_per_key,
                                            opts_.sparse_index_interval);

    {
        std::lock_guard<std::mutex> lock(sstable_mu_);
        sstables_.insert(sstables_.begin(), meta);
    }

    if (compactor_) {
        std::lock_guard<std::mutex> lock(sstable_mu_);
        compactor_->set_tables(sstables_);
        compactor_->notify();
    }

    remove_file(wal_path);

    std::cout << "[Flush] Wrote SSTable " << sst_path
              << " (" << entries.size() << " entries)\n";
}

// ===================================================================
//  Compaction callback
// ===================================================================

void LSMEngine::on_compaction(const std::vector<uint64_t>& removed_ids,
                              SSTableMeta added) {
    std::lock_guard<std::mutex> lock(sstable_mu_);

    // Remove old tables
    std::vector<SSTableMeta> kept;
    for (size_t i = 0; i < sstables_.size(); ++i) {
        bool is_removed = false;
        for (size_t j = 0; j < removed_ids.size(); ++j) {
            if (sstables_[i].id == removed_ids[j]) {
                is_removed = true;
                break;
            }
        }
        if (!is_removed)
            kept.push_back(sstables_[i]);
    }
    sstables_ = std::move(kept);

    // Insert new table (maintain newest-first ordering)
    bool inserted = false;
    for (size_t i = 0; i < sstables_.size(); ++i) {
        if (added.id > sstables_[i].id) {
            sstables_.insert(sstables_.begin() + static_cast<ptrdiff_t>(i),
                             std::move(added));
            inserted = true;
            break;
        }
    }
    if (!inserted)
        sstables_.push_back(std::move(added));

    if (compactor_)
        compactor_->set_tables(sstables_);

    std::cout << "[Compaction] Merged SSTables {";
    for (size_t i = 0; i < removed_ids.size(); ++i) {
        if (i > 0) std::cout << ", ";
        std::cout << removed_ids[i];
    }
    std::cout << "} -> new table\n";
}

// ===================================================================
//  Path helpers
// ===================================================================

std::string LSMEngine::new_wal_path() const {
    return join_path(opts_.data_dir,
                     "wal_" + std::to_string(next_sstable_id_.load()) + ".log");
}

std::string LSMEngine::new_sstable_path() {
    return join_path(opts_.data_dir,
                     "sstable_" + std::to_string(next_sstable_id_.load()) + ".sst");
}

} // namespace lsm
