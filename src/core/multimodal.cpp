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
    prevArc_.resize(states);
    stateMode_.resize(states);
    done_.resize(states);
    heap_.reset(states);
}

double MultiModalSolver::edgeTime(NodeId u, int arc, uint8_t mode, double clockSeconds) const {
    (void)u;
    if ((graph_->arcMask(arc) & mode) == 0) return kInf;
    return graph_->arcTime(arc, mode, profile_, clockSeconds);
}

bool MultiModalSolver::nodeHasFastArc(NodeId u) const {
    for (int a = graph_->firstArc(u); a != -1; a = graph_->nextArc(a)) {
        if ((graph_->arcMask(a) & fastMode_) != 0) return true;
    }
    return false;
}

double MultiModalSolver::switchPenalty(int fromLayer) const {
    // 0 -> 1（候车/解锁取车）：完整换乘惩罚；
    // 1 -> 0（下车/停放还车）：通常显著快于候车，取 25%（常规参数下封顶 12 秒）。
    if (fromLayer == 0) return profile_.modeSwitchPenalty;
    const double alight = profile_.modeSwitchPenalty * 0.25;
    if (profile_.modeSwitchPenalty <= 120.0 && alight > 12.0) return 12.0;
    return alight;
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
    prevArc_.fill(-1);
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
        // 边权与换乘惩罚均非负，首次出堆到 target 的任意层即为全局最优
        if (u == target) break;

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
                prevArc_[nxt] = a;
                stateMode_[nxt] = mode;
                heap_.insertOrDecrease(nxt, nd);
            }
        }

        // 换层：仅在连接快行道路的节点允许上车/取车；任意节点均允许下车/还车
        if (layer == 1 || nodeHasFastArc(u)) {
            const int otherLayer = 1 - layer;
            const int nxt = sid(u, otherLayer);
            if (!done_[nxt]) {
                const double nd = du + switchPenalty(layer);
                if (nd < dist_[nxt]) {
                    dist_[nxt] = nd;
                    prevState_[nxt] = s;
                    prevArc_[nxt] = -1;
                    stateMode_[nxt] =
                        (otherLayer == 0) ? static_cast<uint8_t>(kModeWalk) : fastMode_;
                    heap_.insertOrDecrease(nxt, nd);
                }
            }
        }
    }

    const int goalSlow = sid(target, 0);
    const int goalFast = sid(target, 1);
    int goal = -1;
    if (dist_[goalFast] < dist_[goalSlow]) {
        goal = (dist_[goalFast] < kInf) ? goalFast : -1;
    } else {
        goal = (dist_[goalSlow] < kInf) ? goalSlow : -1;
    }
    if (goal < 0 || dist_[goal] >= kInf) {
        res.micros = nowMicros() - t0;
        return res;
    }

    // 沿前驱状态与前驱弧精确回溯，保留每一段在分层图中实际选用的通行方式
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
    res.distance = 0.0;
    res.path.clear();
    res.modes.clear();
    if (!chain.empty()) {
        res.path.pushBack(chain[chain.size() - 1] % n);
        for (int i = chain.size() - 2; i >= 0; --i) {
            const int s = chain[i];
            const int a = prevArc_[s];
            if (a >= 0) {
                const int layer = s / n;
                const uint8_t segMode =
                    (layer == 0) ? static_cast<uint8_t>(kModeWalk) : fastMode_;
                res.path.pushBack(graph_->arcTarget(a));
                res.modes.pushBack(segMode);
                res.distance += graph_->arcLength(a);
            }
        }
    }
    res.seconds = res.cost;
    res.micros = nowMicros() - t0;
    return res;
}

void MultiModalSolver::singleSource(NodeId source, double clockSeconds,
                                    ArrayList<double>* outDist) {
    if (graph_ == nullptr || outDist == nullptr) return;
    const int n = graph_->nodeCount();
    outDist->resize(n);
    outDist->fill(kInf);
    if (source < 0 || source >= n) return;

    const int states = n * 2;
    dist_.fill(kInf);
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
        const int layer = s / n;
        const NodeId u = s % n;
        const double du = dist_[s];
        const uint8_t mode = (layer == 0) ? static_cast<uint8_t>(kModeWalk) : fastMode_;

        for (int a = graph_->firstArc(u); a != -1; a = graph_->nextArc(a)) {
            const NodeId v = graph_->arcTarget(a);
            const double w = edgeTime(u, a, mode, clockSeconds);
            if (w >= kInf) continue;
            const int nxt = sid(v, layer);
            if (done_[nxt]) continue;
            const double nd = du + w;
            if (nd < dist_[nxt]) {
                dist_[nxt] = nd;
                heap_.insertOrDecrease(nxt, nd);
            }
        }

        if (layer == 1 || nodeHasFastArc(u)) {
            const int otherLayer = 1 - layer;
            const int nxt = sid(u, otherLayer);
            if (!done_[nxt]) {
                const double nd = du + switchPenalty(layer);
                if (nd < dist_[nxt]) {
                    dist_[nxt] = nd;
                    heap_.insertOrDecrease(nxt, nd);
                }
            }
        }
    }

    for (int v = 0; v < n; ++v) {
        const double d0 = dist_[sid(v, 0)];
        const double d1 = dist_[sid(v, 1)];
        (*outDist)[v] = d0 < d1 ? d0 : d1;
    }
}

}  // namespace ts
