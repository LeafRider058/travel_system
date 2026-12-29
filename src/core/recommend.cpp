// src/core/recommend.cpp
// 成员 B：Top-K 动态推荐引擎实现
#include "core/recommend.h"

#include <chrono>
#include <cmath>

namespace ts {
namespace {

double clamp01(double v) {
    if (v < 0.0) return 0.0;
    if (v > 1.0) return 1.0;
    return v;
}

// 打分用的「候选 + 分数」中间体，便于三种排序算法共用同一个比较器
struct ScoredPoi {
    int index = -1;
    double score = 0.0;
};

bool betterScored(const ScoredPoi& a, const ScoredPoi& b) {
    if (a.score != b.score) return a.score > b.score;
    // 同分按候选下标升序，保证三种算法结果完全一致、可复现
    return a.index < b.index;
}

void normalizeWeights(const RecommendWeights& in, double* wr, double* wh, double* wi) {
    const double r = in.rating > 0.0 ? in.rating : 0.0;
    const double h = in.heat > 0.0 ? in.heat : 0.0;
    const double i = in.interest > 0.0 ? in.interest : 0.0;
    const double sum = r + h + i;
    if (sum <= 0.0) {
        *wr = 0.4;
        *wh = 0.4;
        *wi = 0.2;
        return;
    }
    *wr = r / sum;
    *wh = h / sum;
    *wi = i / sum;
}

// 手写字节子串匹配（核心层禁止依赖 std::string::find）
bool containsBytes(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return true;
    if (needle.size() > haystack.size()) return false;
    const std::size_t limit = haystack.size() - needle.size();
    for (std::size_t i = 0; i <= limit; ++i) {
        std::size_t j = 0;
        while (j < needle.size() && haystack[i + j] == needle[j]) ++j;
        if (j == needle.size()) return true;
    }
    return false;
}

// 标签串 / 类别是否与用户兴趣有交集，返回命中比例
double interestHitRatio(const std::string& tags, const std::string& category,
                        const UserInterest& interest) {
    if (interest.tags.empty()) return 0.0;
    if (tags.empty() && category.empty()) return 0.0;
    int hit = 0;
    for (int i = 0; i < interest.tags.size(); ++i) {
        const std::string& t = interest.tags[i];
        if (t.empty()) continue;
        if (!category.empty() && containsBytes(category, t)) {
            ++hit;
            continue;
        }
        if (containsBytes(tags, t)) ++hit;
    }
    return static_cast<double>(hit) / static_cast<double>(interest.tags.size());
}

}  // namespace

void RecommendEngine::setCandidates(const ArrayList<PoiCandidate>& candidates) {
    candidates_ = candidates;
    heatMax_ = 1.0;
    uidToIndex_.clear();
    for (int i = 0; i < candidates_.size(); ++i) {
        if (candidates_[i].heat > heatMax_) heatMax_ = candidates_[i].heat;
        if (candidates_[i].uid >= 0) uidToIndex_.insertOrAssign(candidates_[i].uid, i);
    }
    candidateScore_.clear();
    index_.clear();
}

void RecommendEngine::clear() {
    candidates_.clear();
    uidToIndex_.clear();
    candidateScore_.clear();
    index_.clear();
    lastInterest_.tags.clear();
    heatMax_ = 1.0;
}

double RecommendEngine::scoreOf(const PoiCandidate& poi, const UserInterest& interest) const {
    double wr = 0.0;
    double wh = 0.0;
    double wi = 0.0;
    normalizeWeights(weights_, &wr, &wh, &wi);

    const double ratingPart = clamp01(poi.rating / 5.0);
    const double heatPart =
        heatMax_ > 0.0 ? clamp01(std::log1p(poi.heat) / std::log1p(heatMax_)) : 0.0;
    const double interestPart = clamp01(interestHitRatio(poi.tags, poi.category, interest));

    return wr * ratingPart + wh * heatPart + wi * interestPart;
}

RecommendItem RecommendEngine::makeItem(const PoiCandidate& poi, double score, int rank) const {
    RecommendItem item;
    item.uid = poi.uid;
    item.nodeId = poi.nodeId;
    item.name = poi.name;
    item.category = poi.category;
    item.region = poi.region;
    item.score = score;
    item.rating = poi.rating;
    item.heat = poi.heat;
    item.rank = rank;
    return item;
}

ArrayList<RecommendItem> RecommendEngine::recommend(int k, const UserInterest& interest,
                                                    RecommendAlgo algo, AlgoStats* stats) const {
    ArrayList<RecommendItem> result;
    if (k <= 0 || candidates_.empty()) {
        if (stats != nullptr) *stats = AlgoStats{};
        return result;
    }

    const auto begin = std::chrono::high_resolution_clock::now();

    ArrayList<ScoredPoi> scored;
    scored.reserve(candidates_.size());
    for (int i = 0; i < candidates_.size(); ++i) {
        ScoredPoi sp;
        sp.index = i;
        sp.score = scoreOf(candidates_[i], interest);
        scored.pushBack(sp);
    }

    long long comparisons = 0;
    ArrayList<ScoredPoi> ranked;
    switch (algo) {
        case RecommendAlgo::MinHeapTopK:
            ranked = travel::ds::selectTopKList(scored, k, betterScored, &comparisons);
            break;
        case RecommendAlgo::QuickSortAll: {
            ranked = scored;
            auto cmp = betterScored;
            travel::ds::quickSortList(ranked, cmp, &comparisons);
            if (ranked.size() > k) ranked.resize(k);
            break;
        }
        case RecommendAlgo::MergeSortAll: {
            ranked = scored;
            auto cmp = betterScored;
            travel::ds::mergeSortList(ranked, cmp, &comparisons);
            if (ranked.size() > k) ranked.resize(k);
            break;
        }
    }

    result.reserve(ranked.size());
    for (int i = 0; i < ranked.size(); ++i) {
        result.pushBack(makeItem(candidates_[ranked[i].index], ranked[i].score, i + 1));
    }

    if (stats != nullptr) {
        const auto end = std::chrono::high_resolution_clock::now();
        stats->candidates = candidates_.size();
        stats->compared = static_cast<int>(comparisons);
        stats->settled = ranked.size();
        stats->micros = std::chrono::duration<double, std::micro>(end - begin).count();
    }
    return result;
}

int RecommendEngine::crossCheckTopK(int k, const UserInterest& interest) const {
    const ArrayList<RecommendItem> a = recommend(k, interest, RecommendAlgo::MinHeapTopK, nullptr);
    const ArrayList<RecommendItem> b = recommend(k, interest, RecommendAlgo::QuickSortAll, nullptr);
    const ArrayList<RecommendItem> c = recommend(k, interest, RecommendAlgo::MergeSortAll, nullptr);
    int diff = 0;
    const int n = a.size();
    for (int i = 0; i < n; ++i) {
        if (i >= b.size() || a[i].uid != b[i].uid) ++diff;
        if (i >= c.size() || a[i].uid != c[i].uid) ++diff;
    }
    if (b.size() != n) ++diff;
    if (c.size() != n) ++diff;
    return diff;
}

bool RecommendEngine::applyDynamicUpdate(int uid, double newRating, double newHeat) {
    const int* slot = uidToIndex_.find(uid);
    if (slot == nullptr) return false;
    const int index = *slot;
    if (index < 0 || index >= candidates_.size()) return false;

    candidates_[index].rating = newRating;
    candidates_[index].heat = newHeat;
    // 注意：heatMax_ 是归一化基准，动态更新时**不**把它抬高，
    // 否则其余候选的历史分数会因基准变化而失真，只能全表重算。

    // 只重算这一个候选的分数，再在索引堆里 O(log N) 调整；
    // 其余候选的相对次序不受影响，无需重排全表。
    const double score = scoreOf(candidates_[index], lastInterest_);
    candidateScore_.insertOrAssign(uid, score);
    index_.upsert(uid, score);
    return true;
}

bool RecommendEngine::bumpHeat(int uid, double delta) {
    const int* slot = uidToIndex_.find(uid);
    if (slot == nullptr) return false;
    const int index = *slot;
    if (index < 0 || index >= candidates_.size()) return false;
    const double heat = candidates_[index].heat + delta;
    return applyDynamicUpdate(uid, candidates_[index].rating, heat < 0.0 ? 0.0 : heat);
}

ArrayList<RecommendItem> RecommendEngine::recommendFromIndex(int k) const {
    ArrayList<RecommendItem> result;
    if (k <= 0) return result;
    const ArrayList<travel::ds::IndexedTopK::Entry> entries = index_.topK(k);
    result.reserve(entries.size());
    for (int i = 0; i < entries.size(); ++i) {
        const int* slot = uidToIndex_.find(entries[i].id);
        if (slot == nullptr) continue;
        result.pushBack(makeItem(candidates_[*slot], entries[i].score, result.size() + 1));
    }
    return result;
}

void RecommendEngine::rebuildIndex(const UserInterest& interest) {
    lastInterest_ = interest;
    index_.clear();
    index_.reserve(candidates_.size());
    candidateScore_.clear();
    for (int i = 0; i < candidates_.size(); ++i) {
        const double score = scoreOf(candidates_[i], interest);
        index_.upsert(candidates_[i].uid, score);
        candidateScore_.insertOrAssign(candidates_[i].uid, score);
    }
}

}  // namespace ts
