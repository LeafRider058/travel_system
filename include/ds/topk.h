// include/ds/topk.h
// 成员 B：Top-K 动态推荐的核心数据结构与三种排序策略
//
//   1) selectTopKList —— 大小为 K 的最小堆做「不完全排序」，O(N log K)，无需全排序
//   2) quickSortList   —— 三数取中快排，O(N log N) 平均，用于与 Top-K 对比
//   3) mergeSortList   —— 自顶向下归并排序，O(N log N) 稳定，用于与快排对比
//   4) IndexedTopK     —— 带下标哈希的索引堆，支持动态改分 O(log N)，供推荐引擎实时更新
//
// 全部基于自研 ArrayList / HashTable 实现，不使用 std::vector / std::priority_queue。
//
// 边界条件：k <= 0 返回空；k > N 自动收敛为 N；空集合安全；重复 uid 覆盖而非追加；
//           IndexedTopK 空堆取 topK 返回空；删除不存在的 id 返回 false。
#pragma once

#include "ds/array_list.h"
#include "ds/hash_table.h"

namespace travel::ds {

using ts::ArrayList;  // 自研动态数组（定义于 ts 命名空间）

// ---------------------------------------------------------------------------
// 通用堆操作：Comp(a, b) == true 表示 a 应更靠近堆顶
// ---------------------------------------------------------------------------

template <typename T, typename Comp>
void heapPush(ArrayList<T>& heap, const T& value, const Comp& comp) {
    heap.pushBack(value);
    int i = heap.size() - 1;
    while (i > 0) {
        const int parent = (i - 1) >> 1;
        if (comp(heap[i], heap[parent])) {
            T tmp = heap[i];
            heap[i] = heap[parent];
            heap[parent] = tmp;
            i = parent;
        } else {
            break;
        }
    }
}

template <typename T, typename Comp>
T heapPop(ArrayList<T>& heap, const Comp& comp) {
    T top = heap[0];
    const int last = heap.size() - 1;
    heap[0] = heap[last];
    heap.popBack();
    const int n = heap.size();
    int i = 0;
    for (;;) {
        const int l = i * 2 + 1;
        if (l >= n) break;
        const int r = l + 1;
        int best = l;
        if (r < n && comp(heap[r], heap[l])) best = r;
        if (!comp(heap[best], heap[i])) break;
        T tmp = heap[i];
        heap[i] = heap[best];
        heap[best] = tmp;
        i = best;
    }
    return top;
}

// 「替换堆顶后下沉」，供 selectTopKList 使用
template <typename T, typename Comp>
void heapSiftDown(ArrayList<T>& heap, const Comp& comp) {
    const int n = heap.size();
    int i = 0;
    for (;;) {
        const int l = i * 2 + 1;
        if (l >= n) break;
        const int r = l + 1;
        int best = l;
        if (r < n && comp(heap[r], heap[l])) best = r;
        if (!comp(heap[best], heap[i])) break;
        T tmp = heap[i];
        heap[i] = heap[best];
        heap[best] = tmp;
        i = best;
    }
}

// ---------------------------------------------------------------------------
// 1) Top-K 局部排序：大小为 K 的最小堆，堆顶是当前 Top-K 中最差的那个
//    复杂度 O(N log K)；比较次数可通过 comparisons 输出，供报告取数
// ---------------------------------------------------------------------------
template <typename T, typename Better>
ArrayList<T> selectTopKList(const ArrayList<T>& items, int k, Better better,
                            long long* comparisons = nullptr) {
    ArrayList<T> result;
    if (k <= 0 || items.empty()) return result;
    if (k > items.size()) k = items.size();

    long long cmp = 0;
    // 「更差者优先上浮」=> 用 Better 取反构造最小堆语义
    auto worseFirst = [&](const T& a, const T& b) {
        ++cmp;
        return better(b, a);
    };

    ArrayList<T> heap;
    heap.reserve(k);
    for (int i = 0; i < items.size(); ++i) {
        const T& item = items[i];
        if (heap.size() < k) {
            heapPush(heap, item, worseFirst);
        } else {
            ++cmp;
            if (better(item, heap[0])) heap[0] = item, heapSiftDown(heap, worseFirst);
        }
    }

    // 出堆顺序为「由差到好」，反向写入即得降序结果
    result.reserve(heap.size());
    result.resize(heap.size());
    for (int i = heap.size() - 1; i >= 0; --i) result[i] = heapPop(heap, worseFirst);
    if (comparisons != nullptr) *comparisons = cmp;
    return result;
}

// ---------------------------------------------------------------------------
// 2) 三数取中快速排序（原地，O(N log N) 平均 / O(N^2) 最差但三数取中已大幅规避）
// ---------------------------------------------------------------------------
namespace detail {

template <typename T, typename Better>
void quickSortRange(ArrayList<T>& arr, int left, int right, const Better& better,
                    long long* cmp) {
    if (left >= right) return;
    const int mid = left + ((right - left) >> 1);
    if (better(arr[mid], arr[left])) { T t = arr[mid]; arr[mid] = arr[left]; arr[left] = t; }
    if (better(arr[right], arr[left])) { T t = arr[right]; arr[right] = arr[left]; arr[left] = t; }
    if (better(arr[right], arr[mid])) { T t = arr[right]; arr[right] = arr[mid]; arr[mid] = t; }

    const T pivot = arr[mid];
    int i = left;
    int j = right;
    while (i <= j) {
        while (i <= j && better(arr[i], pivot)) ++i;
        while (i <= j && better(pivot, arr[j])) --j;
        if (i <= j) {
            T t = arr[i];
            arr[i] = arr[j];
            arr[j] = t;
            ++i;
            --j;
        }
        if (cmp != nullptr) *cmp += 2;
    }
    if (left < j) quickSortRange(arr, left, j, better, cmp);
    if (i < right) quickSortRange(arr, i, right, better, cmp);
}

template <typename T, typename Better>
void mergeSortRange(ArrayList<T>& arr, ArrayList<T>& buffer, int left, int right,
                    const Better& better, long long* cmp) {
    if (right - left < 1) return;
    const int mid = left + ((right - left) >> 1);
    mergeSortRange(arr, buffer, left, mid, better, cmp);
    mergeSortRange(arr, buffer, mid + 1, right, better, cmp);

    int i = left;
    int j = mid + 1;
    int k = left;
    while (i <= mid && j <= right) {
        if (cmp != nullptr) *cmp += 1;
        if (better(arr[i], arr[j])) {
            buffer[k++] = arr[i++];
        } else {
            buffer[k++] = arr[j++];
        }
    }
    while (i <= mid) buffer[k++] = arr[i++];
    while (j <= right) buffer[k++] = arr[j++];
    for (int t = left; t <= right; ++t) arr[t] = buffer[t];
}

}  // namespace detail

template <typename T, typename Better>
void quickSortList(ArrayList<T>& arr, Better better, long long* comparisons = nullptr) {
    long long cmp = 0;
    detail::quickSortRange(arr, 0, arr.size() - 1, better, &cmp);
    if (comparisons != nullptr) *comparisons = cmp;
}

// ---------------------------------------------------------------------------
// 3) 归并排序（稳定，O(N log N)，空间 O(N)）
// ---------------------------------------------------------------------------
template <typename T, typename Better>
void mergeSortList(ArrayList<T>& arr, Better better, long long* comparisons = nullptr) {
    if (arr.size() <= 1) return;
    ArrayList<T> buffer;
    buffer.resize(arr.size());
    long long cmp = 0;
    detail::mergeSortRange(arr, buffer, 0, arr.size() - 1, better, &cmp);
    if (comparisons != nullptr) *comparisons = cmp;
}

// ---------------------------------------------------------------------------
// 4) IndexedTopK：带「id -> 堆槽位」哈希索引的最大堆
//    支持 O(log N) 动态改分、插入、删除；取 Top-K 为 O(k log N)
//    这正是推荐引擎「支持动态变化」要求的核心结构
// ---------------------------------------------------------------------------
class IndexedTopK {
public:
    struct Entry {
        int id = -1;
        double score = 0.0;
    };

