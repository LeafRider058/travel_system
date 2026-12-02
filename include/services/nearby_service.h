// include/services/nearby_service.h
// 成员 B：周边场所查询（严禁直线距离排序）
//
// 课程要求：「查询场所……按距离排序，必须是真实路网距离，禁止用直线距离」。
// 本模块复用成员 A 的 ShortestPathSolver::dijkstraRadius（带半径剪枝的 Early-Exit Dijkstra），
// 一次单源最短路即可得到半径内所有可达 POI 的真实路网距离，复杂度 O((V+E)logV)，
// 与「对每个设施各跑一次 Dijkstra」的 O(n·(V+E)logV) 相比，查询次数从 n 次降为 1 次。
//
// 直线距离只作为**展示字段**（直行距离参考）与剪枝下界出现，从不参与排序。
//
// 排序：真实路网代价升序，同代价按评分降序、再按名称字典序，保证结果稳定。
// 取前 K：候选集可能远大于 K，用自研最小堆局部排序 O(N log K)（见 ds/topk.h）。
//
// 边界条件：半径 <= 0 返回空；起点非法返回空；不连通的 POI 天然被 Dijkstra 排除；
//          起终点相同（POI 就在起点）距离为 0 且排在最前；类别过滤在剪枝之后做，不影响距离计算。
#pragma once

#include <cstdint>
#include <string>

#include "common/poi_types.h"
#include "common/types.h"
#include "ds/array_list.h"
#include "ds/directed_graph.h"
#include "storage/dataset.h"

namespace ts {

// 周边查询的类别/半径条件
struct NearbyQuery {
    NodeId source = kInvalidNode;
    double radiusMeters = 800.0;
    std::string category;      // 空表示不限；否则要求类别完全相等或前缀匹配
    uint8_t modeMask = kModeWalk;
    double clockSeconds = 9.0 * 3600.0;
    int limit = 10;            // 返回前 K 个，<=0 表示不限制
};

// 单次周边查询的统计
struct NearbyStats {
    int considered = 0;    // 半径内可达节点数
    int matched = 0;       // 通过类别过滤的数量
    int settled = 0;       // Dijkstra 出堆次数
    double micros = 0.0;
};

class NearbyService {
public:
    NearbyService() = default;

    // 查询：基于 graph + pois（PoiInfo 由 Dataset::buildSite 产出）
    ArrayList<NearbyItem> query(const DirectedGraph& graph,
                                const ArrayList<PoiInfo>& pois,
                                const NearbyQuery& q,
                                const TransportProfile& profile,
                                NearbyStats* stats = nullptr) const;

    // 对照实现：对每个 POI 各跑一次单源 Dijkstra（复杂度 O(n·(V+E)logV)），
    // 仅用于报告中「一次多源 vs 逐点查询」的实测对比，不参与线上查询。
    ArrayList<NearbyItem> queryNaive(const DirectedGraph& graph,
                                     const ArrayList<PoiInfo>& pois,
                                     const NearbyQuery& q,
                                     const TransportProfile& profile,
                                     NearbyStats* stats = nullptr) const;

    // 两种实现的排序一致性校验（返回首个不一致的位置，-1 表示一致）
    int verifyConsistency(const DirectedGraph& graph,
                          const ArrayList<PoiInfo>& pois,
                          const NearbyQuery& q,
                          const TransportProfile& profile) const;
};

}  // namespace ts
