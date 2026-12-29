// include/core/poi_query.h
// 成员 B：高效多关键字查询引擎（杜绝 O(n) 扫描）
//
// 课程要求：「需求中要求根据名字、类别等进行多关键字查询……支持关键字组合检索、
// 查询结果二次筛选；复杂度不得退化为 O(n)」。
//
// 本模块由三种自研索引协同工作：
//   1) Trie 树（include/ds/trie.h）——名称前缀检索、英文名前缀检索；
//      countPrefix 做 O(1) 剪枝，前缀下候选为零的分支不再展开。
//   2) 倒排索引（本文件 InvertedIndex）——token -> 候选编号集合，
//      值是升序 ArrayList<int>，求交用「双指针归并」，并始终以最小集合为驱动。
//   3) 哈希表（include/ds/hash_table.h）——uid -> 候选下标，O(1) 精确定位。
//
// 查询语义：
//   关键字之间是「与」关系（AND），每个关键字内部可命中名称/英文名/类别/标签/简介；
//   名称与类别支持前缀匹配（「故」能命中「故宫博物院」），其余字段按子串匹配；
//   结果内二次筛选（filter）不重新分词，直接对上一轮结果集做 O(m·|条件|) 过滤。
//
// 复杂度：建索引 O(D·L)（D 篇文档、L 平均词数）；查询 O(min(|S|)·log ... 的双指针归并)，
//        与候选总量 N 无关；二次筛选 O(上一轮结果数 × 条件数)。
// 边界条件：空索引查询返回空；未知关键字返回空；limit<=0 视为不限制；
//          filter 条件全空视为不过滤。
#pragma once

#include <string>

#include "common/poi_types.h"
#include "ds/array_list.h"
#include "ds/hash_table.h"
#include "ds/topk.h"
#include "ds/trie.h"

namespace ts {

// 升序整数集合（倒排列表）。成员用 ArrayList 连续存储，求交是双指针归并。
class PostingList {
public:
    void add(int id);              // 追加（要求外部按升序调用）
    void addUnordered(int id);     // 追加后由 sort() 定序
    void sort();
    bool contains(int id) const;   // 二分查找 O(log n)
    const ArrayList<int>& ids() const { return ids_; }
    int size() const { return ids_.size(); }
    void clear() { ids_.clear(); }

private:
    ArrayList<int> ids_;
};

// 倒排索引：token -> PostingList
class InvertedIndex {
public:
    void add(int id, const std::string& token);
    const PostingList* find(const std::string& token) const;
    // 多 token 求交；tokens 为空返回空
    void intersect(const ArrayList<std::string>& tokens, ArrayList<int>* out) const;
    int tokenCount() const { return table_.size(); }
    long long postingCount() const;
    void clear() { table_.clear(); }

private:
    travel::ds::HashTable<std::string, PostingList> table_;
};

// 二次筛选条件：所有非空字段之间是「与」关系
struct QueryFilter {
    std::string category;   // 类别（精确或前缀）
    std::string region;     // 地区（子串）
    std::string tag;        // 标签（子串）
    double minRating = 0.0; // 最低评分
    double maxTicket = -1.0;// 最高票价（-1 表示不限）
    bool requireHours = false;  // 只保留有开放时间信息的候选
};

// 单次查询的统计信息（供报告做复杂度实测对比）
struct QueryStats {
    int scanned = 0;        // 被扫描的候选数（应为 0 或远小于候选总量）
    int candidates = 0;     // 索引给出的候选数
    int returned = 0;       // 最终返回数
    long long comparisons = 0;
    double micros = 0.0;
};

enum class QueryMode {
    Indexed = 0,  // 索引查询（默认）
    LinearScan = 1,  // 线性扫描（仅用于对照组，证明索引的必要性）
};

inline const char* queryModeName(QueryMode m) {
    return m == QueryMode::Indexed ? "索引查询" : "线性扫描（对照组）";
}

class PoiQueryEngine {
public:
    PoiQueryEngine() = default;

    void build(const ArrayList<PoiCandidate>& candidates);
    void clear();

    int size() const { return candidates_.size(); }
    const ArrayList<PoiCandidate>& candidates() const { return candidates_; }
    const PoiCandidate* at(int uid) const;

    // 多关键字查询：keywords 全部命中才算命中
    // mode = LinearScan 时为暴力对照组，用于证明索引把 O(n) 降为 O(k)
    ArrayList<const PoiCandidate*> query(const ArrayList<std::string>& keywords,
                                         const QueryFilter* filter,
                                         int limit,
                                         QueryMode mode,
                                         QueryStats* stats) const;

    // 在上一轮查询结果 UID 子集内继续执行多关键字联合查询与二次筛选
    ArrayList<const PoiCandidate*> queryWithin(const ArrayList<int>& baseUids,
                                               const ArrayList<std::string>& keywords,
                                               const QueryFilter* filter,
                                               int limit,
                                               QueryMode mode,
                                               QueryStats* stats) const;

    // 名称前缀联想（Trie）：返回最多 limit 个候选编号
    ArrayList<const PoiCandidate*> autoComplete(const std::string& prefix, int limit) const;

    // 按类别聚合计数（Top-K 热词，用自研堆）
    ArrayList<std::pair<std::string, int>> categoryTopK(int k) const;

    // 供报告展示索引规模
    int trieNodeCount() const { return nameTrie_.nodeCount(); }
    int tokenCount() const { return inverted_.tokenCount(); }
    long long postingCount() const { return inverted_.postingCount(); }

private:
    static bool matchKeywords(const PoiCandidate& poi, const ArrayList<std::string>& keywords);
    static bool matchFilter(const PoiCandidate& poi, const QueryFilter& filter);
    static void tokenize(const PoiCandidate& poi, ArrayList<std::string>* tokens);

    ArrayList<PoiCandidate> candidates_;
    travel::ds::HashTable<int, int> uidToIndex_;
    travel::ds::Trie nameTrie_;    // 名称/英文名前缀 -> 候选下标
    travel::ds::Trie tagTrie_;     // 标签 token -> 候选下标（按 uid 计数用不到，保留给联想）
    InvertedIndex inverted_;       // token -> 候选下标集合
};

}  // namespace ts
