// include/services/route_service.h
// 业务服务层：串起「站点数据 + 图 + 算法」，向 UI 暴露稳定接口
#pragma once

#include "common/types.h"
#include "core/multimodal.h"
#include "core/route_types.h"
#include "core/shortest_path.h"
#include "core/tsp.h"
#include "ds/directed_graph.h"
#include "storage/dataset.h"

namespace ts {

struct RoundTripPlan {
    bool ok = false;
    TspResult tsp;
    ArrayList<NodeId> path;      // 展开后的完整路网节点序列（闭环）
    ArrayList<NodeId> waypoints; // 用户选择的途经点（按访问顺序）
    double totalDistance = 0.0;
    double totalSeconds = 0.0;
};

class RouteService {
public:
    RouteService();

    bool selectSite(int index);
    void applyCustomGraph(DirectedGraph&& graph, ArrayList<PoiInfo>&& pois);
    int siteIndex() const { return siteIndex_; }
    const SiteInfo& site() const { return site_; }
    const DirectedGraph& graph() const { return graph_; }
    const ArrayList<PoiInfo>& pois() const { return pois_; }

    void setProfile(const TransportProfile& p);
    const TransportProfile& profile() const { return profile_; }

    // 站点允许的通行方式掩码（校园：步行+自行车；景区：步行+电瓶车）
    uint8_t allowedModes() const;
    uint8_t fastMode() const;

    RouteResult planSingle(NodeId source, NodeId target, Metric metric, uint8_t modeMask,
                           double clockSeconds, bool useAstar) const;

    RouteResult planMultimodal(NodeId source, NodeId target, double clockSeconds) const;

    RoundTripPlan planRoundTrip(NodeId start, const ArrayList<NodeId>& targets, TspAlgorithm algo,
                                Metric metric, double clockSeconds) const;

    // 同一查询下 Dijkstra 与 A* 的对比（供 UI 展示与报告取数）
    struct AlgoCompare {
        RouteResult dijkstra;
        RouteResult astar;
    };
    AlgoCompare compareSingle(NodeId source, NodeId target, Metric metric, uint8_t modeMask,
                              double clockSeconds) const;

private:
    DirectedGraph graph_;
    ArrayList<PoiInfo> pois_;
    SiteInfo site_;
    int siteIndex_ = -1;
    TransportProfile profile_;
};

}  // namespace ts
