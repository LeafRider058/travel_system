#pragma once

#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

namespace travel::ds {

// 自研二叉最小堆（不依赖 std::priority_queue）
// Compare(a, b) == true 表示 a 应该排在 b 的上方（更“小”）
template <typename T, typename Compare>
class BinaryHeap {
private:
    std::vector<T> data_;
    Compare comp_;

    void siftUp(size_t idx) {
        while (idx > 0) {
            size_t parent = (idx - 1) / 2;
            if (comp_(data_[idx], data_[parent])) {
                std::swap(data_[idx], data_[parent]);
                idx = parent;
            } else {
                break;
            }
        }
    }

    void siftDown(size_t idx) {
        size_t n = data_.size();
        while (true) {
            size_t best = idx;
            size_t left = 2 * idx + 1;
            size_t right = 2 * idx + 2;
            if (left < n && comp_(data_[left], data_[best])) {
                best = left;
            }
            if (right < n && comp_(data_[right], data_[best])) {
                best = right;
            }
            if (best != idx) {
                std::swap(data_[idx], data_[best]);
                idx = best;
            } else {
                break;
            }
        }
    }

public:
    explicit BinaryHeap(Compare comp = Compare{}) : comp_(std::move(comp)) {}

    bool empty() const noexcept { return data_.empty(); }
    size_t size() const noexcept { return data_.size(); }
    void reserve(size_t n) { data_.reserve(n); }

    const T& top() const {
        if (data_.empty()) {
            throw std::out_of_range("BinaryHeap::top on empty heap");
        }
        return data_[0];
    }

    void push(const T& val) {
        data_.push_back(val);
        siftUp(data_.size() - 1);
    }

    void push(T&& val) {
        data_.push_back(std::move(val));
        siftUp(data_.size() - 1);
    }

    T pop() {
        if (data_.empty()) {
            throw std::out_of_range("BinaryHeap::pop on empty heap");
        }
        T topVal = std::move(data_[0]);
        data_[0] = std::move(data_.back());
        data_.pop_back();
        if (!data_.empty()) {
            siftDown(0);
        }
        return topVal;
    }

    void replaceTop(const T& val) {
        if (data_.empty()) {
            push(val);
            return;
        }
        data_[0] = val;
        siftDown(0);
    }
};

// 自研局部排序 Top-K 算法：使用大小为 K 的最小堆，时间复杂度 O(N log K)，无需完全排序
// isBetter(a, b) == true 表示 a 优于 b（应排在前面）
template <typename T, typename BetterComp>
std::vector<T> selectTopK(const std::vector<T>& items, size_t k, BetterComp isBetter) {
    if (k == 0 || items.empty()) {
        return {};
    }
    if (k > items.size()) {
        k = items.size();
    }

    // 堆顶维护当前 Top-K 中最“差”的元素
    auto worseOnTop = [&isBetter](const T& a, const T& b) {
        return isBetter(b, a);
    };
    BinaryHeap<T, decltype(worseOnTop)> minHeap(worseOnTop);
    minHeap.reserve(k);

    for (const auto& item : items) {
        if (minHeap.size() < k) {
            minHeap.push(item);
        } else if (isBetter(item, minHeap.top())) {
            minHeap.replaceTop(item);
        }
    }

    std::vector<T> result(minHeap.size());
    for (size_t i = result.size(); i > 0; --i) {
        result[i - 1] = minHeap.pop();
    }
    return result;
}

// 自研三数取中快速排序（用于与 Top-K 局部排序对比性能，不依赖 std::sort）
template <typename T, typename BetterComp>
void quickSortImpl(std::vector<T>& arr, int left, int right, BetterComp& isBetter) {
    if (left >= right) {
        return;
    }
    int mid = left + (right - left) / 2;
    if (isBetter(arr[mid], arr[left])) std::swap(arr[mid], arr[left]);
    if (isBetter(arr[right], arr[left])) std::swap(arr[right], arr[left]);
    if (isBetter(arr[right], arr[mid])) std::swap(arr[right], arr[mid]);

    T pivot = arr[mid];
    int i = left;
    int j = right;
    while (i <= j) {
        while (isBetter(arr[i], pivot)) ++i;
        while (isBetter(pivot, arr[j])) --j;
        if (i <= j) {
            std::swap(arr[i], arr[j]);
            ++i;
            --j;
        }
    }
    if (left < j) quickSortImpl(arr, left, j, isBetter);
    if (i < right) quickSortImpl(arr, i, right, isBetter);
}

template <typename T, typename BetterComp>
void quickSort(std::vector<T>& arr, BetterComp isBetter) {
    if (arr.size() <= 1) {
        return;
    }
    quickSortImpl(arr, 0, static_cast<int>(arr.size()) - 1, isBetter);
}

}  // namespace travel::ds
