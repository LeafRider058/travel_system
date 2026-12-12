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

    // 道路时段拥堵特征：不同功能道路的早/午/晚高峰形态与持续时间各不相同
    enum class TrafficProfile : uint8_t {
        Commute = 0,       // 通勤/出入口干线：早晚双高峰，午间略缓
        ScenicMidday = 1,  // 景区核心/游览轴线：上午升温，10:30–15:30 持续高位，傍晚回落
        CampusPulse = 2,   // 校园教学/餐饮干道：早课、午饭、下午课、晚间多波次脉动
        Bottleneck = 3,    // 枢纽瓶颈/闸口/桥头：日间持续高负荷，叠加波峰易拥堵
        QuietBackroad = 4, // 幽静支路/林荫小道：全天整体顺畅，仅极端高峰略显缓行
    };

    struct EdgeInfo {
        int u = -1;
        int v = -1;
        double length = 0.0;      // 米
        double idealSpeed = 1.4;  // 设计速度 m/s
        uint8_t mask = kModeWalk; // 通行方式掩码
        double cOffPeak = 1.0;    // 平峰拥挤度 (0,1]（畅通基准）
        double cPeak = 1.0;       // 高峰拥挤度 (0,1]（最拥堵下限）
        bool bidirectional = true;
        uint8_t roadClass = 0;    // 0=步行小道, 1=次干道/骑行道, 2=主干道/观光车干线
        TrafficProfile trafficProfile = TrafficProfile::Commute;
        double peakShiftHours = 0.0;  // 峰值相位偏移（小时）
        double corridorPhase = 0.0;   // 所属道路走廊的连续扰动相位（弧度）
        double hotspotBias = 0.0;     // 局部热点额外负荷 [0, 0.35]

        bool isMajorRoad() const { return roadClass >= 2 || (mask & kModeShuttle) != 0; }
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
        if ((mask & kModeShuttle) != 0 || idealSpeed >= 4.5) {
            e.roadClass = 2;
        } else if ((mask & kModeBike) != 0 || idealSpeed >= 2.2) {
            e.roadClass = 1;
        } else {
            e.roadClass = 0;
        }
        // 默认按空间位置赋予平滑的相位与走廊波纹（避免未调用 setEdgeTraffic 时所有道路同步齐变）
        const double mx = 0.5 * (nodes_[u].x + nodes_[v].x);
        const double my = 0.5 * (nodes_[u].y + nodes_[v].y);
        e.corridorPhase = std::sin(mx * 0.0085 + my * 0.0062) * 2.4 +
                          std::cos(mx * 0.0041 - my * 0.0093) * 1.6;
        e.peakShiftHours = 0.45 * std::sin(mx * 0.0052 - my * 0.0047);
        edges_.pushBack(e);
        const EdgeId id = edges_.size() - 1;
        pushArc(u, v, length, id, mask, idealSpeed);
        if (bidirectional) pushArc(v, u, length, id, mask, idealSpeed);
        return id;
    }

    void setEdgeTraffic(EdgeId id, uint8_t roadClass, TrafficProfile profile,
                        double peakShiftHours, double corridorPhase, double hotspotBias) {
        if (id < 0 || id >= edges_.size()) return;
        EdgeInfo& e = edges_[id];
        e.roadClass = roadClass;
        e.trafficProfile = profile;
        if (peakShiftHours < -1.2) peakShiftHours = -1.2;
        if (peakShiftHours > 1.2) peakShiftHours = 1.2;
        e.peakShiftHours = peakShiftHours;
        e.corridorPhase = corridorPhase;
        if (hotspotBias < 0.0) hotspotBias = 0.0;
        if (hotspotBias > 0.40) hotspotBias = 0.40;
        e.hotspotBias = hotspotBias;
    }

    int nodeCount() const { return nodes_.size(); }
    int edgeCount() const { return edges_.size(); }
    int arcCount() const { return arcTo_.size(); }

    const NodeInfo& node(NodeId id) const { return nodes_[id]; }
    NodeInfo& mutableNode(NodeId id) { return nodes_[id]; }
    const EdgeInfo& edge(EdgeId id) const { return edges_[id]; }
    EdgeInfo& mutableEdge(EdgeId id) { return edges_[id]; }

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

    // ---- 时间与空间相关的真实拥挤度模型 ----
    static double wrapHour(double hour) {
        double h = std::fmod(hour, 24.0);
        if (h < 0.0) h += 24.0;
        return h;
    }

    static double hourGauss(double hour, double center, double sigma) {
        double d = hour - center;
        while (d > 12.0) d -= 24.0;
        while (d < -12.0) d += 24.0;
        const double z = d / sigma;
        return std::exp(-0.5 * z * z);
    }

    static double blendWaves(double a, double b) {
        return 1.0 - (1.0 - a) * (1.0 - b);
    }

    // 分道路类型的时段高峰权重 w ∈ [0, 1]
    static double profilePeakWeight(double clockSeconds, TrafficProfile profile,
                                    double shiftHours = 0.0) {
        const double h = wrapHour(clockSeconds / 3600.0 - shiftHours);
        double w = 0.0;
        switch (profile) {
            case TrafficProfile::Commute: {
                const double morning = 0.94 * hourGauss(h, 8.15, 1.15);
                const double midday = 0.30 * hourGauss(h, 12.7, 2.20);
                const double evening = 0.98 * hourGauss(h, 17.9, 1.45);
                w = blendWaves(blendWaves(morning, evening), midday);
                break;
            }
            case TrafficProfile::ScenicMidday: {
                const double arrival = 0.72 * hourGauss(h, 9.7, 1.30);
                const double midday = 0.94 * hourGauss(h, 13.1, 2.35);
                const double afternoon = 0.76 * hourGauss(h, 15.8, 1.50);
                const double depart = 0.48 * hourGauss(h, 17.9, 1.10);
                w = blendWaves(blendWaves(arrival, midday), blendWaves(afternoon, depart));
                break;
            }
            case TrafficProfile::CampusPulse: {
                const double classAm = 0.92 * hourGauss(h, 7.9, 0.85);
                const double breakAm = 0.48 * hourGauss(h, 10.0, 0.75);
                const double lunch = 0.95 * hourGauss(h, 12.15, 0.88);
                const double classPm = 0.62 * hourGauss(h, 14.1, 0.90);
                const double evening = 0.94 * hourGauss(h, 17.85, 1.15);
                const double study = 0.34 * hourGauss(h, 21.3, 0.90);
                w = blendWaves(blendWaves(classAm, breakAm),
                               blendWaves(blendWaves(lunch, classPm), blendWaves(evening, study)));
                break;
            }
            case TrafficProfile::Bottleneck: {
                const double baseDay = 0.56 * hourGauss(h, 13.0, 4.30);
                const double morning = 0.94 * hourGauss(h, 8.2, 1.35);
                const double noon = 0.82 * hourGauss(h, 12.9, 1.75);
                const double evening = 0.96 * hourGauss(h, 17.8, 1.55);
                w = blendWaves(blendWaves(baseDay, noon), blendWaves(morning, evening));
                break;
            }
            case TrafficProfile::QuietBackroad: {
                const double morning = 0.36 * hourGauss(h, 8.5, 1.35);
                const double afternoon = 0.44 * hourGauss(h, 14.1, 2.20);
                const double evening = 0.40 * hourGauss(h, 17.8, 1.35);
                w = blendWaves(blendWaves(morning, evening), afternoon);
                break;
            }
        }
        if (w < 0.0) w = 0.0;
        if (w > 1.0) w = 1.0;
        return w;
    }

    // 全局典型时段负荷（兼容旧调用与时间轴基准）
    static double peakWeight(double clockSeconds) {
        return profilePeakWeight(clockSeconds, TrafficProfile::Commute, 0.0);
    }

    double congestion(EdgeId id, double clockSeconds) const {
        const EdgeInfo& e = edges_[id];
        if (std::fabs(e.cOffPeak - e.cPeak) < 1e-9 && e.hotspotBias <= 1e-9) {
            double c = e.cOffPeak;
            if (c < 0.02) c = 0.02;
            if (c > 1.0) c = 1.0;
            return c;
        }
        double w = profilePeakWeight(clockSeconds, e.trafficProfile, e.peakShiftHours);
        const double hour = wrapHour(clockSeconds / 3600.0);
        const double daytime = hourGauss(hour, 13.2, 4.8);
        const double ripple =
            0.09 * std::sin(hour * 0.82 + e.corridorPhase) +
            0.05 * std::cos(hour * 1.58 - e.corridorPhase * 1.65);
        w += daytime * (e.hotspotBias + ripple);
        if (w < 0.0) w = 0.0;
        if (w > 1.0) w = 1.0;

        double c = e.cOffPeak * (1.0 - w) + e.cPeak * w;
        if (c < 0.08) c = 0.08;
        if (c > 1.0) c = 1.0;
        return c;
    }

    // 该通行方式在该道路上的实际速度（m/s）
    // 不同交通方式对拥堵敏感度不同：电瓶车最受车流拥堵影响，自行车次之，步行相对平缓；
    // 折减系数恒 <= 1.0，严格保证 A* 与 ALT 地标下界的可采纳性。
    double effectiveSpeed(EdgeId id, uint8_t mode, const TransportProfile& prof,
                          double clockSeconds) const {
        const EdgeInfo& e = edges_[id];
        double cap = 0.0;
        uint8_t fastestUsed = kModeWalk;
        if (mode & kModeWalk) {
            cap = prof.walkSpeed;
            fastestUsed = kModeWalk;
        }
        if (mode & kModeBike) {
            const double s = prof.bikeSpeed;
            if (s > cap) {
                cap = s;
                fastestUsed = kModeBike;
            }
        }
        if (mode & kModeShuttle) {
            const double s = prof.shuttleSpeed;
            if (s > cap) {
                cap = s;
                fastestUsed = kModeShuttle;
            }
        }
        if (cap <= 0.0) cap = prof.walkSpeed;
        const double v = e.idealSpeed < cap ? e.idealSpeed : cap;
        const double c = congestion(id, clockSeconds);
        double factor = c;
        if (fastestUsed == kModeWalk) {
            factor = 0.35 + 0.65 * c;
        } else if (fastestUsed == kModeBike) {
            factor = 0.15 + 0.85 * c;
        }
        if (factor > 1.0) factor = 1.0;
        if (factor < 0.02) factor = 0.02;
        return v * factor;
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
