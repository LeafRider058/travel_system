// src/core/shortest_path.cpp
// 手写二叉堆优化的 Dijkstra / A* 实现（核心路径不使用 STL 容器与算法）
#include "core/shortest_path.h"

#include <chrono>
#include <cmath>

#include "core/landmark.h"

namespace ts {

namespace {

inline double nowMicros() {
    using clock = std::chrono::steady_clock;
    static const clock::time_point start = clock::now();
    const auto d = clock::now() - start;
    return static_cast<double>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(d).count()) / 1000.0;
}

constexpr double kInf = 1e100;

}  // namespace

ShortestPathSolver::ShortestPathSolver(const DirectedGraph* graph) { setGraph(graph); }

void ShortestPathSolver::setGraph(const DirectedGraph* graph) {
    graph_ = graph;
    if (graph_ == nullptr) return;
    const int n = graph_->nodeCount();
    dist_.resize(n);
    sideDistance_.resize(n);
    sideSeconds_.resize(n);
    prevArc_.resize(n);
    done_.resize(n);
    heap_.reset(n);
}

double ShortestPathSolver::weightOfArc(int arc, Metric metric, uint8_t modeMask,
                                      double clockSeconds) const {
    if (metric == Metric::Distance) return graph_->arcLength(arc);
    const uint8_t mode = graph_->arcMask(arc) & modeMask;
    // 该弧不支持当前通行方式时返回不可达
    if (mode == kModeNone) return kInf;
    return graph_->arcTime(arc, mode, profile_, clockSeconds);
}

double ShortestPathSolver::heuristic(NodeId from, NodeId to, Metric metric) const {
    const double d = graph_->euclidean(from, to);
    if (metric == Metric::Distance) return d;
    const double vmax = graph_->maxPossibleSpeed(profile_);
    return vmax > 0.0 ? d / vmax : 0.0;
}

RouteResult ShortestPathSolver::dijkstra(NodeId source, NodeId target, Metric metric,
                                         uint8_t modeMask, double clockSeconds, bool earlyExit) {
    RouteResult res;
    if (graph_ == nullptr) return res;
    const int n = graph_->nodeCount();
    if (source < 0 || target < 0 || source >= n || target >= n) return res;

    const double t0 = nowMicros();
    dist_.fill(kInf);
    prevArc_.fill(-1);
    done_.fill(0);
    heap_.reset(n);

    dist_[source] = 0.0;
    heap_.insertOrDecrease(source, 0.0);

    while (!heap_.empty()) {
        const NodeId u = heap_.popMin();
        if (done_[u]) continue;
        done_[u] = 1;
        ++res.settled;
        if (earlyExit && u == target) break;

        const double du = dist_[u];
        for (int a = graph_->firstArc(u); a != -1; a = graph_->nextArc(a)) {
            const NodeId v = graph_->arcTarget(a);
            if (done_[v]) continue;
            const double w = weightOfArc(a, metric, modeMask, clockSeconds);
            if (w >= kInf) continue;
            ++res.relaxed;
            const double nd = du + w;
            if (nd < dist_[v]) {
                dist_[v] = nd;
                prevArc_[v] = a;
                heap_.insertOrDecrease(v, nd);
            }
        }
    }

    if (dist_[target] < kInf) {
        res.found = true;
        res.cost = dist_[target];
        reconstruct(source, target, metric, modeMask, clockSeconds, &res);
    }
    res.micros = nowMicros() - t0;
    return res;
}

RouteResult ShortestPathSolver::astar(NodeId source, NodeId target, Metric metric,
                                      uint8_t modeMask, double clockSeconds) {
    return astarImpl(source, target, metric, modeMask, clockSeconds, nullptr);
}

RouteResult ShortestPathSolver::astarLandmark(NodeId source, NodeId target, Metric metric,
                                              uint8_t modeMask, double clockSeconds,
                                              const LandmarkIndex* index) {
    if (index == nullptr || !index->ready()) {
        return astarImpl(source, target, metric, modeMask, clockSeconds, nullptr);
    }
    return astarImpl(source, target, metric, modeMask, clockSeconds, index);
}

