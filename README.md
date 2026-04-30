# LSM-RAG: Intelligent Document Retrieval System

A **Retrieval-Augmented Generation (RAG)** system built on a custom **LSM-Tree storage engine** in C++, connected to **Llama 3.2** via Ollama for local, private AI inference.

The system solves LLM hallucination by building a high-performance "Librarian" (LSM-Tree + inverted index) that finds the exact relevant pages from a textbook and feeds them to a "Reader" (Llama 3.2) for 100% factual accuracy.

## Quick Start

```bash
# 1. Build the C++ engine
cmake -S . -B build
cmake --build build

# 2. Install Python dependencies
pip install -r rag/requirements.txt

# 3. Start Ollama (in a separate terminal)
ollama serve
ollama pull llama3.2

# 4. Launch the RAG application
python rag/app.py
```

---

## LSM-Tree Storage Engine

A persistent key-value storage engine built in C++ using the **Log-Structured Merge Tree (LSM-Tree)** architecture. Designed for heavy write workloads, this engine converts random writes into sequential I/O for maximum throughput.

## Architecture Overview

```
                    ┌──────────────┐
   put(k,v) ──────>│   WAL (Disk) │  <── Immediate durability
                    └──────┬───────┘
                           │
                           v
                    ┌──────────────┐
                    │   MemTable   │  <── Skip List (sorted, in RAM)
                    │   (4 MB)     │
                    └──────┬───────┘
                           │ flush when full
                           v
          ┌────────────────────────────────┐
          │   SSTables (Sorted String Tables)  │
          │   ┌─────┐ ┌─────┐ ┌─────┐     │  <── Immutable files on disk
          │   │ SST │ │ SST │ │ SST │ ... │
          │   └─────┘ └─────┘ └─────┘     │
          └────────────┬───────────────────┘
                       │ background compaction
                       v
               ┌──────────────┐
               │   Compactor  │  <── Merge-sort to reclaim space
               └──────────────┘
```

## Core Components

| Module | File(s) | Description |
|--------|---------|-------------|
| **SkipList** | `skiplist.h/cpp` | O(log n) sorted in-memory data structure with probabilistic balancing |
| **MemTable** | `memtable.h/cpp` | Wraps the SkipList with size tracking and a configurable flush threshold |
| **WAL** | `wal.h/cpp` | Append-only write-ahead log with CRC-32 integrity checks for crash recovery |
| **SSTable** | `sstable.h/cpp` | Binary file format with sorted data, Bloom filter, and sparse index |
| **Bloom Filter** | `bloom_filter.h/cpp` | Probabilistic set membership using double hashing (FNV-1a + Murmur) |
| **Compactor** | `compactor.h/cpp` | Background thread that merges SSTables via merge-sort |
| **LSMEngine** | `lsm_engine.h/cpp` | Top-level engine orchestrating all components with concurrency control |

## Workflows

### Write Path: `put(key, value)`
1. Append operation to **WAL** on disk (immediate durability)
2. Insert into **MemTable** (sorted Skip List in RAM)
3. If MemTable exceeds threshold (default 4 MB):
   - Freeze the MemTable (make immutable)
   - Background thread flushes it to a new **SSTable** on disk
   - Old WAL is discarded; a fresh WAL is created

### Read Path: `get(key)`
1. Check the active **MemTable** (RAM)
2. Check any immutable MemTables awaiting flush
3. Check **SSTables** from newest to oldest:
   - **Bloom Filter** check: skip the file if the key is definitely absent
   - **Sparse Index** binary search: narrow down to a small range within the file
   - Sequential scan of the narrowed range

### Delete Path: `del(key)`
- Writes a **tombstone** entry (key with `OpType::DEL`)
- Tombstones shadow older values during reads
- Tombstones are garbage-collected during compaction

### Crash Recovery
1. On startup, scan data directory for existing SSTable files
2. If a WAL file exists, replay all valid entries into the MemTable
3. CRC-32 checksums detect and skip corrupted/truncated WAL tails

## SSTable File Format

```
┌───────────────────────────┐  offset 0
│  Data Block               │  [key_len:4][val_len:4][op:1][seq:8][key][value]
│  (sorted entries)         │  ... repeated ...
├───────────────────────────┤  bloom_offset
│  Bloom Filter Block       │  [num_bits:8][num_hashes:4][bit_data...]
├───────────────────────────┤  index_offset
│  Sparse Index Block       │  [key_len:4][key][data_offset:8] ... repeated
├───────────────────────────┤  footer_offset (file_size - 40)
│  Footer (40 bytes)        │  [data_off:8][bloom_off:8][index_off:8]
│                           │  [count:8][magic:4][version:4]
└───────────────────────────┘
```

## Building

### Prerequisites
- C++14 compatible compiler (GCC 5+, Clang 3.9+, MSVC 2017+)
- CMake 3.5+
- POSIX threads (pthreads) or Windows threads

