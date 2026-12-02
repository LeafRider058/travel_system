// include/ds/array_list.h
// 自研动态数组：核心路径上替代 std::vector，提供 PushBack / 扩容 / Rule of Five
#pragma once

#include <cstddef>
#include <utility>

namespace ts {

template <typename T>
class ArrayList {
public:
    ArrayList() = default;

    explicit ArrayList(int cap) { if (cap > 0) reserve(cap); }

    ArrayList(const ArrayList& other) { copyFrom(other); }

    ArrayList(ArrayList&& other) noexcept
        : data_(other.data_), size_(other.size_), cap_(other.cap_) {
        other.data_ = nullptr;
        other.size_ = 0;
        other.cap_ = 0;
    }

    ArrayList& operator=(const ArrayList& other) {
        if (this != &other) {
            ArrayList tmp(other);
            swap(tmp);
        }
        return *this;
    }

    ArrayList& operator=(ArrayList&& other) noexcept {
        if (this != &other) {
            release();
            data_ = other.data_;
            size_ = other.size_;
            cap_ = other.cap_;
            other.data_ = nullptr;
            other.size_ = 0;
            other.cap_ = 0;
        }
        return *this;
    }

    ~ArrayList() { release(); }

    void swap(ArrayList& other) noexcept {
        std::swap(data_, other.data_);
        std::swap(size_, other.size_);
        std::swap(cap_, other.cap_);
    }

    void reserve(int cap) {
        if (cap <= cap_) return;
        T* fresh = new T[static_cast<std::size_t>(cap)];
        for (int i = 0; i < size_; ++i) fresh[i] = std::move(data_[i]);
        delete[] data_;
        data_ = fresh;
        cap_ = cap;
    }

    void pushBack(const T& v) {
        growIfNeeded();
        data_[size_++] = v;
    }

    void pushBack(T&& v) {
        growIfNeeded();
        data_[size_++] = std::move(v);
    }

    void popBack() { if (size_ > 0) --size_; }

    void clear() { size_ = 0; }

    void resize(int n) {
        if (n > cap_) reserve(n);
        if (n > size_) {
            for (int i = size_; i < n; ++i) data_[i] = T{};
        }
        size_ = n;
    }

    void fill(const T& v) {
        for (int i = 0; i < size_; ++i) data_[i] = v;
    }

    int size() const { return size_; }
    int capacity() const { return cap_; }
    bool empty() const { return size_ == 0; }

    T& operator[](int i) { return data_[i]; }
    const T& operator[](int i) const { return data_[i]; }

    T& back() { return data_[size_ - 1]; }
    const T& back() const { return data_[size_ - 1]; }

    T* begin() { return data_; }
    T* end() { return data_ + size_; }
    const T* begin() const { return data_; }
    const T* end() const { return data_ + size_; }

private:
    void growIfNeeded() {
        if (size_ < cap_) return;
        int next = (cap_ == 0) ? 8 : cap_ * 2;
        reserve(next);
    }

    void copyFrom(const ArrayList& other) {
        if (other.size_ > 0) {
            data_ = new T[static_cast<std::size_t>(other.size_)];
            for (int i = 0; i < other.size_; ++i) data_[i] = other.data_[i];
        }
        size_ = other.size_;
        cap_ = other.size_;
    }

    void release() {
        delete[] data_;
        data_ = nullptr;
        size_ = 0;
        cap_ = 0;
    }

    T* data_ = nullptr;
    int size_ = 0;
    int cap_ = 0;
};

}  // namespace ts