RouteResult ShortestPathSolver::astarImpl(NodeId source, NodeId target, Metric metric,
                                          uint8_t modeMask, double clockSeconds,
                                          const LandmarkIndex* index) {
    RouteResult res;
    if (graph_ == nullptr) return res;
    const int n = graph_->nodeCount();
    if (source < 0 || target < 0 || source >= n || target >= n) return res;

    // 启发值 = max(欧氏启发, 地标下界)。两者都可采纳且一致，取较大者仍然可采纳。
    auto h = [&](NodeId v) -> double {
        double base = heuristic(v, target, metric);
        if (index != nullptr) {
            const double lb = index->lowerBound(v, target, metric);
            if (lb > base) base = lb;
        }
        return base;
    };

    const double t0 = nowMicros();
    dist_.fill(kInf);
    prevArc_.fill(-1);
    done_.fill(0);
    heap_.reset(n);

    dist_[source] = 0.0;
    heap_.insertOrDecrease(source, h(source));

    while (!heap_.empty()) {
        const NodeId u = heap_.popMin();
        if (done_[u]) continue;
        done_[u] = 1;
        ++res.settled;
        if (u == target) break;

        const double gu = dist_[u];
        for (int a = graph_->firstArc(u); a != -1; a = graph_->nextArc(a)) {
            const NodeId v = graph_->arcTarget(a);
            if (done_[v]) continue;
            const double w = weightOfArc(a, metric, modeMask, clockSeconds);
            if (w >= kInf) continue;
            ++res.relaxed;
            const double ng = gu + w;
            if (ng < dist_[v]) {
                dist_[v] = ng;
                prevArc_[v] = a;
                heap_.insertOrDecrease(v, ng + h(v));
            }
        }
    }

    if (dist_[target] < kInf) {
        res.found = true;
        res.cost = dist_[target];
        reconstruct(source, target, metric, modeMask, clockSeconds, &res);
    }
    res.micros = nowMicros() - t0;
    return res;
}

void ShortestPathSolver::reconstruct(NodeId source, NodeId target, Metric metric,
                                     uint8_t modeMask, double clockSeconds, RouteResult* out) {
    (void)metric;
    // 沿前驱弧从终点回溯到起点
    ArrayList<int> arcs;
    NodeId cur = target;
    int guard = graph_->nodeCount() + 4;
    while (cur != source && guard-- > 0) {
        const int a = prevArc_[cur];
        if (a < 0) return;
        arcs.pushBack(a);
        cur = graph_->arcSource(a);
    }
    if (cur != source) return;

    out->path.clear();
    out->modes.clear();
    out->path.pushBack(source);
    out->distance = 0.0;
    out->seconds = 0.0;
    for (int i = arcs.size() - 1; i >= 0; --i) {
        const int a = arcs[i];
        const NodeId to = graph_->arcTarget(a);
        out->path.pushBack(to);
        uint8_t segMode = graph_->arcMask(a) & modeMask;
        if (segMode == kModeNone) segMode = kModeWalk;
        out->modes.pushBack(segMode);
        out->distance += graph_->arcLength(a);
        out->seconds += graph_->arcTime(a, segMode, profile_, clockSeconds);
    }
}

int ShortestPathSolver::dijkstraRadius(NodeId source, double radiusMeters, uint8_t modeMask,
                                       double clockSeconds, ArrayList<NodeId>* outNodes,
                                       ArrayList<double>* outDist) {
    if (outNodes) outNodes->clear();
    if (outDist) outDist->clear();
    if (graph_ == nullptr) return 0;
    const int n = graph_->nodeCount();
    if (source < 0 || source >= n) return 0;

    dist_.fill(kInf);
    done_.fill(0);
    heap_.reset(n);
    dist_[source] = 0.0;
    heap_.insertOrDecrease(source, 0.0);

    int count = 0;
    while (!heap_.empty()) {
        const double d = heap_.minKey();
        if (d > radiusMeters) break;  // 剪枝：半径外的节点不再扩展
        const NodeId u = heap_.popMin();
        if (done_[u]) continue;
        done_[u] = 1;
        if (outNodes) outNodes->pushBack(u);
        if (outDist) outDist->pushBack(d);
        ++count;

        for (int a = graph_->firstArc(u); a != -1; a = graph_->nextArc(a)) {
            const NodeId v = graph_->arcTarget(a);
            if (done_[v]) continue;
            const double w = weightOfArc(a, Metric::Distance, modeMask, clockSeconds);
            if (w >= kInf) continue;
            const double nd = d + w;
            if (nd < dist_[v] && nd <= radiusMeters) {
                dist_[v] = nd;
                heap_.insertOrDecrease(v, nd);
            }
        }
    }
    return count;
}

void ShortestPathSolver::singleSource(NodeId source, Metric metric, uint8_t modeMask,
                                      double clockSeconds, ArrayList<double>* outDist,
                                      ArrayList<int>* outPrevArc) {
    if (graph_ == nullptr) return;
    const int n = graph_->nodeCount();
    dist_.fill(kInf);
    prevArc_.fill(-1);
    done_.fill(0);
    heap_.reset(n);
    dist_[source] = 0.0;
    heap_.insertOrDecrease(source, 0.0);

    while (!heap_.empty()) {
        const NodeId u = heap_.popMin();
        if (done_[u]) continue;
        done_[u] = 1;
        const double du = dist_[u];
        for (int a = graph_->firstArc(u); a != -1; a = graph_->nextArc(a)) {
            const NodeId v = graph_->arcTarget(a);
            if (done_[v]) continue;
            const double w = weightOfArc(a, metric, modeMask, clockSeconds);
            if (w >= kInf) continue;
            const double nd = du + w;
            if (nd < dist_[v]) {
                dist_[v] = nd;
                prevArc_[v] = a;
                heap_.insertOrDecrease(v, nd);
            }
        }
    }
    if (outDist) *outDist = dist_;
    if (outPrevArc) *outPrevArc = prevArc_;
}

}  // namespace ts