### Build Commands

```bash
cmake -S . -B build
cmake --build build
```

On Windows with MinGW:
```bash
cmake -S . -B build -G "MinGW Makefiles"
cmake --build build
```

### Run
```bash
./build/lsm_engine        # Runs 5 correctness tests
./build/lsm_benchmark     # Runs performance benchmark
./build/lsmql             # Interactive query shell (LSMQL)
```

## Benchmark Results (100K keys, 100-byte values)

| Operation | Throughput |
|-----------|-----------|
| Sequential Writes | ~90,000 ops/sec |
| Sequential Reads | ~6,000 ops/sec |
| Random Reads | ~5,800 ops/sec |
| Overwrites | ~83,000 ops/sec |
| Deletes | ~109,000 ops/sec |

## LSMQL – Query Language

The engine includes **LSMQL**, a purpose-built query language with an interactive shell, query optimizer, and execution engine.

### Launch the REPL

```bash
./build/lsmql                # Default data directory: lsmql_data
./build/lsmql my_database    # Custom data directory
```

### Query Language Reference

#### Write Operations
```sql
PUT <key> <value>               -- Insert or update
PUT "user:1001" "Alice"
SET name "Bob"                  -- SET/INSERT are aliases for PUT
DELETE <key>                    -- Delete (writes tombstone)
DELETE "user:1001"
```

#### Read Operations
```sql
GET <key>                       -- Point lookup
GET "user:1001"
EXISTS <key>                    -- Check key existence
EXISTS "user:1001"
```

#### Scan Operations
```sql
SCAN ALL [LIMIT n]              -- Full scan
SCAN ALL LIMIT 10
SCAN PREFIX <pfx> [LIMIT n]    -- Prefix scan
SCAN PREFIX "user:" LIMIT 50
SCAN RANGE <start> <end> [LIMIT n]  -- Range scan
SCAN RANGE "user:1000" "user:2000"
```

#### Key Listing
```sql
KEYS [LIMIT n]                  -- All keys
KEYS PREFIX "user:" LIMIT 20   -- Keys by prefix
KEYS RANGE "a" "z"             -- Keys in range
```

#### Aggregation
```sql
COUNT ALL                       -- Total entry count
COUNT PREFIX "user:"            -- Count by prefix
```

#### Batch Operations
```sql
BEGIN
  PUT "user:1001" "Alice"
  PUT "user:1002" "Bob"
  DELETE "user:1003"
COMMIT
```
Batch operations are sorted by key for cache locality and duplicate keys are coalesced.

#### Query Optimizer
```sql
EXPLAIN GET "user:1001"         -- Show execution plan
EXPLAIN SCAN PREFIX "user:"     -- Analyze scan strategy
```

The optimizer applies:
- **Bloom filter pre-check** for point lookups (~1% false positive rate)
- **Key range pruning** to skip SSTables outside the query range
- **Sparse index seek** to jump to approximate offsets within SSTables
- **Batch coalescing** to deduplicate and sort batch writes
- **Limit push-down** to stop scanning early

#### Metadata
```sql
SHOW STATS                      -- Engine statistics
SHOW TABLES                     -- SSTable info
SHOW CONFIG                     -- Engine configuration
```

#### System
```sql
HELP                            -- Command reference
CLEAR                           -- Clear screen
EXIT / QUIT                     -- Exit the shell
```

## Project Structure

```
system_project/
├── CMakeLists.txt
├── README.md
├── include/
│   ├── common.h           # Types, CRC-32, filesystem helpers
│   ├── bloom_filter.h     # Bloom filter interface
│   ├── skiplist.h         # Skip list interface
│   ├── memtable.h         # MemTable interface
│   ├── wal.h              # Write-ahead log interface
│   ├── sstable.h          # SSTable reader/writer interface
│   ├── compactor.h        # Background compaction interface
│   ├── lsm_engine.h       # Top-level engine interface
│   ├── query_lang.h       # Query types, AST, result structures
│   ├── query_parser.h     # Lexer and parser interface
│   ├── query_optimizer.h  # Query optimizer interface
│   └── query_executor.h   # Query executor interface
├── src/
│   ├── bloom_filter.cpp
│   ├── skiplist.cpp
│   ├── memtable.cpp
│   ├── wal.cpp
│   ├── sstable.cpp
│   ├── compactor.cpp
│   ├── lsm_engine.cpp
│   ├── query_parser.cpp    # LSMQL lexer + parser
│   ├── query_optimizer.cpp # Query plan optimization
│   ├── query_executor.cpp  # Query execution engine
│   ├── query_repl.cpp      # Interactive REPL shell
│   ├── lsm_server.cpp      # JSON query server (Python bridge)
│   ├── main.cpp            # Test suite
│   └── benchmark.cpp       # Performance benchmark
└── rag/                     # RAG application (Python)
    ├── requirements.txt     # Python dependencies
    ├── config.py            # Paths, model config
    ├── text_utils.py        # Tokenizer, stop words
    ├── lsm_client.py        # Python ↔ C++ bridge
    ├── ingest.py            # PDF extraction + ingestion
    ├── retrieval.py         # BM25 retrieval engine
    ├── llm_client.py        # Ollama / Llama 3.2 client
    └── app.py               # Main RAG application
```

