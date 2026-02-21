#include "lsm_engine.h"
#include <algorithm>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include <vector>

using namespace lsm;
using Clock = std::chrono::high_resolution_clock;

static std::string random_string(std::mt19937& rng, size_t len) {
    static const char charset[] =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    std::string s(len, ' ');
    std::uniform_int_distribution<size_t> dist(0, sizeof(charset) - 2);
    for (size_t i = 0; i < len; ++i)
        s[i] = charset[dist(rng)];
    return s;
}

int main() {
    const std::string dir = "bench_data";
    // Clean existing data
    {
        std::vector<std::string> files = list_directory(dir);
        for (size_t i = 0; i < files.size(); ++i)
            remove_file(join_path(dir, files[i]));
    }

    EngineOptions opts;
    opts.data_dir              = dir;
    opts.memtable_size_bytes   = 4 * 1024 * 1024;
    opts.compaction_threshold  = 6;

    LSMEngine engine(opts);
    engine.open();

    std::mt19937 rng(42);
    const int NUM_KEYS   = 100000;
    const int VALUE_SIZE = 100;

    std::vector<std::string> keys(NUM_KEYS);
    std::vector<std::string> values(NUM_KEYS);
    for (int i = 0; i < NUM_KEYS; ++i) {
        keys[i]   = "key_" + std::to_string(i);
        values[i] = random_string(rng, VALUE_SIZE);
    }

    std::cout << "==============================================\n";
    std::cout << "   LSM-Engine Benchmark\n";
    std::cout << "==============================================\n\n";
    std::cout << "Keys: " << NUM_KEYS
              << "  |  Value size: " << VALUE_SIZE << " bytes\n\n";

    // Sequential Writes
    {
        auto start = Clock::now();
        for (int i = 0; i < NUM_KEYS; ++i)
            engine.put(keys[i], values[i]);
        auto end = Clock::now();

        double ms = std::chrono::duration<double, std::milli>(end - start).count();
        double ops_sec = NUM_KEYS / (ms / 1000.0);
        std::cout << std::fixed << std::setprecision(2);
        std::cout << "Sequential Writes : " << ms << " ms  ("
                  << static_cast<int>(ops_sec) << " ops/sec)\n";
    }

    std::this_thread::sleep_for(std::chrono::seconds(2));
    std::cout << "SSTables on disk  : " << engine.sstable_count() << "\n\n";

    // Sequential Reads
    {
        int found = 0;
        auto start = Clock::now();
        for (int i = 0; i < NUM_KEYS; ++i) {
            auto val = engine.get(keys[i]);
            if (val.has_value()) ++found;
        }
        auto end = Clock::now();

        double ms = std::chrono::duration<double, std::milli>(end - start).count();
        double ops_sec = NUM_KEYS / (ms / 1000.0);
        std::cout << "Sequential Reads  : " << ms << " ms  ("
                  << static_cast<int>(ops_sec) << " ops/sec)  found="
                  << found << "/" << NUM_KEYS << "\n";
    }

    // Random Reads
    {
        std::vector<int> indices(NUM_KEYS);
        std::iota(indices.begin(), indices.end(), 0);
        std::shuffle(indices.begin(), indices.end(), rng);

        int found = 0;
        auto start = Clock::now();
        for (int i = 0; i < NUM_KEYS; ++i) {
            auto val = engine.get(keys[indices[i]]);
            if (val.has_value()) ++found;
        }
        auto end = Clock::now();

        double ms = std::chrono::duration<double, std::milli>(end - start).count();
        double ops_sec = NUM_KEYS / (ms / 1000.0);
        std::cout << "Random Reads      : " << ms << " ms  ("
                  << static_cast<int>(ops_sec) << " ops/sec)  found="
                  << found << "/" << NUM_KEYS << "\n";
    }

    // Overwrites
    {
        auto start = Clock::now();
        for (int i = 0; i < NUM_KEYS; ++i)
            engine.put(keys[i], random_string(rng, VALUE_SIZE));
        auto end = Clock::now();

        double ms = std::chrono::duration<double, std::milli>(end - start).count();
        double ops_sec = NUM_KEYS / (ms / 1000.0);
        std::cout << "Overwrites        : " << ms << " ms  ("
                  << static_cast<int>(ops_sec) << " ops/sec)\n";
    }

    // Deletes
    {
        auto start = Clock::now();
        for (int i = 0; i < NUM_KEYS / 2; ++i)
            engine.del(keys[i]);
        auto end = Clock::now();

        double ms = std::chrono::duration<double, std::milli>(end - start).count();
        double ops_sec = (NUM_KEYS / 2) / (ms / 1000.0);
        std::cout << "Deletes (50%)     : " << ms << " ms  ("
                  << static_cast<int>(ops_sec) << " ops/sec)\n";
    }

    engine.close();

    // Report disk usage
    {
        std::vector<std::string> files = list_directory(dir);
        // (Size reporting omitted — would need stat() per file)
        std::cout << "\nFiles on disk     : " << files.size() << "\n";
        // Clean up
        for (size_t i = 0; i < files.size(); ++i)
            remove_file(join_path(dir, files[i]));
    }

    std::cout << "\n==============================================\n";
    std::cout << "   Benchmark complete.\n";
    std::cout << "==============================================\n";

    return 0;
}