    IndexedTopK() = default;

    void reserve(int n) { heap_.reserve(n); }

    int size() const { return heap_.size(); }
    bool empty() const { return heap_.empty(); }
    void clear() {
        heap_.clear();
        pos_.clear();
    }

    long long comparisons() const { return cmp_; }
    void resetComparisons() { cmp_ = 0; }

    bool contains(int id) const { return pos_.contains(id); }

    double scoreOf(int id) const {
        const int* p = pos_.find(id);
        if (p == nullptr) return 0.0;
        return heap_[*p].score;
    }

    // 插入或更新分数；O(log N)
    void upsert(int id, double score) {
        const int* p = pos_.find(id);
        if (p != nullptr) {
            const int i = *p;
            const double old = heap_[i].score;
            heap_[i].score = score;
            ++cmp_;
            if (score > old) {
                siftUp(i);
            } else if (score < old) {
                siftDown(i);
            }
            return;
        }
        Entry e;
        e.id = id;
        e.score = score;
        heap_.pushBack(e);
        pos_.insertOrAssign(id, heap_.size() - 1);
        siftUp(heap_.size() - 1);
    }

    bool erase(int id) {
        const int* p = pos_.find(id);
        if (p == nullptr) return false;
        const int i = *p;
        const int last = heap_.size() - 1;
        heap_[i] = heap_[last];
        pos_.insertOrAssign(heap_[i].id, i);
        heap_.popBack();
        pos_.erase(id);
        if (i < heap_.size()) {
            siftUp(i);
            siftDown(i);
        }
        return true;
    }

