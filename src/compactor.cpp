#include "compactor.h"
#include <algorithm>
#include <iostream>

namespace lsm {

Compactor::Compactor(const std::string& data_dir, int threshold)
    : data_dir_(data_dir), threshold_(threshold), running_(false) {}

Compactor::~Compactor() { stop(); }

void Compactor::start(CompactionCallback cb) {
    callback_ = std::move(cb);
    running_  = true;
    worker_   = std::thread(&Compactor::run, this);
}

void Compactor::stop() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        running_ = false;
    }
    cv_.notify_all();
    if (worker_.joinable())
        worker_.join();
}

void Compactor::notify() {
    cv_.notify_one();
}

void Compactor::set_tables(std::vector<SSTableMeta> tables) {
    std::lock_guard<std::mutex> lock(mu_);
    tables_ = std::move(tables);
}

void Compactor::run() {
    while (running_) {
        std::unique_lock<std::mutex> lock(mu_);
        cv_.wait_for(lock, std::chrono::seconds(5),
                     [this] { return !running_ || needs_compaction(); });

        if (!running_) break;
        if (!needs_compaction()) continue;

        // Pick the two oldest (lowest-id) SSTables
        std::vector<SSTableMeta> sorted = tables_;
        std::sort(sorted.begin(), sorted.end(),
                  [](const SSTableMeta& a, const SSTableMeta& b) {
                      return a.id < b.id;
                  });

        SSTableMeta older = sorted[0];
        SSTableMeta newer = sorted[1];

        lock.unlock();

        try {
            std::vector<Entry> entries_a = SSTableReader::scan(older.filepath);
            std::vector<Entry> entries_b = SSTableReader::scan(newer.filepath);
            std::vector<Entry> merged = merge_entries(entries_a, entries_b);

            uint64_t new_id = next_id_fn_ ? next_id_fn_() : 0;
            std::string new_path = join_path(data_dir_,
                "sstable_" + std::to_string(new_id) + ".sst");

            SSTableMeta new_meta = SSTableWriter::write(new_path, new_id, merged);

            remove_file(older.filepath);
            remove_file(newer.filepath);

            std::vector<uint64_t> removed_ids;
            removed_ids.push_back(older.id);
            removed_ids.push_back(newer.id);

            if (callback_)
                callback_(removed_ids, std::move(new_meta));
        } catch (const std::exception& ex) {
            std::cerr << "[Compactor] Error: " << ex.what() << "\n";
        }
    }
}

bool Compactor::needs_compaction() const {
    return static_cast<int>(tables_.size()) >= threshold_;
}

// Merge two sorted vectors, keeping only the newest version of each key.
std::vector<Entry> Compactor::merge_entries(const std::vector<Entry>& a,
                                            const std::vector<Entry>& b) {
    std::vector<Entry> result;
    result.reserve(a.size() + b.size());

    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (a[i].key < b[j].key) {
            result.push_back(a[i++]);
        } else if (a[i].key > b[j].key) {
            result.push_back(b[j++]);
        } else {
            if (a[i].sequence >= b[j].sequence)
                result.push_back(a[i]);
            else
                result.push_back(b[j]);
            ++i;
            ++j;
        }
    }
    while (i < a.size()) result.push_back(a[i++]);
    while (j < b.size()) result.push_back(b[j++]);

    return result;
}

} // namespace lsm
