// src/core/multimodal.cpp
// 分层图（状态扩展）Dijkstra：状态编号 = 节点 * 2 + 层号
#include "core/multimodal.h"

#include <chrono>
#include <cmath>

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

MultiModalSolver::MultiModalSolver(const DirectedGraph* graph) { setGraph(graph); }

void MultiModalSolver::setGraph(const DirectedGraph* graph) {
    graph_ = graph;
    if (graph_ == nullptr) return;
    const int states = graph_->nodeCount() * 2;
    dist_.resize(states);
    prevState_.resize(states);
    stateMode_.resize(states);
    done_.resize(states);
    heap_.reset(states);
}

double MultiModalSolver::edgeTime(NodeId u, int arc, uint8_t mode, double clockSeconds) const {
    (void)u;
    if ((graph_->arcMask(arc) & mode) == 0) return kInf;
    return graph_->arcTime(arc, mode, profile_, clockSeconds);
}

RouteResult MultiModalSolver::solve(NodeId source, NodeId target, double clockSeconds) {
    RouteResult res;
    if (graph_ == nullptr) return res;
    const int n = graph_->nodeCount();
    if (source < 0 || target < 0 || source >= n || target >= n) return res;

    const double t0 = nowMicros();
    const int states = n * 2;
    dist_.fill(kInf);
    prevState_.fill(-1);
    stateMode_.fill(kModeWalk);
    done_.fill(0);
    heap_.reset(states);

    auto sid = [n](NodeId v, int layer) { return layer * n + v; };
    const int start = sid(source, 0);
    dist_[start] = 0.0;
    heap_.insertOrDecrease(start, 0.0);

    while (!heap_.empty()) {
        const int s = heap_.popMin();
        if (done_[s]) continue;
        done_[s] = 1;
        ++res.settled;
        const int layer = s / n;
        const NodeId u = s % n;
        if (u == target && layer == 1) break;  // 快行层已到终点即为最优
        if (u == target && layer == 0) {
            // 慢行层到终点未必最优，继续；但若堆中最小代价已不小于当前值则可停
            if (heap_.empty() || heap_.minKey() >= dist_[s]) break;
        }

        const double du = dist_[s];
        const uint8_t mode = (layer == 0) ? static_cast<uint8_t>(kModeWalk) : fastMode_;

        for (int a = graph_->firstArc(u); a != -1; a = graph_->nextArc(a)) {
            const NodeId v = graph_->arcTarget(a);
            const double w = edgeTime(u, a, mode, clockSeconds);
            if (w >= kInf) continue;
            ++res.relaxed;
            const int nxt = sid(v, layer);
            if (done_[nxt]) continue;
            const double nd = du + w;
            if (nd < dist_[nxt]) {
                dist_[nxt] = nd;
                prevState_[nxt] = s;
                stateMode_[nxt] = mode;
                heap_.insertOrDecrease(nxt, nd);
            }
        }

        // 换层：在任意节点取车 / 还车
        {
            const int otherLayer = 1 - layer;
            const int nxt = sid(u, otherLayer);
            if (!done_[nxt]) {
                const double nd = du + profile_.modeSwitchPenalty;
                if (nd < dist_[nxt]) {
                    dist_[nxt] = nd;
                    prevState_[nxt] = s;
                    stateMode_[nxt] = (otherLayer == 0) ? static_cast<uint8_t>(kModeWalk) : fastMode_;
                    heap_.insertOrDecrease(nxt, nd);
                }
            }
        }
    }

    const int goalSlow = sid(target, 0);
    const int goalFast = sid(target, 1);
    int goal = -1;
    if (dist_[goalFast] <= dist_[goalSlow]) {
        goal = (dist_[goalFast] < kInf) ? goalFast : -1;
    } else {
        goal = goalSlow;
    }
    if (goal < 0 || dist_[goal] >= kInf) {
        res.micros = nowMicros() - t0;
        return res;
    }

    // 回溯状态链
    ArrayList<int> chain;
    int cur = goal;
    int guard = states + 4;
    while (cur >= 0 && guard-- > 0) {
        chain.pushBack(cur);
        if (cur == start) break;
        cur = prevState_[cur];
    }

    res.found = true;
    res.cost = dist_[goal];
    res.path.clear();
    res.modes.clear();
    for (int i = chain.size() - 1; i >= 0; --i) {
        const int s = chain[i];
        const NodeId v = s % n;
        if (res.path.empty() || res.path.back() != v) {
            res.path.pushBack(v);
        } else {
            // 同一节点上的换层：更新上一层到该节点的通行方式
            if (res.modes.size() > 0) res.modes.back() = stateMode_[s];
        }
    }
    res.modes.clear();
    for (int i = 0; i + 1 < res.path.size(); ++i) {
        // 逐段用实际弧反查通行方式：取两节点间一条满足掩码的弧
        uint8_t seg = kModeWalk;
        const NodeId u = res.path[i];
        const NodeId v = res.path[i + 1];
        for (int a = graph_->firstArc(u); a != -1; a = graph_->nextArc(a)) {
            if (graph_->arcTarget(a) == v) {
                const uint8_t m = graph_->arcMask(a);
                if ((m & fastMode_) && ((m & kModeWalk) == 0)) {
                    seg = fastMode_;
                } else {
                    seg = kModeWalk;
                }
                break;
            }
        }
        res.modes.pushBack(seg);
        // 统计距离与时间
        for (int a = graph_->firstArc(u); a != -1; a = graph_->nextArc(a)) {
            if (graph_->arcTarget(a) == v) {
                res.distance += graph_->arcLength(a);
                break;
            }
        }
    }
    // 换乘惩罚按层切换次数补入总时间
    res.seconds = res.cost;
    res.micros = nowMicros() - t0;
    return res;
}

}  // namespace ts
