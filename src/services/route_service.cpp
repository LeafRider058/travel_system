// src/services/route_service.cpp
#include "services/route_service.h"

#include "common/startup_trace.h"

#include <chrono>

namespace ts {

RouteService::RouteService() {
    // 构造即建 0 号站点的图：220 个站点里只建当前这一个，
    // 其余等用户切换时再建（selectSite）。这里记一笔，看它占启动多少。
    selectSite(0);
    ts::startupMark("路由服务就绪（建 0 号站点路网）");
}

bool RouteService::selectSite(int index) {
    if (!Dataset::buildSite(index, &graph_, &pois_)) return false;
    siteIndex_ = index;
    site_ = Dataset::siteInfo(index);
    landmarkDirty_ = true;  // 换站点必须重建地标表
    return true;
}

void RouteService::applyCustomGraph(DirectedGraph&& graph, ArrayList<PoiInfo>&& pois) {
    graph_ = std::move(graph);
    pois_ = std::move(pois);
    landmarkDirty_ = true;  // 换图必须重建地标表
}

void RouteService::setProfile(const TransportProfile& p) {
    profile_ = p;
    landmarkDirty_ = true;  // 乐观权重与出行参数相关（时间度量用设计速度，但仍保守重建）
}

const LandmarkIndex* RouteService::landmarkIndex(uint8_t modeMask) const {
    if (modeMask == kModeNone) modeMask = kModeWalk;

    // 站点/图/出行参数变化后，整批槽位作废
    if (landmarkDirty_) {
        for (int i = 0; i < kLandmarkSlots; ++i) {
            landmarkSlots_[i].mask = 0;
            landmarkSlots_[i].index.clear();
            landmarkSlots_[i].buildMicros = 0.0;
        }
        landmarkSlotCursor_ = 0;
        landmarkDirty_ = false;
    }

    for (int i = 0; i < kLandmarkSlots; ++i) {
        if (landmarkSlots_[i].mask == modeMask && landmarkSlots_[i].index.ready()) {
            return &landmarkSlots_[i].index;
        }
    }

    int slot = -1;
    for (int i = 0; i < kLandmarkSlots; ++i) {
        if (landmarkSlots_[i].mask == 0) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        slot = landmarkSlotCursor_;
        landmarkSlotCursor_ = (landmarkSlotCursor_ + 1) % kLandmarkSlots;
    }

    const auto t0 = std::chrono::steady_clock::now();
    if (!landmarkSlots_[slot].index.build(graph_, 8, profile_, modeMask)) {
        return nullptr;
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double us = std::chrono::duration<double, std::micro>(t1 - t0).count();
    landmarkSlots_[slot].mask = modeMask;
    landmarkSlots_[slot].buildMicros = us;
    landmarkBuildMicros_ = us;
    landmarkCount_ = landmarkSlots_[slot].index.landmarkCount();
    return &landmarkSlots_[slot].index;
}

uint8_t RouteService::allowedModes() const {
    return site_.kind == SiteKind::Campus ? (kModeWalk | kModeBike) : (kModeWalk | kModeShuttle);
}

uint8_t RouteService::fastMode() const {
    return site_.kind == SiteKind::Campus ? kModeBike : kModeShuttle;
}

RouteResult RouteService::planSingle(NodeId source, NodeId target, Metric metric, uint8_t modeMask,
                                     double clockSeconds, RouterMode mode) const {
    ShortestPathSolver solver(&graph_);
    solver.setProfile(profile_);
    if (metric == Metric::MultimodalTime) {
        MultiModalSolver mm(&graph_);
        mm.setProfile(profile_);
        mm.setFastMode(fastMode());
        return mm.solve(source, target, clockSeconds);
    }
    switch (mode) {
        case RouterMode::AStar:
            return solver.astar(source, target, metric, modeMask, clockSeconds);
        case RouterMode::AStarLandmark:
            return solver.astarLandmark(source, target, metric, modeMask, clockSeconds,
                                        landmarkIndex(modeMask));
        case RouterMode::Dijkstra:
            break;
    }
    return solver.dijkstra(source, target, metric, modeMask, clockSeconds, true);
}

RouteResult RouteService::planSingle(NodeId source, NodeId target, Metric metric, uint8_t modeMask,
                                     double clockSeconds, bool useAstar) const {
    return planSingle(source, target, metric, modeMask, clockSeconds,
                      useAstar ? RouterMode::AStar : RouterMode::Dijkstra);
}

RouteResult RouteService::planMultimodal(NodeId source, NodeId target,
                                         double clockSeconds) const {
    MultiModalSolver mm(&graph_);
    mm.setProfile(profile_);
    mm.setFastMode(fastMode());
    return mm.solve(source, target, clockSeconds);
}

RouteService::AlgoCompare RouteService::compareSingle(NodeId source, NodeId target, Metric metric,
                                                      uint8_t modeMask,
                                                      double clockSeconds) const {
    AlgoCompare out;
    ShortestPathSolver solver(&graph_);
    solver.setProfile(profile_);
    out.dijkstra = solver.dijkstra(source, target, metric, modeMask, clockSeconds, true);
    out.astar = solver.astar(source, target, metric, modeMask, clockSeconds);
    out.astarLandmark = solver.astarLandmark(source, target, metric, modeMask, clockSeconds,
                                             landmarkIndex(modeMask));
    out.landmarkBuildMicros = landmarkBuildMicros_;
    return out;
}

RoundTripPlan RouteService::planRoundTrip(NodeId start, const ArrayList<NodeId>& targets,
                                          TspAlgorithm algo, Metric metric,
                                          double clockSeconds, uint8_t modeMask) const {
    RoundTripPlan plan;
    ArrayList<NodeId> points;
    points.pushBack(start);
    for (int i = 0; i < targets.size(); ++i) {
        if (targets[i] == start) continue;
        points.pushBack(targets[i]);
    }
    if (points.size() < 2) return plan;

    const uint8_t effectiveMask = (modeMask == kModeNone) ? allowedModes() : modeMask;

    TspPlanner planner(&graph_);
    planner.setProfile(profile_);
    planner.setMetric(metric);
    planner.setModeMask(metric == Metric::MultimodalTime ? (kModeWalk | fastMode()) : effectiveMask);
    planner.setClock(clockSeconds);
    if (!planner.buildMatrix(points)) return plan;

    plan.tsp = planner.solve(algo);
    if (plan.tsp.route.size() < 2) return plan;

    ShortestPathSolver solver(&graph_);
    solver.setProfile(profile_);
    MultiModalSolver mm(&graph_);
    mm.setProfile(profile_);
    mm.setFastMode(fastMode());
    plan.path.clear();
    plan.modes.clear();
    for (int i = 0; i + 1 < plan.tsp.route.size(); ++i) {
        const RouteResult leg =
            (metric == Metric::MultimodalTime)
                ? mm.solve(plan.tsp.route[i], plan.tsp.route[i + 1], clockSeconds)
                : solver.dijkstra(plan.tsp.route[i], plan.tsp.route[i + 1], metric, effectiveMask,
                                  clockSeconds, true);
        if (!leg.found) continue;
        plan.totalDistance += leg.distance;
        plan.totalSeconds += leg.seconds;
        for (int j = 0; j < leg.path.size(); ++j) {
            if (!plan.path.empty() && plan.path.back() == leg.path[j]) continue;
            plan.path.pushBack(leg.path[j]);
        }
        for (int j = 0; j < leg.modes.size(); ++j) {
            plan.modes.pushBack(leg.modes[j]);
        }
    }
    for (int i = 0; i < plan.tsp.route.size() - 1; ++i) plan.waypoints.pushBack(plan.tsp.route[i]);
    plan.waypoints.pushBack(plan.tsp.route[0]);
    plan.ok = plan.path.size() >= 2;
    return plan;
}

}  // namespace ts