## LSM-RAG Architecture

```
  User Question                        Response
       |                                  ^
       v                                  |
  +-----------+    Top K Pages    +--------------+
  | Retrieval | ----------------> | Llama 3.2    |
  | (BM25)    |                   | via Ollama   |
  +-----------+                   +--------------+
       |
       v
  +-----------+     JSON/Pipe     +--------------+
  | Python    | <===============> | C++ LSM      |
  | Client    |                   | Server       |
  +-----------+                   +--------------+
                                        |
                              +---------+---------+
                              |         |         |
                           MemTable  SSTables  Inverted
                          (SkipList)  (Disk)    Index
```

### Four-Phase Workflow

**Phase I – Ingestion**: Python extracts text from a PDF (PyMuPDF), tokenizes every page, builds a BM25 inverted index, and stores everything in the LSM database via LSMQL commands.

**Phase II – Storage**: The C++ LSM-Tree engine stores pages (`page:<N>` → text), per-page word counts (`pagelen:<N>`), and the inverted index (`idx:<term>` → `page:freq,...`). Bloom filters and sparse indices enable fast retrieval.

**Phase III – Retrieval**: When a user asks a question, the Python retrieval engine tokenizes the query, looks up each term in the inverted index via the C++ server, computes BM25 scores, and returns the top-K most relevant pages.

**Phase IV – Generation**: The retrieved pages are sent to Llama 3.2 (via Ollama) with a strict instruction: "Answer using ONLY this text." The model generates a factual response grounded in the textbook content.

### Storage Schema

| Key Pattern | Value | Purpose |
|---|---|---|
| `page:<NNNN>` | Full page text | Raw page storage |
| `pagelen:<NNNN>` | Word count | BM25 normalization |
| `idx:<term>` | `page:freq,page:freq,...` | Inverted index |
| `meta:total_pages` | Count | Document metadata |
| `meta:avg_page_len` | Average | BM25 parameter |
| `meta:doc_name` | Filename | Display name |

### Running the RAG App

```bash
python rag/app.py                    # Uses default PDF
python rag/app.py path/to/book.pdf   # Custom PDF
```

Features:
- Auto-detects first run and ingests the PDF automatically
- Streams LLM responses token-by-token
- Shows source pages with relevance scores
- Works in retrieval-only mode if Ollama is offline
- `search <query>` command for retrieval without LLM

## Technical Challenges Addressed

- **Concurrency**: Mutex-protected access to the MemTable, immutable list, and SSTable list. Background flush and compaction threads operate without blocking the write path.
- **Crash Recovery**: Every write is WAL-logged before being applied. CRC-32 checksums guard against partial writes.
- **Memory Efficiency**: MemTable is bounded; data is flushed to disk when the threshold is reached. Bloom filters and sparse indices keep the RAM footprint small.
- **Space Reclamation**: Background compaction merges SSTables using merge-sort, deduplicating keys and discarding obsolete versions.

## Configuration

All parameters are tunable via `EngineOptions`:

```cpp
lsm::EngineOptions opts;
opts.data_dir              = "my_data";
opts.memtable_size_bytes   = 4 * 1024 * 1024;  // 4 MB
opts.bloom_bits_per_key    = 10;                // ~1% false positive rate
opts.sparse_index_interval = 100;               // index every 100th key
opts.compaction_threshold  = 4;                 // compact when >= 4 SSTables
```

## Usage Example

```cpp
#include "lsm_engine.h"

int main() {
    lsm::EngineOptions opts;
    opts.data_dir = "my_database";

    lsm::LSMEngine db(opts);
    db.open();

    db.put("user:1001", "Alice");
    db.put("user:1002", "Bob");

    auto result = db.get("user:1001");
    if (result.has_value())
        std::cout << "Found: " << *result << std::endl;

    db.del("user:1002");

    db.close();
    return 0;
}
```

## Team Task Division

| Member | Module | Responsibility |
|--------|--------|----------------|
| Member 1 | SkipList + MemTable | In-memory sorted buffer, concurrent read/write safety |
| Member 2 | WAL + SSTable | Binary file format, write-ahead log, crash recovery |
| Member 3 | Compactor | Background merge-sort, space reclamation |
| Member 4 | Bloom Filter + Sparse Index | Read optimizations, probabilistic filtering |
