// include/core/shortest_path.h
// 单点最优路径：手写二叉堆优化的 Dijkstra 与 A*，统一接口便于对比
#pragma once

#include "common/types.h"
#include "core/route_types.h"
#include "ds/array_list.h"
#include "ds/binary_heap.h"
#include "ds/directed_graph.h"

namespace ts {

class LandmarkIndex;

class ShortestPathSolver {
public:
    explicit ShortestPathSolver(const DirectedGraph* graph = nullptr);

    void setGraph(const DirectedGraph* graph);
    void setProfile(const TransportProfile& profile) { profile_ = profile; }
    const TransportProfile& profile() const { return profile_; }

    // 最短距离 / 最短时间（单一通行方式掩码，如 kModeWalk|kModeBike）
    RouteResult dijkstra(NodeId source, NodeId target, Metric metric, uint8_t modeMask,
                         double clockSeconds, bool earlyExit = true);

    // A*：Distance 用欧氏距离启发，Time 用 (欧氏距离 / 全图最大速度) 启发
    RouteResult astar(NodeId source, NodeId target, Metric metric, uint8_t modeMask,
                      double clockSeconds);

    // ALT 地标 A*：启发值取「欧氏启发」与「地标三角不等式下界」的较大者。
    // index 为空或未就绪时自动退化为普通 A*。结果代价与 Dijkstra 完全一致，
    // 但出堆节点显著减少（尤其时间度量下，欧氏启发几乎没有区分度）。
    RouteResult astarLandmark(NodeId source, NodeId target, Metric metric, uint8_t modeMask,
                              double clockSeconds, const LandmarkIndex* index);

    // 半径剪枝版 Dijkstra：返回所有路网距离 <= radius 的节点（供周边设施查询复用）
    // 结果按距离升序写入 outNodes / outDist
    int dijkstraRadius(NodeId source, double radiusMeters, uint8_t modeMask,
                       double clockSeconds, ArrayList<NodeId>* outNodes,
                       ArrayList<double>* outDist);

    // 单源全距离（供 TSP 距离矩阵构建）
    void singleSource(NodeId source, Metric metric, uint8_t modeMask, double clockSeconds,
                      ArrayList<double>* outDist, ArrayList<int>* outPrevArc);

private:
    RouteResult astarImpl(NodeId source, NodeId target, Metric metric, uint8_t modeMask,
                          double clockSeconds, const LandmarkIndex* index);
    double weightOfArc(int arc, Metric metric, uint8_t modeMask, double clockSeconds) const;
    double heuristic(NodeId from, NodeId to, Metric metric) const;
    void reconstruct(NodeId source, NodeId target, Metric metric, uint8_t modeMask,
                     double clockSeconds, RouteResult* out);

    const DirectedGraph* graph_ = nullptr;
    TransportProfile profile_;
    MinIndexHeap heap_;
    ArrayList<double> dist_;
    ArrayList<double> sideDistance_;  // 路径实际长度
    ArrayList<double> sideSeconds_;   // 路径实际时间
    ArrayList<int> prevArc_;
    ArrayList<char> done_;
    int stamp_ = 0;
};

}  // namespace ts
