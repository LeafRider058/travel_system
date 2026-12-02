// src/services/nearby_service.cpp
// 成员 B：周边场所查询（真实路网距离，禁止直线距离排序）
#include "services/nearby_service.h"

#include <chrono>
#include <cmath>

#include "core/shortest_path.h"
#include "ds/hash_table.h"
#include "ds/topk.h"

namespace ts {
namespace {

bool categoryMatches(const std::string& poiCategory, const std::string& wanted) {
    if (wanted.empty()) return true;
    if (poiCategory == wanted) return true;
    // 前缀匹配：用户输入「洗手」也能命中「洗手间」
    if (poiCategory.size() >= wanted.size()) {
        return poiCategory.compare(0, wanted.size(), wanted) == 0;
    }
    return false;
}

// 结果排序：真实路网距离升序 -> 评分降序 -> 名称升序（稳定可复现）
bool closerFirst(const NearbyItem& a, const NearbyItem& b) {
    if (a.roadDistance != b.roadDistance) return a.roadDistance < b.roadDistance;
    if (a.rating != b.rating) return a.rating > b.rating;
    return a.name < b.name;
}

}  // namespace

ArrayList<NearbyItem> NearbyService::query(const DirectedGraph& graph,
                                           const ArrayList<PoiInfo>& pois,
                                           const NearbyQuery& q,
                                           const TransportProfile& profile,
                                           NearbyStats* stats) const {
    ArrayList<NearbyItem> result;
    if (q.radiusMeters <= 0.0 || q.source < 0 || q.source >= graph.nodeCount()) {
        if (stats != nullptr) *stats = NearbyStats{};
        return result;
    }

    const auto begin = std::chrono::high_resolution_clock::now();

    ShortestPathSolver solver(&graph);
    solver.setProfile(profile);

    ArrayList<NodeId> nodes;
    ArrayList<double> dists;
    const int reached = solver.dijkstraRadius(q.source, q.radiusMeters, q.modeMask,
                                             q.clockSeconds, &nodes, &dists);

    // 节点 -> 路网距离的哈希表，后续按 POI 命中 O(1) 取距离
    travel::ds::HashTable<NodeId, double> nodeDistance;
    for (int i = 0; i < nodes.size(); ++i) nodeDistance.insertOrAssign(nodes[i], dists[i]);

    // 一次 Dijkstra 拿到半径内所有节点距离后，只为「属于本图且被访问到」的 POI 生成结果
    ArrayList<NearbyItem> all;
    const int poiCount = pois.size();
    int matched = 0;
    for (int i = 0; i < poiCount; ++i) {
        const PoiInfo& poi = pois[i];
        if (poi.nodeId < 0 || poi.nodeId >= graph.nodeCount()) continue;
        const double* dist = nodeDistance.find(poi.nodeId);
        if (dist == nullptr) continue;
        if (!categoryMatches(poi.category, q.category)) continue;
        ++matched;

        NearbyItem item;
        item.uid = i;
        item.nodeId = poi.nodeId;
        item.name = poi.name;
        item.category = poi.category;
        item.roadDistance = *dist;
        // 直线距离仅作为展示参考，绝不参与排序
        item.straightDistance = graph.euclidean(q.source, poi.nodeId);
        item.rating = poi.rating;
        all.pushBack(item);
    }

    if (q.limit > 0 && all.size() > q.limit) {
        all = travel::ds::selectTopKList(all, q.limit, closerFirst, nullptr);
    } else {
        auto better = closerFirst;
        travel::ds::quickSortList(all, better, nullptr);
    }

    result.reserve(all.size());
    for (int i = 0; i < all.size(); ++i) {
        NearbyItem item = all[i];
        item.rank = i + 1;
        result.pushBack(item);
    }

    if (stats != nullptr) {
        const auto end = std::chrono::high_resolution_clock::now();
        stats->considered = reached;
        stats->matched = matched;
        stats->settled = reached;
        stats->micros = std::chrono::duration<double, std::micro>(end - begin).count();
    }
    return result;
}

ArrayList<NearbyItem> NearbyService::queryNaive(const DirectedGraph& graph,
                                                const ArrayList<PoiInfo>& pois,
                                                const NearbyQuery& q,
                                                const TransportProfile& profile,
                                                NearbyStats* stats) const {
    ArrayList<NearbyItem> result;
    if (q.radiusMeters <= 0.0 || q.source < 0 || q.source >= graph.nodeCount()) {
        if (stats != nullptr) *stats = NearbyStats{};
        return result;
    }

    const auto begin = std::chrono::high_resolution_clock::now();
    ShortestPathSolver solver(&graph);
    solver.setProfile(profile);

    // 对照组：每个 POI 各跑一次单源最短路，得到它到起点的距离
    ArrayList<NearbyItem> all;
    int settled = 0;
    int matched = 0;
    for (int i = 0; i < pois.size(); ++i) {
        const PoiInfo& poi = pois[i];
        if (poi.nodeId < 0 || poi.nodeId >= graph.nodeCount()) continue;
        if (!categoryMatches(poi.category, q.category)) continue;
        ++matched;

        const RouteResult route =
            solver.dijkstra(q.source, poi.nodeId, Metric::Distance, q.modeMask, q.clockSeconds);
        settled += route.settled;
        if (!route.found || route.distance > q.radiusMeters) continue;

        NearbyItem item;
        item.uid = i;
        item.nodeId = poi.nodeId;
        item.name = poi.name;
        item.category = poi.category;
        item.roadDistance = route.distance;
        item.straightDistance = graph.euclidean(q.source, poi.nodeId);
        item.rating = poi.rating;
        all.pushBack(item);
    }

    if (q.limit > 0 && all.size() > q.limit) {
        all = travel::ds::selectTopKList(all, q.limit, closerFirst, nullptr);
    } else {
        auto better = closerFirst;
        travel::ds::quickSortList(all, better, nullptr);
    }

    result.reserve(all.size());
    for (int i = 0; i < all.size(); ++i) {
        NearbyItem item = all[i];
        item.rank = i + 1;
        result.pushBack(item);
    }

    if (stats != nullptr) {
        const auto end = std::chrono::high_resolution_clock::now();
        stats->considered = pois.size();
        stats->matched = matched;
        stats->settled = settled;
        stats->micros = std::chrono::duration<double, std::micro>(end - begin).count();
    }
    return result;
}

int NearbyService::verifyConsistency(const DirectedGraph& graph, const ArrayList<PoiInfo>& pois,
                                     const NearbyQuery& q,
                                     const TransportProfile& profile) const {
    NearbyStats s1;
    NearbyStats s2;
    const ArrayList<NearbyItem> fast = query(graph, pois, q, profile, &s1);
    const ArrayList<NearbyItem> slow = queryNaive(graph, pois, q, profile, &s2);
    if (fast.size() != slow.size()) {
        return fast.size() < slow.size() ? fast.size() : slow.size();
    }
    for (int i = 0; i < fast.size(); ++i) {
        if (fast[i].nodeId != slow[i].nodeId) return i;
        if (std::fabs(fast[i].roadDistance - slow[i].roadDistance) > 1e-6) return i;
    }
    return -1;
}

}  // namespace ts
