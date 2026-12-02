#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "ds/hash_table.h"

namespace travel::core {

// 1. KMP 字符串匹配（返回所有匹配起始字节偏移，手写前缀函数，时间复杂度 O(N + M)）
std::vector<size_t> kmpSearch(const std::string& text, const std::string& pattern);
bool kmpContains(const std::string& text, const std::string& pattern);

// 2. Boyer-Moore-Horspool 字符串匹配（坏字符启发式，平均亚线性 O(N / M)）
std::vector<size_t> boyerMooreSearch(const std::string& text, const std::string& pattern);
bool boyerMooreContains(const std::string& text, const std::string& pattern);

// 3. AC 自动机（Aho-Corasick）多模式匹配，一次扫描同时匹配多个关键词 O(N + sum(M_i) + Z)
class AhoCorasick {
public:
    AhoCorasick();
    void addPattern(const std::string& pattern);
    void build();
    // 返回匹配到的所有模式索引（去重后或按命中次数）
    std::vector<int> searchMatchedPatternIds(const std::string& text) const;
    bool matchesAll(const std::string& text) const;
    bool matchesAny(const std::string& text) const;
    size_t patternCount() const noexcept { return patternCount_; }

private:
    struct Node {
        int next[256];
        int fail = 0;
        std::vector<int> outputs;
        Node() {
            for (int i = 0; i < 256; ++i) {
                next[i] = -1;
            }
        }
    };

    std::vector<Node> trie_;
    size_t patternCount_ = 0;
    bool built_ = false;
};

// 4. UTF-8 中文双字 Bi-gram + 英文词元分词器
std::vector<std::string> tokenizeUtf8(const std::string& text);

// 5. 自研倒排索引（底层使用自研 HashTable，避免全文检索退化为 O(N) 线性扫描）
class InvertedIndex {
public:
    void addDocument(int docId, const std::string& text);
    void removeDocument(int docId);
    void clear();

    // 多关键词/短语查询：对候选文档 ID 集合求交集，再结合短语顺序验证
    std::vector<int> searchCandidates(const std::string& query) const;
    size_t termCount() const noexcept { return postings_.size(); }

private:
    // term -> ordered/unique docIds
    ds::HashTable<std::string, std::vector<int>> postings_;
    // docId -> terms (用于增量删除/更新)
    ds::HashTable<int, std::vector<std::string>> docTerms_;
};

}  // namespace travel::core
