#pragma once

#include "sstable.h"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace lsm {

// ---------------------------------------------------------------------------
// Compactor – background worker that merges SSTables via merge-sort.
//
// Strategy (size-tiered): when the total number of SSTables exceeds a
// threshold, the two oldest tables are merged into one.
// ---------------------------------------------------------------------------
class Compactor {
public:
    using CompactionCallback =
        std::function<void(const std::vector<uint64_t>& merged_from,
                           SSTableMeta merged_into)>;

    Compactor(const std::string& data_dir,
              int threshold = DEFAULT_COMPACTION_THRESHOLD);
    ~Compactor();

    void start(CompactionCallback cb);
    void stop();
    void notify();

    void set_tables(std::vector<SSTableMeta> tables);

    void set_next_id_source(std::function<uint64_t()> fn) {
        next_id_fn_ = std::move(fn);
    }

    static std::vector<Entry> merge_entries(const std::vector<Entry>& a,
                                            const std::vector<Entry>& b);

private:
    std::string               data_dir_;
    int                       threshold_;

    std::thread               worker_;
    std::atomic<bool>         running_;
    std::mutex                mu_;
    std::condition_variable   cv_;

    std::vector<SSTableMeta>  tables_;
    CompactionCallback        callback_;
    std::function<uint64_t()> next_id_fn_;

    void run();
    bool needs_compaction() const;
};

} // namespace lsm
