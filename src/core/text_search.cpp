#include "core/text_search.h"

#include <cctype>
#include <queue>

namespace travel::core {

namespace {

std::vector<size_t> buildKmpLps(const std::string& pattern) {
    size_t m = pattern.size();
    std::vector<size_t> lps(m, 0);
    size_t len = 0;
    for (size_t i = 1; i < m;) {
        if (pattern[i] == pattern[len]) {
            lps[i++] = ++len;
        } else if (len != 0) {
            len = lps[len - 1];
        } else {
            lps[i++] = 0;
        }
    }
    return lps;
}

std::string toLowerAscii(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (static_cast<unsigned char>(c) < 128) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    return out;
}

// 解码一个 UTF-8 字符的字节长度
size_t utf8CharLen(unsigned char lead) {
    if ((lead & 0x80) == 0x00) return 1;
    if ((lead & 0xE0) == 0xC0) return 2;
    if ((lead & 0xF0) == 0xE0) return 3;
    if ((lead & 0xF8) == 0xF0) return 4;
    return 1;
}

void appendUniqueSorted(std::vector<int>& vec, int val) {
    // 保持有序去重插入
    size_t lo = 0;
    size_t hi = vec.size();
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (vec[mid] < val) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo < vec.size() && vec[lo] == val) {
        return;
    }
    vec.insert(vec.begin() + static_cast<std::ptrdiff_t>(lo), val);
}

void removeFromSorted(std::vector<int>& vec, int val) {
    size_t lo = 0;
    size_t hi = vec.size();
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (vec[mid] < val) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo < vec.size() && vec[lo] == val) {
        vec.erase(vec.begin() + static_cast<std::ptrdiff_t>(lo));
    }
}

std::vector<int> intersectSorted(const std::vector<int>& a, const std::vector<int>& b) {
    std::vector<int> res;
    size_t i = 0;
    size_t j = 0;
    while (i < a.size() && j < b.size()) {
        if (a[i] == b[j]) {
            res.push_back(a[i]);
            ++i;
            ++j;
        } else if (a[i] < b[j]) {
            ++i;
        } else {
            ++j;
        }
    }
    return res;
}

}  // namespace

std::vector<size_t> kmpSearch(const std::string& text, const std::string& pattern) {
    std::vector<size_t> matches;
    if (pattern.empty() || text.size() < pattern.size()) {
        return matches;
    }
    std::vector<size_t> lps = buildKmpLps(pattern);
    size_t i = 0;
    size_t j = 0;
    while (i < text.size()) {
        if (text[i] == pattern[j]) {
            ++i;
            ++j;
            if (j == pattern.size()) {
                matches.push_back(i - j);
                j = lps[j - 1];
            }
        } else if (j != 0) {
            j = lps[j - 1];
        } else {
            ++i;
        }
    }
    return matches;
}

bool kmpContains(const std::string& text, const std::string& pattern) {
    if (pattern.empty()) return true;
    if (text.size() < pattern.size()) return false;
    std::vector<size_t> lps = buildKmpLps(pattern);
    size_t i = 0;
    size_t j = 0;
    while (i < text.size()) {
        if (text[i] == pattern[j]) {
            ++i;
            ++j;
            if (j == pattern.size()) {
                return true;
            }
        } else if (j != 0) {
            j = lps[j - 1];
        } else {
            ++i;
        }
    }
    return false;
}

std::vector<size_t> boyerMooreSearch(const std::string& text, const std::string& pattern) {
    std::vector<size_t> matches;
    size_t n = text.size();
    size_t m = pattern.size();
    if (m == 0 || n < m) {
        return matches;
    }

    size_t shift[256];
    for (size_t i = 0; i < 256; ++i) {
        shift[i] = m;
    }
    for (size_t i = 0; i + 1 < m; ++i) {
        shift[static_cast<unsigned char>(pattern[i])] = m - 1 - i;
    }

    size_t pos = 0;
    while (pos <= n - m) {
        size_t j = m - 1;
        while (text[pos + j] == pattern[j]) {
            if (j == 0) {
                matches.push_back(pos);
                break;
            }
            --j;
        }
        pos += shift[static_cast<unsigned char>(text[pos + m - 1])];
    }
    return matches;
}

bool boyerMooreContains(const std::string& text, const std::string& pattern) {
    size_t n = text.size();
    size_t m = pattern.size();
    if (m == 0) return true;
    if (n < m) return false;

    size_t shift[256];
    for (size_t i = 0; i < 256; ++i) {
        shift[i] = m;
    }
    for (size_t i = 0; i + 1 < m; ++i) {
        shift[static_cast<unsigned char>(pattern[i])] = m - 1 - i;
    }

    size_t pos = 0;
    while (pos <= n - m) {
        size_t j = m - 1;
        while (text[pos + j] == pattern[j]) {
            if (j == 0) {
                return true;
            }
            --j;
        }
        pos += shift[static_cast<unsigned char>(text[pos + m - 1])];
    }
    return false;
}

AhoCorasick::AhoCorasick() {
    trie_.emplace_back();
}

void AhoCorasick::addPattern(const std::string& pattern) {
    if (pattern.empty()) {
        return;
    }
    int curr = 0;
    for (unsigned char c : pattern) {
        if (trie_[curr].next[c] == -1) {
            trie_[curr].next[c] = static_cast<int>(trie_.size());
            trie_.emplace_back();
        }
        curr = trie_[curr].next[c];
    }
    trie_[curr].outputs.push_back(static_cast<int>(patternCount_));
    ++patternCount_;
    built_ = false;
}

