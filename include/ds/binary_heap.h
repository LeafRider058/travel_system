// include/ds/binary_heap.h
// 自研二叉最小堆（带 decrease-key 的索引堆）
// 用途：Dijkstra / A* 的开放集，替代 std::priority_queue
// 复杂度：insert / decreaseKey / popMin 均为 O(log n)，取最小 O(1)
#pragma once

#include <cstddef>

#include "ds/array_list.h"

namespace ts {

class MinIndexHeap {
public:
    explicit MinIndexHeap(int capacity = 0) { reset(capacity); }

    // n 为外部编号空间大小（例如图的节点数）
    void reset(int n) {
        key_.resize(n);
        key_.fill(0.0);
        pos_.resize(n);
        pos_.fill(-1);
        heap_.clear();
        heap_.reserve(n > 0 ? n : 8);
    }

    int size() const { return heap_.size(); }
    bool empty() const { return heap_.empty(); }
    int capacity() const { return pos_.size(); }

    bool contains(int id) const {
        return id >= 0 && id < pos_.size() && pos_[id] >= 0;
    }

    double keyOf(int id) const { return key_[id]; }

    // id 不存在则插入，存在则按需下调 key
    void insertOrDecrease(int id, double k) {
        if (contains(id)) {
            if (k < key_[id]) {
                key_[id] = k;
                siftUp(pos_[id]);
            }
            return;
        }
        key_[id] = k;
        heap_.pushBack(id);
        pos_[id] = heap_.size() - 1;
        siftUp(heap_.size() - 1);
    }

    void decreaseKey(int id, double k) {
        if (!contains(id) || k >= key_[id]) return;
        key_[id] = k;
        siftUp(pos_[id]);
    }

    int minId() const { return heap_[0]; }
    double minKey() const { return key_[heap_[0]]; }

    int popMin() {
        int top = heap_[0];
        int last = heap_.back();
        heap_.popBack();
        pos_[top] = -1;
        if (!heap_.empty()) {
            heap_[0] = last;
            pos_[last] = 0;
            siftDown(0);
        }
        return top;
    }

private:
    void siftUp(int i) {
        int id = heap_[i];
        double k = key_[id];
        while (i > 0) {
            int parent = (i - 1) >> 1;
            int pid = heap_[parent];
            if (key_[pid] <= k) break;
            heap_[i] = pid;
            pos_[pid] = i;
            i = parent;
        }
        heap_[i] = id;
        pos_[id] = i;
    }

    void siftDown(int i) {
        const int n = heap_.size();
        int id = heap_[i];
        double k = key_[id];
        for (;;) {
            int child = i * 2 + 1;
            if (child >= n) break;
            if (child + 1 < n && key_[heap_[child + 1]] < key_[heap_[child]]) ++child;
            if (key_[heap_[child]] >= k) break;
            heap_[i] = heap_[child];
            pos_[heap_[i]] = i;
            i = child;
        }
        heap_[i] = id;
        pos_[id] = i;
    }

    ArrayList<int> heap_;     // 堆数组：槽位 -> 节点编号
    ArrayList<double> key_;   // 节点编号 -> 当前距离
    ArrayList<int> pos_;      // 节点编号 -> 堆内槽位（-1 表示不在堆中）
};

}  // namespace ts