    // 降序取出前 k 个（堆顶最大）；分数相同按 id 升序，保证结果可复现
    ArrayList<Entry> topK(int k) const {
        ArrayList<Entry> out;
        if (k <= 0 || heap_.empty()) return out;
        if (k > heap_.size()) k = heap_.size();

        ArrayList<Entry> copy;
        copy.reserve(heap_.size());
        for (int i = 0; i < heap_.size(); ++i) copy.pushBack(heap_[i]);

        auto better = [](const Entry& a, const Entry& b) {
            if (a.score != b.score) return a.score > b.score;
            return a.id < b.id;
        };
        out.reserve(k);
        for (int i = 0; i < k; ++i) out.pushBack(heapPop(copy, better));
        return out;
    }

private:
    static bool betterThan(const Entry& a, const Entry& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.id < b.id;
    }

    void siftUp(int i) {
        while (i > 0) {
            const int parent = (i - 1) >> 1;
            ++cmp_;
            if (!betterThan(heap_[i], heap_[parent])) break;
            swapNodes(i, parent);
            i = parent;
        }
    }

    void siftDown(int i) {
        const int n = heap_.size();
        for (;;) {
            const int l = i * 2 + 1;
            if (l >= n) break;
            const int r = l + 1;
            int best = l;
            if (r < n && betterThan(heap_[r], heap_[l])) best = r;
            ++cmp_;
            if (!betterThan(heap_[best], heap_[i])) break;
            swapNodes(i, best);
            i = best;
        }
    }

    void swapNodes(int a, int b) {
        Entry t = heap_[a];
        heap_[a] = heap_[b];
        heap_[b] = t;
        pos_.insertOrAssign(heap_[a].id, a);
        pos_.insertOrAssign(heap_[b].id, b);
    }

    ArrayList<Entry> heap_;
    HashTable<int, int> pos_;
    long long cmp_ = 0;
};

}  // namespace travel::ds