void AhoCorasick::build() {
    std::queue<int> q;
    for (int c = 0; c < 256; ++c) {
        int nxt = trie_[0].next[c];
        if (nxt != -1) {
            trie_[nxt].fail = 0;
            q.push(nxt);
        } else {
            trie_[0].next[c] = 0;
        }
    }

    while (!q.empty()) {
        int u = q.front();
        q.pop();
        for (int c = 0; c < 256; ++c) {
            int v = trie_[u].next[c];
            if (v != -1) {
                int f = trie_[u].fail;
                trie_[v].fail = trie_[f].next[c];
                const auto& failOut = trie_[trie_[v].fail].outputs;
                trie_[v].outputs.insert(trie_[v].outputs.end(), failOut.begin(), failOut.end());
                q.push(v);
            } else {
                trie_[u].next[c] = trie_[trie_[u].fail].next[c];
            }
        }
    }
    built_ = true;
}

std::vector<int> AhoCorasick::searchMatchedPatternIds(const std::string& text) const {
    std::vector<int> matched;
    if (!built_ || patternCount_ == 0) {
        return matched;
    }
    std::vector<uint8_t> seen(patternCount_, 0);
    int curr = 0;
    for (unsigned char c : text) {
        curr = trie_[curr].next[c];
        for (int pid : trie_[curr].outputs) {
            if (!seen[static_cast<size_t>(pid)]) {
                seen[static_cast<size_t>(pid)] = 1;
                matched.push_back(pid);
            }
        }
    }
    return matched;
}

bool AhoCorasick::matchesAll(const std::string& text) const {
    if (patternCount_ == 0) return true;
    return searchMatchedPatternIds(text).size() == patternCount_;
}

bool AhoCorasick::matchesAny(const std::string& text) const {
    if (patternCount_ == 0) return true;
    return !searchMatchedPatternIds(text).empty();
}

std::vector<std::string> tokenizeUtf8(const std::string& text) {
    std::string lower = toLowerAscii(text);
    std::vector<std::string> tokens;
    ds::HashTable<std::string, uint8_t> dedup(64);

    auto addToken = [&](const std::string& tok) {
        if (!tok.empty() && !dedup.contains(tok)) {
            dedup.insertOrAssign(tok, 1);
            tokens.push_back(tok);
        }
    };

    std::vector<std::string> multiByteRun;
    std::string asciiWord;

    auto flushMultiByte = [&]() {
        if (multiByteRun.empty()) return;
        for (const auto& ch : multiByteRun) {
            addToken(ch);
        }
        for (size_t i = 0; i + 1 < multiByteRun.size(); ++i) {
            addToken(multiByteRun[i] + multiByteRun[i + 1]);
        }
        multiByteRun.clear();
    };

    auto flushAscii = [&]() {
        if (!asciiWord.empty()) {
            addToken(asciiWord);
            asciiWord.clear();
        }
    };

    size_t i = 0;
    while (i < lower.size()) {
        unsigned char lead = static_cast<unsigned char>(lower[i]);
        size_t len = utf8CharLen(lead);
        if (i + len > lower.size()) {
            len = 1;
        }
        if (len == 1) {
            flushMultiByte();
            if (std::isalnum(lead)) {
                asciiWord.push_back(static_cast<char>(lead));
            } else {
                flushAscii();
            }
        } else {
            flushAscii();
            // 过滤常见中文标点（U+3000~U+303F, U+FF00~U+FFEF 等粗略跳过空白）
            std::string ch = lower.substr(i, len);
            if (ch != "，" && ch != "。" && ch != "、" && ch != "！" && ch != "？" &&
                ch != "：" && ch != "；" && ch != "（" && ch != "）" && ch != "“" && ch != "”") {
                multiByteRun.push_back(std::move(ch));
            } else {
                flushMultiByte();
            }
        }
        i += len;
    }
    flushMultiByte();
    flushAscii();
    return tokens;
}

void InvertedIndex::addDocument(int docId, const std::string& text) {
    removeDocument(docId);
    std::vector<std::string> terms = tokenizeUtf8(text);
    for (const auto& term : terms) {
        auto& list = postings_.getOrCreate(term);
        appendUniqueSorted(list, docId);
    }
    docTerms_.insertOrAssign(docId, std::move(terms));
}

void InvertedIndex::removeDocument(int docId) {
    auto* existing = docTerms_.find(docId);
    if (existing == nullptr) {
        return;
    }
    for (const auto& term : *existing) {
        if (auto* list = postings_.find(term)) {
            removeFromSorted(*list, docId);
            if (list->empty()) {
                postings_.erase(term);
            }
        }
    }
    docTerms_.erase(docId);
}

void InvertedIndex::clear() {
    postings_.clear();
    docTerms_.clear();
}

std::vector<int> InvertedIndex::searchCandidates(const std::string& query) const {
    std::vector<std::string> terms = tokenizeUtf8(query);
    if (terms.empty()) {
        return {};
    }

    // 优先用多字节 bi-gram 或英文词做交集过滤（更具区分度）
    std::vector<const std::vector<int>*> lists;
    lists.reserve(terms.size());
    for (const auto& term : terms) {
        const auto* posting = postings_.find(term);
        if (posting == nullptr || posting->empty()) {
            return {};
        }
        lists.push_back(posting);
    }

    // 从最短倒排链开始求交集，最小化比较次数
    size_t minIdx = 0;
    for (size_t i = 1; i < lists.size(); ++i) {
        if (lists[i]->size() < lists[minIdx]->size()) {
            minIdx = i;
        }
    }

    std::vector<int> result = *lists[minIdx];
    for (size_t i = 0; i < lists.size(); ++i) {
        if (i == minIdx) continue;
        result = intersectSorted(result, *lists[i]);
        if (result.empty()) {
            break;
        }
    }
    return result;
}

}  // namespace travel::core
