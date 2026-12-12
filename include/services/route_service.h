// include/services/route_service.h
// 业务服务层：串起「站点数据 + 图 + 算法」，向 UI 暴露稳定接口
#pragma once

#include "common/types.h"
#include "core/landmark.h"
#include "core/multimodal.h"
#include "core/route_types.h"
#include "core/shortest_path.h"
#include "core/tsp.h"
#include "ds/directed_graph.h"
#include "storage/dataset.h"

namespace ts {

// 单点导航算法选择（供 UI 下拉框与对比面板使用）
enum class RouterMode {
    Dijkstra = 0,       // 全向搜索，基准
    AStar = 1,          // 欧氏启发
    AStarLandmark = 2,  // ALT 地标启发（欧氏 + 三角不等式下界取大）
};

struct RoundTripPlan {
    bool ok = false;
    TspResult tsp;
    ArrayList<NodeId> path;      // 展开后的完整路网节点序列（闭环）
    ArrayList<uint8_t> modes;    // path[i] -> path[i+1] 段所用通行方式
    ArrayList<NodeId> waypoints; // 用户选择的途经点（按访问顺序）
    double totalDistance = 0.0;
    double totalSeconds = 0.0;
};

class RouteService {
public:
    RouteService();

    bool selectSite(int index);
    void applyCustomGraph(DirectedGraph&& graph, ArrayList<PoiInfo>&& pois);
    void setSiteKind(SiteKind kind) {
        if (site_.kind != kind) {
            site_.kind = kind;
            landmarkDirty_ = true;
        }
    }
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
                           double clockSeconds, RouterMode mode) const;

    // 兼容旧调用（bool 形式）：true = A*，false = Dijkstra
    RouteResult planSingle(NodeId source, NodeId target, Metric metric, uint8_t modeMask,
                           double clockSeconds, bool useAstar) const;

    // 地标索引（惰性构建，按通行掩码各缓存一份；站点/图/出行参数变化后自动重建）
    const LandmarkIndex* landmarkIndex(uint8_t modeMask) const;
    double landmarkBuildMicros() const { return landmarkBuildMicros_; }
    int landmarkCount() const { return landmarkCount_; }

    RouteResult planMultimodal(NodeId source, NodeId target, double clockSeconds) const;

    RoundTripPlan planRoundTrip(NodeId start, const ArrayList<NodeId>& targets, TspAlgorithm algo,
                                Metric metric, double clockSeconds,
                                uint8_t modeMask = kModeNone) const;

    // 同一查询下 Dijkstra / A* / 地标 A* 的对比（供 UI 展示与报告取数）
    struct AlgoCompare {
        RouteResult dijkstra;
        RouteResult astar;
        RouteResult astarLandmark;
        double landmarkBuildMicros = 0.0;  // 一次性建表开销，展示时单独说明
    };
    AlgoCompare compareSingle(NodeId source, NodeId target, Metric metric, uint8_t modeMask,
                              double clockSeconds) const;

private:
    DirectedGraph graph_;
    ArrayList<PoiInfo> pois_;
    SiteInfo site_;
    int siteIndex_ = -1;
    TransportProfile profile_;

    // 地标索引缓存：时间度量的乐观权重与通行掩码有关，因此按掩码各存一份
    // （掩码取值很少：步行 / 步行+自行车 / 步行+电瓶车，4 个槽位足够）
    struct LandmarkSlot {
        uint8_t mask = 0;  // 0 表示空槽
        LandmarkIndex index;
        double buildMicros = 0.0;
    };
    static constexpr int kLandmarkSlots = 4;
    mutable LandmarkSlot landmarkSlots_[kLandmarkSlots];
    mutable int landmarkSlotCursor_ = 0;
    mutable bool landmarkDirty_ = true;
    mutable double landmarkBuildMicros_ = 0.0;
    mutable int landmarkCount_ = 0;
};

}  // namespace ts
