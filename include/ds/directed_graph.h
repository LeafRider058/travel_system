// include/ds/directed_graph.h
// 自研有向图（邻接表：head / nextArc 链式数组，非 vector-of-vector）
// 支持：动态拥挤度、通行方式掩码、双向边共享同一条逻辑道路
#pragma once

#include <cmath>
#include <string>

#include "common/types.h"
#include "ds/array_list.h"

namespace ts {

class DirectedGraph {
public:
    struct NodeInfo {
        std::string name;
        double x = 0.0;
        double y = 0.0;
        NodeKind kind = NodeKind::Intersection;
        int poiTag = -1;  // 业务层索引（可选）
    };

    struct EdgeInfo {
        int u = -1;
        int v = -1;
        double length = 0.0;      // 米
        double idealSpeed = 1.4;  // 设计速度 m/s
        uint8_t mask = kModeWalk; // 通行方式掩码
        double cOffPeak = 1.0;    // 平峰拥挤度 (0,1]
        double cPeak = 1.0;       // 高峰拥挤度 (0,1]
        bool bidirectional = true;
    };

    DirectedGraph() = default;

    void clear() {
        nodes_.clear();
        edges_.clear();
        head_.clear();
        next_.clear();
        arcTo_.clear();
        arcLen_.clear();
        arcFrom_.clear();
        arcEdge_.clear();
        arcMask_.clear();
        arcSpeed_.clear();
    }

    NodeId addNode(const std::string& name, double x, double y, NodeKind kind) {
        NodeInfo info;
        info.name = name;
        info.x = x;
        info.y = y;
        info.kind = kind;
        nodes_.pushBack(info);
        head_.pushBack(-1);
        return nodes_.size() - 1;
    }

    EdgeId addEdge(int u, int v, double length, double idealSpeed, uint8_t mask,
                   double cOffPeak, double cPeak, bool bidirectional) {
        if (u < 0 || v < 0 || u >= nodes_.size() || v >= nodes_.size()) return kInvalidEdge;
        EdgeInfo e;
        e.u = u;
        e.v = v;
        e.length = length;
        e.idealSpeed = idealSpeed;
        e.mask = mask;
        e.cOffPeak = cOffPeak;
        e.cPeak = cPeak;
        e.bidirectional = bidirectional;
        edges_.pushBack(e);
        const EdgeId id = edges_.size() - 1;
        pushArc(u, v, length, id, mask, idealSpeed);
        if (bidirectional) pushArc(v, u, length, id, mask, idealSpeed);
        return id;
    }

    int nodeCount() const { return nodes_.size(); }
    int edgeCount() const { return edges_.size(); }
    int arcCount() const { return arcTo_.size(); }

    const NodeInfo& node(NodeId id) const { return nodes_[id]; }
    NodeInfo& mutableNode(NodeId id) { return nodes_[id]; }
    const EdgeInfo& edge(EdgeId id) const { return edges_[id]; }

    int firstArc(NodeId u) const { return head_[u]; }
    int nextArc(int a) const { return next_[a]; }
    int arcTarget(int a) const { return arcTo_[a]; }
    int arcSource(int a) const { return arcFrom_[a]; }
    EdgeId arcEdge(int a) const { return arcEdge_[a]; }
    double arcLength(int a) const { return arcLen_[a]; }
    double arcIdealSpeed(int a) const { return arcSpeed_[a]; }  // 设计速度（不含拥挤度折减）
    uint8_t arcMask(int a) const { return arcMask_[a]; }

    double euclidean(NodeId u, NodeId v) const {
        const double dx = nodes_[u].x - nodes_[v].x;
        const double dy = nodes_[u].y - nodes_[v].y;
        return std::sqrt(dx * dx + dy * dy);
    }

    // ---- 时间相关的拥挤度模型 ----
    // 早晚高峰（8:00 / 18:00）呈高斯隆起，平峰回落到 cOffPeak
    static double peakWeight(double clockSeconds) {
        const double hour = std::fmod(clockSeconds / 3600.0, 24.0);
        const double morning = std::exp(-0.5 * std::pow((hour - 8.0) / 1.1, 2.0));
        const double evening = std::exp(-0.5 * std::pow((hour - 18.0) / 1.4, 2.0));
        double w = morning > evening ? morning : evening;
        if (w < 0.0) w = 0.0;
        if (w > 1.0) w = 1.0;
        return w;
    }

    double congestion(EdgeId id, double clockSeconds) const {
        const EdgeInfo& e = edges_[id];
        const double w = peakWeight(clockSeconds);
        const double c = e.cOffPeak * (1.0 - w) + e.cPeak * w;
        return c < 0.02 ? 0.02 : c;  // 保底，避免除零
    }

    // 该通行方式在该道路上的实际速度（m/s）
    double effectiveSpeed(EdgeId id, uint8_t mode, const TransportProfile& prof,
                          double clockSeconds) const {
        const EdgeInfo& e = edges_[id];
        double cap = 0.0;
        if (mode & kModeWalk) {
            cap = prof.walkSpeed;
        }
        if (mode & kModeBike) {
            const double s = prof.bikeSpeed;
            if (s > cap) cap = s;
        }
        if (mode & kModeShuttle) {
            const double s = prof.shuttleSpeed;
            if (s > cap) cap = s;
        }
        if (cap <= 0.0) cap = prof.walkSpeed;
        double v = e.idealSpeed < cap ? e.idealSpeed : cap;
        return v * congestion(id, clockSeconds);
    }

    double arcDistance(int a) const { return arcLen_[a]; }

    double arcTime(int a, uint8_t mode, const TransportProfile& prof, double clockSeconds) const {
        const double v = effectiveSpeed(arcEdge_[a], mode, prof, clockSeconds);
        return arcLen_[a] / (v > 0.0001 ? v : 0.0001);
    }

    // 全图最大可能速度（用于 A* 的时间启发函数，保证可采纳性）
    double maxPossibleSpeed(const TransportProfile& prof) const {
        double best = prof.walkSpeed;
        if (prof.bikeSpeed > best) best = prof.bikeSpeed;
        if (prof.shuttleSpeed > best) best = prof.shuttleSpeed;
        return best;
    }

private:
    void pushArc(int from, int to, double len, EdgeId eid, uint8_t mask, double spd) {
        arcTo_.pushBack(to);
        arcFrom_.pushBack(from);
        arcLen_.pushBack(len);
        arcEdge_.pushBack(eid);
        arcMask_.pushBack(mask);
        arcSpeed_.pushBack(spd);
        next_.pushBack(head_[from]);
        head_[from] = arcTo_.size() - 1;
    }

    ArrayList<NodeInfo> nodes_;
    ArrayList<EdgeInfo> edges_;
    ArrayList<int> head_;    // 每个节点的首条出弧
    ArrayList<int> next_;    // 同一起点下一条出弧
    ArrayList<int> arcTo_;
    ArrayList<int> arcFrom_;
    ArrayList<double> arcLen_;
    ArrayList<EdgeId> arcEdge_;
    ArrayList<uint8_t> arcMask_;
    ArrayList<double> arcSpeed_;
};

}  // namespace ts
