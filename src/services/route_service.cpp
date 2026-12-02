// src/services/route_service.cpp
#include "services/route_service.h"

namespace ts {

RouteService::RouteService() { selectSite(0); }

bool RouteService::selectSite(int index) {
    if (!Dataset::buildSite(index, &graph_, &pois_)) return false;
    siteIndex_ = index;
    site_ = Dataset::siteInfo(index);
    return true;
}

void RouteService::applyCustomGraph(DirectedGraph&& graph, ArrayList<PoiInfo>&& pois) {
    graph_ = std::move(graph);
    pois_ = std::move(pois);
}

void RouteService::setProfile(const TransportProfile& p) { profile_ = p; }

uint8_t RouteService::allowedModes() const {
    return site_.kind == SiteKind::Campus ? (kModeWalk | kModeBike) : (kModeWalk | kModeShuttle);
}

uint8_t RouteService::fastMode() const {
    return site_.kind == SiteKind::Campus ? kModeBike : kModeShuttle;
}

RouteResult RouteService::planSingle(NodeId source, NodeId target, Metric metric, uint8_t modeMask,
                                     double clockSeconds, bool useAstar) const {
    ShortestPathSolver solver(&graph_);
    solver.setProfile(profile_);
    if (metric == Metric::MultimodalTime) {
        MultiModalSolver mm(&graph_);
        mm.setProfile(profile_);
        mm.setFastMode(fastMode());
        return mm.solve(source, target, clockSeconds);
    }
    if (useAstar) return solver.astar(source, target, metric, modeMask, clockSeconds);
    return solver.dijkstra(source, target, metric, modeMask, clockSeconds, true);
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
    return out;
}

RoundTripPlan RouteService::planRoundTrip(NodeId start, const ArrayList<NodeId>& targets,
                                          TspAlgorithm algo, Metric metric,
                                          double clockSeconds) const {
    RoundTripPlan plan;
    ArrayList<NodeId> points;
    points.pushBack(start);
    for (int i = 0; i < targets.size(); ++i) {
        if (targets[i] == start) continue;
        points.pushBack(targets[i]);
    }
    if (points.size() < 2) return plan;

    TspPlanner planner(&graph_);
    planner.setProfile(profile_);
    planner.setMetric(metric == Metric::MultimodalTime ? Metric::Time : metric);
    planner.setModeMask(allowedModes());
    planner.setClock(clockSeconds);
    if (!planner.buildMatrix(points)) return plan;

    plan.tsp = planner.solve(algo);
    if (plan.tsp.route.size() < 2) return plan;

    ShortestPathSolver solver(&graph_);
    solver.setProfile(profile_);
    plan.path.clear();
    for (int i = 0; i + 1 < plan.tsp.route.size(); ++i) {
        const RouteResult leg = solver.dijkstra(plan.tsp.route[i], plan.tsp.route[i + 1], metric,
                                                allowedModes(), clockSeconds, true);
        if (!leg.found) continue;
        plan.totalDistance += leg.distance;
        plan.totalSeconds += leg.seconds;
        for (int j = 0; j < leg.path.size(); ++j) {
            if (!plan.path.empty() && plan.path.back() == leg.path[j]) continue;
            plan.path.pushBack(leg.path[j]);
        }
    }
    for (int i = 0; i < plan.tsp.route.size() - 1; ++i) plan.waypoints.pushBack(plan.tsp.route[i]);
    plan.waypoints.pushBack(plan.tsp.route[0]);
    plan.ok = plan.path.size() >= 2;
    return plan;
}

}  // namespace ts
