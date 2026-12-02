// include/core/recommend.h
// 成员 B：Top-K 动态推荐引擎
//
// 课程要求「旅游推荐：无需完全排序，只需推荐前 K 个；推荐结果能随数据变化动态变化」。
// 本模块把「打分」与「取 Top-K」拆开，提供三条可对比的实现路径：
//
//   MinHeapTopK   —— 大小为 K 的最小堆局部排序，O(N log K)，比较次数最少（默认）
//   QuickSortAll  —— 三数取中快排完全排序后截断，O(N log N)
//   MergeSortAll  —— 归并排序完全排序后截断，O(N log N) 且稳定
//
// 动态性由 IndexedTopK（自研索引堆 + 自研哈希表）承担：
// 用户浏览/评分/兴趣变化时只做一次 O(log N) 的 upsert，不需要重排全表。
//
// 打分模型（可解释、权重显式可见）：
//   base    = w_rating * rating/5 + w_heat * log1p(heat)/log1p(heatMax)
//   interest= 命中用户兴趣标签的比例（0~1）
//   score   = base + w_interest * interest
//   权重和恒为 1，便于在报告中说明与调参。
//
// 复杂度：见各函数注释。空间 O(N)。
// 边界条件：空候选集返回空；k <= 0 返回空；k > N 收敛为 N；
//           heatMax 为 0 时热度项按 0 处理；兴趣为空时兴趣项为 0；权重自动归一化。
#pragma once

#include <string>

#include "common/poi_types.h"
#include "ds/array_list.h"
#include "ds/topk.h"

namespace ts {

enum class RecommendAlgo {
    MinHeapTopK = 0,  // 自研最小堆局部排序（默认）
    QuickSortAll = 1, // 自研快排完全排序
    MergeSortAll = 2, // 自研归并排序完全排序
};

inline const char* recommendAlgoName(RecommendAlgo a) {
    switch (a) {
        case RecommendAlgo::MinHeapTopK: return "最小堆局部排序 Top-K";
        case RecommendAlgo::QuickSortAll: return "快速排序全排序";
        case RecommendAlgo::MergeSortAll: return "归并排序全排序";
    }
    return "?";
}

// 推荐权重：三项和不必为 1，内部会归一化
struct RecommendWeights {
    double rating = 0.40;    // 评分权重
    double heat = 0.40;      // 热度权重
    double interest = 0.20;  // 用户兴趣匹配权重
};

// 用户兴趣画像：由 UserService 提供，推荐引擎只读
struct UserInterest {
    ArrayList<std::string> tags;  // 兴趣标签，如「山」「博物馆」「亲子」
};

class RecommendEngine {
public:
    RecommendEngine() = default;

    // 载入候选集（会重建热度归一化基准）
    void setCandidates(const ArrayList<PoiCandidate>& candidates);
    void clear();

    int candidateCount() const { return candidates_.size(); }
    const ArrayList<PoiCandidate>& candidates() const { return candidates_; }

    void setWeights(const RecommendWeights& w) { weights_ = w; }
    const RecommendWeights& weights() const { return weights_; }

    // 单个候选的打分（供 UI 展示「为什么推荐它」）
    double scoreOf(const PoiCandidate& poi, const UserInterest& interest) const;

    // Top-K 推荐（三条实现路径，结果必须一致，仅性能与实现方式不同）
    ArrayList<RecommendItem> recommend(int k, const UserInterest& interest,
                                       RecommendAlgo algo = RecommendAlgo::MinHeapTopK,
                                       AlgoStats* stats = nullptr) const;

    // 两种实现的一致性校验（供单元测试与报告使用），返回不一致条数
    int crossCheckTopK(int k, const UserInterest& interest) const;

    // 动态更新：把某候选的评分/热度改动反映到索引堆里。
    // 定位 O(1)（uid 哈希表）+ 堆内上浮/下沉 O(log N)；不重排全表。
    // 返回 false 表示 uid 不存在
    bool applyDynamicUpdate(int uid, double newRating, double newHeat);

    // 动态更新：只改热度（点赞、浏览量 +1 等高频场景）
    bool bumpHeat(int uid, double delta);

    // 动态场景下的 Top-K：从索引堆直接取，不再重扫候选集，O(k log N)
    ArrayList<RecommendItem> recommendFromIndex(int k) const;

    // 重置动态索引堆为当前候选集与权重下的打分
    void rebuildIndex(const UserInterest& interest);

    int indexSize() const { return index_.size(); }

    // 静态热度归一化基准（取候选集最大热度）
    double heatMax() const { return heatMax_; }

private:
    RecommendItem makeItem(const PoiCandidate& poi, double score, int rank) const;

    ArrayList<PoiCandidate> candidates_;
    travel::ds::HashTable<int, int> uidToIndex_;          // uid -> candidate 下标，O(1) 定位
    travel::ds::HashTable<int, double> candidateScore_;  // 最近一次打分的缓存
    travel::ds::IndexedTopK index_;
    RecommendWeights weights_;
    UserInterest lastInterest_;  // 最近一次 rebuildIndex 使用的画像（动态更新时复用）
    double heatMax_ = 1.0;
};

}  // namespace ts
