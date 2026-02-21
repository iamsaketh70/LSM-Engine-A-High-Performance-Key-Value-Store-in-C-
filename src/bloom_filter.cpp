#include "bloom_filter.h"
#include <cstring>
#include <algorithm>

namespace lsm {

BloomFilter::BloomFilter() : num_bits_(0), num_hashes_(0) {}

BloomFilter::BloomFilter(size_t expected_keys, int bits_per_key) {
    num_bits_ = std::max<size_t>(64, expected_keys * bits_per_key);
    num_bits_ = (num_bits_ + 7) & ~static_cast<size_t>(7);
    bits_.resize(num_bits_ / 8, 0);

    // Optimal k = ln(2) * (m/n)
    num_hashes_ = std::max(1, static_cast<int>(0.693 * bits_per_key));
    num_hashes_ = std::min(num_hashes_, 30);
}

// FNV-1a + Murmur finaliser to produce two independent 64-bit hashes
BloomFilter::HashPair BloomFilter::hash_pair(const std::string& key) {
    uint64_t h1 = 14695981039346656037ULL;
    for (size_t i = 0; i < key.size(); ++i) {
        h1 ^= static_cast<uint8_t>(key[i]);
        h1 *= 1099511628211ULL;
    }
    uint64_t h2 = h1;
    h2 ^= h2 >> 33;
    h2 *= 0xff51afd7ed558ccdULL;
    h2 ^= h2 >> 33;
    h2 *= 0xc4ceb9fe1a85ec53ULL;
    h2 ^= h2 >> 33;
    HashPair p;
    p.h1 = h1;
    p.h2 = h2;
    return p;
}

void BloomFilter::add(const std::string& key) {
    HashPair hp = hash_pair(key);
    for (int i = 0; i < num_hashes_; ++i) {
        uint64_t bit = (hp.h1 + static_cast<uint64_t>(i) * hp.h2) % num_bits_;
        bits_[bit / 8] |= static_cast<uint8_t>(1u << (bit % 8));
    }
}

bool BloomFilter::may_contain(const std::string& key) const {
    if (num_bits_ == 0) return false;
    HashPair hp = hash_pair(key);
    for (int i = 0; i < num_hashes_; ++i) {
        uint64_t bit = (hp.h1 + static_cast<uint64_t>(i) * hp.h2) % num_bits_;
        if (!(bits_[bit / 8] & (1u << (bit % 8))))
            return false;
    }
    return true;
}

// Serialization:  [num_bits : 8][num_hashes : 4][bits …]
std::vector<uint8_t> BloomFilter::serialize() const {
    std::vector<uint8_t> out;
    out.resize(8 + 4 + bits_.size());
    std::memcpy(out.data(),      &num_bits_,   8);
    std::memcpy(out.data() + 8,  &num_hashes_, 4);
    std::memcpy(out.data() + 12, bits_.data(), bits_.size());
    return out;
}

BloomFilter BloomFilter::deserialize(const uint8_t* data, size_t len) {
    BloomFilter bf;
    if (len < 12) return bf;
    std::memcpy(&bf.num_bits_,   data,     8);
    std::memcpy(&bf.num_hashes_, data + 8, 4);
    size_t byte_count = bf.num_bits_ / 8;
    if (12 + byte_count > len) return bf;
    bf.bits_.assign(data + 12, data + 12 + byte_count);
    return bf;
}

} // namespace lsm
