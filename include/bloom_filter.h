#pragma once

#include "common.h"
#include <vector>
#include <string>
#include <cstdint>

namespace lsm {

// ---------------------------------------------------------------------------
// Bloom Filter – probabilistic set membership using double hashing.
//
// False-positive rate ≈ (1 - e^(-kn/m))^k
//   m = total bits, k = number of hashes, n = number of inserted keys.
// ---------------------------------------------------------------------------
class BloomFilter {
public:
    BloomFilter();
    BloomFilter(size_t expected_keys, int bits_per_key);

    void add(const std::string& key);
    bool may_contain(const std::string& key) const;

    // Serialization for embedding inside SSTable files
    std::vector<uint8_t> serialize() const;
    static BloomFilter   deserialize(const uint8_t* data, size_t len);

    size_t num_bits()   const { return num_bits_; }
    int    num_hashes() const { return num_hashes_; }

private:
    std::vector<uint8_t> bits_;
    size_t               num_bits_;
    int                  num_hashes_;

    struct HashPair { uint64_t h1; uint64_t h2; };
    static HashPair hash_pair(const std::string& key);
};

} // namespace lsm
