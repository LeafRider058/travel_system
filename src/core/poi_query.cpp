// src/core/poi_query.cpp
// 成员 B：多关键字查询引擎实现（Trie + 二元组倒排索引 + 哈希定位）
#include "core/poi_query.h"

#include <chrono>
#include <string>

namespace ts {
namespace {

constexpr int kAsciiLowerDelta = 'a' - 'A';

bool isContinuationByte(unsigned char c) { return (c & 0xC0) == 0x80; }

// 把 UTF-8 串切成「码点字符串」数组；ASCII 直接小写化，CJK 保持原样。
void splitCodepoints(const std::string& text, ArrayList<std::string>* out) {
    std::string current;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (isContinuationByte(c)) {
            current.push_back(static_cast<char>(c));
            continue;
        }
        if (!current.empty()) {
            out->pushBack(current);
            current.clear();
        }
        // 只把 ASCII 分隔符当作切分点；中文标点按普通 UTF-8 字节走码点逻辑
        if (c == ' ' || c == '\t' || c == ',' || c == ';' || c == '|' || c == '/' || c == '-') {
            continue;  // 分隔符不进入索引
        }
        if (c >= 'A' && c <= 'Z') {
            current.push_back(static_cast<char>(c + kAsciiLowerDelta));
        } else {
            current.push_back(static_cast<char>(c));
        }
    }
    if (!current.empty()) out->pushBack(current);
}

// 为一段文本生成 1-gram 与 2-gram token
void emitGrams(const std::string& text, ArrayList<std::string>* tokens) {
    ArrayList<std::string> cps;
    splitCodepoints(text, &cps);
    for (int i = 0; i < cps.size(); ++i) {
        tokens->pushBack(cps[i]);
        if (i + 1 < cps.size()) {
            std::string bigram = cps[i] + cps[i + 1];
            tokens->pushBack(bigram);
        }
    }
}

bool containsIgnoreCase(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return true;
    if (haystack.size() < needle.size()) return false;
    const std::size_t last = haystack.size() - needle.size();
    for (std::size_t i = 0; i <= last; ++i) {
        bool ok = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            char a = haystack[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a + kAsciiLowerDelta);
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b + kAsciiLowerDelta);
            if (a != b) {
                ok = false;
                break;
            }
        }
        if (ok) return true;
    }
    return false;
}

double parseDouble(const std::string& text) {
    double value = 0.0;
    bool any = false;
    bool negative = false;
    double scale = 0.0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '-' && !any) {
            negative = true;
        } else if (c >= '0' && c <= '9') {
            any = true;
            if (scale > 0.0) {
                value += static_cast<double>(c - '0') / scale;
                scale *= 10.0;
            } else {
                value = value * 10.0 + static_cast<double>(c - '0');
            }
        } else if (c == '.' && any && scale == 0.0) {
            scale = 10.0;
        } else if (any) {
            break;
        }
    }
    return negative ? -value : value;
}

// 手写字节子串匹配（核心层禁止依赖 std::string::find）
bool containsBytes(const std::string& haystack, const char* needle) {
    if (needle == nullptr || needle[0] == '\0') return true;
    std::size_t nlen = 0;
    while (needle[nlen] != '\0') ++nlen;
    if (nlen > haystack.size()) return false;
    const std::size_t limit = haystack.size() - nlen;
    for (std::size_t i = 0; i <= limit; ++i) {
        std::size_t j = 0;
        while (j < nlen && haystack[i + j] == needle[j]) ++j;
        if (j == nlen) return true;
    }
    return false;
}

// 从门票文本粗糙提取数字（"免费" -> 0；"¥60" -> 60），无法解析返回 -1
double parseTicket(const std::string& text) {
    if (text.empty()) return -1.0;
    if (containsBytes(text, "免费")) return 0.0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] >= '0' && text[i] <= '9') return parseDouble(text.substr(i));
    }
    return -1.0;
}

}  // namespace

// ---------------------------------------------------------------------------
// PostingList
// ---------------------------------------------------------------------------
void PostingList::add(int id) {
    if (!ids_.empty() && ids_.back() >= id) {
        // 保持升序去重的兜底路径（正常构造顺序不会走到）
        for (int i = 0; i < ids_.size(); ++i) {
            if (ids_[i] == id) return;
            if (ids_[i] > id) {
                ArrayList<int> next;
                next.reserve(ids_.size() + 1);
                for (int j = 0; j < i; ++j) next.pushBack(ids_[j]);
                next.pushBack(id);
                for (int j = i; j < ids_.size(); ++j) next.pushBack(ids_[j]);
                ids_ = next;
                return;
            }
        }
    }
    ids_.pushBack(id);
}

