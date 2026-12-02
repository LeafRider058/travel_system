#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace travel::ds {

// 自研哈希函数（FNV-1a 64-bit，不依赖 std::hash）
template <typename K>
struct CustomHash {
    size_t operator()(const K& key) const noexcept {
        if constexpr (std::is_integral_v<K>) {
            uint64_t x = static_cast<uint64_t>(key);
            x ^= x >> 33;
            x *= 0xff51afd7ed558ccdULL;
            x ^= x >> 33;
            x *= 0xc4ceb9fe1a85ec53ULL;
            x ^= x >> 33;
            return static_cast<size_t>(x);
        } else {
            return 0;
        }
    }
};

template <>
struct CustomHash<std::string> {
    size_t operator()(const std::string& key) const noexcept {
        uint64_t hash = 14695981039346656037ULL;
        for (unsigned char c : key) {
            hash ^= static_cast<uint64_t>(c);
            hash *= 1099511628211ULL;
        }
        return static_cast<size_t>(hash);
    }
};

// 自研动态扩容链地址法哈希表（平均 O(1) 插入、查找、删除）
template <typename K, typename V, typename Hasher = CustomHash<K>>
class HashTable {
private:
    struct Node {
        K key;
        V value;
        Node* next;
        Node(const K& k, const V& v, Node* n = nullptr) : key(k), value(v), next(n) {}
        Node(K&& k, V&& v, Node* n = nullptr) : key(std::move(k)), value(std::move(v)), next(n) {}
    };

    Node** buckets_ = nullptr;
    size_t capacity_ = 0;
    size_t size_ = 0;
    Hasher hasher_;

    static constexpr double kMaxLoadFactor = 0.75;

    void allocateBuckets(size_t cap) {
        capacity_ = cap;
        buckets_ = new Node*[capacity_];
        for (size_t i = 0; i < capacity_; ++i) {
            buckets_[i] = nullptr;
        }
    }

    void rehash(size_t newCap) {
        Node** newBuckets = new Node*[newCap];
        for (size_t i = 0; i < newCap; ++i) {
            newBuckets[i] = nullptr;
        }
        for (size_t i = 0; i < capacity_; ++i) {
            Node* curr = buckets_[i];
            while (curr != nullptr) {
                Node* next = curr->next;
                size_t idx = hasher_(curr->key) % newCap;
                curr->next = newBuckets[idx];
                newBuckets[idx] = curr;
                curr = next;
            }
        }
        delete[] buckets_;
        buckets_ = newBuckets;
        capacity_ = newCap;
    }

    void copyFrom(const HashTable& other) {
        allocateBuckets(other.capacity_);
        size_ = 0;
        for (size_t i = 0; i < other.capacity_; ++i) {
            Node* curr = other.buckets_[i];
            while (curr != nullptr) {
                insertOrAssign(curr->key, curr->value);
                curr = curr->next;
            }
        }
    }

public:
    explicit HashTable(size_t initialCapacity = 32) {
        if (initialCapacity < 8) {
            initialCapacity = 8;
        }
        allocateBuckets(initialCapacity);
    }

    ~HashTable() {
        clear();
        delete[] buckets_;
    }

    HashTable(const HashTable& other) { copyFrom(other); }

    HashTable& operator=(const HashTable& other) {
        if (this != &other) {
            clear();
            delete[] buckets_;
            copyFrom(other);
        }
        return *this;
    }

    HashTable(HashTable&& other) noexcept
        : buckets_(other.buckets_), capacity_(other.capacity_), size_(other.size_) {
        other.buckets_ = nullptr;
        other.capacity_ = 0;
        other.size_ = 0;
    }

    HashTable& operator=(HashTable&& other) noexcept {
        if (this != &other) {
            clear();
            delete[] buckets_;
            buckets_ = other.buckets_;
            capacity_ = other.capacity_;
            size_ = other.size_;
            other.buckets_ = nullptr;
            other.capacity_ = 0;
            other.size_ = 0;
        }
        return *this;
    }

    size_t size() const noexcept { return size_; }
    size_t bucketCount() const noexcept { return capacity_; }
    bool empty() const noexcept { return size_ == 0; }

    void clear() {
        if (buckets_ == nullptr) {
            return;
        }
        for (size_t i = 0; i < capacity_; ++i) {
            Node* curr = buckets_[i];
            while (curr != nullptr) {
                Node* next = curr->next;
                delete curr;
                curr = next;
            }
            buckets_[i] = nullptr;
        }
        size_ = 0;
    }

    void insertOrAssign(const K& key, const V& value) {
        if (static_cast<double>(size_ + 1) > static_cast<double>(capacity_) * kMaxLoadFactor) {
            rehash(capacity_ * 2);
        }
        size_t idx = hasher_(key) % capacity_;
        Node* curr = buckets_[idx];
        while (curr != nullptr) {
            if (curr->key == key) {
                curr->value = value;
                return;
            }
            curr = curr->next;
        }
        buckets_[idx] = new Node(key, value, buckets_[idx]);
        ++size_;
    }

    V* find(const K& key) {
        if (capacity_ == 0) {
            return nullptr;
        }
        size_t idx = hasher_(key) % capacity_;
        Node* curr = buckets_[idx];
        while (curr != nullptr) {
            if (curr->key == key) {
                return &curr->value;
            }
            curr = curr->next;
        }
        return nullptr;
    }

    const V* find(const K& key) const {
        if (capacity_ == 0) {
            return nullptr;
        }
        size_t idx = hasher_(key) % capacity_;
        Node* curr = buckets_[idx];
        while (curr != nullptr) {
            if (curr->key == key) {
                return &curr->value;
            }
            curr = curr->next;
        }
        return nullptr;
    }

    bool contains(const K& key) const { return find(key) != nullptr; }

    V& getOrCreate(const K& key) {
        if (V* ptr = find(key)) {
            return *ptr;
        }
        insertOrAssign(key, V{});
        return *find(key);
    }

    bool erase(const K& key) {
        if (capacity_ == 0) {
            return false;
        }
        size_t idx = hasher_(key) % capacity_;
        Node* curr = buckets_[idx];
        Node* prev = nullptr;
        while (curr != nullptr) {
            if (curr->key == key) {
                if (prev == nullptr) {
                    buckets_[idx] = curr->next;
                } else {
                    prev->next = curr->next;
                }
                delete curr;
                --size_;
                return true;
            }
            prev = curr;
            curr = curr->next;
        }
        return false;
    }

    template <typename Fn>
    void forEach(Fn&& fn) const {
        for (size_t i = 0; i < capacity_; ++i) {
            Node* curr = buckets_[i];
            while (curr != nullptr) {
                fn(curr->key, curr->value);
                curr = curr->next;
            }
        }
    }

    std::vector<std::pair<K, V>> toVector() const {
        std::vector<std::pair<K, V>> result;
        result.reserve(size_);
        forEach([&](const K& k, const V& v) { result.emplace_back(k, v); });
        return result;
    }
};

}  // namespace travel::ds
