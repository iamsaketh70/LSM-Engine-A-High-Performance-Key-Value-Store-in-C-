#include "skiplist.h"
#include <chrono>

namespace lsm {

SkipList::SkipList()
    : header_(new Node(static_cast<int>(MAX_SKIPLIST_LEVEL)))
    , current_level_(0)
    , count_(0)
    , mem_usage_(0)
    , rng_(static_cast<unsigned>(
          std::chrono::steady_clock::now().time_since_epoch().count()))
{}

SkipList::~SkipList() { free_list(); }

// Geometric distribution with p = 0.5
int SkipList::random_level() {
    int lvl = 0;
    while (lvl < static_cast<int>(MAX_SKIPLIST_LEVEL) && (rng_() & 1))
        ++lvl;
    return lvl;
}

// Insert or update. If the key exists the value/op/seq are overwritten.
void SkipList::insert(const std::string& key, const std::string& value,
                      OpType op, uint64_t sequence) {
    Node* update[MAX_SKIPLIST_LEVEL + 1];
    Node* current = header_;

    for (int i = current_level_; i >= 0; --i) {
        while (current->forward[i] && current->forward[i]->entry.key < key)
            current = current->forward[i];
        update[i] = current;
    }

    current = current->forward[0];

    if (current && current->entry.key == key) {
        mem_usage_ -= current->entry.memory_size();
        current->entry.value    = value;
        current->entry.op       = op;
        current->entry.sequence = sequence;
        mem_usage_ += current->entry.memory_size();
        return;
    }

    int new_level = random_level();
    if (new_level > current_level_) {
        for (int i = current_level_ + 1; i <= new_level; ++i)
            update[i] = header_;
        current_level_ = new_level;
    }

    Node* node = new Node(key, value, op, sequence, new_level);
    for (int i = 0; i <= new_level; ++i) {
        node->forward[i]      = update[i]->forward[i];
        update[i]->forward[i] = node;
    }

    mem_usage_ += node->entry.memory_size() +
                  sizeof(Node) +
                  sizeof(Node*) * static_cast<size_t>(new_level + 1);
    ++count_;
}

Optional<Entry> SkipList::find(const std::string& key) const {
    const Node* current = header_;
    for (int i = current_level_; i >= 0; --i) {
        while (current->forward[i] && current->forward[i]->entry.key < key)
            current = current->forward[i];
    }
    current = current->forward[0];
    if (current && current->entry.key == key)
        return Optional<Entry>(current->entry);
    return Optional<Entry>::none();
}

std::vector<Entry> SkipList::get_all_entries() const {
    std::vector<Entry> result;
    result.reserve(count_);
    const Node* node = header_->forward[0];
    while (node) {
        result.push_back(node->entry);
        node = node->forward[0];
    }
    return result;
}

std::vector<Entry> SkipList::range_scan(const std::string& start_key,
                                        const std::string& end_key) const {
    std::vector<Entry> result;
    const Node* current = header_;
    for (int i = current_level_; i >= 0; --i) {
        while (current->forward[i] && current->forward[i]->entry.key < start_key)
            current = current->forward[i];
    }
    current = current->forward[0];
    while (current && current->entry.key <= end_key) {
        result.push_back(current->entry);
        current = current->forward[0];
    }
    return result;
}

std::vector<Entry> SkipList::prefix_scan(const std::string& prefix) const {
    if (prefix.empty())
        return get_all_entries();

    std::string end_key = prefix;
    end_key.back() = static_cast<char>(static_cast<unsigned char>(end_key.back()) + 1);
    if (static_cast<unsigned char>(prefix.back()) == 0xFF) {
        end_key = prefix + '\xFF';
    }

    std::vector<Entry> result;
    const Node* current = header_;
    for (int i = current_level_; i >= 0; --i) {
        while (current->forward[i] && current->forward[i]->entry.key < prefix)
            current = current->forward[i];
    }
    current = current->forward[0];
    while (current && current->entry.key.compare(0, prefix.size(), prefix) == 0) {
        result.push_back(current->entry);
        current = current->forward[0];
    }
    return result;
}

void SkipList::clear() {
    Node* node = header_->forward[0];
    while (node) {
        Node* next = node->forward[0];
        delete node;
        node = next;
    }
    for (auto& ptr : header_->forward)
        ptr = nullptr;
    current_level_ = 0;
    count_         = 0;
    mem_usage_     = 0;
}

void SkipList::free_list() {
    Node* node = header_->forward[0];
    while (node) {
        Node* next = node->forward[0];
        delete node;
        node = next;
    }
    delete header_;
    header_ = nullptr;
}

} // namespace lsm
