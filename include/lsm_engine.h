#pragma once

#include "memtable.h"
#include "wal.h"
#include "sstable.h"
#include "compactor.h"

#include <atomic>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace lsm {

// ---------------------------------------------------------------------------
// LSMEngine – the top-level key-value store.
//
// Write path:  WAL append → MemTable insert → (flush when full)
// Read  path:  MemTable → immutable MemTables → SSTables (newest first)
//
// Background threads:
//   • flush_thread_  – writes frozen MemTables to SSTables
//   • compactor_     – merges SSTables to reclaim space
// ---------------------------------------------------------------------------

struct EngineOptions {
    std::string data_dir                = "lsm_data";
    size_t      memtable_size_bytes     = DEFAULT_MEMTABLE_SIZE_BYTES;
    int         bloom_bits_per_key      = DEFAULT_BLOOM_BITS_PER_KEY;
    int         sparse_index_interval   = DEFAULT_SPARSE_INDEX_INTERVAL;
    int         compaction_threshold    = DEFAULT_COMPACTION_THRESHOLD;
};

class LSMEngine {
public:
    explicit LSMEngine(const EngineOptions& opts = EngineOptions());
    ~LSMEngine();

    void open();
    void close();

    void                   put(const std::string& key, const std::string& value);
    Optional<std::string>  get(const std::string& key);
    void                   del(const std::string& key);

    // Range queries
    std::vector<std::pair<std::string, std::string>>
        scan(const std::string& start_key, const std::string& end_key, int limit = -1);
    std::vector<std::pair<std::string, std::string>>
        prefix_scan(const std::string& prefix, int limit = -1);
    bool exists(const std::string& key);
    size_t count_keys(const std::string& prefix = "");
    std::vector<std::string> list_keys(const std::string& start_key = "",
                                       const std::string& end_key = "\xff\xff\xff\xff",
                                       int limit = -1);

    size_t   sstable_count()  const;
    uint64_t sequence_number() const { return sequence_.load(); }
    const EngineOptions& options() const { return opts_; }

private:
    EngineOptions opts_;

    // Active memtable + WAL
    std::unique_ptr<MemTable>  active_memtable_;
    std::unique_ptr<WAL>       active_wal_;
    std::mutex                 memtable_mu_;

    // Frozen memtables awaiting flush (newest first)
    struct FrozenMemTable {
        std::unique_ptr<MemTable> table;
        std::string               wal_path;
    };
    std::vector<FrozenMemTable>    immutable_memtables_;
    std::mutex                     immutable_mu_;

    // On-disk SSTables (ordered newest-first by id)
    std::vector<SSTableMeta>       sstables_;
    mutable std::mutex             sstable_mu_;

    // Background flush
    std::thread                    flush_thread_;
    std::mutex                     flush_mu_;
    std::condition_variable        flush_cv_;

    // Compaction
    std::unique_ptr<Compactor>     compactor_;

    // Monotonic counters
    std::atomic<uint64_t>          sequence_;
    std::atomic<uint64_t>          next_sstable_id_;
    std::atomic<bool>              running_;

    void recover();
    void flush_worker();
    void maybe_freeze_memtable();
    void do_flush(const std::vector<Entry>& entries, const std::string& wal_path);
    void on_compaction(const std::vector<uint64_t>& removed, SSTableMeta added);
    std::string new_wal_path()     const;
    std::string new_sstable_path();
};

} // namespace lsm
