// src/core/landmark.cpp
// ALT 地标下界索引实现（自研 Dijkstra + 自研二叉堆，核心路径不使用 STL 容器）
#include "core/landmark.h"

#include <chrono>
#include <cmath>

#include "ds/binary_heap.h"

namespace ts {

namespace {

constexpr double kInf = 1e100;

inline double microsSince(const std::chrono::steady_clock::time_point& t0) {
    const auto d = std::chrono::steady_clock::now() - t0;
    return static_cast<double>(
               std::chrono::duration_cast<std::chrono::nanoseconds>(d).count()) / 1000.0;
}

// 度量 -> 表槽位
inline int metricSlot(Metric m) { return m == Metric::Distance ? 0 : 1; }

}  // namespace

void LandmarkIndex::clear() {
    graph_ = nullptr;
    ready_ = false;
    nodeCount_ = 0;
    landmarks_.clear();
    fwdDist_.clear();
    bwdDist_.clear();
    revHead_.clear();
    revNext_.clear();
    revArc_.clear();
    buildMicros_ = 0.0;
}

double LandmarkIndex::optimisticWeight(int arc, Metric metric) const {
    const double len = graph_->arcLength(arc);
    if (metric == Metric::Distance) return len;
    // 时间度量的乐观权重：拥挤度取 1（最通畅），速度取 min(设计速度, 该掩码最高方式速度)。
    // 实际通行时间 = len / (min(ideal,cap) * c) >= len / min(ideal,cap)，故恒为下界。
    const double v = graph_->arcIdealSpeed(arc);
    const double vOpt = v < capSpeed_ ? v : capSpeed_;
    return len / (vOpt > 1e-6 ? vOpt : 1e-6);
}

void LandmarkIndex::buildReverseAdjacency() {
    const int n = nodeCount_;
    const int m = graph_->arcCount();
    revHead_.resize(n);
    revHead_.fill(-1);
    revNext_.reserve(m);
    revArc_.reserve(m);
    revNext_.clear();
    revArc_.clear();
    for (NodeId u = 0; u < n; ++u) {
        for (int a = graph_->firstArc(u); a != -1; a = graph_->nextArc(a)) {
            const NodeId v = graph_->arcTarget(a);
            revArc_.pushBack(a);
            revNext_.pushBack(revHead_[v]);
            revHead_[v] = revArc_.size() - 1;
        }
    }
}

void LandmarkIndex::dijkstraForward(NodeId src, Metric metric, double* dist) {
    const int n = nodeCount_;
    for (int i = 0; i < n; ++i) dist[i] = kInf;
    dist[src] = 0.0;

    MinIndexHeap heap;
    heap.reset(n);
    heap.insertOrDecrease(src, 0.0);

    ArrayList<char> done;
    done.resize(n);
    done.fill(0);

    while (!heap.empty()) {
        const NodeId u = heap.popMin();
        if (done[u]) continue;
        done[u] = 1;
        const double du = dist[u];
        for (int a = graph_->firstArc(u); a != -1; a = graph_->nextArc(a)) {
            const NodeId v = graph_->arcTarget(a);
            if (done[v]) continue;
            const double w = optimisticWeight(a, metric);
            const double nd = du + w;
            if (nd < dist[v]) {
                dist[v] = nd;
                heap.insertOrDecrease(v, nd);
            }
        }
    }
}

void LandmarkIndex::dijkstraBackward(NodeId src, Metric metric, double* dist) {
    const int n = nodeCount_;
    for (int i = 0; i < n; ++i) dist[i] = kInf;
    dist[src] = 0.0;

    MinIndexHeap heap;
    heap.reset(n);
    heap.insertOrDecrease(src, 0.0);

    ArrayList<char> done;
    done.resize(n);
    done.fill(0);

    while (!heap.empty()) {
        const NodeId u = heap.popMin();
        if (done[u]) continue;
        done[u] = 1;
        const double du = dist[u];
        // 沿入弧反向扩展：得到「从 v 出发到 src」的距离
        for (int r = revHead_[u]; r != -1; r = revNext_[r]) {
            const int a = revArc_[r];
            const NodeId v = graph_->arcSource(a);
            if (done[v]) continue;
            const double w = optimisticWeight(a, metric);
            const double nd = du + w;
            if (nd < dist[v]) {
                dist[v] = nd;
                heap.insertOrDecrease(v, nd);
            }
        }
    }
}

bool LandmarkIndex::build(const DirectedGraph& graph, int landmarkCount,
                          const TransportProfile& profile, uint8_t modeMask) {
    clear();
    graph_ = &graph;
    modeMask_ = modeMask;
    // 该掩码下能达到的最高速度（与 DirectedGraph::effectiveSpeed 的 cap 逻辑保持一致）
    double cap = 0.0;
    if (modeMask & kModeWalk) cap = profile.walkSpeed;
    if (modeMask & kModeBike) {
        if (profile.bikeSpeed > cap) cap = profile.bikeSpeed;
    }
    if (modeMask & kModeShuttle) {
        if (profile.shuttleSpeed > cap) cap = profile.shuttleSpeed;
    }
    if (cap <= 0.0) cap = profile.walkSpeed > 0.0 ? profile.walkSpeed : 1.4;
    capSpeed_ = cap;

    const int n = graph.nodeCount();
    if (n <= 0) {
        graph_ = nullptr;
        return false;
    }
    if (graph.arcCount() <= 0) {
        graph_ = nullptr;
        return false;
    }

    const auto t0 = std::chrono::steady_clock::now();
    nodeCount_ = n;
    buildReverseAdjacency();

    int k = landmarkCount;
    if (k > n) k = n;
    if (k < 1) k = 1;

    // 选点：最远点采样（farthest point sampling），让地标尽量分散在全图
    landmarks_.reserve(k);
    ArrayList<char> used;
    used.resize(n);
    used.fill(0);

    ArrayList<double> probe;  // 复用缓冲区
    probe.resize(n);

    // 第一个地标：从 0 号点出发最远的点（比直接取 0 号点分散性更好）
    dijkstraForward(0, Metric::Distance, probe.begin());
    NodeId first = 0;
    double far = -1.0;
    for (NodeId v = 0; v < n; ++v) {
        if (probe[v] < kInf && probe[v] > far) {
            far = probe[v];
            first = v;
        }
    }
    landmarks_.pushBack(first);
    used[first] = 1;

    // 表容量：2 个度量 × K 个地标 × n 个节点
    const int rows = 2 * k * n;
    fwdDist_.resize(rows);
    bwdDist_.resize(rows);
    fwdDist_.fill(kInf);
    bwdDist_.fill(kInf);

    ArrayList<double> tmp;
    tmp.resize(n);

    // 先把第一个地标的 Distance 表填好（后续选点要用）
    dijkstraForward(landmarks_[0], Metric::Distance, tmp.begin());
    for (int v = 0; v < n; ++v) fwdDist_[0 * n + v] = tmp[v];

    // 依次挑「离已选地标集合最远」的点
    while (landmarks_.size() < k) {
        NodeId best = -1;
        double bestVal = -1.0;
        for (NodeId v = 0; v < n; ++v) {
            if (used[v]) continue;
            double mn = kInf;
            for (int j = 0; j < landmarks_.size(); ++j) {
                const double d = fwdDist_[j * n + v];
                if (d < mn) mn = d;
            }
            if (mn < kInf && mn > bestVal) {
                bestVal = mn;
                best = v;
            }
        }
        if (best < 0) {
            // 有多个不连通分量：退化为取第一个未使用的点
            for (NodeId v = 0; v < n; ++v) {
                if (!used[v]) {
                    best = v;
                    break;
                }
            }
        }
        if (best < 0) break;
        landmarks_.pushBack(best);
        used[best] = 1;
        const int row = (landmarks_.size() - 1) * n;
        dijkstraForward(best, Metric::Distance, tmp.begin());
        for (int v = 0; v < n; ++v) fwdDist_[row + v] = tmp[v];
    }

    const int kk = landmarks_.size();
    // 补齐每个地标的：正向 Distance（部分已填）、反向 Distance、正向 Time、反向 Time
    for (int j = 0; j < kk; ++j) {
        const NodeId L = landmarks_[j];
        const int rowDist = j * n;              // slot 0
        const int rowTime = kk * n + j * n;     // slot 1
        if (j > 0) {
            dijkstraForward(L, Metric::Distance, tmp.begin());
            for (int v = 0; v < n; ++v) fwdDist_[rowDist + v] = tmp[v];
        }
        dijkstraBackward(L, Metric::Distance, tmp.begin());
        for (int v = 0; v < n; ++v) bwdDist_[rowDist + v] = tmp[v];

        dijkstraForward(L, Metric::Time, tmp.begin());
        for (int v = 0; v < n; ++v) fwdDist_[rowTime + v] = tmp[v];

        dijkstraBackward(L, Metric::Time, tmp.begin());
        for (int v = 0; v < n; ++v) bwdDist_[rowTime + v] = tmp[v];
    }

    buildMicros_ = microsSince(t0);
    ready_ = true;
    return true;
}

double LandmarkIndex::lowerBound(NodeId v, NodeId t, Metric metric) const {
    if (!ready_ || v < 0 || t < 0 || v >= nodeCount_ || t >= nodeCount_) return 0.0;
    const int n = nodeCount_;
    const int kk = landmarks_.size();
    const int base = metricSlot(metric) * kk * n;

    double best = 0.0;
    for (int j = 0; j < kk; ++j) {
        const int off = base + j * n;
        // 正向：d(L,t) - d(L,v) <= d(v,t)
        const double fv = fwdDist_[off + v];
        const double ft = fwdDist_[off + t];
        if (fv < kInf && ft < kInf) {
            const double h = ft - fv;
            if (h > best) best = h;
        }
        // 反向：d(v,L) - d(t,L) <= d(v,t)
        const double bv = bwdDist_[off + v];
        const double bt = bwdDist_[off + t];
        if (bv < kInf && bt < kInf) {
            const double h = bv - bt;
            if (h > best) best = h;
        }
    }
    return best > 0.0 ? best : 0.0;
}

}  // namespace ts