void PostingList::addUnordered(int id) {
    for (int i = 0; i < ids_.size(); ++i) {
        if (ids_[i] == id) return;
    }
    ids_.pushBack(id);
}

void PostingList::sort() {
    auto better = [](int a, int b) { return a < b; };
    travel::ds::quickSortList(ids_, better, nullptr);
}

bool PostingList::contains(int id) const {
    int lo = 0;
    int hi = ids_.size() - 1;
    while (lo <= hi) {
        const int mid = lo + ((hi - lo) >> 1);
        if (ids_[mid] == id) return true;
        if (ids_[mid] < id) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// InvertedIndex
// ---------------------------------------------------------------------------
void InvertedIndex::add(int id, const std::string& token) {
    PostingList* list = table_.find(token);
    if (list == nullptr) {
        PostingList fresh;
        fresh.addUnordered(id);
        table_.insertOrAssign(token, fresh);
        return;
    }
    list->addUnordered(id);
}

const PostingList* InvertedIndex::find(const std::string& token) const {
    return table_.find(token);
}

long long InvertedIndex::postingCount() const {
    long long total = 0;
    table_.forEach([&](const std::string&, const PostingList& list) { total += list.size(); });
    return total;
}

void InvertedIndex::intersect(const ArrayList<std::string>& tokens, ArrayList<int>* out) const {
    out->clear();
    if (tokens.empty()) return;
    const PostingList* first = find(tokens[0]);
    if (first == nullptr) return;
    ArrayList<int> current = first->ids();
    for (int t = 1; t < tokens.size() && !current.empty(); ++t) {
        const PostingList* other = find(tokens[t]);
        if (other == nullptr) {
            current.clear();
            break;
        }
        ArrayList<int> merged;
        merged.reserve(current.size() < other->size() ? current.size() : other->size());
        const ArrayList<int>& b = other->ids();
        int i = 0;
        int j = 0;
        while (i < current.size() && j < b.size()) {
            if (current[i] == b[j]) {
                merged.pushBack(current[i]);
                ++i;
                ++j;
            } else if (current[i] < b[j]) {
                ++i;
            } else {
                ++j;
            }
        }
        current = merged;
    }
    *out = current;
}

// ---------------------------------------------------------------------------
// PoiQueryEngine
// ---------------------------------------------------------------------------
void PoiQueryEngine::clear() {
    candidates_.clear();
    uidToIndex_.clear();
    nameTrie_.clear();
    tagTrie_.clear();
    inverted_.clear();
}

void PoiQueryEngine::tokenize(const PoiCandidate& poi, ArrayList<std::string>* tokens) {
    emitGrams(poi.name, tokens);
    emitGrams(poi.nameEn, tokens);
    emitGrams(poi.category, tokens);
    emitGrams(poi.region, tokens);
    // tags 以 ';' 分隔，逐个标签建索引（含 1/2-gram）
    std::string current;
    for (std::size_t i = 0; i <= poi.tags.size(); ++i) {
        const char c = i < poi.tags.size() ? poi.tags[i] : ';';
        if (c == ';' || c == '|' || c == ',') {
            if (!current.empty()) {
                emitGrams(current, tokens);
                current.clear();
            }
        } else {
            current.push_back(c);
        }
    }
}

void PoiQueryEngine::build(const ArrayList<PoiCandidate>& candidates) {
    clear();
    candidates_ = candidates;
    for (int i = 0; i < candidates_.size(); ++i) {
        const PoiCandidate& poi = candidates_[i];
        if (poi.uid >= 0) uidToIndex_.insertOrAssign(poi.uid, i);

        nameTrie_.insert(poi.name, i);
        if (!poi.nameEn.empty()) nameTrie_.insert(poi.nameEn, i);

        ArrayList<std::string> tokens;
        tokenize(poi, &tokens);
        // token 去重 + 入索引
        ArrayList<std::string> unique;
        for (int t = 0; t < tokens.size(); ++t) {
            bool seen = false;
            for (int u = 0; u < unique.size(); ++u) {
                if (unique[u] == tokens[t]) {
                    seen = true;
                    break;
                }
            }
            if (!seen) unique.pushBack(tokens[t]);
        }
        for (int t = 0; t < unique.size(); ++t) {
            inverted_.add(i, unique[t]);
            tagTrie_.insert(unique[t], i);
        }
    }
}

const PoiCandidate* PoiQueryEngine::at(int uid) const {
    const int* slot = uidToIndex_.find(uid);
    if (slot == nullptr) return nullptr;
    return &candidates_[*slot];
}

bool PoiQueryEngine::matchKeywords(const PoiCandidate& poi,
                                   const ArrayList<std::string>& keywords) {
    for (int i = 0; i < keywords.size(); ++i) {
        const std::string& key = keywords[i];
        if (key.empty()) continue;
        if (containsIgnoreCase(poi.name, key)) continue;
        if (containsIgnoreCase(poi.nameEn, key)) continue;
        if (containsIgnoreCase(poi.category, key)) continue;
        if (containsIgnoreCase(poi.region, key)) continue;
        if (containsIgnoreCase(poi.tags, key)) continue;
        return false;
    }
    return true;
}

bool PoiQueryEngine::matchFilter(const PoiCandidate& poi, const QueryFilter& filter) {
    if (!filter.category.empty() && !containsIgnoreCase(poi.category, filter.category)) {
        return false;
    }
    if (!filter.region.empty() && !containsIgnoreCase(poi.region, filter.region)) return false;
    if (!filter.tag.empty() && !containsIgnoreCase(poi.tags, filter.tag)) return false;
    if (filter.minRating > 0.0 && poi.rating + 1e-9 < filter.minRating) return false;
    if (filter.maxTicket >= 0.0) {
        const double ticket = parseTicket(poi.ticket);
        if (ticket >= 0.0 && ticket > filter.maxTicket + 1e-9) return false;
    }
    if (filter.requireHours && poi.hours.empty()) return false;
    return true;
}

ArrayList<const PoiCandidate*> PoiQueryEngine::query(const ArrayList<std::string>& keywords,
                                                     const QueryFilter* filter, int limit,
                                                     QueryMode mode,
                                                     QueryStats* stats) const {
    ArrayList<const PoiCandidate*> result;
    const auto begin = std::chrono::high_resolution_clock::now();
    int scanned = 0;
    int candidateCount = 0;

    ArrayList<int> matchedIndex;  // 升序候选下标
    if (mode == QueryMode::Indexed) {
        ArrayList<std::string> activeKeywords;
        for (int i = 0; i < keywords.size(); ++i) {
            if (!keywords[i].empty()) activeKeywords.pushBack(keywords[i]);
        }
        if (activeKeywords.empty()) {
            // 无关键字时退化为按过滤条件遍历（此处必须扫描，属于全量列举场景）
            for (int i = 0; i < candidates_.size(); ++i) {
                ++scanned;
                if (filter != nullptr && !matchFilter(candidates_[i], *filter)) continue;
                matchedIndex.pushBack(i);
            }
        } else {
            bool first = true;
            for (int k = 0; k < activeKeywords.size(); ++k) {
                // 关键字 -> 1/2-gram 组合，求交得到「包含该关键字」的候选集
                ArrayList<std::string> grams;
                ArrayList<std::string> cps;
                splitCodepoints(activeKeywords[k], &cps);
                if (cps.size() == 1) {
                    grams.pushBack(cps[0]);
                } else {
                    for (int i = 0; i + 1 < cps.size(); ++i) {
                        grams.pushBack(cps[i] + cps[i + 1]);
                    }
                }
                ArrayList<int> postings;
                inverted_.intersect(grams, &postings);

                if (first) {
                    matchedIndex = postings;
                    first = false;
                } else {
                    ArrayList<int> merged;
                    int i = 0;
                    int j = 0;
                    while (i < matchedIndex.size() && j < postings.size()) {
                        if (matchedIndex[i] == postings[j]) {
                            merged.pushBack(matchedIndex[i]);
                            ++i;
                            ++j;
                        } else if (matchedIndex[i] < postings[j]) {
                            ++i;
                        } else {
                            ++j;
                        }
                    }
                    matchedIndex = merged;
                }
                if (matchedIndex.empty()) break;
            }
            candidateCount = matchedIndex.size();
        }
    } else {
        for (int i = 0; i < candidates_.size(); ++i) {
            ++scanned;
            if (!matchKeywords(candidates_[i], keywords)) continue;
            matchedIndex.pushBack(i);
        }
        candidateCount = matchedIndex.size();
    }

    // 二次筛选 + 精确校验（索引是「包含」的超集，需要再验证一次，防止 1/2-gram 误命中）
    ArrayList<PoiCandidate> filtered;
    ArrayList<int> filteredIndex;
    for (int i = 0; i < matchedIndex.size(); ++i) {
        const int index = matchedIndex[i];
        const PoiCandidate& poi = candidates_[index];
        if (mode == QueryMode::Indexed && !matchKeywords(poi, keywords)) continue;
        if (filter != nullptr && !matchFilter(poi, *filter)) continue;
        filtered.pushBack(poi);
        filteredIndex.pushBack(index);
    }

    // 排序：评分降序 -> 热度降序 -> uid 升序（稳定可复现）
    struct Ranked {
        int index = -1;
        double rating = 0.0;
        double heat = 0.0;
        int uid = -1;
    };
    ArrayList<Ranked> ranked;
    ranked.reserve(filtered.size());
    for (int i = 0; i < filtered.size(); ++i) {
        Ranked r;
        r.index = filteredIndex[i];
        r.rating = filtered[i].rating;
        r.heat = filtered[i].heat;
        r.uid = filtered[i].uid;
        ranked.pushBack(r);
    }
    auto better = [](const Ranked& a, const Ranked& b) {
        if (a.rating != b.rating) return a.rating > b.rating;
        if (a.heat != b.heat) return a.heat > b.heat;
        return a.uid < b.uid;
    };
    long long comparisons = 0;
    if (limit > 0 && limit < ranked.size()) {
        ranked = travel::ds::selectTopKList(ranked, limit, better, &comparisons);
    } else {
        travel::ds::quickSortList(ranked, better, &comparisons);
    }

    result.reserve(ranked.size());
    for (int i = 0; i < ranked.size(); ++i) result.pushBack(&candidates_[ranked[i].index]);

    if (stats != nullptr) {
        const auto end = std::chrono::high_resolution_clock::now();
        stats->scanned = scanned;
        stats->candidates = candidateCount;
        stats->returned = result.size();
        stats->comparisons = comparisons;
        stats->micros = std::chrono::duration<double, std::micro>(end - begin).count();
    }
    return result;
}

ArrayList<const PoiCandidate*> PoiQueryEngine::queryWithin(const ArrayList<int>& baseUids,
                                                           const ArrayList<std::string>& keywords,
                                                           const QueryFilter* filter, int limit,
                                                           QueryMode mode,
                                                           QueryStats* stats) const {
    ArrayList<const PoiCandidate*> result;
    const auto begin = std::chrono::high_resolution_clock::now();
    if (baseUids.empty()) {
        if (stats != nullptr) *stats = QueryStats{};
        return result;
    }

    // 把上一轮结果 UID 映射到候选下标集合（去重，O(|baseUids|) 哈希建表）
    travel::ds::HashTable<int, int> allowedIndex;
    ArrayList<int> baseIndices;
    baseIndices.reserve(baseUids.size());
    for (int i = 0; i < baseUids.size(); ++i) {
        const int* slot = uidToIndex_.find(baseUids[i]);
        if (slot == nullptr) continue;
        if (allowedIndex.find(*slot) != nullptr) continue;
        allowedIndex.insertOrAssign(*slot, 1);
        baseIndices.pushBack(*slot);
    }

    int scanned = 0;
    int candidateCount = 0;
    ArrayList<int> matchedIndex;

    if (mode == QueryMode::Indexed) {
        ArrayList<std::string> activeKeywords;
        for (int i = 0; i < keywords.size(); ++i) {
            if (!keywords[i].empty()) activeKeywords.pushBack(keywords[i]);
        }
        if (activeKeywords.empty()) {
            // 无追加关键字时仅在上一轮子集内做过滤
            for (int i = 0; i < baseIndices.size(); ++i) {
                ++scanned;
                const int idx = baseIndices[i];
                if (filter != nullptr && !matchFilter(candidates_[idx], *filter)) continue;
                matchedIndex.pushBack(idx);
            }
            candidateCount = matchedIndex.size();
        } else {
            // 仍走倒排索引求交，再与上一轮子集哈希求交（避免退化为全量 O(N) 扫描）
            QueryStats innerStats;
            const ArrayList<const PoiCandidate*> hits =
                query(activeKeywords, filter, 0, QueryMode::Indexed, &innerStats);
            scanned = innerStats.scanned;
            for (int i = 0; i < hits.size(); ++i) {
                const int* slot = uidToIndex_.find(hits[i]->uid);
                if (slot == nullptr || allowedIndex.find(*slot) == nullptr) continue;
                matchedIndex.pushBack(*slot);
            }
            candidateCount = matchedIndex.size();
        }
    } else {
        for (int i = 0; i < baseIndices.size(); ++i) {
            ++scanned;
            const int idx = baseIndices[i];
            if (!matchKeywords(candidates_[idx], keywords)) continue;
            if (filter != nullptr && !matchFilter(candidates_[idx], *filter)) continue;
            matchedIndex.pushBack(idx);
        }
        candidateCount = matchedIndex.size();
    }

    struct Ranked {
        int index = -1;
        double rating = 0.0;
        double heat = 0.0;
        int uid = -1;
    };
    ArrayList<Ranked> ranked;
    ranked.reserve(matchedIndex.size());
    for (int i = 0; i < matchedIndex.size(); ++i) {
        const int idx = matchedIndex[i];
        const PoiCandidate& poi = candidates_[idx];
        if (mode == QueryMode::Indexed && !matchKeywords(poi, keywords)) continue;
        if (filter != nullptr && !matchFilter(poi, *filter)) continue;
        Ranked r;
        r.index = idx;
        r.rating = poi.rating;
        r.heat = poi.heat;
        r.uid = poi.uid;
        ranked.pushBack(r);
    }

    auto better = [](const Ranked& a, const Ranked& b) {
        if (a.rating != b.rating) return a.rating > b.rating;
        if (a.heat != b.heat) return a.heat > b.heat;
        return a.uid < b.uid;
    };
    long long comparisons = 0;
    if (limit > 0 && limit < ranked.size()) {
        ranked = travel::ds::selectTopKList(ranked, limit, better, &comparisons);
    } else {
        travel::ds::quickSortList(ranked, better, &comparisons);
    }

    result.reserve(ranked.size());
    for (int i = 0; i < ranked.size(); ++i) result.pushBack(&candidates_[ranked[i].index]);

    if (stats != nullptr) {
        const auto end = std::chrono::high_resolution_clock::now();
        stats->scanned = scanned;
        stats->candidates = candidateCount;
        stats->returned = result.size();
        stats->comparisons = comparisons;
        stats->micros = std::chrono::duration<double, std::micro>(end - begin).count();
    }
    return result;
}

ArrayList<const PoiCandidate*> PoiQueryEngine::autoComplete(const std::string& prefix,
                                                            int limit) const {
    ArrayList<const PoiCandidate*> result;
    if (prefix.empty()) return result;
    ArrayList<std::string> keys;
    ArrayList<int> values;
    const int taken = nameTrie_.collectPrefix(prefix, &keys, &values, limit);
    result.reserve(taken);
    for (int i = 0; i < values.size(); ++i) {
        const int index = values[i];
        if (index >= 0 && index < candidates_.size()) result.pushBack(&candidates_[index]);
    }
    return result;
}

ArrayList<std::pair<std::string, int>> PoiQueryEngine::categoryTopK(int k) const {
    ArrayList<std::pair<std::string, int>> result;
    if (k <= 0) return result;

    travel::ds::HashTable<std::string, int> counter;
    for (int i = 0; i < candidates_.size(); ++i) {
        const std::string& category = candidates_[i].category;
        if (category.empty()) continue;
        int* slot = counter.find(category);
        if (slot == nullptr) {
            counter.insertOrAssign(category, 1);
        } else {
            *slot += 1;
        }
    }

    struct Counted {
        std::string name;
        int count = 0;
    };
    ArrayList<Counted> all;
    counter.forEach([&](const std::string& key, const int& value) {
        Counted c;
        c.name = key;
        c.count = value;
        all.pushBack(c);
    });
    auto better = [](const Counted& a, const Counted& b) {
        if (a.count != b.count) return a.count > b.count;
        return a.name < b.name;
    };
    const ArrayList<Counted> top = travel::ds::selectTopKList(all, k, better, nullptr);
    result.reserve(top.size());
    for (int i = 0; i < top.size(); ++i) {
        result.pushBack(std::make_pair(top[i].name, top[i].count));
    }
    return result;
}

}  // namespace ts
