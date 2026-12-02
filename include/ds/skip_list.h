#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace travel::ds {

// 自研概率跳表（SkipList）：期望 O(log n) 插入、查找、删除，支持有序遍历，用于与 HashTable 对比
template <typename K, typename V>
class SkipList {
private:
    static constexpr int kMaxLevel = 16;

    struct Node {
        K key;
        V value;
        int level;
        Node** forward;

        Node(int lvl, const K& k, const V& v) : key(k), value(v), level(lvl) {
            forward = new Node*[lvl + 1];
            for (int i = 0; i <= lvl; ++i) {
                forward[i] = nullptr;
            }
        }
        ~Node() { delete[] forward; }
    };

    Node* head_ = nullptr;
    int currentLevel_ = 0;
    size_t size_ = 0;
    uint64_t rngState_ = 0x9e3779b97f4a7c15ULL;

    int randomLevel() {
        int lvl = 0;
        while (lvl < kMaxLevel) {
            // xorshift64*
            rngState_ ^= rngState_ >> 12;
            rngState_ ^= rngState_ << 25;
            rngState_ ^= rngState_ >> 27;
            uint64_t r = rngState_ * 2685821657736338717ULL;
            if ((r & 3ULL) != 0ULL) {  // p = 0.25
                break;
            }
            ++lvl;
        }
        return lvl;
    }

public:
    SkipList() { head_ = new Node(kMaxLevel, K{}, V{}); }

    ~SkipList() {
        clear();
        delete head_;
    }

    SkipList(const SkipList&) = delete;
    SkipList& operator=(const SkipList&) = delete;

    size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return size_ == 0; }

    void clear() {
        Node* curr = head_->forward[0];
        while (curr != nullptr) {
            Node* next = curr->forward[0];
            delete curr;
            curr = next;
        }
        for (int i = 0; i <= kMaxLevel; ++i) {
            head_->forward[i] = nullptr;
        }
        currentLevel_ = 0;
        size_ = 0;
    }

    void insertOrAssign(const K& key, const V& value) {
        Node* update[kMaxLevel + 1];
        Node* curr = head_;
        for (int i = currentLevel_; i >= 0; --i) {
            while (curr->forward[i] != nullptr && curr->forward[i]->key < key) {
                curr = curr->forward[i];
            }
            update[i] = curr;
        }
        curr = curr->forward[0];
        if (curr != nullptr && curr->key == key) {
            curr->value = value;
            return;
        }

        int newLvl = randomLevel();
        if (newLvl > currentLevel_) {
            for (int i = currentLevel_ + 1; i <= newLvl; ++i) {
                update[i] = head_;
            }
            currentLevel_ = newLvl;
        }

        Node* newNode = new Node(newLvl, key, value);
        for (int i = 0; i <= newLvl; ++i) {
            newNode->forward[i] = update[i]->forward[i];
            update[i]->forward[i] = newNode;
        }
        ++size_;
    }

    V* find(const K& key) {
        Node* curr = head_;
        for (int i = currentLevel_; i >= 0; --i) {
            while (curr->forward[i] != nullptr && curr->forward[i]->key < key) {
                curr = curr->forward[i];
            }
        }
        curr = curr->forward[0];
        if (curr != nullptr && curr->key == key) {
            return &curr->value;
        }
        return nullptr;
    }

    const V* find(const K& key) const {
        const Node* curr = head_;
        for (int i = currentLevel_; i >= 0; --i) {
            while (curr->forward[i] != nullptr && curr->forward[i]->key < key) {
                curr = curr->forward[i];
            }
        }
        curr = curr->forward[0];
        if (curr != nullptr && curr->key == key) {
            return &curr->value;
        }
        return nullptr;
    }

    bool erase(const K& key) {
        Node* update[kMaxLevel + 1];
        Node* curr = head_;
        for (int i = currentLevel_; i >= 0; --i) {
            while (curr->forward[i] != nullptr && curr->forward[i]->key < key) {
                curr = curr->forward[i];
            }
            update[i] = curr;
        }
        curr = curr->forward[0];
        if (curr == nullptr || !(curr->key == key)) {
            return false;
        }
        for (int i = 0; i <= currentLevel_; ++i) {
            if (update[i]->forward[i] != curr) {
                break;
            }
            update[i]->forward[i] = curr->forward[i];
        }
        delete curr;
        while (currentLevel_ > 0 && head_->forward[currentLevel_] == nullptr) {
            --currentLevel_;
        }
        --size_;
        return true;
    }
};

}  // namespace travel::ds
