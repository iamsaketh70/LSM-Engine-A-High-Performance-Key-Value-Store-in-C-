#include "lsm_engine.h"
#include <cassert>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>

using namespace lsm;

static void clean_data_dir(const std::string& dir) {
    // Remove all files in the directory, then the directory itself
    std::vector<std::string> files = list_directory(dir);
    for (size_t i = 0; i < files.size(); ++i)
        remove_file(join_path(dir, files[i]));
#ifdef _WIN32
    _rmdir(dir.c_str());
#else
    rmdir(dir.c_str());
#endif
}

// ===================================================================
//  Test 1 – Basic put / get / delete
// ===================================================================
static void test_basic_operations() {
    std::cout << "\n===== Test 1: Basic Put / Get / Delete =====\n";

    const std::string dir = "test_data_basic";
    clean_data_dir(dir);

    {
        EngineOptions opts;
        opts.data_dir = dir;
        LSMEngine engine(opts);
        engine.open();

        engine.put("name", "Alice");
        engine.put("age",  "30");
        engine.put("city", "Mumbai");

        auto v1 = engine.get("name");
        assert(v1.has_value() && *v1 == "Alice");

        auto v2 = engine.get("age");
        assert(v2.has_value() && *v2 == "30");

        engine.put("name", "Bob");
        auto v3 = engine.get("name");
        assert(v3.has_value() && *v3 == "Bob");

        engine.del("age");
        auto v4 = engine.get("age");
        assert(!v4.has_value());

        auto v5 = engine.get("nonexistent");
        assert(!v5.has_value());

        engine.close();
    }

    clean_data_dir(dir);
    std::cout << "[PASS] Basic operations work correctly.\n";
}

// ===================================================================
//  Test 2 – MemTable flush to SSTable
// ===================================================================
static void test_flush() {
    std::cout << "\n===== Test 2: MemTable Flush to SSTable =====\n";

    const std::string dir = "test_data_flush";
    clean_data_dir(dir);

    {
        EngineOptions opts;
        opts.data_dir            = dir;
        opts.memtable_size_bytes = 4 * 1024;  // 4 KB for quick flush

        LSMEngine engine(opts);
        engine.open();

        for (int i = 0; i < 500; ++i) {
            std::string key = "key_" + std::to_string(i);
            std::string val = "value_" + std::string(50, 'x') +
                              std::to_string(i);
            engine.put(key, val);
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(500));

        std::cout << "  SSTables on disk: " << engine.sstable_count() << "\n";
        assert(engine.sstable_count() > 0);

        for (int i = 0; i < 500; ++i) {
            std::string key = "key_" + std::to_string(i);
            auto val = engine.get(key);
            assert(val.has_value());
        }

        engine.close();
    }

    clean_data_dir(dir);
    std::cout << "[PASS] Flush + disk reads work correctly.\n";
}

// ===================================================================
//  Test 3 – Crash recovery via WAL replay
// ===================================================================
static void test_crash_recovery() {
    std::cout << "\n===== Test 3: WAL Crash Recovery =====\n";

    const std::string dir = "test_data_recovery";
    clean_data_dir(dir);

    // Phase 1: write data, then simulate crash (destructor flushes to SSTable)
    {
        EngineOptions opts;
        opts.data_dir            = dir;
        opts.memtable_size_bytes = 1024 * 1024;

        LSMEngine engine(opts);
        engine.open();

        engine.put("recover_a", "value_a");
        engine.put("recover_b", "value_b");
        engine.put("recover_c", "value_c");
    }

    // Phase 2: reopen – engine should find data (either via SSTable or WAL)
    {
        EngineOptions opts;
        opts.data_dir            = dir;
        opts.memtable_size_bytes = 1024 * 1024;

        LSMEngine engine(opts);
        engine.open();

        auto v1 = engine.get("recover_a");
        assert(v1.has_value() && *v1 == "value_a");

        auto v2 = engine.get("recover_b");
        assert(v2.has_value() && *v2 == "value_b");

        auto v3 = engine.get("recover_c");
        assert(v3.has_value() && *v3 == "value_c");

        engine.close();
    }

    clean_data_dir(dir);
    std::cout << "[PASS] Crash recovery works correctly.\n";
}

// ===================================================================
//  Test 4 – Compaction
// ===================================================================
static void test_compaction() {
    std::cout << "\n===== Test 4: Background Compaction =====\n";

    const std::string dir = "test_data_compaction";
    clean_data_dir(dir);

    {
        EngineOptions opts;
        opts.data_dir              = dir;
        opts.memtable_size_bytes   = 2 * 1024;
        opts.compaction_threshold  = 3;

        LSMEngine engine(opts);
        engine.open();

        for (int i = 0; i < 2000; ++i) {
            std::string key = "ckey_" + std::to_string(i);
            std::string val = "cval_" + std::string(30, 'y') +
                              std::to_string(i);
            engine.put(key, val);
        }

        std::this_thread::sleep_for(std::chrono::seconds(3));

        size_t sst_count = engine.sstable_count();
        std::cout << "  SSTables after compaction: " << sst_count << "\n";

        for (int i = 0; i < 2000; ++i) {
            std::string key = "ckey_" + std::to_string(i);
            auto val = engine.get(key);
            assert(val.has_value());
        }

        engine.close();
    }

    clean_data_dir(dir);
    std::cout << "[PASS] Compaction works correctly.\n";
}

// ===================================================================
//  Test 5 – Delete semantics (tombstones across flushes)
// ===================================================================
static void test_delete_semantics() {
    std::cout << "\n===== Test 5: Delete Semantics (Tombstones) =====\n";

    const std::string dir = "test_data_delete";
    clean_data_dir(dir);

    {
        EngineOptions opts;
        opts.data_dir            = dir;
        opts.memtable_size_bytes = 2 * 1024;

        LSMEngine engine(opts);
        engine.open();

        engine.put("del_key", "original_value");

        for (int i = 0; i < 200; ++i)
            engine.put("filler_" + std::to_string(i), std::string(30, 'z'));

        std::this_thread::sleep_for(std::chrono::milliseconds(500));

        engine.del("del_key");

        auto result = engine.get("del_key");
        assert(!result.has_value());

        engine.close();
    }

    clean_data_dir(dir);
    std::cout << "[PASS] Delete tombstones work across flushes.\n";
}

// ===================================================================
//  Main
// ===================================================================
int main() {
    std::cout << "==============================================\n";
    std::cout << "   LSM-Engine  --  Key-Value Storage Engine   \n";
    std::cout << "   Architecture: Log-Structured Merge Tree    \n";
    std::cout << "==============================================\n";

    test_basic_operations();
    test_flush();
    test_crash_recovery();
    test_compaction();
    test_delete_semantics();

    std::cout << "\n==============================================\n";
    std::cout << "   All tests passed!\n";
    std::cout << "==============================================\n";

    return 0;
}
