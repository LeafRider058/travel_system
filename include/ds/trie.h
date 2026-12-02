// include/ds/trie.h
// 自研前缀树（Trie，字典树）——成员 B 的名称/前缀检索核心结构
//
// 设计要点：
//   * 不使用 std::map / std::unordered_map / std::vector 顶替，节点与边全部由
//     自研 ArrayList 以「下标即指针」的方式连续存储，缓存友好且无指针追踪开销；
//   * 每个节点维护 firstEdge 链（同层兄弟用 nextEdge 串成链），边只存 1 个字节，
//     UTF-8 中文天然按字节走树，无需额外编码转换；
//   * 每个节点维护 subtreeCount，前缀计数 O(|prefix|)，无需遍历子树；
//   * 前缀枚举为 O(|prefix| + 结果集)。
//
// 复杂度：
//   插入/精确查找  O(L * B)；L 为键长（字节），B 为节点平均出边数（实测 < 8）
//   前缀计数      O(L)
//   前缀枚举      O(L + K)
//   空间          O(节点数 * (12 字节) + 边数 * 9 字节)
//
// 边界条件：空键可插入（表示空串键）、重复键覆盖旧值、空树查询返回空、
//           超出实际长度的前缀返回 0、limit <= 0 表示不限制。
#pragma once

#include <string>

#include "ds/array_list.h"

namespace travel::ds {

using ts::ArrayList;  // 自研动态数组（定义于 ts 命名空间）

class Trie {
public:
    // 一条 Trie 边：字符（UTF-8 单字节）+ 孩子节点下标 + 同层下一个兄弟边
    struct Edge {
        unsigned char byte = 0;
        int child = -1;
        int next = -1;
    };

    // 一个 Trie 节点：首条出边 + 终止标记（-1 表示非词尾，否则为 value 下标）+ 子树键数
    struct Node {
        int firstEdge = -1;
        int value = -1;
        int subtreeCount = 0;
    };

    Trie() = default;

    void clear() {
        nodes_.clear();
        edges_.clear();
        values_.clear();
    }

    // 插入或覆盖一个键，返回其 value 在内部表中的下标
    int insert(const std::string& key, int value) {
        int node = ensureRoot();
        nodes_[node].subtreeCount += 1;
        for (std::size_t i = 0; i < key.size(); ++i) {
            const unsigned char b = static_cast<unsigned char>(key[i]);
            const int child = findOrAddChild(node, b);
            node = child;
            nodes_[node].subtreeCount += 1;
        }
        Node& leaf = nodes_[node];
        if (leaf.value < 0) {
            values_.pushBack(value);
            leaf.value = values_.size() - 1;
        } else {
            values_[leaf.value] = value;
        }
        return leaf.value;
    }

    // 精确查找：命中返回 value 指针，否则 nullptr
    const int* find(const std::string& key) const {
        const int node = walk(key);
        if (node < 0) return nullptr;
        const int slot = nodes_[node].value;
        if (slot < 0) return nullptr;
        return &values_[slot];
    }

    bool contains(const std::string& key) const { return find(key) != nullptr; }

    // 以 prefix 为前缀的键数量；O(|prefix|)
    int countPrefix(const std::string& prefix) const {
        const int node = walk(prefix);
        if (node < 0) return 0;
        return nodes_[node].subtreeCount;
    }

    // 前缀枚举：把 prefix 下所有键（含 prefix 自身）写入 keys/values。
    // limit <= 0 表示不限制；返回实际写入条数。
    int collectPrefix(const std::string& prefix, ArrayList<std::string>* keys,
                      ArrayList<int>* values, int limit = 0) const {
        if (keys == nullptr || values == nullptr) return 0;
        const int root = walk(prefix);
        if (root < 0) return 0;
        int written = 0;
        std::string buffer = prefix;
        collectFrom(root, buffer, keys, values, limit, &written);
        return written;
    }

    // 统计所有键数量
    int size() const { return static_cast<int>(values_.size()); }
    int nodeCount() const { return nodes_.size(); }
    int edgeCount() const { return edges_.size(); }
    bool empty() const { return values_.empty(); }

    const ArrayList<Node>& nodes() const { return nodes_; }
    const ArrayList<Edge>& edges() const { return edges_; }

private:
    int ensureRoot() {
        if (nodes_.empty()) nodes_.pushBack(Node{});
        return 0;
    }

    int findOrAddChild(int parent, unsigned char b) {
        for (int e = nodes_[parent].firstEdge; e >= 0; e = edges_[e].next) {
            if (edges_[e].byte == b) return edges_[e].child;
        }
        Edge edge;
        edge.byte = b;
        edge.child = nodes_.size();
        edge.next = nodes_[parent].firstEdge;
        edges_.pushBack(edge);
        const int newEdge = edges_.size() - 1;
        nodes_[parent].firstEdge = newEdge;
        nodes_.pushBack(Node{});
        return edge.child;
    }

    int walk(const std::string& key) const {
        if (nodes_.empty()) return -1;
        int node = 0;
        for (std::size_t i = 0; i < key.size(); ++i) {
            const unsigned char b = static_cast<unsigned char>(key[i]);
            int next = -1;
            for (int e = nodes_[node].firstEdge; e >= 0; e = edges_[e].next) {
                if (edges_[e].byte == b) {
                    next = edges_[e].child;
                    break;
                }
            }
            if (next < 0) return -1;
            node = next;
        }
        return node;
    }

    void collectFrom(int node, std::string& buffer, ArrayList<std::string>* keys,
                     ArrayList<int>* values, int limit, int* written) const {
        if (limit > 0 && *written >= limit) return;
        if (nodes_[node].value >= 0) {
            keys->pushBack(buffer);
            values->pushBack(values_[nodes_[node].value]);
            *written += 1;
            if (limit > 0 && *written >= limit) return;
        }
        for (int e = nodes_[node].firstEdge; e >= 0; e = edges_[e].next) {
            buffer.push_back(static_cast<char>(edges_[e].byte));
            collectFrom(edges_[e].child, buffer, keys, values, limit, written);
            buffer.pop_back();
            if (limit > 0 && *written >= limit) return;
        }
    }

    ArrayList<Node> nodes_;
    ArrayList<Edge> edges_;
    ArrayList<int> values_;
};

}  // namespace travel::ds
